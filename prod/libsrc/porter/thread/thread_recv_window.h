/**
 *******************************************************************************
 *  @file           thread_recv_window.h
 *  @brief          受信ウィンドウへのパケット格納とシーケンス番号管理の内部関数を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef THREAD_RECV_WINDOW_PRIVATE_H
#define THREAD_RECV_WINDOW_PRIVATE_H

#include <cplat/net/endpoint.h>
#include <porter/protocol/packet.h>

#include "thread_recv_slot.h"

/**
 *  @brief          外側パケットを受信ウィンドウへ投入し、欠番なら再送要求し、整列済みデータを配信します。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @param[in]      pkt             投入する DATA または PING の外側パケット。NULL は許可しません。
 *  @param[in]      path_idx        受信した経路番号。片方向 DATA のヘルス チェック状態の更新に使います。
 *  @return         双方向 UDP の経路受信状態が変化した場合は 1、それ以外は 0 を返します。
 *  @note           再送と順序整列の入口です。NACK 送出、RAW リセット、ウィンドウ取り出しを内部で完結します。
 *                  呼び出し側は同一スロットへの並行更新を避けてください。
 *                  RAW は、受信ウィンドウより前の通番を、複製または遅れて届いたパケットとして捨てます。
 *                  N:1 と GROUP では peers_mutex 保護下で呼び出してください。pending FIN の目標通番に到達すると
 *                  peer の受信ウィンドウを解放するため (N:1 と GROUP の範囲の端局では peer も解放します)、
 *                  関数からの復帰後は slot の peer 固有メンバーを参照できません。この場合の戻り値は 0 です。
 */
int thread_recv_window_accept_outer(thread_recv_slot *slot, const potr_packet *pkt, int path_idx);

/**
 *  @brief          REJECT を処理し、自スロットの欠番であれば切断通知と受信状態の破棄を行います。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @param[in]      pkt             受信した REJECT。NULL は許可しません。
 *  @param[in]      path_idx        受信した経路番号。
 *  @param[in]      sender          受信した送信元アドレス。NULL は許可しません。
 *  @param[in]      wire            受信したデータグラムの先頭。NULL は許可しません。所有権は移動しません。
 *  @param[in]      wire_size       受信したデータグラムの長さ [byte]。
 *  @return         双方向 UDP の経路受信状態が変化した場合は 1、それ以外は 0 を返します。
 *  @note           RAW と未確立セッションでは OK、旧セッションでは破棄理由を記録して処理を終えます。
 *                  セッションを受理した場合は、REJECT の処理に先立って POTR_TRACE_RESULT_OK を記録します。
 *                  REJECT の ack_num が next_seq より前または受信ウィンドウ内で受信済みの場合は無視します。
 *                  自スロットの欠番に該当する場合、pending FIN 保持中なら thread_recv_fin_fire() で即時に
 *                  FIN を発火して終了し、そうでなければ全経路を切断して受信ウィンドウと関連状態を破棄します
 *                  (last_recv_at は保持します)。保留中の FIN を発火する場合は戻り値 0 です。
 *                  N:1 では peers_mutex 保護下で呼び出してください。pending FIN の発火で peer を解放するため、
 *                  関数からの復帰後は slot の peer 固有メンバーを参照できません。
 */
int thread_recv_window_on_reject(thread_recv_slot *slot, const potr_packet *pkt, int path_idx,
                                 const cplat_ipv4_endpoint *sender, const uint8_t *wire, size_t wire_size);

/**
 *  @brief          受信した NACK に対してデータ再送または REJECT を返します。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @param[in]      pkt             受信した NACK。NULL は許可しません。
 *  @note           NACK 以外では何もしません。短時間の同一通番は重複として破棄します。
 *                  send_window_mutex を取得します。所有権は移動しません。
 *                  N:1 では peers_mutex 保護下で呼び出してください。
 */
void thread_recv_window_on_nack(thread_recv_slot *slot, const potr_packet *pkt);

/**
 *  @brief          PING が示す前方通番までの欠番を走査し、NACK または RAW リセットを行います。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @param[in]      pkt             受信した PING。NULL は許可しません。
 *  @note           ヘルス チェック状態の更新や経路イベント発行は呼び出し側が行います。
 *                  N:1 は先頭欠番だけを即時 NACK します。所有権は移動しません。
 *                  GROUP では、RAW リセットで pending FIN の目標通番に到達すると FIN を発火するため、
 *                  関数からの復帰後は slot の peer 固有メンバーを参照できません。
 */
void thread_recv_window_scan_ping_gap(thread_recv_slot *slot, const potr_packet *pkt);

/**
 *  @brief          リオーダー待機の期限切れを処理します。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @note           待機中でなければ何もしません。N:1 はリオーダー待機を開始しないため通常は到達しません。
 *                  GROUP では peers_mutex 保護下で呼び出してください。切断を通知し、次の有効な受信の通番から
 *                  受信を再開します。pending FIN があれば、欠番による切断ではなく FIN を発火します。
 *                  発火した場合は、関数からの復帰後に slot の peer 固有メンバーを参照できません。
 *                  所有権は移動しません。
 */
void thread_recv_window_check_reorder_timeout(thread_recv_slot *slot);

#endif
