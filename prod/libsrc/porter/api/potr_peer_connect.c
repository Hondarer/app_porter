/**
 *******************************************************************************
 *  @file           potr_peer_connect.c
 *  @brief          相手に接続を求める potr_peer_connect 関数を提供します。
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
#include <stdint.h>

#include <cplat/base/platform.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/crt/stdlib.h>
#include <cplat/net/byteorder.h>
#include <cplat/sync/atomic.h>
#include <cplat/sync/sync.h>
#include <porter/infra/potr_trace.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/porter_spec.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/potr_peer_table.h>
#include <porter/protocol/config_member.h>
#include <porter/security/certificate.h>
#include <porter/thread/potr_health_thread.h>

static int connect_impl(potr_context *ctx, const potr_block_peer *peer);
static int connect_target_locked(potr_context *ctx, const potr_internal_block_target *target, cplat_monotonic_time now);
static int connect_unknown_station(potr_context *ctx, const potr_internal_block_target *target);
static potr_internal_peer_context *find_peer(const potr_context *ctx, const potr_internal_block_target *target);

/* Doxygen コメントは、宣言に記載 */

int potr_peer_connect(potr_context *handle, const potr_block_peer *peer)
{
    potr_context *ctx = NULL;
    int ret;

    if (handle == NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_peer_connect: handle is NULL");
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ret = potr_internal_handle_acquire(handle, &ctx);
    if (ret != POTR_OK)
    {
        return ret;
    }

    ret = connect_impl(ctx, peer);
    potr_internal_handle_release(ctx);

    return ret;
}

static int connect_impl(potr_context *ctx, const potr_block_peer *peer)
{
    potr_internal_block_target target;
    cplat_monotonic_time now;
    int result;

    if (!is_group_type(ctx->service.type))
    {
        return POTR_ERR_UNSUPPORTED;
    }

    if (peer == NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_peer_connect: service_id=%" PRId64 " peer is NULL",
                   ctx->service.service_id);
        return POTR_ERR_INVALID_ARGUMENT;
    }

    result = potr_internal_block_resolve(ctx, peer, POTR_BLOCK_ALL_PATHS, &target);

    if (result == POTR_OK && target.member->is_range != 0 && target.address == 0U)
    {
        result = POTR_ERR_INVALID_ARGUMENT;
    }

    if (result != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_peer_connect: service_id=%" PRId64 " invalid peer (member_id=%u result=%d)",
                   ctx->service.service_id, (unsigned)peer->member_id, result);
        return result;
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    result = connect_target_locked(ctx, &target, now);
    cplat_local_lock_unlock(ctx->peers_mutex);

    return result;
}

/* 相手の状態に応じて、接続を始める。呼び出し元は peers_mutex を保持する。 */
static int connect_target_locked(potr_context *ctx, const potr_internal_block_target *target, cplat_monotonic_time now)
{
    potr_internal_peer_context *peer = find_peer(ctx, target);

    if (potr_internal_block_is_service_blocked(ctx) || (peer != NULL && potr_internal_block_is_peer_blocked(ctx, peer)))
    {
        return POTR_ERR_BLOCKED;
    }

    if (peer != NULL && cplat_atomic_load_i32(&peer->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        return POTR_OK;
    }

    if (peer == NULL)
    {
        return connect_unknown_station(ctx, target);
    }

    if (ctx->service.auth == POTR_AUTH_CERT)
    {
        potr_internal_certificate_group_connect(ctx, target->member->member_id, now);
    }

    /* 証明書方式では、鍵を確立済みの相手にだけ送られる。 */
    potr_internal_peer_send_ping(ctx, peer);

    return POTR_OK;
}

/*
 * まだ認識していない範囲の端局へ、指定されたアドレスを含む経路で PING を送る。
 * 相手の応答を受けた時点で、受信スレッドがピアを作る。証明書方式では、範囲の端局が鍵の確立を始めるため、何も送らない。
 * 呼び出し元は peers_mutex を保持する。
 */
static int connect_unknown_station(potr_context *ctx, const potr_internal_block_target *target)
{
    const potr_internal_group_member *member = target->member;
    const uint32_t blocked_paths = potr_internal_block_station_paths(ctx, member->member_id, target->address);
    potr_internal_peer_context *station;
    uint32_t paths = 0U;
    int i;

    for (i = 0; i < ctx->n_path; i++)
    {
        if (ctx->group_path_enabled[i] != 0U && member->path_present[i] != 0U &&
            potr_internal_ipv4_range_contains(&member->path_range[i], target->address) != 0)
        {
            paths |= 1U << i;
        }
    }

    if (paths != 0U && (paths & ~blocked_paths) == 0U)
    {
        return POTR_ERR_BLOCKED;
    }

    if (ctx->service.auth == POTR_AUTH_CERT)
    {
        return POTR_OK;
    }

    station = (potr_internal_peer_context *)cplat_calloc(1U, sizeof(*station));
    if (station == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    station->member_id = member->member_id;
    station->session_id = ctx->session_id;
    station->session_ts = ctx->session_ts;
    station->blocked_paths = blocked_paths;

    for (i = 0; i < ctx->n_path; i++)
    {
        if ((paths & (1U << i)) != 0U)
        {
            station->dest_addr[i].address = target->address;
            station->dest_addr[i].port = cplat_hton16(ctx->service.port);
        }
    }

    potr_internal_peer_send_ping(ctx, station);
    cplat_free(station);

    return POTR_OK;
}

/* 対象の相手のピアを返す。認識していない範囲の端局では NULL を返す。呼び出し元は peers_mutex を保持する。 */
static potr_internal_peer_context *find_peer(const potr_context *ctx, const potr_internal_block_target *target)
{
    int i;
    int p;

    for (i = 0; i < ctx->max_peers; i++)
    {
        potr_internal_peer_context *peer = &ctx->peers[i];

        if (peer->active == 0 || peer->member_id != target->member->member_id)
        {
            continue;
        }

        if (target->member->is_range == 0)
        {
            return peer;
        }

        for (p = 0; p < (int)POTR_MAX_PATH; p++)
        {
            if (!endpoint_is_unset(&peer->dest_addr[p]) && peer->dest_addr[p].address == target->address)
            {
                return peer;
            }
        }
    }

    return NULL;
}
