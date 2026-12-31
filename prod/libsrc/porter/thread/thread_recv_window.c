/**
 *******************************************************************************
 *  @file           thread_recv_window.c
 *  @brief          受信ウィンドウへの投入、再送要求、順序整列を行います。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <assert.h>
#include <inttypes.h>
#include <string.h>

#include <cplat/base/platform.h>
#include <porter/infra/potr_send_queue.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <cplat/sync/sync.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/trace/trace_point.h>
#include <porter/infra/potr_trace.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/seqnum.h>
#include <porter/protocol/window.h>
#include <porter/potr_context.h>

#include "thread_recv_fin.h"
#include "thread_recv_session.h"
#include "thread_recv_window.h"

/** 同じ番号の再送の要求を重複として無視する時間 [ns]。 */
#define POTR_NACK_DEDUP_NANOSECONDS INT64_C(200000000)

static_assert(POTR_NACK_DEDUP_NANOSECONDS > 0, "porter: NACK dedup interval must be positive");

/**
 * 再送が失われたと判定する、送出番号の差のしきい値 [経路 1 つあたりのパケット数]。
 * 再送より後に送ったパケットがこの数だけ届いたのに、同じ通番を再び求められた場合は、再送が失われたと判定する。
 * see: https://www.rfc-editor.org/rfc/rfc9002.html#section-6.1.1
 */
#define NACK_LOST_RESEND_PACKET_THRESHOLD 3U

static_assert(NACK_LOST_RESEND_PACKET_THRESHOLD >= 1U &&
                  NACK_LOST_RESEND_PACKET_THRESHOLD <= UINT32_MAX / POTR_MAX_PATH,
              "porter: lost resend threshold multiplied by the path count must fit in uint32_t");

/**
 * 受信ウィンドウの使用率の警告のしきい値を表す分数の分子と分母。
 * 使用率が NACK_STRETCH_WARN_NUM / NACK_STRETCH_WARN_DEN 以上の場合に警告する。
 */
#define NACK_STRETCH_WARN_NUM 8U
#define NACK_STRETCH_WARN_DEN 10U

static_assert(NACK_STRETCH_WARN_NUM >= 1U && NACK_STRETCH_WARN_NUM <= NACK_STRETCH_WARN_DEN,
              "porter: recv_window utilization threshold must be in (0, 1]");
static_assert((uint64_t)POTR_MAX_WINDOW_SIZE * NACK_STRETCH_WARN_DEN <= UINT32_MAX,
              "porter: recv_window utilization comparison must fit in uint32_t");

/**
 * multicast と broadcast の受信者が、欠番に気付いてから再送を求めるまでに待つ時間の上限 [ns]。
 * 受信者の全員が同じ欠番を同時に求めると、送信者へ要求が集中するため、0 からこの値までの乱数の時間だけ待つ。
 */
#define FIRST_REQUEST_SPREAD_NANOSECONDS 5000000U

/** 再送を求めてから、次に求められるようになるまでの時間の下限 [ns]。 */
#define REQUEST_INTERVAL_MIN_NANOSECONDS 10000000U

/** 再送を求めてから、次に求められるようになるまでの時間の、下限に加える乱数の上限 [ns]。 */
#define REQUEST_INTERVAL_SPREAD_NANOSECONDS 10000000U

static_assert(FIRST_REQUEST_SPREAD_NANOSECONDS < 1000000000U &&
                  REQUEST_INTERVAL_MIN_NANOSECONDS + REQUEST_INTERVAL_SPREAD_NANOSECONDS < 1000000000U,
              "porter: resend request intervals must be shorter than one second");

/** 再送の要求への応え方です。 */
typedef enum nack_response
{
    NACK_RESPONSE_NONE,             /**< 重複か、まだ送っていない番号のため、何もしない。 */
    NACK_RESPONSE_RESEND,           /**< 送信スレッドへ再送を渡した。 */
    NACK_RESPONSE_REJECT_EXCLUDED,  /**< 要求した受信者を待つのをやめているため、REJECT を返す。 */
    NACK_RESPONSE_REJECT_MISSING,   /**< 送信ウィンドウにないため、REJECT を返す。 */
    NACK_RESPONSE_REJECT_TOO_LARGE, /**< 要求した受信者が受け取れない大きさのため、REJECT を返す。 */
    NACK_RESPONSE_CLOCK_FAILURE     /**< 経過時間を求められない。 */
} nack_response;

/** 再送の要求 1 件の判定に使う情報と、判定の結果です。 */
typedef struct nack_request
{
    const potr_packet *packet;                  /**< 受信した NACK。 */
    potr_internal_requester_state state;        /**< 要求した相手の状態。 */
    potr_internal_packet_session_hdr requester; /**< 要求した相手のセッション識別子。 */
    potr_internal_u128 accepted_counter;        /**< 要求した側が受け入れた最大の送出番号。 */
    cplat_monotonic_time now;                   /**< 判定に使う時刻。 */
    size_t payload_size;   /**< 断る番号の DATA の大きさ [byte]。REJECT_TOO_LARGE の場合だけ有効。 */
    uint32_t reject_seq;   /**< 断る番号。REJECT を返す場合だけ有効。 */
    int is_known_received; /**< 断る番号を、相手がすでに受け取ったと分かっているか (1: 分かっている)。 */
} nack_request;

static void fill_own_session_hdr(const thread_recv_slot *slot, potr_internal_packet_session_hdr *shdr);
static potr_internal_nack_sent slot_send_packet(thread_recv_slot *slot, const potr_packet *packet);
static void slot_send_nack(thread_recv_slot *slot, uint32_t nack_seq, const uint8_t *bitmap);
static void slot_send_reject(thread_recv_slot *slot, const nack_request *request);
static int reorder_gap_ready(thread_recv_slot *slot, uint32_t nack_num);
static void fail_clock(potr_context *ctx);
static void note_sent_end(thread_recv_slot *slot, uint32_t sent_end_seq);
static void request_missing(thread_recv_slot *slot, int has_arrival);
static int is_resend_wait_over(const thread_recv_slot *slot, cplat_monotonic_time now);
static cplat_timespan first_request_wait(const thread_recv_slot *slot, cplat_monotonic_time now);
static void send_resend_request(thread_recv_slot *slot, cplat_monotonic_time now);
static void schedule_next_request(thread_recv_slot *slot, cplat_monotonic_time now);
static cplat_monotonic_time add_or_keep(cplat_monotonic_time base, cplat_timespan interval);
static void note_resend_request(thread_recv_slot *slot, uint32_t requested_end, cplat_monotonic_time now);
static void start_resend_wait(thread_recv_slot *slot, uint32_t seq, cplat_monotonic_time now);
static int is_time_reached(cplat_monotonic_time now, cplat_monotonic_time target);
static void mark_backlog(potr_context *ctx, potr_internal_resend_wait *wait);
static int is_backlog_read(const potr_context *ctx, const potr_internal_resend_wait *wait);
static int slot_abandon_gap(thread_recv_slot *slot);
static void forget_key(potr_context *ctx);
static void warn_window_utilization(const thread_recv_slot *slot, uint32_t seq_num);
static void raw_accept_outer(thread_recv_slot *slot, const potr_packet *pkt, int path_idx);
static int raw_make_room(thread_recv_slot *slot, uint32_t seq_num);
static int raw_resolve_gaps(thread_recv_slot *slot);
static void raw_deliver_held(thread_recv_slot *slot);
static void raw_skip_tail(thread_recv_slot *slot);
static void raw_skip_gap(thread_recv_slot *slot, uint32_t resume_seq);
static void raw_notify_loss(thread_recv_slot *slot, uint8_t arrival_paths);
static void raw_note_sent_end(thread_recv_slot *slot, uint32_t sent_end_seq, int path_idx);
static int slot_flow_overflow_disconnect(thread_recv_slot *slot);
static int update_data_path_health(thread_recv_slot *slot, const potr_packet *pkt, int path_idx);
static int slot_drain_recv_window(thread_recv_slot *slot, int *state_changed);
static void slot_deliver_run(thread_recv_slot *slot);
static int slot_finish_reached_fin(thread_recv_slot *slot);
static void read_requester_state(thread_recv_slot *slot, nack_request *request);
static nack_response decide_nack_response(thread_recv_slot *slot, nack_request *request);
static nack_response judge_refusal(const thread_recv_slot *slot, nack_request *request, uint32_t seq_num);
static int is_response_due(const potr_internal_response_record *record, const nack_request *request, int *is_due_out);
static int is_resend_lost(const potr_internal_nack_sent *sent, potr_internal_u128 accepted_counter);

/* Doxygen コメントは、宣言に記載 */

int thread_recv_window_accept_outer(thread_recv_slot *slot, const potr_packet *pkt, int path_idx)
{
    potr_context *ctx = slot->ctx;
    const uint32_t data_end_seq = pkt->seq_num + 1U;
    int push_ret;

    if (is_raw_type(ctx->service.type))
    {
        raw_accept_outer(slot, pkt, path_idx);
        return 0;
    }

    /* 受信ウィンドウへ投入する。 */
    push_ret = potr_internal_window_recv_push(slot->recv_window, pkt);
    if (push_ret != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " seq=%u out of recv_window, dropping"
                   " (base_seq=%u window_size=%u)",
                   ctx->service.service_id, slot->peer_id, (unsigned)pkt->seq_num,
                   (unsigned)slot->recv_window->base_seq, (unsigned)slot->recv_window->window_size);

        /*
         * 受信ウィンドウより先の通番が届いた時点で、next_seq から先が欠落している。
         * パケットを捨てたままにせず、受信ウィンドウに入る範囲の再送を求め、送信側に再送または REJECT 判定を促す。
         * 受信ウィンドウより前の通番は、別の経路から届いた複製か、遅れて届いたパケットであり、終わりを進めない。
         */
        if (push_ret == POTR_ERR_OUT_OF_WINDOW)
        {
            note_sent_end(slot, data_end_seq);
            request_missing(slot, 1);
        }

        return 0;
    }

    warn_window_utilization(slot, pkt->seq_num);

    note_sent_end(slot, data_end_seq);

    if (update_data_path_health(slot, pkt, path_idx) == 0 && (pkt->flags & POTR_FLAG_DATA) != 0)
    {
        /*
         * 双方向 UDP では、相手が先に CONNECTED になって送った DATA を、配送の前に接続を確立して受け取る。
         * 判定の条件は thread_recv_infer_remote_path_state_from_data の宣言を参照。
         */
        thread_recv_infer_remote_path_state_from_data(slot, path_idx);
    }

    /* 整列済みのデータを配信する。保留中の FIN で peer の後始末が終わった場合は slot を参照せずに戻る。 */
    {
        int state_changed = 0;

        if (slot_drain_recv_window(slot, &state_changed) == 0)
        {
            return 0;
        }

        if (state_changed != 0)
        {
            return is_bidirectional_udp_type(ctx->service.type);
        }
    }

    /*
     * 欠番は、配信で受信ウィンドウが進んだ後に判定する。配信の前に判定すると、このパケットで埋まる欠番を求めることがある。
     * 配信で受信の状態を作り直した場合は、判定する欠番がない。
     */
    request_missing(slot, 1);

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_window_on_reject(thread_recv_slot *slot, const potr_packet *pkt, int path_idx,
                                 const cplat_ipv4_endpoint *sender, const uint8_t *wire, size_t wire_size)
{
    potr_context *ctx = slot->ctx;
    uint32_t next_seq;

    /* RAW は NACK を送らないため、REJECT を受け取らない。 */
    if (is_raw_type(ctx->service.type) || reject_is_well_formed(pkt) == 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_DISCARD_MALFORMED);
        return 0;
    }

    if (*slot->peer_session_known == 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_DISCARD_SESSION);
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " REJECT ignored seq=%u (session unknown)",
                   ctx->service.service_id, slot->peer_id, (unsigned)pkt->ack_num);
        return 0;
    }

    /*
     * multicast と broadcast では、ほかの受信者への REJECT も届く。1:1 では、自局が起動し直す前の求めへの REJECT が
     * 届くことがある。再送を求めたのが自局のいまのセッションでなければ、セッションの採用も含めて何もしない。
     */
    if (session_identity_matches(pkt->payload, *slot->session_id, slot->session_ts) == 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_RESULT_OK);
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " REJECT ignored seq=%u (for another requester)",
                   ctx->service.service_id, slot->peer_id, (unsigned)pkt->ack_num);
        return 0;
    }

    if (thread_recv_session_adopt(slot, pkt) == 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_DISCARD_SESSION);
        return 0;
    }

    potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_RESULT_OK);
    potr_internal_accepted_counter_note(slot->accepted_counter, pkt);

    /*
     * 再送要求の反復で、同じ REJECT が複数回届くことがある。
     * 自スロットの next_seq より前または受信ウィンドウ内ですでに受信済みの通番は無視し、不要な切断を防ぐ。
     */
    next_seq = slot->recv_window->next_seq;
    if ((int32_t)(pkt->ack_num - next_seq) < 0 ||
        potr_internal_window_recv_has_packet(slot->recv_window, pkt->ack_num) != 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " REJECT ignored seq=%u (next_seq=%u)",
                   ctx->service.service_id, slot->peer_id, (unsigned)pkt->ack_num, (unsigned)next_seq);
        return 0;
    }

    thread_recv_learn_sender_path(slot, path_idx, sender);

    if (slot->peer != NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " REJECT received seq=%u (packet unrecoverable)",
                   ctx->service.service_id, slot->peer_id, (unsigned)pkt->ack_num);
    }
    else
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "recv[service_id=%" PRId64 "]: REJECT received seq=%u (packet unrecoverable)",
                   ctx->service.service_id, (unsigned)pkt->ack_num);
    }

    return slot_abandon_gap(slot);
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_window_on_nack(thread_recv_slot *slot, const potr_packet *pkt)
{
    potr_context *ctx = slot->ctx;
    nack_response response;
    nack_request request;

    if ((pkt->flags & POTR_FLAG_NACK) == 0 || is_raw_type(ctx->service.type) || nack_is_well_formed(pkt) == 0)
    {
        return;
    }

    memset(&request, 0, sizeof(request));
    request.packet = pkt;
    request.requester.service_id = pkt->service_id;
    request.requester.session_id = pkt->session_id;
    request.requester.session_tv_sec = pkt->session_tv_sec;
    request.requester.session_tv_nsec = pkt->session_tv_nsec;

    if (potr_internal_tx_session_resolve_nack(slot->tx_session, pkt, &request.accepted_counter) != POTR_OK)
    {
        return;
    }

    if (cplat_monotonic_time_now(&request.now) != CPLAT_OK)
    {
        fail_clock(ctx);
        return;
    }

    /* callback_mutex と send_window_mutex を重ねて取得しないよう、相手の状態を先に写す。 */
    read_requester_state(slot, &request);

    /* 送信ウィンドウと再送の記録は、再送する送信スレッドと共有する。 */
    cplat_local_lock_lock(slot->send_window_mutex, cplat_timespan_infinity());
    response = decide_nack_response(slot, &request);
    cplat_local_lock_unlock(slot->send_window_mutex);

    switch (response)
    {
    case NACK_RESPONSE_RESEND:
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " NACK seq=%u -> retransmit", ctx->service.service_id,
                   slot->peer_id, (unsigned)pkt->ack_num);
        potr_internal_send_queue_request_resend(&ctx->send_queue);
        break;
    case NACK_RESPONSE_REJECT_EXCLUDED:
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " NACK seq=%u from excluded receiver=%u -> REJECT",
                   ctx->service.service_id, slot->peer_id, (unsigned)request.reject_seq, (unsigned)pkt->session_id);
        slot_send_reject(slot, &request);
        break;
    case NACK_RESPONSE_REJECT_MISSING:
        /* 送信ウィンドウから外れた通番は再送できないため、REJECT で受信側に再送不能を通知する。 */
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " NACK seq=%u not in window -> REJECT",
                   ctx->service.service_id, slot->peer_id, (unsigned)request.reject_seq);
        slot_send_reject(slot, &request);
        break;
    case NACK_RESPONSE_REJECT_TOO_LARGE:
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " NACK seq=%u payload=%zu exceeds payload limit %u of"
                   " the requester -> REJECT",
                   ctx->service.service_id, slot->peer_id, (unsigned)request.reject_seq, request.payload_size,
                   (unsigned)pkt->max_receive_payload);
        slot_send_reject(slot, &request);
        break;
    case NACK_RESPONSE_CLOCK_FAILURE:
        fail_clock(ctx);
        break;
    case NACK_RESPONSE_NONE:
    default:
        break;
    }
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_window_scan_ping_gap(thread_recv_slot *slot, const potr_packet *pkt, int path_idx)
{
    potr_context *ctx = slot->ctx;
    uint32_t next_seq = slot->recv_window->next_seq;

    /*
     * PING の seq_num は、送信側が次に割り当てる DATA の通番を示す。
     * 受信側の next_seq がそれより前にあれば、その間の DATA が届いていない。
     */
    if (is_raw_type(ctx->service.type))
    {
        /*
         * 通番が next_seq 以前の PING は、待機中の欠番より前に送られ、遅れて届いたものであり、
         * 欠番が埋まったことを示さないため、待機を取り消さない。
         */
        if ((int32_t)(pkt->seq_num - next_seq) > 0)
        {
            raw_note_sent_end(slot, pkt->seq_num, path_idx);

            /* この後に slot を参照する処理がないため、戻り値は明示的に破棄する。 */
            (void)raw_resolve_gaps(slot);
        }

        return;
    }

    /*
     * 再送を行う種別では、PING と問い合わせの seq_num の手前までを、送信済みの番号として扱う。
     * seq_num が受信ウィンドウより先でも、受信ウィンドウに入る範囲の再送を求める。新しい DATA が続かない場合は、
     * PING と問い合わせだけが欠番を知る契機であり、ここで求めないと、再送を待つ期限による切断も始まらない。
     * 通番が next_seq 以前のパケットは、欠番より前に送られ、遅れて届いたものであり、欠番が埋まったことを示さない。
     * この場合も、すでに分かっている欠番の再送を求め直す契機になる。
     */
    note_sent_end(slot, pkt->seq_num);
    request_missing(slot, 1);
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_window_check_reorder_timeout(thread_recv_slot *slot)
{
    if (!is_raw_type(slot->ctx->service.type))
    {
        request_missing(slot, 0);
        return;
    }

    if (slot->recv_gap->pending == 0)
    {
        return;
    }

    /* この後に slot を参照する処理がないため、戻り値は明示的に破棄する。 */
    (void)raw_resolve_gaps(slot);
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_window_check_resend_timeout(thread_recv_slot *slot)
{
    potr_context *ctx = slot->ctx;
    potr_internal_resend_wait *wait = &slot->recv_gap->resend_wait;
    const uint32_t next_seq = slot->recv_window->next_seq;
    const int is_fin_pending = *slot->pending_fin;
    cplat_timespan waited = {0, 0};
    cplat_monotonic_time now;
    int state_changed;

    if (wait->is_waiting == 0)
    {
        return 0;
    }

    if (wait->seq != next_seq && (int32_t)(wait->requested_end - next_seq) <= 0)
    {
        /* 再送を求めた欠番は、すべて埋まった。 */
        wait->is_waiting = 0;
        return 0;
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        fail_clock(ctx);
        return 0;
    }

    if (wait->seq != next_seq)
    {
        /* 先頭の欠番が埋まり、再送を求め済みの欠番が先頭になった。受信は進んでいるため、ここから数え直す。 */
        start_resend_wait(slot, next_seq, now);
        return 0;
    }

    if (is_time_reached(now, wait->deadline) == 0)
    {
        return 0;
    }

    /*
     * 受信スレッドの処理が遅れると、再送はソケットに届いているのに、まだ読んでいないことがある。
     * 期限の時点で届いていた分だけを読み終えるまで待つため、データが届き続けても、判定は先送りされ続けない。
     */
    if (wait->is_expired == 0)
    {
        mark_backlog(ctx, wait);
        wait->is_expired = 1;
    }

    if (is_backlog_read(ctx, wait) == 0)
    {
        return 0;
    }

    /* 期限に達したことを確かめた時刻なので、差を計算できない場合はなく、失敗しても待った時間を 0 と表すだけである。 */
    (void)cplat_monotonic_time_difference(&now, &wait->requested_at, &waited);
    POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
               "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " resend of seq=%u not received in %" PRId64 ".%09" PRId64
               "s, disconnecting",
               ctx->service.service_id, slot->peer_id, (unsigned)next_seq, waited.tv_sec, waited.tv_nsec);

    state_changed = slot_abandon_gap(slot);

    if (is_fin_pending == 0 && ctx->service.auth == POTR_AUTH_CERT && potr_internal_starts_key_establishment(ctx))
    {
        forget_key(ctx);
    }

    return state_changed;
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_window_wait_fin_target(thread_recv_slot *slot, int path_idx)
{
    if (!is_raw_type(slot->ctx->service.type) || *slot->pending_fin == 0)
    {
        return;
    }

    raw_note_sent_end(slot, *slot->fin_target_seq, path_idx);

    /* この後に slot を参照する処理がないため、戻り値は明示的に破棄する。 */
    (void)raw_resolve_gaps(slot);
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_window_release_held(thread_recv_slot *slot)
{
    uint32_t held_seq = 0U;

    if (!is_raw_type(slot->ctx->service.type))
    {
        return;
    }

    while (potr_internal_window_recv_first_held(slot->recv_window, &held_seq) != 0)
    {
        if (held_seq != slot->recv_window->next_seq)
        {
            raw_skip_gap(slot, held_seq);
        }

        raw_deliver_held(slot);
    }

    if (slot->recv_gap->has_sent_end != 0 && (int32_t)(slot->recv_gap->sent_end_seq - slot->recv_window->next_seq) > 0)
    {
        raw_skip_tail(slot);
    }

    potr_internal_recv_gap_clear(slot->recv_gap);
}

static void fill_own_session_hdr(const thread_recv_slot *slot, potr_internal_packet_session_hdr *shdr)
{
    shdr->service_id = slot->ctx->service.service_id;
    shdr->member_id = 0U;
    shdr->session_id = *slot->session_id;
    session_ts_to_hdr(slot->session_ts, &shdr->session_tv_sec, &shdr->session_tv_nsec);
}

/* 1:1 と N:1 で、相手へ PING、REJECT、NACK などの制御パケットを送る。最後の経路で使った送出番号と、送った経路の数を返す。 */
static potr_internal_nack_sent slot_send_packet(thread_recv_slot *slot, const potr_packet *packet)
{
    potr_internal_nack_sent sent = {{0U, 0U}, 0U, 0U};
    potr_context *ctx = slot->ctx;
    potr_internal_tx_session *session = &ctx->tx_session;
    int count = ctx->n_path;
    uint8_t paths = UINT8_MAX;
    int i;

    if (slot->peer != NULL)
    {
        session = &slot->peer->tx_session;
        count = (int)POTR_MAX_PATH;
    }

    if ((cplat_ntoh16(packet->flags) & POTR_FLAG_REJECT) != 0U)
    {
        potr_internal_path_group_result selection;

        if (potr_internal_path_group_select(ctx, slot->peer, &selection) != POTR_OK)
        {
            return sent;
        }

        paths = selection.selected_paths;
    }

    for (i = 0; i < count; i++)
    {
        size_t wire_size = POTR_PACKET_HEADER_SIZE + ctx->global.max_payload;
        int send_result;

        if ((paths & (uint8_t)(1U << i)) == 0U || (slot->peer != NULL && endpoint_is_unset(&slot->dest_addr[i])))
        {
            continue;
        }

        if (potr_internal_packet_seal_for_context(ctx, session, packet, ctx->recv_buf, &wire_size) != POTR_OK)
        {
            break;
        }

        potr_internal_nack_sent_add(&sent, session, ctx->recv_buf);

        /* UDP の送出は届く保証がなく、失われた NACK と REJECT は相手の再要求で回復するため、戻り値は記録にだけ使う。 */
        send_result = potr_internal_udp_sendto(ctx, i, ctx->recv_buf, wire_size, &slot->dest_addr[i], NULL);
        potr_internal_trace_point_send(ctx, i, packet, ctx->recv_buf, wire_size, &slot->dest_addr[i], send_result, 0);
    }

    return sent;
}

/* nack_seq から始まる欠けた番号の再送を、1 つの要求にまとめて求める。k 番目のビットは nack_seq + k の番号を表す。 */
static void slot_send_nack(thread_recv_slot *slot, uint32_t nack_seq, const uint8_t *bitmap)
{
    potr_context *ctx = slot->ctx;
    potr_packet nack_pkt;
    potr_internal_packet_session_hdr shdr = {0};
    const potr_internal_accepted_counter *record = slot->accepted_counter;
    potr_internal_u128 accepted = {0U, 0U};
    uint8_t payload[POTR_NACK_PAYLOAD_SIZE];
    uint8_t wire_buf[POTR_PACKET_HEADER_SIZE + POTR_NACK_PAYLOAD_SIZE + POTR_CRYPTO_TAG_SIZE];
    size_t wire_size;
    int i;

    /* 追跡中のセッションと違う記録の番号は、送信側にとって意味がない。0 は、再送より小さい番号として扱われる。 */
    if (record != NULL && record->known != 0 && record->session_id == *slot->peer_session_id &&
        record->session_tv_sec == slot->peer_session_ts->tv_sec &&
        record->session_tv_nsec == slot->peer_session_ts->tv_nsec)
    {
        accepted = record->highest;
    }

    fill_own_session_hdr(slot, &shdr);

    if (potr_internal_packet_build_nack(&nack_pkt, &shdr, nack_seq, payload,
                                        (uint32_t)(accepted.hi & UINT64_C(0xFFFFFFFF)), accepted.lo, bitmap) != POTR_OK)
    {
        return;
    }

    /* N:1 と POTR_TYPE_UNICAST_BIDIR は、slot->dest_addr に設定済みの送信先へ返送する。 */
    if (slot->peer != NULL || type_uses_mutual_ping(ctx->service.type))
    {
        /* NACK の送出番号は記録しないため、戻り値は明示的に破棄する。 */
        (void)slot_send_packet(slot, &nack_pkt);
        return;
    }

    /*
     * 片方向の通信種別では slot->dest_addr を使わないため、送信元アドレス (src_addr_resolved) へ NACK を返送する。
     * 返送先のポートは設定値の src_port を優先し、0 なら受信時に学習した peer_port を使う。
     * どちらも未確定の経路には返送できないためスキップする。
     */
    for (i = 0; i < ctx->n_path; i++)
    {
        cplat_ipv4_endpoint dest = {0};
        uint16_t port;
        int send_result;

        if (ctx->service.src_port != 0)
        {
            port = cplat_hton16(ctx->service.src_port);
        }
        else
        {
            port = ctx->peer_port[i];
        }

        if (port == 0)
        {
            continue;
        }

        dest.address = ctx->src_addr_resolved[i];
        if (dest.address == 0U)
        {
            dest.address = ctx->peer_address[i];
        }

        dest.port = port;
        wire_size = sizeof(wire_buf);
        if (potr_internal_packet_seal_for_context(ctx, &ctx->tx_session, &nack_pkt, wire_buf, &wire_size) != POTR_OK)
        {
            return;
        }

        /* NACK が届かない場合は、欠番が残る間の求め直しで送り直すため、戻り値は記録にだけ使う。 */
        send_result = potr_internal_udp_sendto(ctx, i, wire_buf, wire_size, &dest, NULL);
        potr_internal_trace_point_send(ctx, i, &nack_pkt, wire_buf, wire_size, &dest, send_result, 0);
    }
}

/*
 * 再送できないことを伝える REJECT を送り、同じ番号の NACK を重複と判定するための送出番号と時刻を記録する。
 * 相手がすでに受け取ったと分かっている番号でなければ、送る前に未達を記録する。受け取り済みの番号は、断っても失われたデータがない。
 * 閉じる処理は受信スレッドが止まった後に記録を読むため、返信を送った後に記録が漏れることはない。
 * NACK を処理するのは受信スレッドだけのため、送った後に記録しても、その間に同じ番号の NACK を判定することはない。
 */
static void slot_send_reject(thread_recv_slot *slot, const nack_request *request)
{
    potr_packet reject_pkt;
    potr_internal_packet_session_hdr shdr = {0};
    uint8_t payload[POTR_REJECT_PAYLOAD_SIZE];
    potr_internal_nack_sent sent;

    if (request->is_known_received == 0)
    {
        potr_internal_mark_undelivered(slot->ctx);
    }

    fill_own_session_hdr(slot, &shdr);

    if (potr_internal_packet_build_reject(&reject_pkt, &shdr, request->reject_seq, payload, &request->requester) !=
        POTR_OK)
    {
        return;
    }

    sent = slot_send_packet(slot, &reject_pkt);

    if (!is_bidirectional_udp_type(slot->ctx->service.type))
    {
        potr_internal_receiver_record_reject(slot->ctx, &request->requester, request->reject_seq, sent, request->now);
        return;
    }

    cplat_local_lock_lock(slot->send_window_mutex, cplat_timespan_infinity());
    potr_internal_response_record_set(slot->reject_record, request->reject_seq, sent, request->now);
    cplat_local_lock_unlock(slot->send_window_mutex);
}

/*
 * RAW で、欠番を飛ばす処理に進んでよいかを返す。進んでよい場合は 1、待つ間は 0 を返す。
 * 初めて見つけた欠番では、待つ期限を決めて 0 を返す。待たない設定では常に 1 を返す。
 */
static int reorder_gap_ready(thread_recv_slot *slot, uint32_t nack_num)
{
    potr_context *ctx = slot->ctx;
    potr_internal_recv_gap *gap = slot->recv_gap;
    cplat_monotonic_time now;
    int order = 0;

    if (cplat_timespan_is_zero(ctx->reorder_wait))
    {
        gap->pending = 0;
        return 1; /* 待機しない設定では、欠番を検出した時点で処理する */
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        fail_clock(ctx);
        return 0;
    }

    /*
     * 欠番の初回検出時、または待機中と異なる欠番に変わった時点では、待機期限を設定して 0 (待機継続) を返す。
     * 期限前に欠番が埋まれば、呼び出し側が待機を解除する。
     */
    if (gap->pending == 0 || gap->nack_num != nack_num)
    {
        gap->pending = 0;

        if (cplat_monotonic_time_add_timespan(&now, &ctx->reorder_wait, &gap->deadline) != CPLAT_OK)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "recv: cannot calculate reorder deadline");
            return 1;
        }

        gap->pending = 1;
        gap->nack_num = nack_num;
        return 0;
    }

    if (cplat_monotonic_time_compare(&now, &gap->deadline, &order) != CPLAT_OK || order < 0)
    {
        return 0;
    }

    gap->pending = 0;

    return 1;
}

/* 時計を読めない場合に、サービスを異常終了させる。 */
static void fail_clock(potr_context *ctx)
{
    cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
}

/*
 * 再送を行う種別で、送信済みと分かった番号の終わりを進める。sent_end_seq の手前までを送信済みとして扱う。
 * 終わりを 1 つだけ持つことで、DATA、PING、問い合わせのどれで気付いた欠番も、同じ規則で求める。
 */
static void note_sent_end(thread_recv_slot *slot, uint32_t sent_end_seq)
{
    potr_internal_recv_gap *gap = slot->recv_gap;
    const uint32_t known_end = (gap->has_sent_end != 0) ? gap->sent_end_seq : slot->recv_window->next_seq;

    if ((int32_t)(sent_end_seq - known_end) > 0)
    {
        gap->has_sent_end = 1;
        gap->sent_end_seq = sent_end_seq;
    }
}

/*
 * 再送を行う種別で、欠けた番号の再送を求める時機を判定し、時機が来ていれば求める。
 * 1 つの相手につき期限を 1 つだけ持ち、欠けている番号のすべてを 1 つの要求にまとめる。
 * 番号ごとに求めると、損失が続いたときに要求が増え、送信側の受信バッファーがあふれるためである。
 * has_arrival は、DATA、PING、問い合わせが届いた契機で呼ぶ場合に 1、期限の判定だけのために呼ぶ場合に 0 とする。
 */
static void request_missing(thread_recv_slot *slot, int has_arrival)
{
    potr_internal_recv_gap *gap = slot->recv_gap;
    cplat_monotonic_time now;

    if (gap->has_sent_end == 0 || (int32_t)(gap->sent_end_seq - slot->recv_window->next_seq) <= 0)
    {
        /* 追い付いた終わりを残すと、通番の一巡で、先の通番と取り違える。 */
        gap->has_sent_end = 0;

        if (gap->request_phase == POTR_INTERNAL_REQUEST_PHASE_WAITING)
        {
            gap->request_phase = POTR_INTERNAL_REQUEST_PHASE_IDLE;
        }

        gap->is_request_filled = 1;
        return;
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        fail_clock(slot->ctx);
        return;
    }

    if (is_resend_wait_over(slot, now) != 0)
    {
        /* 届いていた分を読み終えれば切断するため、求め直さない。 */
        return;
    }

    if (gap->request_phase == POTR_INTERNAL_REQUEST_PHASE_REQUESTED && gap->is_request_filled != 0 &&
        is_time_reached(now, gap->request_at) != 0)
    {
        /* 前に求めた欠番はすべて埋まり、期限も過ぎている。新しい欠番として、待つところから始める。 */
        gap->request_phase = POTR_INTERNAL_REQUEST_PHASE_IDLE;
    }

    gap->is_request_filled = 0;

    if (gap->request_phase == POTR_INTERNAL_REQUEST_PHASE_IDLE)
    {
        const cplat_timespan wait = first_request_wait(slot, now);

        if (!cplat_timespan_is_zero(wait))
        {
            gap->request_phase = POTR_INTERNAL_REQUEST_PHASE_WAITING;
            gap->request_at = add_or_keep(now, wait);
            slot->ctx->may_await_resend = 1;
            return;
        }
    }
    else if (is_time_reached(now, gap->request_at) == 0 ||
             (gap->request_phase == POTR_INTERNAL_REQUEST_PHASE_REQUESTED && has_arrival == 0 &&
              is_time_reached(now, gap->request_retry_at) == 0))
    {
        return;
    }
    else
    {
        /* 期限を過ぎている。欠けている番号の再送を求める。 */
    }

    send_resend_request(slot, now);
}

/* 先頭の欠番の再送を待つ期限を過ぎているかを返す。 */
static int is_resend_wait_over(const thread_recv_slot *slot, cplat_monotonic_time now)
{
    const potr_internal_resend_wait *wait = &slot->recv_gap->resend_wait;

    return wait->is_waiting != 0 && wait->seq == slot->recv_window->next_seq &&
           is_time_reached(now, wait->deadline) != 0;
}

/*
 * 欠番に気付いてから、再送を求めるまでに待つ時間を返す。
 * multicast と broadcast では、複数の受信者が同じ欠番をほぼ同時に見つけやすいため、待つ時間をばらつかせる。
 * 待つ間に、ほかの受信者の求めに応じた再送が届けば、求めずに済む。
 */
static cplat_timespan first_request_wait(const thread_recv_slot *slot, cplat_monotonic_time now)
{
    const potr_context *ctx = slot->ctx;
    cplat_timespan wait = ctx->reorder_wait;
    cplat_timespan spread = {0, 0};
    cplat_timespan total = {0, 0};
    int64_t wait_ns = 0;

    if (!type_uses_shared_destination(ctx->service.type))
    {
        return wait;
    }

    if (cplat_timespan_is_zero(wait))
    {
        spread.tv_nsec =
            (int64_t)potr_internal_spread_value(now, ctx->session_id, FIRST_REQUEST_SPREAD_NANOSECONDS + 1U);
        return spread;
    }

    if (cplat_timespan_to_nanoseconds(&wait, &wait_ns) != CPLAT_OK || wait_ns <= 0 ||
        cplat_timespan_from_nanoseconds(now.tv_nsec % wait_ns, &spread) != CPLAT_OK ||
        cplat_timespan_add(&wait, &spread, &total) != CPLAT_OK)
    {
        /* 足せないほど長い設定では、ばらつきを加えずに待つ。 */
        return wait;
    }

    return total;
}

/* 受信ウィンドウに入る欠けた番号のすべての再送を求め、次に求める時刻を決める。先頭 (next_seq) は必ず欠けている。 */
static void send_resend_request(thread_recv_slot *slot, cplat_monotonic_time now)
{
    potr_context *ctx = slot->ctx;
    const potr_internal_window *window = slot->recv_window;
    const uint32_t first_seq = window->next_seq;
    uint8_t bitmap[POTR_NACK_BITMAP_SIZE] = {0U};
    uint32_t range = slot->recv_gap->sent_end_seq - first_seq;
    uint32_t requested_end = first_seq;
    uint32_t missing_count = 0U;
    uint32_t i;

    /* window_size は POTR_NACK_BITMAP_BITS 以下のため、ビット列に必ず収まる。 */
    if (range > (uint32_t)window->window_size)
    {
        range = (uint32_t)window->window_size;
    }

    for (i = 0U; i < range; i++)
    {
        if (potr_internal_window_recv_has_packet(window, first_seq + i) == 0)
        {
            nack_bitmap_set(bitmap, (size_t)i);
            requested_end = first_seq + i + 1U;
            missing_count++;
        }
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " NACK seq=%u count=%u",
               ctx->service.service_id, slot->peer_id, (unsigned)first_seq, (unsigned)missing_count);

    note_resend_request(slot, requested_end, now);
    schedule_next_request(slot, now);
    slot_send_nack(slot, first_seq, bitmap);
}

/*
 * 再送を求めた後の、次に求められる時刻と、何も届かない場合に求め直す時刻を決める。
 * 次に求められる時刻は、再送が届くまでの間に同じ番号を求め続けないようにする。
 */
static void schedule_next_request(thread_recv_slot *slot, cplat_monotonic_time now)
{
    potr_internal_recv_gap *gap = slot->recv_gap;
    const cplat_timespan retry_interval = potr_internal_response_retry_interval(slot->ctx);
    cplat_timespan interval = {0, 0};

    interval.tv_nsec =
        (int64_t)REQUEST_INTERVAL_MIN_NANOSECONDS +
        (int64_t)potr_internal_spread_value(now, slot->ctx->session_id, REQUEST_INTERVAL_SPREAD_NANOSECONDS + 1U);
    gap->request_phase = POTR_INTERNAL_REQUEST_PHASE_REQUESTED;
    gap->request_at = add_or_keep(now, interval);
    gap->request_retry_at = add_or_keep(now, retry_interval);
    slot->ctx->may_await_resend = 1;

    if (is_time_reached(gap->request_at, gap->request_retry_at) != 0)
    {
        /* 再送を待つ期限が短い設定では、求め直す間隔が「次に求められる時刻」より短くならないようにする。 */
        gap->request_retry_at = gap->request_at;
    }
}

/* base に interval を加えた時刻を返す。時刻として表せない場合は base を返す。 */
static cplat_monotonic_time add_or_keep(cplat_monotonic_time base, cplat_timespan interval)
{
    cplat_monotonic_time at = base;

    if (cplat_monotonic_time_add_timespan(&base, &interval, &at) != CPLAT_OK)
    {
        return base;
    }

    return at;
}

/*
 * 再送を求めたことを記録する。先頭の欠番の再送を初めて求めた時点から、再送を待つ期限を数え始める。
 * 先頭でない欠番は、先頭になった時点から数えるため、求めた範囲だけを記録する。
 */
static void note_resend_request(thread_recv_slot *slot, uint32_t requested_end, cplat_monotonic_time now)
{
    potr_internal_resend_wait *wait = &slot->recv_gap->resend_wait;
    const uint32_t next_seq = slot->recv_window->next_seq;

    if (wait->is_waiting == 0 || wait->seq != next_seq)
    {
        start_resend_wait(slot, next_seq, now);
    }

    if (wait->is_waiting != 0 && (int32_t)(requested_end - wait->requested_end) > 0)
    {
        wait->requested_end = requested_end;
    }
}

/* 先頭の欠番 seq の再送を待ち始める。それまでに再送を求めた範囲は、待っていた場合だけ引き継ぐ。 */
static void start_resend_wait(thread_recv_slot *slot, uint32_t seq, cplat_monotonic_time now)
{
    potr_internal_resend_wait *wait = &slot->recv_gap->resend_wait;
    cplat_timespan timeout = potr_internal_response_timeout(slot->ctx);

    if (wait->is_waiting == 0 || (int32_t)(wait->requested_end - seq) <= 0)
    {
        wait->requested_end = seq + 1U;
    }

    wait->seq = seq;
    wait->requested_at = now;
    wait->is_expired = 0;
    wait->is_waiting = 1;
    slot->ctx->may_await_resend = 1;

    if (cplat_monotonic_time_add_timespan(&now, &timeout, &wait->deadline) != CPLAT_OK)
    {
        /* 時刻として表せないほど長い期限は、来ないものとして扱う。 */
        wait->is_waiting = 0;
    }
}

/* now が target に達しているかを返す。比較に失敗した場合は、達していないものとする。 */
static int is_time_reached(cplat_monotonic_time now, cplat_monotonic_time target)
{
    int order = -1;

    return cplat_monotonic_time_compare(&now, &target, &order) == CPLAT_OK && order >= 0;
}

/* いまソケットに届いているデータグラムを、経路ごとに読み終える位置を記録する。 */
static void mark_backlog(potr_context *ctx, potr_internal_resend_wait *wait)
{
    int i;

    for (i = 0; i < ctx->n_path; i++)
    {
        wait->backlog_end[i] = potr_internal_recv_backlog_mark(ctx, i);
    }
}

/* 期限を過ぎた時点で届いていたデータグラムを、すべての経路で読み終えたかを返す。 */
static int is_backlog_read(const potr_context *ctx, const potr_internal_resend_wait *wait)
{
    int i;

    for (i = 0; i < ctx->n_path; i++)
    {
        if (ctx->recv_backlog_read[i] < wait->backlog_end[i])
        {
            return 0;
        }
    }

    return 1;
}

/*
 * 埋まらない欠番を待つのをやめ、相手との通信を切断する。REJECT を受けた場合と、再送を待つ期限を過ぎた場合に使う。
 * 双方向 UDP の経路受信状態が変化し、割り込み PING を要求する場合は 1、それ以外は 0 を返す。
 */
static int slot_abandon_gap(thread_recv_slot *slot)
{
    potr_context *ctx = slot->ctx;
    int state_changed;

    /* 保留中の FIN は欠番が埋まらなければ目標通番へ到達しないため、直ちに FIN を発火して終了する。 */
    if (*slot->pending_fin != 0)
    {
        thread_recv_fin_fire(slot, *slot->fin_target_seq);
        return 0;
    }

    /*
     * 1 通番ずつのスキップでは大きく遅れた受信側が送信側の保持範囲へ追い付けない。
     * 全経路の切断を通知したうえで受信状態を破棄し、次に届く DATA または PING の通番で受信ウィンドウを再初期化する。
     * last_recv_at は送信側の生存を示すため維持する。
     */
    state_changed =
        thread_recv_set_all_path_ping_states(slot->path_ping_state, POTR_MAX_PATH, POTR_PING_STATE_UNDEFINED);
    memset(slot->remote_path_ping_state, 0, POTR_MAX_PATH);

    if (slot->peer != NULL)
    {
        thread_recv_disconnect_peer_all_paths(ctx, slot->peer);
    }
    else
    {
        thread_recv_disconnect_service_all_paths(ctx);
    }

    potr_internal_window_recv_reset(slot->recv_window, 0U);
    thread_recv_session_discard_fragments(slot);
    potr_internal_recv_gap_clear(slot->recv_gap);
    *slot->peer_session_known = 0;

    return state_changed != 0 && is_bidirectional_udp_type(ctx->service.type);
}

/*
 * 証明書方式で、鍵の確立を始める側が、相手との鍵の確立の状態を消す。同じ周回の potr_internal_certificate_tick() がすぐにやり直す。
 * 始めない側では呼ばない。相手の監視が無効な場合は、相手が鍵の確立をやり直す契機がなく、通信が戻らなくなる。
 */
static void forget_key(potr_context *ctx)
{
    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    potr_internal_certificate_state_dispose(&ctx->certificate);
    cplat_local_lock_unlock(ctx->certificate_mutex);
}

/*
 * 受信ウィンドウの使用率が 80 [%] 以上なら警告する。
 * stretch は base_seq から到着した通番までの幅であり、浮動小数点演算を避けて、
 * 分母と分子をそれぞれ掛けて比較する。
 */
static void warn_window_utilization(const thread_recv_slot *slot, uint32_t seq_num)
{
    uint32_t stretch = (uint32_t)(seq_num - slot->recv_window->base_seq) + 1U;

    if (stretch * NACK_STRETCH_WARN_DEN >= (uint32_t)slot->recv_window->window_size * NACK_STRETCH_WARN_NUM)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " recv_window utilization high (%u/%u >= 80%%)"
                   " seq=%u base_seq=%u",
                   slot->ctx->service.service_id, slot->peer_id, (unsigned)stretch,
                   (unsigned)slot->recv_window->window_size, (unsigned)seq_num, (unsigned)slot->recv_window->base_seq);
    }
}

/*
 * RAW の DATA を受け付け、渡せるデータを順に渡す。
 * 再送しないため、欠番は待つ時間だけ待ち、届かなければその欠番だけを飛ばす。
 */
static void raw_accept_outer(thread_recv_slot *slot, const potr_packet *pkt, int path_idx)
{
    /*
     * 受信ウィンドウより前の通番は、別の経路から届いた複製か、飛ばした後に遅れて届いたパケットとして捨てる。
     * 基点を戻すと、渡し終えた DATA を再び通知するためである。
     * 送信者の再起動と受信者の途中加入では、セッションの採用時に基点を合わせ直すため、ここでは捨てない。
     */
    if ((int32_t)(pkt->seq_num - slot->recv_window->base_seq) < 0)
    {
        /* 捨てるだけで後続の処理がないため、戻り値は明示的に破棄する。 */
        (void)update_data_path_health(slot, pkt, path_idx);
        return;
    }

    if (raw_make_room(slot, pkt->seq_num) == 0)
    {
        return;
    }

    if (potr_internal_window_recv_push(slot->recv_window, pkt) != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "recv[service_id=%" PRId64 "]: RAW push failed seq=%u (bug)",
                   slot->ctx->service.service_id, (unsigned)pkt->seq_num);
        return;
    }

    potr_internal_window_recv_mark_path(slot->recv_window, pkt->seq_num, path_idx);
    warn_window_utilization(slot, pkt->seq_num);

    /* RAW はすべて有効な DATA の受信を経路の生存として扱う種別のため、戻り値は明示的に破棄する。 */
    (void)update_data_path_health(slot, pkt, path_idx);

    /* この後に slot を参照する処理がないため、戻り値は明示的に破棄する。 */
    (void)raw_resolve_gaps(slot);
}

/*
 * RAW で、seq_num が受信ウィンドウに入るまで、待つ期限によらず、古い欠番から順に飛ばす。
 * 保留中の FIN の発火で peer を終えた場合は 0、それ以外は 1 を返す。
 */
static int raw_make_room(thread_recv_slot *slot, uint32_t seq_num)
{
    potr_internal_window *window = slot->recv_window;

    while ((uint32_t)(seq_num - window->next_seq) >= (uint32_t)window->window_size)
    {
        uint32_t limit_seq = seq_num - (uint32_t)window->window_size + 1U;
        uint32_t held_seq = 0U;

        if (potr_internal_window_recv_first_held(window, &held_seq) != 0 && (int32_t)(held_seq - limit_seq) <= 0)
        {
            raw_skip_gap(slot, held_seq);
            raw_deliver_held(slot);

            if (slot_finish_reached_fin(slot) == 0)
            {
                return 0;
            }
        }
        else
        {
            raw_skip_gap(slot, limit_seq);

            /* 続く通番も同じ欠落であるため、待つ期限を延ばさない。延ばすと、受信が続く間、期限が来なくなる。 */
            slot->recv_gap->nack_num = limit_seq;
        }
    }

    return 1;
}

/*
 * RAW で、渡せるデータを順に渡し、待つ期限を過ぎた欠番を飛ばす。残った欠番には、待つ期限を設定する。
 * 欠番は、先の通番の DATA が届いているか、PING または保留中の FIN が示した送信済みの終わりが先にある場合に見つかる。
 * 保留中の FIN の発火で peer を終えた場合は 0、それ以外は 1 を返す。
 */
static int raw_resolve_gaps(thread_recv_slot *slot)
{
    potr_internal_recv_gap *gap = slot->recv_gap;

    for (;;)
    {
        uint32_t next_seq;
        uint32_t held_seq = 0U;

        raw_deliver_held(slot);

        if (slot_finish_reached_fin(slot) == 0)
        {
            return 0;
        }

        next_seq = slot->recv_window->next_seq;

        if (gap->has_sent_end != 0 && (int32_t)(gap->sent_end_seq - next_seq) <= 0)
        {
            /* 追い付いた終わりを残すと、通番の一巡で、先の通番と取り違える。 */
            gap->has_sent_end = 0;
        }

        if (potr_internal_window_recv_first_held(slot->recv_window, &held_seq) != 0)
        {
            if (reorder_gap_ready(slot, next_seq) == 0)
            {
                return 1;
            }

            raw_skip_gap(slot, held_seq);
        }
        else if (gap->has_sent_end != 0)
        {
            if (reorder_gap_ready(slot, next_seq) == 0)
            {
                return 1;
            }

            raw_skip_tail(slot);
        }
        else if (*slot->pending_fin != 0)
        {
            int has_peer = (slot->peer != NULL); /* 発火で peer の後始末が終わるため先に判定を控える */

            /* 目標が基点より前にある (基点が仮の値の場合など)。待つデータがないため、FIN を終える。 */
            thread_recv_fin_fire(slot, *slot->fin_target_seq);

            return has_peer == 0;
        }
        else
        {
            gap->pending = 0;
            return 1;
        }
    }
}

/* RAW で、先頭から続く受信済みのデータを渡す。飛ばした欠番を通知していなければ、渡す直前に切断と接続を通知する。 */
static void raw_deliver_held(thread_recv_slot *slot)
{
    if (potr_internal_window_recv_has_packet(slot->recv_window, slot->recv_window->next_seq) == 0)
    {
        return;
    }

    if (slot->recv_gap->notice == POTR_INTERNAL_GAP_NOTICE_PENDING)
    {
        /* 取り出すと経路の印を失うため、渡す前に求める。 */
        raw_notify_loss(slot, potr_internal_window_recv_run_paths(slot->recv_window));
    }

    slot_deliver_run(slot);
    slot->recv_gap->notice = POTR_INTERNAL_GAP_NOTICE_NONE;
    slot->recv_gap->pending = 0;
}

/* RAW で、送信済みの終わりまでの末尾の欠落を飛ばす。続けて渡すデータがないため、その場で切断と接続を通知する。 */
static void raw_skip_tail(thread_recv_slot *slot)
{
    raw_skip_gap(slot, slot->recv_gap->sent_end_seq);

    if (slot->recv_gap->notice == POTR_INTERNAL_GAP_NOTICE_PENDING)
    {
        raw_notify_loss(slot, slot->recv_gap->sent_end_paths);
    }
}

/*
 * RAW で、届かない欠番を飛ばして基点を進める。欠番の前後の断片が混ざらないよう、結合中の断片を破棄する。
 * 接続を通知する前の相手 (新しいセッションから FIN だけが届いた場合) では、受信ウィンドウの基点が仮の値で、
 * 失ったデータの位置が決まらないため、欠落として記録も通知もしない。
 */
static void raw_skip_gap(thread_recv_slot *slot, uint32_t resume_seq)
{
    int is_connected = (cplat_atomic_load_i32(slot->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0);

    if (is_connected)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " RAW gap skipped seq=%u..%u",
                   slot->ctx->service.service_id, slot->peer_id, (unsigned)slot->recv_window->next_seq,
                   (unsigned)(resume_seq - 1U));
    }

    potr_internal_window_recv_skip(slot->recv_window, resume_seq);
    thread_recv_session_discard_fragments(slot);

    /* 通知済みの欠番に続く欠番は、同じ場所の欠落であるため、再び通知しない。 */
    if (is_connected && slot->recv_gap->notice == POTR_INTERNAL_GAP_NOTICE_NONE)
    {
        slot->recv_gap->notice = POTR_INTERNAL_GAP_NOTICE_PENDING;
    }
}

/*
 * RAW で飛ばした欠番の位置を、全経路の切断と、続くデータを受け取った経路の接続で通知する。
 * arrival_paths は、続くデータ、または欠番を示した PING か FIN を受け取った経路の印である。
 * 待つ間に監視の期限が切れた経路は、最終受信時刻と宛先を消去済みで、接続に戻すと切断を判定できなくなるため除く。
 * 残る経路がない場合は、最終受信時刻がある経路を接続する。
 */
static void raw_notify_loss(thread_recv_slot *slot, uint8_t arrival_paths)
{
    uint8_t alive_paths = 0U;
    uint8_t connected_paths;
    int k;

    /* 結果は失敗ではなく経路の状態が変わったかを表し、RAW では割り込みの PING を送らないため、戻り値は明示的に破棄する。 */
    (void)thread_recv_set_all_path_ping_states(slot->path_ping_state, POTR_MAX_PATH, POTR_PING_STATE_UNDEFINED);
    memset(slot->remote_path_ping_state, 0, POTR_MAX_PATH);

    if (slot->peer != NULL)
    {
        thread_recv_disconnect_peer_all_paths(slot->ctx, slot->peer);
    }
    else
    {
        thread_recv_disconnect_service_all_paths(slot->ctx);
    }

    for (k = 0; k < (int)POTR_MAX_PATH; k++)
    {
        if (potr_internal_optional_monotonic_time_is_set(&slot->path_last_recv_at[k]))
        {
            alive_paths |= (uint8_t)(1U << k);
        }
    }

    connected_paths = arrival_paths & alive_paths;
    if (connected_paths == 0U)
    {
        connected_paths = alive_paths;
    }

    for (k = 0; k < (int)POTR_MAX_PATH; k++)
    {
        if ((connected_paths & (uint8_t)(1U << k)) != 0U)
        {
            /* 直後の thread_recv_sync_path_state() が変化の有無によらず状態を反映するため、戻り値は明示的に破棄する。 */
            (void)thread_recv_set_path_ping_state(&slot->path_ping_state[k], POTR_PING_STATE_NORMAL);
        }
    }

    thread_recv_sync_path_state(slot);
    slot->recv_gap->notice = POTR_INTERNAL_GAP_NOTICE_NOTIFIED;
}

/*
 * RAW で、PING または FIN が示した送信済みの終わりを記録する。
 * 同じ終わりを示すパケットが別の経路から届いた場合は、経路の印を足す。
 */
static void raw_note_sent_end(thread_recv_slot *slot, uint32_t sent_end_seq, int path_idx)
{
    potr_internal_recv_gap *gap = slot->recv_gap;
    uint8_t path_bit = (uint8_t)(1U << path_idx);

    if (gap->has_sent_end == 0 || (int32_t)(sent_end_seq - gap->sent_end_seq) > 0)
    {
        gap->has_sent_end = 1;
        gap->sent_end_seq = sent_end_seq;
        gap->sent_end_paths = path_bit;
    }
    else if (sent_end_seq == gap->sent_end_seq)
    {
        gap->sent_end_paths |= path_bit;
    }
}

/*
 * 通知キューの容量を超える DATA を破棄した相手との通信を切断する。
 * 全経路の切断を通知したうえで受信状態を破棄する。登録済みの DATA は通知キューに残り、切断の通知より先に渡る。
 * 占有量が解除のしきい値を下回るまでは、thread_recv_dispatch_packet() がこの相手の DATA と PING を破棄し、
 * 新しい通信として採用しない。切断と接続の通知が繰り返されることを避けるためである。
 * last_recv_at は送信側の生存を示すため維持する。
 */
static int slot_flow_overflow_disconnect(thread_recv_slot *slot)
{
    potr_context *ctx = slot->ctx;
    int state_changed =
        thread_recv_set_all_path_ping_states(slot->path_ping_state, POTR_MAX_PATH, POTR_PING_STATE_UNDEFINED);

    memset(slot->remote_path_ping_state, 0, POTR_MAX_PATH);

    if (slot->peer != NULL)
    {
        thread_recv_disconnect_peer_all_paths(ctx, slot->peer);
    }
    else
    {
        thread_recv_disconnect_service_all_paths(ctx);
    }

    potr_internal_window_recv_reset(slot->recv_window, 0U);
    *slot->pending_fin = 0;
    *slot->fin_target_seq = 0U;
    thread_recv_session_discard_fragments(slot);
    potr_internal_recv_gap_clear(slot->recv_gap);
    *slot->peer_session_known = 0;
    slot->flow_overflow = 0;

    return state_changed;
}

/*
 * 有効な DATA の受信を経路の生存として扱う通信種別で、受信した経路の状態を更新する。
 * 片方向の通信種別と RAW の GROUP が対象である。双方向 UDP は PING の応答で経路を判定するため、対象としない。
 * 更新した場合は 1、対象でない場合は 0 を返す。
 */
static int update_data_path_health(thread_recv_slot *slot, const potr_packet *pkt, int path_idx)
{
    potr_context *ctx = slot->ctx;

    if ((pkt->flags & POTR_FLAG_DATA) == 0)
    {
        return 0;
    }

    if (slot->peer != NULL)
    {
        if (!is_group_type(ctx->service.type) || !is_raw_type(ctx->service.type))
        {
            return 0;
        }
    }
    else if (type_uses_mutual_ping(ctx->service.type))
    {
        return 0;
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv[service_id=%" PRId64 "]: DATA seq=%u updates health on path=%d",
               ctx->service.service_id, (unsigned)pkt->seq_num, path_idx);

    /*
     * 結果は受信状態が変化したかどうかであり、直後の thread_recv_sync_path_state が変化の有無によらず状態を
     * 反映するため、戻り値は明示的に破棄する。
     */
    (void)thread_recv_update_path_health(slot, path_idx);
    thread_recv_sync_path_state(slot);

    return 1;
}

/*
 * 整列済みのデータを配信し、保留中の FIN の目標通番に達していれば FIN を発火する。
 * pending FIN の発火で peer を終えた場合は 0、それ以外は 1 を返す。状態変化は別に出力する。
 */
static int slot_drain_recv_window(thread_recv_slot *slot, int *state_changed)
{
    *state_changed = 0;
    slot_deliver_run(slot);

    if (slot->flow_overflow != 0)
    {
        /* 通知キューの容量を超えた場合は、残りの受信済みパケットを配信せずに切断する。 */
        *state_changed = slot_flow_overflow_disconnect(slot);
        return 1;
    }

    return slot_finish_reached_fin(slot);
}

/*
 * 先頭から通番が連続する受信済みパケットを順に取り出して配信する。
 * 未着の通番に達するか、通知キューの容量を超えた時点 (slot->flow_overflow が 1) で停止する。
 */
static void slot_deliver_run(thread_recv_slot *slot)
{
    potr_context *ctx = slot->ctx;
    potr_packet pop_pkt;

    while (potr_internal_window_recv_pop(slot->recv_window, &pop_pkt) == POTR_OK)
    {
        const char *pkt_type_str;

        if ((pop_pkt.flags & POTR_FLAG_PING) != 0)
        {
            pkt_type_str = "PING";
        }
        else
        {
            pkt_type_str = "DATA";
        }

        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv[service_id=%" PRId64 "]: pop seq=%u %s", ctx->service.service_id,
                   (unsigned)pop_pkt.seq_num, pkt_type_str);

        /* PING は受信ウィンドウの通番を進めるだけで、利用者へ配信するペイロードを持たない。 */
        if ((pop_pkt.flags & POTR_FLAG_PING) != 0)
        {
            continue;
        }

        /* 1 つの外側パケットに格納された複数のペイロード エレメントを順に配信する。 */
        {
            size_t offset = 0;
            potr_packet elem;
            int unpack_result;

            slot->packet_expanded_size = 0U;
            slot->packet_has_fragment = 0;
            slot->packet_seq = pop_pkt.seq_num;
            unpack_result = potr_internal_packet_unpack_next(&pop_pkt, &offset, &elem);

            while (unpack_result == POTR_OK)
            {
                thread_recv_slot_deliver_payload_elem(slot, &elem);
                unpack_result = potr_internal_packet_unpack_next(&pop_pkt, &offset, &elem);
            }

            if (unpack_result != POTR_ERR_EOF && slot->flow_overflow == 0)
            {
                /* 残りのエレメントを読めない。結合中の断片に、後の続きをつなぐと欠けたメッセージになるため、合わせて捨てる。 */
                thread_recv_session_discard_fragments(slot);
                thread_recv_session_note_lost_data(slot, pop_pkt.seq_num, "malformed");
            }
        }

        if (slot->flow_overflow != 0)
        {
            break;
        }

        /* 通知キューへ入れ終えた後に進める。相手は、この番号の手前までが届いたものとして扱う。 */
        thread_recv_session_advance_receive(slot, pop_pkt.seq_num + 1U);

        /*
         * 順序どおりに受信した DATA パケットを 1 個処理するたびに、送出上限の更新と、
         * 送出上限まで送り終えた相手への通知を判定する。フラグメントの途中のパケットも対象とする。
         */
        potr_internal_flow_control_on_received(ctx, slot->peer_id, *slot->peer_session_id, slot->peer_session_ts,
                                               pop_pkt.seq_num + 1U, 1, slot->packet_expanded_size);
    }
}

/*
 * 保留中の FIN の目標通番までのデータをすべて配信し終えていれば、FIN を発火する。
 * 発火で peer を終えた場合は 0、それ以外は 1 を返す。
 */
static int slot_finish_reached_fin(thread_recv_slot *slot)
{
    uint32_t fin_target_seq = 0U;
    int has_peer = (slot->peer != NULL); /* 発火で peer の後始末が終わるため先に判定を控える */

    if (thread_recv_fin_pending_reached(slot, &fin_target_seq) == 0)
    {
        return 1;
    }

    thread_recv_fin_fire(slot, fin_target_seq);

    return has_peer == 0;
}

/* 再送を求めた相手の、除外の有無、確かめた番号、断った記録を写す。断った記録は、双方向では判定の時点で読む。 */
static void read_requester_state(thread_recv_slot *slot, nack_request *request)
{
    potr_context *ctx = slot->ctx;
    potr_internal_delivery *delivery = &request->state.delivery;
    uint64_t send_limit;

    if (!is_bidirectional_udp_type(ctx->service.type))
    {
        /* 受信報告もフロー制御も届いていない受信者では、状態が 0 のままになる。確かめた番号がないものとして扱う。 */
        (void)potr_internal_receiver_requester_state(ctx, &request->requester, &request->state);
        return;
    }

    if (slot->peer != NULL)
    {
        *delivery = slot->peer->delivery;
        send_limit = slot->peer->flow_send_limit;
    }
    else
    {
        cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
        *delivery = ctx->delivery;
        cplat_local_lock_unlock(ctx->callback_mutex);
        send_limit = cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    }

    /*
     * 相手が DATA に範囲を載せて送る間は、受け取った番号の通知が届かないため、範囲の終わりからも求める。
     * DATA を受けるたびに求めると、send_window_mutex を送信スレッドと奪い合うため、再送を求められた時点だけにする。
     */
    if ((send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK) == POTR_FLOW_SEND_LIMIT_HELD)
    {
        uint32_t next_seq;

        cplat_local_lock_lock(slot->send_window_mutex, cplat_timespan_infinity());
        next_seq = slot->send_window->next_seq;
        cplat_local_lock_unlock(slot->send_window_mutex);

        potr_internal_delivery_accept_limit(delivery, (uint32_t)(send_limit & UINT32_MAX),
                                            (uint32_t)ctx->global.window_size, next_seq);
    }
}

/*
 * NACK への応え方を決める。求められた番号を小さい順に調べ、断る番号が 1 つでもあれば、その最初の番号だけを断る。
 * 断られた相手は受け取り直すため、ほかの番号を再送しても使われないためである。
 * 断る番号がなければ、重複でない番号に、送信スレッドへ渡す印を付ける。
 * 再送と REJECT の送出番号と時刻は、送った後に、それぞれ送信スレッドと slot_send_reject() が記録する。
 * 呼び出し元は send_window_mutex を保持する。
 */
static nack_response decide_nack_response(thread_recv_slot *slot, nack_request *request)
{
    const uint8_t *bitmap = request->packet->payload + POTR_NACK_OFF_BITMAP;
    const uint32_t first_seq = request->packet->ack_num;
    nack_response response = NACK_RESPONSE_NONE;
    uint32_t i;

    for (i = 0U; i < POTR_NACK_BITMAP_BITS; i++)
    {
        const uint32_t seq_num = first_seq + i;

        if (nack_bitmap_test(bitmap, (size_t)i) == 0 || (int32_t)(seq_num - slot->send_window->next_seq) >= 0)
        {
            continue;
        }

        response = judge_refusal(slot, request, seq_num);

        if (response != NACK_RESPONSE_NONE)
        {
            const potr_internal_response_record *record = &request->state.reject_record;
            int is_due = 1;

            if (is_bidirectional_udp_type(slot->ctx->service.type))
            {
                record = slot->reject_record;
            }

            /* 同じ番号を断ったばかりなら、返信が相手へ届くのを待つ。 */
            if (record->is_set != 0U && record->seq_num == seq_num && is_response_due(record, request, &is_due) == 0)
            {
                return NACK_RESPONSE_CLOCK_FAILURE;
            }

            request->reject_seq = seq_num;

            return (is_due != 0) ? response : NACK_RESPONSE_NONE;
        }
    }

    for (i = 0U; i < POTR_NACK_BITMAP_BITS; i++)
    {
        const uint32_t seq_num = first_seq + i;
        const potr_internal_response_record *record;
        int is_due = 1;

        if (nack_bitmap_test(bitmap, (size_t)i) == 0 || (int32_t)(seq_num - slot->send_window->next_seq) >= 0 ||
            potr_internal_window_send_is_resend_marked(slot->send_window, seq_num) != 0)
        {
            continue;
        }

        record = potr_internal_window_send_resend_record(slot->send_window, seq_num);

        if (record != NULL && is_response_due(record, request, &is_due) == 0)
        {
            return NACK_RESPONSE_CLOCK_FAILURE;
        }

        if (is_due != 0)
        {
            /* 同じロックの下で、送信ウィンドウにあることを確かめた通番のため、失敗しない。戻り値は明示的に破棄する。 */
            (void)potr_internal_window_send_mark_resend(slot->send_window, seq_num, &request->requester);
            response = NACK_RESPONSE_RESEND;
        }
    }

    return response;
}

/*
 * 送信済みの番号 seq_num の再送を断るかを調べる。断らない場合は NACK_RESPONSE_NONE を返す。
 * 待つのをやめた受信者には、控えが残っていても断る。範囲を守らずに送っている相手であり、再送しても控えの消えた番号が
 * 続くためである。断ることで、受信者は、いまの位置から受け取り直せる。再送は受信者の全員へ届くため、遅れた受信者のための再送で、
 * ほかの受信者の負荷を増やさないためでもある。
 * 相手がすでに受け取ったと分かっている番号の要求も、無視せずに同じ判定をする。受信の状態を作り直した相手が、遅れて届いた古い
 * DATA から受け取り直している場合があり、無視すると、再送を待つ期限まで受信が止まるためである。
 * 呼び出し元は send_window_mutex を保持する。
 */
static nack_response judge_refusal(const thread_recv_slot *slot, nack_request *request, uint32_t seq_num)
{
    const uint16_t receive_limit = request->packet->max_receive_payload;
    const potr_internal_delivery *delivery = &request->state.delivery;
    nack_response response = NACK_RESPONSE_NONE;
    potr_packet packet;

    if (request->state.is_excluded != 0)
    {
        response = NACK_RESPONSE_REJECT_EXCLUDED;
    }
    else if (potr_internal_window_send_get(slot->send_window, seq_num, &packet) != POTR_OK)
    {
        response = NACK_RESPONSE_REJECT_MISSING;
    }
    else
    {
        request->payload_size = (size_t)cplat_ntoh16(packet.payload_size);

        /*
         * 要求した受信者が NACK で知らせた「自局の上限」を超える DATA は、再送しても届かない。
         * NACK と再送を繰り返して受信が止まり続けないよう、REJECT を返す。
         * 控えを分けて送り直すことはできない。通番は外側パケットごとに付いており、1 つの通番を複数のパケットにできないためである。
         */
        if (receive_limit >= POTR_INTERNAL_PAYLOAD_MIN &&
            request->payload_size > potr_internal_plaintext_limit(slot->ctx, receive_limit))
        {
            response = NACK_RESPONSE_REJECT_TOO_LARGE;
        }
    }

    if (response != NACK_RESPONSE_NONE)
    {
        /* multicast と broadcast では、受信者が番号を知らせるまで、どこから数えるかが決まらない。 */
        const int has_confirmed_seq =
            delivery->is_notified != 0 || !type_uses_shared_destination(slot->ctx->service.type);

        /* 遅れて届いた要求や重複した要求では、相手がすでに受け取った番号を求められることがある。 */
        request->is_known_received = has_confirmed_seq && potr_internal_delivery_has_received(delivery, seq_num) != 0;
    }

    return response;
}

/*
 * 同じ番号へ再び応えてよいかを調べる。次の順に調べ、最初に当てはまった条件で決める。
 *  1. 前の再送または REJECT が失われたと、送出番号から分かる場合は、応える。
 *  2. 前の再送または REJECT から 200 ms を過ぎた場合は、応える。後に続くパケットがなく、番号で分からない場合に備える。
 *  3. それ以外は、重複として無視する。
 * multicast と broadcast では複数の受信者から同じ番号の NACK が届き、同じ受信者も再送が届く前に NACK を繰り返すことがある。
 * 調べられた場合は 1、経過時間を求められない場合は 0 を返す。
 */
static int is_response_due(const potr_internal_response_record *record, const nack_request *request, int *is_due_out)
{
    const cplat_timespan dedup_interval = {0, POTR_NACK_DEDUP_NANOSECONDS};
    const potr_internal_nack_sent sent = {record->counter, record->path_count, 0U};
    cplat_timespan elapsed = {0, 0};
    int order = 0;

    if (is_resend_lost(&sent, request->accepted_counter) != 0)
    {
        *is_due_out = 1;
        return 1;
    }

    if (cplat_monotonic_time_difference(&request->now, &record->sent_at, &elapsed) != CPLAT_OK ||
        cplat_timespan_compare(&elapsed, &dedup_interval, &order) != CPLAT_OK)
    {
        return 0;
    }

    *is_due_out = order >= 0;

    return 1;
}

/*
 * 要求した側が受け入れた最大の送出番号から、再送または REJECT が失われたと分かる場合は 1、それ以外は 0 を返す。
 * 送出番号は送信側がパケットを出した順に増えるため、再送より後のパケットが届いたのに、同じ通番を再び求めている場合は、
 * 再送が失われたか、追い越されたかのどちらかである。追い越しと取り違えないよう、しきい値の分だけ後の番号を待つ。
 * しきい値に経路の数を掛けるのは、送信側が 1 つのパケットを経路ごとに別の番号で送るためである。掛けないと、経路の数が多い
 * ほど、再送の直後の 1 個か 2 個のパケットだけで失われたと判定する。
 */
static int is_resend_lost(const potr_internal_nack_sent *sent, potr_internal_u128 accepted_counter)
{
    const potr_internal_u128 threshold = {0U, (uint64_t)NACK_LOST_RESEND_PACKET_THRESHOLD * sent->path_count};

    if (sent->path_count == 0U || potr_internal_u128_compare(accepted_counter, sent->counter) < 0)
    {
        return 0;
    }

    return potr_internal_u128_compare(potr_internal_u128_sub(accepted_counter, sent->counter), threshold) >= 0;
}
