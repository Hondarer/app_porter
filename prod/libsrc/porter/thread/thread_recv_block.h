/**
 *******************************************************************************
 *  @file           thread_recv_block.h
 *  @brief          受信スレッドにおける閉塞の反映の内部関数を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/26
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef THREAD_RECV_BLOCK_PRIVATE_H
#define THREAD_RECV_BLOCK_PRIVATE_H

#include "thread_recv_slot.h"

/**
 *  @brief          片方向の UDP の受信役で、新たに加わった閉塞による切断を処理します。
 *  @param[in,out]  slot    1:1 モードの受信状態ビュー。NULL は許可しません。
 *  @note           受信スレッドから呼びます。未処理の閉塞がなければ何もしません。
 *                  すべての経路の閉塞では、FIN を受けた場合と同じく切断を通知し、受信の状態を初期化します。
 *                  一部の経路の閉塞では、その経路だけを切断します。
 */
void thread_recv_block_apply(thread_recv_slot *slot);

#endif
