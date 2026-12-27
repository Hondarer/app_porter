/**
 *******************************************************************************
 *  @file           potr_block_apply.h
 *  @brief          閉塞と解除を、接続、送信待ちのデータ、受信の状態へ反映する内部ヘッダーです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/26
 *  @version        1.0.0
 *
 *  閉塞の記録と照合は、porter/potr_block.h が扱います。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef POTR_BLOCK_APPLY_H
#define POTR_BLOCK_APPLY_H

#include <stddef.h>

#include <cplat/clock/monotonic_time.h>
#include <porter/porter_type.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          サービスを開くときに渡された閉塞の一覧を記録します。
     *  @param[in,out]  ctx     セッション コンテキスト。経路を開いた後で、通信のスレッドを起動する前に呼び出します。
     *  @param[in]      blocks  閉塞の一覧。閉塞しない場合は NULL。
     *  @param[in]      count   blocks の要素数。
     *  @retval         POTR_OK                    すべて記録しました。
     *  @retval         POTR_ERR_INVALID_ARGUMENT  blocks が NULL で、count が 0 ではありません。
     *  @return         そのほかの誤りでは、potr_internal_block_resolve() または potr_internal_block_add() の結果。
     */
    extern int potr_internal_block_apply_initial(potr_context *ctx, const potr_block_entry *blocks, size_t count);

    /**
     *  @brief          通信中のサービスに閉塞を加えます。
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in]      target  検査済みの対象。
     *  @return         potr_internal_block_add() の結果。
     *  @pre            peers_mutex、send_window_mutex、callback_mutex のいずれも保持しません。
     *
     *  記録を加えてから、次の処理を行います。すべての経路が新たに閉塞された相手またはサービスだけを切断します。
     *
     *  - 相手へ FIN を送ります。応答は待ちません。
     *  - 未送信のデータと再送の控えを捨て、完了を待つ送信に POTR_ERR_BLOCKED を返します。
     *  - TCP では、閉塞した経路の接続を閉じます。
     */
    extern int potr_internal_block_apply_add(potr_context *ctx, const potr_internal_block_target *target);

    /**
     *  @brief          通信中のサービスの閉塞を解除します。
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in]      target  検査済みの対象。
     *  @return         potr_internal_block_remove() の結果。
     *  @pre            peers_mutex、send_window_mutex、callback_mutex のいずれも保持しません。
     *
     *  相手に接続を求めません。閉塞の間に待たせた、TCP の接続とグループ鍵の配布を再開させます。
     */
    extern int potr_internal_block_apply_remove(potr_context *ctx, const potr_internal_block_target *target);

    /**
     *  @brief          閉塞の記録を、GROUP の 1 つのピアへ反映します。
     *  @param[in,out]  ctx     セッション コンテキスト。
     *  @param[in,out]  peer    対象のピア。
     *  @param[in]      now     現在の単調時刻。
     *  @return         範囲の端局のピアを解放した場合は 1、それ以外は 0。1 の場合、peer は参照できません。
     *  @pre            呼び出し元が peers_mutex を保持します。
     */
    extern int potr_internal_block_apply_peer(potr_context *ctx, potr_internal_peer_context *peer,
                                              cplat_monotonic_time now);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_BLOCK_APPLY_H */
