/**
 *******************************************************************************
 *  @file           potr_connected_threads.h
 *  @brief          接続確立後のスレッドを起動する内部 helper を宣言します。
 *  @author         Tetsuo Honda
 *  @date           2026/04/17
 *  @version        1.0.0
 *
 *  TCP 接続確立後に send / recv / health スレッドを起動し、
 *  途中失敗時の rollback を統一的に扱う内部 helper です。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *  @hideincludedbygraph
 *
 *******************************************************************************
 */

/*
 * このヘッダーは多数のソース ファイルから参照されるため、
 * @hideincludedbygraph によって "Included by" グラフを無効にする。
 */

#ifndef POTR_CONNECTED_THREADS_H
#define POTR_CONNECTED_THREADS_H

#include <porter/porter_result.h>
#include <porter/potr_context.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    typedef struct potr_internal_connected_threads_ops
    {
        int (*send_start)(potr_context *ctx);
        int (*recv_start)(potr_context *ctx, int path_idx);
        int (*health_start)(potr_context *ctx, int path_idx);
        void (*request_close)(potr_context *ctx, int path_idx, uint64_t generation);
        void (*join_recv)(potr_context *ctx, int path_idx);
        void (*stop_health)(potr_context *ctx, int path_idx);
        void (*release_conn)(potr_context *ctx, int path_idx, uint64_t generation);
        void (*set_path_ping_state)(potr_context *ctx, int path_idx, potr_ping_state next_state);
    } potr_internal_connected_threads_ops;

    /**
     *  @brief          接続確立後に send / recv / health スレッドを起動します。
     *
     *  DATA を送る側では、最初に接続したパスの呼び出しが、全パスで共有する送信スレッドを 1 回だけ起動します。
     *  複数のパスの接続管理スレッドから同時に呼び出せます。\n
     *  起動に失敗した場合は閉じる要求を発行し、起動済みの recv スレッドを回収してから世代を解放してロールバックします。
     *  呼び出し元と巻き戻しで世代の解放を重複させません。\n
     *  送信スレッドは、ロールバックでは停止しません。ほかのパスが使用している場合があるためです。
     *  サービスを閉じる処理が、すべての接続管理スレッドの終了後に停止します。
     *
     *  @param[in,out]  ctx        セッション コンテキスト。
     *  @param[in]      path_idx   接続確立済みパスのインデックス。
     *  @param[in]      generation 公開済みの TCP 接続世代番号。
     *  @param[in]      ops        スレッド操作コールバック テーブル。
     *  @retval         POTR_OK                    起動に成功しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  ctx または ops が NULL です。
     *  @return         依存する起動処理または PING 送信に失敗した場合は、その結果コードを返します。
     *  @pre            呼び出し元が tcp_state_mutex を保持していないこと。
     */
    extern int potr_internal_start_connected_threads(potr_context *ctx, int path_idx, uint64_t generation,
                                                     const potr_internal_connected_threads_ops *ops);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_CONNECTED_THREADS_H */
