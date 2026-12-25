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

/** NACK 重複抑制の時間窓 [ms]。この時間内の同一 ack_num の NACK は破棄する。 */
#define POTR_NACK_DEDUP_NANOSECONDS INT64_C(200000000)

static_assert(POTR_NACK_DEDUP_NANOSECONDS > 0, "porter: NACK dedup interval must be positive");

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

/** NACK への応え方です。 */
typedef enum nack_response
{
    NACK_RESPONSE_IGNORE,           /**< 重複のため、何もしない。 */
    NACK_RESPONSE_RESEND,           /**< 送信スレッドへ再送を渡した。 */
    NACK_RESPONSE_REJECT_MISSING,   /**< 送信ウィンドウにないため、REJECT を返す。 */
    NACK_RESPONSE_REJECT_TOO_LARGE, /**< 要求した受信者が受け取れない大きさのため、REJECT を返す。 */
    NACK_RESPONSE_CLOCK_FAILURE     /**< 経過時間を求められない。 */
} nack_response;

static void fill_own_session_hdr(const thread_recv_slot *slot, potr_internal_packet_session_hdr *shdr);
static void slot_send_packet(thread_recv_slot *slot, const potr_packet *packet);
static void slot_send_nack(thread_recv_slot *slot, uint32_t nack_seq);
static void slot_send_reject(thread_recv_slot *slot, uint32_t seq_num);
static int reorder_gap_ready(thread_recv_slot *slot, uint32_t nack_num);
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
static nack_response decide_nack_response(thread_recv_slot *slot, const potr_packet *nack, cplat_monotonic_time now,
                                          size_t *payload_size_out);
static nack_response check_nack_dedup(const thread_recv_slot *slot, uint32_t ack_num, cplat_monotonic_time now);

/* Doxygen コメントは、宣言に記載 */

int thread_recv_window_accept_outer(thread_recv_slot *slot, const potr_packet *pkt, int path_idx)
{
    potr_context *ctx = slot->ctx;
    uint32_t nack_num;
    int push_ret;
    int state_changed = 0;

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
         * パケットを捨てたままにせず next_seq の NACK を送り、送信側に再送または REJECT 判定を促す。
         */
        if (push_ret == POTR_ERR_OUT_OF_WINDOW &&
            (int32_t)(pkt->seq_num - slot->recv_window->base_seq) >= (int32_t)slot->recv_window->window_size)
        {
            uint32_t next_seq = slot->recv_window->next_seq;

            if (reorder_gap_ready(slot, next_seq) != 0)
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                           "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " NACK seq=%u (out of window)",
                           ctx->service.service_id, slot->peer_id, (unsigned)next_seq);
                slot_send_nack(slot, next_seq);
            }
        }

        return 0;
    }

    warn_window_utilization(slot, pkt->seq_num);

    /* 欠番の有無を判定し、欠番が解消していれば待機を解除する。待機期限を超えた欠番は再送を要求する。 */
    if (potr_internal_window_recv_needs_nack(slot->recv_window, &nack_num) == 0)
    {
        slot->recv_gap->pending = 0;
    }
    else if (reorder_gap_ready(slot, nack_num) != 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " NACK seq=%u",
                   ctx->service.service_id, slot->peer_id, (unsigned)nack_num);
        slot_send_nack(slot, nack_num);
    }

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
        int drain_state_changed = 0;

        if (slot_drain_recv_window(slot, &drain_state_changed) == 0)
        {
            return 0;
        }

        state_changed |= drain_state_changed;
    }

    if (state_changed != 0)
    {
        if (is_bidirectional_udp_type(ctx->service.type))
        {
            return 1;
        }

        return 0;
    }

    /*
     * 配信によって base_seq が進むと、後続の欠番が新たな先頭になることがある。
     * 次のパケット受信を待たずに再判定し、後続の欠番に対する NACK 送信を遅らせない。
     */
    if (potr_internal_window_recv_needs_nack(slot->recv_window, &nack_num) == 0)
    {
        slot->recv_gap->pending = 0;
    }
    else if (reorder_gap_ready(slot, nack_num) != 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " NACK seq=%u (post-drain)",
                   ctx->service.service_id, slot->peer_id, (unsigned)nack_num);
        slot_send_nack(slot, nack_num);
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_window_on_reject(thread_recv_slot *slot, const potr_packet *pkt, int path_idx,
                                 const cplat_ipv4_endpoint *sender, const uint8_t *wire, size_t wire_size)
{
    potr_context *ctx = slot->ctx;
    uint32_t next_seq;

    /* RAW は NACK を送らないため、REJECT を受け取らない。 */
    if (is_raw_type(ctx->service.type))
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

    if (thread_recv_session_adopt(slot, pkt) == 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_DISCARD_SESSION);
        return 0;
    }

    potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_RESULT_OK);

    /*
     * 一対多では他の受信者向けの REJECT も届き、再送要求の反復で同じ REJECT が複数回届くこともある。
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
     * 戻り値は双方向 UDP で割り込み PING を要求するかどうかを表す。
     */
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
    *slot->frag_buf_size = 0U;
    *slot->frag_packet_count = 0U;
    *slot->frag_compressed = 0;
    potr_internal_recv_gap_clear(slot->recv_gap);
    *slot->peer_session_known = 0;

    if (state_changed != 0 && is_bidirectional_udp_type(ctx->service.type))
    {
        return 1;
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_window_on_nack(thread_recv_slot *slot, const potr_packet *pkt)
{
    potr_context *ctx = slot->ctx;
    nack_response response = NACK_RESPONSE_CLOCK_FAILURE;
    cplat_monotonic_time now = {0, 0};
    size_t payload_size = 0U;

    if ((pkt->flags & POTR_FLAG_NACK) == 0)
    {
        return;
    }

    if (is_raw_type(slot->ctx->service.type))
    {
        return;
    }

    if (cplat_monotonic_time_now(&now) == CPLAT_OK)
    {
        /* 送信ウィンドウと重複の判定の記録は、再送する送信スレッドと共有する。 */
        cplat_local_lock_lock(slot->send_window_mutex, cplat_timespan_infinity());
        response = decide_nack_response(slot, pkt, now, &payload_size);
        cplat_local_lock_unlock(slot->send_window_mutex);
    }

    switch (response)
    {
    case NACK_RESPONSE_RESEND:
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " NACK seq=%u -> retransmit", ctx->service.service_id,
                   slot->peer_id, (unsigned)pkt->ack_num);
        potr_internal_send_queue_request_resend(&ctx->send_queue);
        break;
    case NACK_RESPONSE_REJECT_MISSING:
        /* 送信ウィンドウから外れた通番は再送できないため、REJECT で受信側に再送不能を通知する。 */
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " NACK seq=%u not in window -> REJECT",
                   ctx->service.service_id, slot->peer_id, (unsigned)pkt->ack_num);
        slot_send_reject(slot, pkt->ack_num);
        break;
    case NACK_RESPONSE_REJECT_TOO_LARGE:
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " NACK seq=%u payload=%zu exceeds payload limit %u of"
                   " the requester -> REJECT",
                   ctx->service.service_id, slot->peer_id, (unsigned)pkt->ack_num, payload_size,
                   (unsigned)pkt->max_receive_payload);
        slot_send_reject(slot, pkt->ack_num);
        break;
    case NACK_RESPONSE_CLOCK_FAILURE:
        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
        break;
    case NACK_RESPONSE_IGNORE:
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

    if (slot->peer != NULL)
    {
        if (pkt->seq_num != next_seq &&
            potr_internal_seqnum_in_window(pkt->seq_num, next_seq + 1U, slot->recv_window->window_size) != 0)
        {
            if (reorder_gap_ready(slot, next_seq) != 0)
            {
                slot_send_nack(slot, next_seq);
            }
        }

        return;
    }

    /*
     * 1:1 の通常モードでは、next_seq から PING の seq_num の手前まで未着の通番を順に走査して NACK を送る。
     * 待機期限に達していない欠番に当たった時点で走査を打ち切り、残りは期限後の判定に回す。
     * すでに next_seq が進んでいる古い PING では走査しない。
     */
    if (pkt->seq_num == next_seq)
    {
        slot->recv_gap->pending = 0;
        return;
    }

    if ((int32_t)(pkt->seq_num - next_seq) < 0)
    {
        return;
    }

    {
        uint32_t scan_seq = next_seq;

        while (scan_seq != pkt->seq_num && potr_internal_seqnum_in_window(scan_seq, slot->recv_window->base_seq,
                                                                          slot->recv_window->window_size) != 0)
        {
            if (potr_internal_window_recv_has_packet(slot->recv_window, scan_seq) == 0)
            {
                if (reorder_gap_ready(slot, scan_seq) != 0)
                {
                    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv[service_id=%" PRId64 "]: NACK seq=%u (PING gap scan)",
                               ctx->service.service_id, (unsigned)scan_seq);
                    slot_send_nack(slot, scan_seq);
                }
                else
                {
                    break;
                }
            }

            scan_seq++;
        }

        /* 打ち切らずに最後まで走査した場合は、待機中の欠番が残っていない。 */
        if (scan_seq == pkt->seq_num)
        {
            slot->recv_gap->pending = 0;
        }
    }
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_window_check_reorder_timeout(thread_recv_slot *slot)
{
    uint32_t nack_num = slot->recv_gap->nack_num;

    if (slot->recv_gap->pending == 0)
    {
        return;
    }

    if (is_raw_type(slot->ctx->service.type))
    {
        /* この後に slot を参照する処理がないため、戻り値は明示的に破棄する。 */
        (void)raw_resolve_gaps(slot);
        return;
    }

    if (reorder_gap_ready(slot, nack_num) == 0)
    {
        return;
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
               "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " NACK seq=%u (reorder timeout)",
               slot->ctx->service.service_id, slot->peer_id, (unsigned)nack_num);
    slot_send_nack(slot, nack_num);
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

static void slot_send_packet(thread_recv_slot *slot, const potr_packet *packet)
{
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
            return;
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
            return;
        }

        /* UDP の送出は届く保証がなく、失われた NACK と REJECT は相手の再要求で回復するため、戻り値は記録にだけ使う。 */
        send_result = potr_internal_udp_sendto(ctx, i, ctx->recv_buf, wire_size, &slot->dest_addr[i], NULL);
        potr_internal_trace_point_send(ctx, i, packet, ctx->recv_buf, wire_size, &slot->dest_addr[i], send_result, 0);
    }
}

static void slot_send_nack(thread_recv_slot *slot, uint32_t nack_seq)
{
    potr_context *ctx = slot->ctx;
    potr_packet nack_pkt;
    potr_internal_packet_session_hdr shdr = {0};
    uint8_t wire_buf[POTR_PACKET_HEADER_SIZE + POTR_CRYPTO_TAG_SIZE];
    size_t wire_size;
    int i;

    fill_own_session_hdr(slot, &shdr);

    if (potr_internal_packet_build_nack(&nack_pkt, &shdr, nack_seq) != POTR_OK)
    {
        return;
    }

    /* N:1 と POTR_TYPE_UNICAST_BIDIR は、slot->dest_addr に設定済みの送信先へ返送する。 */
    if (slot->peer != NULL || type_uses_mutual_ping(ctx->service.type))
    {
        slot_send_packet(slot, &nack_pkt);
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

        /* NACK が届かない場合は、欠番が残る間の再判定で送り直すため、戻り値は記録にだけ使う。 */
        send_result = potr_internal_udp_sendto(ctx, i, wire_buf, wire_size, &dest, NULL);
        potr_internal_trace_point_send(ctx, i, &nack_pkt, wire_buf, wire_size, &dest, send_result, 0);
    }
}

static void slot_send_reject(thread_recv_slot *slot, uint32_t seq_num)
{
    potr_packet reject_pkt;
    potr_internal_packet_session_hdr shdr = {0};

    fill_own_session_hdr(slot, &shdr);

    if (potr_internal_packet_build_reject(&reject_pkt, &shdr, seq_num) != POTR_OK)
    {
        return;
    }

    slot_send_packet(slot, &reject_pkt);
}

/*
 * 欠番の処理 (NACK の送信、または RAW で飛ばす処理) に進んでよいかを返す。進んでよい場合は 1、待つ間は 0 を返す。
 * 初めて見つけた欠番では、待つ期限を決めて 0 を返す。待たない設定では常に 1 を返す。
 */
static int reorder_gap_ready(thread_recv_slot *slot, uint32_t nack_num)
{
    potr_context *ctx = slot->ctx;
    potr_internal_recv_gap *gap = slot->recv_gap;
    cplat_monotonic_time now;
    cplat_timespan wait = ctx->reorder_wait;
    int order = 0;

    if (cplat_timespan_is_zero(wait))
    {
        gap->pending = 0;
        return 1; /* 待機しない設定では、欠番を検出した時点で処理する */
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
        return 0;
    }

    /*
     * 欠番の初回検出時、または待機中と異なる欠番に変わった時点では、待機期限を設定して 0 (待機継続) を返す。
     * 期限前に欠番が埋まれば、呼び出し側が待機を解除する。
     */
    if (gap->pending == 0 || gap->nack_num != nack_num)
    {
        gap->pending = 0;

        /*
         * マルチキャストとブロードキャストでは、複数の受信者が同じ欠番をほぼ同時に検出しやすい。
         * 送信者への NACK 集中 (NACK implosion) を抑えるため、取得済みの現在時刻のナノ秒部をジッターとして加算する。
         * RAW の multicast_raw と broadcast_raw は、NACK を送らないため対象に含まれない。
         */
        if (type_uses_shared_destination(ctx->service.type))
        {
            int64_t interval_ns = 0;
            cplat_timespan jitter = {0};
            cplat_timespan adjusted = {0};

            if (cplat_timespan_to_nanoseconds(&wait, &interval_ns) != CPLAT_OK || interval_ns <= 0 ||
                cplat_timespan_from_nanoseconds(now.tv_nsec % interval_ns, &jitter) != CPLAT_OK ||
                cplat_timespan_add(&wait, &jitter, &adjusted) != CPLAT_OK)
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "recv: cannot calculate reorder jitter");
                return 1;
            }

            wait = adjusted;
        }

        if (cplat_monotonic_time_add_timespan(&now, &wait, &gap->deadline) != CPLAT_OK)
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
    *slot->frag_buf_size = 0U;
    *slot->frag_packet_count = 0U;
    *slot->frag_compressed = 0;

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
    *slot->frag_buf_size = 0U;
    *slot->frag_packet_count = 0U;
    *slot->frag_compressed = 0;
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

            slot->packet_expanded_size = 0U;
            slot->packet_has_fragment = 0;

            while (potr_internal_packet_unpack_next(&pop_pkt, &offset, &elem) == POTR_OK)
            {
                thread_recv_slot_deliver_payload_elem(slot, &elem);
            }
        }

        if (slot->flow_overflow != 0)
        {
            break;
        }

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

/*
 * NACK への応え方を決める。再送する場合は、送信スレッドへ渡す印を送信ウィンドウに付ける。
 * REJECT を返す場合は、同じ通番の NACK を重複と判定するための時刻を記録する。再送した時刻は、送信スレッドが記録する。
 * payload_size_out には、送信ウィンドウに残っている DATA の大きさを格納する。
 * 呼び出し元は send_window_mutex を保持する。
 */
static nack_response decide_nack_response(thread_recv_slot *slot, const potr_packet *nack, cplat_monotonic_time now,
                                          size_t *payload_size_out)
{
    const uint32_t ack_num = nack->ack_num;
    nack_response response = check_nack_dedup(slot, ack_num, now);
    potr_packet packet;

    if (response != NACK_RESPONSE_RESEND)
    {
        return response;
    }

    if (potr_internal_window_send_get(slot->send_window, ack_num, &packet) != POTR_OK)
    {
        response = NACK_RESPONSE_REJECT_MISSING;
    }
    else
    {
        *payload_size_out = (size_t)cplat_ntoh16(packet.payload_size);

        /*
         * 要求した受信者が NACK で知らせた「自局の上限」を超える DATA は、再送しても届かない。
         * NACK と再送を繰り返して受信が止まり続けないよう、REJECT を返す。
         * 控えを分けて送り直すことはできない。通番は外側パケットごとに付いており、1 つの通番を複数のパケットにできないためである。
         */
        if (nack->max_receive_payload >= POTR_INTERNAL_PAYLOAD_MIN &&
            *payload_size_out > potr_internal_plaintext_limit(slot->ctx, nack->max_receive_payload))
        {
            response = NACK_RESPONSE_REJECT_TOO_LARGE;
        }
    }

    if (response == NACK_RESPONSE_RESEND)
    {
        /* 同じロックの下で、送信ウィンドウにあることを確かめた通番のため、失敗しない。戻り値は明示的に破棄する。 */
        (void)potr_internal_window_send_mark_resend(slot->send_window, ack_num);
    }
    else
    {
        potr_internal_nack_dedup_record(slot->nack_dedup_buf, slot->nack_dedup_next, ack_num, now);
    }

    return response;
}

/*
 * 同じ通番の NACK を重複として無視するかを調べる。無視しない場合は NACK_RESPONSE_RESEND を返す。
 * マルチキャストやブロードキャストでは複数の受信者から同じ ack_num の NACK が届き、
 * 同一受信者も再送が届く前に NACK を繰り返すことがある。
 * 送信スレッドへ渡した再送がまだ送られていない場合と、再送または REJECT から 200 ms 以内の場合は重複と判定する。
 * 呼び出し元は send_window_mutex を保持する。
 */
static nack_response check_nack_dedup(const thread_recv_slot *slot, uint32_t ack_num, cplat_monotonic_time now)
{
    const cplat_timespan dedup_interval = {0, POTR_NACK_DEDUP_NANOSECONDS};
    size_t i;

    if (potr_internal_window_send_is_resend_marked(slot->send_window, ack_num) != 0)
    {
        return NACK_RESPONSE_IGNORE;
    }

    for (i = 0U; i < POTR_NACK_DEDUP_SLOTS; i++)
    {
        /* processed_at の未設定は、未使用の要素を表す。 */
        const potr_internal_nack_dedup_entry *entry = &slot->nack_dedup_buf[i];
        cplat_timespan elapsed = {0, 0};
        int order = 0;

        if (!potr_internal_optional_monotonic_time_is_set(&entry->processed_at) || entry->ack_num != ack_num)
        {
            continue;
        }

        if (cplat_monotonic_time_difference(&now, &entry->processed_at.value, &elapsed) != CPLAT_OK ||
            cplat_timespan_compare(&elapsed, &dedup_interval, &order) != CPLAT_OK)
        {
            return NACK_RESPONSE_CLOCK_FAILURE;
        }

        if (order < 0)
        {
            return NACK_RESPONSE_IGNORE;
        }
    }

    return NACK_RESPONSE_RESEND;
}
