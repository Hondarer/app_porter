/**
 *******************************************************************************
 *  @file           potr_recv_thread.h
 *  @brief          データを受信するスレッドの内部インターフェイスを宣言します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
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

#ifndef POTR_RECV_THREAD_H
#define POTR_RECV_THREAD_H

#include <porter/porter_result.h>
#include <porter/potr_context.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          非 TCP 受信スレッドを起動します。
     *  @param[in,out]  ctx セッション コンテキスト。
     *  @retval         POTR_OK                    起動に成功しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  ctx が NULL です。
     *  @retval         POTR_ERR_UNKNOWN           スレッド生成に失敗しました。
     */
    extern int potr_internal_comm_recv_thread_start(potr_context *ctx);

    /**
     *  @brief          非 TCP 受信スレッドを停止します。
     *  @note           生成済みハンドルを終了待ちし、NULL へ戻します。
     *                  終了待ちは失敗しないため、戻った時点でスレッドは終了しています。
     *                  ctx が NULL の場合は何もしません。
     *  @param[in,out]  ctx セッション コンテキスト。
     */
    extern void potr_internal_comm_recv_thread_stop(potr_context *ctx);

    /**
     *  @brief          TCP 受信スレッドを path ごとに起動します。
     *  @param[in,out]  ctx      セッション コンテキスト。
     *  @param[in]      path_idx パス インデックス (0 〜 n_path-1)。
     *  @retval         POTR_OK                    起動に成功しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  ctx または path_idx が不正です。
     *  @retval         POTR_ERR_UNKNOWN           スレッド生成に失敗しました。
     */
    extern int potr_internal_tcp_recv_thread_start(potr_context *ctx, int path_idx);

    /**
     *  @brief          TCP 受信スレッドの終了を待機します。
     *  @note           生成済みハンドルだけを終了待ちし、NULL へ戻します。
     *
     *  スレッドの停止はソケット クローズ (connect スレッド側) で行います。本関数は join のみを担当します。
     *  終了待ちは失敗しないため、戻った時点でスレッドは終了しています。
     *  ctx が NULL または path_idx が範囲外の場合は何もしません。
     *
     *  @param[in,out]  ctx      セッション コンテキスト。
     *  @param[in]      path_idx パス インデックス (0 〜 n_path-1)。
     */
    extern void potr_internal_tcp_recv_thread_stop(potr_context *ctx, int path_idx);

    /**
     *  @brief          ピアの受信の状態を作り直す前に、RAW で待たせていた受信済みのデータをすべて渡します。
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in,out]  peer    対象のピア。
     *  @note           受信スレッドのうち、受信処理の内部ヘッダーを参照しない証明書の処理から使います。
     *                  続く切断は、呼び出し側が通知します。
     *  @pre            呼び出し元が peers_mutex を保持し、callback_mutex を保持していないこと。
     */
    extern void potr_internal_recv_release_held(potr_context *ctx, potr_internal_peer_context *peer);

    /**
     *  @brief          受信バッファーに入りきらないパケットを破棄したことを、通信記録と診断出力に残します。
     *  @param[in,out]  ctx       セッション コンテキスト。
     *  @param[in]      path_idx  受信した経路番号。
     *  @param[in]      wire      受信したパケットの先頭。POTR_PACKET_HEADER_SIZE [byte] 以上が有効であること。
     *  @param[in]      sender    送信元。TCP と、送信元を取得できない場合は NULL。
     *  @note           版とサービス ID が一致し、ヘッダーが示す長さが ctx->recv_payload_capacity を超える場合だけ、
     *                  大きすぎるパケット (POTR_TRACE_DISCARD_TOO_LARGE) として記録し、警告の件数に数えます。
     *                  それ以外は、解析できない、またはサービス ID が異なるパケットとして記録します。
     *                  警告は、件数が 1、2、4、8 のように 2 のべき乗に達したときだけ出します。
     *                  ヘッダーは認証の前の値であり、ほかの処理には使いません。
     *  @par            スレッド セーフ
     *                  異なる経路のスレッドから同時に呼べます。
     */
    extern void potr_internal_recv_report_oversized(potr_context *ctx, int path_idx, const uint8_t *wire,
                                                    const cplat_ipv4_endpoint *sender);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_RECV_THREAD_H */
