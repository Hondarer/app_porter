/**
 *******************************************************************************
 *  @file           group_key_renewal.c
 *  @brief          グループ鍵を替える周期の処理、配布、切り替えを実装します。
 *******************************************************************************
 */
#include <inttypes.h>
#include <string.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/infra/potr_trace.h>
#include <porter/protocol/receiver_report.h>
#include <porter/security/certificate.h>
#include <porter/security/group_key.h>
#include <porter/security/group_key_renewal.h>
#include <porter/security/potr_auth.h>

/** KEY の再送の間隔の下限 [ns] (100 ミリ秒)。 */
#define RESEND_INTERVAL_MIN_NSEC INT64_C(100000000)

/** スレッドが次に起きる時刻。 */
typedef struct wake_time
{
    cplat_monotonic_time at; /**< 時刻。is_set が 1 の場合だけ有効。 */
    int is_set;              /**< 時刻があるか。 */
    int needs_retry;         /**< 時計か乱数を取得できなかったため、KEY の再送の間隔をおいてやり直すか。 */
} wake_time;

static void renewal_thread_func(void *arg);
static int wait_for_work(potr_context *ctx, const wake_time *wake);
static void drive_renewal(potr_context *ctx, wake_time *wake);
static void expire_distribution(potr_context *ctx, cplat_monotonic_time now);
static int begin_distribution(potr_context *ctx);
static void reload_revocations(potr_context *ctx);
static int reverify_next_receiver(potr_context *ctx, int *has_next_out);
static void release_receiver_locked(potr_context *ctx, potr_internal_receiver *receiver, cplat_monotonic_time now);
static potr_internal_receiver *find_unverified_receiver_locked(potr_context *ctx);
static int distribute_next_key_locked(potr_context *ctx, cplat_monotonic_time now);
static void send_due_keys(potr_context *ctx, wake_time *wake);
static void finish_distribution_locked(potr_context *ctx);
static int is_waiting(const potr_internal_certificate_state *state);
static int has_waiting_receiver_locked(const potr_context *ctx);
static void wake_thread(potr_internal_group_key_renewal *renewal);
static void dispose_sync(potr_internal_group_key_renewal *renewal);
static cplat_monotonic_time overdue_send_time(const potr_context *ctx, cplat_monotonic_time now);
static int is_reached(cplat_monotonic_time now, cplat_monotonic_time deadline);
static void note_wake(wake_time *wake, cplat_monotonic_time at);
static void lock_receivers(potr_context *ctx);
static void unlock_receivers(potr_context *ctx);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_group_key_renewal_start(potr_context *ctx)
{
    potr_internal_group_key_renewal *renewal;
    cplat_monotonic_time now;

    if (ctx == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (ctx->service.auth != POTR_AUTH_CERT || ctx->role != POTR_ROLE_SENDER ||
        !type_uses_shared_destination(raw_base_type(ctx->service.type)))
    {
        return POTR_OK;
    }

    renewal = &ctx->group_key_renewal;

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    /* 時刻として表せないほど長い周期は、到来しないため、周期の処理を行わない場合と同じに扱う。 */
    renewal->has_periodic = ctx->group_key_renew_interval.control == POTR_TIME_CONTROL_VALUE &&
                            cplat_monotonic_time_add_timespan(&now, &ctx->group_key_renew_interval.value,
                                                              &renewal->periodic_at) == CPLAT_OK;

    if (cplat_local_lock_create(&renewal->mutex) != CPLAT_OK || cplat_condvar_create(&renewal->wakeup) != CPLAT_OK)
    {
        dispose_sync(renewal);
        return POTR_ERR_UNKNOWN;
    }

    if (cplat_thread_create(&renewal->thread, renewal_thread_func, ctx) != CPLAT_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "group_key[service_id=%" PRId64 "]: thread create failed",
                   ctx->service.service_id);
        renewal->thread = NULL;
        dispose_sync(renewal);

        /* cplat のスレッド生成失敗には、porter の分類へ変換できる詳細コードがない。 */
        return POTR_ERR_UNKNOWN;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_key_renewal_stop(potr_context *ctx)
{
    potr_internal_group_key_renewal *renewal;

    if (ctx == NULL || ctx->group_key_renewal.thread == NULL)
    {
        return;
    }

    renewal = &ctx->group_key_renewal;

    cplat_local_lock_lock(renewal->mutex, cplat_timespan_infinity());
    renewal->stopping = 1;
    cplat_condvar_broadcast(renewal->wakeup);
    cplat_local_lock_unlock(renewal->mutex);

    cplat_thread_join(renewal->thread, cplat_timespan_infinity());
    renewal->thread = NULL;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_key_renewal_dispose(potr_context *ctx)
{
    dispose_sync(&ctx->group_key_renewal);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_key_renewal_request(potr_context *ctx)
{
    potr_internal_group_key_renewal *renewal = &ctx->group_key_renewal;

    cplat_local_lock_lock(renewal->mutex, cplat_timespan_infinity());
    renewal->requested = 1;
    cplat_condvar_broadcast(renewal->wakeup);
    cplat_local_lock_unlock(renewal->mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_key_renewal_wake(potr_context *ctx)
{
    wake_thread(&ctx->group_key_renewal);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_key_renewal_add_receiver_locked(potr_context *ctx, potr_internal_certificate_state *state,
                                                         cplat_monotonic_time now)
{
    state->key_awaited = 0U;
    state->key_number_waiting = ctx->group_keys.current.number;
    potr_internal_certificate_send_group_key_locked(ctx, state, now);
    wake_thread(&ctx->group_key_renewal);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_key_renewal_acknowledge_locked(potr_context *ctx, potr_internal_certificate_state *state,
                                                        uint8_t number, cplat_monotonic_time now)
{
    if (state->key_number_waiting != number)
    {
        return;
    }

    state->key_number_waiting = POTR_INTERNAL_GROUP_KEY_NUMBER_NONE;
    state->key_overdue = 0U;

    if (ctx->group_key_renewal.distributing != 0)
    {
        if (number != ctx->group_keys.next.number)
        {
            /* いまの鍵を先に受け取らせる。順序が入れ替わると、受信者は次の鍵をいまの鍵として扱う。 */
            state->key_number_waiting = ctx->group_keys.next.number;
            potr_internal_certificate_send_group_key_locked(ctx, state, now);
        }
        else if (!has_waiting_receiver_locked(ctx))
        {
            finish_distribution_locked(ctx);
        }
    }

    wake_thread(&ctx->group_key_renewal);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_key_renewal_restart_receiver_locked(potr_context *ctx, potr_internal_certificate_state *state,
                                                             potr_internal_receiver *receiver, cplat_monotonic_time now)
{
    uint8_t is_awaited = 0U;

    if (ctx->group_key_renewal.distributing != 0 && is_waiting(state))
    {
        is_awaited = 1U;
    }

    potr_internal_certificate_state_dispose(state);
    state->key_awaited = is_awaited;

    /* 鍵を確立し直すまでは、受信者からの範囲の通知を開封できない。古い範囲で、ほかの受信者への送信を止めないようにする。 */
    if (receiver != NULL)
    {
        potr_internal_receiver_retire_locked(ctx, receiver, now);
    }
}

/* Doxygen コメントは、宣言に記載 */

cplat_timespan potr_internal_group_key_renewal_resend_interval(const potr_context *ctx)
{
    cplat_timespan interval = potr_internal_response_retry_interval(ctx);

    if (interval.tv_sec == 0 && interval.tv_nsec < RESEND_INTERVAL_MIN_NSEC)
    {
        interval.tv_nsec = RESEND_INTERVAL_MIN_NSEC;
    }

    return interval;
}

static void renewal_thread_func(void *arg)
{
    potr_context *ctx = (potr_context *)arg;
    potr_internal_group_key_renewal *renewal = &ctx->group_key_renewal;
    wake_time wake;

    memset(&wake, 0, sizeof(wake));

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "group_key[service_id=%" PRId64 "]: started", ctx->service.service_id);

    if (renewal->has_periodic != 0)
    {
        note_wake(&wake, renewal->periodic_at);
    }

    while (wait_for_work(ctx, &wake))
    {
        drive_renewal(ctx, &wake);
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "group_key[service_id=%" PRId64 "]: exited", ctx->service.service_id);
}

/* 求めが届くか、次に起きる時刻になるまで待つ。処理を続ける場合は 1、スレッドを終える場合は 0 を返す。 */
static int wait_for_work(potr_context *ctx, const wake_time *wake)
{
    potr_internal_group_key_renewal *renewal = &ctx->group_key_renewal;
    const cplat_timespan retry_interval = potr_internal_group_key_renewal_resend_interval(ctx);
    int is_running;

    cplat_local_lock_lock(renewal->mutex, cplat_timespan_infinity());

    while (renewal->stopping == 0 && renewal->signaled == 0 && renewal->requested == 0)
    {
        cplat_timespan remaining = cplat_timespan_infinity();
        cplat_monotonic_time now;
        int wait_result;

        if (wake->needs_retry != 0)
        {
            /* 時計を取得できない場合もやり直せるよう、時刻ではなく間隔で待つ。 */
            remaining = retry_interval;
        }
        else if (wake->is_set != 0)
        {
            if (cplat_monotonic_time_now(&now) != CPLAT_OK || is_reached(now, wake->at) ||
                cplat_monotonic_time_difference(&wake->at, &now, &remaining) != CPLAT_OK)
            {
                break;
            }
        }

        wait_result = cplat_condvar_wait(renewal->wakeup, renewal->mutex, remaining);
        if (wait_result != CPLAT_OK && wait_result != CPLAT_ERR_TIMEOUT)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "group_key: wait failed (result=%d)", wait_result);
            renewal->stopping = 1;
        }

        /* 合図がないまま間隔より早く戻った場合は、間隔をおいてからやり直せるよう、待ち直す。 */
        if (wake->needs_retry != 0 && wait_result == CPLAT_ERR_TIMEOUT)
        {
            break;
        }
    }

    is_running = (renewal->stopping == 0);
    renewal->signaled = 0;

    if (renewal->requested != 0)
    {
        renewal->requested = 0;
        renewal->pending = 1;
    }

    cplat_local_lock_unlock(renewal->mutex);

    return is_running;
}

/* 期限、周期、配布の開始、KEY の再送を順に処理し、次に起きる時刻を設定する。 */
static void drive_renewal(potr_context *ctx, wake_time *wake)
{
    potr_internal_group_key_renewal *renewal = &ctx->group_key_renewal;
    cplat_monotonic_time now;
    int is_distributing;

    wake->needs_retry = 0;

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "group_key[service_id=%" PRId64 "]: monotonic clock failed",
                   ctx->service.service_id);
        wake->needs_retry = 1;
        return;
    }

    expire_distribution(ctx, now);

    if (renewal->has_periodic != 0 && is_reached(now, renewal->periodic_at))
    {
        renewal->pending = 1;
        renewal->has_periodic = cplat_monotonic_time_add_timespan(&now, &ctx->group_key_renew_interval.value,
                                                                  &renewal->periodic_at) == CPLAT_OK;
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    is_distributing = renewal->distributing;
    cplat_local_lock_unlock(ctx->certificate_mutex);

    /* サービス全体の閉塞中は配らず、解除で起こされた時点で始める。 */
    if (renewal->pending != 0 && is_distributing == 0 && !potr_internal_block_is_service_blocked(ctx))
    {
        renewal->pending = 0;

        if (begin_distribution(ctx) != POTR_OK)
        {
            renewal->pending = 1;
            wake->needs_retry = 1;
        }
    }

    send_due_keys(ctx, wake);

    if (renewal->has_periodic != 0)
    {
        note_wake(wake, renewal->periodic_at);
    }
}

/*
 * 配布の期限を過ぎた場合は、返信のない受信者を待たずに、次の鍵に替える。
 * 返信だけが失われた受信者は、次の鍵で受信を続けており、異常に気付いて鍵の確立をやり直すことがない。このため状態を残し、
 * 切り替えの後も長い間隔で KEY を送り直して、返信が届いた時点で復帰させる。
 */
static void expire_distribution(potr_context *ctx, cplat_monotonic_time now)
{
    potr_internal_receiver *receiver;

    lock_receivers(ctx);

    if (ctx->group_key_renewal.distributing != 0 && is_reached(now, ctx->group_key_renewal.deadline))
    {
        for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
        {
            if (receiver->certificate.established != 0 && is_waiting(&receiver->certificate))
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                           "group_key[service_id=%" PRId64 "]: receiver session=%u did not acknowledge key %u",
                           ctx->service.service_id, (unsigned)receiver->session_id,
                           (unsigned)receiver->certificate.key_number_waiting);
                receiver->certificate.key_overdue = 1U;
                receiver->certificate.key_number_waiting = ctx->group_keys.next.number;
                receiver->certificate.key_send_at = overdue_send_time(ctx, now);
            }

            /* 確立の途中の受信者は、確立した時点のいまの鍵を受け取るため、確立の処理を続けさせる。 */
            receiver->certificate.key_awaited = 0U;
        }

        finish_distribution_locked(ctx);
    }

    unlock_receivers(ctx);
}

/*
 * 失効リストを読み直し、受信者の証明書を確かめ直して、合格した受信者へ次の鍵を配り始める。
 * 時計か乱数を取得できず、配り始められなかった場合は、POTR_OK 以外を返す。
 */
static int begin_distribution(potr_context *ctx)
{
    int has_next = 1;
    int ret = POTR_OK;

    ctx->group_key_renewal.round++;

    if (ctx->group_key_renewal.round == 0U)
    {
        /* 0 は、まだ確かめ直していない受信者を表す。 */
        ctx->group_key_renewal.round = 1U;
    }

    reload_revocations(ctx);

    while (ret == POTR_OK && has_next != 0)
    {
        /* 1 人ずつロックを取り直し、検証の間に送信を止め続けない。 */
        ret = reverify_next_receiver(ctx, &has_next);
    }

    return ret;
}

/* 失効リストを読み直して入れ替える。読めない場合は、前回の失効リストを使い続ける。 */
static void reload_revocations(potr_context *ctx)
{
    potr_internal_auth_revocations *revocations = NULL;
    potr_internal_auth_revocation_state revocation_state;
    int ret;

    /* ファイルの読み取りは、通信のロックの外で行う。失効リストを入れ替えるのは、このスレッドだけである。 */
    ret = potr_internal_auth_revocations_load(ctx->credentials, &revocations);
    if (ret != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "group_key[service_id=%" PRId64
                   "]: failed to reload the revocation list (result=%d), using the previous one",
                   ctx->service.service_id, ret);
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    potr_internal_auth_credentials_apply_revocations(ctx->credentials, revocations);
    revocation_state = potr_internal_auth_credentials_get_revocation_state(ctx->credentials);
    cplat_local_lock_unlock(ctx->certificate_mutex);

    if (revocation_state == POTR_INTERNAL_AUTH_REVOCATION_STATE_EXPIRED)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "group_key[service_id=%" PRId64
                   "]: the revocation list has passed its next update time; receivers verified by CA are rejected",
                   ctx->service.service_id);
    }
    else if (revocation_state == POTR_INTERNAL_AUTH_REVOCATION_STATE_EXPIRING)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "group_key[service_id=%" PRId64
                   "]: the revocation list reaches its next update time in less than 24 hours",
                   ctx->service.service_id);
    }
}

/*
 * まだ確かめ直していない受信者を 1 人検証し、has_next_out に 1 を設定する。
 * 残っていない場合は、同じロックの中で次の鍵の配布を始め、has_next_out に 0 を設定する。
 */
static int reverify_next_receiver(potr_context *ctx, int *has_next_out)
{
    potr_internal_receiver *receiver;
    cplat_monotonic_time now;
    int has_released = 0;
    int result = POTR_OK;

    *has_next_out = 0;

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "group_key[service_id=%" PRId64 "]: monotonic clock failed",
                   ctx->service.service_id);
        return POTR_ERR_IO;
    }

    lock_receivers(ctx);
    receiver = find_unverified_receiver_locked(ctx);

    if (receiver != NULL)
    {
        int ret = POTR_OK;

        *has_next_out = 1;

        if (receiver->certificate.key_overdue != 0U)
        {
            /* 前の鍵の返信がないまま、次に鍵を替える時になった受信者には、次の鍵を配らない。受信者は、監視の期限で切断を検出する。 */
            release_receiver_locked(ctx, receiver, now);
            has_released = 1;
        }
        else
        {
            ret = potr_internal_auth_session_reverify(receiver->certificate.session);
            receiver->certificate.key_verified_round = ctx->group_key_renewal.round;
        }

        if (ret != POTR_OK)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "group_key[service_id=%" PRId64 "]: receiver session=%u rejected (result=%d): %s",
                       ctx->service.service_id, (unsigned)receiver->session_id, ret,
                       potr_internal_auth_session_failure_reason(receiver->certificate.session));

            /* FIN は共通の宛先へ送るため、ほかの受信者も切断する。この受信者は、監視の期限で切断を検出する。 */
            release_receiver_locked(ctx, receiver, now);
            has_released = 1;
        }
    }
    else
    {
        result = distribute_next_key_locked(ctx, now);
    }

    unlock_receivers(ctx);

    if (has_released != 0)
    {
        potr_internal_send_queue_wake_flow(&ctx->send_queue);
    }

    return result;
}

/*
 * 受信者の認証の状態を消す。以後の受信報告とフロー制御パケットを受け付けられず、送出上限が進まなくなるため、
 * 送信を待たせる相手からも外す。呼び出し元は、ロックを解放した後に、待っている送信スレッドを起こす。
 */
static void release_receiver_locked(potr_context *ctx, potr_internal_receiver *receiver, cplat_monotonic_time now)
{
    potr_internal_certificate_state_dispose(&receiver->certificate);
    potr_internal_receiver_retire_locked(ctx, receiver, now);
}

static potr_internal_receiver *find_unverified_receiver_locked(potr_context *ctx)
{
    potr_internal_receiver *receiver;

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        if (receiver->certificate.established != 0 &&
            receiver->certificate.key_verified_round != ctx->group_key_renewal.round)
        {
            return receiver;
        }
    }

    return NULL;
}

/* 次の鍵を作り、鍵を確立している受信者を返信を待つ相手にする。受信者がいない場合は、すぐに鍵を替える。 */
static int distribute_next_key_locked(potr_context *ctx, cplat_monotonic_time now)
{
    potr_internal_receiver *receiver;
    cplat_timespan timeout = potr_internal_response_timeout(ctx);
    int ret = potr_internal_group_keys_generate(&ctx->group_keys);

    if (ret != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "group_key[service_id=%" PRId64 "]: key generation failed (result=%d)",
                   ctx->service.service_id, ret);
        return ret;
    }

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        if (receiver->certificate.established != 0 &&
            receiver->certificate.key_number_waiting == POTR_INTERNAL_GROUP_KEY_NUMBER_NONE)
        {
            receiver->certificate.key_number_waiting = ctx->group_keys.next.number;
            receiver->certificate.key_send_at = now;
        }
    }

    if (!has_waiting_receiver_locked(ctx))
    {
        finish_distribution_locked(ctx);
        return POTR_OK;
    }

    ctx->group_key_renewal.distributing = 1;

    if (cplat_monotonic_time_add_timespan(&now, &timeout, &ctx->group_key_renewal.deadline) != CPLAT_OK)
    {
        /* 時刻として表せないほど長い期限では、いまを期限とし、返信のない相手を待ち続けない。 */
        ctx->group_key_renewal.deadline = now;
    }

    return POTR_OK;
}

/*
 * 返信のない KEY のうち、送る時刻になったものを送り、次に起きる時刻を設定する。
 * 受信者が多くてもほかのスレッドの送信を止め続けないよう、1 人ごとにロックを取り直す。
 */
static void send_due_keys(potr_context *ctx, wake_time *wake)
{
    int has_due = 1;

    while (has_due)
    {
        potr_internal_receiver *receiver;
        cplat_monotonic_time now;

        has_due = 0;
        wake->is_set = 0;

        if (cplat_monotonic_time_now(&now) != CPLAT_OK)
        {
            wake->needs_retry = 1;
            return;
        }

        lock_receivers(ctx);

        if (ctx->group_key_renewal.distributing != 0)
        {
            note_wake(wake, ctx->group_key_renewal.deadline);
        }

        for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
        {
            potr_internal_certificate_state *state = &receiver->certificate;

            if (state->established == 0 || state->key_number_waiting == POTR_INTERNAL_GROUP_KEY_NUMBER_NONE)
            {
                continue;
            }

            if (is_reached(now, state->key_send_at))
            {
                potr_internal_certificate_send_group_key_locked(ctx, state, now);

                if (state->key_overdue != 0U)
                {
                    state->key_send_at = overdue_send_time(ctx, now);
                }

                has_due = 1;
                break;
            }

            note_wake(wake, state->key_send_at);
        }

        unlock_receivers(ctx);
    }
}

static void finish_distribution_locked(potr_context *ctx)
{
    ctx->group_key_renewal.distributing = 0;
    potr_internal_group_keys_switch(&ctx->group_keys);
    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "group_key[service_id=%" PRId64 "]: switched to key %u", ctx->service.service_id,
               (unsigned)ctx->group_keys.current.number);
}

/* 配布の完了に、この受信者の返信が要るかを返す。 */
static int is_waiting(const potr_internal_certificate_state *state)
{
    if (state->established != 0)
    {
        return state->key_number_waiting != POTR_INTERNAL_GROUP_KEY_NUMBER_NONE;
    }

    return state->key_awaited != 0U && state->failed == 0;
}

static int has_waiting_receiver_locked(const potr_context *ctx)
{
    const potr_internal_receiver *receiver;

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        if (is_waiting(&receiver->certificate))
        {
            return 1;
        }
    }

    return 0;
}

/* スレッドに状態を見直させる。スレッドが動いていない場合は何もしない。 */
static void wake_thread(potr_internal_group_key_renewal *renewal)
{
    if (renewal->mutex == NULL)
    {
        return;
    }

    cplat_local_lock_lock(renewal->mutex, cplat_timespan_infinity());
    renewal->signaled = 1;
    cplat_condvar_broadcast(renewal->wakeup);
    cplat_local_lock_unlock(renewal->mutex);
}

static void dispose_sync(potr_internal_group_key_renewal *renewal)
{
    if (renewal->wakeup != NULL)
    {
        cplat_condvar_dispose(renewal->wakeup);
        renewal->wakeup = NULL;
    }

    if (renewal->mutex != NULL)
    {
        cplat_local_lock_dispose(renewal->mutex);
        renewal->mutex = NULL;
    }
}

/* 期限までに返信がなかった受信者へ、KEY を次に送る時刻を返す。間隔は、配布の期限と同じ長さとする。 */
static cplat_monotonic_time overdue_send_time(const potr_context *ctx, cplat_monotonic_time now)
{
    cplat_timespan timeout = potr_internal_response_timeout(ctx);
    cplat_monotonic_time at;

    if (cplat_monotonic_time_add_timespan(&now, &timeout, &at) != CPLAT_OK)
    {
        /* 時刻として表せないほど長い場合は、期限までと同じ間隔で送り直す。 */
        timeout = potr_internal_group_key_renewal_resend_interval(ctx);

        if (cplat_monotonic_time_add_timespan(&now, &timeout, &at) != CPLAT_OK)
        {
            at = now;
        }
    }

    return at;
}

static int is_reached(cplat_monotonic_time now, cplat_monotonic_time deadline)
{
    int order = -1;

    return cplat_monotonic_time_compare(&now, &deadline, &order) == CPLAT_OK && order >= 0;
}

/* 次に起きる時刻を、早いほうにする。 */
static void note_wake(wake_time *wake, cplat_monotonic_time at)
{
    if (wake->is_set == 0 || is_reached(wake->at, at))
    {
        wake->at = at;
        wake->is_set = 1;
    }
}

static void lock_receivers(potr_context *ctx)
{
    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
}

static void unlock_receivers(potr_context *ctx)
{
    cplat_local_lock_unlock(ctx->callback_mutex);
    cplat_local_lock_unlock(ctx->certificate_mutex);
}
