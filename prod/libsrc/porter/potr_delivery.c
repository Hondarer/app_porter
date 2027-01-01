/**
 *******************************************************************************
 *  @file           potr_delivery.c
 *  @brief          送ったデータが相手に届いたことを、UDP で数えます。
 *  @author         Tetsuo Honda
 *  @date           2026/12/31
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <inttypes.h>

#include <porter/infra/potr_trace.h>
#include <porter/potr_context.h>
#include <porter/potr_delivery.h>

static int notice_is_valid(const potr_internal_receive_notice *notice, uint32_t next_seq);
static int is_same_session(const potr_internal_delivery *delivery, const potr_internal_receive_notice *notice);
static void adopt_notice(potr_internal_delivery *delivery, const potr_internal_receive_notice *notice);

/* Doxygen コメントは、宣言に記載 */

potr_internal_receive_notice potr_internal_receive_notice_from_packet(const potr_packet *packet, uint8_t reasons)
{
    potr_internal_receive_notice notice;

    notice.session_tv_sec = packet->session_tv_sec;
    notice.session_tv_nsec = packet->session_tv_nsec;
    notice.session_id = packet->session_id;
    notice.received_next = packet->seq_num;
    notice.received_first = packet->ack_num;
    notice.is_skipped = (reasons & POTR_FLOW_CONTROL_REASON_SKIPPED) != 0U;
    notice.has_pending = (reasons & POTR_FLOW_CONTROL_REASON_PENDING) != 0U;
    notice._pad = 0;

    return notice;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_delivery_accept_single(potr_internal_delivery *delivery, const potr_internal_receive_notice *notice,
                                         uint32_t next_seq, cplat_monotonic_time now,
                                         potr_internal_undelivered_reason *reason_out)
{
    const int is_same = is_same_session(delivery, notice);
    int has_undelivered = 0;

    potr_internal_optional_monotonic_time_set(&delivery->notified_at, now);

    /* 受け取ったデータを利用者へ渡せなかったことは、番号からは分からないため、印で判定する。 */
    if (is_same != 0 && notice->is_skipped != 0 && delivery->is_skipped == 0)
    {
        delivery->is_skipped = 1;
        *reason_out = POTR_UNDELIVERED_REASON_SKIPPED;
        has_undelivered = 1;
    }

    if (notice_is_valid(notice, next_seq) == 0 ||
        (is_same != 0 && (int32_t)(notice->received_next - delivery->confirmed_seq) < 0))
    {
        return has_undelivered;
    }

    if (is_same == 0)
    {
        delivery->is_skipped = notice->is_skipped;

        if (notice->is_skipped != 0)
        {
            *reason_out = POTR_UNDELIVERED_REASON_SKIPPED;
            has_undelivered = 1;
        }
    }

    /*
     * 受け取り始めの番号が前と同じ場合は、比べない。番号が一巡した後は、確かめた番号より先か後かを誤るためである。
     * 監視の期限切れの後に同じ相手が続きから受け取った場合も、番号は変わらない。
     */
    if ((is_same == 0 || notice->received_first != delivery->received_first) &&
        (int32_t)(notice->received_first - delivery->confirmed_seq) > 0)
    {
        *reason_out = POTR_UNDELIVERED_REASON_PEER_GONE;

        if (is_same != 0)
        {
            *reason_out = POTR_UNDELIVERED_REASON_SKIPPED;
        }

        has_undelivered = 1;
    }

    if (is_same == 0)
    {
        delivery->has_hint = 0;
    }

    adopt_notice(delivery, notice);

    return has_undelivered;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_delivery_accept_shared(potr_internal_delivery *delivery, const potr_internal_receive_notice *notice,
                                         uint32_t next_seq, cplat_monotonic_time now)
{
    int has_undelivered = 0;

    potr_internal_optional_monotonic_time_set(&delivery->notified_at, now);

    /*
     * 番号だけでは、途中から加わった受信者と、最初の通知が失われた後に途中のデータを失った受信者を区別できないため、印で判定する。
     */
    if (notice->is_skipped != 0 && delivery->is_skipped == 0)
    {
        delivery->is_skipped = 1;
        has_undelivered = 1;
    }

    if (notice_is_valid(notice, next_seq) == 0 ||
        (delivery->is_notified != 0 && (int32_t)(notice->received_next - delivery->confirmed_seq) < 0))
    {
        return has_undelivered;
    }

    if (delivery->is_notified == 0)
    {
        /* 受信者が最初に知らせた、受け取り始めの番号から数え始める。その番号から、次に受け取る番号の手前までは届いている。 */
        delivery->confirmed_seq = notice->received_next;
    }

    adopt_notice(delivery, notice);

    return has_undelivered;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_delivery_accept_fin(potr_internal_delivery *delivery, const potr_packet *packet, uint32_t next_seq)
{
    delivery->is_peer_closed = 1;

    /* 受け取り始めの番号を知らされていない相手の番号は、どこから数えた番号かが分からないため使わない。 */
    if (delivery->is_notified == 0 || delivery->session_id != packet->session_id ||
        delivery->session_tv_sec != packet->session_tv_sec || delivery->session_tv_nsec != packet->session_tv_nsec)
    {
        return;
    }

    if ((int32_t)(packet->seq_num - delivery->confirmed_seq) > 0 && (int32_t)(next_seq - packet->seq_num) >= 0)
    {
        delivery->confirmed_seq = packet->seq_num;
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_delivery_accept_limit(potr_internal_delivery *delivery, uint32_t send_limit, uint32_t window_size,
                                         uint32_t next_seq)
{
    const uint32_t hinted_seq = send_limit - (window_size - 1U);

    if ((int32_t)(hinted_seq - delivery->confirmed_seq) <= 0)
    {
        delivery->has_hint = 0;
        return;
    }

    if ((int32_t)(next_seq - hinted_seq) < 0 ||
        (delivery->has_hint != 0 && (int32_t)(hinted_seq - delivery->hinted_seq) <= 0))
    {
        return;
    }

    delivery->hinted_seq = hinted_seq;
    delivery->has_hint = 1;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_delivery_notify(potr_context *ctx)
{
    if (ctx->delivery_mutex == NULL || cplat_atomic_load_i32(&ctx->close_requested, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        return;
    }

    cplat_local_lock_lock(ctx->delivery_mutex, cplat_timespan_infinity());
    ctx->delivery_event_count++;
    cplat_condvar_signal(ctx->delivery_cv);
    cplat_local_lock_unlock(ctx->delivery_mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_mark_undelivered(potr_context *ctx)
{
    cplat_atomic_store_i32(&ctx->has_undelivered, 1, CPLAT_MEMORY_ORDER_RELEASE);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_report_undelivered(potr_context *ctx, potr_peer_id peer_id, potr_internal_undelivered_reason reason,
                                      uint32_t confirmed_seq, uint32_t next_seq)
{
    const char *reason_text = "dropped";

    if (reason == POTR_UNDELIVERED_REASON_PEER_GONE)
    {
        reason_text = "peer_gone";
    }
    else if (reason == POTR_UNDELIVERED_REASON_SKIPPED)
    {
        reason_text = "skipped";
    }

    potr_internal_mark_undelivered(ctx);
    POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
               "undelivered[service_id=%" PRId64 "]: peer=%" PRIu64 " reason=%s confirmed=%u next=%u",
               ctx->service.service_id, peer_id, reason_text, (unsigned)confirmed_seq, (unsigned)next_seq);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_receive_start_adopt(potr_internal_receive_start *start, uint32_t session_id,
                                       const cplat_utc_time *session_ts, uint32_t first_seq)
{
    if (start->is_known == 0 || start->session_id != session_id || start->session_ts.tv_sec != session_ts->tv_sec ||
        start->session_ts.tv_nsec != session_ts->tv_nsec)
    {
        start->session_ts = *session_ts;
        start->session_id = session_id;
        start->received_first = first_seq;
        start->received_next = first_seq;
        start->first_skipped = 0U;
        start->is_known = 1;
        start->is_skipped = 0;
        start->is_first_element_checked = 0;
        return;
    }

    /* 遅れて届いた古い DATA から受け取り直した場合も、続きとみなす。次に受け取る番号は戻さない。 */
    if ((int32_t)(first_seq - start->received_next) <= 0)
    {
        return;
    }

    if (start->is_skipped == 0)
    {
        start->first_skipped = start->received_next;
        start->is_skipped = 1;
    }

    start->received_first = first_seq;
    start->received_next = first_seq;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_receive_start_advance(potr_internal_receive_start *start, uint32_t next_seq)
{
    if (start->is_known != 0 && (int32_t)(next_seq - start->received_next) > 0)
    {
        start->received_next = next_seq;
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_receive_start_mark_lost(potr_internal_receive_start *start, uint32_t lost_seq)
{
    if (start->is_known == 0 || start->is_skipped != 0)
    {
        return 0;
    }

    start->first_skipped = lost_seq;
    start->is_skipped = 1;

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

uint32_t potr_internal_receive_start_fin_seq(const potr_internal_receive_start *start)
{
    if (start->is_known == 0)
    {
        return 0U;
    }

    return (start->is_skipped != 0) ? start->first_skipped : start->received_next;
}

/* 知らされた番号の前後の関係が正しいかを返す。正しくない番号は、確かめた番号を誤って進めるため使わない。 */
static int notice_is_valid(const potr_internal_receive_notice *notice, uint32_t next_seq)
{
    return (int32_t)(next_seq - notice->received_next) >= 0;
}

/* 前に番号を知らせた相手と、同じセッションからの通知かを返す。 */
static int is_same_session(const potr_internal_delivery *delivery, const potr_internal_receive_notice *notice)
{
    return delivery->is_notified != 0 && delivery->session_id == notice->session_id &&
           delivery->session_tv_sec == notice->session_tv_sec && delivery->session_tv_nsec == notice->session_tv_nsec;
}

/* 知らせた相手を記録し、確かめた番号を、次に受け取る番号まで進める。 */
static void adopt_notice(potr_internal_delivery *delivery, const potr_internal_receive_notice *notice)
{
    delivery->session_tv_sec = notice->session_tv_sec;
    delivery->session_tv_nsec = notice->session_tv_nsec;
    delivery->session_id = notice->session_id;
    delivery->received_first = notice->received_first;
    delivery->has_pending = notice->has_pending;

    if ((int32_t)(notice->received_next - delivery->confirmed_seq) > 0)
    {
        delivery->confirmed_seq = notice->received_next;
    }

    delivery->is_notified = 1;
}
