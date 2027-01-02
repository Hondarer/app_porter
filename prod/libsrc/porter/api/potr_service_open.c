/**
 *******************************************************************************
 *  @file           potr_service_open.c
 *  @brief          porter サービスを開始する potr_service_open 関数を提供します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>
#include <cplat/crt/path.h>
#include <cplat/crt/stdlib.h>
#include <cplat/crypto/random.h>
#include <cplat/crypto/crypto.h>
#include <cplat/runtime/memory_lock.h>
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <inttypes.h>
#include <string.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/porter_spec.h>

#include <porter/protocol/packet.h>
#include <porter/protocol/window.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_delivery.h>
#include <porter/potr_handle.h>
#include <porter/potr_notify.h>
#include <porter/potr_path_event.h>
#include <porter/potr_peer_table.h>
#include <porter/thread/potr_block_apply.h>
#include <porter/thread/potr_recv_thread.h>
#include <porter/thread/potr_health_thread.h>
#include <porter/thread/potr_connect_thread.h>
#include <porter/infra/potr_send_limiter.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/thread/potr_send_thread.h>
#include <porter/infra/potr_trace.h>
#include <porter/infra/potr_result.h>
#include <porter/protocol/config_check.h>
#include <porter/protocol/config_member.h>
#include <porter/protocol/config_report.h>
#include <porter/security/group_key_renewal.h>
#include <porter/trace/trace_recorder.h>
#include "api_open_internal.h"
#include "api_open_paths.h"
#include "api_context_cleanup.h"

#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>

/** window_size の下限 (パケット数)。 */
#define POTR_MIN_WINDOW_SIZE 2U

/** send_queue_depth の下限 (エントリ数)。 */
#define POTR_MIN_SEND_QUEUE_DEPTH 2U

static_assert(POTR_INTERNAL_PAYLOAD_MIN <= POTR_DEFAULT_MAX_PAYLOAD,
              "porter: POTR_INTERNAL_PAYLOAD_MIN exceeds default");
static_assert(POTR_MIN_WINDOW_SIZE <= POTR_DEFAULT_WINDOW_SIZE, "porter: POTR_MIN_WINDOW_SIZE exceeds default");
static_assert(POTR_MIN_SEND_QUEUE_DEPTH <= POTR_SEND_QUEUE_DEPTH, "porter: POTR_MIN_SEND_QUEUE_DEPTH exceeds default");

/* 既定値が、検査する範囲に収まることを確かめる。 */
static_assert(POTR_DEFAULT_WINDOW_SIZE >= POTR_MIN_WINDOW_SIZE && POTR_DEFAULT_WINDOW_SIZE <= POTR_MAX_WINDOW_SIZE,
              "porter: POTR_DEFAULT_WINDOW_SIZE out of range");
static_assert(POTR_DEFAULT_MAX_PAYLOAD >= POTR_INTERNAL_PAYLOAD_MIN && POTR_DEFAULT_MAX_PAYLOAD <= POTR_MAX_PAYLOAD,
              "porter: POTR_DEFAULT_MAX_PAYLOAD out of range");
static_assert(POTR_DEFAULT_TTL <= UINT8_MAX, "porter: POTR_DEFAULT_TTL must fit in uint8_t");
static_assert(POTR_DEFAULT_UDP_HEALTH_INTERVAL_MS < POTR_DEFAULT_UDP_HEALTH_TIMEOUT_MS,
              "porter: UDP health interval must be shorter than timeout");
static_assert(POTR_DEFAULT_TCP_HEALTH_INTERVAL_MS < POTR_DEFAULT_TCP_HEALTH_TIMEOUT_MS,
              "porter: TCP health interval must be shorter than timeout");

/* 経路数の上限が、経路の集合を表す uint8_t のビット集合に収まることを確かめる。 */
static_assert(POTR_MAX_PATH <= 8U, "porter: POTR_MAX_PATH must fit in the uint8_t path bitmask");

static int generate_session(potr_context *ctx);
static void ctx_cleanup(potr_context *ctx);
static int open_validate_callback(const potr_context *ctx, potr_role role, uint32_t member_id, potr_recv_fn callback);
static void normalize_and_resolve_times(potr_context *ctx);
static int alloc_context_buffers(potr_context *ctx);
static int start_threads_tcp(potr_context *ctx, potr_role role);
static int start_threads_udp(potr_context *ctx, potr_role role);
static int init_send_limiter(potr_context *ctx);
static int validate_trace_config_path(const char *trace_config_path);
static int open_service_impl(const potr_global_config *global, const potr_service_def *service, potr_role role,
                             uint32_t member_id, const char *const *bind_addrs, size_t bind_addr_count,
                             const potr_block_entry *blocks, size_t block_count, potr_recv_fn callback,
                             potr_context **handle, const char *trace_config_path, int check_config);
static int copy_group_roster_and_bind(potr_context *ctx, const potr_service_def *service, uint32_t member_id,
                                      const char *const *bind_addrs, size_t bind_addr_count);

/* Doxygen コメントは、宣言に記載 */

int api_service_open_validated(const potr_global_config *global, const potr_service_def *service, potr_role role,
                               uint32_t member_id, const char *const *bind_addrs, size_t bind_addr_count,
                               const potr_block_entry *blocks, size_t block_count, potr_recv_fn callback,
                               potr_context **handle, const char *trace_config_path)
{
    return open_service_impl(global, service, role, member_id, bind_addrs, bind_addr_count, blocks, block_count,
                             callback, handle, trace_config_path, 0);
}

/* Doxygen コメントは、宣言に記載 */

int potr_service_open(const potr_global_config *global, const potr_service_def *service, potr_role role,
                      uint32_t member_id, const char *const *bind_addrs, size_t bind_addr_count,
                      const potr_block_entry *blocks, size_t block_count, potr_recv_fn callback, potr_context **handle,
                      const char *trace_config_path)
{
    return open_service_impl(global, service, role, member_id, bind_addrs, bind_addr_count, blocks, block_count,
                             callback, handle, trace_config_path, 1);
}

/*
 * セッション識別子と開始時刻を生成してコンテキストに格納する。
 * session_id は AES-256-GCM nonce の非決定要素であり、衝突または推測は (key, nonce) の再利用を招く。
 * 暗号論的乱数源から取得する。
 * 成功時は CPLAT_OK を返す。
 * 乱数の取得に失敗したときは cplat_random_bytes() の結果を返し、POTR の結果コードには変換しない。
 */
static int generate_session(potr_context *ctx)
{
    int ret = cplat_random_bytes(&ctx->session_id, sizeof(ctx->session_id));

    if (ret != CPLAT_OK)
    {
        return ret;
    }

    ret = cplat_utc_time_now(&ctx->session_ts);
    if (ret != CPLAT_OK)
    {
        return ret;
    }

    potr_internal_tx_session_init(&ctx->tx_session);

    return CPLAT_OK;
}

/*
 * 共通資源を破棄してコンテキストを解放する。
 * 呼び出し前に、起動済みスレッドを停止しておく。停止関数は終了待ちに失敗しない。
 */
static void ctx_cleanup(potr_context *ctx)
{
    potr_internal_notify_stop(ctx);

    /* 通信スレッドと通知スレッドの停止後に、通信記録の受付を終えて recorder を破棄する。 */
    potr_internal_trace_recorder_close(ctx->trace_recorder);
    ctx->trace_recorder = NULL;
    potr_internal_flow_control_stop(ctx);
    potr_internal_handle_discard(ctx);
    api_context_dispose_resources(ctx);
    cplat_free(ctx);
}

/*
 * callback と role・通信種別の整合性を検証する。ctx->service の確定後に呼び出す。
 * 整合するときは POTR_OK を返し、不正なときは POTR_ERR_INVALID_ARGUMENT を返す。
 */
static int open_validate_callback(const potr_context *ctx, potr_role role, uint32_t member_id, potr_recv_fn callback)
{
    int ret = potr_internal_validate_role_member_callback(ctx->service.type, role, member_id, callback);

    if (ret != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_service_open: service_id=%" PRId64 " invalid role/member_id/callback combination"
                   " (type=%d role=%d member_id=%u)",
                   ctx->service.service_id, (int)ctx->service.type, (int)role, (unsigned)member_id);
    }

    return ret;
}

/*
 * path_group の未指定値 (0) を 1 へ正規化し、実効ヘルス チェック間隔・タイムアウト、グループ鍵を替える周期、
 * 欠番を待つ時間を解決する。
 */
static void normalize_and_resolve_times(potr_context *ctx)
{
    size_t path_idx;

    for (path_idx = 0U; path_idx < POTR_MAX_PATH; path_idx++)
    {
        if (ctx->service.path_group[path_idx] == 0U)
        {
            ctx->service.path_group[path_idx] = 1U;
        }
    }

    potr_internal_config_resolve_health(&ctx->service, &ctx->global, &ctx->health_interval, &ctx->health_timeout);
    ctx->group_key_renew_interval = potr_internal_config_resolve_group_key_renew_interval(&ctx->service, &ctx->global);
    ctx->reorder_wait = potr_internal_config_resolve_reorder_wait(ctx->service.type, &ctx->global.reorder_timeout);
}

/*
 * 送受信ウィンドウと、送信ウィンドウを保護するロックを初期化し、動的バッファーを確保する。
 * どのスレッドも起動する前に呼び出し、各スレッドは生成済みのロックだけを使う。
 * 失敗時に途中まで確保した資源は解放せず、呼び出し元が ctx_cleanup() で破棄する。
 * 成功時は POTR_OK を返す。失敗時はウィンドウ初期化の結果、ロックの生成の失敗を表す POTR_ERR_UNKNOWN、
 * または POTR_ERR_OUT_OF_MEMORY を返す。
 */
static int alloc_context_buffers(potr_context *ctx)
{
    int result;

    result = potr_internal_window_send_init(&ctx->send_window, 0, ctx->global.window_size,
                                            potr_internal_send_history_payload(ctx),
                                            is_reliable_udp_type(ctx->service.type));
    if (result != POTR_OK)
    {
        return result;
    }

    /* cplat の同期資源生成 API は詳細原因を提供しないため UNKNOWN へ変換する。 */
    if (cplat_local_lock_create(&ctx->send_window_mutex) != CPLAT_OK)
    {
        return POTR_ERR_UNKNOWN;
    }

    potr_internal_delivery_init(&ctx->delivery, ctx->send_window.next_seq);

    if (is_reliable_udp_type(ctx->service.type) && (cplat_local_lock_create(&ctx->delivery_mutex) != CPLAT_OK ||
                                                    cplat_condvar_create(&ctx->delivery_cv) != CPLAT_OK))
    {
        return POTR_ERR_UNKNOWN;
    }

    ctx->recv_payload_capacity = potr_internal_recv_capacity_of(ctx->global.max_payload);

    result = potr_internal_window_init(&ctx->recv_window, 0, ctx->global.window_size, ctx->recv_payload_capacity);
    if (result != POTR_OK)
    {
        return result;
    }

    ctx->frag_buf = (uint8_t *)cplat_malloc(ctx->global.max_message_size);
    if (ctx->frag_buf == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    /* 受信データの展開先上限を max_message_size に一致させ、超過データは展開失敗として拒否する。 */
    ctx->compress_buf_size = (size_t)ctx->global.max_message_size;

    /* 入りきらないデータグラムを、切り詰められた長さから見分けるため、1 [byte] 多く確保する。 */
    ctx->recv_buf = (uint8_t *)cplat_malloc(POTR_PACKET_HEADER_SIZE + (size_t)ctx->recv_payload_capacity + 1U);
    if (ctx->recv_buf == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    ctx->send_wire_buf = (uint8_t *)cplat_malloc(POTR_PACKET_HEADER_SIZE + ctx->global.max_payload);
    if (ctx->send_wire_buf == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    ctx->crypto_buf_size = POTR_PACKET_HEADER_SIZE + ctx->global.max_payload + POTR_CRYPTO_TAG_SIZE;
    ctx->crypto_buf = (uint8_t *)cplat_malloc(ctx->crypto_buf_size);
    if (ctx->crypto_buf == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    ctx->recv_compress_buf = cplat_malloc(ctx->compress_buf_size);
    ctx->recv_crypto_buf = cplat_malloc(ctx->recv_payload_capacity);
    if (ctx->recv_compress_buf == NULL || ctx->recv_crypto_buf == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    if (is_tcp_type(ctx->service.type))
    {
        for (int i = 0; i < ctx->n_path; i++)
        {
            ctx->tcp_recv_buf[i] = cplat_malloc(POTR_PACKET_HEADER_SIZE + ctx->recv_payload_capacity);
            if (ctx->tcp_recv_buf[i] == NULL)
            {
                return POTR_ERR_OUT_OF_MEMORY;
            }
        }
    }

    /*
     * 送信スレッドのまとめ送り用バッファー。TCP と、送信スレッドを起動する UDP の通信種別 (DATA を送る側) で確保する。
     * 連結バッファーが POTR_SEND_BATCH_MAX_SIZE を超えないよう上限数を決め、
     * 2 個未満になる設定 (最大ペイロード長が大きい場合) では確保せず、まとめ送りを使わない。
     */
    if (is_tcp_type(ctx->service.type) || type_sends_udp_data(ctx->service.type, ctx->role))
    {
        size_t batch_cap = POTR_SEND_BATCH_MAX_SIZE / ctx->crypto_buf_size;
        if (batch_cap > POTR_SEND_BATCH_MAX_PACKETS)
        {
            batch_cap = POTR_SEND_BATCH_MAX_PACKETS;
        }

        if (batch_cap >= POTR_SEND_BATCH_MIN_PACKETS)
        {
            ctx->send_batch_plain_buf = (uint8_t *)cplat_malloc(batch_cap * (size_t)ctx->global.max_payload);
            ctx->send_batch_wire_buf = (uint8_t *)cplat_malloc(batch_cap * ctx->crypto_buf_size);
            if (ctx->send_batch_plain_buf == NULL || ctx->send_batch_wire_buf == NULL)
            {
                return POTR_ERR_OUT_OF_MEMORY;
            }

            ctx->send_batch_cap = batch_cap;
        }
    }

    return POTR_OK;
}

/*
 * TCP の同期資源と送信キューを生成し、接続スレッドを起動する。
 * TCP 同期資源は、全スレッドの停止後に共通処理で破棄する。
 * 成功時は POTR_OK を返す。同期資源の生成に失敗したときは POTR_ERR_UNKNOWN を返す。
 * 送信キューの初期化または接続スレッドの起動に失敗したときは、その結果を返す。
 */
static int start_threads_tcp(potr_context *ctx, potr_role role)
{
    int result;
    int i;

    /* cplat の同期資源生成 API は詳細原因を提供しないため UNKNOWN へ変換する。 */
    if (cplat_local_lock_create(&ctx->tcp_recv_mutex) != CPLAT_OK ||
        cplat_local_lock_create(&ctx->tcp_state_mutex) != CPLAT_OK ||
        cplat_condvar_create(&ctx->tcp_state_cv) != CPLAT_OK || cplat_condvar_create(&ctx->tcp_ended_cv) != CPLAT_OK ||
        cplat_local_lock_create(&ctx->tcp_close_mutex) != CPLAT_OK ||
        cplat_condvar_create(&ctx->tcp_close_cv) != CPLAT_OK)
    {
        api_context_dispose_tcp_sync(ctx);
        return POTR_ERR_UNKNOWN;
    }

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        cplat_error detail;
        int cancel_rc;

        if (cplat_local_lock_create(&ctx->tcp_send_mutex[i]) != CPLAT_OK ||
            cplat_local_lock_create(&ctx->tcp_lifecycle_mutex[i]) != CPLAT_OK ||
            cplat_local_lock_create(&ctx->health_mutex[i]) != CPLAT_OK ||
            cplat_condvar_create(&ctx->health_wakeup[i]) != CPLAT_OK)
        {
            api_context_dispose_tcp_sync(ctx);
            return POTR_ERR_UNKNOWN;
        }

        cplat_error_clear(&detail);
        cancel_rc = cplat_socket_wait_cancel_create(&ctx->tcp_connect_cancel[i], &detail);
        if (cancel_rc != CPLAT_OK)
        {
            api_context_dispose_tcp_sync(ctx);
            return potr_internal_result_from_socket_result(cancel_rc, &detail);
        }
    }

    if (cplat_local_lock_create(&ctx->recv_window_mutex) != CPLAT_OK)
    {
        api_context_dispose_tcp_sync(ctx);
        return POTR_ERR_UNKNOWN;
    }

    if (type_sends_tcp_data(ctx->service.type, role))
    {
        result = potr_internal_send_queue_init(&ctx->send_queue, (size_t)ctx->global.send_queue_depth,
                                               ctx->global.max_payload);
        if (result != POTR_OK)
        {
            return result;
        }

        result = init_send_limiter(ctx);
        if (result != POTR_OK)
        {
            return result;
        }
    }

    result = potr_internal_handle_prepare(ctx);
    if (result == POTR_OK)
    {
        result = potr_internal_notify_start(ctx);
    }

    if (result == POTR_OK)
    {
        result = potr_internal_flow_control_start(ctx);
    }

    if (result != POTR_OK)
    {
        return result;
    }

    /* 失敗時の同期資源とキューの破棄は呼び出し元の ctx_cleanup() (通知スレッド停止後) が担う。 */
    return potr_internal_connect_thread_start(ctx);
}

/*
 * 非 TCP では、役割と通信種別に応じて同期資源を生成し、受信・送信・ヘルス チェック スレッドを起動する。
 * 成功時は POTR_OK を返す。起動または同期資源生成に失敗したときは起動済みスレッドを停止して結果を返し、
 * 共有同期資源は呼び出し元の ctx_cleanup() で回収する。
 */
static int start_threads_udp(potr_context *ctx, potr_role role)
{
    int result;
    int i;
    cplat_error detail;
    int cancel_rc;

    /* スレッド起動前に UDP 用の解除オブジェクト、送信用ロック、health 同期資源を生成する。 */
    cplat_error_clear(&detail);
    cancel_rc = cplat_socket_wait_cancel_create(&ctx->recv_cancel, &detail);
    if (cancel_rc != CPLAT_OK)
    {
        return potr_internal_result_from_socket_result(cancel_rc, &detail);
    }

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        if (cplat_local_lock_create(&ctx->udp_send_mutex[i]) != CPLAT_OK)
        {
            return POTR_ERR_UNKNOWN;
        }
    }

    if (cplat_local_lock_create(&ctx->health_mutex[0]) != CPLAT_OK ||
        cplat_condvar_create(&ctx->health_wakeup[0]) != CPLAT_OK)
    {
        return POTR_ERR_UNKNOWN;
    }

    /*
     * 非 TCP の受信者は、受信スレッドだけを起動する。
     * ただし UNICAST_BIDIR と UNICAST_BIDIR_N1 の RECEIVER は、下の全スレッド起動で処理する。
     */
    if (role == POTR_ROLE_RECEIVER && !is_bidirectional_udp_type(ctx->service.type))
    {
        result = potr_internal_comm_recv_thread_start(ctx);
        if (result != POTR_OK)
        {
            return result;
        }
    }

    /*
     * 非 TCP の送信者、および UNICAST_BIDIR と UNICAST_BIDIR_N1 の受信者は、
     * 送信キュー、送信スレッド、ヘルス チェック スレッド、受信スレッドを起動する。
     */
    if (type_sends_udp_data(ctx->service.type, role))
    {
        result = potr_internal_send_queue_init(&ctx->send_queue, (size_t)ctx->global.send_queue_depth,
                                               ctx->global.max_payload);
        if (result != POTR_OK)
        {
            return result;
        }

        result = init_send_limiter(ctx);
        if (result != POTR_OK)
        {
            return result;
        }

        result = potr_internal_send_thread_start(ctx);
        if (result != POTR_OK)
        {
            return result;
        }

        result = potr_internal_health_thread_start(ctx);
        if (result != POTR_OK)
        {
            potr_internal_send_thread_stop(ctx);
            return result;
        }

        /* 受信スレッドは、KEY_ACK を受け取るとグループ鍵を替えるスレッドを起こすため、先に起動する。 */
        result = potr_internal_group_key_renewal_start(ctx);
        if (result != POTR_OK)
        {
            potr_internal_health_thread_stop(ctx);
            potr_internal_send_thread_stop(ctx);
            return result;
        }

        result = potr_internal_comm_recv_thread_start(ctx);
        if (result != POTR_OK)
        {
            potr_internal_group_key_renewal_stop(ctx);
            potr_internal_health_thread_stop(ctx);
            potr_internal_send_thread_stop(ctx);
            return result;
        }
    }

    return POTR_OK;
}

/*
 * 送信の速さを制限するサービスに限り、残量を満杯にして作る。制限しないサービスでは何もせずに POTR_OK を返す。
 * 送信の速さは、DATA を待たせて制限するため、DATA を送らない役割では呼び出さない。
 * 失敗した場合は、残量の初期化の結果を返す。破棄は、すべてのスレッドの終了後に共通解放で行う。
 */
static int init_send_limiter(potr_context *ctx)
{
    potr_internal_send_rate_config config;

    if (potr_internal_config_resolve_send_rate(&ctx->service, &ctx->global, NULL, &config) !=
        POTR_INTERNAL_SEND_RATE_STATE_ENABLED)
    {
        return POTR_OK;
    }

    return potr_internal_send_limiter_init(&ctx->send_limiter, config.rate, config.burst_size);
}

/*
 * 通信記録の専用ファイルのパスを検査する。
 * NULL (通信記録を利用しない) と、OS が扱える長さのパスは POTR_OK を返す。
 * 空文字列と、OS が扱えない長さのパスは POTR_ERR_INVALID_ARGUMENT を返す。
 * 長さの上限は、サービス設定から専用ファイルのパスを導く場合 (potr_internal_trace_config_derive_path()) と同じである。
 */
static int validate_trace_config_path(const char *trace_config_path)
{
    if (trace_config_path == NULL)
    {
        return POTR_OK;
    }

    /* 終端のヌル文字を含めて PLATFORM_LONG_PATH_UTF8_SIZE に収まる長さだけを受け付ける。 */
    if (trace_config_path[0] == '\0' || strlen(trace_config_path) >= (size_t)PLATFORM_LONG_PATH_UTF8_SIZE)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    return POTR_OK;
}

static int open_service_impl(const potr_global_config *global, const potr_service_def *service, potr_role role,
                             uint32_t member_id, const char *const *bind_addrs, size_t bind_addr_count,
                             const potr_block_entry *blocks, size_t block_count, potr_recv_fn callback,
                             potr_context **handle, const char *trace_config_path, int check_config)
{
    potr_context *ctx;
    int result;
    int start_result;

    if (global == NULL || service == NULL || handle == NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_service_open: invalid argument (global=%p service=%p handle=%p)",
                   (const void *)global, (const void *)service, (const void *)handle);
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (blocks == NULL && block_count != 0U)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_service_open: service_id=%" PRId64 " blocks is NULL (block_count=%zu)", service->service_id,
                   block_count);
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (validate_trace_config_path(trace_config_path) != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_service_open: service_id=%" PRId64 " trace config path is empty or too long",
                   service->service_id);
        return POTR_ERR_INVALID_ARGUMENT;
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_service_open: service_id=%" PRId64 " role=%d", service->service_id,
               (int)role);

    /*
     * role と callback の整合性のうち、通信種別に依存しない部分を先に検査する。
     * SENDER と callback の完全な検査は、通信種別を確認してから行う。
     * POTR_TYPE_UNICAST_BIDIR と POTR_TYPE_TCP_BIDIR の SENDER は callback が必須であるため、
     * 通信種別が必要になる。
     */
    if ((role == POTR_ROLE_RECEIVER || role == POTR_ROLE_MEMBER) && callback == NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_service_open: service_id=%" PRId64 " RECEIVER/MEMBER role requires callback",
                   service->service_id);
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (role != POTR_ROLE_SENDER && role != POTR_ROLE_RECEIVER && role != POTR_ROLE_MEMBER)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_service_open: service_id=%" PRId64 " unknown role=%d",
                   service->service_id, (int)role);
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ctx = (potr_context *)cplat_malloc(sizeof(potr_context));
    if (ctx == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    memset(ctx, 0, sizeof(*ctx));
    result = potr_internal_callback_mutex_init(ctx);
    if (result != POTR_OK)
    {
        cplat_free(ctx);
        return result;
    }

    /* 全ソケットを INVALID で初期化する。 */
    {
        int i;

        for (i = 0; i < (int)POTR_MAX_PATH; i++)
        {
            ctx->sock[i] = CPLAT_INVALID_SOCKET;
            ctx->tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
            ctx->tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
        }
    }

    memcpy(&ctx->global, global, sizeof(potr_global_config));
    memcpy(&ctx->service, service, sizeof(potr_service_def));
    ctx->role = role;

    result = potr_internal_block_init(ctx);
    if (result != POTR_OK)
    {
        ctx_cleanup(ctx);
        return result;
    }

    /* 型が確定した後に、role/member_id/callback/bind_addrs の整合性と設定値を検証する。 */
    result = open_validate_callback(ctx, role, member_id, callback);
    if (result == POTR_OK)
    {
        result = potr_internal_bind_addrs_validate(&ctx->service, member_id, bind_addrs, bind_addr_count);
    }

    if (result == POTR_OK && check_config != 0)
    {
        if ((ctx->service.type < POTR_TYPE_UNICAST_RAW || ctx->service.type > POTR_TYPE_TCP_BIDIR) &&
            !is_group_type(ctx->service.type))
        {
            result = POTR_ERR_UNSUPPORTED;
        }
        else
        {
            potr_internal_config_reporter reporter;
            potr_internal_config_reporter_init(&reporter, "(direct)", NULL, NULL, 1);
            result = potr_internal_config_check_all(&ctx->global, &ctx->service, role, member_id, &reporter);
        }
    }

    if (result == POTR_OK && is_group_type(ctx->service.type))
    {
        result = copy_group_roster_and_bind(ctx, service, member_id, bind_addrs, bind_addr_count);
    }

    if (result == POTR_OK)
    {
        normalize_and_resolve_times(ctx);
        result = potr_internal_flow_control_resolve(&ctx->service, &ctx->global, role, &ctx->health_interval,
                                                    &ctx->flow_control_config);
    }

    if (result == POTR_OK)
    {
        if (ctx->service.auth == POTR_AUTH_PSK && ctx->service.encrypt_enabled != 0)
        {
            uint64_t stations = 0U;
            uint64_t threshold = 0U;

            result = potr_internal_auth_failure_service_stations(&ctx->service, ctx->service.max_peers, &stations);
            if (result == POTR_OK)
            {
                result = potr_internal_auth_failure_threshold(stations, &threshold);
            }

            if (result == POTR_OK)
            {
                potr_internal_auth_failure_init(&ctx->auth_failures, threshold);
            }
        }
    }

    if (result != POTR_OK)
    {
        ctx_cleanup(ctx);
        return result;
    }

    result = potr_internal_certificate_initialize(ctx, service);

    /* 借用ポインターは open 復帰後に無効になるため、ここでクリアする。 */
    ctx->service.members = NULL;
    ctx->service.member_count = 0U;

    if (result != POTR_OK)
    {
        ctx_cleanup(ctx);
        return result;
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
               "potr_service_open: service_id=%" PRId64 " type=%d window=%u max_payload=%u"
               " max_message_size=%u send_queue_depth=%u"
               " health_interval=%ums health_timeout=%ums close_timeout=%ums",
               ctx->service.service_id, (int)ctx->service.type, (unsigned)ctx->global.window_size,
               (unsigned)ctx->global.max_payload, (unsigned)ctx->global.max_message_size,
               (unsigned)ctx->global.send_queue_depth,
               (unsigned)potr_internal_time_setting_to_milliseconds(ctx->health_interval),
               (unsigned)potr_internal_time_setting_to_milliseconds(ctx->health_timeout),
               (unsigned)potr_internal_time_setting_to_milliseconds(ctx->global.close_timeout));

    result = api_open_paths_by_type(ctx, role);
    if (result != POTR_OK)
    {
        ctx_cleanup(ctx);
        return result;
    }

    ctx->callback = callback;
    ctx->role = role;

    /* 閉塞の範囲へ最初のパケットを送る前に効かせるため、スレッドの起動より前に記録する。 */
    result = potr_internal_block_apply_initial(ctx, blocks, block_count);
    if (result != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_service_open: service_id=%" PRId64 " invalid blocks (result=%d)",
                   ctx->service.service_id, result);
        ctx_cleanup(ctx);
        return result;
    }

    result = api_setup_dest_addr(ctx, role);
    if (result != POTR_OK)
    {
        ctx_cleanup(ctx);
        return result;
    }

    if (generate_session(ctx) != CPLAT_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_service_open: session id generation failed (service_id=%" PRId64 ")",
                   ctx->service.service_id);
        ctx_cleanup(ctx);
        return POTR_ERR_UNKNOWN;
    }

    if (is_group_type(ctx->service.type) && ctx->peers != NULL)
    {
        int pi;

        for (pi = 0; pi < ctx->max_peers; pi++)
        {
            if (ctx->peers[pi].active)
            {
                ctx->peers[pi].session_id = ctx->session_id;
                ctx->peers[pi].session_ts = ctx->session_ts;
            }
        }
    }

    if (cplat_monotonic_time_now(&ctx->started_at) != CPLAT_OK)
    {
        ctx_cleanup(ctx);
        return POTR_ERR_IO;
    }

    result = alloc_context_buffers(ctx);
    if (result != POTR_OK)
    {
        ctx_cleanup(ctx);
        return result;
    }

    if (!is_tcp_type(ctx->service.type))
    {
        result = potr_internal_handle_prepare(ctx);
        if (result == POTR_OK)
        {
            result = potr_internal_notify_start(ctx);
        }

        if (result == POTR_OK)
        {
            result = potr_internal_flow_control_start(ctx);
        }

        if (result != POTR_OK)
        {
            ctx_cleanup(ctx);
            return result;
        }
    }

    /*
     * 通信スレッドの起動前に recorder を作り、最初の送受信から記録できるようにする。
     * 専用ファイルがない場合、解析できない場合、記録ファイルを作成できない場合も、recorder の作成は成功する。
     * 失敗するのは、メモリやスレッドなどの資源を確保できない場合だけで、ほかの資源の確保の失敗と同じく開く処理を失敗させる。
     * 相手への要求に使う資源を記録に合わせて用意するかは、フロー制御の資源を生成したかで決まるため、その後に作る。
     * TCP のフロー制御の資源は、スレッドの起動の中で必ず生成するため、記録に合わせて用意しない。
     */
    if (trace_config_path != NULL)
    {
        result = potr_internal_trace_recorder_create(trace_config_path, ctx->service.service_id, ctx->service.type,
                                                     potr_internal_flow_control_trace_resource_ops(ctx),
                                                     &ctx->trace_recorder);
        if (result != POTR_OK)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "potr_service_open: service_id=%" PRId64 " trace recorder creation failed (result=%d)",
                       ctx->service.service_id, result);
            ctx_cleanup(ctx);
            return result;
        }
    }

    /* 通信種別に応じてスレッドを起動する。 */
    if (is_tcp_type(ctx->service.type))
    {
        start_result = start_threads_tcp(ctx, role);
    }
    else
    {
        start_result = start_threads_udp(ctx, role);
    }

    if (start_result != POTR_OK)
    {
        ctx_cleanup(ctx);
        return start_result;
    }

    potr_context *public_handle = potr_internal_handle_public(ctx);

    {
        const char *role_str;
        const char *encrypt_str;

        if (role == POTR_ROLE_SENDER)
        {
            role_str = "SENDER";
        }
        else if (role == POTR_ROLE_RECEIVER)
        {
            role_str = "RECEIVER";
        }
        else
        {
            role_str = "MEMBER";
        }

        if (ctx->service.encrypt_enabled)
        {
            encrypt_str = "ON";
        }
        else
        {
            encrypt_str = "OFF";
        }

        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                   "potr_service_open: service_id=%" PRId64 " role=%s encrypt=%s opened successfully",
                   ctx->service.service_id, role_str, encrypt_str);
    }

    *handle = public_handle;

    return POTR_OK;
}

static int copy_group_roster_and_bind(potr_context *ctx, const potr_service_def *service, uint32_t member_id,
                                      const char *const *bind_addrs, size_t bind_addr_count)
{
    uint32_t eff_max_peers = service->max_peers;
    size_t i;
    size_t p;
    int ret;

    if (eff_max_peers == 0U)
    {
        eff_max_peers = (uint32_t)POTR_DEFAULT_MAX_PEERS;
    }

    ret = potr_internal_roster_validate(service, member_id, is_group_requiring_fixed_member(service->type),
                                        eff_max_peers);
    if (ret != POTR_OK)
    {
        return ret;
    }

    if (potr_internal_roster_find_member(service, member_id) == NULL)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    ctx->group_members =
        (potr_internal_group_member *)cplat_calloc(service->member_count, sizeof(potr_internal_group_member));
    if (ctx->group_members == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    ctx->group_member_count = service->member_count;
    ctx->group_self_index = -1;
    ctx->self_member_id = member_id;

    for (i = 0U; i < service->member_count; i++)
    {
        const potr_member_def *src = &service->members[i];
        potr_internal_group_member *dst = &ctx->group_members[i];

        dst->member_id = src->member_id;

        if (src->member_id == member_id)
        {
            ctx->group_self_index = (int)i;
        }

        for (p = 0U; p < (size_t)POTR_MAX_PATH; p++)
        {
            if (src->addr[p] == NULL || src->addr[p][0] == '\0')
            {
                continue;
            }

            if (potr_internal_ipv4_range_parse(src->addr[p], &dst->path_range[p]) != POTR_OK)
            {
                return POTR_ERR_INVALID_CONFIG;
            }

            dst->path_present[p] = 1U;

            if (dst->path_range[p].is_range != 0U)
            {
                dst->is_range = 1;
            }
        }

        if (src->cert_name != NULL && src->cert_name[0] != '\0')
        {
            size_t len = strlen(src->cert_name);
            dst->cert_name = (char *)cplat_malloc(len + 1U);
            if (dst->cert_name == NULL)
            {
                return POTR_ERR_OUT_OF_MEMORY;
            }

            memcpy(dst->cert_name, src->cert_name, len + 1U);
        }
    }

    if (bind_addrs != NULL)
    {
        for (i = 0U; i < bind_addr_count; i++)
        {
            uint32_t addr_nbo = 0U;

            if (bind_addrs[i] == NULL || bind_addrs[i][0] == '\0')
            {
                continue;
            }

            if (cplat_ipv4_parse(bind_addrs[i], &addr_nbo) != CPLAT_OK)
            {
                return POTR_ERR_INVALID_ARGUMENT;
            }

            ctx->group_has_bind_addr[i] = 1U;
            ctx->group_bind_addr[i] = addr_nbo;
        }
    }

    return POTR_OK;
}
