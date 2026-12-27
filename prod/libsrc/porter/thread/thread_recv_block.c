/**
 *******************************************************************************
 *  @file           thread_recv_block.c
 *  @brief          受信スレッドにおける閉塞の反映を実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/26
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <stdint.h>

#include <cplat/base/platform.h>
#include <porter/porter_const.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>

#include "thread_recv_block.h"
#include "thread_recv_fin.h"
#include "thread_recv_session.h"

/* Doxygen コメントは、宣言に記載 */

void thread_recv_block_apply(thread_recv_slot *slot)
{
    potr_context *ctx = slot->ctx;
    const uint32_t pending = potr_internal_block_take_pending(ctx, POTR_INTERNAL_BLOCK_PENDING_ALL);
    int i;

    if (pending == 0U)
    {
        return;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        if ((pending & (1U << i)) != 0U)
        {
            /* 続けて経路状態をまとめて反映するため、状態変化の戻り値は明示的に破棄する。 */
            (void)thread_recv_set_path_ping_state(&slot->path_ping_state[i], POTR_PING_STATE_UNDEFINED);
            potr_internal_forget_sender_path(ctx, i);
        }
    }

    if ((pending & POTR_INTERNAL_BLOCK_PENDING_SERVICE) != 0U)
    {
        /* 目標の通番は、TCP の FIN_ACK だけが使う。 */
        thread_recv_fin_fire(slot, 0U);
        return;
    }

    thread_recv_sync_path_state(slot);
}
