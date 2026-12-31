/**
 *******************************************************************************
 *  @file           potr_service_close.c
 *  @brief          porter サービスを終了する potr_service_close 関数を提供します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include "api_context_cleanup.h"
#include <inttypes.h>
#include <cplat/crt/stdlib.h>
#include <stdlib.h>
#include <string.h>
#include <cplat/base/platform.h>

#include <porter/porter_spec.h>
#include <porter/porter_result.h>
#include <porter/porter_const.h>

#include "api_close_udp.h"
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <cplat/runtime/memory_lock.h>
#include <porter/infra/potr_trace.h>
#include <porter/security/group_key_renewal.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/infra/potr_tcp_control.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/potr_notify.h>
#include <porter/potr_path_event.h>
#include <porter/potr_peer_table.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/window.h>
#include <porter/thread/potr_connect_thread.h>
#include <porter/thread/potr_health_thread.h>
#include <porter/thread/potr_recv_thread.h>
#include <porter/thread/potr_send_thread.h>
#include <porter/trace/trace_point.h>
#include <porter/trace/trace_recorder.h>

static void send_fin(potr_context *ctx);
static uint32_t get_fin_target_seq(potr_context *ctx);
static int send_tcp_fin(potr_context *ctx, uint32_t fin_target_seq);
static void reset_tcp_close_wait(potr_context *ctx);
static void begin_tcp_close_wait(potr_context *ctx, uint32_t fin_target_seq);
static int wait_for_tcp_close_ack(potr_context *ctx, int *confirmed);
static int finish_tcp_send(potr_context *ctx, int *confirmed);
static int has_unconfirmed_data(potr_context *ctx);
static int decide_tcp_close_result(potr_context *ctx, int finish_result, int confirmed);
static void stop_tcp_health_threads(potr_context *ctx);
static int close_impl(potr_context *handle);

/* Doxygen コメントは、宣言に記載 */

int potr_service_close(potr_context *handle)
{
    potr_context *ctx = NULL;
    int ret;

    if (handle == NULL)
    {
        return close_impl(NULL);
    }

    ret = potr_internal_handle_begin_close(handle, &ctx);
    if (ret != POTR_OK)
    {
        /*
         * コールバックを実行したスレッドは close が停止・終了待ちする対象のため、自身の終了を待てない。
         * 停止前に拒否し、ハンドルは有効なまま残す。
         * 拒否の時点ではコンテキストを取得しないため、サービス ID の代わりにハンドルを出力する。
         */
        if (ret == POTR_ERR_UNSUPPORTED)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_service_close: called from its own callback (handle=%p)",
                       (const void *)handle);
        }

        return ret;
    }

    /* スレッドの停止関数は終了待ちに失敗しないため、close_impl() の後はすべてのスレッドが終了している。 */
    ret = close_impl(ctx);

    potr_internal_notify_stop(ctx);

    /*
     * 通信スレッド (送信、受信、ヘルス チェック、接続) と通知スレッドの停止後に、通信記録の受付を終える。
     * この時点までに送受信した FIN と FIN_ACK は記録に残る。受付済みの記録の書き出しを最大 1 秒待ち、
     * 書き終わらない場合の打ち切りと切り離しを含めて最長 2 秒で戻る。
     * 記録の終了の失敗は診断出力だけに残し、戻り値は通信の結果だけで決める。
     */
    potr_internal_trace_recorder_close(ctx->trace_recorder);
    ctx->trace_recorder = NULL;
    potr_internal_flow_control_stop(ctx);
    api_context_dispose_resources(ctx);
    potr_internal_handle_end_close(ctx);
    cplat_free(ctx);

    return ret;
}

/* FIN パケットを全パスへ送信する。 */
static void send_fin(potr_context *ctx)
{
    potr_packet fin_pkt;
    potr_internal_packet_session_hdr shdr = {0};
    uint32_t wire_target_seq = 0U;
    uint32_t received_next = 0U;
    int has_data = 0;
    size_t wire_size;
    int i;

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    /*
     * unicast_bidir では、切れ目なく受け取った最後の番号の次を載せる。相手は、FIN を受けた時点で、届いたかどうかを決める。
     * この後に届く DATA は FIN の番号に含まれないため、受信スレッドが動いている間に読んだ番号でよい。
     */
    if (ctx->service.type == POTR_TYPE_UNICAST_BIDIR)
    {
        received_next = (uint32_t)cplat_atomic_load_u64(&ctx->receive_fin_seq, CPLAT_MEMORY_ORDER_ACQUIRE);
    }

    if (potr_internal_packet_build_fin(&fin_pkt, &shdr, received_next) != POTR_OK)
    {
        return;
    }

    /*
     * 現セッションで DATA を送っている場合のみ FIN target を有効化する。
     * ack_num は send_window.next_seq をそのまま運び、0 も通常値として扱う。
     */
    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
    wire_target_seq = ctx->send_window.next_seq;
    has_data = ctx->send_has_data;
    cplat_local_lock_unlock(ctx->send_window_mutex);

    if (has_data)
    {
        fin_pkt.flags |= cplat_hton16(POTR_FLAG_FIN_TARGET_VALID);
        fin_pkt.ack_num = cplat_hton32(wire_target_seq);
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        uint8_t wire_buf[POTR_PACKET_HEADER_SIZE + POTR_CRYPTO_TAG_SIZE];
        int send_result;

        if (ctx->sock[i] == CPLAT_INVALID_SOCKET)
        {
            continue;
        }

        wire_size = sizeof(wire_buf);
        if (potr_internal_packet_seal_for_context(ctx, &ctx->tx_session, &fin_pkt, wire_buf, &wire_size) != POTR_OK)
        {
            return;
        }

        /*
         * FIN は終了の通知であり、届かなくても閉じる処理を続け、相手はヘルス チェックのタイムアウトで切断を検出するため、
         * 戻り値は記録にだけ使う。
         */
        send_result = potr_internal_udp_sendto_fin(ctx, i, wire_buf, wire_size, &ctx->dest_addr[i]);
        potr_internal_trace_point_send(ctx, i, &fin_pkt, wire_buf, wire_size, &ctx->dest_addr[i], send_result, 0);
    }
}

static uint32_t get_fin_target_seq(potr_context *ctx)
{
    uint32_t wire_target_seq;

    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
    wire_target_seq = ctx->send_window.next_seq;
    cplat_local_lock_unlock(ctx->send_window_mutex);

    return wire_target_seq;
}

static int send_tcp_fin(potr_context *ctx, uint32_t fin_target_seq)
{
    potr_packet fin_pkt;
    potr_internal_packet_session_hdr shdr = {0};
    int result;

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    result = potr_internal_packet_build_fin(&fin_pkt, &shdr, 0U);
    if (result != POTR_OK)
    {
        return result;
    }

    fin_pkt.flags |= cplat_hton16(POTR_FLAG_FIN_TARGET_VALID);
    fin_pkt.ack_num = cplat_hton32(fin_target_seq);

    return potr_internal_tcp_send_control_packet(ctx, &fin_pkt);
}

static void reset_tcp_close_wait(potr_context *ctx)
{
    if (ctx->tcp_close_mutex == NULL)
    {
        ctx->tcp_close_waiting_ack = 0;
        ctx->tcp_close_ack_received = 0;
        ctx->tcp_close_wait_target_seq = 0U;
        ctx->tcp_close_ack_seq = 0U;
        return;
    }

    cplat_local_lock_lock(ctx->tcp_close_mutex, cplat_timespan_infinity());
    ctx->tcp_close_waiting_ack = 0;
    ctx->tcp_close_ack_received = 0;
    ctx->tcp_close_wait_target_seq = 0U;
    ctx->tcp_close_ack_seq = 0U;
    cplat_local_lock_unlock(ctx->tcp_close_mutex);
}

static void begin_tcp_close_wait(potr_context *ctx, uint32_t fin_target_seq)
{
    cplat_local_lock_lock(ctx->tcp_close_mutex, cplat_timespan_infinity());
    ctx->tcp_close_waiting_ack = 1;
    ctx->tcp_close_ack_received = 0;
    ctx->tcp_close_wait_target_seq = fin_target_seq;
    ctx->tcp_close_ack_seq = 0U;
    cplat_local_lock_unlock(ctx->tcp_close_mutex);
}

/*
 * FIN_ACK を待つ。相手から期待する FIN_ACK を受けた場合は、*confirmed に 1 を設定して POTR_OK を返す。
 * 全経路が切断された場合は、期限まで待たずに、*confirmed を変えずに POTR_OK を返す。
 * それ以外は *confirmed を変えずに、待機を終えた理由に応じた結果コードを返す。
 */
static int wait_for_tcp_close_ack(potr_context *ctx, int *confirmed)
{
    int result = POTR_OK;
    int wait_result;

    cplat_local_lock_lock(ctx->tcp_close_mutex, cplat_timespan_infinity());

    while (ctx->tcp_close_waiting_ack && !ctx->tcp_close_ack_received)
    {
        int has_deadline = 0;
        cplat_timespan remaining = cplat_timespan_infinity();
        int dl_rc;

        if (cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            break;
        }

        dl_rc = potr_internal_close_remaining(ctx, &has_deadline, &remaining);
        if (dl_rc != POTR_OK)
        {
            result = dl_rc;
            break;
        }

        wait_result = cplat_condvar_wait(ctx->tcp_close_cv, ctx->tcp_close_mutex, remaining);
        if (wait_result != CPLAT_OK && wait_result != CPLAT_ERR_TIMEOUT)
        {
            /* cplat の同期失敗には、porter の分類へ変換できる詳細コードがない。 */
            result = POTR_ERR_UNKNOWN;
            break;
        }
    }

    if (ctx->tcp_close_ack_received)
    {
        *confirmed = 1;
        result = POTR_OK;
    }

    ctx->tcp_close_waiting_ack = 0;
    ctx->tcp_close_ack_received = 0;
    ctx->tcp_close_wait_target_seq = 0U;
    ctx->tcp_close_ack_seq = 0U;
    cplat_local_lock_unlock(ctx->tcp_close_mutex);

    return result;
}

/*
 * TCP の送信側の終了手順 (送信キューの排出、FIN の送信、FIN_ACK の待機) を行う。
 * 相手が FIN_ACK で全データの受信を確認した場合は、*confirmed に 1 を設定する。
 * 手順を終えられない場合は、その理由の結果コードを返す。閉じる関数の戻り値は decide_tcp_close_result() で決める。
 */
static int finish_tcp_send(potr_context *ctx, int *confirmed)
{
    cplat_monotonic_time deadline = ctx->close_deadline_at;
    uint32_t fin_target_seq;
    int result;

    stop_tcp_health_threads(ctx);

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
               "potr_service_close: service_id=%" PRId64 " flushing send queue and sending TCP FIN",
               ctx->service.service_id);
    result = potr_internal_send_queue_wait_drained_until(&ctx->send_queue, deadline);
    if (result != POTR_OK)
    {
        /* 期限切れ: 送信キューを中断して未送信データを破棄し、全世代へ閉じる要求を通知する。 */
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_CANCELED);
        potr_internal_tcp_conn_request_close_all(ctx);
        return result;
    }

    fin_target_seq = get_fin_target_seq(ctx);

    /*
     * 相手の FIN を受理済みの場合と、接続がない場合は、確認を得る相手がないため、FIN の送信と FIN_ACK の待機を行わない。
     * サービス全体の閉塞は、FIN を送って接続を閉じる要求を出し、未送信のデータを捨てた時点で戻る。
     * 接続を閉じる処理が終わる前に呼び出された場合も結果が変わらないように、閉塞中は経路がないものとして扱う。
     */
    if (cplat_atomic_load_i32(&ctx->tcp_peer_fin_received, CPLAT_MEMORY_ORDER_ACQUIRE) != 0 ||
        cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) <= 0 ||
        potr_internal_block_is_service_blocked(ctx))
    {
        reset_tcp_close_wait(ctx);
        return POTR_OK;
    }

    begin_tcp_close_wait(ctx, fin_target_seq);
    result = send_tcp_fin(ctx, fin_target_seq);
    if (result != POTR_OK)
    {
        reset_tcp_close_wait(ctx);
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "potr_service_close: service_id=%" PRId64 " TCP FIN send failed (ret=%d)",
                   ctx->service.service_id, result);
        return result;
    }

    result = wait_for_tcp_close_ack(ctx, confirmed);
    if (result != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "potr_service_close: service_id=%" PRId64 " TCP FIN_ACK wait failed ret=%d", ctx->service.service_id,
                   result);
    }
    else if (*confirmed)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "potr_service_close: service_id=%" PRId64 " TCP FIN_ACK completed",
                   ctx->service.service_id);
    }

    return result;
}

/*
 * 送信が成功を返したデータに、相手へ届いたことを確かめられないものがあるかを返す。
 * 送信スレッドは、エントリの完了と同時に、届いたことを確かめる対象として記録する。送信キューを先に調べることで、
 * 残りがないと判定した後に読む記録には、完了したすべてのデータの結果が反映されている。
 */
static int has_unconfirmed_data(potr_context *ctx)
{
    int has_unsent = potr_internal_send_queue_has_unsent(&ctx->send_queue);
    int is_unconfirmed;

    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
    is_unconfirmed = (cplat_atomic_load_i32(&ctx->has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE) != 0 ||
                      ctx->tcp_has_unconfirmed != 0);
    cplat_local_lock_unlock(ctx->send_window_mutex);

    return has_unsent != 0 || is_unconfirmed;
}

/*
 * DATA を送る役割の TCP について、閉じる関数の戻り値を決める。
 * finish_result は finish_tcp_send() の戻り値、confirmed は相手から期待する FIN_ACK を受けたかである。
 * 相手の確認を得ないまま、いずれかのスレッドが期限で待機または書き込みを打ち切った場合は、失われたデータの有無に
 * よらず、期限の超過とする。打ち切りの後は、送信スレッドの終了と全経路の切断がどの順に進んだかによって
 * finish_result が変わるため、期限で打ち切った記録 (close_timed_out) も調べる。
 */
static int decide_tcp_close_result(potr_context *ctx, int finish_result, int confirmed)
{
    const int is_timed_out = finish_result == POTR_ERR_TIMEOUT ||
                             cplat_atomic_load_i32(&ctx->close_timed_out, CPLAT_MEMORY_ORDER_ACQUIRE) != 0;
    const int is_unconfirmed = has_unconfirmed_data(ctx);

    if (is_unconfirmed)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "potr_service_close: service_id=%" PRId64 " TCP close with unconfirmed data",
                   ctx->service.service_id);
    }

    if (!confirmed && is_timed_out)
    {
        return POTR_ERR_TIMEOUT;
    }

    if (finish_result == POTR_ERR_UNKNOWN)
    {
        /* 同期の失敗など、porter の内部の異常である。 */
        return finish_result;
    }

    return is_unconfirmed ? POTR_ERR_DISCONNECTED : POTR_OK;
}

static void stop_tcp_health_threads(potr_context *ctx)
{
    int i;

    for (i = 0; i < ctx->n_path; i++)
    {
        potr_internal_tcp_health_thread_stop(ctx, i);
    }
}

static int close_impl(potr_context *handle)
{
    potr_context *ctx = (potr_context *)handle;
    int confirms_delivery;
    int ret = POTR_OK;

    if (ctx == NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_service_close: handle is NULL");
        return POTR_ERR_INVALID_ARGUMENT;
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "potr_service_close: service_id=%" PRId64 " closing", ctx->service.service_id);
    cplat_atomic_store_i32(&ctx->close_requested, 1, CPLAT_MEMORY_ORDER_RELEASE);

    /* handle_begin_close を経ずに呼ばれた場合も含め、以後は記録による送出の抑制を行わない。 */
    potr_internal_trace_recorder_begin_close(ctx->trace_recorder);

    /* TCP: 接続管理スレッドを停止する (send/recv/health スレッドは connect スレッド内で停止)。 */
    if (is_tcp_type(ctx->service.type))
    {
        /* handle_begin_close を経ずに呼ばれた場合も含め、期限と新規公開停止を保証する。 */
        cplat_atomic_store_i32(&ctx->tcp_publish_stopped, 1, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_close_deadline_publish(ctx);
        potr_internal_tcp_connect_prep_stop(ctx);

        if (type_sends_tcp_data(ctx->service.type, ctx->role))
        {
            int confirmed = 0;

            /* 受付済みの API の回収で期限に達した場合は、送信キューを中断済みのため、送信の完了を待たない。 */
            if (cplat_atomic_load_i32(&ctx->close_timed_out, CPLAT_MEMORY_ORDER_ACQUIRE) == 0 &&
                cplat_atomic_load_i32(&ctx->send_thread_running, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
            {
                ret = finish_tcp_send(ctx, &confirmed);
            }

            ret = decide_tcp_close_result(ctx, ret, confirmed);
        }

        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "potr_service_close: service_id=%" PRId64 " stopping connect thread (TCP)", ctx->service.service_id);
        potr_internal_connect_thread_stop(ctx);

        /*
         * 送信キューと TCP 同期資源の破棄は、通知スレッドの停止 (potr_internal_notify_stop) と
         * フロー制御停止の後に api_context_dispose_resources() で行う。
         */
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "potr_service_close: service closed (TCP)");

        return ret;
    }

    confirms_delivery = type_confirms_udp_delivery(ctx->service.type, ctx->role) && ctx->send_thread != NULL;

    /*
     * 非 TCP: 送信キューを出し切る (送信者のみ)。再送を行う種別では、相手が最後まで受け取ったことも確かめる。
     * 終わるまで、受信スレッドとヘルス チェック スレッドを動かし続ける。受信を止めると、再送の要求と、受け取りの通知を受けられない。
     * 双方向の UDP の相手は、DATA の受信を生存の確認に使わない。先に PING を止めると、送信の速さの制限などで出し切るまでに
     * 時間がかかる場合に、相手が切断と判定し、残りのデータが失われるためである。
     */
    if (ctx->send_thread != NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_service_close: service_id=%" PRId64 " flushing send queue",
                   ctx->service.service_id);

        if (confirms_delivery)
        {
            /* handle_begin_close を経ずに呼ばれた場合も含め、期限を保証する。 */
            potr_internal_close_deadline_publish(ctx);
            api_confirm_udp_delivery(ctx);
        }
        else
        {
            potr_internal_send_queue_wait_drained(&ctx->send_queue);
        }
    }

    /* FIN の後に PING が届かないよう、FIN の前にヘルス チェック スレッドを停止する (同期資源は共通解放まで維持する)。 */
    if (ctx->health_thread[0] != NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_service_close: service_id=%" PRId64 " stopping health thread",
                   ctx->service.service_id);

        potr_internal_health_thread_stop(ctx);
    }

    /* FIN の後に KEY が届かないよう、FIN の前にグループ鍵を替えるスレッドを停止する。 */
    potr_internal_group_key_renewal_stop(ctx);

    /* 相手へ終了を通知する (送信者のみ)。 */
    if (ctx->send_thread != NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_service_close: service_id=%" PRId64 " sending FIN",
                   ctx->service.service_id);

        if (ctx->is_multi_peer)
        {
            /* N:1: 受信スレッドが参照するピア テーブルを保持したまま全アクティブ ピアへ FIN を送信する。 */
            potr_internal_peer_table_send_fin(ctx);
        }
        else
        {
            /* 1:1: 単一宛先へ FIN を送信する。 */
            send_fin(ctx);
        }
    }

    if (ctx->recv_thread[0] != NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_service_close: service_id=%" PRId64 " stopping recv thread",
                   ctx->service.service_id);

        potr_internal_comm_recv_thread_stop(ctx);
    }

    if (ctx->send_thread != NULL)
    {
        potr_internal_send_thread_stop(ctx);
    }

    if (confirms_delivery)
    {
        ret = api_decide_udp_close_result(ctx);
    }

    /*
     * UDP のマルチキャスト グループ離脱、watch の detach、socket の close、cancel と同期資源の破棄は、
     * 通知スレッド (フロー制御解除送信を含む) の終了後に api_context_dispose_resources() で行う。
     */
    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "potr_service_close: service closed");

    return ret;
}
