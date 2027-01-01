/**
 *******************************************************************************
 *  @file           potr_connect_thread.c
 *  @brief          TCP 接続を管理するスレッドを実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/23
 *  @version        1.0.0
 *
 *  SENDER: TCP connect/reconnect ループを管理するスレッドです。\n
 *  RECEIVER: TCP accept ループを管理するスレッドです。\n
 *  接続確立後、送受信・ヘルス チェック スレッドを起動し、\n
 *  recv スレッドが切断を検知して終了するまで待機してから再接続サイクルへ移行します。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/crt/stdlib.h>
#include <cplat/runtime/memory_lock.h>
#include <stdlib.h>
#include <inttypes.h>
#include <string.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>

#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_delivery.h>
#include <porter/potr_path_event.h>
#include <porter/protocol/packet.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/protocol/window.h>
#include <porter/infra/potr_trace.h>
#include <porter/infra/potr_result.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/trace/trace_point.h>
#include <porter/thread/potr_connect_thread.h>
#include <porter/thread/potr_connected_threads.h>
#include <porter/thread/potr_recv_thread.h>
#include <porter/thread/potr_send_thread.h>
#include <porter/thread/potr_health_thread.h>
#include <cplat/clock/timespan.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include "thread_recv_validate.h"
#include "thread_connect_prepare.h"

static void sync_tcp_service_path_state_locked(potr_context *ctx);
static void set_tcp_path_ping_state(potr_context *ctx, int path_idx, potr_ping_state next_state);
static int publish_tcp_conn(potr_context *ctx, int path_idx, cplat_socket sock, cplat_socket_watch *watch,
                            uint64_t *generation_out);
static void close_unpublished_tcp_conn(cplat_socket sock, cplat_socket_watch *watch);
static int tcp_flow_control_refused(potr_context *ctx);
static void reconnect_wait(potr_context *ctx, int path_idx, cplat_timespan wait);
static void join_recv_thread(potr_context *ctx, int path_idx);
static void reset_connection_state(potr_context *ctx);
static void end_send_connection_locked(potr_context *ctx);
static void end_tcp_connection_locked(potr_context *ctx);
static void leave_tcp_connection(potr_context *ctx);
static int is_tcp_connection_ending(potr_context *ctx);
static void lock_recv_after_ending_connection(potr_context *ctx, int path_idx);
static int start_connected_threads(potr_context *ctx, int path_idx, uint64_t generation);
static void stop_connected_threads(potr_context *ctx, int path_idx, uint64_t generation);
static void wait_path_unblocked(potr_context *ctx, int path_idx);
static int wait_reconnect_after_block(potr_context *ctx, int path_idx);
static void sender_connect_loop(potr_context *ctx, int path_idx);
static void receiver_accept_loop(potr_context *ctx, int path_idx);
static void connect_thread_func(void *arg);
static void dispose_connect_resources(potr_context *ctx);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_connect_thread_start(potr_context *ctx)
{
    int i;

    if (ctx == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (ctx->role == POTR_ROLE_RECEIVER)
    {
        if (cplat_local_lock_create(&ctx->session_establish_mutex) != CPLAT_OK)
        {
            /* 同期資源生成 API は詳細原因を提供しない */
            return POTR_ERR_UNKNOWN;
        }

        for (i = 0; i < ctx->n_path; i++)
        {
            ctx->tcp_first_pkt_len[i] = 0;
            ctx->tcp_first_pkt_buf[i] = (uint8_t *)cplat_malloc(POTR_PACKET_HEADER_SIZE + ctx->recv_payload_capacity);
            if (ctx->tcp_first_pkt_buf[i] == NULL)
            {
                dispose_connect_resources(ctx);
                return POTR_ERR_OUT_OF_MEMORY;
            }
        }
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        cplat_atomic_store_i32(&ctx->connect_thread_running[i], 1, CPLAT_MEMORY_ORDER_RELEASE);
        ctx->connect_args[i].ctx = ctx;
        ctx->connect_args[i].path_idx = i;

        if (cplat_thread_create(&ctx->connect_thread[i], connect_thread_func, &ctx->connect_args[i]) != CPLAT_OK)
        {
            cplat_atomic_store_i32(&ctx->connect_thread_running[i], 0, CPLAT_MEMORY_ORDER_RELEASE);

            /* FIN 手順を実行せず、起動成功分の終了待ち後に準備資源を回収する。 */
            potr_internal_connect_thread_stop(ctx);

            /* スレッド生成 API は詳細原因を提供しない。 */
            return POTR_ERR_UNKNOWN;
        }
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_connect_thread_stop(potr_context *ctx)
{
    int i;
    int has_threads = 0;

    if (ctx == NULL)
    {
        return;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        if (ctx->connect_thread[i] != NULL)
        {
            has_threads = 1;
        }

        cplat_atomic_store_i32(&ctx->connect_thread_running[i], 0, CPLAT_MEMORY_ORDER_RELEASE);
    }

    if (has_threads)
    {
        cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());
        cplat_condvar_broadcast(ctx->tcp_state_cv);
        cplat_condvar_broadcast(ctx->tcp_ended_cv);
        cplat_local_lock_unlock(ctx->tcp_state_mutex);

        /*
         * 管理用 cancel と全公開世代の cancel を通知して待機を解除する。
         * リスナー ソケットと接続ソケットは、接続管理スレッドの終了待ちより前に閉じない。
         * see: https://learn.microsoft.com/en-us/windows/win32/api/winsock/nf-winsock-closesocket
         */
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

        potr_internal_tcp_conn_request_close_all(ctx);

        for (i = 0; i < ctx->n_path; i++)
        {
            if (ctx->connect_thread[i] != NULL)
            {
                cplat_thread_join(ctx->connect_thread[i], cplat_timespan_infinity());
                ctx->connect_thread[i] = NULL;
            }
        }
    }

    /* connect が生成した従属スレッドも、所有ハンドルが残っていれば回収する。 */
    for (i = 0; i < ctx->n_path; i++)
    {
        potr_internal_tcp_recv_thread_stop(ctx, i);
        potr_internal_tcp_health_thread_stop(ctx, i);
    }

    potr_internal_send_thread_stop(ctx);
    dispose_connect_resources(ctx);
}

/*
 * TCP 各パスの最新状態を取得してサービス経路状態へ同期し、経路イベントを発行する。
 * 呼び出し元は tcp_state_mutex を取得済みであること。
 */
static void sync_tcp_service_path_state_locked(potr_context *ctx)
{
    int next_states[POTR_MAX_PATH];
    potr_internal_prepared_path_events prepared;

    potr_internal_copy_tcp_path_states(ctx, next_states);
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
    potr_internal_sync_service_path_state_locked(ctx, next_states, &prepared);
    potr_internal_emit_service_path_events_locked(ctx, &prepared);
    cplat_local_lock_unlock(ctx->callback_mutex);
}

/* 指定パスの PING 受信状態を更新し、状態が変化した場合はヘルス スレッド全件へ起床シグナルを送る。 */
static void set_tcp_path_ping_state(potr_context *ctx, int path_idx, potr_ping_state next_state)
{
    if (cplat_atomic_load_u8(&ctx->path_ping_state[path_idx], CPLAT_MEMORY_ORDER_RELAXED) == (uint8_t)next_state)
    {
        return;
    }

    cplat_atomic_store_u8(&ctx->path_ping_state[path_idx], (uint8_t)next_state, CPLAT_MEMORY_ORDER_RELAXED);
    potr_internal_tcp_health_thread_wake_all(ctx);
}

/*
 * 新しい TCP 接続世代の解除オブジェクトを生成し、寿命管理用ロックの下で世代・ソケット・watch・cancel を一組で公開する。
 * サービス終了開始後 (tcp_publish_stopped != 0) は公開を拒否して POTR_ERR_CANCELED を返す。
 * 経路を閉塞している場合は公開を拒否して POTR_ERR_BLOCKED を返す。閉塞の処理は、記録を加えてから公開済みの接続を閉じるため、
 * 同じロックの下で確かめれば、閉塞と同時に進んだ接続が残ることはない。
 * 失敗時は生成した cancel を破棄し、sock / watch の解放は呼び出し元が行う。
 */
static int publish_tcp_conn(potr_context *ctx, int path_idx, cplat_socket sock, cplat_socket_watch *watch,
                            uint64_t *generation_out)
{
    cplat_socket_wait_cancel *conn_cancel = NULL;
    cplat_error detail;
    int cancel_rc;
    uint64_t generation;

    *generation_out = 0U;

    cplat_error_clear(&detail);
    cancel_rc = cplat_socket_wait_cancel_create(&conn_cancel, &detail);
    if (cancel_rc != CPLAT_OK)
    {
        return potr_internal_result_from_socket_result(cancel_rc, &detail);
    }

    cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[path_idx], cplat_timespan_infinity());

    if (cplat_atomic_load_i32(&ctx->tcp_publish_stopped, CPLAT_MEMORY_ORDER_ACQUIRE) != 0 ||
        cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[path_idx]);
        cplat_socket_wait_cancel_dispose(conn_cancel);
        return POTR_ERR_CANCELED;
    }

    if ((potr_internal_block_service_paths(ctx) & (1U << path_idx)) != 0U)
    {
        cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[path_idx]);
        cplat_socket_wait_cancel_dispose(conn_cancel);
        return POTR_ERR_BLOCKED;
    }

    ctx->tcp_next_generation[path_idx]++;

    if (ctx->tcp_next_generation[path_idx] == 0U)
    {
        ctx->tcp_next_generation[path_idx] = 1U;
    }

    generation = ctx->tcp_next_generation[path_idx];

    ctx->tcp_conn_fd[path_idx] = sock;
    ctx->tcp_conn_watch[path_idx] = watch;
    ctx->tcp_conn_cancel[path_idx] = conn_cancel;
    ctx->tcp_conn_generation[path_idx] = generation;
    ctx->tcp_conn_closing[path_idx] = 0;
    ctx->tcp_ping_announced[path_idx] = 0;

    cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[path_idx]);

    *generation_out = generation;

    return POTR_OK;
}

/* 公開前のソケットと watch を、このスレッド自身が detach・close する。 */
static void close_unpublished_tcp_conn(cplat_socket sock, cplat_socket_watch *watch)
{
    if (watch != NULL)
    {
        cplat_socket_watch_detach(watch);
    }

    if (sock != CPLAT_INVALID_SOCKET)
    {
        cplat_socket_close(sock);
    }
}

/* 通知キューの容量超過で切断した相手との接続を、まだ確立しない状態かどうかを返す。TCP は相手が 1 つである。 */
static int tcp_flow_control_refused(potr_context *ctx)
{
    cplat_utc_time unused_session_ts = {0};

    return potr_internal_flow_control_refused(ctx, POTR_PEER_NA, 0U, &unused_session_ts);
}

/*
 * 再接続待機: 設定した時間幅の経過または停止シグナルまで待つ。
 * 待機の失敗は ERROR のトレースへ出し、呼び出し元へ通知しない (呼び出し元は再接続へ進む)。
 */
static void reconnect_wait(potr_context *ctx, int path_idx, cplat_timespan wait)
{
    int wait_result = CPLAT_OK;

    cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());

    if (cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        wait_result = cplat_condvar_wait(ctx->tcp_state_cv, ctx->tcp_state_mutex, wait);
    }

    cplat_local_lock_unlock(ctx->tcp_state_mutex);

    if (wait_result != CPLAT_OK && wait_result != CPLAT_ERR_TIMEOUT)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "connect_thread[service_id=%" PRId64 " path=%d]: reconnect wait failed (result=%d)",
                   ctx->service.service_id, path_idx, wait_result);
    }
}

/*
 * recv スレッド [path_idx] の自然終了を待機してハンドルを解放する。
 * TCP 接続断後 recv スレッドが自然終了する設計のため、ソケットはクローズしない。
 */
static void join_recv_thread(potr_context *ctx, int path_idx)
{
    if (ctx->recv_thread[path_idx] != NULL)
    {
        cplat_thread_join(ctx->recv_thread[path_idx], cplat_timespan_infinity());
        ctx->recv_thread[path_idx] = NULL;
    }
}

/*
 * 接続確立前のコンテキスト状態をリセットする。
 * フラグメント バッファーや peer_session 状態をクリアする。
 * TCP v2 マルチパスでは send_window 通番と health_alive は保持する
 * (部分切断・再接続時のセッション継続のため)。
 * 呼び出し前提: tcp_recv_mutex を取得済みであること。
 */
static void reset_connection_state(potr_context *ctx)
{
    uint32_t next_seq;

    ctx->peer_session_known = 0;
    ctx->frag_buf_size = 0;
    ctx->frag_packet_count = 0U;
    ctx->frag_compressed = 0;
    ctx->pending_fin = 0;
    ctx->tcp_recv_data_dropped = 0;
    ctx->tcp_recv_start_checked = 0;
    ctx->tcp_peer_waits_fin_ack = 0;
    cplat_atomic_store_i32(&ctx->tcp_peer_fin_received, 0, CPLAT_MEMORY_ORDER_RELEASE);

    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
    next_seq = ctx->send_window.next_seq;
    cplat_local_lock_unlock(ctx->send_window_mutex);

    /* 初回 DATA の採用では通知を取り消さないため、接続の公開前に未通知と要求なしへ戻す。 */
    cplat_local_lock_lock(ctx->flow_limit_mutex, cplat_timespan_infinity());
    (void)potr_internal_atomic_optional_monotonic_time_store(&ctx->flow_first_limit_at,
                                                             potr_internal_optional_monotonic_time_none());
    potr_internal_flow_control_request_set_locked(ctx, potr_internal_optional_monotonic_time_none(), 0U);
    cplat_atomic_store_u64(&ctx->flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED | (uint64_t)next_seq,
                           CPLAT_MEMORY_ORDER_RELEASE);
    cplat_local_lock_unlock(ctx->flow_limit_mutex);
}

/*
 * 接続の終わりとして、送信側の状態を次の接続のために作り直す。接続の番号を増やし、送信ウィンドウの通番を 0 に戻し、
 * 送信キューに登録済みのデータを破棄の対象とする。届いたことを確かめていないデータがあれば、確かめられなくなったと記録する。
 * 送信スレッドは、同じ send_window_mutex の下で破棄の対象かを確かめてから書き込む。このため、切れた接続のデータを、
 * 次の接続の通番で送ることはない。
 * 呼び出し元は tcp_recv_mutex と send_window_mutex を保持する。
 */
static void end_send_connection_locked(potr_context *ctx)
{
    ctx->tcp_connection_number++;

    if (ctx->tcp_has_unconfirmed != 0)
    {
        ctx->tcp_has_unconfirmed = 0;
        potr_internal_mark_undelivered(ctx);
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "connect_thread[service_id=%" PRId64 "]: TCP connection lost with unconfirmed data",
                   ctx->service.service_id);
    }

    ctx->send_window.next_seq = 0U;
    ctx->send_window.base_seq = 0U;
    ctx->send_window.base_index = 0U;
    ctx->send_has_data = 0;

    if (ctx->send_window.valid != NULL)
    {
        memset(ctx->send_window.valid, 0, (size_t)ctx->send_window.window_size * sizeof(uint8_t));
    }

    potr_internal_send_queue_end_connection(&ctx->send_queue);
}

/*
 * 最後の経路が切れたときに、有効な経路の数を 0 にし、すべての状態を次の接続のために作り直す。
 * 呼び出し元は tcp_recv_mutex と tcp_state_mutex を保持する。次の接続の鍵の確立と公開は tcp_recv_mutex の下で行うため、
 * 作り直しが済むまで始まらない。
 * 共有送信スレッドと送信キューは再接続に備えて維持する。
 */
static void end_tcp_connection_locked(potr_context *ctx)
{
    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());

    cplat_atomic_store_i32(&ctx->tcp_active_paths, 0, CPLAT_MEMORY_ORDER_RELEASE);
    end_send_connection_locked(ctx);

    if (ctx->service.auth == POTR_AUTH_CERT)
    {
        cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
        potr_internal_certificate_state_dispose(&ctx->certificate);
        cplat_local_lock_unlock(ctx->certificate_mutex);
    }

    cplat_local_lock_unlock(ctx->send_window_mutex);

    ctx->peer_session_known = 0;
    memset(&ctx->replay_window, 0, sizeof(ctx->replay_window));
    ctx->frag_buf_size = 0;
    ctx->frag_packet_count = 0U;
    ctx->frag_compressed = 0;
    ctx->pending_fin = 0;

    /* 送信ウィンドウのロックを解放してから、通知と状態のリセットを直列化する。 */
    cplat_local_lock_lock(ctx->flow_limit_mutex, cplat_timespan_infinity());
    (void)potr_internal_atomic_optional_monotonic_time_store(&ctx->flow_first_limit_at,
                                                             potr_internal_optional_monotonic_time_none());
    potr_internal_flow_control_request_set_locked(ctx, potr_internal_optional_monotonic_time_none(), 0U);
    cplat_atomic_store_u64(&ctx->flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_local_lock_unlock(ctx->flow_limit_mutex);

    memset((void *)ctx->remote_path_ping_state, 0, sizeof(ctx->remote_path_ping_state));
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
    memset(ctx->path_logical_alive, 0, sizeof(ctx->path_logical_alive));
    memset(&ctx->path_group_state, 0, sizeof(ctx->path_group_state));
    cplat_atomic_store_i32(&ctx->health_alive, 0, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_local_lock_unlock(ctx->callback_mutex);
    ctx->tcp_accepted_session_known = 0;
}

/*
 * 接続を解放した 1 つの経路を、有効な経路の数から除く。最後の経路の場合は、同じロックの区間で接続の終わりを確定する。
 * 数を 0 にしてから状態を作り直すまでの間に、別の経路がつながると、切れた接続の状態が次の接続に残るためである。
 * ロック順は tcp_recv_mutex -> tcp_state_mutex -> send_window_mutex とする。
 */
static void leave_tcp_connection(potr_context *ctx)
{
    int is_ended;

    cplat_local_lock_lock(ctx->tcp_recv_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());

    is_ended = (cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) <= 1);

    if (is_ended)
    {
        end_tcp_connection_locked(ctx);

        /*
         * 接続の終わりを待つ、ほかの経路の接続管理スレッドを起床させる。
         * tcp_state_cv を使うと、つなぎ直すまでの間隔を待つスレッドも起床し、間隔が短くなる。
         */
        cplat_condvar_broadcast(ctx->tcp_ended_cv);
    }
    else
    {
        (void)cplat_atomic_fetch_sub_i32(&ctx->tcp_active_paths, 1, CPLAT_MEMORY_ORDER_ACQ_REL);
    }

    cplat_local_lock_unlock(ctx->tcp_state_mutex);
    cplat_local_lock_unlock(ctx->tcp_recv_mutex);

    if (is_ended && ctx->tcp_close_mutex != NULL && ctx->tcp_close_cv != NULL)
    {
        /* close の FIN_ACK 待機中に全経路が切断された場合、待機スレッドを起床させる。 */
        cplat_local_lock_lock(ctx->tcp_close_mutex, cplat_timespan_infinity());
        cplat_condvar_broadcast(ctx->tcp_close_cv);
        cplat_local_lock_unlock(ctx->tcp_close_mutex);
    }
}

/*
 * 有効な経路のすべてが閉じる途中で、いまの接続が終わるのを待つだけかを返す。
 * 呼び出し元は tcp_recv_mutex と tcp_state_mutex を保持する。
 */
static int is_tcp_connection_ending(potr_context *ctx)
{
    int i;

    if (cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) <= 0)
    {
        return 0;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        int is_open;

        if (ctx->tcp_lifecycle_mutex[i] == NULL)
        {
            continue;
        }

        cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[i], cplat_timespan_infinity());
        is_open = (ctx->tcp_conn_generation[i] != 0U && ctx->tcp_conn_closing[i] == 0);
        cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[i]);

        if (is_open)
        {
            return 0;
        }
    }

    return 1;
}

/*
 * 新しくつながった経路を加えるために、tcp_recv_mutex を取得する。
 * 閉じる途中の経路だけが残っている場合は、接続の終わりが確定するまで待つ。先に加えると、自局は前の接続の続きの番号を使い、
 * すでに切断と判断した相手と番号が合わなくなるためである。サービス全体の閉塞の後に、すぐ解除した場合が該当する。
 * 閉じる途中の経路は必ず leave_tcp_connection() に至るため、待機は終わる。停止を求められた場合も戻る。
 */
static void lock_recv_after_ending_connection(potr_context *ctx, int path_idx)
{
    for (;;)
    {
        cplat_local_lock_lock(ctx->tcp_recv_mutex, cplat_timespan_infinity());
        cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());

        if (cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) == 0 ||
            is_tcp_connection_ending(ctx) == 0)
        {
            cplat_local_lock_unlock(ctx->tcp_state_mutex);
            return;
        }

        /* 接続の終わりの処理は tcp_recv_mutex を取得するため、待つ間は保持しない。 */
        cplat_local_lock_unlock(ctx->tcp_recv_mutex);
        cplat_condvar_wait(ctx->tcp_ended_cv, ctx->tcp_state_mutex, cplat_timespan_infinity());
        cplat_local_lock_unlock(ctx->tcp_state_mutex);
    }
}

/*
 * 接続確立後に依存スレッドを起動する (path ごと)。
 * SENDER および TCP_BIDIR RECEIVER: 最初に接続した path が、全 path で共有する send スレッドを 1 回だけ起動する。
 * 各 path で recv スレッドと health スレッドを起動 (全ロール共通)。
 * 失敗時は、この path の起動済みスレッドを停止して、失敗した処理の結果コードを返す。send スレッドは停止しない。
 */
static int start_connected_threads(potr_context *ctx, int path_idx, uint64_t generation)
{
    /*
     * キューの shutdown は待機解除だけであり、再初期化は不要である。
     * 共有送信スレッドと API が参照するキューを再接続時も維持する。
     */
    const potr_internal_connected_threads_ops ops = {potr_internal_send_thread_start,
                                                     potr_internal_tcp_recv_thread_start,
                                                     potr_internal_tcp_health_thread_start,
                                                     potr_internal_tcp_conn_request_close,
                                                     join_recv_thread,
                                                     potr_internal_tcp_health_thread_stop,
                                                     potr_internal_tcp_conn_release,
                                                     set_tcp_path_ping_state};

    return potr_internal_start_connected_threads(ctx, path_idx, generation, &ops);
}

/*
 * 接続断後に依存スレッドを停止し、対象世代を解放する (path ごと)。
 * 呼び出し前提: join_recv_thread(path_idx) 完了済み (recv スレッドは終了している)。
 * 注意: 送信スレッドは共有のため、potr_internal_connect_thread_stop で全 path join 後に停止する。
 * 相手が閉じるまで読む接続では、ソケットがまだ開いている。呼び出し元は、leave_tcp_connection() の後に
 * potr_internal_tcp_conn_drain() を呼び出す。切断の通知と、待っている送信の結果を遅らせないためである。
 */
static void stop_connected_threads(potr_context *ctx, int path_idx, uint64_t generation)
{
    /* 対象世代の解除通知を発行し、health スレッドを終了待ちしてから世代を解放する。 */
    potr_internal_tcp_conn_request_close(ctx, path_idx, generation);
    potr_internal_tcp_health_thread_stop(ctx, path_idx);
    potr_internal_tcp_conn_release(ctx, path_idx, generation);
}

/*
 * 経路を閉塞している間、接続を始めずに待つ。閉塞の解除と停止のどちらかで戻る。
 * 戻った後の接続の試みは、それまでの閉塞に対する 1 回の試みを兼ねるため、閉塞の印を消す。
 */
static void wait_path_unblocked(potr_context *ctx, int path_idx)
{
    const uint32_t path_bit = 1U << path_idx;

    cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());

    while ((potr_internal_block_service_paths(ctx) & path_bit) != 0U &&
           cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        cplat_condvar_wait(ctx->tcp_state_cv, ctx->tcp_state_mutex, cplat_timespan_infinity());
    }

    potr_internal_block_take_pending(ctx, path_bit);
    cplat_local_lock_unlock(ctx->tcp_state_mutex);
}

/*
 * 再接続を行わずに接続ループを終えた経路で、閉塞と、その解除を待つ。
 * 再接続を無効にしたサービスでも、閉塞を解除した後に 1 回接続を試みるためである。
 * 接続を試みる場合は 1、スレッドを終える場合は 0 を返す。
 */
static int wait_reconnect_after_block(potr_context *ctx, int path_idx)
{
    const uint32_t path_bit = 1U << path_idx;
    int is_running;

    cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());

    for (;;)
    {
        is_running = cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) != 0 &&
                     cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) == POTR_OK;

        if (is_running == 0 ||
            ((cplat_atomic_load_u32(&ctx->block.pending_paths, CPLAT_MEMORY_ORDER_ACQUIRE) & path_bit) != 0U &&
             (potr_internal_block_service_paths(ctx) & path_bit) == 0U))
        {
            break;
        }

        cplat_condvar_wait(ctx->tcp_state_cv, ctx->tcp_state_mutex, cplat_timespan_infinity());
    }

    cplat_local_lock_unlock(ctx->tcp_state_mutex);

    return is_running;
}

/* SENDER 用接続ループ (path ごと) */
static void sender_connect_loop(potr_context *ctx, int path_idx)
{
    while (cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) != 0 &&
           cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) == POTR_OK)
    {
        cplat_socket sock;
        cplat_socket_watch *watch = NULL;
        uint64_t generation = 0U;
        int active_count;
        int publish_result;

        wait_path_unblocked(ctx, path_idx);

        if (cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            break;
        }

        /*
         * 通知キューの容量超過で切断した後は、占有量が解除のしきい値を下回るまで再接続しない。
         * 再接続すると、次の DATA で再び容量を超え、接続と切断の通知が繰り返されるためである。
         */
        if (tcp_flow_control_refused(ctx) != 0)
        {
            reconnect_wait(ctx, path_idx, ctx->flow_control_config.request_interval);
            continue;
        }

        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "connect_thread[service_id=%" PRId64 " path=%d]: connecting to %s:%u ...",
                   ctx->service.service_id, path_idx, ctx->service.dst_addr[path_idx], (unsigned)ctx->service.dst_port);

        sock = thread_connect_with_timeout(ctx, path_idx, ctx->tcp_connect_cancel[path_idx], &watch);

        if (sock == CPLAT_INVALID_SOCKET)
        {
            if (cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
            {
                break;
            }

            if (ctx->service.reconnect_interval.control != POTR_TIME_CONTROL_VALUE ||
                cplat_timespan_is_zero(ctx->service.reconnect_interval.value))
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                           "connect_thread[service_id=%" PRId64 " path=%d]: connect failed, "
                           "no reconnect (reconnect disabled)",
                           ctx->service.service_id, path_idx);
                break;
            }

            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                       "connect_thread[service_id=%" PRId64 " path=%d]: connect failed, "
                       "retrying after the configured interval",
                       ctx->service.service_id, path_idx);

            reconnect_wait(ctx, path_idx, ctx->service.reconnect_interval.value);
            continue;
        }

        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "connect_thread[service_id=%" PRId64 " path=%d]: TCP connected",
                   ctx->service.service_id, path_idx);

        cplat_monotonic_time connected_time;

        lock_recv_after_ending_connection(ctx, path_idx);

        if (potr_internal_certificate_connect(ctx, sock, watch, ctx->tcp_connect_cancel[path_idx], path_idx, NULL,
                                              NULL) != POTR_OK)
        {
            cplat_local_lock_unlock(ctx->tcp_recv_mutex);
            close_unpublished_tcp_conn(sock, watch);

            if (cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
            {
                break;
            }

            if (ctx->service.reconnect_interval.control != POTR_TIME_CONTROL_VALUE ||
                cplat_timespan_is_zero(ctx->service.reconnect_interval.value))
            {
                break;
            }

            reconnect_wait(ctx, path_idx, ctx->service.reconnect_interval.value);
            continue;
        }

        if (cplat_monotonic_time_now(&connected_time) != CPLAT_OK)
        {
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
            cplat_local_lock_unlock(ctx->tcp_recv_mutex);
            close_unpublished_tcp_conn(sock, watch);
            return;
        }

        publish_result = publish_tcp_conn(ctx, path_idx, sock, watch, &generation);
        if (publish_result != POTR_OK)
        {
            cplat_local_lock_unlock(ctx->tcp_recv_mutex);
            close_unpublished_tcp_conn(sock, watch);

            if (publish_result == POTR_ERR_BLOCKED)
            {
                continue;
            }

            break;
        }

        /* 0→1 の初期化を完了してから接続を公開する。 */
        cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());
        active_count = cplat_atomic_fetch_add_i32(&ctx->tcp_active_paths, 1, CPLAT_MEMORY_ORDER_ACQ_REL) + 1;
        if (active_count == 1)
        {
            reset_connection_state(ctx);
        }

        potr_internal_optional_monotonic_time_set(&ctx->tcp_last_ping_recv_at[path_idx], connected_time);
        cplat_local_lock_unlock(ctx->tcp_state_mutex);
        cplat_local_lock_unlock(ctx->tcp_recv_mutex);

        if (start_connected_threads(ctx, path_idx, generation) != POTR_OK)
        {
            /* start_connected_threads() の巻き戻しで既に世代を解放済み。有効な経路の数だけを戻す。 */
            leave_tcp_connection(ctx);
            potr_internal_tcp_conn_drain(ctx, path_idx);

            if (cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
            {
                break;
            }

            if (ctx->service.reconnect_interval.control != POTR_TIME_CONTROL_VALUE ||
                cplat_timespan_is_zero(ctx->service.reconnect_interval.value))
            {
                break;
            }

            reconnect_wait(ctx, path_idx, ctx->service.reconnect_interval.value);
            continue;
        }

        /* recv スレッドが接続断を検知して自然終了するまで待機する。 */
        join_recv_thread(ctx, path_idx);

        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "connect_thread[service_id=%" PRId64 " path=%d]: TCP disconnected",
                   ctx->service.service_id, path_idx);

        stop_connected_threads(ctx, path_idx, generation);

        cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());
        set_tcp_path_ping_state(ctx, path_idx, POTR_PING_STATE_UNDEFINED);
        sync_tcp_service_path_state_locked(ctx);
        cplat_local_lock_unlock(ctx->tcp_state_mutex);

        leave_tcp_connection(ctx);
        potr_internal_tcp_conn_drain(ctx, path_idx);

        if (cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            break;
        }

        if (ctx->service.reconnect_interval.control != POTR_TIME_CONTROL_VALUE ||
            cplat_timespan_is_zero(ctx->service.reconnect_interval.value))
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                       "connect_thread[service_id=%" PRId64 " path=%d]: no reconnect "
                       "(reconnect disabled)",
                       ctx->service.service_id, path_idx);
            break;
        }

        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "connect_thread[service_id=%" PRId64 " path=%d]: waiting before reconnect", ctx->service.service_id,
                   path_idx);

        reconnect_wait(ctx, path_idx, ctx->service.reconnect_interval.value);
    }
}

/*
 * RECEIVER 用 accept ループ (path ごと)
 *
 * [セッション層対称化]
 * accept() 直後に最初の 1 パケットを先読みし session_id を取得する。
 * session_establish_mutex 下で ctx の既知セッションと比較し、以下の 3 ケースを判別する。
 *   TCP_SESSION_NEW  : 新セッション (初回 or SENDER 再起動)
 *  → 他 path の既存接続に切断シグナルを送信してから新規セッションを開始する。
 *   TCP_SESSION_SAME : 同一セッションの追加パス (マルチパス)
 *  → reset_connection_state() を呼び出さずにパスを追加する。
 *   TCP_SESSION_OLD  : 旧セッション (再送や遅延パケット等)
 *  → コネクションを閉じてループ先頭へ戻る。
 * 先読みパケットは tcp_first_pkt_buf/len に保存し、recv スレッドが起動直後に処理する。
 */
static void receiver_accept_loop(potr_context *ctx, int path_idx)
{
    /* TCP health timeout を 3 倍し、disabled の場合は既定値 (POTR_DEFAULT_TCP_FIRST_PKT_TIMEOUT_MS) を使う。 */
    cplat_timespan default_first_pkt_timeout = cplat_timespan_zero();
    cplat_timespan first_pkt_timeout;

    (void)cplat_timespan_from_milliseconds((int64_t)POTR_DEFAULT_TCP_FIRST_PKT_TIMEOUT_MS, &default_first_pkt_timeout);
    first_pkt_timeout = default_first_pkt_timeout;

    if (ctx->global.tcp_health_timeout.control == POTR_TIME_CONTROL_VALUE &&
        !cplat_timespan_is_zero(ctx->global.tcp_health_timeout.value))
    {
        cplat_timespan scaled_timeout;

        if (cplat_timespan_add(&ctx->global.tcp_health_timeout.value, &ctx->global.tcp_health_timeout.value,
                               &scaled_timeout) == CPLAT_OK &&
            cplat_timespan_add(&scaled_timeout, &ctx->global.tcp_health_timeout.value, &first_pkt_timeout) != CPLAT_OK)
        {
            first_pkt_timeout = default_first_pkt_timeout;
        }
    }

    while (cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) != 0 &&
           cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) == POTR_OK)
    {
        cplat_socket conn = CPLAT_INVALID_SOCKET;
        cplat_socket_watch *watch = NULL;
        uint64_t generation = 0U;
        cplat_ipv4_endpoint peer_addr = {0};
        int active_count;
        char peer_addr_str[CPLAT_IPV4_ADDR_TEXT_SIZE];
        cplat_error detail;
        tcp_session_cmp session_result;
        potr_packet pkt; /* 先読みした最初のパケット */
        unsigned char ready = 0U;
        int wait_rc;
        int accept_rc;
        int publish_result;

        if (ctx->tcp_listen_watch[path_idx] == NULL || ctx->tcp_listen_sock[path_idx] == CPLAT_INVALID_SOCKET)
        {
            break;
        }

        cplat_error_clear(&detail);
        wait_rc = cplat_socket_watch_wait_readable_multi(&ctx->tcp_listen_watch[path_idx], 1U,
                                                         ctx->tcp_connect_cancel[path_idx], cplat_timespan_infinity(),
                                                         &ready, &detail);
        if (wait_rc == CPLAT_ERR_CANCELED)
        {
            break;
        }

        if (wait_rc != CPLAT_OK)
        {
            if (cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
            {
                break;
            }

            POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail,
                                      "connect_thread[service_id=%" PRId64 " path=%d]: listen wait failed (rc=%d)",
                                      ctx->service.service_id, path_idx, wait_rc);
            break;
        }

        cplat_error_clear(&detail);
        accept_rc = cplat_socket_accept(ctx->tcp_listen_sock[path_idx], &peer_addr, &conn, &detail);
        if (accept_rc == CPLAT_ERR_WOULD_BLOCK)
        {
            continue;
        }

        if (accept_rc != CPLAT_OK)
        {
            if (cplat_atomic_load_i32(&ctx->connect_thread_running[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
            {
                break;
            }

            /* 一時的なエラー: ループを継続する。 */
            POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_VERBOSE, &detail,
                                      "connect_thread[service_id=%" PRId64 " path=%d]: accept() error, retrying",
                                      ctx->service.service_id, path_idx);
            continue;
        }

        /*
         * 接続の相手を、通信記録の記録点が読める形で保持する。
         * この経路の前の接続のスレッドは終了済みのため、公開の前に書き換えてよい。
         */
        potr_internal_trace_point_set_tcp_peer(ctx, path_idx, &peer_addr);

        /*
         * cplat_socket_accept() が返すソケットは両 OS で未登録・ブロッキングのため、
         * 通信 (先読み、認証、公開) より前に watch へ登録する。
         * see: https://man7.org/linux/man-pages/man2/accept.2.html
         * see: https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsaeventselect
         */
        cplat_error_clear(&detail);

        if (cplat_socket_watch_attach(conn, &watch, &detail) != CPLAT_OK)
        {
            POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail,
                                      "connect_thread[service_id=%" PRId64 " path=%d]: accepted watch_attach failed",
                                      ctx->service.service_id, path_idx);
            cplat_socket_close(conn);
            continue;
        }

        /*
         * 受け付け済みのソケットの経路であり、Windows のソケットの初期化は成功済みである。宛先は
         * CPLAT_IPV4_ADDR_TEXT_SIZE の大きさで、inet_ntop の失敗の条件 (未対応のアドレス ファミリー、容量不足) にも
         * 当たらないため、戻り値は明示的に破棄する。
         * see: https://pubs.opengroup.org/onlinepubs/9799919799/functions/inet_ntop.html
         */
        (void)cplat_ipv4_to_string(peer_addr.address, peer_addr_str, sizeof(peer_addr_str), NULL);

        /* 接続元フィルター: src_addr[path_idx] / src_port が指定されていれば一致確認する。 */
        {
            int filtered = !thread_connect_peer_allowed(ctx, path_idx, &peer_addr);
            if (filtered)
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                           "connect_thread[service_id=%" PRId64 " path=%d]: rejected connection"
                           " from %s:%u (src filter)",
                           ctx->service.service_id, path_idx, peer_addr_str, (unsigned)cplat_ntoh16(peer_addr.port));
                close_unpublished_tcp_conn(conn, watch);
                continue;
            }
        }

        if ((potr_internal_block_service_paths(ctx) & (1U << path_idx)) != 0U)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                       "connect_thread[service_id=%" PRId64 " path=%d]: rejected connection from %s:%u (blocked)",
                       ctx->service.service_id, path_idx, peer_addr_str, (unsigned)cplat_ntoh16(peer_addr.port));
            close_unpublished_tcp_conn(conn, watch);
            continue;
        }

        /*
         * 通知キューの容量超過で切断した後は、占有量が解除のしきい値を下回るまで接続を確立しない。
         * 受け付けた接続を直ちに閉じ、相手の再接続を待つ。
         */
        if (tcp_flow_control_refused(ctx) != 0)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                       "connect_thread[service_id=%" PRId64 " path=%d]: rejected connection"
                       " from %s:%u (notification capacity exceeded)",
                       ctx->service.service_id, path_idx, peer_addr_str, (unsigned)cplat_ntoh16(peer_addr.port));
            close_unpublished_tcp_conn(conn, watch);
            continue;
        }

        /*
         * 最初のパケットと TLS より前に、受け入れたソケットの Nagle を抑止する。
         * 継承には依存せず、受け入れた接続ごとに設定する。
         * 失敗しても受け入れは続ける。この設定は送信の遅れを縮めるためのもので、データの整合や認証は変えない。
         * see: https://man7.org/linux/man-pages/man7/tcp.7.html
         * see: https://learn.microsoft.com/en-us/windows/win32/winsock/ipproto-tcp-socket-options
         */
        if (cplat_socket_set_nodelay(conn, 1, &detail) != CPLAT_OK)
        {
            POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_WARNING, &detail,
                                      "connect_thread[service_id=%" PRId64 " path=%d]: TCP_NODELAY failed",
                                      ctx->service.service_id, path_idx);
        }

        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "connect_thread[service_id=%" PRId64 " path=%d]: TCP accepted from %s:%u",
                   ctx->service.service_id, path_idx, peer_addr_str, (unsigned)cplat_ntoh16(peer_addr.port));

        /* ── セッション判定: 最初の 1 パケットを先読みして session_id を取得する ── */
        {
            size_t pkt_len = 0;
            int first_discard = (int)POTR_TRACE_RESULT_OK;
            int r;

            r = thread_connect_read_first_packet(
                conn, watch, ctx->tcp_connect_cancel[path_idx], ctx->tcp_first_pkt_buf[path_idx],
                POTR_PACKET_HEADER_SIZE + ctx->recv_payload_capacity, &pkt_len, first_pkt_timeout);
            if (r != POTR_OK)
            {
                if (r == POTR_ERR_PROTOCOL && pkt_len != POTR_PACKET_HEADER_SIZE)
                {
                    POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                               "connect_thread[service_id=%" PRId64 " path=%d]: "
                               "unsupported protocol version, disconnecting",
                               ctx->service.service_id, path_idx);
                }
                else
                {
                    /* タイムアウト、解除、EOF、エラー、または長さ超過 */
                    POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                               "connect_thread[service_id=%" PRId64 " path=%d]: "
                               "first packet read failed (r=%d), closing",
                               ctx->service.service_id, path_idx, r);
                }

                if (r == POTR_ERR_PROTOCOL && pkt_len == POTR_PACKET_HEADER_SIZE)
                {
                    potr_internal_recv_report_oversized(ctx, path_idx, ctx->tcp_first_pkt_buf[path_idx], NULL);
                }

                close_unpublished_tcp_conn(conn, watch);

                if (r == POTR_ERR_CANCELED)
                {
                    break;
                }

                continue;
            }

            if (potr_internal_packet_parse(&pkt, ctx->tcp_first_pkt_buf[path_idx], pkt_len) != POTR_OK)
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                           "connect_thread[service_id=%" PRId64 " path=%d]: "
                           "first packet parse failed, closing",
                           ctx->service.service_id, path_idx);
                potr_internal_trace_point_recv(ctx, path_idx, ctx->tcp_first_pkt_buf[path_idx], pkt_len, NULL, NULL,
                                               (int)POTR_TRACE_DISCARD_MALFORMED);
                close_unpublished_tcp_conn(conn, watch);
                continue;
            }

            cplat_monotonic_time connected_time;

            cplat_local_lock_lock(ctx->session_establish_mutex, cplat_timespan_infinity());
            lock_recv_after_ending_connection(ctx, path_idx);

            if (ctx->service.auth == POTR_AUTH_CERT && pkt.flags == POTR_FLAG_HANDSHAKE)
            {
                int cert_rc = potr_internal_certificate_connect(ctx, conn, watch, ctx->tcp_connect_cancel[path_idx],
                                                                path_idx, &pkt, ctx->tcp_first_pkt_buf[path_idx]);
                int first_rc = cert_rc;

                if (first_rc == POTR_OK)
                {
                    first_rc = thread_connect_read_first_packet(
                        conn, watch, ctx->tcp_connect_cancel[path_idx], ctx->tcp_first_pkt_buf[path_idx],
                        POTR_PACKET_HEADER_SIZE + ctx->recv_payload_capacity, &pkt_len, first_pkt_timeout);

                    if (first_rc == POTR_ERR_PROTOCOL && pkt_len == POTR_PACKET_HEADER_SIZE)
                    {
                        potr_internal_recv_report_oversized(ctx, path_idx, ctx->tcp_first_pkt_buf[path_idx], NULL);
                    }
                }

                if (first_rc == POTR_OK &&
                    potr_internal_packet_parse(&pkt, ctx->tcp_first_pkt_buf[path_idx], pkt_len) != POTR_OK)
                {
                    potr_internal_trace_point_recv(ctx, path_idx, ctx->tcp_first_pkt_buf[path_idx], pkt_len, NULL, NULL,
                                                   (int)POTR_TRACE_DISCARD_MALFORMED);
                    first_rc = POTR_ERR_PROTOCOL;
                }

                if (first_rc != POTR_OK)
                {
                    cplat_local_lock_unlock(ctx->tcp_recv_mutex);
                    cplat_local_lock_unlock(ctx->session_establish_mutex);
                    close_unpublished_tcp_conn(conn, watch);

                    if (cert_rc == POTR_ERR_CANCELED)
                    {
                        break;
                    }

                    continue;
                }
            }

            if (cplat_monotonic_time_now(&connected_time) != CPLAT_OK)
            {
                potr_internal_trace_point_recv(ctx, path_idx, ctx->tcp_first_pkt_buf[path_idx], pkt_len, &pkt, NULL,
                                               (int)POTR_TRACE_DISCARD_RESOURCE);
                cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
                potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
                cplat_local_lock_unlock(ctx->tcp_recv_mutex);
                cplat_local_lock_unlock(ctx->session_establish_mutex);
                close_unpublished_tcp_conn(conn, watch);
                return;
            }

            /*
             * 最初のフレームは、採用した場合は受信スレッドが処理する時点で記録する。
             * このスレッドは、受信スレッドへ渡せずに破棄する場合だけ、理由とともに記録する。
             */
            if (pkt.service_id != ctx->service.service_id)
            {
                first_discard = (int)POTR_TRACE_DISCARD_SERVICE_MISMATCH;
            }
            else
            {
                int auth_result = thread_recv_authenticate_packet(ctx, &pkt, ctx->tcp_first_pkt_buf[path_idx],
                                                                  "tcp_accept", path_idx);

                if (auth_result != POTR_OK)
                {
                    first_discard = thread_recv_authentication_discard_reason(&pkt, auth_result);
                }
            }

            if (first_discard != (int)POTR_TRACE_RESULT_OK)
            {
                potr_internal_trace_point_recv(ctx, path_idx, ctx->tcp_first_pkt_buf[path_idx], pkt_len, &pkt, NULL,
                                               first_discard);
                cplat_local_lock_unlock(ctx->tcp_recv_mutex);
                cplat_local_lock_unlock(ctx->session_establish_mutex);
                close_unpublished_tcp_conn(conn, watch);
                continue;
            }

            /*
             * 送信側は、すべての経路が切れるたびに、番号を 0 から付け直す。ほかに有効な経路がないのに途中の番号から始まる
             * 接続は、受信側だけが、すべての経路が切れたと判断した場合の、前の接続の続きである。抜けたデータがあるため
             * 受け入れない。送信側も切断と判断し、0 からつなぎ直す。
             */
            if (cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) == 0 &&
                (pkt.flags & (POTR_FLAG_PING | POTR_FLAG_DATA)) != 0U && pkt.seq_num != 0U)
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                           "connect_thread[service_id=%" PRId64 " path=%d]: "
                           "connection does not start from seq=0 (seq=%u), closing",
                           ctx->service.service_id, path_idx, (unsigned)pkt.seq_num);
                potr_internal_trace_point_recv(ctx, path_idx, ctx->tcp_first_pkt_buf[path_idx], pkt_len, &pkt, NULL,
                                               (int)POTR_TRACE_DISCARD_SESSION);
                cplat_local_lock_unlock(ctx->tcp_recv_mutex);
                cplat_local_lock_unlock(ctx->session_establish_mutex);
                close_unpublished_tcp_conn(conn, watch);
                continue;
            }

            session_result = thread_connect_session_compare(ctx, &pkt);

            if (session_result == TCP_SESSION_OLD)
            {
                /* 旧セッション: 拒否する。 */
                POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                           "connect_thread[service_id=%" PRId64 " path=%d]: "
                           "old session rejected (known_id=%u pkt_id=%u)",
                           ctx->service.service_id, path_idx, ctx->tcp_accepted_session_id, pkt.session_id);
                potr_internal_trace_point_recv(ctx, path_idx, ctx->tcp_first_pkt_buf[path_idx], pkt_len, &pkt, NULL,
                                               (int)POTR_TRACE_DISCARD_SESSION);
                cplat_local_lock_unlock(ctx->tcp_recv_mutex);
                cplat_local_lock_unlock(ctx->session_establish_mutex);
                close_unpublished_tcp_conn(conn, watch);
                continue;
            }

            if (ctx->service.encrypt_enabled && !ctx->tcp_accepted_session_known)
            {
                potr_internal_replay_window_prepare(&ctx->replay_window, &pkt);
            }

            if (thread_recv_replay_packet(&ctx->replay_window, &pkt, ctx->tcp_first_pkt_buf[path_idx]) != POTR_OK)
            {
                potr_internal_trace_point_recv(ctx, path_idx, ctx->tcp_first_pkt_buf[path_idx], pkt_len, &pkt, NULL,
                                               (int)POTR_TRACE_DISCARD_REPLAY);
                cplat_local_lock_unlock(ctx->tcp_recv_mutex);
                cplat_local_lock_unlock(ctx->session_establish_mutex);
                close_unpublished_tcp_conn(conn, watch);
                continue;
            }

            if (session_result == TCP_SESSION_NEW)
            {
                /*
                 * 新セッション: 他 path の既存世代へ閉じる要求だけを発行する。
                 * 他経路のソケットは直接閉じず、各経路の接続管理スレッドが該当世代を回収する。
                 */
                int k;

                for (k = 0; k < ctx->n_path; k++)
                {
                    uint64_t other_gen = 0U;

                    if (k == path_idx)
                    {
                        continue;
                    }

                    if (ctx->tcp_lifecycle_mutex[k] != NULL)
                    {
                        cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[k], cplat_timespan_infinity());
                        other_gen = ctx->tcp_conn_generation[k];
                        cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[k]);
                    }

                    if (other_gen != 0U)
                    {
                        potr_internal_tcp_conn_request_close(ctx, k, other_gen);
                    }
                }

                if (cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
                {
                    /*
                     * 前のセッションの経路が残っているため、有効な経路の数が 0 になるのを待たずに、前の接続を終える。
                     * 送信側の状態を引き継ぐと、新しい相手へ、前の接続の続きの番号で送ることになるためである。
                     * 残っている経路は閉じる要求を出した後であり、この後のデータが書かれることはない。
                     */
                    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
                    end_send_connection_locked(ctx);
                    cplat_local_lock_unlock(ctx->send_window_mutex);
                }

                reset_connection_state(ctx); /* peer_session_known = 0, frag_buf_size = 0 */
                ctx->tcp_accepted_session_id = pkt.session_id;
                session_ts_from_hdr(pkt.session_tv_sec, pkt.session_tv_nsec, &ctx->tcp_accepted_session_ts);
                ctx->tcp_accepted_session_known = 1;

                /* 最初のパケットを受信スレッドが処理する前に、ほかの経路が途中の番号を受けることがあるため、ここで記録する。 */
                ctx->tcp_recv_start_checked =
                    ((pkt.flags & (POTR_FLAG_PING | POTR_FLAG_DATA)) != 0U && pkt.seq_num == 0U);
            }

            /* TCP_SESSION_SAME の場合は reset 不要 (セッション継続)。 */

            publish_result = publish_tcp_conn(ctx, path_idx, conn, watch, &generation);
            if (publish_result != POTR_OK)
            {
                int publish_discard = (int)POTR_TRACE_DISCARD_RESOURCE;

                if (publish_result == POTR_ERR_BLOCKED)
                {
                    publish_discard = (int)POTR_TRACE_DISCARD_BLOCKED;
                }

                potr_internal_trace_point_recv(ctx, path_idx, ctx->tcp_first_pkt_buf[path_idx], pkt_len, &pkt, NULL,
                                               publish_discard);
                cplat_local_lock_unlock(ctx->tcp_recv_mutex);
                cplat_local_lock_unlock(ctx->session_establish_mutex);
                close_unpublished_tcp_conn(conn, watch);

                if (publish_result == POTR_ERR_BLOCKED)
                {
                    continue;
                }

                break;
            }

            cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());
            active_count = cplat_atomic_fetch_add_i32(&ctx->tcp_active_paths, 1, CPLAT_MEMORY_ORDER_ACQ_REL) + 1;
            if (active_count == 1)
            {
                cplat_atomic_store_i32(&ctx->tcp_peer_fin_received, 0, CPLAT_MEMORY_ORDER_RELEASE);
            }

            potr_internal_optional_monotonic_time_set(&ctx->tcp_last_ping_recv_at[path_idx], connected_time);
            ctx->tcp_first_pkt_len[path_idx] = pkt_len; /* 先読みバッファー有効化 */

            cplat_local_lock_unlock(ctx->tcp_state_mutex);
            cplat_local_lock_unlock(ctx->tcp_recv_mutex);
        }

        /* ── セッション判定ここまで ── */

        if (start_connected_threads(ctx, path_idx, generation) != POTR_OK)
        {
            /* start_connected_threads() の巻き戻しで既に世代を解放済み。重複解放しない。 */
            leave_tcp_connection(ctx);

            /* 受信スレッドは、開始していないか、終了を待ち終えている。処理しなかった場合だけ、ここで記録する。 */
            if (ctx->tcp_first_pkt_len[path_idx] > 0)
            {
                potr_internal_trace_point_recv(ctx, path_idx, ctx->tcp_first_pkt_buf[path_idx],
                                               ctx->tcp_first_pkt_len[path_idx], &pkt, NULL,
                                               (int)POTR_TRACE_DISCARD_RESOURCE);
            }

            ctx->tcp_first_pkt_len[path_idx] = 0; /* 先読みバッファーを無効化 */
            cplat_local_lock_unlock(ctx->session_establish_mutex);
            potr_internal_tcp_conn_drain(ctx, path_idx);
            continue;
        }

        cplat_local_lock_unlock(ctx->session_establish_mutex);

        /* recv スレッドが接続断を検知して自然終了するまで待機する。 */
        join_recv_thread(ctx, path_idx);

        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "connect_thread[service_id=%" PRId64 " path=%d]: TCP connection closed",
                   ctx->service.service_id, path_idx);

        stop_connected_threads(ctx, path_idx, generation);

        cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());
        set_tcp_path_ping_state(ctx, path_idx, POTR_PING_STATE_UNDEFINED);
        sync_tcp_service_path_state_locked(ctx);
        cplat_local_lock_unlock(ctx->tcp_state_mutex);

        /* 先読みバッファーをクリアする (recv スレッドが未処理のまま終了した場合の安全策)。 */
        ctx->tcp_first_pkt_len[path_idx] = 0;

        leave_tcp_connection(ctx);
        potr_internal_tcp_conn_drain(ctx, path_idx);

        /* ループ継続: 次の accept へ進む。 */
    }
}

/* 接続管理スレッド本体 (potr_internal_path_thread_arg* を受け取り、path ごとに動作) */
static void connect_thread_func(void *arg)
{
    potr_internal_path_thread_arg *carg = (potr_internal_path_thread_arg *)arg;
    potr_context *ctx = carg->ctx;
    int path_idx = carg->path_idx;
    const char *role_str;
    const char *type_str;

    if (ctx->role == POTR_ROLE_SENDER)
    {
        role_str = "SENDER";
    }
    else
    {
        role_str = "RECEIVER";
    }

    if (ctx->service.type == POTR_TYPE_TCP_BIDIR)
    {
        type_str = "TCP_BIDIR";
    }
    else
    {
        type_str = "TCP";
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "connect_thread[service_id=%" PRId64 " path=%d]: started (role=%s type=%s)",
               ctx->service.service_id, path_idx, role_str, type_str);

    if (ctx->role == POTR_ROLE_SENDER)
    {
        do
        {
            sender_connect_loop(ctx, path_idx);
        } while (wait_reconnect_after_block(ctx, path_idx) != 0);
    }
    else
    {
        receiver_accept_loop(ctx, path_idx);
    }

    cplat_atomic_store_i32(&ctx->connect_thread_running[path_idx], 0, CPLAT_MEMORY_ORDER_RELEASE);

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "connect_thread[service_id=%" PRId64 " path=%d]: exited",
               ctx->service.service_id, path_idx);

    return;
}

/* 全 connect スレッドが使用を終えた受信者用準備資源を回収する。 */
static void dispose_connect_resources(potr_context *ctx)
{
    int i;

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx->tcp_first_pkt_len[i] = 0;

        if (ctx->tcp_first_pkt_buf[i] != NULL)
        {
            cplat_secure_zero(ctx->tcp_first_pkt_buf[i], POTR_PACKET_HEADER_SIZE + ctx->recv_payload_capacity);
            cplat_free(ctx->tcp_first_pkt_buf[i]);
            ctx->tcp_first_pkt_buf[i] = NULL;
        }
    }

    if (ctx->session_establish_mutex != NULL)
    {
        cplat_local_lock_dispose(ctx->session_establish_mutex);
        ctx->session_establish_mutex = NULL;
    }
}
