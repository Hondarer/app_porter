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

static int push_now(potr_internal_send_queue *q, potr_peer_id peer_id, const uint64_t *peer_drop_epoch, uint16_t flags,
                    const void *payload, uint16_t payload_size);
static int push_wait(potr_internal_send_queue *q, potr_peer_id peer_id, const uint64_t *peer_drop_epoch, uint16_t flags,
                     const void *payload, uint16_t payload_size, cplat_atomic_i32 *running);
static void push_locked(potr_internal_send_queue *q, potr_peer_id peer_id, uint64_t peer_drop_epoch, uint16_t flags,
                        const void *payload, uint16_t payload_size, uint8_t is_blocking);
static void complete_locked(potr_internal_send_queue *q);
static potr_internal_send_waiter *find_waiter_locked(const potr_internal_send_queue *q, uint64_t ticket);
static void record_result_locked(potr_internal_send_queue *q, uint64_t ticket, int result);
static void discard_waiter_locked(potr_internal_send_waiter *waiter, int result);
static int waiter_has_deferred_locked(const potr_internal_send_queue *q, const potr_internal_send_waiter *waiter);
static int is_drained_locked(const potr_internal_send_queue *q);
static int is_unnotified_end(const potr_internal_payload_elem *entry);
static const potr_internal_payload_elem *next_completing_entry_locked(const potr_internal_send_queue *q, size_t index);
static int has_unnotified_end_locked(const potr_internal_send_queue *q);
static const potr_internal_payload_elem *packable_entry_locked(const potr_internal_send_queue *q, size_t index,
                                                               const potr_internal_payload_elem *first, int match_peer);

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
    return push_now(q, peer_id, NULL, flags, payload, payload_size);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_push_epoch(potr_internal_send_queue *q, potr_peer_id peer_id, uint64_t drop_epoch,
                                        uint16_t flags, const void *payload, uint16_t payload_size)
{
    return push_now(q, peer_id, &drop_epoch, flags, payload, payload_size);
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
    return push_wait(q, peer_id, NULL, flags, payload, payload_size, running);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_push_wait_epoch(potr_internal_send_queue *q, potr_peer_id peer_id,
                                             uint64_t peer_drop_epoch, uint16_t flags, const void *payload,
                                             uint16_t payload_size, cplat_atomic_i32 *running)
{
    return push_wait(q, peer_id, &peer_drop_epoch, flags, payload, payload_size, running);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_pop(potr_internal_send_queue *q, potr_internal_payload_elem *item_out,
                                 cplat_atomic_i32 *running)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    while (q->failure == POTR_OK && q->resend_requested == 0 && q->count == 0)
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

    /* 再送を新しい DATA より先に送るため、エントリがあっても取り出さない。 */
    if (q->resend_requested != 0)
    {
        cplat_local_lock_unlock(q->mutex);
        return POTR_ERR_TIMEOUT;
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

    if (q->count == 0 && q->resend_requested == 0)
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

    if (is_drained_locked(q) != 0)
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

    if (q->failure != POTR_OK && q->inflight > 0U && is_unnotified_end(next_completing_entry_locked(q, 0U)) != 0)
    {
        q->aborted_count++;
    }

    complete_locked(q);
    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_inspect_inflight(potr_internal_send_queue *q, size_t entries, int *has_accepted_end,
                                               int *has_unnotified)
{
    size_t i;

    *has_accepted_end = 0;
    *has_unnotified = 0;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    for (i = 0U; i < entries && i < q->inflight; i++)
    {
        const potr_internal_payload_elem *entry = next_completing_entry_locked(q, i);
        int is_accepted = 1;

        if (entry->is_blocking == 0U)
        {
            *has_unnotified = 1;
        }
        else
        {
            /* 受け皿がないのは、残りの断片を登録できずに、送信がすでに失敗を返した場合である。 */
            const potr_internal_send_waiter *waiter = find_waiter_locked(q, q->completed_seq + 1U + (uint64_t)i);

            is_accepted = (waiter != NULL && waiter->result == POTR_OK);
        }

        if (is_accepted && (entry->flags & POTR_FLAG_MORE_FRAG) == 0U)
        {
            *has_accepted_end = 1;
        }
    }

    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_wait_drained(potr_internal_send_queue *q)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    while (q->failure == POTR_OK && is_drained_locked(q) == 0)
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

    while (q->failure == POTR_OK && is_drained_locked(q) == 0)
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

    /* 送信キューを POTR_ERR_CANCELED で中断するのは、閉じる期限に達した場合だけである。 */
    if (result == POTR_OK && q->failure == POTR_ERR_CANCELED && is_drained_locked(q) == 0)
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
    has_unsent = q->aborted_count > 0U || has_unnotified_end_locked(q) != 0;
    cplat_local_lock_unlock(q->mutex);

    return has_unsent;
}

/* Doxygen コメントは、宣言に記載 */

size_t potr_internal_send_queue_count_unsent(potr_internal_send_queue *q)
{
    size_t unsent;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    unsent = q->count + q->inflight;
    cplat_local_lock_unlock(q->mutex);

    return unsent;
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

void potr_internal_send_queue_waiter_wait(potr_internal_send_queue *q, potr_internal_send_waiter *waiter)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    while (q->failure == POTR_OK && waiter->is_discarded == 0 && q->completed_seq < waiter->last_ticket)
    {
        cplat_condvar_wait(q->progress, q->mutex, cplat_timespan_infinity());
    }

    /* 中断で待機を終えた場合は、送り終えていないデータを成功として返さないよう、中断の理由を記録する。 */
    if (q->failure != POTR_OK && q->completed_seq < waiter->last_ticket && waiter->result == POTR_OK)
    {
        waiter->result = q->failure;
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

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_request_resend(potr_internal_send_queue *q)
{
    if (q->mutex == NULL)
    {
        return;
    }

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    q->resend_requested = 1;

    /* 送信スレッドが待つ条件変数は状況によって異なるため、両方へ通知する。 */
    cplat_condvar_signal(q->not_empty);
    q->flow_generation++;
    cplat_condvar_broadcast(q->flow_changed);
    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_take_resend(potr_internal_send_queue *q)
{
    int taken;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    taken = q->resend_requested;

    if (taken != 0)
    {
        q->resend_requested = 0;
        q->resend_active = 1;
    }

    cplat_local_lock_unlock(q->mutex);

    return taken;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_finish_resend(potr_internal_send_queue *q)
{
    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    q->resend_active = 0;

    if (is_drained_locked(q) != 0)
    {
        cplat_condvar_broadcast(q->drained);
    }

    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_discard(potr_internal_send_queue *q, int result)
{
    potr_internal_send_waiter *waiter;

    if (q->mutex == NULL)
    {
        return;
    }

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    q->drop_epoch++;
    q->discard_epoch = q->drop_epoch;
    q->discard_result = result;

    for (waiter = q->waiters; waiter != NULL; waiter = waiter->next)
    {
        if (q->completed_seq < waiter->last_ticket)
        {
            discard_waiter_locked(waiter, result);
        }
    }

    cplat_condvar_broadcast(q->progress);
    q->flow_generation++;
    cplat_condvar_broadcast(q->flow_changed);
    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_end_connection(potr_internal_send_queue *q)
{
    if (q->mutex == NULL)
    {
        return;
    }

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    q->drop_epoch++;
    q->flow_generation++;
    cplat_condvar_broadcast(q->flow_changed);
    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_queue_discard_peer(potr_internal_send_queue *q, potr_peer_id peer_id, int result)
{
    size_t first;
    size_t i;

    if (q->mutex == NULL)
    {
        return;
    }

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    /* 送出中のエントリは読み出し位置の直前に並び、最も古いものが completed_seq の次の番号である。 */
    first = q->head + q->depth - q->inflight;

    for (i = 0U; i < q->count + q->inflight; i++)
    {
        if (q->entries[(first + i) % q->depth].peer_id == peer_id)
        {
            potr_internal_send_waiter *waiter = find_waiter_locked(q, q->completed_seq + 1U + (uint64_t)i);

            if (waiter != NULL)
            {
                discard_waiter_locked(waiter, result);
            }
        }
    }

    cplat_condvar_broadcast(q->progress);
    cplat_local_lock_unlock(q->mutex);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_is_current(potr_internal_send_queue *q, uint64_t epoch)
{
    return epoch == potr_internal_send_queue_drop_epoch(q);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_discard_reason(potr_internal_send_queue *q, uint64_t epoch)
{
    int reason = POTR_ERR_DISCONNECTED;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    if (epoch < q->discard_epoch)
    {
        reason = q->discard_result;
    }

    cplat_local_lock_unlock(q->mutex);

    return reason;
}

/* Doxygen コメントは、宣言に記載 */

uint64_t potr_internal_send_queue_drop_epoch(potr_internal_send_queue *q)
{
    uint64_t epoch;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    epoch = q->drop_epoch;
    cplat_local_lock_unlock(q->mutex);

    return epoch;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_queue_get_failure(potr_internal_send_queue *q)
{
    int failure;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());
    failure = q->failure;
    cplat_local_lock_unlock(q->mutex);

    return failure;
}

/* Doxygen コメントは、宣言に記載 */

size_t potr_internal_send_queue_measure_packet(potr_internal_send_queue *q, const potr_internal_payload_elem *first,
                                               size_t offset, int match_peer, size_t packed_limit)
{
    size_t index = 0U; /* 次に詰めるエントリの、先頭からの位置 */
    size_t remaining = (size_t)first->payload_size - offset;
    size_t packed_size = 0U;
    uint16_t flags = first->flags;
    const potr_internal_payload_elem *next;

    cplat_local_lock_lock(q->mutex, cplat_timespan_infinity());

    /* 送信スレッドの assemble_packet() と同じく、同じメッセージの続きを、上限まで分けて詰める。 */
    for (;;)
    {
        const size_t room = packed_limit - packed_size - POTR_PAYLOAD_ELEM_HDR_SIZE;

        if (remaining > room)
        {
            cplat_local_lock_unlock(q->mutex);
            return packed_limit;
        }

        packed_size += POTR_PAYLOAD_ELEM_HDR_SIZE + remaining;

        if ((flags & POTR_FLAG_MORE_FRAG) == 0U || packed_size + POTR_PAYLOAD_ELEM_HDR_SIZE >= packed_limit)
        {
            break;
        }

        next = packable_entry_locked(q, index, first, match_peer);
        if (next == NULL || (next->flags & POTR_FLAG_CONTINUATION) == 0U)
        {
            break;
        }

        remaining = (size_t)next->payload_size;
        flags = next->flags;
        index++;
    }

    /* 送信スレッドの pack_queued_entries() と同じく、続きのないエントリを、そのまま収まる分だけ詰める。 */
    while ((flags & POTR_FLAG_MORE_FRAG) == 0U)
    {
        next = packable_entry_locked(q, index, first, match_peer);

        if (next == NULL || (next->flags & POTR_FLAG_MORE_FRAG) != 0U ||
            packed_size + POTR_PAYLOAD_ELEM_HDR_SIZE + (size_t)next->payload_size > packed_limit)
        {
            break;
        }

        packed_size += POTR_PAYLOAD_ELEM_HDR_SIZE + (size_t)next->payload_size;
        index++;
    }

    cplat_local_lock_unlock(q->mutex);

    return packed_size;
}

/*
 * 空きを待たずにエントリを登録する。peer_drop_epoch が NULL の場合は、登録する時点のキューの世代を付ける。
 * 空きがなければ POTR_ERR_FULL、サービスを継続できない場合はその原因のコードを返す。
 */
static int push_now(potr_internal_send_queue *q, potr_peer_id peer_id, const uint64_t *peer_drop_epoch, uint16_t flags,
                    const void *payload, uint16_t payload_size)
{
    uint64_t epoch;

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

    epoch = q->drop_epoch;

    if (peer_drop_epoch != NULL)
    {
        epoch = *peer_drop_epoch;
    }

    push_locked(q, peer_id, epoch, flags, payload, payload_size, 0U);
    cplat_local_lock_unlock(q->mutex);

    return POTR_OK;
}

/*
 * 空きを待ってエントリを登録する。peer_drop_epoch が NULL の場合は、登録する時点のキューの世代を付ける。
 * 終了の処理中は POTR_ERR_CANCELED、サービスを継続できない場合はその原因のコードを返す。
 */
static int push_wait(potr_internal_send_queue *q, potr_peer_id peer_id, const uint64_t *peer_drop_epoch, uint16_t flags,
                     const void *payload, uint16_t payload_size, cplat_atomic_i32 *running)
{
    uint64_t epoch;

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

    epoch = q->drop_epoch;

    if (peer_drop_epoch != NULL)
    {
        epoch = *peer_drop_epoch;
    }

    push_locked(q, peer_id, epoch, flags, payload, payload_size, 1U);
    cplat_local_lock_unlock(q->mutex);

    return POTR_OK;
}

/* 空きがあることを確認済みのキューへエントリを書き込む。呼び出し元は q->mutex を保持する。 */
static void push_locked(potr_internal_send_queue *q, potr_peer_id peer_id, uint64_t peer_drop_epoch, uint16_t flags,
                        const void *payload, uint16_t payload_size, uint8_t is_blocking)
{
    q->entries[q->tail].peer_id = peer_id;
    q->entries[q->tail].peer_drop_epoch = peer_drop_epoch;
    q->entries[q->tail].flags = flags;
    q->entries[q->tail].payload_size = payload_size;
    q->entries[q->tail].is_blocking = is_blocking;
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

    if (is_drained_locked(q) != 0)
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

/* 送出の完了を待つ送信の結果を決め、待機を終えさせる。すでに失敗を記録している場合は、その結果を保つ。呼び出し元は q->mutex を保持する。 */
static void discard_waiter_locked(potr_internal_send_waiter *waiter, int result)
{
    waiter->is_discarded = 1;

    if (waiter->result == POTR_OK)
    {
        waiter->result = result;
    }
}

/* 受け皿の結果が、保留されたエントリの完了を待たなければ決まらないかを返す。呼び出し元は q->mutex を保持する。 */
static int waiter_has_deferred_locked(const potr_internal_send_queue *q, const potr_internal_send_waiter *waiter)
{
    return q->failure == POTR_OK && waiter->result == POTR_OK && waiter->deferred_entries > 0U;
}

/*
 * 送信するものが残っていないかを返す。呼び出し元は q->mutex を保持する。
 * 再送の要求は、受け取る前と処理中の両方を残っているものとし、処理の途中で送り終えたと判定しないようにする。
 */
static int is_drained_locked(const potr_internal_send_queue *q)
{
    return q->count == 0U && q->inflight == 0U && q->resend_requested == 0 && q->resend_active == 0;
}

/*
 * 送信が成功を返した後に、送れなかったことを呼び出し元へ知らせる手段がないメッセージの、最後の断片かを返す。
 * 待ち合わせを指定した送信は、送り終えるまで戻らず、送れなければ失敗を返す。最後の断片がないメッセージは、
 * 残りの断片を登録できずに、送信がすでに失敗を返したものである。
 */
static int is_unnotified_end(const potr_internal_payload_elem *entry)
{
    return entry->is_blocking == 0U && (entry->flags & POTR_FLAG_MORE_FRAG) == 0U;
}

/*
 * 次に完了させるエントリから数えて index 番目のエントリを返す。呼び出し元は q->mutex を保持する。
 * エントリは登録した順に巡回して置くため、登録順の番号から位置が決まる。保留したエントリが inflight に残っていても、
 * 保留の時点で completed_seq が進むため、位置はずれない。
 */
static const potr_internal_payload_elem *next_completing_entry_locked(const potr_internal_send_queue *q, size_t index)
{
    return &q->entries[(size_t)((q->completed_seq + (uint64_t)index) % (uint64_t)q->depth)];
}

/* 送信中とキューに残っているエントリに、is_unnotified_end() に当てはまるものがあるかを返す。呼び出し元は q->mutex を保持する。 */
static int has_unnotified_end_locked(const potr_internal_send_queue *q)
{
    const size_t first = q->head + q->depth - q->inflight;
    size_t i;

    for (i = 0U; i < q->count + q->inflight; i++)
    {
        if (is_unnotified_end(&q->entries[(first + i) % q->depth]) != 0)
        {
            return 1;
        }
    }

    return 0;
}

/*
 * 先頭から index 番目のエントリを返す。エントリがない場合と、match_peer が 1 で first と宛先が違う場合は NULL を返す。
 * 破棄の対象のデータと後から登録したデータを同じパケットに詰めないよう、世代が違う場合も NULL を返す。
 * 呼び出し元は q->mutex を保持する。
 */
static const potr_internal_payload_elem *packable_entry_locked(const potr_internal_send_queue *q, size_t index,
                                                               const potr_internal_payload_elem *first, int match_peer)
{
    const potr_internal_payload_elem *entry;

    if (index >= q->count)
    {
        return NULL;
    }

    entry = &q->entries[(q->head + index) % q->depth];
    if (entry->peer_drop_epoch != first->peer_drop_epoch || (match_peer != 0 && entry->peer_id != first->peer_id))
    {
        return NULL;
    }

    return entry;
}
