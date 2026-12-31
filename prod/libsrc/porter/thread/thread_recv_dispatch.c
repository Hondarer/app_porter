/**
 *******************************************************************************
 *  @file           thread_recv_dispatch.c
 *  @brief          構成済み受信スロットへパケット種別を振り分けます。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>

#include <cplat/clock/monotonic_time.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/payload_limit.h>
#include <porter/potr_context.h>
#include <porter/potr_delivery.h>
#include <porter/potr_flow_control.h>
#include <porter/infra/potr_trace.h>
#include <porter/thread/potr_health_thread.h>
#include <porter/trace/trace_point.h>

#include "thread_recv_dispatch.h"
#include "thread_recv_fin.h"
#include "thread_recv_report.h"
#include "thread_recv_session.h"
#include "thread_recv_window.h"

static int dispatch_fin(thread_recv_slot *slot, const potr_packet *pkt, int path_idx, const cplat_ipv4_endpoint *sender,
                        const uint8_t *wire, size_t wire_size);
static int dispatch_ping(thread_recv_slot *slot, const potr_packet *pkt, int path_idx);
static int is_adopted_session(const thread_recv_slot *slot, const potr_packet *pkt);
static int accepts_nack(thread_recv_slot *slot, const potr_packet *pkt);
static void note_accepted_counter(thread_recv_slot *slot, const potr_packet *pkt);
static void note_peer_window_size(thread_recv_slot *slot, const potr_packet *pkt);
static void note_peer_fin(thread_recv_slot *slot, const potr_packet *pkt);
static void report_on_adopted(potr_context *ctx);
static void observe_payload_limit(thread_recv_slot *slot, const potr_packet *pkt, const uint8_t *wire);

/* Doxygen コメントは、宣言に記載 */

void thread_recv_apply_remote_path_ping_state(uint8_t *dst, const uint8_t *src, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++)
    {
        if (src[i] != POTR_PING_STATE_UNDEFINED)
        {
            dst[i] = src[i];
        }
    }
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_wake_udp_interrupt_ping(potr_context *ctx, int state_changed)
{
    if (state_changed != 0 && is_bidirectional_udp_type(ctx->service.type))
    {
        potr_internal_health_thread_wake(ctx);
    }
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_dispatch_packet(thread_recv_slot *slot, potr_packet *pkt, int path_idx,
                                const cplat_ipv4_endpoint *sender, const uint8_t *wire, size_t wire_size)
{
    potr_context *ctx = slot->ctx;
    int state_changed = 0;

    if ((pkt->flags & POTR_FLAG_FIN) != 0)
    {
        return dispatch_fin(slot, pkt, path_idx, sender, wire, wire_size);
    }

    if ((pkt->flags & POTR_FLAG_NACK) != 0 && accepts_nack(slot, pkt) == 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_DISCARD_MALFORMED);
        return 0;
    }

    /* 再送の判定より前に、相手が受け取れる大きさを取り込む。DATA と PING は、セッションを採用した後に取り込む。 */
    if ((pkt->flags & (POTR_FLAG_DATA | POTR_FLAG_PING)) == 0)
    {
        observe_payload_limit(slot, pkt, wire);
    }

    if ((pkt->flags & POTR_FLAG_NACK) != 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_RESULT_OK);
        note_accepted_counter(slot, pkt);
        potr_internal_flow_control_on_peer_packet(ctx, slot->peer, pkt);
        thread_recv_window_on_nack(slot, pkt);

        return 0;
    }

    if ((pkt->flags & POTR_FLAG_REJECT) != 0)
    {
        return thread_recv_window_on_reject(slot, pkt, path_idx, sender, wire, wire_size);
    }

    if ((pkt->flags & POTR_FLAG_FLOW_CONTROL) != 0)
    {
        int adopted = is_adopted_session(slot, pkt);
        int trace_result;

        /* 受信検証と同じ順 (形式と役割、セッションの採否) に調べ、最初に当てはまった理由を 1 件だけ記録する。 */
        if (!thread_recv_accepts_flow_control(ctx->service.type, ctx->role, pkt))
        {
            trace_result = (int)POTR_TRACE_DISCARD_MALFORMED;
        }
        else if (adopted == 0)
        {
            trace_result = (int)POTR_TRACE_DISCARD_SESSION;
        }
        else
        {
            trace_result = (int)POTR_TRACE_RESULT_OK;
            note_accepted_counter(slot, pkt);
        }

        potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, trace_result);

        /* 追跡中の相手セッションからの、形式の正しいパケットだけを反映する。古いセッションのパケットは破棄する。 */
        if (trace_result == (int)POTR_TRACE_RESULT_OK)
        {
            const int is_query = pkt->payload[POTR_FLOW_CTRL_OFF_STATE] == POTR_FLOW_CONTROL_STATE_QUERY;

            if (is_query != 0 && is_reliable_udp_type(ctx->service.type))
            {
                note_peer_window_size(slot, pkt);
            }

            potr_internal_flow_control_on_peer_packet(ctx, slot->peer, pkt);
            potr_internal_flow_control_on_packet(ctx, slot->peer, pkt);

            /*
             * 問い合わせは、送信側が次に使う番号を運ぶ。最後の DATA が失われた場合は、後に続く DATA がないため、
             * ここで調べないと、次の PING まで欠番に気付けない。範囲の通知は、上の処理が待たずに返している。
             */
            if (is_query != 0 && is_reliable_udp_type(ctx->service.type) &&
                potr_internal_flow_control_query_is_addressed(ctx, pkt) != 0)
            {
                thread_recv_window_scan_ping_gap(slot, pkt, path_idx);
            }
        }

        return 0;
    }

    /* 残りの種別 (受信報告、FIN_ACK など) は、この振り分けを使う UDP の局では受け取らない。 */
    if ((pkt->flags & (POTR_FLAG_DATA | POTR_FLAG_PING)) == 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_DISCARD_MALFORMED);

        return 0;
    }

    /* 範囲の外の値を使うと、許可する数を誤るため、セッションを採用する前に破棄する。 */
    if (packet_carries_window_size(ctx->service.type, pkt) != 0 && packet_window_size_is_valid(pkt->ack_num) == 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_DISCARD_MALFORMED);

        return 0;
    }

    /*
     * 通知キューの容量超過で切断した相手は、占有量が解除のしきい値を下回るまで採用しない。
     * 採用すると、次の DATA で再び容量を超え、接続と切断の通知が繰り返されるためである。
     */
    {
        cplat_utc_time pkt_session_ts;

        session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, &pkt_session_ts);

        if (potr_internal_flow_control_refused(ctx, slot->peer_id, pkt->session_id, &pkt_session_ts) != 0)
        {
            potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender,
                                           (int)POTR_TRACE_DISCARD_REFUSED);
            return 0;
        }
    }

    {
        int was_known = *slot->peer_session_known;
        uint32_t prev_session_id = *slot->peer_session_id;
        cplat_utc_time prev_session_ts = *slot->peer_session_ts;
        int adopted_new_session;

        if (thread_recv_session_adopt(slot, pkt) == 0)
        {
            potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender,
                                           (int)POTR_TRACE_DISCARD_SESSION);
            return 0;
        }

        potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_RESULT_OK);

        /* DATA と PING の処理で NACK を送ることがあるため、その前に記録する。 */
        note_accepted_counter(slot, pkt);
        adopted_new_session = (slot->peer == NULL && (was_known == 0 || *slot->peer_session_id != prev_session_id ||
                                                      slot->peer_session_ts->tv_sec != prev_session_ts.tv_sec ||
                                                      slot->peer_session_ts->tv_nsec != prev_session_ts.tv_nsec));

        observe_payload_limit(slot, pkt, wire);

        if (packet_carries_window_size(ctx->service.type, pkt) != 0)
        {
            note_peer_window_size(slot, pkt);
        }

        potr_internal_flow_control_on_peer_packet(ctx, slot->peer, pkt);
        thread_recv_learn_sender_path(slot, path_idx, sender);

        {
            const char *pkt_kind_str;

            if ((pkt->flags & POTR_FLAG_PING) != 0)
            {
                pkt_kind_str = "PING";
            }
            else
            {
                pkt_kind_str = "DATA";
            }

            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " %s seq=%u path=%d",
                       ctx->service.service_id, slot->peer_id, pkt_kind_str, (unsigned)pkt->seq_num, path_idx);
        }

        if ((pkt->flags & POTR_FLAG_PING) != 0)
        {
            int ping_ret;

            /*
             * 新しい通信として採用した相手へ、まだ知らせていない送出上限を、最初に送出できる時点で知らせる。
             * 送出上限の更新の判定は、DATA パケットの処理のたびに受信ウィンドウの取り出しで行う。
             */
            potr_internal_flow_control_on_received(ctx, slot->peer_id, *slot->peer_session_id, slot->peer_session_ts,
                                                   slot->recv_window->next_seq, 0, 0U);
            ping_ret = dispatch_ping(slot, pkt, path_idx);

            if (adopted_new_session != 0 && *slot->peer_session_known != 0)
            {
                report_on_adopted(ctx);
            }

            return ping_ret;
        }

        {
            int peer_was_present = (slot->peer != NULL);
            int restart_state_changed = 0;

            if (adopted_new_session != 0 && was_known != 0 && ctx->service.type == POTR_TYPE_UNICAST_BIDIR)
            {
                /*
                 * 再起動した相手が DATA を送れるのは、新しいセッションで自分の PING を受け取って接続した後だけである。
                 * DATA が相手の PING より先に届いた場合も、この経路の往復の疎通を確かめられたため、
                 * PING を受けた場合と同じ受信状態にする。PING を待つと、この DATA を接続の前のものとして捨ててしまう。
                 */
                restart_state_changed = thread_recv_update_path_health(slot, path_idx);
            }

            state_changed = thread_recv_window_accept_outer(slot, pkt, path_idx);
            state_changed |= restart_state_changed;

            if (peer_was_present != 0 && slot->peer == NULL)
            {
                return state_changed;
            }
        }

        if (adopted_new_session != 0 && *slot->peer_session_known != 0)
        {
            report_on_adopted(ctx);
        }
    }

    return state_changed;
}

/*
 * FIN パケットを受信した際のセッション採用判定、pending 判定、切断発火を行う。
 * FIN による経路状態の変化では割り込み PING を要求しないため 0 を返す。
 */
static int dispatch_fin(thread_recv_slot *slot, const potr_packet *pkt, int path_idx, const cplat_ipv4_endpoint *sender,
                        const uint8_t *wire, size_t wire_size)
{
    potr_context *ctx = slot->ctx;
    uint32_t fin_target_seq = 0U;
    thread_recv_fin_result fin_action;

    if (slot->peer == NULL)
    {
        if (thread_recv_session_adopt(slot, pkt) == 0)
        {
            potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender,
                                           (int)POTR_TRACE_DISCARD_SESSION);
            return 0;
        }
    }

    potr_internal_trace_point_recv(ctx, path_idx, wire, wire_size, pkt, sender, (int)POTR_TRACE_RESULT_OK);
    note_accepted_counter(slot, pkt);
    note_peer_fin(slot, pkt);
    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
               "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " FIN received (fin_target_seq=%u recv_next=%u)",
               ctx->service.service_id, slot->peer_id, (unsigned)pkt->ack_num, (unsigned)slot->recv_window->next_seq);

    fin_action = thread_recv_fin_on_packet(slot, pkt, &fin_target_seq);
    if (fin_action == THREAD_RECV_FIN_PENDING)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                   "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " FIN pending (waiting for seq=%u)",
                   ctx->service.service_id, slot->peer_id, (unsigned)pkt->ack_num);
        thread_recv_window_wait_fin_target(slot, path_idx);
        return 0;
    }

    if (fin_action == THREAD_RECV_FIN_FIRE)
    {
        thread_recv_fin_fire(slot, fin_target_seq);
    }

    return 0;
}

/*
 * PING パケットを受信した際の経路ヘルス状態更新、相手端経路状態の反映、PING 欠落スキャンを行う。
 * 双方向 UDP の PING 受信状態が変化した場合は 1、それ以外は 0 を返す。
 */
static int dispatch_ping(thread_recv_slot *slot, const potr_packet *pkt, int path_idx)
{
    potr_context *ctx = slot->ctx;
    int ping_state_changed = thread_recv_update_path_health(slot, path_idx);

    if (cplat_atomic_load_i32(&slot->ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) != POTR_OK)
    {
        return 0;
    }

    if (pkt->payload_size >= POTR_MAX_PATH && pkt->payload != NULL)
    {
        thread_recv_apply_remote_path_ping_state(slot->remote_path_ping_state, pkt->payload, POTR_MAX_PATH);
    }

    thread_recv_sync_path_state(slot);
    thread_recv_window_scan_ping_gap(slot, pkt, path_idx);

    if (is_bidirectional_udp_type(ctx->service.type))
    {
        return ping_state_changed;
    }

    return 0;
}

/* 追跡中の相手のセッションのパケットかを返す。 */
static int is_adopted_session(const thread_recv_slot *slot, const potr_packet *pkt)
{
    cplat_utc_time pkt_session_ts;

    session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, &pkt_session_ts);

    return *slot->peer_session_known != 0 && *slot->peer_session_id == pkt->session_id &&
           slot->peer_session_ts->tv_sec == pkt_session_ts.tv_sec &&
           slot->peer_session_ts->tv_nsec == pkt_session_ts.tv_nsec;
}

/*
 * 受け取る種別で、ペイロードの形式も正しい NACK かを返す。片方向の受信者と RAW は、再送の要求を受け取らない。
 * unicast_bidir と unicast_bidir_n1 は両端が DATA を送るため、役割によらず再送の要求に応える。
 */
static int accepts_nack(thread_recv_slot *slot, const potr_packet *pkt)
{
    potr_internal_u128 accepted_counter;

    /* 番号は、再送の判定で改めて求めるため、ここでは使わない。 */
    return is_bidirectional_udp_type(slot->ctx->service.type) && nack_is_well_formed(pkt) &&
           potr_internal_tx_session_resolve_nack(slot->tx_session, pkt, &accepted_counter) == POTR_OK;
}

/* 受け入れたパケットが追跡中の相手のセッションのものなら、NACK に載せる最大の送出番号へ反映する。 */
static void note_accepted_counter(thread_recv_slot *slot, const potr_packet *pkt)
{
    if (is_adopted_session(slot, pkt) != 0)
    {
        potr_internal_accepted_counter_note(slot->accepted_counter, pkt);
    }
}

/*
 * 相手の window_size を、相手のセッションごとに 1 回覚える。相手が開いている間は変わらないため、2 回目からは使わない。
 * 追跡中の相手のセッションのパケットに使う。
 */
static void note_peer_window_size(thread_recv_slot *slot, const potr_packet *pkt)
{
    if (*slot->peer_window_size != 0U)
    {
        return;
    }

    *slot->peer_window_size = pkt->ack_num;
    potr_internal_flow_control_on_window_size(slot->ctx, slot->peer_id, *slot->peer_session_id, slot->peer_session_ts,
                                              pkt->ack_num);
}

/*
 * 双方向 UDP の相手の FIN に載る番号で、確かめた番号を進める。FIN を保留する場合も、相手はすでに閉じているため、
 * 受けた時点で反映する。
 */
static void note_peer_fin(thread_recv_slot *slot, const potr_packet *pkt)
{
    potr_context *ctx = slot->ctx;
    uint32_t next_seq;

    if (!is_bidirectional_udp_type(ctx->service.type))
    {
        return;
    }

    /* send_window_mutex と callback_mutex を重ねて取得しないよう、次に使う番号を先に読む。 */
    cplat_local_lock_lock(slot->send_window_mutex, cplat_timespan_infinity());
    next_seq = slot->send_window->next_seq;
    cplat_local_lock_unlock(slot->send_window_mutex);

    if (slot->peer != NULL)
    {
        potr_internal_delivery_accept_fin(&slot->peer->delivery, pkt, next_seq);
        return;
    }

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
    potr_internal_delivery_accept_fin(&ctx->delivery, pkt, next_seq);
    cplat_local_lock_unlock(ctx->callback_mutex);
}

/* 送信者を採用した受信者の受信報告を送る。失敗した場合は、サービスを異常終了させる。 */
static void report_on_adopted(potr_context *ctx)
{
    int report_ret = thread_recv_report_on_adopted(ctx);

    if (report_ret != POTR_OK)
    {
        cplat_atomic_store_i32(&ctx->fatal_error, report_ret, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, report_ret);
    }
}

/* 追跡中の相手のセッションのパケットから、相手が 1 パケットで受け取れる大きさを取り込み、変わった場合は許可数の計算に反映する。 */
static void observe_payload_limit(thread_recv_slot *slot, const potr_packet *pkt, const uint8_t *wire)
{
    potr_context *ctx = slot->ctx;
    cplat_atomic_u32 *limit = &ctx->peer_payload_limit;
    const potr_internal_replay_window *window = &ctx->replay_window;

    if (is_adopted_session(slot, pkt) == 0)
    {
        return;
    }

    if (slot->peer != NULL)
    {
        limit = &slot->peer->payload_limit;
        window = &slot->peer->replay_window;
    }

    if (potr_internal_payload_limit_observe(limit, window, pkt, wire) != 0)
    {
        potr_internal_flow_control_on_payload_limit(ctx, slot->peer);
    }
}
