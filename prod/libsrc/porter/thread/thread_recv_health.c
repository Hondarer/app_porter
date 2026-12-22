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
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>

#include "thread_recv_validate.h"
#include "thread_recv_slot.h"
#include "thread_recv_session.h"
#include "thread_recv_fin.h"
#include "thread_recv_window.h"
#include "thread_recv_dispatch.h"

#include "thread_recv_health.h"

/**
 *  @brief          起点からの経過時間を求め、タイムアウトに達したかを判定します。
 *  @param[in]      now         現在の単調増加時刻。
 *  @param[in]      since       経過時間の起点となる単調増加時刻。
 *  @param[in]      timeout     タイムアウトの時間間隔。
 *  @param[out]     elapsed_out 経過時間を格納する領域。
 *  @return         経過時間がタイムアウト以上の場合は 1、未満の場合は 0、
 *                  経過時間の計算または比較に失敗した場合は -1。
 */
static int elapsed_status(cplat_monotonic_time now, cplat_monotonic_time since, cplat_timespan timeout,
                          cplat_timespan *elapsed_out);

/* Doxygen コメントは、宣言に記載 */

/**
 *  @details
 *  N:1 と GROUP の受信スレッドの周回ごとに、ヘルス チェック タイムアウトを確認します。
 */
void thread_recv_health_check_peers(potr_context *ctx)
{
    cplat_monotonic_time now;
    int i;

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
        return;
    }

    int k;
    int should_wake_health = 0;

    if (ctx->health_timeout.control != POTR_TIME_CONTROL_VALUE || cplat_timespan_is_zero(ctx->health_timeout.value))
    {
        return;
    }

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    /* GROUP: 期限切れの解放済みセッション記録を整理する。 */
    if (is_group_type(ctx->service.type) && ctx->group_released != NULL)
    {
        for (i = 0; i < ctx->max_peers; i++)
        {
            int order = 0;

            if (ctx->group_released[i].active &&
                cplat_monotonic_time_compare(&now, &ctx->group_released[i].expire_at, &order) == CPLAT_OK && order >= 0)
            {
                ctx->group_released[i].active = 0;

                if (ctx->group_released_count > 0U)
                {
                    ctx->group_released_count--;
                }
            }
        }
    }

    for (i = 0; i < ctx->max_peers; i++)
    {
        cplat_timespan elapsed = {0};
        int path_state_changed = 0;
        int is_group = is_group_type(ctx->service.type);
        int was_alive;

        if (!ctx->peers[i].active)
        {
            continue;
        }

        /* GROUP 固定の相手: 解放済み記録や期限切れ後の忘却タイマーを点検する。 */
        if (is_group && ctx->peers[i].is_fixed != 0)
        {
            int order = 0;

            if (ctx->peers[i].has_released_session != 0 &&
                cplat_monotonic_time_compare(&now, &ctx->peers[i].released_expire_at, &order) == CPLAT_OK && order >= 0)
            {
                ctx->peers[i].has_released_session = 0;
                ctx->peers[i].released_is_explicit = 0;
                ctx->peers[i].known_expire_active = 0;
                ctx->peers[i].peer_session_known = 0;
                memset(&ctx->peers[i].replay_window, 0, sizeof(ctx->peers[i].replay_window));
            }
            else if (ctx->peers[i].known_expire_active != 0 &&
                     cplat_monotonic_time_compare(&now, &ctx->peers[i].released_expire_at, &order) == CPLAT_OK &&
                     order >= 0)
            {
                ctx->peers[i].known_expire_active = 0;
                ctx->peers[i].peer_session_known = 0;
                memset(&ctx->peers[i].replay_window, 0, sizeof(ctx->peers[i].replay_window));
            }
        }

        /*
         * GROUP は、欠番による切断の後やハンドシェイクの完了の後に、次の有効な受信がないまま期限を過ぎた相手も
         * 解放するため、接続中でない相手についてもピア単位の期限を判定する。
         */
        was_alive = cplat_atomic_load_i32(&ctx->peers[i].health_alive, CPLAT_MEMORY_ORDER_ACQUIRE);
        if (was_alive == 0 && !is_group)
        {
            continue;
        }

        /* パス単位のタイムアウトを判定し、不通パスを処理する。接続中でない相手には、不通を判定する経路がない。 */
        for (k = 0; was_alive != 0 && k < (int)POTR_MAX_PATH; k++)
        {
            cplat_timespan path_elapsed = {0};

            if (endpoint_is_unset(&ctx->peers[i].dest_addr[k]))
            {
                continue; /* 未使用 */
            }

            if (!potr_internal_optional_monotonic_time_is_set(&ctx->peers[i].path_last_recv_at[k]))
            {
                continue; /* 初回受信前 */
            }

            if (elapsed_status(now, ctx->peers[i].path_last_recv_at[k].value, ctx->health_timeout.value,
                               &path_elapsed) <= 0)
            {
                continue;
            }

            int state_changed =
                thread_recv_set_path_ping_state(&ctx->peers[i].path_ping_state[k], POTR_PING_STATE_ABNORMAL);
            should_wake_health |= state_changed;
            path_state_changed |= state_changed;

            /* GROUP 固定の相手は名簿の宛先を保持するため clear しない。 */
            if (!is_group || ctx->peers[i].is_fixed == 0)
            {
                potr_internal_peer_path_clear(ctx, &ctx->peers[i], k);
            }
            else
            {
                potr_internal_optional_monotonic_time_clear(&ctx->peers[i].path_last_recv_at[k]);
            }
        }

        if (path_state_changed)
        {
            thread_recv_slot peer_slot;

            thread_recv_slot_init_peer(&peer_slot, ctx, &ctx->peers[i]);
            thread_recv_sync_path_state(&peer_slot);
        }

        /* ピア単位のタイムアウトを判定し、全パス消滅または最終受信経過により切断する。 */
        if (!potr_internal_optional_monotonic_time_is_set(&ctx->peers[i].last_recv_at))
        {
            continue;
        }

        if (elapsed_status(now, ctx->peers[i].last_recv_at.value, ctx->health_timeout.value, &elapsed) <= 0)
        {
            continue;
        }

        potr_peer_id dead_id = ctx->peers[i].peer_id;

        if (is_group && ctx->peers[i].pending_fin != 0)
        {
            thread_recv_slot peer_slot;

            /* 残りの DATA が届かないまま期限を過ぎたため、保留中の FIN を、期限切れではなく FIN として終える。 */
            thread_recv_slot_init_peer(&peer_slot, ctx, &ctx->peers[i]);
            thread_recv_fin_fire(&peer_slot, ctx->peers[i].fin_target_seq);
            continue;
        }

        if (was_alive != 0)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "recv[service_id=%" PRId64 "]: peer=%u DISCONNECTED (timeout %" PRId64 ".%09" PRId64 "s)",
                       ctx->service.service_id, (unsigned)dead_id, elapsed.tv_sec, elapsed.tv_nsec);
        }
        else
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                       "recv[service_id=%" PRId64 "]: peer=%u expired without valid packets (timeout %" PRId64
                       ".%09" PRId64 "s)",
                       ctx->service.service_id, (unsigned)dead_id, elapsed.tv_sec, elapsed.tv_nsec);
        }

        memset((void *)ctx->peers[i].remote_path_ping_state, 0, sizeof(ctx->peers[i].remote_path_ping_state));
        thread_recv_disconnect_peer_all_paths(ctx, &ctx->peers[i]);

        if (is_group)
        {
            fill_path_ping_state(ctx->peers[i].path_ping_state, POTR_PING_STATE_UNDEFINED, POTR_MAX_PATH);
            potr_internal_optional_monotonic_time_clear(&ctx->peers[i].last_recv_at);

            if (ctx->peers[i].is_fixed != 0)
            {
                /* 固定の相手: ピアと peer_id とリプレイ窓は残し、受信状態のみ解放する。 */
                potr_internal_peer_release_recv_state(&ctx->peers[i]);
                ctx->peers[i].known_expire_active = 1;
                ctx->peers[i].released_expire_at = potr_internal_group_released_deadline(ctx, now);

                if (ctx->service.auth == POTR_AUTH_CERT && ctx->certificate_mutex != NULL)
                {
                    /* 証明書方式では鍵と未送信データを捨てる。 */
                    ctx->peers[i].send_drop_epoch++;
                    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
                    potr_internal_certificate_state_dispose(&ctx->peers[i].certificate);
                    cplat_local_lock_unlock(ctx->certificate_mutex);
                }
            }
            else
            {
                ctx->peers[i].send_drop_epoch++;

                if (ctx->peers[i].peer_session_known != 0)
                {
                    potr_internal_group_record_released_session(
                        ctx, POTR_INTERNAL_RELEASED_EXPIRED, ctx->peers[i].member_id, ctx->peers[i].peer_session_id,
                        &ctx->peers[i].peer_session_ts, ctx->peers[i].replay_window.highest, now);
                }

                potr_internal_peer_free(ctx, &ctx->peers[i]);
            }
        }
        else
        {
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

potr_internal_optional_monotonic_time thread_recv_health_check_slow_peers(potr_context *ctx, cplat_monotonic_time now)
{
    potr_peer_id slow_peers[POTR_FLOW_SLOW_PEER_BATCH_MAX];
    cplat_timespan slow_accum[POTR_FLOW_SLOW_PEER_BATCH_MAX];
    potr_internal_optional_monotonic_time next_check = potr_internal_optional_monotonic_time_none();
    cplat_monotonic_time max_next;
    cplat_timespan grace;
    cplat_timespan reject;
    cplat_timespan recheck = {0, (int64_t)POTR_INTERNAL_FLOW_RECHECK_MS * 1000000};
    int32_t blocking_peers;
    int queue_full_pending;
    size_t count;
    size_t i;
    int disconnected = 0;
    int next_check_order = 0;

    if (ctx == NULL || !ctx->is_multi_peer)
    {
        return potr_internal_optional_monotonic_time_none();
    }

    blocking_peers = cplat_atomic_load_i32(&ctx->flow_blocking_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    queue_full_pending = cplat_atomic_load_i32(&ctx->flow_queue_full_pending, CPLAT_MEMORY_ORDER_ACQUIRE);

    /* 妨げが記録されているピアも、保留ありのキュー満杯記録もない間は、ロックを取得せず即座に戻る。 */
    if (blocking_peers == 0 && queue_full_pending == 0)
    {
        potr_internal_optional_monotonic_time_clear(&ctx->flow_slow_next_check_at);
        ctx->flow_slow_last_blocking_peers = 0;
        return potr_internal_optional_monotonic_time_none();
    }

    /*
     * 次の判定予定時刻に達していない間は、妨げの記録が新しく増えていない (flow_blocking_peers の増加も
     * flow_queue_full_at の新規記録もない) 限り、全ピア走査を省く。
     */
    if (queue_full_pending == 0 && blocking_peers <= ctx->flow_slow_last_blocking_peers &&
        potr_internal_optional_monotonic_time_is_set(&ctx->flow_slow_next_check_at) &&
        cplat_monotonic_time_compare(&now, &ctx->flow_slow_next_check_at.value, &next_check_order) == CPLAT_OK &&
        next_check_order < 0)
    {
        ctx->flow_slow_last_blocking_peers = blocking_peers;
        return ctx->flow_slow_next_check_at;
    }

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    grace = ctx->flow_control_config.grace;
    if (cplat_timespan_is_zero(grace))
    {
        grace.tv_sec = (int64_t)(POTR_DEFAULT_FLOW_CONTROL_GRACE_MS / 1000U);
        grace.tv_nsec = (int64_t)(POTR_DEFAULT_FLOW_CONTROL_GRACE_MS % 1000U) * 1000000;
    }

    reject = cplat_timespan_zero();

    for (i = 0U; i < POTR_FLOW_UNEXCLUDE_GRACE_MULTIPLIER; ++i)
    {
        if (cplat_timespan_add(&reject, &grace, &reject) != CPLAT_OK)
        {
            cplat_local_lock_unlock(ctx->peers_mutex);
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_UNKNOWN, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_UNKNOWN);
            return potr_internal_optional_monotonic_time_none();
        }
    }

    count = potr_internal_flow_control_collect_slow_peers_locked(ctx, now, slow_peers, slow_accum,
                                                                 POTR_FLOW_SLOW_PEER_BATCH_MAX, &next_check);

    for (i = 0U; i < count; i++)
    {
        potr_internal_peer_context *peer = potr_internal_peer_find_by_id(ctx, slow_peers[i]);

        if (peer == NULL)
        {
            continue;
        }

        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "recv[service_id=%" PRId64 "]: disconnecting slow peer=%u (accum=%" PRId64 ".%09" PRId64
                   "s grace=%" PRId64 ".%09" PRId64 "s reject=%" PRId64 ".%09" PRId64 "s)",
                   ctx->service.service_id, (unsigned)slow_peers[i], slow_accum[i].tv_sec, slow_accum[i].tv_nsec,
                   grace.tv_sec, grace.tv_nsec, reject.tv_sec, reject.tv_nsec);

        memset((void *)peer->remote_path_ping_state, 0, sizeof(peer->remote_path_ping_state));
        thread_recv_disconnect_peer_all_paths(ctx, peer);

        if (peer->peer_session_known != 0)
        {
            potr_internal_flow_control_slow_peer_record_locked(ctx, peer->peer_session_id, &peer->peer_session_ts, now);
        }

        potr_internal_peer_free(ctx, peer);
        disconnected = 1;
    }

    /* 判定間隔の上限を短い時間幅に抑え、猶予時間の判定が遅れすぎないようにする。 */
    if (potr_internal_optional_monotonic_time_is_set(&next_check))
    {
        if (cplat_monotonic_time_add_timespan(&now, &recheck, &max_next) != CPLAT_OK ||
            cplat_monotonic_time_compare(&next_check.value, &max_next, &next_check_order) != CPLAT_OK)
        {
            cplat_local_lock_unlock(ctx->peers_mutex);
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_UNKNOWN, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_UNKNOWN);
            return potr_internal_optional_monotonic_time_none();
        }

        if (next_check_order > 0)
        {
            potr_internal_optional_monotonic_time_set(&next_check, max_next);
        }
    }

    ctx->flow_slow_next_check_at = next_check;
    ctx->flow_slow_last_blocking_peers = cplat_atomic_load_i32(&ctx->flow_blocking_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    cplat_local_lock_unlock(ctx->peers_mutex);

    if (disconnected != 0)
    {
        potr_internal_send_queue_wake_flow(&ctx->send_queue);
    }

    return next_check;
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_health_wake_tcp(potr_context *ctx, const int path_idx, const int state_changed)
{
    if (state_changed && is_tcp_type(ctx->service.type))
    {
        if (ctx->health_interval.control == POTR_TIME_CONTROL_VALUE &&
            !cplat_timespan_is_zero(ctx->health_interval.value) &&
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
    cplat_monotonic_time now;
    int i;
    int alive_before;
    int should_wake_health = 0;
    int path_state_changed = 0;

    if (ctx->health_timeout.control != POTR_TIME_CONTROL_VALUE || cplat_timespan_is_zero(ctx->health_timeout.value))
    {
        return;
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
        return;
    }

    alive_before = cplat_atomic_load_i32(&ctx->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE);

    /* パスごとのタイムアウトを判定し、peer_port をクリアする。 */
    for (i = 0; i < ctx->n_path; i++)
    {
        cplat_timespan elapsed = {0};

        if (!potr_internal_optional_monotonic_time_is_set(&ctx->path_last_recv_at[i]))
        {
            continue;
        }

        if (elapsed_status(now, ctx->path_last_recv_at[i].value, ctx->health_timeout.value, &elapsed) <= 0)
        {
            continue;
        }

        int state_changed = thread_recv_set_path_ping_state(&ctx->path_ping_state[i], POTR_PING_STATE_ABNORMAL);
        should_wake_health |= state_changed;
        path_state_changed |= state_changed;
        ctx->peer_port[i] = 0;
        potr_internal_optional_monotonic_time_clear(&ctx->path_last_recv_at[i]);

        /*
             * UNICAST_BIDIR の RECEIVER で動的学習したアドレス・ポートだけをリセットする (再接続を許可)。
             * SENDER の宛先は設定 (dst_addr:dst_port) で固定のため保持する。
             */
        if (type_learns_udp_destination(ctx->service.type, ctx->role))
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

    if (path_state_changed)
    {
        thread_recv_sync_path_state(slot);
    }

    /* 全体の health_alive を判定する。経路同期で 0 へ遷移した直後もサービス全体の切断処理を行う。 */
    if ((alive_before == 0 && cplat_atomic_load_i32(&ctx->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0) ||
        !potr_internal_optional_monotonic_time_is_set(&ctx->last_recv_at))
    {
        return;
    }

    {
        cplat_timespan elapsed = {0};
        int status = elapsed_status(now, ctx->last_recv_at.value, ctx->health_timeout.value, &elapsed);
        if (status < 0)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "recv: cannot calculate health interval");
            return;
        }

        if (status > 0)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "recv[service_id=%" PRId64 "]: DISCONNECTED (timeout %" PRId64 ".%09" PRId64 "s)",
                       ctx->service.service_id, elapsed.tv_sec, elapsed.tv_nsec);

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
            potr_internal_optional_monotonic_time_clear(&ctx->last_recv_at);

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

/* Doxygen コメントは、宣言に記載 */

static int elapsed_status(cplat_monotonic_time now, cplat_monotonic_time since, cplat_timespan timeout,
                          cplat_timespan *elapsed_out)
{
    int order = 0;

    if (cplat_monotonic_time_difference(&now, &since, elapsed_out) != CPLAT_OK ||
        cplat_timespan_compare(elapsed_out, &timeout, &order) != CPLAT_OK)
    {
        return -1;
    }

    return order >= 0;
}
