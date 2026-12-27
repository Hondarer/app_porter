/**
 *******************************************************************************
 *  @file           potr_udp_send_refusal.h
 *  @brief          OS に拒まれた UDP の送出を、診断ログに残す処理を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/26
 *  @version        1.0.0
 *
 *  経路と宛先の組ごとに、送出が拒まれている間だけ状態を持ちます。\n
 *  出力は送出を契機に行い、出力のためのスレッドやタイマーは使いません。
 *
 *  Table: 診断ログを出力する契機
 *
 *  | 契機                                                 | 水準    | 内容                                             |
 *  | ---------------------------------------------------- | ------- | ------------------------------------------------ |
 *  | 送れていた宛先への送出が拒まれた                     | WARNING | 経路、宛先、エラー                               |
 *  | 続けて拒まれ、エラーが変わった                       | WARNING | 経路、宛先、エラー、前の出力から拒まれた件数     |
 *  | 同じエラーが続き、前の出力から 60 秒を過ぎた         | WARNING | 経路、宛先、エラー、前の出力から拒まれた件数     |
 *  | 拒まれていた宛先へ送れた                             | INFO    | 経路、宛先、拒まれた件数の合計                   |
 *
 *  「前の出力から拒まれた件数」は、前の出力の次に拒まれた送出から、出力の契機になった送出までの件数です。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef POTR_UDP_SEND_REFUSAL_H
#define POTR_UDP_SEND_REFUSAL_H

#include <cplat/base/error.h>
#include <cplat/net/endpoint.h>

#include <porter/potr_context.h>

/** 1 つの経路で、送出が拒まれている宛先を同時に覚える数の上限。 */
#define POTR_UDP_SEND_REFUSAL_MAX 1024U

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          UDP の送出 1 回の結果を反映し、契機に当てはまる場合は診断ログを出力します。
     *  @param[in,out]  ctx      セッション コンテキスト。NULL 不可。
     *  @param[in]      path_idx 送信経路インデックス。
     *  @param[in]      endpoint 送信先エンドポイント。NULL 不可。
     *  @param[in]      result   送出の結果コード。
     *  @param[in]      detail   失敗の詳細。NULL 不可。OS のエラーがない場合は、cplat_error_clear() した値。
     *
     *  `POTR_ERR_CANCELED` は、サービスの終了で送出をやめた結果であり、拒まれたとは扱わないため、何もしません。\n
     *  1 つの経路で拒まれている宛先が `POTR_UDP_SEND_REFUSAL_MAX` を超えた場合は、最後の出力が最も古い宛先の状態を捨てます。
     *  メモリを確保できない場合は、状態を持たずに、拒まれた送出を 1 回ずつ出力します。
     *
     *  @pre            呼び出し元が `udp_send_mutex[path_idx]` を保持します。
     */
    extern void potr_internal_udp_send_refusal_note(potr_context *ctx, int path_idx,
                                                    const cplat_ipv4_endpoint *endpoint, int result,
                                                    const cplat_error *detail);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_UDP_SEND_REFUSAL_H */
