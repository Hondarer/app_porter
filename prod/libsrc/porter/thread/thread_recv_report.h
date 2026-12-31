/**
 *******************************************************************************
 *  @file           thread_recv_report.h
 *  @brief          UDP 受信スレッドの受信報告の周期処理を定義します。
 *
 *******************************************************************************
 */
#ifndef THREAD_RECV_REPORT_PRIVATE_H
#define THREAD_RECV_REPORT_PRIVATE_H
#include <assert.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <porter/potr_context.h>
#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
 *  @brief          次の受信報告までの間隔を決定します。
 *  @param[in]      ctx サービス。NULL は許可しません。
 *  @param[out]     interval_out 間隔。NULL は許可しません。
 *  @return         成功時 POTR_OK、乱数取得失敗時 POTR_ERR_IO。
 *  @note           一対多は実効間隔の 100%〜150%、それ以外は実効間隔です。所有権は移動しません。
 */
    int thread_recv_report_interval(const potr_context *ctx, cplat_timespan *interval_out);

    /**
 *  @brief          報告予定時刻に全経路から受信状態を返送します。
 *  @param[in,out]  ctx サービス。NULL は許可しません。
 *  @param[in]      now 単調増加時刻。
 *  @return         成功時 POTR_OK、封緘失敗時は封緘関数の結果、乱数取得失敗時 POTR_ERR_IO。
 *  @note           片方向の通常モードの受信者のみ送ります。UDP 受信スレッドから呼び出します。
 *                  unicast、multicast、broadcast の受信者は、その時点の自身の送出上限と許可数の上限
 *                  (potr_internal_flow_control_report_limit()) を、seq_num (許可数の上限) と ack_num (送出上限) に載せます。
 *                  ソケットの送出失敗は次の報告周期で再試行します。所有権は移動しません。
 */
    int thread_recv_report_tick(potr_context *ctx, cplat_monotonic_time now);

    /**
 *  @brief          新しい送信者のセッションを採用した時点で、受信報告を 1 回送出します。
 *  @param[in,out]  ctx サービス。NULL は許可しません。
 *  @return         成功時 POTR_OK、封緘失敗時は封緘関数の結果。
 *  @note           multicast と broadcast の受信者のうち、受信報告を送出する構成のものだけが送出します。
 *                  周期の受信報告の時刻は変えません。
 *                  UDP 受信スレッドから呼び出します。所有権は移動しません。
 */
    int thread_recv_report_on_adopted(potr_context *ctx);
#ifdef __cplusplus
}
#endif /* __cplusplus */
#endif /* THREAD_RECV_REPORT_PRIVATE_H */
