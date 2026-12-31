/**
 *******************************************************************************
 *  @file           thread_recv_fin.c
 *  @brief          pending FIN の判定と FIN による切断を行います。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <inttypes.h>
#include <string.h>

#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/window.h>
#include <porter/potr_context.h>
#include <porter/potr_peer_table.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/infra/potr_tcp_control.h>
#include <porter/infra/potr_trace.h>
#include <porter/security/certificate.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/sync/atomic.h>
#include <cplat/sync/sync.h>

#include "thread_recv_fin.h"
#include "thread_recv_session.h"
#include "thread_recv_window.h"

static int recv_window_reached_fin_target(uint32_t next_seq, uint32_t fin_target_seq);
static int fin_packet_has_target(const potr_packet *pkt);
static void finish_group_peer(potr_context *ctx, potr_internal_peer_context *peer);
static void finish_tcp_connections(potr_context *ctx);
static int send_tcp_fin_ack(potr_context *ctx, uint32_t fin_target_seq);

/* Doxygen コメントは、宣言に記載 */

thread_recv_fin_result thread_recv_fin_on_packet(thread_recv_slot *slot, const potr_packet *pkt,
                                                 uint32_t *fin_target_seq_out)
{
    if ((pkt->flags & POTR_FLAG_FIN) == 0)
    {
        return THREAD_RECV_FIN_IGNORED;
    }

    *fin_target_seq_out = pkt->ack_num;

    if (is_tcp_type(slot->ctx->service.type))
    {
        /* TCP の閉じる処理の FIN には、必ず目標通番がある。目標通番のない FIN は閉塞の通知であり、相手は FIN_ACK を待たない。 */
        slot->ctx->tcp_peer_waits_fin_ack = fin_packet_has_target(pkt);
    }

    if (fin_packet_has_target(pkt) && !recv_window_reached_fin_target(slot->recv_window->next_seq, pkt->ack_num))
    {
        *slot->pending_fin = 1;
        *slot->fin_target_seq = pkt->ack_num;
        return THREAD_RECV_FIN_PENDING;
    }

    return THREAD_RECV_FIN_FIRE;
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_fin_pending_reached(const thread_recv_slot *slot, uint32_t *fin_target_seq_out)
{
    if (*slot->pending_fin && recv_window_reached_fin_target(slot->recv_window->next_seq, *slot->fin_target_seq))
    {
        *fin_target_seq_out = *slot->fin_target_seq;
        return 1;
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_fin_fire(thread_recv_slot *slot, uint32_t fin_target_seq)
{
    potr_context *ctx = slot->ctx;

    /* 受信の状態を作り直す前に、RAW で待たせていた受信済みのデータを渡し終える。 */
    thread_recv_window_release_held(slot);

    /* N:1 と GROUP では、全経路の切断を通知した後にピアを後始末する。 */
    if (slot->peer != NULL)
    {
        potr_internal_peer_context *peer = slot->peer;

        thread_recv_disconnect_peer_all_paths(ctx, slot->peer);
        *slot->pending_fin = 0;
        *slot->fin_target_seq = 0;

        if (is_group_type(ctx->service.type))
        {
            finish_group_peer(ctx, peer);
        }
        else
        {
            potr_internal_peer_free(ctx, peer);
        }

        /* 呼び出し元が後始末を終えた peer を参照しないよう、slot に記録する。 */
        slot->peer = NULL;
        return;
    }

    /*
     * TCP では FIN_ACK 送信前に相手 FIN 受理を記録し、相手端へ FIN_ACK を送信する。
     * 相手は FIN_ACK を「すべて届いた」と扱うため、捨てた DATA がある接続では返さずに閉じる。
     */
    if (is_tcp_type(ctx->service.type))
    {
        const int fatal_error = cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE);

        cplat_atomic_store_i32(&ctx->tcp_peer_fin_received, 1, CPLAT_MEMORY_ORDER_RELEASE);

        /* 通知の領域を確保できない場合など、サービスを続けられない異常の後は、受け取った DATA を通知キューへ入れずに捨てている。 */
        if (ctx->tcp_recv_data_dropped != 0 || fatal_error != POTR_OK)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "tcp_recv[service_id=%" PRId64
                       "]: FIN_ACK withheld because received data was dropped (fatal_error=%d)",
                       ctx->service.service_id, fatal_error);

            /*
             * 相手は、FIN_ACK を受けるか、すべての経路が切れるまで待つ。自局の閉じる処理が FIN_ACK を待っている間も、
             * 続きを待たずに閉じる。両端がともに FIN_ACK を返さない場合に、互いに待ち続けないためである。
             */
            potr_internal_tcp_conn_request_close_all(ctx);
        }
        else if (send_tcp_fin_ack(ctx, fin_target_seq) == POTR_OK)
        {
            /*
             * 相手は、FIN_ACK を受けると接続を閉じる。自局が先に閉じると、相手が FIN_ACK を失うことがあるため、
             * 相手が閉じるまで読んでから閉じる。FIN_ACK を待たない相手は、すぐに閉じるとは限らないため、対象にしない。
             */
            if (ctx->tcp_peer_waits_fin_ack != 0)
            {
                potr_internal_tcp_conn_set_drain_all(ctx, 1);
            }

            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "tcp_recv[service_id=%" PRId64 "]: FIN_ACK sent ack=%u",
                       ctx->service.service_id, (unsigned)fin_target_seq);
        }
        else
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "tcp_recv[service_id=%" PRId64 "]: FIN_ACK send failed ack=%u",
                       ctx->service.service_id, (unsigned)fin_target_seq);
        }

        ctx->tcp_peer_waits_fin_ack = 0;
        finish_tcp_connections(ctx);
    }

    /* サービス全経路を切断し、PING 受信状態を不定に戻す。 */
    if (is_tcp_type(ctx->service.type))
    {
        cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());

        /* FIN による状態変化では割り込み PING を送らないため、状態変化の戻り値は明示的に破棄する。 */
        (void)thread_recv_set_all_path_ping_states(ctx->path_ping_state, POTR_MAX_PATH, POTR_PING_STATE_UNDEFINED);
        memset((void *)ctx->remote_path_ping_state, 0, sizeof(ctx->remote_path_ping_state));
        thread_recv_disconnect_service_all_paths(ctx);
        cplat_local_lock_unlock(ctx->tcp_state_mutex);
    }
    else
    {
        /* FIN による状態変化では割り込み PING を送らないため、状態変化の戻り値は明示的に破棄する。 */
        (void)thread_recv_set_all_path_ping_states(ctx->path_ping_state, POTR_MAX_PATH, POTR_PING_STATE_UNDEFINED);
        memset((void *)ctx->remote_path_ping_state, 0, sizeof(ctx->remote_path_ping_state));
        thread_recv_disconnect_service_all_paths(ctx);
    }

    /* セッション状態および受信ウィンドウを初期化する。 */
    *slot->pending_fin = 0;
    *slot->fin_target_seq = 0;

    /*
     * 送信を終えた相手の、結合中の断片は完成しない。送信側が、送信の関数のエラーか未達の記録で利用者へ知らせているため、
     * 渡せなかったと記録せずに捨てる。残すと、同じセッションから受け取り直したときに、渡せなかったデータとして扱う。
     */
    if (!is_tcp_type(ctx->service.type))
    {
        ctx->frag_buf_size = 0U;
        ctx->frag_packet_count = 0U;
        ctx->frag_compressed = 0;
    }

    ctx->peer_session_known = 0;
    potr_internal_recv_gap_clear(&ctx->recv_gap);
    potr_internal_optional_monotonic_time_clear(slot->last_recv_at);
    cplat_local_lock_lock(ctx->recv_window_mutex, cplat_timespan_infinity());

    /*
     * サービスを開く時点で同じ window_size と recv_payload_capacity で確保したウィンドウの状態をリセットするだけで
     * 再確保が起きないため、戻り値は明示的に破棄する。
     */
    (void)potr_internal_window_init(&ctx->recv_window, 0, ctx->global.window_size, ctx->recv_payload_capacity);
    cplat_local_lock_unlock(ctx->recv_window_mutex);
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_fin_on_ack(potr_context *ctx, uint32_t ack_num)
{
    int is_expected;

    cplat_local_lock_lock(ctx->tcp_close_mutex, cplat_timespan_infinity());
    is_expected =
        ctx->tcp_close_waiting_ack && ctx->tcp_close_wait_target_seq == ack_num && !ctx->tcp_close_ack_received;
    cplat_local_lock_unlock(ctx->tcp_close_mutex);

    if (!is_expected)
    {
        return;
    }

    /*
     * 期待する FIN_ACK を受けた側は、相手が閉じるのを待たずに閉じる。両端がともに FIN_ACK を返した場合に、
     * 互いに相手が閉じるのを待たないためである。
     * この後に相手の FIN を処理すると、thread_recv_fin_fire() がもう一度設定し、自局は相手が閉じるまで読む。
     * この場合も、互いに待つことはない。相手は、自局の FIN を処理して FIN_ACK を返しているため、自局が返す FIN_ACK を
     * 受けた時点で設定を消し、すぐに閉じる。相手が FIN_ACK の待機を期限で終えていた場合は、相手の閉じる処理の期限が
     * 過ぎているため、読まずに閉じる。
     */
    potr_internal_tcp_conn_set_drain_all(ctx, 0);

    /*
     * 閉じる処理へ知らせる前に、届いたことを確かめたと記録する。相手は FIN_ACK の後に接続を閉じるため、後で記録すると、
     * 接続の終わりの処理が先に進み、届いたデータを、確かめられないデータとして記録することがある。
     * tcp_close_mutex は末端のロックであり、その内側では send_window_mutex を取得できない。
     */
    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
    ctx->tcp_has_unconfirmed = 0;
    cplat_local_lock_unlock(ctx->send_window_mutex);

    cplat_local_lock_lock(ctx->tcp_close_mutex, cplat_timespan_infinity());

    /* 確かめてからロックを取り直すまでに、閉じる処理が待機を終えることがあるため、もう一度確かめる。 */
    if (ctx->tcp_close_waiting_ack && ctx->tcp_close_wait_target_seq == ack_num && !ctx->tcp_close_ack_received)
    {
        ctx->tcp_close_ack_received = 1;
        ctx->tcp_close_ack_seq = ack_num;
        cplat_condvar_signal(ctx->tcp_close_cv);
    }

    cplat_local_lock_unlock(ctx->tcp_close_mutex);
}

static int recv_window_reached_fin_target(uint32_t next_seq, uint32_t fin_target_seq)
{
    return next_seq == fin_target_seq;
}

static int fin_packet_has_target(const potr_packet *pkt)
{
    return (pkt->flags & POTR_FLAG_FIN_TARGET_VALID) != 0;
}

/*
 * FIN を受けた GROUP の相手について、未送信の DATA を捨て、セッションを記録して受信の状態を解放する。
 * 固定の相手はピアと peer_id を残し、範囲の端局はピアを解放する。
 */
static void finish_group_peer(potr_context *ctx, potr_internal_peer_context *peer)
{
    cplat_monotonic_time now;

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
        return;
    }

    fill_path_ping_state(peer->path_ping_state, POTR_PING_STATE_UNDEFINED, POTR_MAX_PATH);
    memset((void *)peer->remote_path_ping_state, 0, sizeof(peer->remote_path_ping_state));
    peer->send_drop_epoch++;

    if (peer->is_fixed == 0)
    {
        potr_internal_group_record_released_session(ctx, POTR_INTERNAL_RELEASED_CLOSED, peer->member_id,
                                                    peer->peer_session_id, &peer->peer_session_ts,
                                                    peer->replay_window.highest, now);
        potr_internal_peer_free(ctx, peer);
        return;
    }

    potr_internal_group_mark_fixed_released(ctx, peer, POTR_INTERNAL_RELEASED_CLOSED, now);
    potr_internal_peer_release_recv_state(peer);

    if (ctx->service.auth == POTR_AUTH_CERT)
    {
        cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
        potr_internal_certificate_state_dispose(&peer->certificate);
        cplat_local_lock_unlock(ctx->certificate_mutex);
    }
}

/*
 * 相手の FIN を処理した後に、ほかの経路に残った同じセッションのフレームで、接続の通知とデータの配信を繰り返さないようにする。
 * 閉じる処理が FIN_ACK を待っている間は、いまの各経路の接続を記録し、以後は FIN_ACK だけを処理する。
 * 待っていなければ、すべての経路を閉じる。相手がすぐにつなぎ直した接続を含んでいても、相手が改めてつなぎ直す。呼び出し元は tcp_recv_mutex を保持する。
 */
static void finish_tcp_connections(potr_context *ctx)
{
    int is_waiting;
    int i;

    cplat_local_lock_lock(ctx->tcp_close_mutex, cplat_timespan_infinity());
    is_waiting = ctx->tcp_close_waiting_ack;
    cplat_local_lock_unlock(ctx->tcp_close_mutex);

    if (is_waiting == 0)
    {
        potr_internal_tcp_conn_request_close_all(ctx);
        return;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[i], cplat_timespan_infinity());
        ctx->tcp_finished_generation[i] = ctx->tcp_conn_generation[i];
        cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[i]);
    }
}

/*
 * TCP の FIN_ACK パケットを構築して送信する。
 * 成功時は POTR_OK、パケット構築または送信失敗時はエラー コードを返す。
 */
static int send_tcp_fin_ack(potr_context *ctx, uint32_t fin_target_seq)
{
    potr_packet fin_ack_pkt;
    potr_internal_packet_session_hdr shdr = {0};
    int result;

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    result = potr_internal_packet_build_fin_ack(&fin_ack_pkt, &shdr, fin_target_seq);
    if (result != POTR_OK)
    {
        return result;
    }

    return potr_internal_tcp_send_control_packet(ctx, &fin_ack_pkt);
}
