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

#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <cplat/runtime/memory_lock.h>
#include <porter/infra/potr_trace.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/infra/potr_tcp_control.h>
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
static uint32_t get_fin_target_seq(potr_context *ctx, int *has_data);
static int send_tcp_fin(potr_context *ctx, uint32_t fin_target_seq);
static void reset_tcp_close_wait(potr_context *ctx);
static void begin_tcp_close_wait(potr_context *ctx, uint32_t fin_target_seq);
static int resolve_tcp_close_after_peer_fin(const potr_context *ctx);
static int wait_for_tcp_close_ack(potr_context *ctx, int has_data);
static void stop_tcp_health_threads(potr_context *ctx);
static void signal_tcp_connect_prep_stop(potr_context *ctx);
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
    int has_data = 0;
    size_t wire_size;
    int i;

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    if (potr_internal_packet_build_fin(&fin_pkt, &shdr) != POTR_OK)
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
        send_result = potr_internal_udp_sendto(ctx, i, wire_buf, wire_size, &ctx->dest_addr[i], NULL);
        potr_internal_trace_point_send(ctx, i, &fin_pkt, wire_buf, wire_size, &ctx->dest_addr[i], send_result, 0);
    }
}

static uint32_t get_fin_target_seq(potr_context *ctx, int *has_data)
{
    uint32_t wire_target_seq;

    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
    wire_target_seq = ctx->send_window.next_seq;

    if (has_data != NULL)
    {
        *has_data = ctx->send_has_data;
    }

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

    result = potr_internal_packet_build_fin(&fin_pkt, &shdr);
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
 * 相手の FIN 受理後に FIN_ACK なしで終了する場合の戻り値を判定する。
 * 相手の FIN_ACK より後に DATA を書き込んでいなければ POTR_OK、書き込んでいれば POTR_ERR_DISCONNECTED を返す。
 */
static int resolve_tcp_close_after_peer_fin(const potr_context *ctx)
{
    if (cplat_atomic_load_i32(&ctx->tcp_sent_after_peer_fin, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        return POTR_ERR_DISCONNECTED;
    }

    return POTR_OK;
}

static int wait_for_tcp_close_ack(potr_context *ctx, int has_data)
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

        dl_rc = potr_internal_tcp_close_remaining(ctx, &has_deadline, &remaining);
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

    if (ctx->tcp_close_waiting_ack && !ctx->tcp_close_ack_received)
    {
        if (cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            /*
             * 待機中に全経路が切断された場合は、タイムアウトまで待たずに結果を確定する。
             * 相手の FIN を受理済みなら FIN_ACK 後に書いた DATA の有無 (tcp_sent_after_peer_fin) で判定し、
             * 未受理なら現セッションの送信済みデータ有無 (has_data) で判定する。
             */
            int peer_fin = cplat_atomic_load_i32(&ctx->tcp_peer_fin_received, CPLAT_MEMORY_ORDER_ACQUIRE);
            if (peer_fin != 0)
            {
                result = resolve_tcp_close_after_peer_fin(ctx);
            }
            else if (!has_data)
            {
                result = POTR_OK;
            }
            else
            {
                result = POTR_ERR_DISCONNECTED;
            }
        }
        else if (result == POTR_OK)
        {
            result = POTR_ERR_TIMEOUT;
        }
    }

    ctx->tcp_close_waiting_ack = 0;
    ctx->tcp_close_ack_received = 0;
    ctx->tcp_close_wait_target_seq = 0U;
    ctx->tcp_close_ack_seq = 0U;
    cplat_local_lock_unlock(ctx->tcp_close_mutex);

    return result;
}

static void stop_tcp_health_threads(potr_context *ctx)
{
    int i;

    for (i = 0; i < ctx->n_path; i++)
    {
        potr_internal_tcp_health_thread_stop(ctx, i);
    }
}

/* 公開前の接続準備・accept・再接続待機を解除する (公開済み世代は FIN 手順のため維持する)。 */
static void signal_tcp_connect_prep_stop(potr_context *ctx)
{
    int i;

    for (i = 0; i < ctx->n_path; i++)
    {
        if (ctx->tcp_connect_cancel[i] != NULL)
        {
            /*
             * 有効な cancel オブジェクトへの通知は必ず CPLAT_OK を返し、OS 通知失敗時も
             * 待機側が最大 50 [ms] の内部間隔で解除を検出するため、戻り値は明示的に破棄する。
             */
            (void)cplat_socket_wait_cancel_signal(ctx->tcp_connect_cancel[i], NULL);
        }
    }

    if (ctx->tcp_state_mutex != NULL && ctx->tcp_state_cv != NULL)
    {
        cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());
        cplat_condvar_broadcast(ctx->tcp_state_cv);
        cplat_local_lock_unlock(ctx->tcp_state_mutex);
    }
}

static int close_impl(potr_context *handle)
{
    potr_context *ctx = (potr_context *)handle;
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
        potr_internal_tcp_close_deadline_publish(ctx);
        signal_tcp_connect_prep_stop(ctx);

        if (cplat_atomic_load_i32(&ctx->send_thread_running, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            uint32_t fin_target_seq;
            int has_data = 0;

            stop_tcp_health_threads(ctx);

            if (cplat_atomic_load_i32(&ctx->tcp_close_timed_out, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
            {
                /* 受付済み API 回収の段階で既に期限超過済み。キューは中断済み、全世代へ閉じる要求済み。 */
                ret = POTR_ERR_TIMEOUT;
            }
            else
            {
                cplat_monotonic_time deadline;
                int drain_ret;

                cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());
                deadline = ctx->tcp_close_deadline_at;
                cplat_local_lock_unlock(ctx->tcp_state_mutex);

                POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                           "potr_service_close: service_id=%" PRId64 " flushing send queue and sending TCP FIN",
                           ctx->service.service_id);
                drain_ret = potr_internal_send_queue_wait_drained_until(&ctx->send_queue, deadline);
                if (drain_ret != POTR_OK)
                {
                    /* 期限切れ: 送信キューを中断して未送信データを破棄し、全世代へ閉じる要求を通知する。 */
                    potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_TIMEOUT);
                    potr_internal_tcp_conn_request_close_all(ctx);
                    ret = drain_ret;
                }
                else
                {
                    /* send_has_data は送信スレッドが send_window_mutex の下で更新するため、同じロックの下で読む。 */
                    fin_target_seq = get_fin_target_seq(ctx, &has_data);

                    if (cplat_atomic_load_i32(&ctx->tcp_peer_fin_received, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
                    {
                        /*
                         * 相手端の FIN を受理済みなら、FIN 送信と FIN_ACK 待機を行わず、
                         * 相手の FIN_ACK より後に DATA を書いたか (tcp_sent_after_peer_fin) で結果を確定する。
                         */
                        reset_tcp_close_wait(ctx);
                        ret = resolve_tcp_close_after_peer_fin(ctx);
                        if (ret != POTR_OK)
                        {
                            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                                       "potr_service_close: service_id=%" PRId64
                                       " TCP close after peer FIN with sent data",
                                       ctx->service.service_id);
                        }
                    }
                    else if (cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) > 0)
                    {
                        int close_result;

                        begin_tcp_close_wait(ctx, fin_target_seq);
                        close_result = send_tcp_fin(ctx, fin_target_seq);
                        if (close_result != POTR_OK)
                        {
                            reset_tcp_close_wait(ctx);

                            if (cplat_atomic_load_i32(&ctx->tcp_peer_fin_received, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
                            {
                                ret = resolve_tcp_close_after_peer_fin(ctx);
                                if (ret != POTR_OK)
                                {
                                    POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                                               "potr_service_close: service_id=%" PRId64
                                               " TCP close after peer FIN with sent data",
                                               ctx->service.service_id);
                                }
                            }
                            else
                            {
                                POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                                           "potr_service_close: service_id=%" PRId64 " TCP FIN send failed (ret=%d)",
                                           ctx->service.service_id, close_result);
                                ret = close_result;
                            }
                        }
                        else
                        {
                            close_result = wait_for_tcp_close_ack(ctx, has_data);
                            if (close_result != POTR_OK)
                            {
                                POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                                           "potr_service_close: service_id=%" PRId64 " TCP FIN_ACK wait failed ret=%d",
                                           ctx->service.service_id, close_result);
                                ret = close_result;
                            }
                            else
                            {
                                POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                                           "potr_service_close: service_id=%" PRId64 " TCP FIN_ACK completed",
                                           ctx->service.service_id);
                            }
                        }
                    }
                    else if (has_data)
                    {
                        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                                   "potr_service_close: service_id=%" PRId64 " TCP close without active path",
                                   ctx->service.service_id);
                        ret = POTR_ERR_DISCONNECTED;
                    }
                    else
                    {
                        reset_tcp_close_wait(ctx);
                    }
                }
            }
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

    /* 非 TCP: ヘルス チェック スレッドを停止する (送信者のみ。同期資源は共通解放まで維持する)。 */
    if (ctx->health_thread[0] != NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_service_close: service_id=%" PRId64 " stopping health thread",
                   ctx->service.service_id);

        potr_internal_health_thread_stop(ctx);
    }

    /* 送信スレッドを停止する (送信者のみ)。 */
    if (ctx->send_thread != NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "potr_service_close: service_id=%" PRId64 " flushing send queue and sending FIN",
                   ctx->service.service_id);
        potr_internal_send_queue_wait_drained(&ctx->send_queue);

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

        /*
         * recv_thread は NACK 処理で send_window_mutex を参照する。
         * send_thread_stop() が send_window_mutex を破棄する前に停止する必要がある。
         */
        if (ctx->recv_thread[0] != NULL)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_service_close: service_id=%" PRId64 " stopping recv thread",
                       ctx->service.service_id);

            potr_internal_comm_recv_thread_stop(ctx);
        }

        potr_internal_send_thread_stop(ctx);
    }

    /* 送信スレッド未起動の受信専用サービスではここで受信スレッドを停止する。 */
    if (ctx->recv_thread[0] != NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_service_close: service_id=%" PRId64 " stopping recv thread",
                   ctx->service.service_id);

        potr_internal_comm_recv_thread_stop(ctx);
    }

    /*
     * UDP のマルチキャスト グループ離脱、watch の detach、socket の close、cancel と同期資源の破棄は、
     * 通知スレッド (フロー制御解除送信を含む) の終了後に api_context_dispose_resources() で行う。
     */
    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "potr_service_close: service closed");

    return POTR_OK;
}
