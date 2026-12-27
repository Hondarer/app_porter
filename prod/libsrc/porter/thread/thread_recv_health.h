/**
 *******************************************************************************
 *  @file           thread_recv_health.h
 *  @brief          受信タイムアウトの監視と PING の起床判断を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef THREAD_RECV_HEALTH_PRIVATE_H
#define THREAD_RECV_HEALTH_PRIVATE_H

#include "thread_recv_slot.h"

/**
 *  @brief          N:1 と GROUP のパス・ピアの受信期限を監視します。
 *  @param[in,out]  ctx             ピア テーブルを構成済みのコンテキスト。NULL は許可しません。
 *  @note           期限到達時はパスを解除し、ピアの期限到達時は切断して解放します。
 *                  どちらも、期限を過ぎた時点でソケットに届いていたデータグラムを読み終えてから、もう一度期限を判定します。
 *                  読み終えるのを待っている間は、ctx->is_awaiting_health_backlog を 1 にします。
 *                  GROUP の期限は、最後の有効な受信、または証明書方式のハンドシェイクの完了から数えます。
 *                  ハンドシェイクの完了の後など、接続を通知していない相手にも適用し、その場合は切断を通知しません。
 *                  GROUP では、期限切れを反映する前に、待たせていた受信済みのデータを渡します。
 *                  GROUP の固定の相手は、受信状態と証明書方式の鍵を解放し、ピアは残します。
 *                  FIN を保留中の相手は、FIN を発火して終えます。
 *  @par            スレッド セーフ
 *                  既存の受信スレッドから呼びます。内部で peers_mutex を保持して状態を更新し、
 *                  解放後に必要な health 起床を行います。呼び出し元は peers_mutex を保持しません。
 */
void thread_recv_health_check_peers(potr_context *ctx);

/**
 *  @brief          N:1 モードで、全体を妨げている遅いピアの積算を更新し、猶予時間に達したピアを切断します。
 *  @param[in,out]  ctx             ピア テーブルを構成済みのコンテキスト。NULL は許可しません。
 *  @param[in]      now             現在の単調時刻。
 *  @return         妨げ中のピアが残っている場合の次の判定予定単調時刻。該当がなければ未設定。
 *                  時刻を返す値関数のため共通結果コードの適用対象外。
 *  @note           切断手順と利用側への通知はヘルス チェックのタイムアウトによる切断と同じです。
 *                  切断した場合は診断出力 (WARNING) にピア識別子、積算の値、猶予時間を記録し、
 *                  送信キューの待機スレッドを起床させます。
 *  @par            スレッド セーフ
 *                  既存の受信スレッドから呼びます。内部で peers_mutex を保持して判定と切断を行います。
 *                  呼び出し元は peers_mutex を保持しません。
 */
potr_internal_optional_monotonic_time thread_recv_health_check_slow_peers(potr_context *ctx, cplat_monotonic_time now);

/**
 *  @brief          1:1 のパス・サービスの受信期限を監視します。
 *  @param[in,out]  slot            コンテキストの受信状態ビュー。NULL は許可しません。
 *  @note           パスの期限到達時は送信元学習を解除し、サービスの期限到達時はセッション・FIN・
 *                  受信ウィンドウを初期化します。ビューとコンテキストの所有権は移動しません。
 *                  どちらも、期限を過ぎた時点でソケットに届いていたデータグラムを読み終えてから、もう一度期限を判定します。
 *                  読み終えるのを待っている間は、ctx->is_awaiting_health_backlog を 1 にします。
 *  @par            スレッド セーフ
 *                  同じコンテキストの既存受信スレッドから直列に呼びます。
 */
void thread_recv_health_check_service(thread_recv_slot *slot);

/**
 *  @brief          TCP の受信状態変化に応じて PING 送信を促します。
 *  @param[in,out]  ctx             稼働中のコンテキスト。NULL は許可しません。
 *  @param[in]      path_idx        有効なパス番号。
 *  @param[in]      state_changed   受信状態が変化した場合は非 0。
 *  @note           TCP の状態変化時は、health 稼働中なら全パスを起床し、それ以外は即時送信します。
 *  @par            スレッド セーフ
 *                  状態更新後に、既存の受信スレッドから呼びます。
 */
void thread_recv_health_wake_tcp(potr_context *ctx, int path_idx, int state_changed);

#endif
