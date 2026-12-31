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
 *  @brief          外側パケットを受信ウィンドウへ投入し、欠番を処理し、整列済みデータを配信します。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @param[in]      pkt             投入する DATA または PING の外側パケット。NULL は許可しません。
 *  @param[in]      path_idx        受信した経路番号。片方向 DATA のヘルス チェック状態の更新と、RAW の到着経路の印に使います。
 *  @return         双方向 UDP の経路受信状態が変化した場合は 1、それ以外は 0 を返します。
 *  @note           再送と順序整列の入口です。NACK 送出、RAW の欠番を飛ばす処理、ウィンドウ取り出しを内部で完結します。
 *                  呼び出し側は同一スロットへの並行更新を避けてください。
 *                  RAW は、受信ウィンドウより前の通番を、複製または遅れて届いたパケットとして捨てます。
 *                  RAW の欠番は、待つ時間 (ctx->reorder_wait) を過ぎるか、受信ウィンドウに入らないパケットが届くと、
 *                  その欠番だけを飛ばします。欠落の位置で切断と接続を通知し、続けて、待たせていたデータを渡します。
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
 *  @note           RAW では POTR_TRACE_DISCARD_MALFORMED、セッションが分からない相手と旧セッションでは
 *                  POTR_TRACE_DISCARD_SESSION を記録して処理を終えます。
 *                  セッションを受理した場合は、REJECT の処理に先立って POTR_TRACE_RESULT_OK を記録します。
 *                  ペイロードの長さが正しくない REJECT は POTR_TRACE_DISCARD_MALFORMED を記録します。
 *                  再送を求めた相手が自局のいまのセッションでない REJECT では、記録のほかに何もしません。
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
 *  @brief          受信した NACK に応えて、送信スレッドへ再送を渡すか、REJECT を返します。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @param[in]      pkt             受信した NACK。NULL は許可しません。
 *  @note           NACK 以外と、ペイロードの形式が正しくない NACK では何もしません。
 *                  求められた番号を小さい順に調べ、まだ送っていない番号を無視します。再送できない番号が 1 つでもあれば、
 *                  その最初の番号の REJECT を 1 回だけ返し、ほかの番号も再送しません。送信ウィンドウにない番号、
 *                  相手が受け取れない大きさの番号、待つのをやめている受信者が求めた番号が当てはまります。\n
 *                  渡した再送をまだ送っていない番号と、再送または REJECT から短時間の同じ番号は、重複として無視します。
 *                  ただし、NACK が示す最大の送出番号から、再送または REJECT が失われたと分かる場合は、時間を待たずに応じます。\n
 *                  REJECT を返すときは、相手がすでに受け取ったと分かっている番号を除き、未達を記録します。
 *                  再送は送信スレッドが行うため、本関数は送出を待ちません。
 *                  callback_mutex と send_window_mutex を、重ねずに取得します。所有権は移動しません。
 *                  N:1 では peers_mutex 保護下で呼び出してください。
 */
void thread_recv_window_on_nack(thread_recv_slot *slot, const potr_packet *pkt);

/**
 *  @brief          PING または問い合わせが示す通番までの欠番を調べ、再送の要求、または RAW の欠番を飛ばす処理を行います。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @param[in]      pkt             受信した PING または問い合わせ。NULL は許可しません。
 *  @param[in]      path_idx        受信した経路番号。RAW で、欠番の後に接続を通知する経路に使います。
 *  @note           ヘルス チェック状態の更新や経路イベント発行は、呼び出し側が本関数より先に行います。
 *                  再送を行う種別では、欠けている番号のすべてを 1 つの NACK で求めます。通番が受信ウィンドウより先の場合は、
 *                  受信ウィンドウに入る番号だけを求めます。multicast と broadcast では、0 から 5 ミリ秒までの乱数の時間だけ
 *                  待ってから求めます。前に求めてから短時間の間は、求めません。
 *                  N:1 では peers_mutex 保護下で呼び出してください。所有権は移動しません。
 *                  GROUP では、欠番を飛ばして pending FIN の目標通番に到達すると FIN を発火するため、
 *                  関数からの復帰後は slot の peer 固有メンバーを参照できません。
 */
void thread_recv_window_scan_ping_gap(thread_recv_slot *slot, const potr_packet *pkt, int path_idx);

/**
 *  @brief          欠番を待つ期限と、再送を求め直す時刻の経過を処理します。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @note           欠番がない場合と、期限の前では何もしません。
 *                  再送する通信種別では、欠けている番号のすべてを 1 つの NACK で求めます。求めた後に何も届かない場合は、
 *                  potr_internal_response_retry_interval() ごとに求め直します。
 *                  RAW では、欠番を飛ばして切断と接続を通知し、待たせていたデータを渡します。次の欠番があれば、
 *                  改めて待つ期限を設定します。
 *                  N:1 と GROUP では peers_mutex 保護下で呼び出してください。
 *                  RAW で pending FIN の目標通番に到達すると FIN を発火するため、
 *                  関数からの復帰後は slot の peer 固有メンバーを参照できません。
 *                  所有権は移動しません。
 */
void thread_recv_window_check_reorder_timeout(thread_recv_slot *slot);

/**
 *  @brief          再送を求めた先頭の欠番について、待つ期限の経過を処理します。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @return         双方向 UDP の経路受信状態が変化した場合は 1、それ以外は 0 を返します。
 *  @note           再送を待っていない場合は何もしません。
 *                  期限は、先頭の欠番の再送を最初に求めた時点から potr_internal_response_timeout() の時間です。
 *                  期限を過ぎると、その時点でソケットに届いていたデータグラムを読み終えるまで待ってから、
 *                  REJECT を受けた場合と同じく、保留中の FIN を発火するか、全経路を切断して受信の状態を破棄します。
 *                  証明書方式で鍵の確立を始める側は、切断した場合に、相手との鍵の確立の状態も消します。
 *                  N:1 では peers_mutex 保護下で呼び出してください。pending FIN の発火で peer を解放するため、
 *                  関数からの復帰後は slot の peer 固有メンバーを参照できません。
 *                  所有権は移動しません。
 */
int thread_recv_window_check_resend_timeout(thread_recv_slot *slot);

/**
 *  @brief          RAW で、保留した FIN の目標までに届いていないデータを、欠番と同じ時間だけ待ち始めます。
 *  @param[in,out]  slot            FIN を保留した受信状態ビュー。NULL は許可しません。
 *  @param[in]      path_idx        FIN を受信した経路番号。末尾の欠落の後に、接続を通知する経路に使います。
 *  @note           RAW 以外と、FIN を保留していない場合は何もしません。
 *                  待つ時間 (ctx->reorder_wait) を過ぎると、末尾の欠落も切断と接続で通知してから、FIN を発火します。
 *                  監視を無効にしていても働きます。待つ時間が 0 の場合は、この呼び出しの中で発火します。
 *                  接続を通知する前の相手では、失ったデータの位置が決まらないため、欠落は通知しません。
 *                  N:1 と GROUP では peers_mutex 保護下で呼び出してください。FIN を発火した場合は、
 *                  関数からの復帰後に slot の peer 固有メンバーを参照できません。
 *                  所有権は移動しません。
 */
void thread_recv_window_wait_fin_target(thread_recv_slot *slot, int path_idx);

/**
 *  @brief          受信の状態を作り直す前に、待たせていた受信済みのデータを、欠番を待たずにすべて渡します。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @note           RAW だけで働きます。再送する通信種別では、欠番を除いて渡すことがないため、何もしません。
 *                  欠番ごとに、切断と接続を通知してから続くデータを渡します。失うデータを、届かなかったパケットの分だけに
 *                  するためです。PING または FIN で分かっている末尾の欠落も、切断と接続で通知します。
 *                  続く切断 (監視の期限切れ、FIN、新しいセッションなど) は、呼び出し側が通知します。
 *                  pending FIN は発火しません。復帰後の欠番の待機と通知の状態は、初期状態です。
 *                  渡すデータは、接続中の DATA として通知します。経路の期限切れを反映する前に呼び出してください。
 *                  N:1 と GROUP では peers_mutex 保護下で、callback_mutex を保持せずに呼び出してください。
 *                  所有権は移動しません。
 */
void thread_recv_window_release_held(thread_recv_slot *slot);

#endif
