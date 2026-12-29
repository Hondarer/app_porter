/**
 *******************************************************************************
 *  @file           potr_recv_thread.c
 *  @brief          データを受信するスレッドを実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/crt/stdlib.h>
#include <cplat/runtime/memory_lock.h>
#include <porter/infra/potr_send_queue.h>
#include <assert.h>
#include <limits.h>
#include <string.h>
#include <inttypes.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>

#include <porter/protocol/packet.h>
#include <porter/protocol/payload_limit.h>
#include <porter/protocol/receiver_report.h>
#include <porter/protocol/window.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_peer_table.h>
#include <porter/thread/potr_block_apply.h>
#include <porter/thread/potr_health_thread.h>
#include <porter/thread/potr_recv_thread.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/trace/trace_point.h>
#include <porter/trace/trace_recorder.h>
#include <porter/infra/potr_trace.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>

#include "thread_recv_validate.h"
#include "thread_recv_slot.h"
#include "thread_recv_session.h"
#include "thread_recv_block.h"
#include "thread_recv_fin.h"
#include "thread_recv_window.h"
#include "thread_recv_dispatch.h"
#include "thread_recv_health.h"
#include "thread_recv_report.h"
#include "../api/api_open_paths_udp.h"

/**
 * 受信期限を監視する場合の、待機の上限を求める除数。待機の上限は health_timeout.value をこの値で割った値とする。
 * 受信期限は待機から戻るたびに確認するため、待機による無受信の検出の遅れは、待機の上限を超えない。
 */
#define POTR_RECV_POLL_HEALTH_TIMEOUT_DIVISOR 3U

/**
 * 受信期限を監視する場合の、待機間隔の上限 [ms]。
 * health_timeout が 300 [ms] 未満の場合は、待機間隔を health_timeout の 3 分の 1 に短縮する。
 */
#define POTR_RECV_POLL_MIN_MS 100U

/**
 * 受信期限を監視しない場合の、待機の上限 [ms]。
 * 停止の指示は待機から戻るたびに読み直すため、待機による停止の遅れは、この値を超えない。
 */
#define POTR_RECV_POLL_UNMONITORED_MS 500U

static_assert(POTR_RECV_POLL_HEALTH_TIMEOUT_DIVISOR >= 1U, "receive poll divisor must be positive");
static_assert(POTR_RECV_POLL_MIN_MS > 0U, "receive poll minimum must be positive");
static_assert(POTR_RECV_POLL_MIN_MS <= POTR_RECV_POLL_UNMONITORED_MS,
              "receive poll minimum must not exceed the unmonitored poll interval");
static_assert(POTR_RECV_POLL_UNMONITORED_MS <= (uint32_t)INT_MAX, "unmonitored poll interval must fit in int");

/**
 *  証明書で認証する場合の、待機の上限 [ms] です。受信期限の監視の有無によらず適用します。
 *  相互認証の開始、DTLS の再送、周期的な再試行は、待機から戻るたびに処理するため、
 *  待機によるこれらの処理の遅れは、この値を超えません。
 *  制約の記載は app/porter/docs/health-check.md の「タイムアウト検出 (受信スレッド)」を参照してください。
 */
#define POTR_RECV_POLL_CERT_MS 100U

static_assert(POTR_RECV_POLL_CERT_MS > 0U, "cert poll interval must be positive");
static_assert(POTR_RECV_POLL_CERT_MS <= (uint32_t)INT_MAX, "cert poll interval must fit in int");

/** 32 ビットの通番の空間の半分。通番の差がこの値未満の場合を「先」、以上の場合を「前」と判定する。 */
#define POTR_SEQNUM_HALF_SPACE 0x80000000U

static_assert(POTR_SEQNUM_HALF_SPACE == (1UL << 31), "porter: POTR_SEQNUM_HALF_SPACE must be half of 2^32");

/**
 * TCP の受信スレッドで受信期限を監視する場合の、ポーリング間隔の上限 [ms]。
 * health_timeout がこの値未満の場合は、health_timeout を間隔とする。
 */
#define RECV_TCP_POLL_INTERVAL_MS 1000U

static_assert(RECV_TCP_POLL_INTERVAL_MS > 0U, "porter: RECV_TCP_POLL_INTERVAL_MS must be positive");

static int check_service_replay(potr_context *ctx, const potr_packet *packet, const uint8_t *wire_header);
static int oneway_sender_accepts(potr_context *ctx, const potr_packet *pkt);
static int service_discard_reason(potr_context *ctx, const potr_packet *pkt, int result);
static const potr_internal_group_member *group_match_sender(const potr_context *ctx, const potr_packet *pkt,
                                                            const cplat_ipv4_endpoint *sender_addr, int path_idx);
static int group_is_self_packet(const potr_context *ctx, const potr_packet *pkt);
static int group_is_range_pair(const potr_context *ctx, const potr_internal_group_member *member);
static int group_peek_released_record(const potr_context *ctx, uint32_t member_id, uint32_t session_id,
                                      const cplat_utc_time *session_ts, potr_internal_u128 *max_counter_out);
static int group_auth_packet(potr_context *ctx, potr_packet *pkt, const uint8_t *wire_hdr,
                             potr_internal_peer_context *auth_peer, int has_record, potr_internal_u128 record_max,
                             potr_internal_u128 *full_counter_out, int *auth_failed_out);
static void group_handle_packet(potr_context *ctx, potr_packet *pkt, const uint8_t *wire_hdr, size_t wire_size,
                                const potr_internal_group_member *member, const cplat_ipv4_endpoint *sender_addr,
                                int path_idx);
static int group_learn_blocked_station(potr_context *ctx, const potr_internal_group_member *member,
                                       potr_internal_peer_context **auth_peer, const potr_packet *pkt,
                                       const cplat_utc_time *pkt_ts, const cplat_ipv4_endpoint *sender_addr,
                                       int path_idx, cplat_monotonic_time now);
static void group_handle_handshake(potr_context *ctx, potr_packet *pkt, const uint8_t *wire_hdr, size_t wire_size,
                                   const potr_internal_group_member *member, const cplat_ipv4_endpoint *sender_addr,
                                   int path_idx);
static int group_alloc_recv_state(potr_context *ctx, potr_internal_peer_context *peer,
                                  const cplat_ipv4_endpoint *sender_addr, int path_idx);
static void group_handle_fin(thread_recv_slot *slot, const potr_packet *pkt, int path_idx);
static void limit_wait_until(cplat_monotonic_time deadline, cplat_monotonic_time now, cplat_timespan *wait_interval);
static void limit_wait_by_gap(const potr_internal_recv_gap *gap, cplat_timespan *wait_interval);
static void check_gap_timeouts(potr_context *ctx, thread_recv_slot *svc_slot, cplat_timespan *wait_interval);
static void note_backlog_emptied(potr_context *ctx, int path_idx);
static void n1_handle_packet(potr_context *ctx, potr_packet *pkt, const uint8_t *wire_hdr, size_t wire_size,
                             const cplat_ipv4_endpoint *sender_addr, int path_idx);
static void sender_handle_packet(thread_recv_slot *slot, const potr_packet *pkt);
static void recv_thread_func(void *arg);
static int tcp_recv_on_wait_timeout(potr_context *ctx, thread_recv_slot *svc_slot, int path_idx, int use_recv_timeout,
                                    int use_flow_tick);
static int get_recv_result_after_fin(const potr_context *ctx, int path_idx, uint64_t generation);
static int tcp_handle_packet(potr_context *ctx, thread_recv_slot *svc_slot, const uint8_t *buf,
                             uint16_t wire_payload_size, int path_idx, int replay_checked, uint64_t generation);
static void tcp_recv_thread_func(void *arg);

/**
 *  @brief          記録による抑制の間だけ、受信を待つ時間の上限を短くします。
 *  @param[in]      ctx   セッション コンテキスト。
 *  @param[in]      wait  ほかの周期処理から決めた待ち時間。
 *  @return         待ち時間。失敗モードのない値関数のため共通結果コードの適用対象外。
 *
 *  抑制の終わりを相手へ伝える遅れと、書き出しの停滞を検出する遅れを、POTR_INTERNAL_FLOW_LIMIT_RECHECK_MS [ms] 以内に
 *  抑えるためです。
 */
static cplat_timespan limit_wait_while_trace_suppressing(const potr_context *ctx, cplat_timespan wait);

/**
 *  @brief          正の時間間隔を整数で割ります。
 *  @param[in]      value       割られる時間間隔。
 *  @param[in]      divisor     除数。1 以上であること。
 *  @param[out]     result      商の時間間隔を格納する領域。
 *  @return         成功時は CPLAT_OK、引数が不正な場合は CPLAT_ERR_INVALID_ARGUMENT、
 *                  商の組み立てに失敗した場合は cplat のエラー コード。
 *
 *  @details
 *  受信 poll 間隔の計算に使います。
 */
static int timespan_divide_positive(cplat_timespan value, int64_t divisor, cplat_timespan *result);

/**
 *  @brief          2 つの待機幅の短いほうを返します。
 *  @param[in]      first       比較する待機幅。
 *  @param[in]      second      比較する待機幅。
 *  @return         短いほうの待機幅。等しい場合、または比較に失敗した場合は second。
 */
static cplat_timespan timespan_min(cplat_timespan first, cplat_timespan second);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_comm_recv_thread_start(potr_context *ctx)
{
    if (ctx == NULL || ctx->recv_payload_capacity == 0U)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    cplat_atomic_store_i32(&ctx->running[0], 1, CPLAT_MEMORY_ORDER_RELEASE);

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv_thread[service_id=%" PRId64 "]: starting", ctx->service.service_id);

    if (cplat_thread_create(&ctx->recv_thread[0], recv_thread_func, ctx) != CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "recv_thread[service_id=%" PRId64 "]: thread create failed",
                   ctx->service.service_id);

        /* cplat のスレッド生成失敗には、porter の分類へ変換できる詳細コードがない。 */
        return POTR_ERR_UNKNOWN;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_comm_recv_thread_stop(potr_context *ctx)
{
    if (ctx == NULL)
    {
        return;
    }

    cplat_atomic_store_i32(&ctx->running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);

    /*
     * 受信待機と送信待機を解除オブジェクトで中断する。別スレッドからソケットを閉じない。
     * 有効な cancel オブジェクトへの通知は必ず CPLAT_OK を返し、OS 通知失敗時も
     * 待機側が最大 50 [ms] の内部間隔で解除を検出するため、戻り値は明示的に破棄する。
     * see: https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-closesocket
     */
    if (ctx->recv_cancel != NULL)
    {
        (void)cplat_socket_wait_cancel_signal(ctx->recv_cancel, NULL);
    }

    if (ctx->recv_thread[0] != NULL)
    {
        cplat_thread_join(ctx->recv_thread[0], cplat_timespan_infinity());

        ctx->recv_thread[0] = NULL;
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_tcp_recv_thread_start(potr_context *ctx, int path_idx)
{
    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH || ctx->recv_payload_capacity == 0U)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    cplat_atomic_store_i32(&ctx->running[path_idx], 1, CPLAT_MEMORY_ORDER_RELEASE);

    ctx->tcp_recv_args[path_idx].ctx = ctx;
    ctx->tcp_recv_args[path_idx].path_idx = path_idx;

    if (ctx->tcp_lifecycle_mutex[path_idx] != NULL)
    {
        cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[path_idx], cplat_timespan_infinity());
        ctx->tcp_recv_args[path_idx].generation = ctx->tcp_conn_generation[path_idx];
        ctx->tcp_recv_args[path_idx].fd = ctx->tcp_conn_fd[path_idx];
        ctx->tcp_recv_args[path_idx].watch = ctx->tcp_conn_watch[path_idx];
        ctx->tcp_recv_args[path_idx].cancel = ctx->tcp_conn_cancel[path_idx];
        cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[path_idx]);
    }
    else
    {
        ctx->tcp_recv_args[path_idx].generation = ctx->tcp_conn_generation[path_idx];
        ctx->tcp_recv_args[path_idx].fd = ctx->tcp_conn_fd[path_idx];
        ctx->tcp_recv_args[path_idx].watch = ctx->tcp_conn_watch[path_idx];
        ctx->tcp_recv_args[path_idx].cancel = ctx->tcp_conn_cancel[path_idx];
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "tcp_recv_thread[service_id=%" PRId64 " path=%d]: starting",
               ctx->service.service_id, path_idx);

    if (cplat_thread_create(&ctx->recv_thread[path_idx], tcp_recv_thread_func, &ctx->tcp_recv_args[path_idx]) !=
        CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->running[path_idx], 0, CPLAT_MEMORY_ORDER_RELEASE);
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "tcp_recv_thread[service_id=%" PRId64 " path=%d]: thread create failed",
                   ctx->service.service_id, path_idx);

        /* cplat のスレッド生成失敗には、porter の分類へ変換できる詳細コードがない。 */
        return POTR_ERR_UNKNOWN;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_tcp_recv_thread_stop(potr_context *ctx, int path_idx)
{
    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH)
    {
        return;
    }

    cplat_atomic_store_i32(&ctx->running[path_idx], 0, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_tcp_conn_request_close(ctx, path_idx, 0U);

    if (ctx->recv_thread[path_idx] != NULL)
    {
        cplat_thread_join(ctx->recv_thread[path_idx], cplat_timespan_infinity());

        ctx->recv_thread[path_idx] = NULL;
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_recv_release_held(potr_context *ctx, potr_internal_peer_context *peer)
{
    thread_recv_slot peer_slot;

    thread_recv_slot_init_peer(&peer_slot, ctx, peer);
    thread_recv_window_release_held(&peer_slot);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_recv_report_oversized(potr_context *ctx, int path_idx, const uint8_t *wire,
                                         const cplat_ipv4_endpoint *sender)
{
    potr_packet pkt;
    uint16_t payload_nbo;
    size_t payload_size;
    uint64_t count;
    char ip_str[CPLAT_IPV4_ADDR_TEXT_SIZE] = "unknown";
    unsigned int port = 0U;

    memcpy(&payload_nbo, wire + POTR_PACKET_PAYLOAD_SIZE_OFFSET, sizeof(payload_nbo));
    payload_size = cplat_ntoh16(payload_nbo);

    /* ヘッダーが示す長さは収まるのに、データグラムが長い場合も、長さの不整合として扱う。 */
    if (potr_internal_packet_parse(&pkt, wire, POTR_PACKET_HEADER_SIZE + payload_size) != POTR_OK ||
        payload_size <= ctx->recv_payload_capacity)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire, POTR_PACKET_HEADER_SIZE + payload_size, NULL, sender,
                                       (int)POTR_TRACE_DISCARD_MALFORMED);
        return;
    }

    if (pkt.service_id != ctx->service.service_id)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire, POTR_PACKET_HEADER_SIZE + payload_size, &pkt, sender,
                                       (int)POTR_TRACE_DISCARD_SERVICE_MISMATCH);
        return;
    }

    potr_internal_trace_point_recv(ctx, path_idx, wire, POTR_PACKET_HEADER_SIZE + payload_size, &pkt, sender,
                                   (int)POTR_TRACE_DISCARD_TOO_LARGE);

    /* 続けて届いても出力があふれないよう、件数が 2 のべき乗に達したときだけ警告する。 */
    count = cplat_atomic_fetch_add_u64(&ctx->oversized_count, 1U, CPLAT_MEMORY_ORDER_RELAXED) + 1U;
    if ((count & (count - 1U)) != 0U)
    {
        return;
    }

    if (sender != NULL)
    {
        /* 失敗しても警告の表示だけに影響するため、戻り値は明示的に破棄する。 */
        (void)cplat_ipv4_to_string(sender->address, ip_str, sizeof(ip_str), NULL);
        port = cplat_ntoh16(sender->port);
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
               "recv[service_id=%" PRId64 "]: path=%d packet too large, dropping (payload=%zu receivable=%u src=%s:%u"
               " count=%" PRIu64 "); check max_payload on both ends",
               ctx->service.service_id, path_idx, payload_size, (unsigned)ctx->recv_payload_capacity, ip_str, port,
               count);
}

/*
 * 片方向 UDP の REPORT と NACK は複数の返送元から届く。
 * 認証済みの送信元セッションごとに記録を保持し、返送元同士の通番とセッションを混同しない。
 * 単一の UDP 受信スレッドからだけ呼び出す。
 */
static int check_service_replay(potr_context *ctx, const potr_packet *packet, const uint8_t *wire_header)
{
    int result;

    if (is_oneway_udp_sender(ctx->service.type, ctx->role))
    {
        if (is_raw_type(ctx->service.type))
        {
            return POTR_OK;
        }

        potr_internal_path_group_result selection;
        int ret = potr_internal_path_group_select(ctx, NULL, &selection);

        if (ret != POTR_OK)
        {
            return ret;
        }

        /* 受け取らない種別と形式の正しくないパケットで、受信者の管理表を変えないよう、登録より先に調べる。 */
        if (!oneway_sender_accepts(ctx, packet))
        {
            return POTR_ERR_PROTOCOL;
        }

        /* 到着前に期限切れを反映し、途絶を挟んだ回復を連続到達として数えません。 */
        return potr_internal_receiver_accept(ctx, packet, wire_header);
    }

    if (ctx->service.encrypt_enabled && !ctx->peer_session_known)
    {
        potr_internal_replay_window_prepare(&ctx->replay_window, packet);
    }

    result = thread_recv_replay_packet(&ctx->replay_window, packet, wire_header);

    /* 記録したパケットを再び送られて、鍵を失ったことの検出が延びないよう、再送攻撃の検査に合格してから記録する。 */
    if (result == POTR_OK && ctx->service.auth == POTR_AUTH_CERT &&
        packet->key_number != POTR_INTERNAL_GROUP_KEY_NUMBER_NONE)
    {
        potr_internal_certificate_note_group_key(ctx, packet->key_number, 1);
    }

    return result;
}

/*
 * 片方向 UDP の送信者が受け取る種別 (受信報告、フロー制御、NACK) で、形式も正しければ 1、それ以外は 0 を返す。
 * まだ使っていない送出番号を示す NACK は、形式が正しくないものとして扱う。
 * RAW の送信者は、どの種別も受け取らない。
 */
static int oneway_sender_accepts(potr_context *ctx, const potr_packet *pkt)
{
    potr_internal_u128 accepted_counter;

    if (is_raw_type(ctx->service.type))
    {
        return 0;
    }

    if (pkt->flags == POTR_FLAG_REPORT)
    {
        return receiver_report_is_well_formed(pkt);
    }

    if (pkt->flags == POTR_FLAG_FLOW_CONTROL)
    {
        return thread_recv_accepts_flow_control(ctx->service.type, ctx->role, pkt);
    }

    /* 番号は、再送の判定で改めて求めるため、ここでは使わない。 */
    return pkt->flags == POTR_FLAG_NACK &&
           potr_internal_tx_session_resolve_nack(&ctx->tx_session, pkt, &accepted_counter) == POTR_OK;
}

/*
 * check_service_replay() の結果 result から、破棄したパケットの記録に残す理由を求める。
 * 片方向 UDP の送信者は、種別と形式の検査、受信者の登録、リプレイの検査を続けて行うため、結果で区別する。
 */
static int service_discard_reason(potr_context *ctx, const potr_packet *pkt, int result)
{
    if (is_oneway_udp_sender(ctx->service.type, ctx->role))
    {
        if (result == POTR_ERR_FULL)
        {
            return (int)POTR_TRACE_DISCARD_PEER_LIMIT;
        }

        /* メモリの確保と時計の読み取りの失敗である。 */
        if (result == POTR_ERR_OUT_OF_MEMORY || result == POTR_ERR_IO)
        {
            return (int)POTR_TRACE_DISCARD_RESOURCE;
        }

        if (!oneway_sender_accepts(ctx, pkt))
        {
            return (int)POTR_TRACE_DISCARD_MALFORMED;
        }
    }

    return (int)POTR_TRACE_DISCARD_REPLAY;
}

/*
 * ヘッダーのメンバー ID が名簿にあり、送信元がその経路のアドレスまたは範囲に一致するメンバーを返す。
 * 一致しなければ NULL を返す。
 */
static const potr_internal_group_member *group_match_sender(const potr_context *ctx, const potr_packet *pkt,
                                                            const cplat_ipv4_endpoint *sender_addr, int path_idx)
{
    size_t m;

    if (ctx == NULL || pkt == NULL || sender_addr == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH ||
        pkt->member_id == 0U || ctx->group_members == NULL)
    {
        return NULL;
    }

    for (m = 0U; m < ctx->group_member_count; m++)
    {
        const potr_internal_group_member *member = &ctx->group_members[m];

        if (member->member_id != pkt->member_id)
        {
            continue;
        }

        if (member->path_present[path_idx] == 0U)
        {
            return NULL;
        }

        if (potr_internal_ipv4_range_contains(&member->path_range[path_idx], sender_addr->address) != 0)
        {
            return member;
        }

        return NULL;
    }

    return NULL;
}

/* 自局が送ったパケットが戻ったものなら 1、それ以外は 0 を返す。 */
static int group_is_self_packet(const potr_context *ctx, const potr_packet *pkt)
{
    cplat_utc_time pkt_ts;

    if (pkt->member_id != ctx->self_member_id || pkt->session_id != ctx->session_id)
    {
        return 0;
    }

    session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, &pkt_ts);

    return session_ts_compare(&pkt_ts, &ctx->session_ts) == 0;
}

/*
 * 自局と送信者がともに範囲のメンバーに属するなら 1、それ以外は 0 を返す。
 * 範囲の端局どうしは、メンバー ID が同じでも違っても通信相手にならない。
 */
static int group_is_range_pair(const potr_context *ctx, const potr_internal_group_member *member)
{
    if (ctx->group_self_index < 0 || (size_t)ctx->group_self_index >= ctx->group_member_count)
    {
        return 0;
    }

    return ctx->group_members[ctx->group_self_index].is_range != 0 && member->is_range != 0;
}

/*
 * 認証の前に、解放したセッションの記録に残した最大の完全な番号を、記録を変更せずに求める。
 * 受け入れられるパケットの番号は記録より大きいため、記録の番号を完全な番号の復元の起点にする。
 * 記録があれば 1、なければ 0 を返す。
 */
static int group_peek_released_record(const potr_context *ctx, uint32_t member_id, uint32_t session_id,
                                      const cplat_utc_time *session_ts, potr_internal_u128 *max_counter_out)
{
    int i;

    if (ctx->group_released == NULL)
    {
        return 0;
    }

    for (i = 0; i < ctx->max_peers; i++)
    {
        const potr_internal_released_session_entry *e = &ctx->group_released[i];

        if (e->active != 0 && e->member_id == member_id &&
            group_compare_session(e->session_id, &e->session_ts, session_id, session_ts) == 0)
        {
            *max_counter_out = e->max_counter;
            return 1;
        }
    }

    return 0;
}

/*
 * 受信したパケットの認証を検証し、復号する。ピア、窓、記録の状態は変更しない。
 * ヘッダーの送出番号とそこから求めた世代は、認証タグの照合に合格するまで偽造できる値である。照合の前に
 * 最大の番号や窓へ反映すると、大きい番号を書いた偽のパケット 1 個で窓が先へ進み、正しい相手のパケットを
 * 古いものとして破棄し続ける。このため、番号は照合に使う鍵の導出だけに使い、受信の状態は照合の後で更新する。
 * 認証タグを照合して一致しなかった場合だけ、auth_failed_out に 1 を返す。
 */
static int group_auth_packet(potr_context *ctx, potr_packet *pkt, const uint8_t *wire_hdr,
                             potr_internal_peer_context *auth_peer, int has_record, potr_internal_u128 record_max,
                             potr_internal_u128 *full_counter_out, int *auth_failed_out)
{
    uint8_t dummy[1];
    uint8_t *plaintext = ctx->recv_crypto_buf;
    size_t capacity = ctx->recv_payload_capacity;
    uint8_t base_secret[POTR_CRYPTO_KEY_SIZE] = {0};
    uint8_t derived_key[POTR_CRYPTO_KEY_SIZE] = {0};
    const uint8_t *key = NULL;
    potr_internal_u128 expected = {0U, 0U};
    potr_internal_u128 full_counter = {0U, 0U};
    potr_internal_u128 generation;
    int ret;

    *auth_failed_out = 0;

    if (auth_peer != NULL && auth_peer->peer_session_known != 0 && auth_peer->replay_window.known != 0)
    {
        expected = potr_internal_replay_window_expected(&auth_peer->replay_window, pkt);
    }
    else if (has_record != 0)
    {
        const potr_internal_u128 one = {0U, 1U};
        const potr_internal_u128 u128_max = {UINT64_MAX, UINT64_MAX};

        expected = record_max;

        if (potr_internal_u128_compare(record_max, u128_max) != 0)
        {
            expected = potr_internal_u128_add(record_max, one);
        }
    }

    full_counter = potr_internal_u128_reconstruct(expected, pkt->tx_counter_high, pkt->tx_counter);
    *full_counter_out = full_counter;
    generation = potr_internal_u128_key_generation(full_counter);

    if (ctx->service.auth == POTR_AUTH_CERT)
    {
        cplat_utc_time pkt_ts;
        int stopped = 0;

        if (!(pkt->flags & POTR_FLAG_ENCRYPTED) || auth_peer == NULL)
        {
            return POTR_ERR_PROTOCOL;
        }

        /* 鍵を確立したセッションと違うパケットは照合できないため、照合せず、認証の失敗としても数えない。 */
        session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, &pkt_ts);

        if (auth_peer->peer_session_known == 0 ||
            group_compare_session(pkt->session_id, &pkt_ts, auth_peer->peer_session_id, &auth_peer->peer_session_ts) !=
                0)
        {
            return POTR_ERR_PROTOCOL;
        }

        cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());

        if (auth_peer->certificate.established != 0)
        {
            stopped = potr_internal_auth_failure_is_stopped(&auth_peer->certificate.auth_failures);
            memcpy(base_secret, auth_peer->certificate.receive_key, POTR_CRYPTO_KEY_SIZE);
        }
        else
        {
            cplat_local_lock_unlock(ctx->certificate_mutex);
            return POTR_ERR_DISCONNECTED;
        }

        cplat_local_lock_unlock(ctx->certificate_mutex);

        if (stopped != 0)
        {
            return POTR_ERR_PROTOCOL;
        }

        ret = potr_internal_cert_derive_session_key(
            base_secret, pkt->service_id, pkt->member_id, pkt->session_tv_sec, pkt->session_tv_nsec, pkt->session_id,
            POTR_INTERNAL_PSK_DEST_UNICAST, ctx->self_member_id, generation, derived_key);
        cplat_secure_zero(base_secret, sizeof(base_secret));

        if (ret != POTR_OK)
        {
            cplat_secure_zero(derived_key, sizeof(derived_key));
            return ret;
        }

        key = derived_key;
    }
    else if (ctx->service.encrypt_enabled || (pkt->flags & POTR_FLAG_ENCRYPTED))
    {
        if (potr_internal_auth_failure_is_stopped(&ctx->auth_failures) != 0)
        {
            return POTR_ERR_PROTOCOL;
        }

        ret = potr_internal_psk_derive_session_key(
            ctx->service.encrypt_key, pkt->service_id, pkt->member_id, pkt->session_tv_sec, pkt->session_tv_nsec,
            pkt->session_id, POTR_INTERNAL_PSK_DEST_UNICAST, ctx->self_member_id, generation, derived_key);
        if (ret != POTR_OK)
        {
            cplat_secure_zero(derived_key, sizeof(derived_key));
            return ret;
        }

        key = derived_key;
    }

    if (!(pkt->flags & (POTR_FLAG_DATA | POTR_FLAG_NACK | POTR_FLAG_PING | POTR_FLAG_REPORT | POTR_FLAG_FLOW_CONTROL)))
    {
        plaintext = dummy;
        capacity = sizeof(dummy);
    }

    ret = potr_internal_packet_open_ex(pkt, wire_hdr, key, plaintext, capacity, auth_failed_out);
    cplat_secure_zero(derived_key, sizeof(derived_key));

    return ret;
}

static void group_handle_packet(potr_context *ctx, potr_packet *pkt, const uint8_t *wire_hdr, size_t wire_size,
                                const potr_internal_group_member *member, const cplat_ipv4_endpoint *sender_addr,
                                int path_idx)
{
    cplat_monotonic_time now = {0, 0};
    cplat_utc_time pkt_ts;
    potr_internal_peer_context *peer = NULL;
    potr_internal_peer_context *auth_peer = NULL;
    potr_internal_released_session_entry released_entry;
    potr_internal_u128 record_max = {0U, 0U};
    potr_internal_u128 full_counter = {0U, 0U};
    const potr_internal_u128 *record_counter = NULL;
    uint16_t wire_flags = 0U;
    int is_encrypted;
    int has_record = 0;
    int auth_failed = 0;
    int is_new_session = 0;
    int is_peer_limit = 0;
    int was_alive;
    int trace_result = (int)POTR_TRACE_RESULT_OK;
    int ret;
    thread_recv_slot peer_slot;

    (void)cplat_monotonic_time_now(&now);
    session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, &pkt_ts);
    memcpy(&wire_flags, wire_hdr + POTR_PACKET_FLAGS_OFFSET, sizeof(wire_flags));
    is_encrypted = ((cplat_ntoh16(wire_flags) & POTR_FLAG_ENCRYPTED) != 0U);

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    /* 認証で期待する番号を求めるための既存ピア検索 (状態は変更しない)。 */
    if (member->is_range == 0)
    {
        auth_peer = potr_internal_peer_find_group_fixed(ctx, pkt->member_id);
    }
    else
    {
        auth_peer = potr_internal_peer_find_group_by_session(ctx, pkt->member_id, pkt->session_id, &pkt_ts);
        if (auth_peer == NULL)
        {
            has_record = group_peek_released_record(ctx, pkt->member_id, pkt->session_id, &pkt_ts, &record_max);
        }
    }

    if (potr_internal_block_rejects_packet(ctx, pkt, path_idx, sender_addr->address, auth_peer != NULL))
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                       (int)POTR_TRACE_DISCARD_BLOCKED);
        cplat_local_lock_unlock(ctx->peers_mutex);
        return;
    }

    /* 認証を検証する。失敗した受信で枠を使わないよう、枠と受信の状態を確保する前に行う。 */
    ret = group_auth_packet(ctx, pkt, wire_hdr, auth_peer, has_record, record_max, &full_counter, &auth_failed);
    if (ret != POTR_OK)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                       thread_recv_authentication_discard_reason(pkt, ret));

        if (auth_failed != 0)
        {
            if (ctx->service.auth == POTR_AUTH_CERT && auth_peer != NULL)
            {
                potr_internal_auth_fail_action action;

                cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
                action = potr_internal_auth_failure_record(&auth_peer->certificate.auth_failures, "cert",
                                                           ctx->service.service_id);
                cplat_local_lock_unlock(ctx->certificate_mutex);

                if (action == POTR_INTERNAL_AUTH_FAIL_STOPPED)
                {
                    potr_internal_recv_release_held(ctx, auth_peer);
                    thread_recv_disconnect_peer_all_paths(ctx, auth_peer);
                    fill_path_ping_state(auth_peer->path_ping_state, POTR_PING_STATE_UNDEFINED, POTR_MAX_PATH);
                    memset((void *)auth_peer->remote_path_ping_state, 0, sizeof(auth_peer->remote_path_ping_state));
                    potr_internal_optional_monotonic_time_clear(&auth_peer->last_recv_at);
                    auth_peer->send_drop_epoch++;

                    if (auth_peer->is_fixed != 0)
                    {
                        potr_internal_group_mark_fixed_released(ctx, auth_peer, POTR_INTERNAL_RELEASED_EXPIRED, now);
                        potr_internal_peer_release_recv_state(auth_peer);
                        cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
                        potr_internal_certificate_state_dispose(&auth_peer->certificate);
                        cplat_local_lock_unlock(ctx->certificate_mutex);
                    }
                    else
                    {
                        if (auth_peer->peer_session_known != 0)
                        {
                            potr_internal_group_record_released_session(
                                ctx, POTR_INTERNAL_RELEASED_EXPIRED, auth_peer->member_id, auth_peer->peer_session_id,
                                &auth_peer->peer_session_ts, auth_peer->replay_window.highest, now);
                        }

                        potr_internal_peer_free(ctx, auth_peer);
                    }
                }
            }
            else if (ctx->service.auth == POTR_AUTH_PSK && ctx->service.encrypt_enabled != 0)
            {
                if (potr_internal_auth_failure_record(&ctx->auth_failures, "psk", ctx->service.service_id) ==
                    POTR_INTERNAL_AUTH_FAIL_STOPPED)
                {
                    int pi;

                    cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_DISCONNECTED, CPLAT_MEMORY_ORDER_RELEASE);
                    potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_DISCONNECTED);

                    for (pi = 0; pi < ctx->max_peers; pi++)
                    {
                        if (ctx->peers[pi].active)
                        {
                            potr_internal_recv_release_held(ctx, &ctx->peers[pi]);
                            thread_recv_disconnect_peer_all_paths(ctx, &ctx->peers[pi]);
                            ctx->peers[pi].send_drop_epoch++;
                        }
                    }
                }
            }
        }

        cplat_local_lock_unlock(ctx->peers_mutex);
        return;
    }

    if (group_learn_blocked_station(ctx, member, &auth_peer, pkt, &pkt_ts, sender_addr, path_idx, now) != 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                       (int)POTR_TRACE_DISCARD_BLOCKED);
        cplat_local_lock_unlock(ctx->peers_mutex);
        return;
    }

    /*
     * 解放したセッションの記録に一致しないこと。暗号化が無効なら番号を認証できないため、番号は比べない。
     * 偽の大きい番号により、正しい相手を受け入れられなくなるのを防ぐためである。
     * 記録は時間では消えないため、同じセッションの接続中の範囲の端局については、受信のたびに記録を調べない。
     */
    if (is_encrypted != 0)
    {
        record_counter = &full_counter;
    }

    memset(&released_entry, 0, sizeof(released_entry));

    if ((member->is_range == 0 || auth_peer == NULL) &&
        potr_internal_group_check_released_session(ctx, pkt->member_id, pkt->session_id, &pkt_ts, record_counter, now,
                                                   &released_entry) != POTR_OK)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                       (int)POTR_TRACE_DISCARD_SESSION);
        cplat_local_lock_unlock(ctx->peers_mutex);
        return;
    }

    /* 既知のセッションより古くないこと。 */
    if (member->is_range == 0)
    {
        peer = potr_internal_peer_find_group_fixed(ctx, pkt->member_id);
    }
    else
    {
        peer = potr_internal_peer_find_group_by_session(ctx, pkt->member_id, pkt->session_id, &pkt_ts);
        if (peer == NULL && ctx->service.auth != POTR_AUTH_CERT)
        {
            peer = potr_internal_peer_find_group_range_by_learned_addr(ctx, pkt->member_id, path_idx, sender_addr);
        }
    }

    if (peer != NULL && peer->peer_session_known != 0)
    {
        int cmp = group_compare_peer_session(peer, pkt->session_id, &pkt_ts, now);

        if (cmp < 0)
        {
            potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                           (int)POTR_TRACE_DISCARD_SESSION);
            cplat_local_lock_unlock(ctx->peers_mutex);
            return;
        }

        if (cmp > 0)
        {
            is_new_session = 1;
        }
    }

    /* 新しい端局の枠と、受信の状態を確保する。 */
    if (peer == NULL)
    {
        /*
         * 受信をきっかけにピアを作るのは範囲の端局だけである。固定の相手のピアは開いた時点で作る。
         * 証明書方式では、ハンドシェイクの完了時にピアを作る。
         */
        if ((pkt->flags & (POTR_FLAG_PING | POTR_FLAG_DATA)) == 0U || member->is_range == 0 ||
            ctx->service.auth == POTR_AUTH_CERT)
        {
            potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                           (int)POTR_TRACE_DISCARD_SESSION);
            cplat_local_lock_unlock(ctx->peers_mutex);
            return;
        }

        peer = potr_internal_peer_create_group_range(ctx, pkt->member_id, sender_addr, path_idx, &is_peer_limit);
        if (peer == NULL)
        {
            int reason = (int)POTR_TRACE_DISCARD_RESOURCE;

            if (is_peer_limit != 0)
            {
                reason = (int)POTR_TRACE_DISCARD_PEER_LIMIT;
            }

            potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr, reason);
            cplat_local_lock_unlock(ctx->peers_mutex);
            return;
        }

        if (released_entry.active != 0 && is_encrypted != 0)
        {
            potr_internal_replay_window_init_from_released(&peer->replay_window, pkt->session_id, pkt->session_tv_sec,
                                                           pkt->session_tv_nsec, released_entry.max_counter);
        }

        if (group_alloc_recv_state(ctx, peer, sender_addr, path_idx) != POTR_OK)
        {
            potr_internal_peer_free(ctx, peer);
            potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                           (int)POTR_TRACE_DISCARD_RESOURCE);
            cplat_local_lock_unlock(ctx->peers_mutex);
            return;
        }

        peer->peer_session_id = pkt->session_id;
        peer->peer_session_ts = pkt_ts;
        peer->peer_session_known = 1;
    }
    else if ((pkt->flags & (POTR_FLAG_PING | POTR_FLAG_DATA)) != 0U && peer->recv_allocated == 0)
    {
        if (group_alloc_recv_state(ctx, peer, sender_addr, path_idx) != POTR_OK)
        {
            potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                           (int)POTR_TRACE_DISCARD_RESOURCE);
            cplat_local_lock_unlock(ctx->peers_mutex);
            return;
        }
    }

    /* 再送攻撃の検出の窓。暗号化が無効なら番号を認証できないため、働かない。 */
    if (is_encrypted != 0)
    {
        if (is_new_session != 0)
        {
            /* 新セッションの受け入れでは窓を作り直す。 */
            potr_internal_replay_window_prepare(&peer->replay_window, pkt);
        }

        if (potr_internal_replay_window_accept_full(&peer->replay_window, pkt, full_counter) != POTR_OK)
        {
            potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                           (int)POTR_TRACE_DISCARD_REPLAY);
            cplat_local_lock_unlock(ctx->peers_mutex);
            return;
        }
    }

    /* セッションの更新 (より新しいセッションが届いた場合)。 */
    if (is_new_session != 0)
    {
        potr_internal_recv_release_held(ctx, peer);
        thread_recv_disconnect_peer_all_paths(ctx, peer);
        fill_path_ping_state(peer->path_ping_state, POTR_PING_STATE_UNDEFINED, POTR_MAX_PATH);
        memset((void *)peer->remote_path_ping_state, 0, sizeof(peer->remote_path_ping_state));
        peer->send_drop_epoch++;
        peer->released_kind = POTR_INTERNAL_RELEASED_NONE;
        peer->peer_session_id = pkt->session_id;
        peer->peer_session_ts = pkt_ts;
        peer->peer_session_known = 1;

        if (peer->recv_allocated != 0)
        {
            /* 確保済みの受信状態を初期状態へ戻すだけで再確保が起きないため、戻り値は明示的に破棄する。 */
            (void)potr_internal_peer_ensure_recv_state(ctx, peer);
        }
    }
    else
    {
        peer->released_kind = POTR_INTERNAL_RELEASED_NONE;

        if (peer->peer_session_known == 0)
        {
            peer->peer_session_id = pkt->session_id;
            peer->peer_session_ts = pkt_ts;
            peer->peer_session_known = 1;
        }
    }

    /* 範囲の端局のアドレスと経路を更新。 */
    if (peer->is_fixed == 0)
    {
        if (endpoint_is_unset(&peer->dest_addr[path_idx]))
        {
            peer->n_paths++;
        }

        peer->dest_addr[path_idx] = *sender_addr;
        peer->learned_path[path_idx] = 1U;
        peer->learned_addr[path_idx] = *sender_addr;
        peer->blocked_paths = potr_internal_block_peer_paths(ctx, peer);
    }

    /*
     * 相手が受け取れる大きさを取り込む。相手のセッションとの一致を確かめた後で、接続の通知より前である。
     * 取り込んだ値は次の送出から使うため、値が変わったかどうかは使わず、戻り値は明示的に破棄する。
     */
    (void)potr_internal_payload_limit_observe(&peer->payload_limit, &peer->replay_window, pkt, wire_hdr);

    /* GROUP が受け取る種別は、FIN、PING、DATA である。ほかの種別 (NACK、フロー制御など) は、以降の処理でも使わない。 */
    if ((pkt->flags & (POTR_FLAG_FIN | POTR_FLAG_PING | POTR_FLAG_DATA)) == 0U)
    {
        trace_result = (int)POTR_TRACE_DISCARD_MALFORMED;
    }

    potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr, trace_result);
    thread_recv_slot_init_peer(&peer_slot, ctx, peer);

    if ((pkt->flags & POTR_FLAG_FIN) != 0U)
    {
        group_handle_fin(&peer_slot, pkt, path_idx);
        cplat_local_lock_unlock(ctx->peers_mutex);
        return;
    }

    if ((pkt->flags & (POTR_FLAG_PING | POTR_FLAG_DATA)) == 0U || peer->recv_allocated == 0)
    {
        cplat_local_lock_unlock(ctx->peers_mutex);
        return;
    }

    peer->cert_pending_notify = 0;
    was_alive = cplat_atomic_load_i32(&peer->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE);

    /* 再送攻撃の検出で破棄したパケットの通番を基点にしないよう、受信の検査をすべて通った後に基点を決める。 */
    potr_internal_peer_rebase_recv_window(peer, pkt->seq_num);

    /* 直後の thread_recv_sync_path_state() が変化の有無によらず状態を反映するため、戻り値は明示的に破棄する。 */
    (void)thread_recv_update_path_health(&peer_slot, path_idx);
    thread_recv_sync_path_state(&peer_slot);

    if (was_alive == 0)
    {
        /*
         * 新しい相手には、PING を 1 回すぐに返す。返さないと、相手は自局の次の周期の PING が届くまで接続を通知できず、
         * potr_peer_connect() で接続を求めた場合も、監視の間隔だけ待つことになるためである。
         */
        potr_internal_peer_send_ping(ctx, peer);
    }

    if ((pkt->flags & POTR_FLAG_DATA) != 0U)
    {
        /* 戻り値は双方向 UDP で割り込みの PING を要求するかを表し、GROUP では使わないため、明示的に破棄する。 */
        (void)thread_recv_window_accept_outer(&peer_slot, pkt, path_idx);
    }
    else
    {
        thread_recv_window_scan_ping_gap(&peer_slot, pkt, path_idx);
    }

    cplat_local_lock_unlock(ctx->peers_mutex);
}

/*
 * 認証に合格した範囲の端局のパケットから、閉塞の記録にアドレスとセッションを加え、閉塞をピアに反映する。
 * 受信した経路を閉塞している場合は 1、受け入れる場合は 0 を返す。閉塞でピアを解放した場合は、*auth_peer を NULL にする。
 * 呼び出し元は peers_mutex を保持する。
 */
static int group_learn_blocked_station(potr_context *ctx, const potr_internal_group_member *member,
                                       potr_internal_peer_context **auth_peer, const potr_packet *pkt,
                                       const cplat_utc_time *pkt_ts, const cplat_ipv4_endpoint *sender_addr,
                                       int path_idx, cplat_monotonic_time now)
{
    if (member->is_range == 0 || cplat_atomic_load_i32(&ctx->block.active, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        return 0;
    }

    potr_internal_block_learn(ctx, *auth_peer, pkt->member_id, path_idx, sender_addr->address, pkt->session_id, pkt_ts);

    if (*auth_peer != NULL && potr_internal_block_apply_peer(ctx, *auth_peer, now) != 0)
    {
        *auth_peer = NULL;
    }

    return (potr_internal_block_station_paths(ctx, pkt->member_id, sender_addr->address) & (1U << path_idx)) != 0U;
}

/*
 * 証明書方式の鍵の確立のパケットを、解放したセッションの記録とセッションの新旧を検査してから、認証の処理へ渡す。
 * 認証前の仮の枠を使わせないため、枠を確保する前に検査する。
 */
static void group_handle_handshake(potr_context *ctx, potr_packet *pkt, const uint8_t *wire_hdr, size_t wire_size,
                                   const potr_internal_group_member *member, const cplat_ipv4_endpoint *sender_addr,
                                   int path_idx)
{
    potr_internal_peer_context *peer;
    cplat_monotonic_time now;
    cplat_utc_time pkt_ts;
    int rejected = 0;

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                       (int)POTR_TRACE_DISCARD_RESOURCE);
        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
        return;
    }

    session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, &pkt_ts);

    if (potr_internal_block_rejects_packet(ctx, pkt, path_idx, sender_addr->address, 0))
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                       (int)POTR_TRACE_DISCARD_BLOCKED);
        return;
    }

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    if (potr_internal_group_check_released_session(ctx, pkt->member_id, pkt->session_id, &pkt_ts, NULL, now, NULL) !=
        POTR_OK)
    {
        rejected = 1;
    }
    else
    {
        if (member->is_range == 0)
        {
            peer = potr_internal_peer_find_group_fixed(ctx, pkt->member_id);
        }
        else
        {
            peer = potr_internal_peer_find_group_by_session(ctx, pkt->member_id, pkt->session_id, &pkt_ts);
            if (peer == NULL)
            {
                peer = potr_internal_peer_find_group_range_by_learned_addr(ctx, pkt->member_id, path_idx, sender_addr);
            }
        }

        if (peer != NULL && group_compare_peer_session(peer, pkt->session_id, &pkt_ts, now) < 0)
        {
            rejected = 1;
        }
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    if (rejected != 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                       (int)POTR_TRACE_DISCARD_SESSION);
        return;
    }

    /* HANDSHAKE、KEY、KEY_ACK は認証の処理が結果とともに記録し、ここで続ける処理がないため、戻り値は明示的に破棄する。 */
    (void)potr_internal_certificate_receive(ctx, pkt, wire_hdr, sender_addr, path_idx);
}

/* GROUP の相手の受信の状態を確保し、失敗した場合は理由をログへ残す。 */
static int group_alloc_recv_state(potr_context *ctx, potr_internal_peer_context *peer,
                                  const cplat_ipv4_endpoint *sender_addr, int path_idx)
{
    char ip_str[CPLAT_IPV4_ADDR_TEXT_SIZE];
    int ret;

    ret = potr_internal_peer_ensure_recv_state(ctx, peer);
    if (ret == POTR_OK)
    {
        return POTR_OK;
    }

    /* 失敗してもログの表示だけに影響するため、戻り値は明示的に破棄する。 */
    (void)cplat_ipv4_to_string(sender_addr->address, ip_str, sizeof(ip_str), NULL);
    POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
               "group_recv_alloc: service_id=%" PRId64 " member_id=%u path=%d src=%s:%u reason=recv_state_alloc_failed",
               ctx->service.service_id, (unsigned)peer->member_id, path_idx, ip_str,
               (unsigned)cplat_ntoh16(sender_addr->port));

    return ret;
}

/*
 * GROUP の相手から届いた FIN を処理する。
 * 目標通番までの DATA が届いていなければ FIN を保留し、残りの DATA の到着か、欠番の待機期限を待つ。
 * 受信ウィンドウの基点が決まっていない場合は、待つ対象の DATA が分からないため、保留せずに切断する。
 */
static void group_handle_fin(thread_recv_slot *slot, const potr_packet *pkt, int path_idx)
{
    uint32_t fin_target_seq = pkt->ack_num;

    if (slot->peer->recv_allocated != 0 && slot->peer->recv_rebase == POTR_INTERNAL_RECV_REBASE_NONE &&
        thread_recv_fin_on_packet(slot, pkt, &fin_target_seq) == THREAD_RECV_FIN_PENDING)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " FIN pending (waiting for seq=%u)",
                   slot->ctx->service.service_id, slot->peer_id, (unsigned)fin_target_seq);
        thread_recv_window_wait_fin_target(slot, path_idx);
        return;
    }

    thread_recv_fin_fire(slot, fin_target_seq);
}

/* deadline までの残りを、受信待ちの上限へ反映する。 */
static void limit_wait_until(cplat_monotonic_time deadline, cplat_monotonic_time now, cplat_timespan *wait_interval)
{
    cplat_timespan remaining;
    int order = 0;

    if (cplat_monotonic_time_compare(&deadline, &now, &order) != CPLAT_OK)
    {
        return;
    }

    if (order <= 0)
    {
        *wait_interval = cplat_timespan_zero();
    }
    else if (cplat_monotonic_time_difference(&deadline, &now, &remaining) == CPLAT_OK)
    {
        *wait_interval = timespan_min(*wait_interval, remaining);
    }
}

/*
 * 欠番を待つ期限、再送を求め直す時刻、再送を待つ期限までの残りを、受信待ちの上限へ反映する。
 * 待っている欠番がなければ何もしない。待つ間だけ短縮することで、欠番がない間に、待つ時間ごとの空の周回を起こさない。
 */
static void limit_wait_by_gap(const potr_internal_recv_gap *gap, cplat_timespan *wait_interval)
{
    cplat_monotonic_time now;

    if ((gap->pending == 0 && gap->resend_wait.is_waiting == 0) || cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return;
    }

    if (gap->pending != 0)
    {
        limit_wait_until(gap->deadline, now, wait_interval);
    }

    if (gap->resend_wait.is_waiting != 0)
    {
        limit_wait_until(gap->resend_wait.retry_at, now, wait_interval);
        limit_wait_until(gap->resend_wait.deadline, now, wait_interval);
    }
}

/*
 * 欠番を待つ期限と、再送を待つ期限を判定し、期限を過ぎた欠番を処理する。残った欠番の期限を、受信待ちの上限へ反映する。
 * 受信が続く間も期限を守るため、受信待ちの結果によらず周回ごとに呼ぶ。
 * RAW で欠番を待たない設定では、どちらの期限もないため、何もしない。
 */
static void check_gap_timeouts(potr_context *ctx, thread_recv_slot *svc_slot, cplat_timespan *wait_interval)
{
    int state_changed = 0;
    int i;

    if (is_raw_type(ctx->service.type) && cplat_timespan_is_zero(ctx->reorder_wait))
    {
        return;
    }

    if (!ctx->is_multi_peer)
    {
        if (!cplat_timespan_is_zero(ctx->reorder_wait))
        {
            thread_recv_window_check_reorder_timeout(svc_slot);
        }

        state_changed = thread_recv_window_check_resend_timeout(svc_slot);
        limit_wait_by_gap(&ctx->recv_gap, wait_interval);

        if (state_changed != 0)
        {
            thread_recv_wake_udp_interrupt_ping(ctx, state_changed);
        }

        return;
    }

    if (cplat_timespan_is_zero(ctx->reorder_wait) && ctx->may_await_resend == 0)
    {
        /* どの相手についても待っていないため、peers_mutex を取らない。 */
        return;
    }

    ctx->may_await_resend = 0;

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    for (i = 0; i < ctx->max_peers; i++)
    {
        thread_recv_slot peer_slot;

        if (!ctx->peers[i].active ||
            (ctx->peers[i].recv_gap.pending == 0 && ctx->peers[i].recv_gap.resend_wait.is_waiting == 0))
        {
            continue;
        }

        thread_recv_slot_init_peer(&peer_slot, ctx, &ctx->peers[i]);
        thread_recv_window_check_reorder_timeout(&peer_slot);

        if (ctx->peers[i].active && ctx->peers[i].recv_gap.resend_wait.is_waiting != 0)
        {
            state_changed |= thread_recv_window_check_resend_timeout(&peer_slot);
        }

        /* FIN を終えた相手は、欠番の待機が初期化されているか、使用中でない。 */
        if (ctx->peers[i].active)
        {
            limit_wait_by_gap(&ctx->peers[i].recv_gap, wait_interval);
            ctx->may_await_resend |= ctx->peers[i].recv_gap.resend_wait.is_waiting;
        }
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    if (state_changed != 0)
    {
        thread_recv_wake_udp_interrupt_ping(ctx, state_changed);
    }
}

/* 経路のソケットが空になったことを、読み終えた位置へ反映する。 */
static void note_backlog_emptied(potr_context *ctx, int path_idx)
{
    if (ctx->recv_backlog_read[path_idx] < ctx->recv_backlog_end[path_idx])
    {
        ctx->recv_backlog_read[path_idx] = ctx->recv_backlog_end[path_idx];
    }
}

/*
 * N:1 モード: 受信パケットをピアごとにディスパッチして処理する。
 * wire_hdr は認証検証用の受信 wire 先頭 (ヘッダー部)、wire_size は受信したデータグラムの長さ。
 * 受信検証の結果が決まった時点 (破棄する直前、または振り分け先での判定後) に、通信記録へ 1 件渡す。
 */
static void n1_handle_packet(potr_context *ctx, potr_packet *pkt, const uint8_t *wire_hdr, size_t wire_size,
                             const cplat_ipv4_endpoint *sender_addr, int path_idx)
{
    potr_internal_peer_context *peer = NULL;
    int is_new_peer = 0;
    int discard_reason = (int)POTR_TRACE_DISCARD_SESSION;
    int auth_result;
    thread_recv_slot peer_slot;

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    auth_result = thread_recv_authenticate_packet(ctx, pkt, wire_hdr, "recv", -1);
    if (auth_result != POTR_OK)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                       thread_recv_authentication_discard_reason(pkt, auth_result));

        if (potr_internal_auth_failure_is_stopped(&ctx->auth_failures) != 0)
        {
            int i;

            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_DISCONNECTED, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_DISCONNECTED);

            for (i = 0; i < ctx->max_peers; i++)
            {
                if (ctx->peers[i].active)
                {
                    thread_recv_disconnect_peer_all_paths(ctx, &ctx->peers[i]);
                    potr_internal_peer_free(ctx, &ctx->peers[i]);
                }
            }
        }
        else if (ctx->service.auth == POTR_AUTH_CERT)
        {
            cplat_utc_time pkt_ts;
            potr_internal_peer_context *failed_peer;

            session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, &pkt_ts);
            failed_peer = potr_internal_peer_find_by_session(ctx, pkt->session_id, &pkt_ts);
            if (failed_peer != NULL &&
                potr_internal_auth_failure_is_stopped(&failed_peer->certificate.auth_failures) != 0)
            {
                thread_recv_disconnect_peer_all_paths(ctx, failed_peer);
                potr_internal_peer_free(ctx, failed_peer);
            }
        }

        cplat_local_lock_unlock(ctx->peers_mutex);
        return;
    }

    /* session_triplet でピアを検索する。 */
    cplat_utc_time pkt_session_ts;
    session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, &pkt_session_ts);
    peer = potr_internal_peer_find_by_session(ctx, pkt->session_id, &pkt_session_ts);

    /* 通知キューの容量超過で切断した相手は、占有量が解除のしきい値を下回るまで、新しいピアとして登録しない。 */
    if (peer == NULL && potr_internal_flow_control_refused(ctx, POTR_PEER_NA, pkt->session_id, &pkt_session_ts) != 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                       (int)POTR_TRACE_DISCARD_REFUSED);
        cplat_local_lock_unlock(ctx->peers_mutex);
        return;
    }

    /* 全体を妨げている遅いピアとして切断したセッションは、受け入れ拒否期間の間、パケットを破棄する。 */
    if (peer == NULL)
    {
        cplat_monotonic_time now;

        if (cplat_monotonic_time_now(&now) == CPLAT_OK &&
            potr_internal_flow_control_slow_peer_rejected_locked(ctx, pkt->session_id, &pkt_session_ts, now) != 0)
        {
            potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                           (int)POTR_TRACE_DISCARD_REFUSED);
            cplat_local_lock_unlock(ctx->peers_mutex);
            return;
        }
    }

    if (peer == NULL)
    {
        if (pkt->flags & POTR_FLAG_PING)
        {
            peer = potr_internal_peer_create(ctx, sender_addr, path_idx);
            if (peer != NULL)
            {
                peer->peer_session_id = pkt->session_id;
                peer->peer_session_ts = pkt_session_ts;
                peer->peer_session_known = 1;

                if (ctx->service.encrypt_enabled)
                {
                    potr_internal_replay_window_prepare(&peer->replay_window, pkt);
                }

                /*
                 * potr_internal_peer_create が同じ window_size と recv_payload_capacity で確保したウィンドウの状態を
                 * リセットするだけで再確保が起きないため、戻り値は明示的に破棄する。
                 */
                (void)potr_internal_window_init(&peer->recv_window, pkt->seq_num, ctx->global.window_size,
                                                ctx->recv_payload_capacity);
                is_new_peer = 1;
            }
            else if (potr_internal_peer_table_is_full(ctx))
            {
                discard_reason = (int)POTR_TRACE_DISCARD_PEER_LIMIT;
            }
            else
            {
                discard_reason = (int)POTR_TRACE_DISCARD_RESOURCE;
            }
        }
        else if (pkt->flags & POTR_FLAG_DATA)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                       "recv[service_id=%" PRId64 "]: drop initial DATA"
                       " from unknown peer session=%u",
                       ctx->service.service_id, pkt->session_id);
        }
    }

    if (peer == NULL)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr, discard_reason);
        cplat_local_lock_unlock(ctx->peers_mutex);
        return; /* max_peers 超過、資源の不足、または初回受理対象外 */
    }

    if (thread_recv_replay_packet(&peer->replay_window, pkt, wire_hdr) != POTR_OK)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_hdr, wire_size, pkt, sender_addr,
                                       (int)POTR_TRACE_DISCARD_REPLAY);
        cplat_local_lock_unlock(ctx->peers_mutex);
        return;
    }

    thread_recv_slot_init_peer(&peer_slot, ctx, peer);

    if (is_new_peer)
    {
        POTR_TRACE(
            CPLAT_TRACE_LEVEL_INFO,
            "recv[service_id=%" PRId64 "]: new peer=%" PRIu64 " from %u.%u.%u.%u:%u (CONNECTED pending PING+NORMAL)",
            ctx->service.service_id, peer->peer_id, (unsigned)((cplat_ntoh32(sender_addr->address) >> 24) & 0xFF),
            (unsigned)((cplat_ntoh32(sender_addr->address) >> 16) & 0xFF),
            (unsigned)((cplat_ntoh32(sender_addr->address) >> 8) & 0xFF),
            (unsigned)(cplat_ntoh32(sender_addr->address) & 0xFF), (unsigned)cplat_ntoh16(sender_addr->port));
    }

    {
        int state_changed = thread_recv_dispatch_packet(&peer_slot, pkt, path_idx, sender_addr, wire_hdr, wire_size);

        if (peer_slot.peer != NULL && peer_slot.peer->active &&
            cplat_atomic_load_i32(&peer_slot.peer->tx_session.exhausted, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            potr_internal_peer_context *peer_to_free = peer_slot.peer;

            thread_recv_disconnect_peer_all_paths(ctx, peer_to_free);
            potr_internal_peer_free(ctx, peer_to_free);
            peer_slot.peer = NULL;
        }

        cplat_local_lock_unlock(ctx->peers_mutex);

        thread_recv_wake_udp_interrupt_ping(ctx, state_changed);
    }
}

/* 片方向の送信者が受ける REPORT、フロー制御、NACK を扱う。 */
static void sender_handle_packet(thread_recv_slot *slot, const potr_packet *pkt)
{
    potr_context *ctx = slot->ctx;

    if (is_raw_type(ctx->service.type))
    {
        return;
    }

    if (pkt->flags == POTR_FLAG_REPORT)
    {
        potr_internal_path_group_result selection;

        /*
         * REPORT の反映でグループの状態を更新する目的だけで呼び、失敗 (時計の取得の失敗) は次の送信の経路選択が
         * 検出するため、戻り値は明示的に破棄する。
         */
        (void)potr_internal_path_group_select(ctx, NULL, &selection);

        /* 活動中の受信者数が変わると、一対多の抑制の判定が変わりうるため、送信スレッドへ判定し直させる。 */
        potr_internal_send_queue_wake_flow(&ctx->send_queue);
        return;
    }

    /*
     * 片方向 UDP の送信者は、check_service_replay() が受信者の管理表へ抑制の要求の期限を反映済みである。
     * 送信スレッドへ、抑制の判定をし直させる。
     */
    if (pkt->flags == POTR_FLAG_FLOW_CONTROL)
    {
        cplat_atomic_store_i32(&ctx->flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_wake_flow(&ctx->send_queue);
        return;
    }

    thread_recv_window_on_nack(slot, pkt);
}

/* 受信スレッド本体 */
static void recv_thread_func(void *arg)
{
    potr_context *ctx = (potr_context *)arg;
    uint8_t *buf = ctx->recv_buf; /* max_datagram + 1 [byte] */
    const size_t max_datagram = POTR_PACKET_HEADER_SIZE + (size_t)ctx->recv_payload_capacity;
    potr_packet pkt;
    cplat_timespan poll_interval;
    thread_recv_slot svc_slot; /* 1:1 モード用スロット (フィールド位置は不変のため 1 回だけ構成) */
    const cplat_timespan minimum_poll = {0, (int64_t)POTR_RECV_POLL_MIN_MS * 1000000LL};
    const cplat_timespan unmonitored_poll = {0, (int64_t)POTR_RECV_POLL_UNMONITORED_MS * 1000000LL};

    thread_recv_slot_init_ctx(&svc_slot, ctx);

    if (type_receives_udp_data(ctx->service.type, ctx->role) &&
        ctx->health_timeout.control == POTR_TIME_CONTROL_VALUE && !cplat_timespan_is_zero(ctx->health_timeout.value))
    {
        if (timespan_divide_positive(ctx->health_timeout.value, POTR_RECV_POLL_HEALTH_TIMEOUT_DIVISOR,
                                     &poll_interval) != CPLAT_OK)
        {
            poll_interval = minimum_poll;
        }

        poll_interval = timespan_min(poll_interval, minimum_poll);
    }
    else
    {
        poll_interval = unmonitored_poll;
    }

    while (cplat_atomic_load_i32(&ctx->running[0], CPLAT_MEMORY_ORDER_ACQUIRE) != 0 &&
           cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) == POTR_OK)
    {
        unsigned char ready[POTR_MAX_PATH];
        cplat_error detail;
        int poll_result;
        int i;

        cplat_monotonic_time now;
        cplat_timespan wait_interval = poll_interval;
        int is_blocked;

        if (cplat_monotonic_time_now(&now) != CPLAT_OK)
        {
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
            break;
        }

        thread_recv_block_apply(&svc_slot);

        /* サービス全体の閉塞中は何も送らないため、受信報告とフロー制御の周期の処理を行わない。 */
        is_blocked = potr_internal_block_is_service_blocked(ctx);

        /*
         * 欠番を待つ期限と、再送を待つ期限は、監視の期限より先に判定する。両方の期限が過ぎている場合に、待たせていたデータを
         * 渡してから、監視の期限切れを扱うためである。
         */
        if (type_receives_udp_data(ctx->service.type, ctx->role))
        {
            check_gap_timeouts(ctx, &svc_slot, &wait_interval);
        }

        if (ctx->is_multi_peer)
        {
            potr_internal_optional_monotonic_time slow_next;
            cplat_timespan until_slow;
            int order = 0;

            if (is_group_type(ctx->service.type))
            {
                /* 新しく開いた経路は、この後の受信待ちから使い始めるため、戻り値は明示的に破棄する。 */
                (void)api_group_retry_unbound_paths(ctx, now);
            }

            thread_recv_health_check_peers(ctx);
            slow_next = thread_recv_health_check_slow_peers(ctx, now);
            if (potr_internal_optional_monotonic_time_is_set(&slow_next) &&
                cplat_monotonic_time_compare(&slow_next.value, &now, &order) == CPLAT_OK && order > 0 &&
                cplat_monotonic_time_difference(&slow_next.value, &now, &until_slow) == CPLAT_OK)
            {
                wait_interval = timespan_min(wait_interval, until_slow);
            }
        }
        else if (type_receives_udp_data(ctx->service.type, ctx->role))
        {
            thread_recv_health_check_service(&svc_slot);
        }

        if (ctx->is_awaiting_health_backlog != 0)
        {
            /* 届いているデータグラムを読み終えた時点で、待たずに期限切れを判定する。 */
            wait_interval = cplat_timespan_zero();
        }

        potr_internal_certificate_tick(ctx, now);

        if (ctx->service.auth == POTR_AUTH_CERT)
        {
            const cplat_timespan certificate_poll = {0, (int64_t)POTR_RECV_POLL_CERT_MS * 1000000LL};
            wait_interval = timespan_min(wait_interval, certificate_poll);
        }

        cplat_monotonic_time report_now = {0, 0};
        int report_ret;

        if (cplat_monotonic_time_now(&report_now) != CPLAT_OK)
        {
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
            break;
        }

        report_ret = POTR_OK;

        if (is_blocked == 0)
        {
            report_ret = thread_recv_report_tick(ctx, report_now);
        }

        if (report_ret != POTR_OK)
        {
            cplat_atomic_store_i32(&ctx->fatal_error, report_ret, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, report_ret);
            break;
        }

        if (potr_internal_optional_monotonic_time_is_set(&ctx->next_report_at))
        {
            cplat_timespan report_remaining;
            int report_order = 0;
            if (cplat_monotonic_time_compare(&ctx->next_report_at.value, &report_now, &report_order) == CPLAT_OK &&
                report_order > 0 &&
                cplat_monotonic_time_difference(&ctx->next_report_at.value, &report_now, &report_remaining) == CPLAT_OK)
            {
                wait_interval = timespan_min(wait_interval, report_remaining);
            }
        }

        /*
         * multicast と broadcast の送信者は、監視対象が変わった時点と周期で、監視対象の一覧を受信者へ送出する。
         * 受信報告の処理で監視対象が変わった場合は、受信の処理を終えて次の周回に入ったこの時点で送出する。
         */
        if (is_shared_destination_sender(ctx->service.type, ctx->role) && is_blocked == 0)
        {
            potr_internal_flow_control_monitor_tick(ctx, now);

            if (potr_internal_optional_monotonic_time_is_set(&ctx->flow_monitor_next_at))
            {
                cplat_timespan monitor_remaining;
                int monitor_order = 0;
                if (cplat_monotonic_time_compare(&ctx->flow_monitor_next_at.value, &now, &monitor_order) == CPLAT_OK &&
                    monitor_order > 0 &&
                    cplat_monotonic_time_difference(&ctx->flow_monitor_next_at.value, &now, &monitor_remaining) ==
                        CPLAT_OK)
                {
                    wait_interval = timespan_min(wait_interval, monitor_remaining);
                }
            }
        }

        /* 抑制中に限り、記録の書き出しの停滞を確かめる。停滞していれば抑制が解け、この後の処理が相手へ解除を伝える。 */
        potr_internal_trace_recorder_poll(ctx->trace_recorder);
        potr_internal_flow_control_sync_trace_resource(ctx, now);
        wait_interval = limit_wait_while_trace_suppressing(ctx, wait_interval);

        /* 抑制の要求を再送周期ごとに再送するため、フロー制御が有効な受信側は待ち時間の上限を再送周期にする。 */
        if (ctx->flow_control != NULL && is_blocked == 0)
        {
            potr_internal_flow_control_tick(ctx, now);
            wait_interval = timespan_min(wait_interval, ctx->flow_control_config.request_interval);
        }

        {
            cplat_monotonic_time wait_start = {0};
            cplat_monotonic_time wait_end = {0};
            int track_lag = thread_recv_report_tracks_lag(ctx);
            int has_wait_start = 0;

            if (track_lag != 0)
            {
                ctx->recv_report_wait_loops++;
                has_wait_start = (cplat_monotonic_time_now(&wait_start) == CPLAT_OK);
            }

            poll_result = cplat_socket_watch_wait_readable_multi(ctx->udp_watch, (size_t)ctx->n_path, ctx->recv_cancel,
                                                                 wait_interval, ready, &detail);
            if (poll_result == CPLAT_ERR_CANCELED)
            {
                break;
            }

            if (poll_result == CPLAT_ERR_TIMEOUT)
            {
                if (track_lag != 0)
                {
                    thread_recv_report_reset_consecutive(ctx);
                }

                for (i = 0; i < ctx->n_path; i++)
                {
                    note_backlog_emptied(ctx, i);
                }

                continue;
            }

            if (poll_result != CPLAT_OK)
            {
                if (cplat_atomic_load_i32(&ctx->running[0], CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
                {
                    break;
                }

                POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "recv[service_id=%" PRId64 "]: socket poll failed: rc=%d",
                           ctx->service.service_id, poll_result);
                break;
            }

            if (track_lag != 0)
            {
                int has_wait_end = (cplat_monotonic_time_now(&wait_end) == CPLAT_OK);

                if (has_wait_start == 0 || has_wait_end == 0 ||
                    thread_recv_report_wait_was_immediate(&wait_start, &wait_end) == 0)
                {
                    thread_recv_report_reset_consecutive(ctx);
                }
            }
        }

        for (i = 0; i < ctx->n_path; i++)
        {
            size_t recv_len = 0;
            int recv_result;
            int auth_result;
            int replay_result;

            if (cplat_atomic_load_i32(&ctx->running[0], CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
            {
                break;
            }

            if (ctx->sock[i] == CPLAT_INVALID_SOCKET || ready[i] == 0U)
            {
                note_backlog_emptied(ctx, i);
                continue;
            }

            cplat_ipv4_endpoint sender_addr = {0};

            recv_result = cplat_socket_recvfrom(ctx->sock[i], buf, max_datagram + 1U, &sender_addr, &recv_len, NULL);
            if (recv_result == CPLAT_ERR_WOULD_BLOCK)
            {
                note_backlog_emptied(ctx, i);
                continue;
            }

            ctx->recv_backlog_read[i] += recv_len;

            /*
             * 受信バッファーに入りきらないデータグラムは、Linux では切り詰めて受信し、残りは失われる。
             * Windows では WSAEMSGSIZE で失敗し、バッファーには先頭が入る。このとき送信元は取得できない。
             * see: https://man7.org/linux/man-pages/man7/udp.7.html
             * see: https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-recvfrom
             */
            if (recv_result == CPLAT_ERR_BUFFER_TOO_SMALL)
            {
                potr_internal_recv_report_oversized(ctx, i, buf, NULL);
                continue;
            }

            if (recv_result == CPLAT_OK && recv_len > max_datagram)
            {
                potr_internal_recv_report_oversized(ctx, i, buf, &sender_addr);
                continue;
            }

            if (recv_result != CPLAT_OK)
            {
                if (cplat_atomic_load_i32(&ctx->running[0], CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
                {
                    break;
                }

                POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv[service_id=%" PRId64 "]: recvfrom failed (rc=%d)",
                           ctx->service.service_id, recv_result);
                continue;
            }

            /*
             * データグラムごとに受信結果を 1 件記録する。検証で破棄する場合は破棄の直前に、
             * 送信者側で処理を終える場合はその処理の前に記録する。
             * サービス用と N:1 のピア用のスロットへ渡す場合は、振り分け先で記録する。
             */
            if (recv_len == 0U)
            {
                /* 0 [byte] の UDP データグラムは EOF とせず、パケット長の検査として破棄する。 */
                potr_internal_trace_point_recv(ctx, i, buf, recv_len, NULL, &sender_addr,
                                               (int)POTR_TRACE_DISCARD_MALFORMED);
                continue;
            }

            if (potr_internal_packet_parse(&pkt, buf, recv_len) != POTR_OK)
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv[service_id=%" PRId64 "]: packet parse failed (len=%zu)",
                           ctx->service.service_id, recv_len);
                potr_internal_trace_point_recv(ctx, i, buf, recv_len, NULL, &sender_addr,
                                               (int)POTR_TRACE_DISCARD_MALFORMED);
                continue;
            }

            if (pkt.service_id != ctx->service.service_id)
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                           "recv[service_id=%" PRId64 "]: ignored packet for service_id=%" PRId64 "",
                           ctx->service.service_id, pkt.service_id);
                potr_internal_trace_point_recv(ctx, i, buf, recv_len, &pkt, &sender_addr,
                                               (int)POTR_TRACE_DISCARD_SERVICE_MISMATCH);
                continue;
            }

            /* GROUP: 名簿と送信元を照合し、自局のパケットと範囲の端局どうしを除いてから、相手ごとの処理へ渡す。 */
            if (is_group_type(ctx->service.type))
            {
                const potr_internal_group_member *member = group_match_sender(ctx, &pkt, &sender_addr, i);

                if (member == NULL)
                {
                    potr_internal_trace_point_recv(ctx, i, buf, recv_len, &pkt, &sender_addr,
                                                   (int)POTR_TRACE_DISCARD_SOURCE_MISMATCH);
                    continue;
                }

                if (group_is_self_packet(ctx, &pkt) != 0)
                {
                    potr_internal_trace_point_recv(ctx, i, buf, recv_len, &pkt, &sender_addr,
                                                   (int)POTR_TRACE_DISCARD_SESSION);
                    continue;
                }

                /* 通信相手にならない局のために、認証の処理、仮の枠、ピアの枠を使わない。 */
                if (group_is_range_pair(ctx, member) != 0)
                {
                    potr_internal_trace_point_recv(ctx, i, buf, recv_len, &pkt, &sender_addr,
                                                   (int)POTR_TRACE_DISCARD_SOURCE_MISMATCH);
                    continue;
                }

                if ((pkt.flags & (POTR_FLAG_HANDSHAKE | POTR_FLAG_KEY | POTR_FLAG_KEY_ACK)) != 0U)
                {
                    group_handle_handshake(ctx, &pkt, buf, recv_len, member, &sender_addr, i);
                    continue;
                }

                group_handle_packet(ctx, &pkt, buf, recv_len, member, &sender_addr, i);
                continue;
            }

            if (!thread_recv_check_src_addr(ctx, &sender_addr))
            {
                potr_internal_trace_point_recv(ctx, i, buf, recv_len, &pkt, &sender_addr,
                                               (int)POTR_TRACE_DISCARD_SOURCE_MISMATCH);
                continue;
            }

            /* 閉塞の解除の後に届いたパケットを、閉塞による切断の処理より先に受け入れないよう、パケットごとに確かめる。 */
            thread_recv_block_apply(&svc_slot);

            if ((potr_internal_block_service_paths(ctx) & (1U << i)) != 0U)
            {
                potr_internal_trace_point_recv(ctx, i, buf, recv_len, &pkt, &sender_addr,
                                               (int)POTR_TRACE_DISCARD_BLOCKED);
                continue;
            }

            /* HANDSHAKE、KEY、KEY_ACK は、証明書の処理が結果とともに記録する。 */
            {
                int cert_ret = potr_internal_certificate_receive(ctx, &pkt, buf, &sender_addr, i);

                if (cert_ret == POTR_OK)
                {
                    continue;
                }

                if (cert_ret == POTR_ERR_DISCONNECTED)
                {
                    if (!ctx->is_multi_peer)
                    {
                        thread_recv_window_release_held(&svc_slot);
                        thread_recv_disconnect_service_all_paths(ctx);
                    }

                    continue;
                }
            }

            /* ── N:1 モード: ピアごとにディスパッチ ── */
            if (ctx->is_multi_peer)
            {
                n1_handle_packet(ctx, &pkt, buf, recv_len, &sender_addr, i);
                continue;
            }

            auth_result = thread_recv_authenticate_packet(ctx, &pkt, buf, "recv", -1);
            if (auth_result != POTR_OK)
            {
                potr_internal_trace_point_recv(ctx, i, buf, recv_len, &pkt, &sender_addr,
                                               thread_recv_authentication_discard_reason(&pkt, auth_result));

                if (potr_internal_auth_failure_is_stopped(&ctx->auth_failures) != 0)
                {
                    cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_DISCONNECTED, CPLAT_MEMORY_ORDER_RELEASE);
                    potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_DISCONNECTED);
                    thread_recv_window_release_held(&svc_slot);
                    thread_recv_disconnect_service_all_paths(ctx);
                }
                else if (potr_internal_certificate_take_group_key_stop(ctx) != 0)
                {
                    /* 送信者が鍵を替えると受信を再開できるため、サービスは続ける。 */
                    thread_recv_window_release_held(&svc_slot);
                    thread_recv_disconnect_service_all_paths(ctx);
                }
                else if (ctx->service.auth == POTR_AUTH_CERT && ctx->certificate_mutex != NULL &&
                         potr_internal_auth_failure_is_stopped(&ctx->certificate.auth_failures) != 0)
                {
                    thread_recv_window_release_held(&svc_slot);
                    thread_recv_disconnect_service_all_paths(ctx);
                    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
                    potr_internal_certificate_state_dispose(&ctx->certificate);
                    cplat_local_lock_unlock(ctx->certificate_mutex);
                }

                continue;
            }

            replay_result = check_service_replay(ctx, &pkt, buf);

            /* RAW の送信者は受信者の管理表を使わず、検査の結果が成功になるため、受け取らない種別を別に調べる。 */
            if (replay_result != POTR_OK ||
                (is_oneway_udp_sender(ctx->service.type, ctx->role) && !oneway_sender_accepts(ctx, &pkt)))
            {
                potr_internal_trace_point_recv(ctx, i, buf, recv_len, &pkt, &sender_addr,
                                               service_discard_reason(ctx, &pkt, replay_result));
                continue;
            }

            /* 片方向の送信者で処理を終える入力は、再送や返送の前に記録する。ほかは振り分け先で記録する。 */
            if (is_oneway_udp_sender(ctx->service.type, ctx->role))
            {
                potr_internal_trace_point_recv(ctx, i, buf, recv_len, &pkt, &sender_addr, (int)POTR_TRACE_RESULT_OK);
                sender_handle_packet(&svc_slot, &pkt);
                continue;
            }

            /*
             * ── サービス用スロットで FIN / NACK / REJECT / FLOW_CONTROL / DATA / PING を処理 ──
             * 戻り値は双方向 UDP の経路状態が変わり、割り込み PING を検討するかどうかを表します。
             */
            {
                int state_changed = thread_recv_dispatch_packet(&svc_slot, &pkt, i, &sender_addr, buf, recv_len);

                thread_recv_wake_udp_interrupt_ping(ctx, state_changed);
            }
        }
    }

    if (thread_recv_report_tracks_lag(ctx) != 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "recv[service_id=%" PRId64 "]: ad-hoc report stats: lag_detected=%" PRIu64 " lag_sent=%" PRIu64
                   " data_accepted=%" PRIu64 " wait_loops=%" PRIu64,
                   ctx->service.service_id, ctx->recv_report_lag_detected, ctx->recv_report_lag_sent,
                   ctx->recv_report_accepted_data, ctx->recv_report_wait_loops);
    }

    return;
}

/*
 * ================================================================
 * TCP ストリーム受信スレッド
 * ================================================================
 */

/* TCP 受信待機タイムアウト時のフロー制御再送と PING 受信期限超過を処理する。切断すべきなら 1 を返す。 */
static int tcp_recv_on_wait_timeout(potr_context *ctx, thread_recv_slot *svc_slot, int path_idx, int use_recv_timeout,
                                    int use_flow_tick)
{
    cplat_monotonic_time now;

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
        return 1;
    }

    potr_internal_trace_recorder_poll(ctx->trace_recorder);

    if (use_flow_tick != 0)
    {
        potr_internal_flow_control_tick(ctx, now);
    }

    if (use_recv_timeout == 0)
    {
        return 0;
    }

    {
        potr_internal_optional_monotonic_time last;
        cplat_timespan elapsed;
        int timeout_order = 0;

        cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());
        last = ctx->tcp_last_ping_recv_at[path_idx];
        cplat_local_lock_unlock(ctx->tcp_state_mutex);

        if (potr_internal_optional_monotonic_time_is_set(&last) &&
            ctx->health_timeout.control == POTR_TIME_CONTROL_VALUE &&
            cplat_monotonic_time_difference(&now, &last.value, &elapsed) == CPLAT_OK &&
            cplat_timespan_compare(&elapsed, &ctx->health_timeout.value, &timeout_order) == CPLAT_OK &&
            timeout_order > 0)
        {
            int ping_state_changed;

            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "tcp_recv[service_id=%" PRId64 " path=%d]: PING timeout (%" PRId64 ".%09" PRId64
                       "s), disconnecting",
                       ctx->service.service_id, path_idx, elapsed.tv_sec, elapsed.tv_nsec);
            cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());
            ping_state_changed =
                thread_recv_set_path_ping_state(&ctx->path_ping_state[path_idx], POTR_PING_STATE_ABNORMAL);
            thread_recv_sync_path_state(svc_slot);
            cplat_local_lock_unlock(ctx->tcp_state_mutex);
            thread_recv_health_wake_tcp(ctx, path_idx, ping_state_changed);
            return 1;
        }
    }

    return 0;
}

/*
 * 相手の FIN を処理した経路について、受信を続ける場合は POTR_OK、終える場合は POTR_ERR_EOF を返す。
 * 自局の閉じる処理が FIN_ACK を待っている間は、FIN を処理した経路も、ほかの経路と同じく読み続ける。先に閉じると、
 * 経路が 1 本の場合に相手の FIN_ACK を読めず、すべて届いていても、届いたことを確かめられないためである。
 * 待っていない場合は、受信を終え、接続管理スレッドへ経路の後処理を任せる。
 * 呼び出し元は tcp_recv_mutex を保持し、thread_recv_fin_fire() を呼び出した後に呼び出す。
 */
static int get_recv_result_after_fin(const potr_context *ctx, int path_idx, uint64_t generation)
{
    return (ctx->tcp_finished_generation[path_idx] == generation) ? POTR_OK : POTR_ERR_EOF;
}

/*
 * 受信した TCP パケットを解析し、パケット種別に応じた処理を行う。
 * 呼び出し元は tcp_recv_mutex を保持し、配信完了まで受信状態を直列化する。
 * 破棄するパケットは POTR_OK、ストリームを切断する解析失敗は POTR_ERR_PROTOCOL を返す。
 * 相手の FIN を処理した場合は、get_recv_result_after_fin() の結果を返す。
 */
static int tcp_handle_packet(potr_context *ctx, thread_recv_slot *svc_slot, const uint8_t *buf,
                             uint16_t wire_payload_size, int path_idx, int replay_checked, uint64_t generation)
{
    potr_packet pkt;
    size_t wire_size = POTR_PACKET_HEADER_SIZE + (size_t)wire_payload_size;
    int auth_result;

    /*
     * パケットを解析する。
     * 以降は、受信検証の結果が決まった時点 (破棄する直前、または種別ごとの処理へ渡す直前) に、
     * フレーム 1 個につき 1 件を通信記録へ渡す。フレームを読み終えてから呼ばれるため、分割して読み取っても重複しない。
     * FIN と DATA は、セッションの採否が受信検証の最後になるため、採否が決まった時点で記録する。
     */
    if (potr_internal_packet_parse(&pkt, buf, wire_size) != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "tcp_recv[service_id=%" PRId64 "]: potr_internal_packet_parse failed",
                   ctx->service.service_id);
        potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, NULL, NULL, (int)POTR_TRACE_DISCARD_MALFORMED);
        return POTR_ERR_PROTOCOL;
    }

    /* service_id を確認する。 */
    if (pkt.service_id != ctx->service.service_id)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "tcp_recv[service_id=%" PRId64 "]: service_id mismatch (%" PRId64 ")",
                   ctx->service.service_id, pkt.service_id);
        potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL,
                                       (int)POTR_TRACE_DISCARD_SERVICE_MISMATCH);
        return POTR_OK;
    }

    if ((potr_internal_block_service_paths(ctx) & (1U << path_idx)) != 0U)
    {
        potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL, (int)POTR_TRACE_DISCARD_BLOCKED);
        return POTR_OK;
    }

    auth_result = thread_recv_authenticate_packet(ctx, &pkt, buf, "tcp_recv", path_idx);
    if (auth_result != POTR_OK)
    {
        potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL,
                                       thread_recv_authentication_discard_reason(&pkt, auth_result));

        if (potr_internal_auth_failure_is_stopped(&ctx->auth_failures) != 0)
        {
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_DISCONNECTED, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_DISCONNECTED);
            thread_recv_disconnect_service_all_paths(ctx);
            return POTR_ERR_PROTOCOL;
        }

        if (ctx->service.auth == POTR_AUTH_CERT && ctx->certificate_mutex != NULL &&
            potr_internal_auth_failure_is_stopped(&ctx->certificate.auth_failures) != 0)
        {
            thread_recv_disconnect_service_all_paths(ctx);
            cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
            potr_internal_certificate_state_dispose(&ctx->certificate);
            cplat_local_lock_unlock(ctx->certificate_mutex);
            return POTR_ERR_PROTOCOL;
        }

        return POTR_OK;
    }

    /*
     * accept で採用したセッション以外は PING を含めて状態へ反映しない。
     */
    if (ctx->role == POTR_ROLE_RECEIVER && ctx->tcp_accepted_session_known)
    {
        cplat_utc_time packet_session_ts;
        session_ts_from_hdr(pkt.session_tv_sec, pkt.session_tv_nsec, &packet_session_ts);

        if (pkt.session_id != ctx->tcp_accepted_session_id ||
            session_ts_compare(&packet_session_ts, &ctx->tcp_accepted_session_ts) != 0)
        {
            potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL, (int)POTR_TRACE_DISCARD_SESSION);
            return POTR_OK;
        }
    }

    if (!replay_checked && thread_recv_replay_packet(&ctx->replay_window, &pkt, buf) != POTR_OK)
    {
        potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL, (int)POTR_TRACE_DISCARD_REPLAY);
        return POTR_OK;
    }

    /* 相手の FIN を処理した接続では、閉じる処理が待つ FIN_ACK だけを処理し、残りを破棄する。接続は、相手が閉じた時点で終える。 */
    if (ctx->tcp_finished_generation[path_idx] == generation && (pkt.flags & POTR_FLAG_FIN_ACK) == 0U)
    {
        potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL, (int)POTR_TRACE_DISCARD_SESSION);
        return POTR_OK;
    }

    /*
     * 相手が受け取れる大きさを取り込む。相手の PING で接続になる前に取り込むため、最初の DATA から相手に合わせられる。
     */
    if (potr_internal_payload_limit_observe(&ctx->peer_payload_limit, &ctx->replay_window, &pkt, buf) != 0)
    {
        potr_internal_flow_control_on_payload_limit(ctx, NULL);
    }

    /* パケット種別に応じた処理を行う。FIN_ACK などを送出する前に、どの種別でも 1 件だけ記録する。 */
    if (pkt.flags & POTR_FLAG_FLOW_CONTROL)
    {
        int trace_result = (int)POTR_TRACE_RESULT_OK;

        if (!thread_recv_accepts_flow_control(ctx->service.type, ctx->role, &pkt))
        {
            trace_result = (int)POTR_TRACE_DISCARD_MALFORMED;
        }

        potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL, trace_result);

        /* 相手からの抑制の要求または解除を、送信側の状態へ反映する。 */
        potr_internal_flow_control_on_packet(ctx, NULL, &pkt);
        return POTR_OK;
    }

    /*
     * 送信側は、すべての経路が切れるたびに、番号を 0 から付け直し、経路ごとに最初に PING を送る。このため、接続のどれかの
     * 経路には、必ず番号 0 の PING か DATA が届く。それが届いていないのに途中の番号から始まる経路は、相手だけが続けている
     * 前の接続のものである。抜けたデータがあるため、その経路を閉じ、相手も切断と判断して 0 からつなぎ直すのを待つ。
     */
    if ((pkt.flags & (POTR_FLAG_PING | POTR_FLAG_DATA)) != 0U && ctx->tcp_recv_start_checked == 0)
    {
        if (pkt.seq_num != 0U)
        {
            potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL, (int)POTR_TRACE_DISCARD_SESSION);
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "tcp_recv[service_id=%" PRId64
                       " path=%d]: connection does not start from seq=0 (seq=%u), disconnecting",
                       ctx->service.service_id, path_idx, (unsigned)pkt.seq_num);
            return POTR_ERR_PROTOCOL;
        }

        ctx->tcp_recv_start_checked = 1;
    }

    if (pkt.flags & POTR_FLAG_FIN_ACK)
    {
        potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL, (int)POTR_TRACE_RESULT_OK);
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "tcp_recv[service_id=%" PRId64 " path=%d]: FIN_ACK ack=%u",
                   ctx->service.service_id, path_idx, (unsigned)pkt.ack_num);
        thread_recv_fin_on_ack(ctx, pkt.ack_num);
        return POTR_OK;
    }
    else if (pkt.flags & POTR_FLAG_FIN)
    {
        uint32_t fin_target_seq = pkt.ack_num;
        thread_recv_fin_result fin_action;

        cplat_local_lock_lock(ctx->recv_window_mutex, cplat_timespan_infinity());

        if (!thread_recv_session_adopt(svc_slot, &pkt))
        {
            cplat_local_lock_unlock(ctx->recv_window_mutex);
            potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL, (int)POTR_TRACE_DISCARD_SESSION);
            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                       "tcp_recv[service_id=%" PRId64 " path=%d]: FIN session mismatch, ignored",
                       ctx->service.service_id, path_idx);
            return POTR_OK;
        }

        potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL, (int)POTR_TRACE_RESULT_OK);
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                   "tcp_recv[service_id=%" PRId64 " path=%d]: FIN received (fin_target_seq=%u recv_next=%u)",
                   ctx->service.service_id, path_idx, (unsigned)fin_target_seq, (unsigned)ctx->recv_window.next_seq);

        fin_action = thread_recv_fin_on_packet(svc_slot, &pkt, &fin_target_seq);
        if (fin_action == THREAD_RECV_FIN_PENDING)
        {
            cplat_local_lock_unlock(ctx->recv_window_mutex);
            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                       "tcp_recv[service_id=%" PRId64 " path=%d]: FIN pending (waiting for seq=%u)",
                       ctx->service.service_id, path_idx, (unsigned)fin_target_seq);
            return POTR_OK;
        }

        cplat_local_lock_unlock(ctx->recv_window_mutex);

        if (fin_action == THREAD_RECV_FIN_FIRE)
        {
            /* 相手の正常な FIN の受理を記録し、FIN_ACK を返して切断を通知する。 */
            cplat_atomic_store_i32(&ctx->tcp_peer_fin_received, 1, CPLAT_MEMORY_ORDER_RELEASE);
            thread_recv_fin_fire(svc_slot, fin_target_seq);
            return get_recv_result_after_fin(ctx, path_idx, generation);
        }

        return POTR_OK;
    }
    else if (pkt.flags & POTR_FLAG_PING)
    {
        int ping_state_changed;

        potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL, (int)POTR_TRACE_RESULT_OK);

        /* PING 受信: 最終受信時刻と受信状態を更新する。 */
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "tcp_recv[service_id=%" PRId64 " path=%d]: PING seq=%u",
                   ctx->service.service_id, path_idx, (unsigned)pkt.seq_num);
        cplat_monotonic_time ping_time;

        if (cplat_monotonic_time_now(&ping_time) != CPLAT_OK)
        {
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
            return POTR_ERR_IO;
        }

        cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());
        potr_internal_optional_monotonic_time_set(&ctx->tcp_last_ping_recv_at[path_idx], ping_time);
        ping_state_changed = thread_recv_set_path_ping_state(&ctx->path_ping_state[path_idx], POTR_PING_STATE_NORMAL);

        if (pkt.payload_size >= POTR_MAX_PATH && pkt.payload != NULL)
        {
            thread_recv_apply_remote_path_ping_state(ctx->remote_path_ping_state, pkt.payload, POTR_MAX_PATH);
        }

        thread_recv_sync_path_state(svc_slot);
        cplat_local_lock_unlock(ctx->tcp_state_mutex);
        thread_recv_health_wake_tcp(ctx, path_idx, ping_state_changed);
    }
    else if (pkt.flags & POTR_FLAG_DATA)
    {
        /* セッション照合と recv_window への投入を行う (recv_window_mutex で保護)。 */
        {
            uint32_t fin_target_seq = 0U;
            int should_fire_fin = 0;
            int pushed;

            cplat_local_lock_lock(ctx->recv_window_mutex, cplat_timespan_infinity());

            if (!thread_recv_session_adopt(svc_slot, &pkt))
            {
                cplat_local_lock_unlock(ctx->recv_window_mutex);
                potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL,
                                               (int)POTR_TRACE_DISCARD_SESSION);
                POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                           "tcp_recv[service_id=%" PRId64 " path=%d]: DATA session mismatch, ignored",
                           ctx->service.service_id, path_idx);
                return POTR_OK;
            }

            potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL, (int)POTR_TRACE_RESULT_OK);
            pushed = potr_internal_window_recv_push(&ctx->recv_window, &pkt);

            /*
             * 通番の差を符号なしで求め、半周以上先を「ウィンドウ先頭より前」と判定する。
             * 先頭より前は、他の path で受信済みの重複である。
             */
            if (pushed != POTR_OK && (uint32_t)(pkt.seq_num - ctx->recv_window.base_seq) < POTR_SEQNUM_HALF_SPACE)
            {
                uint32_t recv_base = ctx->recv_window.base_seq;

                cplat_local_lock_unlock(ctx->recv_window_mutex);

                /*
                 * ウィンドウより先の通番は、受信していない通番があることを示す。
                 * TCP は欠番を再送で補えないため、黙って破棄すると以降の受信が止まる。
                 * ストリームを切断し、再接続で受信状態を回復させる。
                 */
                POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                           "tcp_recv[service_id=%" PRId64
                           " path=%d]: DATA seq=%u beyond window (base=%u), disconnecting",
                           ctx->service.service_id, path_idx, (unsigned)pkt.seq_num, (unsigned)recv_base);
                return POTR_ERR_PROTOCOL;
            }

            cplat_local_lock_unlock(ctx->recv_window_mutex);

            if (pushed != POTR_OK)
            {
                /* 他の path で受信済みの重複パケットのためスキップする。 */
                POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                           "tcp_recv[service_id=%" PRId64 " path=%d]: DATA seq=%u duplicate, skipped",
                           ctx->service.service_id, path_idx, (unsigned)pkt.seq_num);
                return POTR_OK;
            }

            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "tcp_recv[service_id=%" PRId64 " path=%d]: DATA seq=%u payload=%u",
                       ctx->service.service_id, path_idx, (unsigned)pkt.seq_num, (unsigned)pkt.payload_size);

            /* 順序整列済みパケットをポップして配信する。 */
            cplat_local_lock_lock(ctx->recv_window_mutex, cplat_timespan_infinity());

            {
                potr_packet out;

                while (potr_internal_window_recv_pop(&ctx->recv_window, &out) == POTR_OK)
                {
                    size_t offset = 0;
                    potr_packet elem;
                    cplat_local_lock_unlock(ctx->recv_window_mutex);

                    svc_slot->packet_expanded_size = 0U;
                    svc_slot->packet_has_fragment = 0;

                    while (potr_internal_packet_unpack_next(&out, &offset, &elem) == POTR_OK)
                    {
                        thread_recv_slot_deliver_payload_elem(svc_slot, &elem);
                    }

                    /*
                     * 通知キューの容量を超えた場合は、DATA を破棄したため、すべての path を切断する。
                     * TCP は破棄した DATA を再送で補えず、ほかの path だけで受信を続けると、途中のデータが抜けたままになる。
                     */
                    if (svc_slot->flow_overflow != 0)
                    {
                        svc_slot->flow_overflow = 0;
                        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                                   "tcp_recv[service_id=%" PRId64
                                   " path=%d]: notification capacity exceeded, disconnecting",
                                   ctx->service.service_id, path_idx);
                        potr_internal_tcp_conn_request_close_all(ctx);
                        return POTR_ERR_PROTOCOL;
                    }

                    /*
                     * 順序どおりに受信した DATA パケットを 1 個処理するたびに、送出上限の更新と、
                     * 送出上限まで送り終えた相手への通知を判定する。呼び出し元が tcp_recv_mutex を保持している。
                     */
                    potr_internal_flow_control_on_received(ctx, POTR_PEER_NA, *svc_slot->peer_session_id,
                                                           svc_slot->peer_session_ts, out.seq_num + 1U, 1,
                                                           svc_slot->packet_expanded_size);

                    cplat_local_lock_lock(ctx->recv_window_mutex, cplat_timespan_infinity());
                }

                if (thread_recv_fin_pending_reached(svc_slot, &fin_target_seq))
                {
                    should_fire_fin = 1;
                }
            }

            cplat_local_lock_unlock(ctx->recv_window_mutex);

            if (should_fire_fin)
            {
                /* 保留していた FIN の完了目標に達したため、相手の正常な FIN の受理を記録し、FIN_ACK を返して切断を通知する。 */
                cplat_atomic_store_i32(&ctx->tcp_peer_fin_received, 1, CPLAT_MEMORY_ORDER_RELEASE);
                thread_recv_fin_fire(svc_slot, fin_target_seq);
                return get_recv_result_after_fin(ctx, path_idx, generation);
            }
        }
    }
    else
    {
        /* TCP では受け取らない種別 (NACK、REJECT、受信報告など) である。 */
        potr_internal_trace_point_recv(ctx, path_idx, buf, wire_size, &pkt, NULL, (int)POTR_TRACE_DISCARD_MALFORMED);
    }

    return POTR_OK;
}

/* TCP ストリーム受信スレッド本体 (path ごと) */
static void tcp_recv_thread_func(void *arg)
{
    potr_internal_path_thread_arg *rarg = (potr_internal_path_thread_arg *)arg;
    potr_context *ctx = rarg->ctx;
    int path_idx = rarg->path_idx;
    uint64_t generation = rarg->generation;
    cplat_socket fd = rarg->fd;
    cplat_socket_watch *watch = rarg->watch;
    cplat_socket_wait_cancel *cancel = rarg->cancel;
    uint8_t *buf = ctx->tcp_recv_buf[path_idx]; /* max_buf [byte] */
    size_t max_buf = POTR_PACKET_HEADER_SIZE + (size_t)ctx->recv_payload_capacity;
    potr_internal_tcp_frame_reader reader;
    thread_recv_slot svc_slot; /* TCP は 1:1 モードのみ */

    thread_recv_slot_init_ctx(&svc_slot, ctx);
    potr_internal_tcp_frame_reader_reset(&reader);

    /*
     * PING 受信タイムアウト監視を使用するか判定する。
     * TCP は bootstrap PING 往復だけでも CONNECTED できるが、受信タイムアウト監視は
     * 定周期 PING を送信する構成でのみ有効とする。
     */
    int use_recv_timeout =
        (ctx->health_interval.control == POTR_TIME_CONTROL_VALUE &&
         !cplat_timespan_is_zero(ctx->health_interval.value) &&
         ctx->health_timeout.control == POTR_TIME_CONTROL_VALUE && !cplat_timespan_is_zero(ctx->health_timeout.value));

    /* フロー制御が有効な受信側は、抑制の要求を再送周期ごとに再送するため、受信をポーリングで待つ。 */
    int use_flow_tick = (ctx->flow_control != NULL);

    /* 受信タイムアウト監視時は 1 [s] ごとに、health timeout とフロー制御は設定周期ごとに確認する。 */
    cplat_timespan wait_interval = cplat_timespan_infinity();
    const char *recv_timeout_label;

    if (use_recv_timeout)
    {
        const cplat_timespan poll_cap = {0, (int64_t)RECV_TCP_POLL_INTERVAL_MS * 1000000LL};
        wait_interval = timespan_min(poll_cap, ctx->health_timeout.value);
    }

    if (use_recv_timeout)
    {
        recv_timeout_label = "enabled";
    }
    else
    {
        recv_timeout_label = "disabled";
    }

    if (use_flow_tick != 0)
    {
        wait_interval = timespan_min(wait_interval, ctx->flow_control_config.request_interval);
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "tcp_recv[service_id=%" PRId64 " path=%d]: starting (recv_timeout=%s)",
               ctx->service.service_id, path_idx, recv_timeout_label);

    while (cplat_atomic_load_i32(&ctx->running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) != 0 &&
           cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) == POTR_OK)
    {
        uint16_t wire_payload_size;
        int r;
        int replay_checked = 0;

        if (fd == CPLAT_INVALID_SOCKET || watch == NULL)
        {
            break;
        }

        /*
         * ── 先読みバッファー処理 ──
         * accept スレッドが session 判定のために読み取ったパケットが残っている場合、
         * ソケットからの読み取りをスキップしてバッファーの内容をそのまま使用する。
         * accept スレッドは recv スレッド起動前に書き込みを完了しているため mutex 不要である。
         */
        if (ctx->tcp_first_pkt_len[path_idx] > 0)
        {
            /* accept スレッドの先読みバッファーを recv バッファーにコピーする。 */
            size_t first_len = ctx->tcp_first_pkt_len[path_idx];
            replay_checked = 1;
            memcpy(buf, ctx->tcp_first_pkt_buf[path_idx], first_len);

            {
                uint16_t wpl;
                memcpy(&wpl, buf + POTR_PACKET_PAYLOAD_SIZE_OFFSET, sizeof(wpl));
                wire_payload_size = cplat_ntoh16(wpl);
            }
        }
        else
        {
            unsigned char ready = 0U;
            cplat_error detail;
            int wait_rc;
            int complete = 0;

            cplat_error_clear(&detail);
            wait_rc = cplat_socket_watch_wait_readable_multi(
                &watch, 1U, cancel, limit_wait_while_trace_suppressing(ctx, wait_interval), &ready, &detail);
            if (wait_rc == CPLAT_ERR_CANCELED)
            {
                break; /* 解除通知: 部分フレームを配信せず終了する */
            }

            if (wait_rc == CPLAT_ERR_TIMEOUT)
            {
                /* フレーム途中でも周期監視 (フロー制御と PING 受信期限) を実施する。 */
                if (tcp_recv_on_wait_timeout(ctx, &svc_slot, path_idx, use_recv_timeout, use_flow_tick) != 0)
                {
                    potr_internal_tcp_conn_request_close(ctx, path_idx, generation);
                    break;
                }

                continue;
            }

            if (wait_rc != CPLAT_OK)
            {
                POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_WARNING, &detail,
                                          "tcp_recv[service_id=%" PRId64 " path=%d]: wait_readable failed (rc=%d)",
                                          ctx->service.service_id, path_idx, wait_rc);
                potr_internal_tcp_conn_request_close(ctx, path_idx, generation);
                break;
            }

            cplat_error_clear(&detail);
            r = potr_internal_tcp_frame_reader_step(&reader, fd, buf, max_buf, &complete, &detail);
            if (r != POTR_OK)
            {
                if (r == POTR_ERR_PROTOCOL && reader.received == POTR_PACKET_HEADER_SIZE)
                {
                    potr_internal_recv_report_oversized(ctx, path_idx, buf, NULL);
                    POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                               "tcp_recv[service_id=%" PRId64 " path=%d]: oversized payload, disconnecting",
                               ctx->service.service_id, path_idx);
                }
                else if (r == POTR_ERR_PROTOCOL)
                {
                    POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                               "tcp_recv[service_id=%" PRId64 " path=%d]: unsupported protocol version, disconnecting",
                               ctx->service.service_id, path_idx);
                }
                else if (r != POTR_ERR_EOF)
                {
                    POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_WARNING, &detail,
                                              "tcp_recv[service_id=%" PRId64 " path=%d]: recv failed (r=%d)",
                                              ctx->service.service_id, path_idx, r);
                }

                potr_internal_tcp_conn_request_close(ctx, path_idx, generation);
                break;
            }

            if (complete == 0)
            {
                continue; /* ヘッダーまたはペイロードの途中: 位置を保持したまま待機へ戻る */
            }

            wire_payload_size = reader.payload_size;
            potr_internal_tcp_frame_reader_reset(&reader);
        } /* else (先読みバッファーなし) ここまで */

        cplat_local_lock_lock(ctx->tcp_recv_mutex, cplat_timespan_infinity());

        if (cplat_atomic_load_i32(&ctx->running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            /* 先読みバッファーは、処理する時点で空にする。残っていれば、未処理であることを accept スレッドが見分けられる。 */
            ctx->tcp_first_pkt_len[path_idx] = 0;
            r = tcp_handle_packet(ctx, &svc_slot, buf, wire_payload_size, path_idx, replay_checked, generation);

            /* 周期処理は受信の待ちの時間切れでだけ動く。データが続く間も、記録による要求と解除を遅らせずに伝える。 */
            if (r == POTR_OK && use_flow_tick != 0)
            {
                potr_internal_trace_recorder_poll(ctx->trace_recorder);
                potr_internal_flow_control_sync_trace(ctx);
            }
        }
        else
        {
            r = POTR_ERR_CANCELED;
        }

        cplat_local_lock_unlock(ctx->tcp_recv_mutex);

        if (r != POTR_OK)
        {
            potr_internal_tcp_conn_request_close(ctx, path_idx, generation);
            break;
        }
    }

    /* 接続断処理: DISCONNECTED イベントは connect スレッドが tcp_active_paths == 0 時に発火する。 */
    cplat_atomic_store_i32(&ctx->running[path_idx], 0, CPLAT_MEMORY_ORDER_RELEASE);

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "tcp_recv[service_id=%" PRId64 " path=%d]: exited", ctx->service.service_id,
               path_idx);

    return;
}

/* Doxygen コメントは、宣言に記載 */

static cplat_timespan limit_wait_while_trace_suppressing(const potr_context *ctx, cplat_timespan wait)
{
    const cplat_timespan limit = {0, (int64_t)POTR_INTERNAL_FLOW_LIMIT_RECHECK_MS * 1000000LL};

    if (potr_internal_trace_recorder_is_suppressing(ctx->trace_recorder) == 0)
    {
        return wait;
    }

    return timespan_min(wait, limit);
}

/* Doxygen コメントは、宣言に記載 */

static int timespan_divide_positive(cplat_timespan value, int64_t divisor, cplat_timespan *result)
{
    int64_t seconds;
    int64_t remaining_seconds;
    int64_t nanoseconds;

    if (result == NULL || divisor <= 0 || value.tv_sec < 0 || value.tv_nsec < 0)
    {
        return CPLAT_ERR_INVALID_ARGUMENT;
    }

    seconds = value.tv_sec / divisor;
    remaining_seconds = value.tv_sec % divisor;
    nanoseconds = (remaining_seconds * 1000000000LL + value.tv_nsec) / divisor;

    return cplat_timespan_from_parts(seconds, nanoseconds, result);
}

/* Doxygen コメントは、宣言に記載 */

static cplat_timespan timespan_min(cplat_timespan first, cplat_timespan second)
{
    int order = 0;
    if (cplat_timespan_compare(&first, &second, &order) == CPLAT_OK && order <= 0)
    {
        return first;
    }

    return second;
}
