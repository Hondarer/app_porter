/**
 *******************************************************************************
 *  @file           payload_limit.h
 *  @brief          相手が知らせた 1 パケットのペイロードの上限の取り込み。
 *  @author         Tetsuo Honda
 *  @date           2026/12/23
 *  @version        1.0.0
 *
 *  すべてのパケットのヘッダーには、送出した局の「自局の上限」(max_receive_payload) が載ります。\n
 *  この値を取り込み、相手が受け取れる大きさで送るために使います。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef POTR_PAYLOAD_LIMIT_H
#define POTR_PAYLOAD_LIMIT_H

#include <stdint.h>

#include <cplat/sync/atomic.h>
#include <porter/porter_type.h>
#include <porter/protocol/packet_seal.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          受理したパケットから、採用してよい相手の「自局の上限」を取り出します。
     *  @param[in]      window      パケットの受信を記録した、再送攻撃の検出の記録。
     *  @param[in]      packet      受理したパケット。
     *  @param[in]      wire_header パケットの wire の先頭 (ヘッダー部)。暗号化の有無を判定します。
     *  @return         採用してよい値 [byte]。採用しない場合は 0 を返します。
     *
     *  次の値は採用しません。
     *
     *  - POTR_INTERNAL_PAYLOAD_MIN より小さい値。\n
     *    porter の局が知らせることのない値です。
     *  - 暗号化したパケットで、送出番号が受信済みの最大でないもの。\n
     *    経路の違いで追い越された古い値に戻さないためです。
     *
     *  暗号化しないパケットの送出番号は認証できないため、最後に届いた値を採用します。
     *
     *  @pre            packet は、認証と再送攻撃の検査に成功し、window に記録済みであること。\n
     *                  採用中のセッションのパケットであることは、呼び出し元が確かめます。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフではありません。window を保護するロックを保持して呼んでください。
     */
    uint32_t potr_internal_payload_limit_from_packet(const potr_internal_replay_window *window,
                                                     const potr_packet *packet, const uint8_t *wire_header);

    /**
     *  @brief          受理したパケットの、相手の「自局の上限」を取り込みます。
     *  @param[in,out]  limit       取り込み先。採用してよい値がある場合だけ変更します。
     *  @param[in]      window      パケットの受信を記録した、再送攻撃の検出の記録。
     *  @param[in]      packet      受理したパケット。
     *  @param[in]      wire_header パケットの wire の先頭 (ヘッダー部)。
     *  @return         値が変わった場合は 1、変わらない場合は 0 を返します。
     *
     *  採用してよい値は、@ref potr_internal_payload_limit_from_packet と同じです。
     *
     *  @par            スレッド セーフ
     *  limit への書き込みはアトミックです。同じ limit への取り込みは、呼び出し元が直列に行います。
     */
    int potr_internal_payload_limit_observe(cplat_atomic_u32 *limit, const potr_internal_replay_window *window,
                                            const potr_packet *packet, const uint8_t *wire_header);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_PAYLOAD_LIMIT_H */
