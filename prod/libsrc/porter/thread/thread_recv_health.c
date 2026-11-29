/**
 *******************************************************************************
 *  @file           thread_recv_health.c
 *  @brief          受信タイムアウトの監視と PING の起床判断を実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>
#include <porter/infra/potr_send_queue.h>
#include <string.h>
#include <inttypes.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>

#include <porter/protocol/packet.h>
#include <porter/protocol/window.h>
#include <porter/potr_context.h>
#include <porter/potr_peer_table.h>
#include <porter/thread/potr_health_thread.h>
#include <porter/thread/potr_recv_thread.h>
#include <porter/infra/potr_trace.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>

#include "thread_recv_validate.h"
#include "thread_recv_slot.h"
#include "thread_recv_session.h"
#include "thread_recv_fin.h"
#include "thread_recv_window.h"
#include "thread_recv_dispatch.h"

#include "thread_recv_health.h"

/* Doxygen コメントは、宣言に記載 */

/**
 *  @details
 *  N:1 の poll タイムアウト時にヘルス チェック タイムアウトを確認します。
 */
void thread_recv_health_check_peers(potr_context *ctx)
{
    cplat_timespec now_ts;
    int i;

    if (cplat_clock_get_monotonic(&now_ts) != CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
        return;
    }

    int k;
    int should_wake_health = 0;

    if (ctx->health_timeout_ms == 0)
    {
        return;
    }

    cplat_local_lock_lock(ctx->peers_mutex);

    for (i = 0; i < ctx->max_peers; i++)
    {
        int64_t elapsed_ms;
        int path_state_changed = 0;

        if (!ctx->peers[i].active)
        {
            continue;
        }
        if (cplat_atomic_load_i32(&ctx->peers[i].health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            continue;
        }

        /* パス単位のタイムアウトを判定し、不通パスを dest_addr から削除する。 */
        for (k = 0; k < (int)POTR_MAX_PATH; k++)
        {
            int64_t path_elapsed;

            if (endpoint_is_unset(&ctx->peers[i].dest_addr[k]))
            {
                continue; /* 未使用 */
            }
            if (ctx->peers[i].path_last_recv_ts[k].tv_sec == 0)
            {
                continue; /* 初回受信前 */
            }
            if (cplat_timespec_diff_ms(&now_ts, &ctx->peers[i].path_last_recv_ts[k], &path_elapsed) != CPLAT_OK)
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "recv: cannot calculate health interval");
                continue;
            }

            if (path_elapsed >= (int64_t)ctx->health_timeout_ms)
            {
                int state_changed =
                    thread_recv_set_path_ping_state(&ctx->peers[i].path_ping_state[k], POTR_PING_STATE_ABNORMAL);
                should_wake_health |= state_changed;
                path_state_changed |= state_changed;
                potr_internal_peer_path_clear(ctx, &ctx->peers[i], k);
            }
        }

        if (path_state_changed)
        {
            thread_recv_slot peer_slot;

            thread_recv_slot_init_peer(&peer_slot, ctx, &ctx->peers[i]);
            thread_recv_sync_path_state(&peer_slot);
        }

        /* ピア単位のタイムアウトを判定し、全パス消滅または最終受信経過により切断する。 */
        if (ctx->peers[i].last_recv_ts.tv_sec == 0)
        {
            continue;
        }
        if (cplat_timespec_diff_ms(&now_ts, &ctx->peers[i].last_recv_ts, &elapsed_ms) != CPLAT_OK)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "recv: cannot calculate health interval");
            continue;
        }

        if (elapsed_ms >= (int64_t)ctx->health_timeout_ms)
        {
            potr_peer_id dead_id = ctx->peers[i].peer_id;

            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "recv[service_id=%" PRId64 "]: peer=%u DISCONNECTED (timeout %lldms)",
                       ctx->service.service_id, (unsigned)dead_id, (long long)elapsed_ms);

            memset((void *)ctx->peers[i].remote_path_ping_state, 0, sizeof(ctx->peers[i].remote_path_ping_state));
            thread_recv_disconnect_peer_all_paths(ctx, &ctx->peers[i]);
            potr_internal_peer_free(ctx, &ctx->peers[i]);
        }
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    if (should_wake_health)
    {
        potr_internal_health_thread_wake(ctx);
    }
}

/* Doxygen コメントは、宣言に記載 */

uint64_t thread_recv_health_check_slow_peers(potr_context *ctx, uint64_t now_ms)
{
    potr_peer_id slow_peers[POTR_FLOW_SLOW_PEER_BATCH_MAX];
    uint64_t slow_accum_ms[POTR_FLOW_SLOW_PEER_BATCH_MAX];
    uint64_t next_check_ms = 0U;
    uint64_t max_next_ms;
    uint64_t queue_full_ms;
    int32_t blocking_peers;
    uint32_t grace_ms;
    size_t count;
    size_t i;
    int disconnected = 0;

    if (ctx == NULL || !ctx->is_multi_peer)
    {
        return 0U;
    }

    blocking_peers = cplat_atomic_load_i32(&ctx->flow_blocking_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    queue_full_ms = cplat_atomic_load_u64(&ctx->flow_queue_full_ms, CPLAT_MEMORY_ORDER_ACQUIRE);

    /* 妨げが記録されているピアも、保留ありのキュー満杯記録もない間は、ロックを取得せず即座に戻る。 */
    if (blocking_peers == 0 && queue_full_ms == 0U)
    {
        ctx->flow_slow_next_check_ms = 0U;
        ctx->flow_slow_last_blocking_peers = 0;
        return 0U;
    }

    /*
     * 次の判定予定時刻に達していない間は、妨げの記録が新しく増えていない (flow_blocking_peers の増加も
     * flow_queue_full_ms の新規記録もない) 限り、ロック取得と全ピア走査を省く。
     */
    if (queue_full_ms == 0U && blocking_peers <= ctx->flow_slow_last_blocking_peers &&
        ctx->flow_slow_next_check_ms != 0U && now_ms < ctx->flow_slow_next_check_ms)
    {
        ctx->flow_slow_last_blocking_peers = blocking_peers;
        return ctx->flow_slow_next_check_ms;
    }

    grace_ms = ctx->flow_control_config.grace_ms;
    if (grace_ms == 0U)
    {
        grace_ms = (uint32_t)POTR_DEFAULT_FLOW_CONTROL_GRACE_MS;
    }

    cplat_local_lock_lock(ctx->peers_mutex);
    count = potr_internal_flow_control_collect_slow_peers_locked(ctx, now_ms, slow_peers, slow_accum_ms,
                                                                 POTR_FLOW_SLOW_PEER_BATCH_MAX, &next_check_ms);

    for (i = 0U; i < count; i++)
    {
        potr_internal_peer_context *peer = potr_internal_peer_find_by_id(ctx, slow_peers[i]);

        if (peer == NULL)
        {
            continue;
        }

        uint64_t reject_ms = (uint64_t)grace_ms * (uint64_t)POTR_FLOW_UNEXCLUDE_GRACE_MULTIPLIER;

        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "recv[service_id=%" PRId64 "]: disconnecting slow peer=%u (accum=%" PRIu64
                   "ms grace=%ums reject=%" PRIu64 "ms)",
                   ctx->service.service_id, (unsigned)slow_peers[i], slow_accum_ms[i], (unsigned)grace_ms, reject_ms);

        memset((void *)peer->remote_path_ping_state, 0, sizeof(peer->remote_path_ping_state));
        thread_recv_disconnect_peer_all_paths(ctx, peer);
        if (peer->peer_session_known != 0)
        {
            potr_internal_flow_control_slow_peer_record_locked(ctx, peer->peer_session_id, &peer->peer_session_ts,
                                                               now_ms);
        }
        potr_internal_peer_free(ctx, peer);
        disconnected = 1;
    }

    /* 判定間隔の上限を POTR_INTERNAL_FLOW_RECHECK_MS に抑え、猶予時間の判定が遅れすぎないようにする。 */
    max_next_ms = now_ms + (uint64_t)POTR_INTERNAL_FLOW_RECHECK_MS;
    if (next_check_ms > max_next_ms)
    {
        next_check_ms = max_next_ms;
    }

    ctx->flow_slow_next_check_ms = next_check_ms;
    ctx->flow_slow_last_blocking_peers = cplat_atomic_load_i32(&ctx->flow_blocking_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    cplat_local_lock_unlock(ctx->peers_mutex);

    if (disconnected != 0)
    {
        potr_internal_send_queue_wake_flow(&ctx->send_queue);
    }

    return next_check_ms;
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_health_wake_tcp(potr_context *ctx, const int path_idx, const int state_changed)
{
    if (state_changed && is_tcp_type(ctx->service.type))
    {
        if (ctx->health_interval_ms > 0 &&
            cplat_atomic_load_i32(&ctx->health_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            /*
             * TCP は path ごとに health スレッドを持つが、PING ペイロードは全 path の
             * 受信状態ベクトルを運ぶ。変化した path 自身が送れない場合でも別 path から
             * 更新済みベクトルを伝播できるよう、全 health スレッドを即時起床させる。
             */
            potr_internal_tcp_health_thread_wake_all(ctx);
        }
        else
        {
            /* 終了の処理中 (POTR_ERR_CANCELED) と未接続 (POTR_ERR_DISCONNECTED) は通常の状態のため、トレースへ出さない。 */
            const int send_result = potr_internal_tcp_send_ping_now(ctx, path_idx);

            if (send_result != POTR_OK && send_result != POTR_ERR_CANCELED && send_result != POTR_ERR_DISCONNECTED)
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                           "recv[service_id=%" PRId64 " path=%d]: immediate PING send failed (result=%d)",
                           ctx->service.service_id, path_idx, send_result);
            }
        }
    }
}

/* Doxygen コメントは、宣言に記載 */

/**
 *  @details
 *  タイムアウト時に経過時間を確認し、必要なら peer_port クリアと DISCONNECTED イベントを発火します。
 */
void thread_recv_health_check_service(thread_recv_slot *slot)
{
    potr_context *ctx = slot->ctx;
    cplat_timespec now_ts;
    int i;
    int alive_before;
    int should_wake_health = 0;
    int path_state_changed = 0;

    if (ctx->health_timeout_ms == 0)
    {
        return;
    }

    if (cplat_clock_get_monotonic(&now_ts) != CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
        return;
    }

    alive_before = cplat_atomic_load_i32(&ctx->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE);

    /* パスごとのタイムアウトを判定し、peer_port をクリアする。 */
    for (i = 0; i < ctx->n_path; i++)
    {
        int64_t elapsed_ms;

        if (ctx->path_last_recv_ts[i].tv_sec == 0)
        {
            continue;
        }
        if (cplat_timespec_diff_ms(&now_ts, &ctx->path_last_recv_ts[i], &elapsed_ms) != CPLAT_OK)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "recv: cannot calculate health interval");
            continue;
        }

        if (elapsed_ms >= (int64_t)ctx->health_timeout_ms)
        {
            int state_changed = thread_recv_set_path_ping_state(&ctx->path_ping_state[i], POTR_PING_STATE_ABNORMAL);
            should_wake_health |= state_changed;
            path_state_changed |= state_changed;
            ctx->peer_port[i] = 0;
            ctx->path_last_recv_ts[i].tv_sec = 0;

            /*
             * UNICAST_BIDIR の RECEIVER で動的学習したアドレス・ポートだけをリセットする (再接続を許可)。
             * SENDER の宛先は設定 (dst_addr:dst_port) で固定のため保持する。
             */
            if (ctx->service.type == POTR_TYPE_UNICAST_BIDIR && ctx->role == POTR_ROLE_RECEIVER)
            {
                if (ctx->service.src_addr[0][0] == '\0')
                {
                    /* 動的 1:1 RECEIVER では、学習した送信元 IP をリセットする。 */
                    ctx->dest_addr[i].address = 0;
                }

                if (ctx->service.src_port == 0)
                {
                    /* エフェメラル ポートを動的に学習する場合は、ポートをリセットする。 */
                    ctx->dest_addr[i].port = 0;
                }
            }
        }
    }

    if (path_state_changed)
    {
        thread_recv_sync_path_state(slot);
    }

    /* 全体の health_alive を判定する。経路同期で 0 へ遷移した直後もサービス全体の切断処理を行う。 */
    if ((alive_before == 0 && cplat_atomic_load_i32(&ctx->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0) ||
        ctx->last_recv_ts.tv_sec == 0)
    {
        return;
    }

    {
        int64_t elapsed_ms;
        if (cplat_timespec_diff_ms(&now_ts, &ctx->last_recv_ts, &elapsed_ms) != CPLAT_OK)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "recv: cannot calculate health interval");
            return;
        }

        if (elapsed_ms >= (int64_t)ctx->health_timeout_ms)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "recv[service_id=%" PRId64 "]: DISCONNECTED (timeout %lldms >= %ums)",
                       ctx->service.service_id, (long long)elapsed_ms, (unsigned)ctx->health_timeout_ms);

            /*
             * FIN と同様にセッション状態をリセットして次の接続を受け入れ可能にする。
             * peer_session_known をクリアすることで、送信者が同一セッションのまま
             * 復帰した場合でも potr_internal_window_init を経由して受信ウィンドウを初期化し、
             * 前セッションの next_seq が gap スキャンに影響しないようにする。
             */
            ctx->pending_fin = 0;
            ctx->fin_target_seq = 0;
            ctx->peer_session_known = 0;
            ctx->reorder_pending = 0;
            ctx->last_recv_ts.tv_sec = 0;

            /* 次の接続到来まで受信状態を不定に戻す。 */
            should_wake_health |=
                thread_recv_set_all_path_ping_states(ctx->path_ping_state, POTR_MAX_PATH, POTR_PING_STATE_UNDEFINED);
            memset((void *)ctx->remote_path_ping_state, 0, sizeof(ctx->remote_path_ping_state));
            thread_recv_disconnect_service_all_paths(ctx);
            /*
             * サービスを開く時点で同じ window_size と max_payload で確保したウィンドウの状態をリセットするだけで
             * 再確保が起きないため、戻り値は明示的に破棄する。
             */
            (void)potr_internal_window_init(&ctx->recv_window, 0, ctx->global.window_size, ctx->global.max_payload);
        }
    }

    thread_recv_wake_udp_interrupt_ping(ctx, should_wake_health);
}
