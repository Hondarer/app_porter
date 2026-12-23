/**
 *******************************************************************************
 *  @file           potr_send_queue.c
 *  @brief          非同期送信キューを管理する機能を実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/08
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>
#include <cplat/crt/stdlib.h>
#include <stdlib.h>
#include <string.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>

#include <porter/infra/potr_send_queue.h>

static void push_locked(potr_internal_send_queue *q, potr_peer_id peer_id, uint64_t peer_drop_epoch, uint16_t flags,
                        const void *payload, uint16_t payload_size);
static void complete_locked(potr_internal_send_queue *q);
static potr_internal_send_waiter *find_waiter_locked(const potr_internal_send_queue *q, uint64_t ticket);
static void record_result_locked(potr_internal_send_queue *q, uint64_t ticket, int result);
static int waiter_has_deferred_locked(const potr_internal_send_queue *q, const potr_internal_send_waiter *waiter);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_init(potr_internal_send_queue *q, size_t depth, uint16_t max_payload)
{
    size_t i;

    memset(q, 0, sizeof(*q));

    q->entries = (potr_internal_payload_elem *)cplat_calloc(depth, sizeof(potr_internal_payload_elem));
    q->payload_pool = (uint8_t *)cplat_calloc(depth, (size_t)max_payload);

    if (q->entries == NULL || q->payload_pool == NULL)
    {
        cplat_free(q->entries);
        cplat_free(q->payload_pool);
        q->entries = NULL;
        q->payload_pool = NULL;
        return POTR_ERR_OUT_OF_MEMORY;
    }

    q->depth = depth;

    /* 各エントリを初期化し、ペイロード領域を割り当てる。 */
    for (i = 0; i < depth; i++)
    {
        q->entries[i].peer_id = POTR_PEER_NA;
        q->entries[i].payload = q->payload_pool + i * (size_t)max_payload;
    }

    /* 同期資源生成 API に詳細原因がないため UNKNOWN として回収する。 */
    if (cplat_local_lock_create(&q->mutex) != CPLAT_OK || cplat_local_lock_create(&q->push_mutex) != CPLAT_OK ||
        cplat_condvar_create(&q->not_empty) != CPLAT_OK || cplat_condvar_create(&q->not_full) != CPLAT_OK ||
        cplat_condvar_create(&q->drained) != CPLAT_OK || cplat_condvar_create(&q->progress) != CPLAT_OK ||
        cplat_condvar_create(&q->flow_changed) != CPLAT_OK)
    {
        potr_internal_send_queue_dispose(q);
        return POTR_ERR_UNKNOWN;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_dispose(potr_internal_send_queue *q)
{
    if (q->flow_changed != NULL)
    {
        cplat_condvar_dispose(q->flow_changed);
        q->flow_changed = NULL;
    }

    if (q->progress != NULL)
    {
        cplat_condvar_dispose(q->progress);
        q->progress = NULL;
    }

    if (q->drained != NULL)
    {
        cplat_condvar_dispose(q->drained);
        q->drained = NULL;
    }

    if (q->not_full != NULL)
    {
        cplat_condvar_dispose(q->not_full);
        q->not_full = NULL;
    }

    if (q->not_empty != NULL)
    {
        cplat_condvar_dispose(q->not_empty);
        q->not_empty = NULL;
    }

    if (q->push_mutex != NULL)
    {
        cplat_local_lock_dispose(q->push_mutex);
        q->push_mutex = NULL;
    }

    if (q->mutex != NULL)
    {
        cplat_local_lock_dispose(q->mutex);
        q->mutex = NULL;
    }

    cplat_free(q->entries);
    cplat_free(q->payload_pool);
    q->entries = NULL;
    q->payload_pool = NULL;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_push(potr_internal_send_queue *q, potr_peer_id peer_id, uint16_t flags,
                                  const void *payload, uint16_t payload_size)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    /* 待機中断理由を空き不足より先に返す。potr_internal_send_queue_check_space() と同じ優先順位にするためである。 */
    if (q->failure != POTR_OK)
    {
        int ret = q->failure;
        cplat_local_lock_unlock(q->mutex);
        return ret;
    }

    if (q->count + q->inflight >= q->depth)
    {
        cplat_local_lock_unlock(q->mutex);
        return POTR_ERR_FULL;
    }

    push_locked(q, peer_id, 0U, flags, payload, payload_size);
    cplat_local_lock_unlock(q->mutex);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_wait_flow(potr_internal_send_queue *q, uint64_t *generation, cplat_timespan timeout)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    if (q->failure == POTR_OK && q->flow_generation == *generation)
    {
        /* 通知と時間切れのどちらで戻っても、呼び出し元が抑制の状態を確認し直すため、戻り値は明示的に破棄する。 */
        (void)cplat_condvar_wait(q->flow_changed, q->mutex, timeout);
    }

    *generation = q->flow_generation;
    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_wake_flow(potr_internal_send_queue *q)
{
    if (q->mutex == NULL)
    {
        return;
    }

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    q->flow_generation++;
    cplat_condvar_broadcast(q->flow_changed);
    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_check_space(potr_internal_send_queue *q, size_t entries)
{
    int ret = POTR_OK;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    if (q->failure != POTR_OK)
    {
        ret = q->failure;
    }
    else if (entries > q->depth - (q->count + q->inflight))
    {
        /* count + inflight は depth 以下に保たれるため、減算は桁あふれしない。 */
        ret = POTR_ERR_FULL;
    }

    cplat_local_lock_unlock(q->mutex);

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_push_wait(potr_internal_send_queue *q, potr_peer_id peer_id, uint16_t flags,
                                       const void *payload, uint16_t payload_size, cplat_atomic_i32 *running)
{
    return potr_internal_send_queue_push_wait_epoch(q, peer_id, 0U, flags, payload, payload_size, running);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_push_wait_epoch(potr_internal_send_queue *q, potr_peer_id peer_id,
                                             uint64_t peer_drop_epoch, uint16_t flags, const void *payload,
                                             uint16_t payload_size, cplat_atomic_i32 *running)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    /*
     * count + inflight < depth が保証されるまで待機する。
     * inflight エントリもプール スロットを占有するため、count だけでは不足。
     */
    while (q->failure == POTR_OK && q->count + q->inflight >= q->depth)
    {
        if (cplat_atomic_load_i32(running, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            cplat_local_lock_unlock(q->mutex);
            return POTR_ERR_CANCELED;
        }

        cplat_condvar_wait(q->not_full, q->mutex, cplat_timespan_infinity());
    }

    if (q->failure != POTR_OK)
    {
        int ret = q->failure;
        cplat_local_lock_unlock(q->mutex);
        return ret;
    }

    push_locked(q, peer_id, peer_drop_epoch, flags, payload, payload_size);
    cplat_local_lock_unlock(q->mutex);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_pop(potr_internal_send_queue *q, potr_internal_payload_elem *item_out,
                                 cplat_atomic_i32 *running)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    while (q->failure == POTR_OK && q->count == 0)
    {
        if (cplat_atomic_load_i32(running, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            cplat_local_lock_unlock(q->mutex);
            return POTR_ERR_CANCELED;
        }

        cplat_condvar_wait(q->not_empty, q->mutex, cplat_timespan_infinity());
    }

    if (q->failure != POTR_OK)
    {
        int ret = q->failure;
        cplat_local_lock_unlock(q->mutex);
        return ret;
    }

    *item_out = q->entries[q->head];
    q->head = (q->head + 1U) % q->depth;
    q->count--;
    q->inflight++;

    /*
     * count + inflight は変化しない (count-- と inflight++ が相殺する) ため、
     * not_full シグナルは complete() が担う。
     */
    cplat_local_lock_unlock(q->mutex);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_peek(potr_internal_send_queue *q, potr_internal_payload_elem *item_out)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    if (q->count == 0)
    {
        cplat_local_lock_unlock(q->mutex);
        return POTR_ERR_EMPTY;
    }

    if (q->failure != POTR_OK)
    {
        int ret = q->failure;
        cplat_local_lock_unlock(q->mutex);
        return ret;
    }

    *item_out = q->entries[q->head]; /* head は送信スレッドのみが変更するので安全 */

    cplat_local_lock_unlock(q->mutex);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_peek_timed(potr_internal_send_queue *q, potr_internal_payload_elem *item_out,
                                        cplat_timespan timeout)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    if (q->count == 0)
    {
        /* 待機の後に q->count を再検査し、空ならタイムアウトとして扱うため、戻り値は明示的に破棄する。 */
        (void)cplat_condvar_wait(q->not_empty, q->mutex, timeout);
    }

    if (q->count == 0)
    {
        cplat_local_lock_unlock(q->mutex);
        return POTR_ERR_TIMEOUT;
    }

    if (q->failure != POTR_OK)
    {
        int ret = q->failure;
        cplat_local_lock_unlock(q->mutex);
        return ret;
    }

    *item_out = q->entries[q->head];

    cplat_local_lock_unlock(q->mutex);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_try_pop(potr_internal_send_queue *q, potr_internal_payload_elem *item_out)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    if (q->count == 0)
    {
        cplat_local_lock_unlock(q->mutex);
        return POTR_ERR_EMPTY;
    }

    if (q->failure != POTR_OK)
    {
        int ret = q->failure;
        cplat_local_lock_unlock(q->mutex);
        return ret;
    }

    *item_out = q->entries[q->head];
    q->head = (q->head + 1U) % q->depth;
    q->count--;
    q->inflight++;

    cplat_local_lock_unlock(q->mutex);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

uint64_t potr_internal_send_queue_defer(potr_internal_send_queue *q)
{
    potr_internal_send_waiter *waiter;
    uint64_t ticket;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    q->completed_seq++;
    ticket = q->completed_seq;
    waiter = find_waiter_locked(q, ticket);
    if (waiter != NULL)
    {
        waiter->deferred_entries++;
    }

    cplat_condvar_broadcast(q->progress);
    cplat_local_lock_unlock(q->mutex);

    return ticket;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_complete_deferred(potr_internal_send_queue *q, uint64_t ticket, int result)
{
    potr_internal_send_waiter *waiter;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    waiter = find_waiter_locked(q, ticket);
    if (waiter != NULL)
    {
        waiter->deferred_entries--;
        record_result_locked(q, ticket, result);
        cplat_condvar_broadcast(q->progress);
    }

    if (q->inflight > 0U)
    {
        q->inflight--;
    }

    if (q->count == 0U && q->inflight == 0U)
    {
        cplat_condvar_broadcast(q->drained);
    }

    cplat_condvar_signal(q->not_full);
    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_complete(potr_internal_send_queue *q)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    complete_locked(q);
    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_complete_failed(potr_internal_send_queue *q, int error)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    /* 完了数に 1 を足した番号が、これから完了するエントリの番号である。 */
    record_result_locked(q, q->completed_seq + 1U, error);

    if (q->failure != POTR_OK)
    {
        q->aborted_count++;
    }

    complete_locked(q);
    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_wait_drained(potr_internal_send_queue *q)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    while (q->failure == POTR_OK && (q->count > 0U || q->inflight > 0U))
    {
        cplat_condvar_wait(q->drained, q->mutex, cplat_timespan_infinity());
    }

    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_wait_drained_until(potr_internal_send_queue *q, cplat_monotonic_time deadline)
{
    int result = POTR_OK;

    if (q == NULL || q->mutex == NULL)
    {
        return POTR_OK;
    }

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    while (q->failure == POTR_OK && (q->count > 0U || q->inflight > 0U))
    {
        cplat_monotonic_time now;
        cplat_timespan remaining;
        int order = 0;

        if (cplat_monotonic_time_now(&now) != CPLAT_OK)
        {
            result = POTR_ERR_IO;
            break;
        }

        if (cplat_monotonic_time_compare(&now, &deadline, &order) != CPLAT_OK)
        {
            result = POTR_ERR_IO;
            break;
        }

        if (order >= 0)
        {
            result = POTR_ERR_TIMEOUT;
            break;
        }

        if (cplat_monotonic_time_difference(&deadline, &now, &remaining) != CPLAT_OK)
        {
            result = POTR_ERR_IO;
            break;
        }

        /* 通知と期限切れのいずれもループ先頭で条件と絶対期限を再判定するため、戻り値は明示的に破棄する。 */
        (void)cplat_condvar_wait(q->drained, q->mutex, remaining);
    }

    if (result == POTR_OK && q->failure == POTR_ERR_TIMEOUT && (q->count > 0U || q->inflight > 0U))
    {
        result = POTR_ERR_TIMEOUT;
    }

    cplat_local_lock_unlock(q->mutex);

    return result;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_has_unsent(potr_internal_send_queue *q)
{
    int has_unsent;

    if (q == NULL || q->mutex == NULL)
    {
        return 0;
    }

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    has_unsent = q->count > 0U || q->inflight > 0U || q->aborted_count > 0U;
    cplat_local_lock_unlock(q->mutex);

    return has_unsent;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_waiter_begin(potr_internal_send_queue *q, potr_internal_send_waiter *waiter,
                                           size_t entries)
{
    memset(waiter, 0, sizeof(*waiter));
    waiter->result = POTR_OK;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    waiter->first_ticket = q->pushed_seq + 1U;
    waiter->last_ticket = q->pushed_seq + (uint64_t)entries;
    waiter->next = q->waiters;
    q->waiters = waiter;
    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_waiter_wait(potr_internal_send_queue *q, const potr_internal_send_waiter *waiter)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    while (q->failure == POTR_OK && q->completed_seq < waiter->last_ticket)
    {
        cplat_condvar_wait(q->progress, q->mutex, cplat_timespan_infinity());
    }

    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_waiter_wait_deferred(potr_internal_send_queue *q, const potr_internal_send_waiter *waiter,
                                                  cplat_timespan timeout)
{
    int result = POTR_OK;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    if (waiter_has_deferred_locked(q, waiter) != 0)
    {
        /* 待機の後に保留の有無を再検査するため、戻り値は明示的に破棄する。 */
        (void)cplat_condvar_wait(q->progress, q->mutex, timeout);

        if (waiter_has_deferred_locked(q, waiter) != 0)
        {
            result = POTR_ERR_TIMEOUT;
        }
    }

    cplat_local_lock_unlock(q->mutex);

    return result;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_waiter_end(potr_internal_send_queue *q, potr_internal_send_waiter *waiter)
{
    potr_internal_send_waiter **link;
    int result;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    for (link = &q->waiters; *link != NULL; link = &(*link)->next)
    {
        if (*link == waiter)
        {
            *link = waiter->next;
            break;
        }
    }

    result = waiter->result;
    cplat_local_lock_unlock(q->mutex);

    return result;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_lock_push(potr_internal_send_queue *q)
{
    cplat_local_lock_lock(q->push_mutex, cplat_timespan_infinity());
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_unlock_push(potr_internal_send_queue *q)
{
    cplat_local_lock_unlock(q->push_mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_shutdown(potr_internal_send_queue *q)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    cplat_condvar_broadcast(q->not_empty);
    cplat_condvar_broadcast(q->not_full);
    cplat_local_lock_unlock(q->mutex);
}

/* 空きがあることを確認済みのキューへエントリを書き込む。呼び出し元は q->mutex を保持する。 */
static void push_locked(potr_internal_send_queue *q, potr_peer_id peer_id, uint64_t peer_drop_epoch, uint16_t flags,
                        const void *payload, uint16_t payload_size)
{
    q->entries[q->tail].peer_id = peer_id;
    q->entries[q->tail].peer_drop_epoch = peer_drop_epoch;
    q->entries[q->tail].flags = flags;
    q->entries[q->tail].payload_size = payload_size;
    memcpy(q->entries[q->tail].payload, payload, payload_size);
    q->tail = (q->tail + 1U) % q->depth;
    q->count++;
    q->pushed_seq++;
    cplat_condvar_signal(q->not_empty);
}

/* inflight エントリを 1 つ完了とし、待機中のスレッドを起床させる。呼び出し元は mutex を保持する。 */
static void complete_locked(potr_internal_send_queue *q)
{
    if (q->inflight > 0U)
    {
        q->inflight--;
    }

    /* 送信スレッドは取り出した順に完了させるため、completed_seq 以下の番号はすべて処理済みである。 */
    q->completed_seq++;
    cplat_condvar_broadcast(q->progress);

    if (q->count == 0U && q->inflight == 0U)
    {
        cplat_condvar_broadcast(q->drained);
    }

    /*
     * inflight の減少により count + inflight < depth となる可能性があるため、
     * push_wait で待機中のスレッドを起床させる。
     */
    cplat_condvar_signal(q->not_full);
}

/* 番号を範囲に含む登録中の受け皿を返す。なければ NULL を返す。範囲は重ならない。呼び出し元は q->mutex を保持する。 */
static potr_internal_send_waiter *find_waiter_locked(const potr_internal_send_queue *q, uint64_t ticket)
{
    potr_internal_send_waiter *waiter;

    for (waiter = q->waiters; waiter != NULL; waiter = waiter->next)
    {
        if (ticket >= waiter->first_ticket && ticket <= waiter->last_ticket)
        {
            return waiter;
        }
    }

    return NULL;
}

/* 番号を範囲に含む受け皿に、最初の失敗だけを記録する。呼び出し元は q->mutex を保持する。 */
static void record_result_locked(potr_internal_send_queue *q, uint64_t ticket, int result)
{
    potr_internal_send_waiter *waiter;

    if (result == POTR_OK)
    {
        return;
    }

    waiter = find_waiter_locked(q, ticket);
    if (waiter != NULL && waiter->result == POTR_OK)
    {
        waiter->result = result;
    }
}

/* 受け皿の結果が、保留されたエントリの完了を待たなければ決まらないかを返す。呼び出し元は q->mutex を保持する。 */
static int waiter_has_deferred_locked(const potr_internal_send_queue *q, const potr_internal_send_waiter *waiter)
{
    return q->failure == POTR_OK && waiter->result == POTR_OK && waiter->deferred_entries > 0U;
}
