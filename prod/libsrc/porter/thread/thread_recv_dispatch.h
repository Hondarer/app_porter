/**
 *******************************************************************************
 *  @file           thread_recv_dispatch.h
 *  @brief          構成済み受信スロットへパケット種別を振り分ける内部関数を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef THREAD_RECV_DISPATCH_PRIVATE_H
#define THREAD_RECV_DISPATCH_PRIVATE_H

#include <stddef.h>
#include <stdint.h>

#include <cplat/net/endpoint.h>
#include <porter/porter_type.h>
#include <porter/potr_context.h>
#include <porter/protocol/packet.h>

#include "thread_recv_slot.h"

/**
 *  @brief          受け取ったフロー制御パケットの形式が正しく、その状態が自分の役割で受け取るものかを返します。
 *  @param[in]      type  自分のサービスの通信種別。
 *  @param[in]      role  自分の役割。
 *  @param[in]      pkt   開封済みのフロー制御パケット。NULL は許可しません。
 *  @return         形式が正しく、自分の役割で受け取る状態であれば 1、それ以外は 0。
 *                  失敗モードのない述語のため共通結果コードの適用対象外。
 *
 *  抑制の要求、解除、上限なしは DATA を送る側、問い合わせは DATA を受ける側 (multicast と broadcast の受信者を除く)、
 *  監視対象の一覧は multicast と broadcast の受信者が受け取ります。RAW は、どの状態も受け取りません。\n
 *  通信記録に残す結果を決めるために使います。パケットを反映するかどうかは、フロー制御の処理が決めます。
 */
static inline int thread_recv_accepts_flow_control(potr_type type, potr_role role, const potr_packet *pkt)
{
    if (is_raw_type(type) || !flow_control_is_well_formed(pkt))
    {
        return 0;
    }

    if (pkt->payload[POTR_FLOW_CTRL_OFF_STATE] == POTR_FLOW_CONTROL_STATE_MONITOR)
    {
        return is_shared_destination_receiver(type, role);
    }

    if (pkt->payload[POTR_FLOW_CTRL_OFF_STATE] == POTR_FLOW_CONTROL_STATE_QUERY)
    {
        return (role == POTR_ROLE_RECEIVER || is_bidirectional_type(type)) && !type_uses_shared_destination(type);
    }

    return type_allows_data_send(type, role);
}

/**
 *  @brief          構成済みスロットへ FIN / NACK / REJECT / FLOW_CONTROL / DATA / PING を振り分けます。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @param[in,out]  pkt             認証済みパケット。NULL は許可しません。
 *  @param[in]      path_idx        受信した経路番号。
 *  @param[in]      sender          受信した送信元アドレス。NULL は許可しません。
 *  @param[in]      wire            受信したデータグラムの先頭。NULL は許可しません。所有権は移動しません。
 *  @param[in]      wire_size       受信したデータグラムの長さ [byte]。
 *  @return         PING、REJECT、または受信通知キューの容量超過によって双方向 UDP の経路受信状態が変化した場合は 1、
 *                  それ以外は 0 を返します。
 *  @note           戻り値は状態変化の真偽値であり、共通結果コードと混用しません。
 *                  この関数は、受信したデータグラムごとに受信記録を 1 件残します。
 *                  セッションの採用を拒否した場合は POTR_TRACE_DISCARD_SESSION、受け入れを拒否している相手からの
 *                  DATA と PING は POTR_TRACE_DISCARD_REFUSED、形式が不正なフロー制御パケットと、自分の役割や
 *                  通信種別では受け取らない種別 (フロー制御では状態) のパケットは POTR_TRACE_DISCARD_MALFORMED、
 *                  それ以外は POTR_TRACE_RESULT_OK を記録します。呼び出し側では記録しないでください。
 *                  1:1 の FIN はセッション採用後に処理します。N:1 の FIN は採用せずに処理します。
 *                  NACK による再送は、unicast_bidir と unicast_bidir_n1 で、役割によらず行います。
 *                  片方向の送信者が受けた NACK は、呼び出し側の送信者の処理が担当します。
 *                  戻り値 1 のときは、peers_mutex を解放してから thread_recv_wake_udp_interrupt_ping() を呼んでください。
 *                  所有権は移動しません。N:1 では peers_mutex 保護下で呼び出してください。
 */
int thread_recv_dispatch_packet(thread_recv_slot *slot, potr_packet *pkt, int path_idx,
                                const cplat_ipv4_endpoint *sender, const uint8_t *wire, size_t wire_size);

/**
 * @brief PING ペイロードの経路受信状態を取り込みます。
 * @param[in,out] dst 更新する状態配列。NULL は許可しません。
 * @param[in] src 受信した状態配列。NULL は許可しません。
 * @param[in] count 要素数。
 * @note UNDEFINED の入力は既存値を後退させないため更新しません。所有権は移動しません。
 */
void thread_recv_apply_remote_path_ping_state(uint8_t *dst, const uint8_t *src, size_t count);

/**
 * @brief UDP 双方向で、経路受信状態の変化に応じてヘルス チェック スレッドを起床します。
 * @param[in,out] ctx セッション コンテキスト。NULL は許可しません。
 * @param[in] state_changed 受信状態が変化した場合は 0 以外。
 * @note state_changed は状態変化の真偽値であり、共通結果コードと混用しません。
 * @note unicast_bidir / unicast_bidir_n1 以外では何もしません。所有権は移動しません。
 */
void thread_recv_wake_udp_interrupt_ping(potr_context *ctx, int state_changed);

#endif
