/**
 *******************************************************************************
 *  @file           potr_path_event.c
 *  @brief          PATH イベントを処理する内部 helper を実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/04/19
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <string.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>

#include <cplat/runtime/process.h>
#include <cplat/sync/sync.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/potr_path_event.h>
#include <porter/potr_notify.h>

/**
 *  @brief          PING 受信状態が NORMAL かどうかを判定します。
 *  @param[in]      state   判定する PING 受信状態 (POTR_PING_STATE_*)。
 *  @return         POTR_PING_STATE_NORMAL の場合は 1、それ以外は 0 を返します。
 */
static int path_state_is_normal(potr_ping_state state);

/**
 *  @brief          論理接続中の path が 1 本以上存在するかを判定します。
 *  @param[in]      states  POTR_MAX_PATH 要素の path 論理接続状態配列。
 *  @return         1 本以上が接続中の場合は 1、すべて切断の場合は 0 を返します。
 */
static int any_path_alive(const int *states);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_callback_mutex_init(potr_context *ctx)
{
    /* cplat の同期資源生成 API は詳細原因を提供しないため UNKNOWN へ変換する。 */
    if (cplat_local_lock_create(&ctx->callback_mutex) != CPLAT_OK)
    {
        return POTR_ERR_UNKNOWN;
    }

    if (cplat_local_lock_create(&ctx->flow_limit_mutex) != CPLAT_OK)
    {
        cplat_local_lock_dispose(ctx->callback_mutex);
        ctx->callback_mutex = NULL;
        return POTR_ERR_UNKNOWN;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_callback_mutex_dispose(potr_context *ctx)
{
    if (ctx->flow_limit_mutex != NULL)
    {
        cplat_local_lock_dispose(ctx->flow_limit_mutex);
        ctx->flow_limit_mutex = NULL;
    }

    if (ctx->callback_mutex != NULL)
    {
        cplat_local_lock_dispose(ctx->callback_mutex);
        ctx->callback_mutex = NULL;
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_callback_emit_locked(potr_context *ctx, potr_peer_id peer_id, potr_event event, const void *data,
                                        size_t size)
{
    if (ctx != NULL && ctx->callback != NULL)
    {
        if (ctx->notifications != NULL)
        {
            potr_internal_notify_enqueue(ctx, peer_id, event, data, size);
            return;
        }

        /*
         * コールバック内からの API 呼び出しを potr_internal_in_own_callback で判定できるよう、
         * 実行中のスレッドを記録する。callback_mutex により記録は 1 件だけ有効になる。
         */
        cplat_atomic_store_u32(&ctx->callback_tid, cplat_process_get_tid(), CPLAT_MEMORY_ORDER_RELAXED);
        cplat_atomic_store_i32(&ctx->callback_active, 1, CPLAT_MEMORY_ORDER_RELEASE);
        ctx->callback(ctx->service.service_id, peer_id, event, data, size);
        cplat_atomic_store_i32(&ctx->callback_active, 0, CPLAT_MEMORY_ORDER_RELEASE);
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_in_own_callback(const potr_context *ctx)
{
    if (ctx == NULL || cplat_atomic_load_i32(&ctx->callback_active, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        return 0;
    }

    /*
     * スレッド ID は終了したスレッドへ再割り当てされる場合があるが、
     * 記録したスレッドはコールバック実行中で生存しているため、一致は同一スレッドを意味する。
     */
    if (cplat_atomic_load_u32(&ctx->callback_tid, CPLAT_MEMORY_ORDER_RELAXED) == cplat_process_get_tid())
    {
        return 1;
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_callback_emit(potr_context *ctx, potr_peer_id peer_id, potr_event event, const void *data,
                                 size_t size)
{
    if (ctx == NULL || ctx->callback == NULL)
    {
        return;
    }

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
    potr_internal_callback_emit_locked(ctx, peer_id, event, data, size);
    cplat_local_lock_unlock(ctx->callback_mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_zero_path_states(int *states)
{
    memset(states, 0, sizeof(int) * POTR_MAX_PATH);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_copy_oneway_path_states(const potr_context *ctx, int *states)
{
    int k;

    for (k = 0; k < (int)POTR_MAX_PATH; k++)
    {
        states[k] = path_state_is_normal(
            (potr_ping_state)cplat_atomic_load_u8(&ctx->path_ping_state[k], CPLAT_MEMORY_ORDER_RELAXED));
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_copy_bidir_udp_path_states(const potr_context *ctx, int *states)
{
    int k;

    for (k = 0; k < (int)POTR_MAX_PATH; k++)
    {
        states[k] = path_state_is_normal(
                        (potr_ping_state)cplat_atomic_load_u8(&ctx->path_ping_state[k], CPLAT_MEMORY_ORDER_RELAXED)) &&
                    path_state_is_normal((potr_ping_state)ctx->remote_path_ping_state[k]);
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_copy_bidir_n1_path_states(const potr_internal_peer_context *peer, int *states)
{
    int k;

    for (k = 0; k < (int)POTR_MAX_PATH; k++)
    {
        states[k] = path_state_is_normal(
                        (potr_ping_state)cplat_atomic_load_u8(&peer->path_ping_state[k], CPLAT_MEMORY_ORDER_RELAXED)) &&
                    path_state_is_normal((potr_ping_state)peer->remote_path_ping_state[k]);
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_copy_tcp_path_states(const potr_context *ctx, int *states)
{
    int k;

    for (k = 0; k < (int)POTR_MAX_PATH; k++)
    {
        states[k] = (ctx->tcp_conn_fd[k] != CPLAT_INVALID_SOCKET) &&
                    path_state_is_normal(
                        (potr_ping_state)cplat_atomic_load_u8(&ctx->path_ping_state[k], CPLAT_MEMORY_ORDER_RELAXED)) &&
                    path_state_is_normal((potr_ping_state)ctx->remote_path_ping_state[k]);
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_sync_service_path_state_locked(potr_context *ctx, const int *next_states,
                                                  potr_internal_prepared_path_events *prepared)
{
    int k;
    int old_alive;
    int new_alive;

    memset(prepared, 0, sizeof(*prepared));
    memcpy(prepared->final_states, next_states, sizeof(prepared->final_states));

    if (cplat_atomic_load_i32(&ctx->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        old_alive = 1;
    }
    else
    {
        old_alive = 0;
    }

    new_alive = any_path_alive(next_states);

    /* パスの論理接続状態に変化があったパス番号とイベントを記録する。 */
    for (k = 0; k < (int)POTR_MAX_PATH; k++)
    {
        if (ctx->path_logical_alive[k] == next_states[k])
        {
            continue;
        }

        prepared->changed_paths[prepared->changed_count] = k;

        if (next_states[k] != 0)
        {
            prepared->changed_events[prepared->changed_count] = POTR_EVENT_PATH_CONNECTED;
        }
        else
        {
            prepared->changed_events[prepared->changed_count] = POTR_EVENT_PATH_DISCONNECTED;
        }

        prepared->changed_count++;
    }

    memcpy(ctx->path_logical_alive, next_states, sizeof(ctx->path_logical_alive));
    cplat_atomic_store_i32(&ctx->health_alive, new_alive, CPLAT_MEMORY_ORDER_RELEASE);

    /* サービス全体の接続状態に変化があればセッション イベントを記録する。 */
    if (old_alive != new_alive)
    {
        if (new_alive != 0)
        {
            prepared->session_event = POTR_EVENT_CONNECTED;
        }
        else
        {
            prepared->session_event = POTR_EVENT_DISCONNECTED;

            /* 送信の速さの制限の残量を待っている送信スレッドに、送る相手がいなくなったことを確かめ直させる。 */
            potr_internal_send_queue_wake_flow(&ctx->send_queue);
        }
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_sync_peer_path_state_locked(potr_internal_peer_context *peer, const int *next_states,
                                               potr_internal_prepared_path_events *prepared)
{
    int k;
    int old_alive;
    int new_alive;

    memset(prepared, 0, sizeof(*prepared));
    memcpy(prepared->final_states, next_states, sizeof(prepared->final_states));

    if (cplat_atomic_load_i32(&peer->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        old_alive = 1;
    }
    else
    {
        old_alive = 0;
    }

    new_alive = any_path_alive(next_states);

    /* パスの論理接続状態に変化があったパス番号とイベントを記録する。 */
    for (k = 0; k < (int)POTR_MAX_PATH; k++)
    {
        if (peer->path_logical_alive[k] == next_states[k])
        {
            continue;
        }

        prepared->changed_paths[prepared->changed_count] = k;

        if (next_states[k] != 0)
        {
            prepared->changed_events[prepared->changed_count] = POTR_EVENT_PATH_CONNECTED;
        }
        else
        {
            prepared->changed_events[prepared->changed_count] = POTR_EVENT_PATH_DISCONNECTED;
        }

        prepared->changed_count++;
    }

    memcpy(peer->path_logical_alive, next_states, sizeof(peer->path_logical_alive));
    cplat_atomic_store_i32(&peer->health_alive, new_alive, CPLAT_MEMORY_ORDER_RELEASE);

    /* ピア全体の接続状態に変化があればセッション イベントを記録する。 */
    if (old_alive != new_alive)
    {
        if (new_alive != 0)
        {
            prepared->session_event = POTR_EVENT_CONNECTED;
        }
        else
        {
            prepared->session_event = POTR_EVENT_DISCONNECTED;
        }
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_emit_service_path_events_locked(potr_context *ctx,
                                                   const potr_internal_prepared_path_events *prepared)
{
    int k;

    for (k = 0; k < prepared->changed_count; k++)
    {
        potr_internal_callback_emit_locked(ctx, POTR_PEER_NA, prepared->changed_events[k], prepared->final_states,
                                           (size_t)prepared->changed_paths[k]);
    }

    if (prepared->session_event != 0)
    {
        potr_internal_callback_emit_locked(ctx, POTR_PEER_NA, prepared->session_event, NULL, 0);
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_emit_peer_path_events_locked(potr_context *ctx, const potr_internal_peer_context *peer,
                                                const potr_internal_prepared_path_events *prepared)
{
    int k;

    for (k = 0; k < prepared->changed_count; k++)
    {
        potr_internal_callback_emit_locked(ctx, peer->peer_id, prepared->changed_events[k], prepared->final_states,
                                           (size_t)prepared->changed_paths[k]);
    }

    if (prepared->session_event != 0)
    {
        potr_internal_callback_emit_locked(ctx, peer->peer_id, prepared->session_event, NULL, 0);
    }
}

/* Doxygen コメントは、宣言に記載 */

static int path_state_is_normal(potr_ping_state state)
{
    if (state == POTR_PING_STATE_NORMAL)
    {
        return 1;
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

static int any_path_alive(const int *states)
{
    int k;

    for (k = 0; k < (int)POTR_MAX_PATH; k++)
    {
        if (states[k] != 0)
        {
            return 1;
        }
    }

    return 0;
}
