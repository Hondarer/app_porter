/**
 *******************************************************************************
 *  @file           potr_service_renew_group_key.c
 *  @brief          グループ鍵を替えることを求める potr_service_renew_group_key 関数を提供します。
 *******************************************************************************
 */
#include <inttypes.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/porter_spec.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/infra/potr_trace.h>
#include <porter/security/group_key_renewal.h>

/* Doxygen コメントは、宣言に記載 */

int potr_service_renew_group_key(potr_context *handle)
{
    potr_context *ctx = NULL;
    int ret;

    if (handle == NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_service_renew_group_key: handle is NULL");
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ret = potr_internal_handle_acquire(handle, &ctx);
    if (ret != POTR_OK)
    {
        return ret;
    }

    /* スレッドは、証明書方式の一対多の送信者だけが起動する。 */
    if (ctx->group_key_renewal.thread == NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_service_renew_group_key: service_id=%" PRId64 " is not a one-to-many sender with cert auth",
                   ctx->service.service_id);
        ret = POTR_ERR_UNSUPPORTED;
    }
    else if (potr_internal_block_is_service_blocked(ctx))
    {
        ret = POTR_ERR_BLOCKED;
    }
    else
    {
        potr_internal_group_key_renewal_request(ctx);
    }

    potr_internal_handle_release(ctx);

    return ret;
}
