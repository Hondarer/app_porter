/**
 *******************************************************************************
 *  @file           potr_service_block.c
 *  @brief          通信を閉塞、解除、一覧する関数を提供します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/26
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <inttypes.h>
#include <stddef.h>

#include <cplat/base/platform.h>
#include <porter/infra/potr_trace.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/porter_spec.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/thread/potr_block_apply.h>

static int change_block(potr_context *handle, const potr_block_peer *peer, size_t path_index, int is_add);

/* Doxygen コメントは、宣言に記載 */

int potr_service_block(potr_context *handle, const potr_block_peer *peer, size_t path_index)
{
    return change_block(handle, peer, path_index, 1);
}

/* Doxygen コメントは、宣言に記載 */

int potr_service_unblock(potr_context *handle, const potr_block_peer *peer, size_t path_index)
{
    return change_block(handle, peer, path_index, 0);
}

/* Doxygen コメントは、宣言に記載 */

int potr_service_get_blocks(potr_context *handle, potr_block_info *items, size_t capacity, size_t *total)
{
    potr_internal_block_target target;
    potr_context *ctx = NULL;
    int ret;

    if (handle == NULL || total == NULL || (items == NULL && capacity != 0U))
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_service_get_blocks: invalid argument (handle=%p items=%p capacity=%zu total=%p)",
                   (const void *)handle, (const void *)items, capacity, (const void *)total);
        return POTR_ERR_INVALID_ARGUMENT;
    }

    *total = 0U;
    ret = potr_internal_handle_acquire(handle, &ctx);
    if (ret != POTR_OK)
    {
        return ret;
    }

    ret = potr_internal_block_resolve(ctx, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS, &target);

    if (ret == POTR_OK)
    {
        *total = potr_internal_block_list(ctx, items, capacity);
    }

    potr_internal_handle_release(ctx);

    return ret;
}

/* 対象を検査し、is_add が 1 なら閉塞し、0 なら解除する。 */
static int change_block(potr_context *handle, const potr_block_peer *peer, size_t path_index, int is_add)
{
    const char *const function_name = (is_add != 0) ? "potr_service_block" : "potr_service_unblock";
    potr_internal_block_target target;
    potr_context *ctx = NULL;
    int ret;

    if (handle == NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "%s: handle is NULL", function_name);
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ret = potr_internal_handle_acquire(handle, &ctx);
    if (ret != POTR_OK)
    {
        return ret;
    }

    ret = potr_internal_block_resolve(ctx, peer, path_index, &target);

    if (ret == POTR_OK)
    {
        if (is_add != 0)
        {
            ret = potr_internal_block_apply_add(ctx, &target);
        }
        else
        {
            ret = potr_internal_block_apply_remove(ctx, &target);
        }
    }

    POTR_TRACE((ret == POTR_OK) ? CPLAT_TRACE_LEVEL_INFO : CPLAT_TRACE_LEVEL_ERROR,
               "%s: service_id=%" PRId64 " member_id=%u path=%zu result=%d", function_name, ctx->service.service_id,
               (peer != NULL) ? (unsigned)peer->member_id : 0U, path_index, ret);
    potr_internal_handle_release(ctx);

    return ret;
}
