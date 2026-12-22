/**
 *******************************************************************************
 *  @file           api_open_paths_udp.h
 *  @brief          UDP 各通信方式のソケットと経路を準備します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef API_OPEN_PATHS_UDP_PRIVATE_H
#define API_OPEN_PATHS_UDP_PRIVATE_H

#include <porter/potr_context.h>

/**
 *  @brief          unicast のソケットと経路を準備します。
 *  @param[in,out]  ctx             設定済みコンテキスト。NULL は許可しません。
 *  @param[in]      role            検証済みの送受信役割。
 *  @return         成功時 POTR_OK、失敗時 POTR_ERR_*。
 *  @note           格納済みソケットは途中失敗時も ctx が所有し、呼び出し側が回収します。
 *  @par            スレッド セーフ
 *                  起動前に、同じ ctx へのアクセスを直列化して呼びます。
 */
int api_open_paths_unicast(potr_context *ctx, potr_role role);

/**
 *  @brief          multicast のソケットと経路を準備します。
 *  @param[in,out]  ctx             設定済みコンテキスト。NULL は許可しません。
 *  @param[in]      role            検証済みの送受信役割。
 *  @return         成功時 POTR_OK、失敗時 POTR_ERR_*。
 *  @note           経路は src_addr が空の位置で列挙を終えます。dst_addr だけの経路は使いません。
 *  @note           受信側の参加 NIC は、dst_addr が空でなければその解決値、空なら src_addr の解決値です。
 *                  送信側の参加 NIC は src_addr の解決値です。送信側は dst_addr を解決しません。
 *  @note           決めた NIC はグループ参加に使い、離脱のため multicast_if_resolved へ保持します。
 *                  dst_addr の解決に失敗した場合は、解決関数の結果を返します。
 *  @note           格納済みソケットは途中失敗時も ctx が所有し、呼び出し側が回収します。
 *  @par            スレッド セーフ
 *                  起動前に、同じ ctx へのアクセスを直列化して呼びます。
 */
int api_open_paths_multicast(potr_context *ctx, potr_role role);

/**
 *  @brief          broadcast のソケットと経路を準備します。
 *  @param[in,out]  ctx             設定済みコンテキスト。NULL は許可しません。
 *  @param[in]      role            検証済みの送受信役割。
 *  @return         成功時 POTR_OK、失敗時 POTR_ERR_*。
 *  @note           格納済みソケットは途中失敗時も ctx が所有し、呼び出し側が回収します。
 *  @par            スレッド セーフ
 *                  起動前に、同じ ctx へのアクセスを直列化して呼びます。
 */
int api_open_paths_broadcast(potr_context *ctx, potr_role role);

/**
 *  @brief          unicast_bidir のソケットと経路を準備します。
 *  @param[in,out]  ctx             設定済みコンテキスト。NULL は許可しません。
 *  @param[in]      role            検証済みの送受信役割。
 *  @return         成功時 POTR_OK、失敗時 POTR_ERR_*。
 *  @note           格納済みソケットは途中失敗時も ctx が所有し、呼び出し側が回収します。
 *  @par            スレッド セーフ
 *                  起動前に、同じ ctx へのアクセスを直列化して呼びます。
 */
int api_open_paths_unicast_bidir(potr_context *ctx, potr_role role);

/**
 *  @brief          unicast_bidir_n1 のソケットと経路を準備します。
 *  @param[in,out]  ctx             設定済みコンテキスト。NULL は許可しません。
 *  @return         成功時 POTR_OK、失敗時 POTR_ERR_*。
 *  @note           格納済みソケットは途中失敗時も ctx が所有し、呼び出し側が回収します。
 *  @par            スレッド セーフ
 *                  起動前に、同じ ctx へのアクセスを直列化して呼びます。
 */
int api_open_paths_unicast_bidir_n1(potr_context *ctx);

/**
 *  @brief          unicast_raw_group のソケット、ピア テーブル、固定相手ピアを準備します。
 *  @param[in,out]  ctx 設定済みコンテキスト。NULL は許可しません。
 *  @return         成功時 POTR_OK、失敗時 POTR_ERR_*。
 */
int api_open_paths_unicast_raw_group(potr_context *ctx);

/**
 *  @brief          unicast_raw_group で未 bind の有効経路の bind を再試行します。
 *  @param[in,out]  ctx セッション コンテキスト。
 *  @param[in]      now 現在の単調時刻。
 *  @return         1 経路でも新たに bind できた場合は 1、それ以外は 0。
 */
int api_group_retry_unbound_paths(potr_context *ctx, cplat_monotonic_time now);

#endif
