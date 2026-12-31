/**
 *******************************************************************************
 *  @file           thread_recv_session.h
 *  @brief          受信スレッドにおけるセッション管理とリセット処理の内部関数を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef THREAD_RECV_SESSION_PRIVATE_H
#define THREAD_RECV_SESSION_PRIVATE_H

#include <stddef.h>
#include <stdint.h>

#include <cplat/net/endpoint.h>
#include <cplat/sync/atomic.h>
#include <porter/protocol/packet.h>
#include <porter/potr_peer_table.h>

#include "thread_recv_slot.h"

/**
 *  @brief          セッションの採用判定を行い、必要なら受信状態を初期化します。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @param[in]      pkt             照合するパケット。NULL は許可しません。
 *  @retval         1               相手が未知の場合、または開始時刻と ID の組が既知の組以上の場合です。
 *  @retval         0               既知の組より小さい旧セッションの入力を破棄した場合です。
 *  @note           採用可否を返す述語のため共通結果コードの適用対象外です。
 *                  未知セッションと新セッションでは pending FIN をクリアし、
 *                  受信ウィンドウを pkt の通番で初期化します。
 *                  UDP の 1:1 でより新しい組へ更新する場合は、待たせていた RAW のデータを渡し終えてから、
 *                  全経路の切断を通知し、経路の受信状態を不定へ戻します。接続は、続く受信の処理が通知します。
 *                  UDP の 1:1 で採用した場合は、前のセッションから学習した送信元を忘れます。採用したパケットの送信元は、
 *                  呼び出し側が thread_recv_learn_sender_path() で学習してください。
 *                  UDP では初回、切断後の再採用、より新しい組への更新時に、対象スロットの
 *                  結合済みの長さ、断片数、圧縮フラグを 0 に戻します。
 *                  既知の組と完全に一致する場合は受理して継続し、旧入力を破棄する場合と同様に
 *                  これらの 3 項目を保持します。
 *                  再送を行う UDP では、採用した後の最初の DATA か PING で、受け取り始める番号を記録し、
 *                  フロー制御へ伝えます。N:1 でピアを作る処理と証明書認証の完了のように、セッションを直接
 *                  設定した場合も、既知の組と一致する最初の DATA か PING で記録し、受信ウィンドウをその通番から始めます。
 *                  記録した場合は、相手の window_size を不明に戻します。続けて、受けたパケットの値を反映してください。
 *                  呼び出し側は同一スロットへの並行更新を避けてください。
 */
int thread_recv_session_adopt(thread_recv_slot *slot, const potr_packet *pkt);

/**
 *  @brief          通知キューへ入れ終えた DATA の、次に受け取る番号を記録します。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @param[in]      next_seq        次に受け取る番号。
 *  @note           再送を行う UDP 以外では何もしません。相手は、この番号の手前までが届いたものとして扱います。
 *                  N:1 では peers_mutex 保護下で呼び出してください。
 */
void thread_recv_session_advance_receive(thread_recv_slot *slot, uint32_t next_seq);

/**
 *  @brief          受け取った番号のデータを、利用者へ渡せずに捨てたことを記録し、相手へ知らせます。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @param[in]      lost_seq        捨てたデータの番号。分割したメッセージでは、先頭の断片が載っていた DATA の番号。
 *  @param[in]      reason          診断出力に載せる理由。NULL は許可しません。
 *  @note           再送を行う UDP 以外では何もしません。
 *                  次に受け取る番号を進める前に呼んでください。相手が、捨てたデータを届いたものとして扱わないためです。
 *                  診断出力は、送信者のセッションごとに、初めて記録したときだけ行います。
 *                  N:1 では peers_mutex 保護下で呼び出してください。
 */
void thread_recv_session_note_lost_data(thread_recv_slot *slot, uint32_t lost_seq, const char *reason);

/**
 *  @brief          受信の状態を作り直すために、結合中の断片を捨てます。
 *  @param[in,out]  slot            構成済みの受信状態ビュー。NULL は許可しません。
 *  @note           再送を行う UDP では、同じ送信者のセッションの断片を捨てたことを記録します。
 *                  相手へは、次にセッションを採用したときに知らせます。
 *                  N:1 では peers_mutex 保護下で呼び出してください。
 */
void thread_recv_session_discard_fragments(thread_recv_slot *slot);

/**
 * @brief 1 経路の PING 受信状態を更新します。
 * @param[in,out] state 更新する状態。NULL は許可しません。アトミックに読み書きします。
 * @param[in] next_state 設定する状態。
 * @return 値が変更された場合は 1、変更がない場合は 0 を返します。
 * @note 変化の有無を返す述語のため共通結果コードの適用対象外です。
 */
int thread_recv_set_path_ping_state(cplat_atomic_u8 *state, potr_ping_state next_state);

/**
 * @brief 複数経路の PING 受信状態を同じ値へ更新します。
 * @param[in,out] states 更新する状態配列。NULL は許可しません。アトミックに読み書きします。
 * @param[in] count 要素数。
 * @param[in] next_state 設定する状態。
 * @return 1 要素でも値が変更された場合は 1、いずれの要素も変更がない場合は 0 を返します。
 * @note 変化の有無を返す述語のため共通結果コードの適用対象外です。
 */
int thread_recv_set_all_path_ping_states(cplat_atomic_u8 *states, size_t count, potr_ping_state next_state);

/**
 * @brief サービスの全経路を切断し、経路イベントを発行します。
 * @param[in,out] ctx セッション コンテキスト。NULL は許可しません。
 * @note コールバック mutex を取得します。所有権は移動しません。
 */
void thread_recv_disconnect_service_all_paths(potr_context *ctx);

/**
 * @brief ピアの全経路を切断し、経路イベントを発行します。
 * @param[in,out] ctx 所属コンテキスト。NULL は許可しません。
 * @param[in,out] peer 対象ピア。NULL は許可しません。
 * @note コールバック mutex を取得します。所有権は移動しません。
 */
void thread_recv_disconnect_peer_all_paths(potr_context *ctx, potr_internal_peer_context *peer);

/**
 * @brief パスごとの最終受信時刻と PING 受信状態を更新します。
 * @param[in,out] slot 構成済みの受信状態ビュー。NULL は許可しません。
 * @param[in] path_idx 更新する経路番号。
 * @return 受信状態が変化した場合は 1、変化がない場合は 0 を返します。
 * @note 変化の有無を返す述語のため共通結果コードの適用対象外です。
 *       所有権は移動しません。
 */
int thread_recv_update_path_health(thread_recv_slot *slot, int path_idx);

/**
 * @brief 現在の経路受信状態を経路イベントへ反映します。
 * @param[in,out] slot 構成済みの受信状態ビュー。NULL は許可しません。
 * @note コールバック mutex を取得します。所有権は移動しません。
 */
void thread_recv_sync_path_state(thread_recv_slot *slot);

/**
 * @brief 双方向 UDP で受け付けた DATA を往復の疎通の証拠とみなし、経路の相手の受信状態を反映します。
 * @param[in,out] slot 構成済みの受信状態ビュー。NULL は許可しません。
 * @param[in] path_idx DATA を受信した経路番号。
 * @note 相手が DATA を送れるのは、相手が CONNECTED のとき、つまり相手が自分の PING を受信しているときだけです。
 *       そのため、自分が相手の PING を受信している経路 (自分の受信状態が NORMAL) に DATA が届いた場合、
 *       相手から未通知 (UNDEFINED) の経路の相手の受信状態を NORMAL とみなし、経路イベントへ反映します。
 *       相手が先に CONNECTED になって送った最初の DATA を、配送の前に接続を確立することで破棄しないためです。
 *       相手が受信できていないと通知している経路 (ABNORMAL) は、片方向だけの到達を接続とみなさないため変更しません。
 *       UNICAST_BIDIR と、UNICAST_BIDIR_N1 のピア以外では何もしません。
 *       状態を変えた場合はコールバック mutex を取得します。所有権は移動しません。
 */
void thread_recv_infer_remote_path_state_from_data(thread_recv_slot *slot, int path_idx);

/**
 * @brief 受信した送信元アドレスを経路の送信先として記録します。
 * @param[in,out] slot 構成済みの受信状態ビュー。NULL は許可しません。
 * @param[in] path_idx 更新する経路番号。
 * @param[in] sender 受信した送信元アドレス。NULL は許可しません。
 * @note N:1 はピアの送信先を学習します。1:1 は peer_port と、必要なら dest_addr を更新します。
 *       所有権は移動しません。
 */
void thread_recv_learn_sender_path(thread_recv_slot *slot, int path_idx, const cplat_ipv4_endpoint *sender);

#endif
