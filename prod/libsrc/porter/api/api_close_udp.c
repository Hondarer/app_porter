/**
 *******************************************************************************
 *  @file           api_close_udp.c
 *  @brief          再送を行う UDP のサービスを閉じるときに、届いたことを確かめます。
 *  @author         Tetsuo Honda
 *  @date           2026/12/31
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>

#include <cplat/sync/sync.h>
#include <porter/porter_result.h>

#include "api_close_udp.h"
#include <porter/infra/potr_send_queue.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/infra/potr_trace.h>
#include <porter/infra/time.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_delivery.h>
#include <porter/potr_flow_control.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/receiver_report.h>

/** ある時点の、届いたことの確認の状況です。 */
typedef struct delivery_check
{
    size_t found;       /**< 確かめる相手の数。 */
    size_t unconfirmed; /**< 最後まで届いたことを確かめていない相手の数。 */
    size_t waiting;     /**< そのうち、確認を待つ相手の数。 */
    potr_internal_optional_monotonic_time
        until; /**< 待つ相手のうち、最も早く待つのをやめる時刻。未設定は、待つ相手がないことを表します。 */
} delivery_check;

static void wait_for_confirmation(potr_context *ctx);
static delivery_check check_delivery(potr_context *ctx, cplat_monotonic_time now);
static void add_peer_check(potr_context *ctx, potr_internal_peer_context *peer, cplat_monotonic_time now,
                           delivery_check *check);
static int is_waitable(uint64_t send_limit, const potr_internal_delivery *delivery, cplat_monotonic_time last_packet_at,
                       cplat_monotonic_time now, cplat_timespan lifetime, potr_internal_optional_monotonic_time *until);
static int send_queries(potr_context *ctx);
static int send_receiver_queries(potr_context *ctx);
static uint32_t read_next_seq(potr_context *ctx);
static uint64_t read_event_count(potr_context *ctx);
static void wait_event(potr_context *ctx, uint64_t seen, cplat_timespan timeout);
static int is_later(cplat_monotonic_time left, cplat_monotonic_time right);
static cplat_monotonic_time add_span(cplat_monotonic_time base, cplat_timespan span);
static cplat_timespan shorter_until(cplat_timespan wait, cplat_monotonic_time until, cplat_monotonic_time now);
static cplat_timespan next_query_interval(cplat_timespan interval, cplat_timespan maximum);

/* Doxygen コメントは、宣言に記載 */

void api_confirm_udp_delivery(potr_context *ctx)
{
    /* 受付済みの API の回収で期限に達した場合は、送信キューを中断済みのため、送信の完了も確認も待たない。 */
    if (cplat_atomic_load_i32(&ctx->close_timed_out, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        return;
    }

    if (potr_internal_send_queue_wait_drained_until(&ctx->send_queue, ctx->close_deadline_at) != POTR_OK)
    {
        /* 期限で打ち切ったことを記録するために呼ぶ。戻り値は、待機の結果と同じため明示的に破棄する。 */
        (void)potr_internal_close_remaining(ctx, NULL, NULL);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_CANCELED);
        return;
    }

    wait_for_confirmation(ctx);
}

/* Doxygen コメントは、宣言に記載 */

int api_decide_udp_close_result(potr_context *ctx)
{
    const int is_timed_out = cplat_atomic_load_i32(&ctx->close_timed_out, CPLAT_MEMORY_ORDER_ACQUIRE) != 0;
    int is_undelivered = cplat_atomic_load_i32(&ctx->has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE) != 0;
    cplat_monotonic_time now = {0, 0};
    delivery_check check;
    int result = POTR_OK;

    /* 時刻は、監視の期限が切れた受信者を外すためだけに使う。取得できない場合は 0 のままとし、受信者を外さない。 */
    (void)cplat_monotonic_time_now(&now);
    check = check_delivery(ctx, now);

    /* 送信スレッドの終了の後に残ったエントリは、送られない。 */
    if (potr_internal_send_queue_has_unsent(&ctx->send_queue) != 0)
    {
        is_undelivered = 1;
    }

    if (is_timed_out)
    {
        result = POTR_ERR_TIMEOUT;
    }
    else if (is_undelivered || check.unconfirmed > 0U)
    {
        result = POTR_ERR_DISCONNECTED;
    }
    else
    {
        /* すべて届いたことを確かめたため、POTR_OK のままとする。 */
    }

    if (result != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "potr_service_close: service_id=%" PRId64
                   " UDP close with unconfirmed data (unconfirmed=%zu undelivered=%d result=%d)",
                   ctx->service.service_id, check.unconfirmed, is_undelivered, result);
    }

    return result;
}

/*
 * 送り終えた DATA を、相手が最後まで受け取ったことを確かめる。待つ相手がいなくなるか、期限を過ぎるまで待つ。
 * 最後の DATA が失われると、その後に届く DATA がないため、受信側は次の PING まで気付けない。
 * 番号付きの問い合わせを、送り終えた直後から、間隔を 2 倍ずつ延ばして送ることで、受信側に再送を求めさせる。
 */
static void wait_for_confirmation(potr_context *ctx)
{
    const cplat_timespan maximum = ctx->flow_control_config.request_interval;
    cplat_timespan interval = next_query_interval(cplat_timespan_zero(), maximum);
    cplat_monotonic_time query_at;
    cplat_monotonic_time find_until;

    if (cplat_monotonic_time_now(&query_at) != CPLAT_OK)
    {
        return;
    }

    /* 受信者が見つからない multicast と broadcast では、送り終えてから、この時刻まで待つ。 */
    find_until = add_span(query_at, ctx->flow_control_config.request_lifetime);

    for (;;)
    {
        const uint64_t seen = read_event_count(ctx);
        cplat_timespan wait = potr_internal_timespan_from_milliseconds((int64_t)POTR_INTERNAL_FLOW_RECHECK_MS);
        cplat_timespan remaining = cplat_timespan_infinity();
        cplat_monotonic_time now;
        delivery_check check;
        int order = 0;

        if (cplat_monotonic_time_now(&now) != CPLAT_OK || potr_internal_block_is_service_blocked(ctx) ||
            cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) != POTR_OK)
        {
            return;
        }

        check = check_delivery(ctx, now);

        if (check.found == 0U && type_uses_shared_destination(ctx->service.type) && ctx->has_sent_data != 0 &&
            is_later(find_until, now) != 0)
        {
            potr_internal_optional_monotonic_time_set(&check.until, find_until);
        }

        if (!potr_internal_optional_monotonic_time_is_set(&check.until))
        {
            return;
        }

        /* すべて確かめた後に期限を過ぎても、期限の超過にしないため、確認の後に調べる。 */
        if (potr_internal_close_remaining(ctx, NULL, &remaining) != POTR_OK)
        {
            return;
        }

        if (is_later(query_at, now) == 0)
        {
            const int is_cut = send_queries(ctx);

            if (cplat_monotonic_time_now(&now) != CPLAT_OK)
            {
                return;
            }

            if (is_cut != 0)
            {
                /*
                 * 期限で送るのをやめたため、問い合わせていない相手が残っている。待つ時間を過ぎた相手と区別せずに、
                 * 期限の超過とする。送る間に全員の確認が済んだ場合は、超過にしない。戻り値は、記録と同じため明示的に破棄する。
                 */
                if (check_delivery(ctx, now).unconfirmed != 0U)
                {
                    (void)potr_internal_close_remaining(ctx, NULL, NULL);
                }

                return;
            }

            /* 送出で待つことがあるため、間隔は送り終えた時刻から数え、状況と残り時間を調べ直してから待つ。 */
            query_at = add_span(now, interval);
            interval = next_query_interval(interval, maximum);
            continue;
        }

        /* 閉塞、相手の切断、異常は、この待機を起こさないため、待つ時間を区切って確かめ直す。 */
        wait = shorter_until(wait, query_at, now);
        wait = shorter_until(wait, check.until.value, now);

        if (cplat_timespan_compare(&remaining, &wait, &order) == CPLAT_OK && order < 0)
        {
            wait = remaining;
        }

        wait_event(ctx, seen, wait);
    }
}

/* 確かめる相手の全員について、いまの状況を調べる。ロックを保持せずに呼ぶ。 */
static delivery_check check_delivery(potr_context *ctx, cplat_monotonic_time now)
{
    delivery_check check = {0U, 0U, 0U, potr_internal_optional_monotonic_time_none()};

    if (type_uses_shared_destination(ctx->service.type))
    {
        potr_internal_receiver_close_status status;

        /* 1 件も送っていない場合は、受信者がいても、確かめるデータがない。 */
        if (ctx->has_sent_data == 0)
        {
            return check;
        }

        status = potr_internal_receiver_get_close_status(ctx, now, read_next_seq(ctx), &check.until);
        check.found = status.found;
        check.unconfirmed = status.unconfirmed;
        check.waiting = status.waiting;
    }
    else if (ctx->is_multi_peer)
    {
        int i;

        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

        for (i = 0; i < ctx->max_peers; i++)
        {
            if (ctx->peers[i].active != 0)
            {
                add_peer_check(ctx, &ctx->peers[i], now, &check);
            }
        }

        cplat_local_lock_unlock(ctx->peers_mutex);
    }
    else
    {
        const uint32_t next_seq = read_next_seq(ctx);
        const int is_silent = ctx->service.type == POTR_TYPE_UNICAST && potr_internal_receiver_is_silent(ctx) != 0;
        cplat_monotonic_time last_packet_at = {0, 0};
        potr_internal_delivery delivery;

        cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
        delivery = ctx->delivery;
        cplat_local_lock_unlock(ctx->callback_mutex);

        /* 相手から何も受けていない場合は、時刻の 0 のままとし、最初の問い合わせから数える。 */
        (void)potr_internal_monotonic_atomic_time_load(&ctx->flow_last_packet_at, &last_packet_at);
        check.found = 1U;

        if (delivery.confirmed_seq != next_seq)
        {
            check.unconfirmed = 1U;

            /*
             * 片方向の種別では、相手とつながっているかを知る方法がないため、何も届かない時間だけで判断する。
             * 送り切る間に、相手がいなくなったと判断済みの場合は、改めて待たない。
             */
            if (is_silent == 0 &&
                (!is_bidirectional_udp_type(ctx->service.type) ||
                 cplat_atomic_load_i32(&ctx->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0) &&
                is_waitable(cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE), &delivery,
                            last_packet_at, now, ctx->flow_control_config.request_lifetime, &check.until) != 0)
            {
                check.waiting = 1U;
            }
        }
    }

    return check;
}

/* N:1 の 1 つのピアの状況を、check へ加える。peers_mutex を保持して呼ぶ。 */
static void add_peer_check(potr_context *ctx, potr_internal_peer_context *peer, cplat_monotonic_time now,
                           delivery_check *check)
{
    uint32_t next_seq;

    cplat_local_lock_lock(peer->send_window_mutex, cplat_timespan_infinity());
    next_seq = peer->send_window.next_seq;
    cplat_local_lock_unlock(peer->send_window_mutex);

    check->found++;

    if (peer->delivery.confirmed_seq == next_seq)
    {
        return;
    }

    check->unconfirmed++;

    if (cplat_atomic_load_i32(&peer->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0 &&
        is_waitable(peer->flow_send_limit, &peer->delivery, peer->flow_last_packet_at, now,
                    ctx->flow_control_config.request_lifetime, &check->until) != 0)
    {
        check->waiting++;
    }
}

/*
 * 1 対 1 の種別の相手について、確認を待つかを返す。待つ場合は、待つのをやめる時刻が *until より早ければ書き換える。
 * 相手が先に閉じた場合は、FIN に載った番号で決まる。一度は知らせた送出上限を、何も届かずに破棄した相手は、改めて待たない。
 * 一度も知らせていない相手は、送り終える直前に受信を始めることがあるため、送り切る間に破棄していても待つ。
 * 何も届かない時間は、最初の確認の問い合わせと、最後に届いたパケットの遅いほうから数える。
 */
static int is_waitable(uint64_t send_limit, const potr_internal_delivery *delivery, cplat_monotonic_time last_packet_at,
                       cplat_monotonic_time now, cplat_timespan lifetime, potr_internal_optional_monotonic_time *until)
{
    cplat_monotonic_time since = now;
    cplat_monotonic_time give_up_at;

    if (delivery->is_peer_closed != 0 ||
        (delivery->is_notified != 0 && (send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK) == POTR_FLOW_SEND_LIMIT_NO_PEER))
    {
        return 0;
    }

    if (potr_internal_optional_monotonic_time_is_set(&delivery->close_query_at))
    {
        since = delivery->close_query_at.value;
    }

    if (is_later(last_packet_at, since) != 0)
    {
        since = last_packet_at;
    }

    give_up_at = add_span(since, lifetime);

    if (is_later(give_up_at, now) == 0)
    {
        return 0;
    }

    if (!potr_internal_optional_monotonic_time_is_set(until) || is_later(until->value, give_up_at) != 0)
    {
        potr_internal_optional_monotonic_time_set(until, give_up_at);
    }

    return 1;
}

/*
 * まだ確かめていない相手の全員へ、番号付きの問い合わせを送る。ロックを保持せずに呼ぶ。
 * 送信の空きを待つと、相手の数だけ時間がかかるため、1 つの相手へ送る前ごとに、閉じる期限を調べる。
 * 期限を過ぎて残りの相手へ送るのをやめた場合は 1、全員へ送った場合は 0 を返す。
 */
static int send_queries(potr_context *ctx)
{
    cplat_monotonic_time now;
    int is_cut = 0;

    if (type_uses_shared_destination(ctx->service.type))
    {
        return send_receiver_queries(ctx);
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return 0;
    }

    if (!ctx->is_multi_peer)
    {
        cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

        if (!potr_internal_optional_monotonic_time_is_set(&ctx->delivery.close_query_at))
        {
            potr_internal_optional_monotonic_time_set(&ctx->delivery.close_query_at, now);
        }

        cplat_local_lock_unlock(ctx->callback_mutex);
        potr_internal_flow_control_send_query(ctx, NULL);
    }
    else
    {
        int i;

        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

        for (i = 0; i < ctx->max_peers; i++)
        {
            potr_internal_peer_context *peer = &ctx->peers[i];
            delivery_check check = {0U, 0U, 0U, potr_internal_optional_monotonic_time_none()};

            if (peer->active == 0)
            {
                continue;
            }

            add_peer_check(ctx, peer, now, &check);

            if (check.waiting == 0U)
            {
                continue;
            }

            if (potr_internal_close_is_expired(ctx) != 0)
            {
                is_cut = 1;
                break;
            }

            if (!potr_internal_optional_monotonic_time_is_set(&peer->delivery.close_query_at))
            {
                potr_internal_optional_monotonic_time_set(&peer->delivery.close_query_at, now);
            }

            potr_internal_flow_control_send_query(ctx, peer);

            /* 後の相手の待つ時間を、その相手へ問い合わせた時刻から数える。取得できない場合は、前の時刻のまま使う。 */
            (void)cplat_monotonic_time_now(&now);
        }

        cplat_local_lock_unlock(ctx->peers_mutex);
    }

    return is_cut;
}

/*
 * multicast と broadcast で、まだ確かめていない受信者の全員を載せて、問い合わせを送る。
 * 1 個に載せきれない場合は、続けて複数を送る。途中で受信者が増減すると、重複するか漏れることがあるが、次の問い合わせで補う。
 * 戻り値と、期限を調べる理由は、send_queries() と同じである。
 */
static int send_receiver_queries(potr_context *ctx)
{
    potr_internal_packet_session_hdr receivers[POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX];
    const size_t capacity = potr_internal_flow_control_query_capacity(ctx);
    const uint32_t next_seq = read_next_seq(ctx);
    cplat_monotonic_time now;
    size_t skip = 0U;
    size_t count;

    do
    {
        if (cplat_monotonic_time_now(&now) != CPLAT_OK)
        {
            return 0;
        }

        if (skip != 0U && potr_internal_close_is_expired(ctx) != 0)
        {
            return 1;
        }

        count = potr_internal_receiver_unconfirmed_list(ctx, now, next_seq, skip, receivers, capacity);
        potr_internal_flow_control_send_receiver_query(ctx, receivers, count);
        skip += count;
    } while (count == capacity);

    return 0;
}

/* 1 対 1 と 1 対多で、自局が次に使う番号を返す。 */
static uint32_t read_next_seq(potr_context *ctx)
{
    uint32_t next_seq;

    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
    next_seq = ctx->send_window.next_seq;
    cplat_local_lock_unlock(ctx->send_window_mutex);

    return next_seq;
}

/* 受信スレッドが、相手からパケットが届いたことを知らせた回数を返す。 */
static uint64_t read_event_count(potr_context *ctx)
{
    uint64_t count;

    cplat_local_lock_lock(ctx->delivery_mutex, cplat_timespan_infinity());
    count = ctx->delivery_event_count;
    cplat_local_lock_unlock(ctx->delivery_mutex);

    return count;
}

/* seen を読んだ後に知らせがあれば、待たずに戻る。なければ、次の知らせを timeout まで待つ。 */
static void wait_event(potr_context *ctx, uint64_t seen, cplat_timespan timeout)
{
    cplat_local_lock_lock(ctx->delivery_mutex, cplat_timespan_infinity());

    if (ctx->delivery_event_count == seen)
    {
        /* 通知と時間切れのいずれでも、呼び出し元が状況を調べ直すため、戻り値は明示的に破棄する。 */
        (void)cplat_condvar_wait(ctx->delivery_cv, ctx->delivery_mutex, timeout);
    }

    cplat_local_lock_unlock(ctx->delivery_mutex);
}

/* left が right より後の時刻かを返す。比較できない場合は 0 を返す。 */
static int is_later(cplat_monotonic_time left, cplat_monotonic_time right)
{
    int order = 0;

    return cplat_monotonic_time_compare(&left, &right, &order) == CPLAT_OK && order > 0;
}

/* base に span を加えた時刻を返す。時刻として表せない場合は base を返す。 */
static cplat_monotonic_time add_span(cplat_monotonic_time base, cplat_timespan span)
{
    cplat_monotonic_time at = base;

    if (cplat_monotonic_time_add_timespan(&base, &span, &at) != CPLAT_OK)
    {
        return base;
    }

    return at;
}

/* wait と、now から until までの時間の、短いほうを返す。until を過ぎている場合は 0 を返す。 */
static cplat_timespan shorter_until(cplat_timespan wait, cplat_monotonic_time until, cplat_monotonic_time now)
{
    cplat_timespan remaining;
    int order = 0;

    if (is_later(until, now) == 0)
    {
        return cplat_timespan_zero();
    }

    if (cplat_monotonic_time_difference(&until, &now, &remaining) == CPLAT_OK &&
        cplat_timespan_compare(&remaining, &wait, &order) == CPLAT_OK && order < 0)
    {
        return remaining;
    }

    return wait;
}

/* 次の問い合わせまでの間隔を返す。interval が 0 の場合は、最初の間隔を返す。maximum を超えない。 */
static cplat_timespan next_query_interval(cplat_timespan interval, cplat_timespan maximum)
{
    cplat_timespan next = potr_internal_timespan_from_milliseconds((int64_t)POTR_FLOW_QUERY_INITIAL_INTERVAL_MS);
    int order = 0;

    if (!cplat_timespan_is_zero(interval) && cplat_timespan_add(&interval, &interval, &next) != CPLAT_OK)
    {
        return maximum;
    }

    if (cplat_timespan_compare(&next, &maximum, &order) != CPLAT_OK || order > 0)
    {
        return maximum;
    }

    return next;
}
