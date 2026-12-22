/**
 *******************************************************************************
 *  @file           potr_connected_threads.c
 *  @brief          接続確立後のスレッドを起動する helper を実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/04/17
 *  @version        1.0.0
 *
 *  send / recv / health スレッドの起動順序、bootstrap PING 送信、
 *  途中失敗時の rollback を所有権ベースで制御します。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <inttypes.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>

#include <porter/infra/potr_trace.h>
#include <porter/thread/potr_health_thread.h>
#include <porter/thread/potr_connected_threads.h>

static int start_shared_send_thread(potr_context *ctx, const potr_internal_connected_threads_ops *ops);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_start_connected_threads(potr_context *ctx, int path_idx, uint64_t generation,
                                          const potr_internal_connected_threads_ops *ops)
{
    int result;

    if (ctx == NULL || ops == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /* DATA を送る側 (SENDER または TCP_BIDIR) では、最初に接続した path が送信スレッドを起動する。 */
    if (type_sends_tcp_data(ctx->service.type, ctx->role))
    {
        result = start_shared_send_thread(ctx, ops);
        if (result != POTR_OK)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "connect_thread[service_id=%" PRId64 "]: send_thread_start failed (path=%d)",
                       ctx->service.service_id, path_idx);
            ops->request_close(ctx, path_idx, generation);
            ops->release_conn(ctx, path_idx, generation);
            return result;
        }
    }

    /*
     * recv スレッドは accept 時に先読みした PING を起動直後に処理し、経路状態を NORMAL にする。
     * 起動後に初期化すると、その NORMAL を上書きして経路を切断扱いにするため、起動前に初期化する。
     */
    ops->set_path_ping_state(ctx, path_idx, POTR_PING_STATE_UNDEFINED);

    /*
     * 以降の失敗では、この path の接続とスレッドだけを巻き戻す。
     * 送信スレッドは、起動した直後からほかの path が使用するため、この呼び出しで起動した場合も停止しない。
     */

    /* 受信スレッドを起動する。失敗時は閉じる要求を発行してから世代を解放する。 */
    result = ops->recv_start(ctx, path_idx);
    if (result != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "connect_thread[service_id=%" PRId64 "]: potr_internal_tcp_recv_thread_start failed"
                   " (path=%d)",
                   ctx->service.service_id, path_idx);
        ops->request_close(ctx, path_idx, generation);
        ops->release_conn(ctx, path_idx, generation);

        return result;
    }

    /* 初回 PING (bootstrap PING) を送信する。失敗時は閉じる要求、受信 join の後に世代を解放する。 */
    result = potr_internal_tcp_send_ping_now(ctx, path_idx);
    if (result != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "connect_thread[service_id=%" PRId64 "]: bootstrap TCP PING failed"
                   " (path=%d)",
                   ctx->service.service_id, path_idx);
        ops->request_close(ctx, path_idx, generation);
        ops->join_recv(ctx, path_idx);
        ops->release_conn(ctx, path_idx, generation);

        return result;
    }

    /* ヘルス スレッドを起動する。失敗時は閉じる要求、受信 join の後に世代を解放する。 */
    result = ops->health_start(ctx, path_idx);
    if (result != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "connect_thread[service_id=%" PRId64 "]: tcp_health_thread_start failed"
                   " (path=%d)",
                   ctx->service.service_id, path_idx);
        ops->request_close(ctx, path_idx, generation);
        ops->join_recv(ctx, path_idx);
        ops->release_conn(ctx, path_idx, generation);

        return result;
    }

    return POTR_OK;
}

/*
 * 送信スレッドを、サービスで 1 回だけ起動する。起動済みの場合は POTR_OK を返す。
 * 送信スレッドは全 path で共有し、各 path の接続管理スレッドが同時に呼び出す。このため、起動済みかどうかの確認と起動を
 * tcp_state_mutex の下で一度に行う。起動に失敗した場合は、次に呼び出した path が改めて起動する。
 * 起動済みかどうかは、ハンドルで判定する。異常で送信を中断したスレッドは終了して send_thread_running を 0 に戻すが、
 * ハンドルは閉じる処理が終了待ちするまで残るためである。
 */
static int start_shared_send_thread(potr_context *ctx, const potr_internal_connected_threads_ops *ops)
{
    int result = POTR_OK;

    cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());

    if (ctx->send_thread == NULL)
    {
        result = ops->send_start(ctx);
    }

    cplat_local_lock_unlock(ctx->tcp_state_mutex);

    return result;
}
