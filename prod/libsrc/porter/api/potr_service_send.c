/**
 *******************************************************************************
 *  @file           potr_service_send.c
 *  @brief          データを送信する potr_service_send 関数を提供します。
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
#include <assert.h>
#include <limits.h>
#include <stdlib.h>
#include <inttypes.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/porter_spec.h>

#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/potr_path_event.h>
#include <porter/potr_peer_table.h>
#include <porter/infra/potr_send_queue.h>
#include <cplat/compress/compress.h>
#include <cplat/runtime/memory_lock.h>
#include <cplat/net/byteorder.h>
#include <porter/infra/potr_trace.h>
#include <porter/trace/trace_recorder.h>

/* 送信フラグは int の flags 引数に論理和で渡すため、int に収まり、互いに重ならないことを確かめる。 */
static_assert((POTR_SEND_COMPRESS | POTR_SEND_BLOCKING) <= (unsigned)INT_MAX &&
                  (POTR_SEND_COMPRESS & POTR_SEND_BLOCKING) == 0U,
              "porter: send flags must fit in int and must not overlap");

static void record_send_result(potr_send_results *results, size_t index, potr_peer_id peer_id, int code);
static size_t elem_payload_capacity(const potr_context *ctx);
static size_t message_entry_count(size_t size, size_t capacity);
static void note_queue_full_if_deferred(potr_context *ctx);

/**
 *  @brief          流量制御の再確認待ちに使う待機時間を返します。
 *  @return         POTR_INTERNAL_FLOW_LIMIT_RECHECK_MS [ms] を変換した時間間隔。
 */
static cplat_timespan flow_recheck_timeout(void);

static int push_message(potr_context *ctx, potr_peer_id peer_id, const uint64_t *epoch, const uint8_t *ptr, size_t size,
                        size_t capacity, uint16_t base_flags, int wait);
static int peer_is_suppressed(potr_context *ctx, potr_peer_id peer_id, potr_internal_optional_monotonic_time *now_out);
static int wait_trace_sendable(potr_context *ctx, int blocking);
static int wait_peer_sendable(potr_context *ctx, potr_peer_id peer_id, int blocking, int record_blocking);
static void wait_deferred_sent(potr_context *ctx, potr_peer_id peer_id, const potr_internal_send_waiter *waiter,
                               int record_blocking);
static int finish_blocking_send(potr_context *ctx, potr_internal_send_waiter *waiter);
static int send_to_peer(potr_context *ctx, potr_peer_id peer_id, const uint64_t *epoch, const uint8_t *ptr, size_t size,
                        int flags, uint16_t base_flags, int record_blocking);
static int send_to_peers_nonblocking(potr_context *ctx, const potr_peer_id *ids, int n_ids, const uint8_t *ptr,
                                     size_t size, uint16_t base_flags);
static int send_impl(potr_context *handle, potr_peer_id peer_id, const void *data, size_t size, int flags,
                     potr_send_results *results);
static int route_and_send(potr_context *ctx, potr_peer_id peer_id, const uint64_t *epoch, const uint8_t *ptr,
                          size_t size, int flags, uint16_t base_flags, potr_send_results *results);
static int send_to_group_peer(potr_context *ctx, potr_peer_id peer_id, const uint8_t *ptr, size_t size,
                              uint16_t base_flags);
static int is_released_station_blocked(potr_context *ctx, potr_peer_id peer_id);

/* Doxygen コメントは、宣言に記載 */

int potr_service_send(potr_context *handle, potr_peer_id peer_id, const void *data, size_t size, int flags,
                      potr_send_results *results)
{
    potr_context *ctx = NULL;
    int ret;

    if (results != NULL)
    {
        results->total = 0U;

        if (results->capacity > 0U && results->items == NULL)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }
    }

    if (handle == NULL)
    {
        return send_impl(NULL, peer_id, data, size, flags, results);
    }

    ret = potr_internal_handle_acquire(handle, &ctx);
    if (ret != POTR_OK)
    {
        return ret;
    }

    ret = send_impl(ctx, peer_id, data, size, flags, results);
    potr_internal_handle_release(ctx);

    return ret;
}

static void record_send_result(potr_send_results *results, size_t index, potr_peer_id peer_id, int code)
{
    if (results == NULL || results->items == NULL || index >= results->capacity)
    {
        return;
    }

    results->items[index].peer_id = peer_id;
    results->items[index].result = code;
    results->items[index]._pad = 0;
}

/*
 * 自局の上限で送る場合に、1 エレメントに格納できるデータ長 [byte] を返す。エレメント ヘッダーと認証タグの分を除く。
 * 自局の上限は送信中に小さくなることがあるため、1 つのメッセージでは 1 回だけ呼び、断片の数の計算と分割に同じ値を使う。
 */
static size_t elem_payload_capacity(const potr_context *ctx)
{
    return potr_internal_plaintext_limit(ctx, potr_internal_payload_limit(ctx)) - POTR_PAYLOAD_ELEM_HDR_SIZE;
}

/*
 * size [byte] のメッセージが占有する送信キューのエントリ数 (断片数) を返す。
 * size は 1 以上、capacity は elem_payload_capacity() の値である。
 */
static size_t message_entry_count(size_t size, size_t capacity)
{
    return (size + capacity - 1U) / capacity;
}

/*
 * N:1 モードで、保留エントリがある状態で送信キューが満杯になった時刻を記録する。
 * 記録だけを行い、ピアの切断や全ピアの走査は行わない。
 * 送信の速さを制限する場合は、保留エントリだけで満杯になったときに限り記録する。送れるエントリが残っていれば、満杯になった
 * 原因は、止まっているピアではなく送信の速さの制限であり、記録すると、原因でないピアを切断することになるためである。
 */
static void note_queue_full_if_deferred(potr_context *ctx)
{
    const int32_t deferred = cplat_atomic_load_i32(&ctx->flow_deferred_total, CPLAT_MEMORY_ORDER_ACQUIRE);
    cplat_monotonic_time now;

    if (!ctx->is_multi_peer || deferred <= 0)
    {
        return;
    }

    if (potr_internal_send_limiter_is_enabled(&ctx->send_limiter) != 0 &&
        potr_internal_send_queue_count_unsent(&ctx->send_queue) > (size_t)deferred)
    {
        return;
    }

    if (cplat_monotonic_time_now(&now) == CPLAT_OK)
    {
        potr_internal_flow_control_note_queue_full(ctx, potr_internal_optional_monotonic_time_some(now));
    }
}

/* Doxygen コメントは、宣言に記載 */

static cplat_timespan flow_recheck_timeout(void)
{
    cplat_timespan timeout = {0, 0};
    (void)cplat_timespan_from_milliseconds((int64_t)POTR_INTERNAL_FLOW_LIMIT_RECHECK_MS, &timeout);

    return timeout;
}

/*
 * 1 メッセージ分を capacity [byte] ごとの断片に分けて、送信キューへ登録する。呼び出し元は登録用ロックを保持する。
 * wait が 0 の場合、呼び出し元は全断片分の空きを確認済みである。登録用ロックの保持中は
 * 他の登録元が空きを減らさないため、確認後の登録は満杯で失敗しない。
 * epoch には、TCP で、接続を確かめる前に取得した破棄の世代を指定する。NULL の場合は、登録する時点の世代を付ける。
 */
static int push_message(potr_context *ctx, potr_peer_id peer_id, const uint64_t *epoch, const uint8_t *ptr, size_t size,
                        size_t capacity, uint16_t base_flags, int wait)
{
    size_t remaining = size;
    int result = POTR_OK;

    while (remaining > 0)
    {
        size_t chunk = remaining;
        uint16_t elem_flags = base_flags;

        if (chunk > capacity)
        {
            chunk = capacity;
            elem_flags |= POTR_FLAG_MORE_FRAG;
        }

        if (remaining != size)
        {
            elem_flags |= POTR_FLAG_CONTINUATION;
        }

        if (wait != 0)
        {
            if (ctx->is_multi_peer)
            {
                uint64_t generation = 0U;

                for (;;)
                {
                    result = potr_internal_send_queue_push(&ctx->send_queue, peer_id, elem_flags, ptr, (uint16_t)chunk);
                    if (result != POTR_ERR_FULL)
                    {
                        break;
                    }

                    /*
                     * キューの mutex を解放した後に保留と妨げを記録する。
                     * キューの mutex の内側から peers_mutex を取得しない。
                     * 待機開始後に保留が増える場合も、区切りごとに満杯と保留を確かめ直す。
                     */
                    note_queue_full_if_deferred(ctx);

                    if (cplat_atomic_load_i32(&ctx->send_thread_running, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
                    {
                        result = POTR_ERR_CANCELED;
                        break;
                    }

                    potr_internal_send_queue_wait_flow(&ctx->send_queue, &generation, flow_recheck_timeout());
                }
            }
            else if (epoch != NULL)
            {
                result = potr_internal_send_queue_push_wait_epoch(&ctx->send_queue, peer_id, *epoch, elem_flags, ptr,
                                                                  (uint16_t)chunk, &ctx->send_thread_running);
            }
            else
            {
                result = potr_internal_send_queue_push_wait(&ctx->send_queue, peer_id, elem_flags, ptr, (uint16_t)chunk,
                                                            &ctx->send_thread_running);
            }
        }
        else if (epoch != NULL)
        {
            result = potr_internal_send_queue_push_epoch(&ctx->send_queue, peer_id, *epoch, elem_flags, ptr,
                                                         (uint16_t)chunk);
        }
        else
        {
            result = potr_internal_send_queue_push(&ctx->send_queue, peer_id, elem_flags, ptr, (uint16_t)chunk);
        }

        if (result != POTR_OK)
        {
            break;
        }

        ptr += chunk;
        remaining -= chunk;
    }

    return result;
}

/*
 * N:1 モードで、宛先のピアが抑制中 (有効な抑制の要求がある、または受けた送出上限に達している) かどうかを返す。
 * now_out には、判定に使った現在時刻を返す。
 * 時刻を取得できない場合は期限を判定できないため、now_out を未設定にし、抑制中でないものとして扱う。
 */
static int peer_is_suppressed(potr_context *ctx, potr_peer_id peer_id, potr_internal_optional_monotonic_time *now_out)
{
    cplat_monotonic_time now;
    int deferred; /* 送信スレッドが保留しているエントリ数。抑制の判定には使わない。 */

    potr_internal_optional_monotonic_time_clear(now_out);

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return 0;
    }

    potr_internal_optional_monotonic_time_set(now_out, now);

    return potr_internal_flow_control_peer_state(ctx, peer_id, now, &deferred, NULL);
}

/*
 * 記録による抑制の間の送信要求を、送信キューが満杯の場合と同じ結果で扱う。
 * 待ち合わせを指定しない送信は、送信キューの空きの有無にかかわらず POTR_ERR_FULL を返す。
 * 待ち合わせを指定した送信は、抑制の解除、close の開始、サービスの継続を妨げる異常のいずれかまで待つ。
 * 書き出しの停滞もここで確かめるため、送信 API だけが動いている場合も抑制が解ける。
 * 記録を使わないサービスと、抑制していない間は、時刻もロックも取得せずに戻る。
 */
static int wait_trace_sendable(potr_context *ctx, int blocking)
{
    uint64_t generation = 0U;

    while (potr_internal_trace_recorder_holds_send(ctx->trace_recorder) != 0)
    {
        int fatal;

        if (blocking == 0)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                       "potr_service_send: service_id=%" PRId64 " suppressed by unwritten trace records",
                       ctx->service.service_id);
            return POTR_ERR_FULL;
        }

        if (cplat_atomic_load_i32(&ctx->send_thread_running, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            return POTR_ERR_CANCELED;
        }

        fatal = (int)cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE);
        if (fatal != POTR_OK)
        {
            return fatal;
        }

        potr_internal_send_queue_wait_flow(&ctx->send_queue, &generation, flow_recheck_timeout());
    }

    return POTR_OK;
}

/*
 * N:1 モードで、抑制中のピア宛の送信要求を扱う。
 * 待ち合わせを指定しない送信は、送信キューの空きの有無にかかわらず POTR_ERR_FULL を返す。
 * 保留が送信キューを占有して、ほかのピア宛の送信を止めないようにするためである。
 * 待ち合わせを指定した送信は、抑制の解除、ピアの切断、close の開始のいずれかまで待つ。
 * record_blocking が非 0 (全ピア宛 POTR_PEER_ALL) で、対象ピアが止める状態であるために拒否または待機する場合は、
 * そのピアに妨げが起きた時点を記録する。特定ピア宛 (record_blocking == 0) では記録しない。
 * 抑制の要求または送出上限を保持しているピアがない場合は、時刻とロックを取得せずに戻る。
 */
static int wait_peer_sendable(potr_context *ctx, potr_peer_id peer_id, int blocking, int record_blocking)
{
    uint64_t generation = 0U;

    if (potr_internal_flow_control_peers_idle(ctx) != 0)
    {
        return POTR_OK;
    }

    for (;;)
    {
        potr_internal_optional_monotonic_time now;

        if (peer_is_suppressed(ctx, peer_id, &now) == 0)
        {
            return POTR_OK;
        }

        if (record_blocking != 0 && potr_internal_optional_monotonic_time_is_set(&now))
        {
            potr_internal_flow_control_peer_mark_blocking(ctx, peer_id, now.value);
        }

        if (blocking == 0)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                       "potr_service_send: service_id=%" PRId64 " peer_id=%" PRIu64 " suppressed by flow control",
                       ctx->service.service_id, peer_id);
            return POTR_ERR_FULL;
        }

        if (cplat_atomic_load_i32(&ctx->send_thread_running, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            return POTR_ERR_CANCELED;
        }

        {
            int fatal = (int)cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE);

            if (fatal != POTR_OK)
            {
                return fatal;
            }
        }

        potr_internal_send_queue_wait_flow(&ctx->send_queue, &generation, flow_recheck_timeout());
    }
}

/*
 * N:1 モードで、送信スレッドが保留した自身のエントリが、すべて送出または破棄されるまで待つ。
 * 保留は、抑制の解除、ピアの切断、送信スレッドの終了のいずれかで終わり、送信スレッドが結果を受け皿へ記録する。
 * record_blocking が非 0 の場合は、待つ間に、止める状態のピアによる妨げを記録する。
 */
static void wait_deferred_sent(potr_context *ctx, potr_peer_id peer_id, const potr_internal_send_waiter *waiter,
                               int record_blocking)
{
    cplat_timespan timeout = cplat_timespan_zero();

    while (potr_internal_send_queue_waiter_wait_deferred(&ctx->send_queue, waiter, timeout) != POTR_OK)
    {
        potr_internal_optional_monotonic_time now;

        if (record_blocking != 0 && peer_is_suppressed(ctx, peer_id, &now) != 0 &&
            potr_internal_optional_monotonic_time_is_set(&now))
        {
            potr_internal_flow_control_peer_mark_blocking(ctx, peer_id, now.value);
        }

        timeout = flow_recheck_timeout();
    }
}

/*
 * ブロッキング送信の受け皿の登録を外し、メッセージの結果を返す。
 * サービスの継続を妨げる異常が起きていれば、その原因コードを優先する。
 */
static int finish_blocking_send(potr_context *ctx, potr_internal_send_waiter *waiter)
{
    int send_result = potr_internal_send_queue_waiter_end(&ctx->send_queue, waiter);
    int fatal = (int)cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE);

    if (fatal != POTR_OK)
    {
        return fatal;
    }

    return send_result;
}

/*
 * 1 つの宛先へメッセージを送信する。N:1 の宛先のピアは、呼び出し元が存在と接続を確認済みである。
 * 同一ハンドルへの並行送信で断片が他のメッセージと交互に並ばないよう、登録の間は登録用ロックを保持する。
 * 待ち合わせを指定しない送信は、全断片分の空きがなければ 1 つも登録せずに POTR_ERR_FULL を返す。
 * 待ち合わせを指定した送信は、空きを待って登録し、最後の断片の送出の完了まで待つ。
 * 断片を送信できなかった場合は、送信スレッドが受け皿に記録した結果を返す。
 * record_blocking が非 0 の場合は、全ピア宛の送信として、止める状態のピアによる妨げを記録する。
 * epoch は push_message() と同じである。
 */
static int send_to_peer(potr_context *ctx, potr_peer_id peer_id, const uint64_t *epoch, const uint8_t *ptr, size_t size,
                        int flags, uint16_t base_flags, int record_blocking)
{
    potr_internal_send_waiter waiter;
    size_t capacity = elem_payload_capacity(ctx);
    int result;

    /* flags はビット フラグであり、POTR_SEND_* 定数は int に収まる。 */
    int blocking = (((unsigned)flags & POTR_SEND_BLOCKING) != 0U);

    result = wait_trace_sendable(ctx, blocking);
    if (result != POTR_OK)
    {
        return result;
    }

    if (ctx->is_multi_peer)
    {
        result = wait_peer_sendable(ctx, peer_id, blocking, record_blocking);
        if (result != POTR_OK)
        {
            return result;
        }
    }

    potr_internal_send_queue_lock_push(&ctx->send_queue);

    if (blocking != 0)
    {
        potr_internal_send_queue_waiter_begin(&ctx->send_queue, &waiter, message_entry_count(size, capacity));
    }

    /*
     * 待ち合わせを指定しない送信は、全断片分の空きを先に確かめる。断片が 1 つの場合は、
     * potr_internal_send_queue_push() が空きの確認と登録を 1 回の排他で行うため、確認を省く。
     */
    if (blocking != 0 || size <= capacity)
    {
        result = POTR_OK;
    }
    else
    {
        result = potr_internal_send_queue_check_space(&ctx->send_queue, message_entry_count(size, capacity));
    }

    if (result == POTR_OK)
    {
        result = push_message(ctx, peer_id, epoch, ptr, size, capacity, base_flags, blocking);
    }

    potr_internal_send_queue_unlock_push(&ctx->send_queue);

    if (result != POTR_OK)
    {
        if (blocking != 0)
        {
            /* 登録の失敗の理由を返すため、登録できた断片の送信の結果は明示的に破棄する。 */
            (void)potr_internal_send_queue_waiter_end(&ctx->send_queue, &waiter);
        }

        if (result == POTR_ERR_FULL)
        {
            note_queue_full_if_deferred(ctx);
        }

        return result;
    }

    if (blocking != 0)
    {
        potr_internal_send_queue_waiter_wait(&ctx->send_queue, &waiter);

        /* 送信スレッドが保留したエントリは、完了待ちの番号だけが先に進む。送出されるまで待つ。 */
        if (ctx->is_multi_peer)
        {
            wait_deferred_sent(ctx, peer_id, &waiter, record_blocking);
        }

        return finish_blocking_send(ctx, &waiter);
    }

    return POTR_OK;
}

/*
 * 待ち合わせを指定しない全ピア宛の送信を行う。
 * 全ピア分の断片を登録できる空きがなければ、どのピア宛も登録せずに POTR_ERR_FULL を返す。
 */
static int send_to_peers_nonblocking(potr_context *ctx, const potr_peer_id *ids, int n_ids, const uint8_t *ptr,
                                     size_t size, uint16_t base_flags)
{
    size_t capacity = elem_payload_capacity(ctx);
    int result;
    int i;

    result = wait_trace_sendable(ctx, 0);
    if (result != POTR_OK)
    {
        return result;
    }

    /* 抑制中のピアが 1 つでもあれば、どのピア宛も登録せず、そのピアに妨げを記録する。 */
    for (i = 0; i < n_ids; i++)
    {
        result = wait_peer_sendable(ctx, ids[i], 0, 1);
        if (result != POTR_OK)
        {
            return result;
        }
    }

    potr_internal_send_queue_lock_push(&ctx->send_queue);

    /* n_ids は max_peers 以下の正の値であり、size_t に収まる。 */
    result =
        potr_internal_send_queue_check_space(&ctx->send_queue, message_entry_count(size, capacity) * (size_t)n_ids);

    for (i = 0; result == POTR_OK && i < n_ids; i++)
    {
        result = push_message(ctx, ids[i], NULL, ptr, size, capacity, base_flags, 0);
    }

    potr_internal_send_queue_unlock_push(&ctx->send_queue);

    if (result == POTR_ERR_FULL)
    {
        note_queue_full_if_deferred(ctx);
    }

    return result;
}

static int send_impl(potr_context *handle, potr_peer_id peer_id, const void *data, size_t size, int flags,
                     potr_send_results *results)
{
    potr_context *ctx = (potr_context *)handle;
    const uint8_t *ptr = (const uint8_t *)data;
    uint16_t base_flags = 0;
    unsigned max_message_size;
    uint8_t *compress_buf = NULL;
    uint64_t epoch = 0U;
    const uint64_t *epoch_ptr = NULL;
    int result;

    if (ctx == NULL || data == NULL || size == 0 || size > (size_t)ctx->global.max_message_size)
    {
        if (ctx != NULL)
        {
            max_message_size = (unsigned)ctx->global.max_message_size;
        }
        else
        {
            max_message_size = 0U;
        }

        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_service_send: invalid argument (handle=%p data=%p len=%zu max=%u)",
                   (const void *)handle, data, size, max_message_size);
        return POTR_ERR_INVALID_ARGUMENT;
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
               "potr_service_send: service_id=%" PRId64 " peer_id=%" PRIu64 " len=%zu flags=0x%x",
               ctx->service.service_id, peer_id, size, (unsigned)flags);

    if (cplat_atomic_load_i32(&ctx->close_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "potr_service_send: service_id=%" PRId64 " rejected because close is in progress",
                   ctx->service.service_id);
        return POTR_ERR_CANCELED;
    }

    if (potr_internal_auth_failure_is_stopped(&ctx->auth_failures) != 0)
    {
        return POTR_ERR_DISCONNECTED;
    }

    /* 片方向の受信専用サービスは送信キューを持たない。 */
    if (!type_allows_data_send(ctx->service.type, ctx->role))
    {
        return POTR_ERR_UNSUPPORTED;
    }

    /* 片方向 7 種では POTR_PEER_NA と POTR_PEER_ALL だけを受け付ける。 */
    if (!is_bidirectional_type(ctx->service.type) && !is_group_type(ctx->service.type) && peer_id != POTR_PEER_NA &&
        peer_id != POTR_PEER_ALL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /* GROUP では、相手の指定を確かめてから、宛先を決める処理の中で確かめる。 */
    if (!ctx->is_multi_peer && potr_internal_block_is_service_blocked(ctx))
    {
        return POTR_ERR_BLOCKED;
    }

    if (is_tcp_type(ctx->service.type))
    {
        /*
         * 接続を確かめる前に世代を取得する。確かめてから登録するまでに接続が切れても、登録したデータの世代が古くなり、
         * 送信スレッドが、つなぎ直した後の接続へ送らずに捨てる。
         */
        epoch = potr_internal_send_queue_drop_epoch(&ctx->send_queue);
        epoch_ptr = &epoch;
    }

    if (ctx->service.auth == POTR_AUTH_CERT && !ctx->is_multi_peer)
    {
        potr_packet packet = {0};
        uint8_t key[POTR_CRYPTO_KEY_SIZE] = {0};
        int ready;

        packet.flags = cplat_hton16(POTR_FLAG_DATA);
        ready = potr_internal_certificate_key(ctx, &ctx->tx_session, &packet, 1, key, NULL);
        cplat_secure_zero(key, sizeof(key));

        if (ready != POTR_OK)
        {
            return POTR_ERR_DISCONNECTED;
        }
    }

    /*
     * TCP: 物理 path 未接続、または PING 交換による論理 CONNECTED 前は
     * POTR_ERR_DISCONNECTED を返す。
     */
    if (is_tcp_type(ctx->service.type) &&
        (cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) == 0 ||
         cplat_atomic_load_i32(&ctx->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0))
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "potr_service_send: service_id=%" PRId64 " TCP not connected"
                   " (active_paths=%d health_alive=%d)",
                   ctx->service.service_id,
                   (int)cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_RELAXED),
                   (int)cplat_atomic_load_i32(&ctx->health_alive, CPLAT_MEMORY_ORDER_RELAXED));
        return POTR_ERR_DISCONNECTED;
    }

    /* UDP の 1:1 双方向では、PING 交換による接続確立前は POTR_ERR_DISCONNECTED を返す。 */
    if (type_uses_mutual_ping(ctx->service.type) &&
        cplat_atomic_load_i32(&ctx->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_service_send: service_id=%" PRId64 " UDP bidir not connected",
                   ctx->service.service_id);
        return POTR_ERR_DISCONNECTED;
    }

    /* RAW モードでは常にブロッキング送信を行う。 */
    if (is_raw_type(ctx->service.type))
    {
        flags |= (int)POTR_SEND_BLOCKING; /* POTR_SEND_BLOCKING は int に収まる */
    }

    /*
     * 圧縮が要求された場合はペイロード全体を圧縮する。
     * 同一ハンドルへの並行送信で圧縮結果が混ざらないよう、圧縮先は呼び出しごとに確保する。
     * 圧縮結果は登録時にキューへ複製されるため、登録の完了後に消去して解放できる。
     */
    if (((unsigned)flags & POTR_SEND_COMPRESS) != 0U)
    {
        size_t cmp_len = ctx->compress_buf_size;
        int cmp_ret;

        compress_buf = (uint8_t *)cplat_malloc(ctx->compress_buf_size);
        if (compress_buf == NULL)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "potr_service_send: service_id=%" PRId64 " compress buffer malloc failed (size=%zu)",
                       ctx->service.service_id, ctx->compress_buf_size);
            return POTR_ERR_OUT_OF_MEMORY;
        }

        cmp_ret = cplat_compress(compress_buf, &cmp_len, (const uint8_t *)data, size);
        if (cmp_ret == CPLAT_OK && cmp_len < size)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_service_send: service_id=%" PRId64 " compress %zu -> %zu bytes",
                       ctx->service.service_id, size, cmp_len);
            ptr = compress_buf;
            size = cmp_len;
            base_flags = POTR_FLAG_COMPRESSED;
        }
        else if (cmp_ret == CPLAT_OK || cmp_ret == CPLAT_ERR_BUFFER_TOO_SMALL)
        {
            /*
             * 入口で size <= max_message_size を検証済みで compress_buf_size == max_message_size のため、
             * CPLAT_ERR_BUFFER_TOO_SMALL は圧縮後サイズが元データ長以上であることを意味する。
             * 圧縮が有利でないため、元のデータと長さのまま非圧縮で送る。
             */
            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                       "potr_service_send: service_id=%" PRId64 " compression skipped"
                       " (result=%d compressed=%zu original=%zu bytes), sending uncompressed",
                       ctx->service.service_id, cmp_ret, cmp_len, size);
        }
        else
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "potr_service_send: service_id=%" PRId64 " compression failed (len=%zu result=%d)",
                       ctx->service.service_id, size, cmp_ret);
            cplat_secure_zero(compress_buf, ctx->compress_buf_size);
            cplat_free(compress_buf);
            return POTR_ERR_UNKNOWN; /* 圧縮失敗は入力データ起因と断定できないため、分類不能として扱う */
        }
    }

    result = route_and_send(ctx, peer_id, epoch_ptr, ptr, size, flags, base_flags, results);

    if (compress_buf != NULL)
    {
        cplat_secure_zero(compress_buf, ctx->compress_buf_size);
        cplat_free(compress_buf);
    }

    return result;
}

/*
 * 宛先を決めて送信キューへ登録する。N:1 では peer_id でピアを選び、1:1 では peer_id を無視する。
 * epoch は push_message() と同じで、N:1 では使わない。
 */
static int route_and_send(potr_context *ctx, potr_peer_id peer_id, const uint64_t *epoch, const uint8_t *ptr,
                          size_t size, int flags, uint16_t base_flags, potr_send_results *results)
{
    /* N:1 モードでは、peer_id に基づいてルーティングする。 */
    if (ctx->is_multi_peer)
    {
        if (peer_id == POTR_PEER_NA)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "potr_service_send: service_id=%" PRId64 " N:1 mode requires valid peer_id (got POTR_PEER_NA)",
                       ctx->service.service_id);
            return POTR_ERR_INVALID_ARGUMENT;
        }

        if (peer_id == POTR_PEER_ALL)
        {
            /*
             * 全アクティブ ピアへ送信する。
             * peers_mutex を保持しない状態で送信するため、先に peer_id のリストを収集してからキューへ格納する。
             */
            potr_peer_id *ids;
            int n_ids = 0;
            int i;
            int first_err = POTR_OK;
            int succeeded = 0;
            int failed = 0;
            int has_blocked = 0;
            int result = POTR_OK;

            if (potr_internal_block_is_service_blocked(ctx))
            {
                return POTR_ERR_BLOCKED;
            }

            ids = (potr_peer_id *)cplat_malloc((size_t)ctx->max_peers * sizeof(potr_peer_id));
            if (ids == NULL)
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_service_send: service_id=%" PRId64 " PEER_ALL malloc failed",
                           ctx->service.service_id);
                return POTR_ERR_OUT_OF_MEMORY;
            }

            cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

            if (is_group_type(ctx->service.type))
            {
                for (i = 0; i < ctx->max_peers; i++)
                {
                    const potr_internal_peer_context *p = &ctx->peers[i];

                    if (!p->active)
                    {
                        continue;
                    }

                    /* 固定の相手は常に含め、範囲の端局は認識済みかつ接続通知済みの相手だけを含める。 */
                    if (p->is_fixed == 0 && ctx->service.auth == POTR_AUTH_CERT && p->cert_pending_notify != 0)
                    {
                        continue;
                    }

                    if (potr_internal_block_is_peer_blocked(ctx, p))
                    {
                        has_blocked = 1;
                        continue;
                    }

                    ids[n_ids++] = p->peer_id;
                }
            }
            else
            {
                for (i = 0; i < ctx->max_peers; i++)
                {
                    if (ctx->peers[i].active &&
                        cplat_atomic_load_i32(&ctx->peers[i].health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
                    {
                        ids[n_ids++] = ctx->peers[i].peer_id;
                    }
                }
            }

            cplat_local_lock_unlock(ctx->peers_mutex);

            if (results != NULL)
            {
                results->total = (size_t)n_ids;
            }

            if (n_ids == 0)
            {
                cplat_free(ids);

                if (has_blocked != 0)
                {
                    return POTR_ERR_BLOCKED;
                }

                POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                           "potr_service_send: service_id=%" PRId64 " PEER_ALL not connected", ctx->service.service_id);
                return POTR_ERR_DISCONNECTED;
            }

            /* flags はビット フラグであり、POTR_SEND_* 定数は int に収まる。 */
            if (((unsigned)flags & POTR_SEND_BLOCKING) == 0U)
            {
                result = send_to_peers_nonblocking(ctx, ids, n_ids, ptr, size, base_flags);

                for (i = 0; i < n_ids; i++)
                {
                    record_send_result(results, (size_t)i, ids[i], result);
                }

                cplat_free(ids);
                return result;
            }

            for (i = 0; i < n_ids; i++)
            {
                int send_result;

                if (is_group_type(ctx->service.type))
                {
                    send_result = send_to_group_peer(ctx, ids[i], ptr, size, base_flags);
                }
                else
                {
                    send_result = send_to_peer(ctx, ids[i], NULL, ptr, size, flags, base_flags, 1);
                }

                record_send_result(results, (size_t)i, ids[i], send_result);

                if (send_result == POTR_OK)
                {
                    succeeded++;
                }
                else
                {
                    failed++;

                    if (first_err == POTR_OK)
                    {
                        first_err = send_result;
                    }
                }
            }

            if (failed == 0)
            {
                result = POTR_OK;
            }
            else if (succeeded > 0)
            {
                result = POTR_ERR_PARTIAL;
            }
            else
            {
                result = first_err;
            }

            cplat_free(ids);
            return result;
        }
        else
        {
            /* 指定ピアへ送信する。存在確認と接続確認だけを mutex で保護し、送信は mutex の外で行う。 */
            int peer_alive;
            int send_result;

            if (results != NULL)
            {
                results->total = 1U;
            }

            if (is_group_type(ctx->service.type))
            {
                send_result = send_to_group_peer(ctx, peer_id, ptr, size, base_flags);
                record_send_result(results, 0U, peer_id, send_result);
                return send_result;
            }

            cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

            {
                potr_internal_peer_context *peer = potr_internal_peer_find_by_id(ctx, peer_id);
                if (peer == NULL)
                {
                    cplat_local_lock_unlock(ctx->peers_mutex);
                    POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                               "potr_service_send: service_id=%" PRId64 " peer_id=%" PRIu64 " not found",
                               ctx->service.service_id, peer_id);
                    record_send_result(results, 0U, peer_id, POTR_ERR_NOT_FOUND);
                    return POTR_ERR_NOT_FOUND;
                }

                peer_alive = cplat_atomic_load_i32(&peer->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE);
            }

            cplat_local_lock_unlock(ctx->peers_mutex);

            if (!peer_alive)
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                           "potr_service_send: service_id=%" PRId64 " peer_id=%" PRIu64 " N:1 not connected",
                           ctx->service.service_id, peer_id);
                record_send_result(results, 0U, peer_id, POTR_ERR_DISCONNECTED);
                return POTR_ERR_DISCONNECTED;
            }

            send_result = send_to_peer(ctx, peer_id, NULL, ptr, size, flags, base_flags, 0);
            record_send_result(results, 0U, peer_id, send_result);
            return send_result;
        }
    }

    /* 1:1 モードでは、peer_id を無視する。 */
    return send_to_peer(ctx, POTR_PEER_NA, epoch, ptr, size, flags, base_flags, 0);
}

/*
 * GROUP の 1 人の相手へメッセージを送信し、最後の断片の送出の完了まで待つ。
 * 登録した時点の破棄の世代を断片に付ける。送出までに相手の未送信の DATA を捨てた場合は、送信スレッドが
 * 世代の違いで破棄し、POTR_ERR_DISCONNECTED (閉塞による場合は POTR_ERR_BLOCKED) を記録する。
 */
static int send_to_group_peer(potr_context *ctx, potr_peer_id peer_id, const uint8_t *ptr, size_t size,
                              uint16_t base_flags)
{
    potr_internal_send_waiter waiter;
    uint64_t epoch_before = 0U;
    size_t remaining = size;
    size_t capacity = elem_payload_capacity(ctx);
    int cert_ready = 1;
    int result = POTR_OK;

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    {
        potr_internal_peer_context *peer = potr_internal_peer_find_by_id(ctx, peer_id);
        if (potr_internal_block_is_service_blocked(ctx) ||
            (peer != NULL && potr_internal_block_is_peer_blocked(ctx, peer)) ||
            (peer == NULL && is_released_station_blocked(ctx, peer_id) != 0))
        {
            cplat_local_lock_unlock(ctx->peers_mutex);
            return POTR_ERR_BLOCKED;
        }

        if (peer == NULL)
        {
            cplat_local_lock_unlock(ctx->peers_mutex);
            return POTR_ERR_NOT_FOUND;
        }

        epoch_before = peer->send_drop_epoch;

        if (ctx->service.auth == POTR_AUTH_CERT)
        {
            cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
            cert_ready = peer->certificate.established;
            cplat_local_lock_unlock(ctx->certificate_mutex);
        }
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    if (cert_ready == 0)
    {
        return POTR_ERR_DISCONNECTED;
    }

    potr_internal_send_queue_lock_push(&ctx->send_queue);
    potr_internal_send_queue_waiter_begin(&ctx->send_queue, &waiter, message_entry_count(size, capacity));

    while (remaining > 0U)
    {
        size_t chunk = remaining;
        uint16_t elem_flags = base_flags;

        if (chunk > capacity)
        {
            chunk = capacity;
            elem_flags |= POTR_FLAG_MORE_FRAG;
        }

        if (remaining != size)
        {
            elem_flags |= POTR_FLAG_CONTINUATION;
        }

        result = potr_internal_send_queue_push_wait_epoch(&ctx->send_queue, peer_id, epoch_before, elem_flags, ptr,
                                                          (uint16_t)chunk, &ctx->send_thread_running);
        if (result != POTR_OK)
        {
            break;
        }

        ptr += chunk;
        remaining -= chunk;
    }

    potr_internal_send_queue_unlock_push(&ctx->send_queue);

    if (result != POTR_OK)
    {
        /* 登録の失敗の理由を返すため、登録できた断片の送信の結果は明示的に破棄する。 */
        (void)potr_internal_send_queue_waiter_end(&ctx->send_queue, &waiter);
        return result;
    }

    potr_internal_send_queue_waiter_wait(&ctx->send_queue, &waiter);

    return finish_blocking_send(ctx, &waiter);
}

/*
 * 閉塞で解放した範囲の端局が、いまも閉塞されているかを返す。閉塞で解放した端局でなければ 0 を返す。
 * 呼び出し元は peers_mutex を保持する。
 */
static int is_released_station_blocked(potr_context *ctx, potr_peer_id peer_id)
{
    const potr_internal_released_session_entry *released = potr_internal_group_find_blocked_release(ctx, peer_id);
    int is_blocked = 0;
    int i;

    for (i = 0; released != NULL && i < ctx->n_path; i++)
    {
        const cplat_ipv4_endpoint *endpoint = &released->blocked_addr[i];

        if (endpoint_is_unset(endpoint))
        {
            continue;
        }

        if ((potr_internal_block_station_paths(ctx, released->member_id, endpoint->address) & (1U << i)) == 0U)
        {
            return 0;
        }

        is_blocked = 1;
    }

    return is_blocked;
}
