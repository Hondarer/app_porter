/**
 *******************************************************************************
 *  @file           potr_health_thread.c
 *  @brief          ヘルス チェックを行うスレッドを実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/08
 *  @version        1.0.0
 *
 *  非 TCP 通信種別で動作する定周期 PING 送信スレッドです。\n
 *  実効 health_interval の周期で PING パケットを送信します。\n
 *  一方向通信では送信のみ、双方向通信では request/reply 形式の PING 送信を担います。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>
#include <porter/infra/potr_send_queue.h>
#include <string.h>
#include <inttypes.h>
#include <stdbool.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/porter_spec.h>

#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/window.h>
#include <porter/potr_context.h>
#include <porter/potr_peer_table.h>
#include <porter/thread/potr_health_thread.h>
#include <porter/infra/potr_trace.h>
#include <porter/infra/potr_result.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/trace/trace_point.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>

#include "thread_recv_session.h"

static int latest_health_signal(const potr_internal_health_send_state *state, cplat_monotonic_time *latest_out);
static int at_or_after(const cplat_monotonic_time *left, const cplat_monotonic_time *right);
static int add_timespan(const cplat_monotonic_time *time, cplat_timespan span, cplat_monotonic_time *result_out);
static void signal_health_thread(potr_context *ctx, int path_idx);
static int health_wait_next_send(potr_context *ctx, int path_idx, cplat_timespan interval);
static int health_wait_group_ping_due(potr_context *ctx, cplat_monotonic_time *next_due, cplat_timespan interval);
static int wait_oneway_udp_ping_due(potr_context *ctx, cplat_monotonic_time initial_ping_due,
                                    cplat_monotonic_time last_logged_data[POTR_MAX_PATH],
                                    int has_logged_data[POTR_MAX_PATH]);
static int tcp_write_ping_locked(potr_context *ctx, int path_idx, int force);
static int tcp_send_ping_packet(potr_context *ctx, int path_idx);
static void health_thread_func(void *arg);
static void tcp_health_thread_func(void *arg);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_tcp_send_ping_now(potr_context *ctx, int path_idx)
{
    return tcp_send_ping_packet(ctx, path_idx);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_tcp_announce_ping_state_locked(potr_context *ctx, int path_idx)
{
    return tcp_write_ping_locked(ctx, path_idx, 0);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_health_thread_start(potr_context *ctx)
{
    if (ctx == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (ctx->health_interval.control != POTR_TIME_CONTROL_VALUE || cplat_timespan_is_zero(ctx->health_interval.value))
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "health_thread[service_id=%" PRId64 "]: disabled (health interval is disabled)",
                   ctx->service.service_id);
        return POTR_OK;
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
               "health_thread[service_id=%" PRId64 "]: starting (interval=%" PRId64 ".%09" PRId64 "s)",
               ctx->service.service_id, ctx->health_interval.value.tv_sec, ctx->health_interval.value.tv_nsec);

    /*
     * 同期資源はサービスが事前に生成して所有する。
     * 単体テスト等で直接呼ばれた場合のみ未生成分を補い、開始失敗時は自らが生成した分だけ回収する。
     */
    {
        int created_mutex = 0;
        int created_wakeup = 0;

        if (ctx->health_mutex[0] == NULL)
        {
            if (cplat_local_lock_create(&ctx->health_mutex[0]) != CPLAT_OK)
            {
                /* 同期資源生成 API は詳細原因を提供しない */
                return POTR_ERR_UNKNOWN;
            }

            created_mutex = 1;
        }

        if (ctx->health_wakeup[0] == NULL)
        {
            if (cplat_condvar_create(&ctx->health_wakeup[0]) != CPLAT_OK)
            {
                if (created_mutex)
                {
                    cplat_local_lock_dispose(ctx->health_mutex[0]);
                    ctx->health_mutex[0] = NULL;
                }

                return POTR_ERR_UNKNOWN;
            }

            created_wakeup = 1;
        }

        cplat_local_lock_lock(ctx->health_mutex[0], cplat_timespan_infinity());

        /*
         * 片方向 UDP 以外は開始時の即時 PING を保留要求として記録する。
         * 片方向 UDP は開始直後の即時送信を行わない。
         */
        ctx->health_send_pending[0] = type_uses_immediate_health_ping(ctx->service.type) ? 1 : 0;
        cplat_atomic_store_i32(&ctx->health_running[0], 1, CPLAT_MEMORY_ORDER_RELEASE);
        cplat_local_lock_unlock(ctx->health_mutex[0]);

        if (cplat_thread_create(&ctx->health_thread[0], health_thread_func, ctx) != CPLAT_OK)
        {
            cplat_local_lock_lock(ctx->health_mutex[0], cplat_timespan_infinity());
            cplat_atomic_store_i32(&ctx->health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
            ctx->health_send_pending[0] = 0;
            cplat_local_lock_unlock(ctx->health_mutex[0]);

            if (created_wakeup)
            {
                cplat_condvar_dispose(ctx->health_wakeup[0]);
                ctx->health_wakeup[0] = NULL;
            }

            if (created_mutex)
            {
                cplat_local_lock_dispose(ctx->health_mutex[0]);
                ctx->health_mutex[0] = NULL;
            }

            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "health_thread[service_id=%" PRId64 "]: thread create failed",
                       ctx->service.service_id);

            /* cplat のスレッド生成失敗には、porter の分類へ変換できる詳細コードがない。 */
            return POTR_ERR_UNKNOWN;
        }
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_health_thread_stop(potr_context *ctx)
{
    if (ctx == NULL || ctx->health_thread[0] == NULL)
    {
        return;
    }

    cplat_local_lock_lock(ctx->health_mutex[0], cplat_timespan_infinity());
    cplat_atomic_store_i32(&ctx->health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_condvar_broadcast(ctx->health_wakeup[0]);
    cplat_local_lock_unlock(ctx->health_mutex[0]);

    cplat_thread_join(ctx->health_thread[0], cplat_timespan_infinity());

    ctx->health_thread[0] = NULL;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_health_thread_wake(potr_context *ctx)
{
    signal_health_thread(ctx, 0);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_tcp_health_thread_start(potr_context *ctx, int path_idx)
{
    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (ctx->health_interval.control != POTR_TIME_CONTROL_VALUE || cplat_timespan_is_zero(ctx->health_interval.value))
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "tcp_health_thread[service_id=%" PRId64 " path=%d]: disabled",
                   ctx->service.service_id, path_idx);
        return POTR_OK;
    }

    cplat_local_lock_lock(ctx->health_mutex[path_idx], cplat_timespan_infinity());

    /* 前のスレッドの回収が終わるまで、同じ path のハンドルを再利用しない。 */
    while (ctx->health_stopping[path_idx] != 0)
    {
        cplat_condvar_wait(ctx->health_wakeup[path_idx], ctx->health_mutex[path_idx], cplat_timespan_infinity());
    }

    if (cplat_atomic_load_i32(&ctx->close_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        cplat_local_lock_unlock(ctx->health_mutex[path_idx]);
        return POTR_ERR_CANCELED;
    }

    if (ctx->health_thread[path_idx] != NULL)
    {
        cplat_local_lock_unlock(ctx->health_mutex[path_idx]);
        return POTR_OK;
    }

    ctx->health_args[path_idx].ctx = ctx;
    ctx->health_args[path_idx].path_idx = path_idx;

    if (ctx->tcp_lifecycle_mutex[path_idx] != NULL)
    {
        cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[path_idx], cplat_timespan_infinity());
        ctx->health_args[path_idx].generation = ctx->tcp_conn_generation[path_idx];
        ctx->health_args[path_idx].fd = ctx->tcp_conn_fd[path_idx];
        ctx->health_args[path_idx].watch = ctx->tcp_conn_watch[path_idx];
        ctx->health_args[path_idx].cancel = ctx->tcp_conn_cancel[path_idx];
        cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[path_idx]);
    }

    ctx->health_send_pending[path_idx] = 0;
    cplat_atomic_store_i32(&ctx->health_running[path_idx], 1, CPLAT_MEMORY_ORDER_RELEASE);

    if (cplat_thread_create(&ctx->health_thread[path_idx], tcp_health_thread_func, &ctx->health_args[path_idx]) !=
        CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->health_running[path_idx], 0, CPLAT_MEMORY_ORDER_RELEASE);
        cplat_local_lock_unlock(ctx->health_mutex[path_idx]);
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "tcp_health_thread[service_id=%" PRId64 " path=%d]: thread create failed",
                   ctx->service.service_id, path_idx);

        /* cplat のスレッド生成失敗には、porter の分類へ変換できる詳細コードがない。 */
        return POTR_ERR_UNKNOWN;
    }

    cplat_local_lock_unlock(ctx->health_mutex[path_idx]);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_tcp_health_thread_stop(potr_context *ctx, int path_idx)
{
    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH)
    {
        return;
    }

    /* 起動前の失敗で同期資源が未生成なら、回収するスレッドもない。 */
    if (ctx->health_mutex[path_idx] == NULL)
    {
        return;
    }

    cplat_local_lock_lock(ctx->health_mutex[path_idx], cplat_timespan_infinity());

    /* close と接続管理の停止要求が重なっても、join を実行する呼び出しは 1 つにする。 */
    while (ctx->health_stopping[path_idx] != 0)
    {
        cplat_condvar_wait(ctx->health_wakeup[path_idx], ctx->health_mutex[path_idx], cplat_timespan_infinity());
    }

    if (ctx->health_thread[path_idx] == NULL)
    {
        cplat_local_lock_unlock(ctx->health_mutex[path_idx]);
        return;
    }

    ctx->health_stopping[path_idx] = 1;
    cplat_atomic_store_i32(&ctx->health_running[path_idx], 0, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_condvar_broadcast(ctx->health_wakeup[path_idx]);
    cplat_local_lock_unlock(ctx->health_mutex[path_idx]);

    /* health 自身も health_mutex を取得するため、ロックを保持したまま終了を待たない。 */
    cplat_thread_join(ctx->health_thread[path_idx], cplat_timespan_infinity());

    cplat_local_lock_lock(ctx->health_mutex[path_idx], cplat_timespan_infinity());

    ctx->health_thread[path_idx] = NULL;
    ctx->health_stopping[path_idx] = 0;
    cplat_condvar_broadcast(ctx->health_wakeup[path_idx]);
    cplat_local_lock_unlock(ctx->health_mutex[path_idx]);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_tcp_health_thread_wake(potr_context *ctx, int path_idx)
{
    signal_health_thread(ctx, path_idx);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_tcp_health_thread_wake_all(potr_context *ctx)
{
    int i;

    if (ctx == NULL)
    {
        return;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        signal_health_thread(ctx, i);
    }
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_health_send_state potr_internal_health_send_state_load(potr_context *ctx, int path_idx)
{
    potr_internal_health_send_state state = {0};

    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH || ctx->health_mutex[0] == NULL)
    {
        return state;
    }

    if (cplat_local_lock_lock(ctx->health_mutex[0], cplat_timespan_infinity()) != CPLAT_OK)
    {
        return state;
    }

    state = ctx->health_send_state[path_idx];
    cplat_local_lock_unlock(ctx->health_mutex[0]);

    return state;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_health_send_ping_record(potr_context *ctx, int path_idx, cplat_monotonic_time sent_at)
{
    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH || ctx->health_mutex[0] == NULL)
    {
        return;
    }

    if (cplat_local_lock_lock(ctx->health_mutex[0], cplat_timespan_infinity()) != CPLAT_OK)
    {
        return;
    }

    ctx->health_send_state[path_idx].last_ping_send_at = sent_at;
    ctx->health_send_state[path_idx].has_last_ping_send = 1;
    cplat_local_lock_unlock(ctx->health_mutex[0]);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_health_send_data_record(potr_context *ctx, int path_idx, cplat_monotonic_time sent_at)
{
    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH || ctx->health_mutex[0] == NULL)
    {
        return;
    }

    if (cplat_local_lock_lock(ctx->health_mutex[0], cplat_timespan_infinity()) != CPLAT_OK)
    {
        return;
    }

    ctx->health_send_state[path_idx].last_valid_data_send_at = sent_at;
    ctx->health_send_state[path_idx].has_last_valid_data_send = 1;
    cplat_local_lock_unlock(ctx->health_mutex[0]);
}

static int latest_health_signal(const potr_internal_health_send_state *state, cplat_monotonic_time *latest_out)
{
    int order = 0;

    if (state == NULL || latest_out == NULL || (!state->has_last_ping_send && !state->has_last_valid_data_send))
    {
        return 0;
    }

    if (!state->has_last_ping_send)
    {
        *latest_out = state->last_valid_data_send_at;
        return 1;
    }

    if (!state->has_last_valid_data_send)
    {
        *latest_out = state->last_ping_send_at;
        return 1;
    }

    if (cplat_monotonic_time_compare(&state->last_ping_send_at, &state->last_valid_data_send_at, &order) != CPLAT_OK)
    {
        return 0;
    }

    *latest_out = order >= 0 ? state->last_ping_send_at : state->last_valid_data_send_at;

    return 1;
}

static int at_or_after(const cplat_monotonic_time *left, const cplat_monotonic_time *right)
{
    int order = -1;
    return cplat_monotonic_time_compare(left, right, &order) == CPLAT_OK && order >= 0;
}

static int add_timespan(const cplat_monotonic_time *time, cplat_timespan span, cplat_monotonic_time *result_out)
{
    return cplat_monotonic_time_add_timespan(time, &span, result_out);
}

/* 指定パスのヘルス スレッドへ送信要求を記録し、起床シグナルを送信する。 */
static void signal_health_thread(potr_context *ctx, int path_idx)
{
    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH || ctx->health_mutex[path_idx] == NULL ||
        ctx->health_wakeup[path_idx] == NULL)
    {
        return;
    }

    cplat_local_lock_lock(ctx->health_mutex[path_idx], cplat_timespan_infinity());

    if (cplat_atomic_load_i32(&ctx->health_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        ctx->health_send_pending[path_idx] = 1;
        cplat_condvar_signal(ctx->health_wakeup[path_idx]);
    }

    cplat_local_lock_unlock(ctx->health_mutex[path_idx]);
}

/*
 * 次の PING 送信まで待機する (path_idx 版)。
 * 同じロックの下で停止、保留要求 (health_send_pending)、絶対期限を繰り返し確認する。
 * 停止は保留要求より優先する。要求がある場合は 0 へ消費してからロックを解放し、1 を返す。
 * 周期期限切れでも同じロックの下で保留要求を確認・消費してから 1 を返す。
 * 見せかけの起床では絶対期限を延長しない。
 * 戻り値: 1 = 送信へ進む、0 = 停止または致命的失敗。
 */
static int health_wait_next_send(potr_context *ctx, int path_idx, cplat_timespan interval)
{
    int has_deadline = 0;
    cplat_monotonic_time deadline = {0};

    cplat_local_lock_lock(ctx->health_mutex[path_idx], cplat_timespan_infinity());

    for (;;)
    {
        cplat_monotonic_time now;
        cplat_timespan remaining;
        int wait_result;

        if (cplat_atomic_load_i32(&ctx->health_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) == 0 ||
            cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) != POTR_OK)
        {
            cplat_local_lock_unlock(ctx->health_mutex[path_idx]);
            return 0;
        }

        if (ctx->health_send_pending[path_idx] != 0)
        {
            ctx->health_send_pending[path_idx] = 0;
            cplat_local_lock_unlock(ctx->health_mutex[path_idx]);
            return 1;
        }

        if (cplat_monotonic_time_now(&now) != CPLAT_OK)
        {
            cplat_local_lock_unlock(ctx->health_mutex[path_idx]);
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
            return 0;
        }

        if (!has_deadline)
        {
            if (add_timespan(&now, interval, &deadline) != CPLAT_OK)
            {
                cplat_local_lock_unlock(ctx->health_mutex[path_idx]);
                cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
                potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
                return 0;
            }

            has_deadline = 1;
        }

        if (at_or_after(&now, &deadline))
        {
            /* 周期の期限切れ。同じロックの下で保留要求が 0 であることを確認済みのため送信へ進む。 */
            cplat_local_lock_unlock(ctx->health_mutex[path_idx]);
            return 1;
        }

        if (cplat_monotonic_time_difference(&deadline, &now, &remaining) != CPLAT_OK)
        {
            cplat_local_lock_unlock(ctx->health_mutex[path_idx]);
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
            return 0;
        }

        wait_result = cplat_condvar_wait(ctx->health_wakeup[path_idx], ctx->health_mutex[path_idx], remaining);
        if (wait_result != CPLAT_OK && wait_result != CPLAT_ERR_TIMEOUT)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "health[service_id=%" PRId64 " path=%d]: wait failed (result=%d)",
                       ctx->service.service_id, path_idx, wait_result);
        }
    }
}

/*
 * GROUP の PING を一定の間隔 (最後の送信完了ではなく予定時刻基準) で待機する。
 * 割り込み要求は予定の位相を崩さずに即時送信へ進める。
 */
static int health_wait_group_ping_due(potr_context *ctx, cplat_monotonic_time *next_due, cplat_timespan interval)
{
    cplat_local_lock_lock(ctx->health_mutex[0], cplat_timespan_infinity());

    for (;;)
    {
        cplat_monotonic_time now;
        cplat_timespan remaining;
        int wait_result;

        if (cplat_atomic_load_i32(&ctx->health_running[0], CPLAT_MEMORY_ORDER_ACQUIRE) == 0 ||
            cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) != POTR_OK)
        {
            cplat_local_lock_unlock(ctx->health_mutex[0]);
            return 0;
        }

        if (ctx->health_send_pending[0] != 0)
        {
            ctx->health_send_pending[0] = 0;
            cplat_local_lock_unlock(ctx->health_mutex[0]);
            return 1;
        }

        if (cplat_monotonic_time_now(&now) != CPLAT_OK)
        {
            cplat_local_lock_unlock(ctx->health_mutex[0]);
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
            return 0;
        }

        if (at_or_after(&now, next_due))
        {
            do
            {
                if (add_timespan(next_due, interval, next_due) != CPLAT_OK)
                {
                    cplat_local_lock_unlock(ctx->health_mutex[0]);
                    cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
                    potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
                    return 0;
                }
            } while (at_or_after(&now, next_due));

            cplat_local_lock_unlock(ctx->health_mutex[0]);
            return 1;
        }

        if (cplat_monotonic_time_difference(next_due, &now, &remaining) != CPLAT_OK)
        {
            cplat_local_lock_unlock(ctx->health_mutex[0]);
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
            return 0;
        }

        wait_result = cplat_condvar_wait(ctx->health_wakeup[0], ctx->health_mutex[0], remaining);
        if (wait_result != CPLAT_OK && wait_result != CPLAT_ERR_TIMEOUT)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "health[service_id=%" PRId64 " path=0]: wait failed (result=%d)",
                       ctx->service.service_id, wait_result);
        }
    }
}

/*
 * 次回 PING 送信時刻まで待機する。PING を送信すべきなら 1、health_running 停止なら 0 を返す。
 * 待機結果の判定 (真偽値) を返す述語のため共通結果コードの適用対象外である。
 */
static int wait_oneway_udp_ping_due(potr_context *ctx, cplat_monotonic_time initial_ping_due,
                                    cplat_monotonic_time last_logged_data[POTR_MAX_PATH],
                                    int has_logged_data[POTR_MAX_PATH])
{
    while (cplat_atomic_load_i32(&ctx->health_running[0], CPLAT_MEMORY_ORDER_ACQUIRE) != 0 &&
           cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) == POTR_OK)
    {
        cplat_monotonic_time now;
        cplat_monotonic_time due;
        int has_due = 0;
        int i;

        if (cplat_monotonic_time_now(&now) != CPLAT_OK)
        {
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
            return 0;
        }

        for (i = 0; i < ctx->n_path; i++)
        {
            potr_internal_health_send_state state = potr_internal_health_send_state_load(ctx, i);
            cplat_monotonic_time last_signal;
            cplat_monotonic_time path_due = initial_ping_due;
            int order = 0;

            if (latest_health_signal(&state, &last_signal) &&
                add_timespan(&last_signal, ctx->health_interval.value, &path_due) != CPLAT_OK)
            {
                cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
                potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
                return 0;
            }

            if (!has_due || (cplat_monotonic_time_compare(&path_due, &due, &order) == CPLAT_OK && order < 0))
            {
                due = path_due;
                has_due = 1;
            }
        }

        if (has_due && at_or_after(&now, &due))
        {
            return 1;
        }

        for (i = 0; i < ctx->n_path; i++)
        {
            potr_internal_health_send_state state = potr_internal_health_send_state_load(ctx, i);
            int order = 0;
            bool same_as_logged = false;

            if (state.has_last_valid_data_send &&
                (!state.has_last_ping_send ||
                 (cplat_monotonic_time_compare(&state.last_valid_data_send_at, &state.last_ping_send_at, &order) ==
                      CPLAT_OK &&
                  order >= 0)) &&
                (!has_logged_data[i] ||
                 (cplat_monotonic_time_equals(&state.last_valid_data_send_at, &last_logged_data[i], &same_as_logged) ==
                      CPLAT_OK &&
                  !same_as_logged)))
            {
                cplat_monotonic_time path_due;

                if (add_timespan(&state.last_valid_data_send_at, ctx->health_interval.value, &path_due) != CPLAT_OK)
                {
                    cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
                    potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
                    return 0;
                }

                if (!at_or_after(&now, &path_due))
                {
                    cplat_timespan remaining;

                    if (cplat_monotonic_time_difference(&path_due, &now, &remaining) == CPLAT_OK)
                    {
                        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                                   "health[service_id=%" PRId64 "]: suppress PING due to recent DATA"
                                   " (remaining=%" PRId64 ".%09" PRId64 "s)",
                                   ctx->service.service_id, remaining.tv_sec, remaining.tv_nsec);
                    }
                }

                last_logged_data[i] = state.last_valid_data_send_at;
                has_logged_data[i] = 1;
            }
        }

        {
            cplat_timespan remaining;

            if (!has_due || cplat_monotonic_time_difference(&due, &now, &remaining) != CPLAT_OK ||
                !health_wait_next_send(ctx, 0, remaining))
            {
                return 0;
            }
        }
    }

    return 0;
}

/*
 * TCP 接続の指定パスへ、現在の経路状態を載せた PING パケットを書き込む。
 * 呼び出し元は send_window_mutex と tcp_send_mutex[path_idx] をこの順に保持する。
 * 経路状態の採取と書き込みを同じクリティカル セクションで行い、同一 path で
 * 古い経路状態を後から届ける順序逆転を防ぐ。順序が崩れると、相手端の remote_path_ping_state が
 * NORMAL から UNDEFINED へ後退し、瞬間的に DISCONNECTED と判定される。
 * force が 0 の場合は、この接続で通知済みの経路状態が現在と同じであれば書き込まない。
 * 書き込みに成功した経路状態は通知済みとして記録する。
 * 成功時は POTR_OK、失敗時はエラー コードを返す。
 */
static int tcp_write_ping_locked(potr_context *ctx, int path_idx, int force)
{
    potr_packet ping_pkt;
    potr_internal_packet_session_hdr shdr = {0};
    uint8_t health_states[POTR_MAX_PATH];
    uint8_t wire_buf[POTR_PACKET_HEADER_SIZE + POTR_MAX_PATH + POTR_CRYPTO_TAG_SIZE];
    size_t wire_size;
    cplat_error detail;
    int build_result;
    int send_result;

    if (ctx->tcp_conn_fd[path_idx] == CPLAT_INVALID_SOCKET)
    {
        return POTR_ERR_DISCONNECTED;
    }

    copy_path_ping_state(health_states, ctx->path_ping_state, POTR_MAX_PATH);

    if (!force && ctx->tcp_ping_announced[path_idx] != 0 &&
        memcmp(health_states, ctx->tcp_announced_ping_state[path_idx], POTR_MAX_PATH) == 0)
    {
        return POTR_OK;
    }

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);
    build_result = potr_internal_packet_build_ping(&ping_pkt, &shdr, ctx->send_window.next_seq, health_states,
                                                   (uint16_t)POTR_MAX_PATH);
    if (build_result != POTR_OK)
    {
        return build_result;
    }

    wire_size = sizeof(wire_buf);
    build_result = potr_internal_packet_seal_for_context(ctx, &ctx->tx_session, &ping_pkt, wire_buf, &wire_size);
    if (build_result != POTR_OK)
    {
        return build_result;
    }

    send_result = potr_internal_tcp_send_all_locked(ctx, path_idx, wire_buf, wire_size, NULL, &detail);
    potr_internal_trace_point_send(ctx, path_idx, &ping_pkt, wire_buf, wire_size, NULL, send_result, 0);

    if (send_result != POTR_OK)
    {
        return send_result;
    }

    memcpy(ctx->tcp_announced_ping_state[path_idx], health_states, POTR_MAX_PATH);
    ctx->tcp_ping_announced[path_idx] = 1;

    return POTR_OK;
}

/*
 * TCP 接続の指定パスへ PING パケットを送信する。
 * 成功時は POTR_OK、失敗時はエラー コードを返す。
 */
static int tcp_send_ping_packet(potr_context *ctx, int path_idx)
{
    int send_result;

    if (ctx == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (cplat_atomic_load_i32(&ctx->close_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        return POTR_ERR_CANCELED;
    }

    if (cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) == 0 ||
        ctx->tcp_conn_fd[path_idx] == CPLAT_INVALID_SOCKET)
    {
        return POTR_ERR_DISCONNECTED;
    }

    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->tcp_send_mutex[path_idx], cplat_timespan_infinity());
    send_result = tcp_write_ping_locked(ctx, path_idx, 1);
    cplat_local_lock_unlock(ctx->tcp_send_mutex[path_idx]);
    cplat_local_lock_unlock(ctx->send_window_mutex);

    return send_result;
}

/*
 * ====================================================================
 * 非 TCP (UDP/マルチキャスト) 用ヘルス チェック スレッド本体
 * ====================================================================
 */
static void health_thread_func(void *arg)
{
    potr_context *ctx = (potr_context *)arg;
    potr_internal_packet_session_hdr shdr = {0};
    int is_oneway_udp = is_oneway_udp_type(ctx->service.type);
    int is_group = is_group_type(ctx->service.type);
    cplat_monotonic_time initial_ping_due;
    cplat_monotonic_time group_next_ping_due;
    cplat_monotonic_time last_logged_data[POTR_MAX_PATH] = {{0}};
    int has_logged_data[POTR_MAX_PATH] = {0};

    if (cplat_monotonic_time_now(&initial_ping_due) != CPLAT_OK ||
        add_timespan(&initial_ping_due, ctx->health_interval.value, &initial_ping_due) != CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
        cplat_atomic_store_i32(&ctx->health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
        return;
    }

    shdr.service_id = ctx->service.service_id;
    group_next_ping_due = initial_ping_due;

    /* 1:1 モード: session はコンテキストから取得する (N:1 は後述のループで各ピアから取得)。 */
    if (!ctx->is_multi_peer)
    {
        shdr.session_id = ctx->session_id;
        session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);
    }

    while (cplat_atomic_load_i32(&ctx->health_running[0], CPLAT_MEMORY_ORDER_ACQUIRE) != 0 &&
           cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) == POTR_OK)
    {
        if (is_oneway_udp)
        {
            if (!wait_oneway_udp_ping_due(ctx, initial_ping_due, last_logged_data, has_logged_data))
            {
                break;
            }
        }
        else if (is_group)
        {
            if (!health_wait_group_ping_due(ctx, &group_next_ping_due, ctx->health_interval.value))
            {
                break;
            }
        }
        else
        {
            if (!health_wait_next_send(ctx, 0, ctx->health_interval.value))
            {
                break;
            }
        }

        /* PING を送信する。 */
        if (ctx->is_multi_peer)
        {
            /* N:1 / GROUP モード: アクティブ全ピアへ PING を送信する。 */
            int i;
            cplat_monotonic_time now = {0, 0};

            if (is_group)
            {
                (void)cplat_monotonic_time_now(&now);
            }

            cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

            for (i = 0;
                 i < ctx->max_peers && cplat_atomic_load_i32(&ctx->health_running[0], CPLAT_MEMORY_ORDER_ACQUIRE) != 0;
                 i++)
            {
                potr_packet ping_pkt;
                potr_internal_packet_session_hdr peer_shdr = {0};
                uint32_t seq;
                size_t wire_size;
                uint8_t health_states[POTR_MAX_PATH];
                int k;

                if (!ctx->peers[i].active)
                {
                    continue;
                }

                if (is_group && potr_internal_peer_group_explicit_disconnected(&ctx->peers[i], now) != 0)
                {
                    continue;
                }

                if (is_group && ctx->service.auth == POTR_AUTH_CERT)
                {
                    int cert_ready;

                    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
                    cert_ready = ctx->peers[i].certificate.established;
                    cplat_local_lock_unlock(ctx->certificate_mutex);

                    if (cert_ready == 0)
                    {
                        continue;
                    }
                }

                peer_shdr.service_id = ctx->service.service_id;
                peer_shdr.member_id = ctx->self_member_id;
                peer_shdr.session_id = ctx->peers[i].session_id;
                session_ts_to_hdr(&ctx->peers[i].session_ts, &peer_shdr.session_tv_sec, &peer_shdr.session_tv_nsec);

                cplat_local_lock_lock(ctx->peers[i].send_window_mutex, cplat_timespan_infinity());
                seq = ctx->peers[i].send_window.next_seq;

                if (is_group && is_raw_type(ctx->service.type))
                {
                    memset(health_states, POTR_PING_STATE_UNDEFINED, POTR_MAX_PATH);
                }
                else
                {
                    /* N:1 (UNICAST_BIDIR_N1) は双方向 PING。ピアごとの自端パス受信状態をペイロードに設定する。 */
                    copy_path_ping_state(health_states, ctx->peers[i].path_ping_state, POTR_MAX_PATH);
                }

                /*
                 * パケットとヘッダーはどちらもローカル変数のアドレスで、NULL の場合だけ失敗する契約のため、
                 * 戻り値は明示的に破棄する。
                 */
                (void)potr_internal_packet_build_ping(&ping_pkt, &peer_shdr, seq, health_states,
                                                      (uint16_t)POTR_MAX_PATH);
                cplat_local_lock_unlock(ctx->peers[i].send_window_mutex);

                for (k = 0; k < (int)POTR_MAX_PATH; k++)
                {
                    uint8_t wire_buf[POTR_PACKET_HEADER_SIZE + POTR_MAX_PATH + POTR_CRYPTO_TAG_SIZE];
                    int peer_send_result;
                    int seal_result;

                    if (endpoint_is_unset(&ctx->peers[i].dest_addr[k]) || potr_internal_udp_path_is_open(ctx, k) == 0)
                    {
                        continue;
                    }

                    wire_size = sizeof(wire_buf);

                    if (is_group)
                    {
                        seal_result = potr_internal_packet_seal_for_group_peer(ctx, &ctx->peers[i], &ping_pkt, wire_buf,
                                                                               &wire_size);
                    }
                    else
                    {
                        seal_result = potr_internal_packet_seal_for_context(ctx, &ctx->peers[i].tx_session, &ping_pkt,
                                                                            wire_buf, &wire_size);
                    }

                    if (seal_result != POTR_OK)
                    {
                        break;
                    }

                    /*
                     * PING は次の周期に送り直し、届かない状態が続く経路は相手のヘルス チェックのタイムアウトで検出するため、
                     * 戻り値は記録にだけ使う。
                     */
                    peer_send_result =
                        potr_internal_udp_sendto(ctx, k, wire_buf, wire_size, &ctx->peers[i].dest_addr[k], NULL);
                    potr_internal_trace_point_send(ctx, k, &ping_pkt, wire_buf, wire_size, &ctx->peers[i].dest_addr[k],
                                                   peer_send_result, 0);
                }

                POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "health[service_id=%" PRId64 "]: PING peer=%" PRIu64 " seq=%u",
                           ctx->service.service_id, ctx->peers[i].peer_id, (unsigned)seq);

                if (!is_group &&
                    cplat_atomic_load_i32(&ctx->peers[i].tx_session.exhausted, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
                {
                    thread_recv_disconnect_peer_all_paths(ctx, &ctx->peers[i]);
                    potr_internal_peer_free(ctx, &ctx->peers[i]);
                }
            }

            cplat_local_lock_unlock(ctx->peers_mutex);
        }
        else
        {
            /* 1:1 UDP/マルチキャスト: 単一宛先へ PING を送信する。 */
            potr_packet ping_pkt;
            uint32_t seq;
            size_t wire_size;
            int build_result;
            int sent_any = 0;
            uint8_t health_states[POTR_MAX_PATH];
            int k;

            /*
             * 双方向 PING (UNICAST_BIDIR) のみ自端のパス受信状態を設定する。
             * それ以外 (UNICAST/MULTICAST/BROADCAST/RAW 系) は PING を受信しないため UNDEFINED を設定する。
             */
            if (type_uses_mutual_ping(ctx->service.type))
            {
                copy_path_ping_state(health_states, ctx->path_ping_state, POTR_MAX_PATH);
            }
            else
            {
                memset(health_states, POTR_PING_STATE_UNDEFINED, POTR_MAX_PATH);
            }

            cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
            seq = ctx->send_window.next_seq;
            build_result =
                potr_internal_packet_build_ping(&ping_pkt, &shdr, seq, health_states, (uint16_t)POTR_MAX_PATH);
            cplat_local_lock_unlock(ctx->send_window_mutex);

            if (build_result != POTR_OK)
            {
                continue;
            }

            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "health[service_id=%" PRId64 "]: PING seq=%u",
                       ctx->service.service_id, (unsigned)seq);

            for (k = 0; k < ctx->n_path; k++)
            {
                uint8_t wire_buf[POTR_PACKET_HEADER_SIZE + POTR_MAX_PATH + POTR_CRYPTO_TAG_SIZE];
                int send_ret;

                cplat_monotonic_time ping_time = {0};

                if (is_oneway_udp)
                {
                    potr_internal_health_send_state send_state = potr_internal_health_send_state_load(ctx, k);
                    cplat_monotonic_time last_signal;
                    cplat_monotonic_time path_due = initial_ping_due;
                    int has_signal = latest_health_signal(&send_state, &last_signal);

                    if (cplat_monotonic_time_now(&ping_time) != CPLAT_OK)
                    {
                        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
                        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
                        break;
                    }

                    if (has_signal && add_timespan(&last_signal, ctx->health_interval.value, &path_due) != CPLAT_OK)
                    {
                        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
                        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
                        break;
                    }

                    if (!at_or_after(&ping_time, &path_due))
                    {
                        continue;
                    }
                }

                wire_size = sizeof(wire_buf);
                if (potr_internal_packet_seal_for_context(ctx, &ctx->tx_session, &ping_pkt, wire_buf, &wire_size) !=
                    POTR_OK)
                {
                    break;
                }

                send_ret = potr_internal_udp_sendto(ctx, k, wire_buf, wire_size, &ctx->dest_addr[k], NULL);
                potr_internal_trace_point_send(ctx, k, &ping_pkt, wire_buf, wire_size, &ctx->dest_addr[k], send_ret, 0);

                if (send_ret == POTR_OK)
                {
                    sent_any = 1;

                    if (is_oneway_udp)
                    {
                        potr_internal_health_send_ping_record(ctx, k, ping_time);
                        has_logged_data[k] = 0;
                    }
                }
            }

            if (is_oneway_udp && !sent_any)
            {
                /* 送出失敗による待機なしの再試行を避けます。 */
                if (!health_wait_next_send(ctx, 0, ctx->health_interval.value))
                {
                    break;
                }
            }
        }
    }

    cplat_atomic_store_i32(&ctx->health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);

    return;
}

/*
 * ====================================================================
 * TCP 用ヘルス チェック スレッド本体 (path ごと)
 * ====================================================================
 */
static void tcp_health_thread_func(void *arg)
{
    potr_internal_path_thread_arg *harg = (potr_internal_path_thread_arg *)arg;
    potr_context *ctx = harg->ctx;
    int path_idx = harg->path_idx;
    int send_result;

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "tcp_health[service_id=%" PRId64 " path=%d]: starting",
               ctx->service.service_id, path_idx);

    while (cplat_atomic_load_i32(&ctx->health_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) != 0 &&
           cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) == POTR_OK)
    {
        /* 固定間隔または保留要求まで待機する。 */
        if (!health_wait_next_send(ctx, path_idx, ctx->health_interval.value))
        {
            break;
        }

        /* 終了の処理中 (POTR_ERR_CANCELED) と未接続 (POTR_ERR_DISCONNECTED) は通常の状態のため、トレースへ出さない。 */
        send_result = tcp_send_ping_packet(ctx, path_idx);
        if (send_result != POTR_OK && send_result != POTR_ERR_CANCELED && send_result != POTR_ERR_DISCONNECTED)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "tcp_health[service_id=%" PRId64 " path=%d]: PING send failed (result=%d)",
                       ctx->service.service_id, path_idx, send_result);
        }
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "tcp_health[service_id=%" PRId64 " path=%d]: exited", ctx->service.service_id,
               path_idx);

    return;
}
