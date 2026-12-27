/**
 *******************************************************************************
 *  @file           path_group_context.c
 *  @brief          論理経路状態をグループ判定へ接続します。
 *
 *******************************************************************************
 */
#include <string.h>
#include <inttypes.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/porter_result.h>
#include <porter/protocol/path_group.h>
#include <porter/protocol/receiver_report.h>
#include <porter/infra/potr_trace.h>

/* Doxygen コメントは、宣言に記載 */

int potr_internal_path_group_select(potr_context *ctx, potr_internal_peer_context *peer,
                                    potr_internal_path_group_result *result)
{
    potr_internal_path_group_input input = {0};
    potr_internal_path_group_state *state;
    int i;
    potr_peer_id peer_id = POTR_PEER_NA;
    uint32_t blocked_paths;

    if (ctx == NULL || result == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (ctx->n_path < 0 || ctx->n_path > (int)POTR_MAX_PATH)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    state = &ctx->path_group_state;

    if (cplat_monotonic_time_now(&input.now) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    input.started_at = ctx->started_at;
    input.timeout = ctx->health_timeout.value;
    input.interval = ctx->health_interval.value;
    input.failback = ctx->service.group_failback.value;
    input.type = ctx->service.type;
    memcpy(input.group, ctx->service.path_group, sizeof(input.group));

    blocked_paths = potr_internal_block_service_paths(ctx);

    /*
     * TCP の fd は、接続世代を保護する tcp_lifecycle_mutex の下で採取し、callback_mutex と入れ子にしません。
     * tcp_send_mutex は、送信可能を待つ間も保持されるため、ここでは取得しません。
     */
    for (i = 0; i < ctx->n_path; i++)
    {
        if ((blocked_paths & (1U << i)) != 0U)
        {
            /* 閉塞している経路には何も送らないため、送れない経路として扱う。 */
            input.available[i] = 0U;
        }
        else if (is_tcp_type(ctx->service.type))
        {
            cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[i], cplat_timespan_infinity());
            input.available[i] = (uint8_t)(ctx->tcp_conn_fd[i] != CPLAT_INVALID_SOCKET);
            cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[i]);
        }
        else
        {
            input.available[i] = (uint8_t)(ctx->sock[i] != CPLAT_INVALID_SOCKET &&
                                           (peer == NULL || !endpoint_is_unset(&peer->dest_addr[i])));
        }
    }

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    if (peer != NULL)
    {
        state = &peer->path_group_state;
        peer_id = peer->peer_id;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        if (peer != NULL)
        {
            input.reachable[i] = (uint8_t)(peer->path_logical_alive[i] != 0);
        }
        else
        {
            input.reachable[i] = (uint8_t)(ctx->path_logical_alive[i] != 0);
        }
    }

    input.report_received = (uint8_t)ctx->report_received;

    if (is_oneway_udp_type(ctx->service.type) && !is_raw_type(ctx->service.type))
    {
        input.reported_groups = potr_internal_receiver_groups_at_locked(ctx, input.now);
    }

    potr_internal_path_group_evaluate(&input, state, state, result);

    if (result->changed)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "path_group[service_id=%" PRId64 " peer=%" PRIu64 "]: group %u -> %u",
                   ctx->service.service_id, peer_id, (unsigned)result->previous_group, (unsigned)result->next_group);
    }

    cplat_local_lock_unlock(ctx->callback_mutex);

    return POTR_OK;
}
