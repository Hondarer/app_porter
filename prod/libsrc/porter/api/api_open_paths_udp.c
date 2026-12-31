/**
 *******************************************************************************
 *  @file           api_open_paths_udp.c
 *  @brief          UDP 各通信方式のソケットと経路を準備します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <inttypes.h>
#include <string.h>
#include <cplat/crt/stdlib.h>
#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/potr_peer_table.h>
#include <porter/infra/potr_trace.h>
#include <porter/infra/potr_result.h>
#include <porter/protocol/config_check.h>
#include <porter/protocol/packet.h>
#include <porter/security/potr_auth.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>

#include "api_open_paths_udp.h"
#include "api_open_paths_common.h"

static void apply_path_mtu(potr_context *ctx, int path_idx, uint32_t local_address);
static int enumerate_local_ipv4_addrs(uint32_t **addrs_out, size_t *count_out);
static int local_addrs_contains(const uint32_t *addrs, size_t count, uint32_t target_nbo);
static int open_group_path_socket(potr_context *ctx, int path_idx, const potr_internal_group_member *self,
                                  const uint32_t *local_addrs, size_t local_count, int is_open, int *rcvbuf_logged);
static void rollback_udp_paths(potr_context *ctx);
static int attach_udp_watch(cplat_socket sock, cplat_socket_watch **watch_out);
static void configure_udp_receive_buffer(const cplat_socket sock, const potr_context *ctx, int *logged);
static int bind_socket_exclusive(const potr_context *ctx, cplat_socket sock, uint32_t address, uint16_t port);
static int bind_socket_shared(const potr_context *ctx, cplat_socket sock, uint16_t port);
static int open_socket_unicast(const potr_context *ctx, const uint32_t bind_addr, const uint16_t port,
                               int *rcvbuf_logged, cplat_socket *sock_out, cplat_socket_watch **watch_out);
static int open_socket_multicast(const potr_context *ctx, int path_idx, const uint32_t join_if, const int is_receiver,
                                 int *rcvbuf_logged, cplat_socket *sock_out, cplat_socket_watch **watch_out);
static int open_socket_broadcast(const potr_context *ctx, uint16_t src_port, uint16_t dst_port, const uint32_t src_if,
                                 const int is_receiver, int *rcvbuf_logged, cplat_socket *sock_out,
                                 cplat_socket_watch **watch_out);

/* Doxygen コメントは、宣言に記載 */

/**
 *  @details
 *  UNICAST: src_addr/dst_addr ペアごとにソケットを作成します。
 */
int api_open_paths_unicast(potr_context *ctx, const potr_role role)
{
    int i;
    int result;
    int rcvbuf_logged = 0;

    if (ctx->service.dst_port == 0)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        uint32_t bind_addr;
        uint16_t bind_port;

        if (ctx->service.src_addr[i][0] == '\0' || ctx->service.dst_addr[i][0] == '\0')
        {
            break;
        }

        result = api_paths_resolve_ipv4(ctx->service.src_addr[i], &ctx->src_addr_resolved[i]);
        if (result != POTR_OK)
        {
            rollback_udp_paths(ctx);
            return result;
        }

        result = api_paths_resolve_ipv4(ctx->service.dst_addr[i], &ctx->dst_addr_resolved[i]);
        if (result != POTR_OK)
        {
            rollback_udp_paths(ctx);
            return result;
        }

        if (role == POTR_ROLE_RECEIVER)
        {
            bind_addr = ctx->dst_addr_resolved[i];
            bind_port = ctx->service.dst_port;
        }
        else
        {
            bind_addr = ctx->src_addr_resolved[i];
            bind_port = ctx->service.src_port;
        }

        result = open_socket_unicast(ctx, bind_addr, bind_port, &rcvbuf_logged, &ctx->sock[i], &ctx->udp_watch[i]);
        if (result != POTR_OK)
        {
            rollback_udp_paths(ctx);
            return result;
        }

        apply_path_mtu(ctx, i, bind_addr);
        ctx->n_path++;
    }

    if (ctx->n_path == 0)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

/**
 *  @details
 *  MULTICAST: 経路ごとに参加 NIC を決め、グループ参加済みソケットを作成します。
 */
int api_open_paths_multicast(potr_context *ctx, const potr_role role)
{
    int i;
    int result;
    int rcvbuf_logged = 0;

    if (ctx->service.dst_port == 0 || ctx->service.multicast_group[0] == '\0')
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    /*
     * 経路は src_addr が空の位置で列挙を終える。dst_addr だけの経路は使わない。
     * 受信側の参加 NIC は、dst_addr が空でなければその解決値、空なら src_addr の解決値とする。
     * 送信側は src_addr の解決値を参加 NIC とし、dst_addr は解決しない。
     */
    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        uint32_t join_if;

        if (ctx->service.src_addr[i][0] == '\0')
        {
            break;
        }

        result = api_paths_resolve_ipv4(ctx->service.src_addr[i], &ctx->src_addr_resolved[i]);
        if (result != POTR_OK)
        {
            rollback_udp_paths(ctx);
            return result;
        }

        if (role == POTR_ROLE_RECEIVER && ctx->service.dst_addr[i][0] != '\0')
        {
            result = api_paths_resolve_ipv4(ctx->service.dst_addr[i], &join_if);
            if (result != POTR_OK)
            {
                rollback_udp_paths(ctx);
                return result;
            }
        }
        else
        {
            join_if = ctx->src_addr_resolved[i];
        }

        ctx->multicast_if_resolved[i] = join_if;
        result = open_socket_multicast(ctx, i, join_if, role == POTR_ROLE_RECEIVER, &rcvbuf_logged, &ctx->sock[i],
                                       &ctx->udp_watch[i]);
        if (result != POTR_OK)
        {
            rollback_udp_paths(ctx);
            return result;
        }

        apply_path_mtu(ctx, i, join_if);
        ctx->n_path++;
    }

    if (ctx->n_path == 0)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

/**
 *  @details
 *  BROADCAST: src_addr ごとにブロードキャスト許可ソケットを作成します。
 */
int api_open_paths_broadcast(potr_context *ctx, const potr_role role)
{
    int i;
    int result;
    int rcvbuf_logged = 0;

    if (ctx->service.dst_port == 0)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    /* broadcast_addr 省略時は限定ブロードキャスト (255.255.255.255) を使用する。 */
    if (ctx->service.broadcast_addr[0] == '\0')
    {
        const char *dflt = "255.255.255.255";
        size_t len = strlen(dflt);
        memcpy(ctx->service.broadcast_addr, dflt, len + 1);
    }

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        uint32_t local_address;

        if (ctx->service.src_addr[i][0] == '\0')
        {
            break;
        }

        result = api_paths_resolve_ipv4(ctx->service.src_addr[i], &ctx->src_addr_resolved[i]);
        if (result != POTR_OK)
        {
            rollback_udp_paths(ctx);
            return result;
        }

        result = open_socket_broadcast(ctx, ctx->service.src_port, ctx->service.dst_port, ctx->src_addr_resolved[i],
                                       role == POTR_ROLE_RECEIVER, &rcvbuf_logged, &ctx->sock[i], &ctx->udp_watch[i]);
        if (result != POTR_OK)
        {
            rollback_udp_paths(ctx);
            return result;
        }

        /* 受信側の src_addr は送信者のアドレスで、自局のアドレスは設定にないため、稼働中の NIC のすべてを対象とする。 */
        local_address = (role == POTR_ROLE_RECEIVER) ? CPLAT_IPV4_ADDR_ANY : ctx->src_addr_resolved[i];
        apply_path_mtu(ctx, i, local_address);
        ctx->n_path++;
    }

    if (ctx->n_path == 0)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

/**
 *  @details
 *  UNICAST_BIDIR (1:1): 動的 RECEIVER または src/dst ペア ループでソケットを作成します。
 */
int api_open_paths_unicast_bidir(potr_context *ctx, const potr_role role)
{
    int result;
    int rcvbuf_logged = 0;

    ctx->is_multi_peer = 0;

    /* dst_port は必須。 */
    if (ctx->service.dst_port == 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_service_open: service_id=%" PRId64 " UNICAST_BIDIR requires"
                   " dst_port (non-zero)",
                   ctx->service.service_id);
        return POTR_ERR_INVALID_CONFIG;
    }

    if (role == POTR_ROLE_RECEIVER && ctx->service.src_addr[0][0] == '\0')
    {
        /*
         * 動的 1:1 RECEIVER: src_addr 省略 → dst_addr:dst_port に bind し、
         * 最初の受信パケットから SENDER のアドレスを動的学習する。
         */
        uint32_t bind_addr;

        if (ctx->service.dst_addr[0][0] == '\0')
        {
            bind_addr = CPLAT_IPV4_ADDR_ANY;
        }
        else
        {
            result = api_paths_resolve_ipv4(ctx->service.dst_addr[0], &bind_addr);
            if (result != POTR_OK)
            {
                return result;
            }

            ctx->dst_addr_resolved[0] = bind_addr;
        }

        result = open_socket_unicast(ctx, bind_addr, ctx->service.dst_port, &rcvbuf_logged, &ctx->sock[0],
                                     &ctx->udp_watch[0]);
        if (result != POTR_OK)
        {
            rollback_udp_paths(ctx);
            return result;
        }

        apply_path_mtu(ctx, 0, bind_addr);
        ctx->n_path = 1;
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                   "potr_service_open: service_id=%" PRId64 " UNICAST_BIDIR 1:1 dynamic RECEIVER"
                   " bind dst_port=%u",
                   ctx->service.service_id, (unsigned)ctx->service.dst_port);
        return POTR_OK;
    }

    /*
     * 1:1 モード: src_addr/dst_addr ペア ループ。
     * SENDER は src_addr 省略時に INADDR_ANY で bind する (OS がアダプターを自動選択)。
     * RECEIVER はここには src_addr がある場合のみ到達する。
     */
    {
        int i;

        for (i = 0; i < (int)POTR_MAX_PATH; i++)
        {
            uint32_t bind_addr;

            /*
             * dst_addr が空 → パス終端。
             * RECEIVER は src_addr も必要 (src_addr なし RECEIVER は上で処理済み)。
             */
            if (ctx->service.dst_addr[i][0] == '\0')
            {
                break;
            }

            if (role == POTR_ROLE_RECEIVER && ctx->service.src_addr[i][0] == '\0')
            {
                break;
            }

            if (ctx->service.src_addr[i][0] != '\0')
            {
                result = api_paths_resolve_ipv4(ctx->service.src_addr[i], &ctx->src_addr_resolved[i]);
                if (result != POTR_OK)
                {
                    rollback_udp_paths(ctx);
                    return result;
                }
            }

            result = api_paths_resolve_ipv4(ctx->service.dst_addr[i], &ctx->dst_addr_resolved[i]);
            if (result != POTR_OK)
            {
                rollback_udp_paths(ctx);
                return result;
            }

            if (role == POTR_ROLE_SENDER)
            {
                /* src_addr 省略時は INADDR_ANY で bind し、OS がアダプターを自動選択する。 */
                if (ctx->service.src_addr[i][0] != '\0')
                {
                    bind_addr = ctx->src_addr_resolved[i];
                }
                else
                {
                    bind_addr = CPLAT_IPV4_ADDR_ANY;
                }

                result = open_socket_unicast(ctx, bind_addr, ctx->service.src_port, &rcvbuf_logged, &ctx->sock[i],
                                             &ctx->udp_watch[i]);
            }
            else
            {
                /* RECEIVER: dst_addr:dst_port で bind する。 */
                bind_addr = ctx->dst_addr_resolved[i];
                result = open_socket_unicast(ctx, bind_addr, ctx->service.dst_port, &rcvbuf_logged, &ctx->sock[i],
                                             &ctx->udp_watch[i]);
            }

            if (result != POTR_OK)
            {
                rollback_udp_paths(ctx);
                return result;
            }

            apply_path_mtu(ctx, i, bind_addr);
            ctx->n_path++;
        }

        if (ctx->n_path == 0)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

/**
 *  @details
 *  UNICAST_BIDIR_N1 (N:1 サーバー): dst_addr[i]:dst_port ごとにソケットを bind し、
 *  ピア テーブルを初期化します。dst_addr がすべて省略されている場合は INADDR_ANY で
 *  1 ソケットのみ作成します。
 */
int api_open_paths_unicast_bidir_n1(potr_context *ctx)
{
    int i;
    int result;
    int rcvbuf_logged = 0;

    ctx->is_multi_peer = 1;

    /* dst_port は必須。 */
    if (ctx->service.dst_port == 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_service_open: service_id=%" PRId64 " UNICAST_BIDIR_N1 requires"
                   " dst_port (non-zero)",
                   ctx->service.service_id);
        return POTR_ERR_INVALID_CONFIG;
    }

    if (ctx->service.dst_addr[0][0] == '\0')
    {
        /* dst_addr すべて省略: INADDR_ANY で 1 ソケットを作成する。 */
        uint32_t any_addr;
        any_addr = CPLAT_IPV4_ADDR_ANY;
        result = open_socket_unicast(ctx, any_addr, ctx->service.dst_port, &rcvbuf_logged, &ctx->sock[0],
                                     &ctx->udp_watch[0]);
        if (result != POTR_OK)
        {
            rollback_udp_paths(ctx);
            return result;
        }

        apply_path_mtu(ctx, 0, any_addr);
        ctx->n_path = 1;
    }
    else
    {
        /* dst_addr[i] を列挙してパスごとにソケットを作成する。 */
        for (i = 0; i < (int)POTR_MAX_PATH; i++)
        {
            uint32_t bind_addr;

            if (ctx->service.dst_addr[i][0] == '\0')
            {
                break;
            }

            result = api_paths_resolve_ipv4(ctx->service.dst_addr[i], &bind_addr);
            if (result != POTR_OK)
            {
                rollback_udp_paths(ctx);
                return result;
            }

            ctx->dst_addr_resolved[i] = bind_addr;
            result = open_socket_unicast(ctx, bind_addr, ctx->service.dst_port, &rcvbuf_logged, &ctx->sock[i],
                                         &ctx->udp_watch[i]);
            if (result != POTR_OK)
            {
                rollback_udp_paths(ctx);
                return result;
            }

            apply_path_mtu(ctx, i, bind_addr);
            ctx->n_path = i + 1;
        }
    }

    /* ピア テーブルを初期化する。 */
    ctx->max_peers = (int)ctx->service.max_peers;
    if (ctx->max_peers <= 0)
    {
        ctx->max_peers = (int)POTR_DEFAULT_MAX_PEERS;
    }

    result = potr_internal_peer_table_init(ctx);
    if (result != POTR_OK)
    {
        rollback_udp_paths(ctx);
        return result;
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
               "potr_service_open: service_id=%" PRId64 " UNICAST_BIDIR_N1"
               " (max_peers=%d src_port_filter=%u) bind dst_port=%u n_path=%d",
               ctx->service.service_id, ctx->max_peers, (unsigned)ctx->service.src_port,
               (unsigned)ctx->service.dst_port, ctx->n_path);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int api_open_paths_unicast_raw_group(potr_context *ctx)
{
    const potr_internal_group_member *self;
    uint32_t *local_addrs = NULL;
    size_t local_count = 0U;
    size_t m;
    int p;
    int bound_count = 0;
    int max_enabled = -1;
    int rcvbuf_logged = 0;
    int result;

    if (ctx == NULL || ctx->group_members == NULL || ctx->group_self_index < 0 ||
        (size_t)ctx->group_self_index >= ctx->group_member_count)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    ctx->is_multi_peer = 1;
    self = &ctx->group_members[ctx->group_self_index];

    if (ctx->service.port == 0U)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    result = enumerate_local_ipv4_addrs(&local_addrs, &local_count);
    if (result != POTR_OK)
    {
        return result;
    }

    ctx->group_bind_retry_pending = 0;

    for (p = 0; p < (int)POTR_MAX_PATH; p++)
    {
        if (self->path_present[p] == 0U)
        {
            continue;
        }

        ctx->group_path_enabled[p] = 1U;

        if (p > max_enabled)
        {
            max_enabled = p;
        }

        result = open_group_path_socket(ctx, p, self, local_addrs, local_count, 1, &rcvbuf_logged);
        if (result == POTR_OK)
        {
            bound_count++;
        }
        else if (result == POTR_ERR_NOT_FOUND)
        {
            ctx->group_bind_retry_pending = 1;
        }
        else
        {
            cplat_free(local_addrs);
            ctx->n_path = max_enabled + 1;
            rollback_udp_paths(ctx);
            return result;
        }
    }

    cplat_free(local_addrs);

    if (bound_count == 0)
    {
        ctx->n_path = max_enabled + 1;
        rollback_udp_paths(ctx);
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_service_open: service_id=%" PRId64 " UNICAST_RAW_GROUP member_id=%u has no bindable paths",
                   ctx->service.service_id, (unsigned)ctx->self_member_id);
        return POTR_ERR_IO;
    }

    ctx->n_path = max_enabled + 1;

    if (ctx->group_bind_retry_pending != 0)
    {
        cplat_monotonic_time now;

        if (cplat_monotonic_time_now(&now) == CPLAT_OK && ctx->health_interval.control == POTR_TIME_CONTROL_VALUE)
        {
            (void)cplat_monotonic_time_add_timespan(&now, &ctx->health_interval.value, &ctx->group_next_bind_retry_at);
        }
    }

    ctx->max_peers = (int)ctx->service.max_peers;
    if (ctx->max_peers <= 0)
    {
        ctx->max_peers = (int)POTR_DEFAULT_MAX_PEERS;
    }

    result = potr_internal_peer_table_init(ctx);
    if (result != POTR_OK)
    {
        rollback_udp_paths(ctx);
        return result;
    }

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    for (m = 0U; m < ctx->group_member_count; m++)
    {
        if (ctx->group_members[m].is_range != 0 || ctx->group_members[m].member_id == ctx->self_member_id)
        {
            continue;
        }

        if (potr_internal_peer_create_group_fixed(ctx, &ctx->group_members[m]) == NULL)
        {
            cplat_local_lock_unlock(ctx->peers_mutex);
            potr_internal_peer_table_dispose(ctx);
            rollback_udp_paths(ctx);
            return POTR_ERR_OUT_OF_MEMORY;
        }
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
               "potr_service_open: service_id=%" PRId64 " UNICAST_RAW_GROUP member_id=%u"
               " port=%u max_peers=%d bound_paths=%d retry_pending=%d",
               ctx->service.service_id, (unsigned)ctx->self_member_id, (unsigned)ctx->service.port, ctx->max_peers,
               bound_count, ctx->group_bind_retry_pending);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int api_group_retry_unbound_paths(potr_context *ctx, cplat_monotonic_time now)
{
    const potr_internal_group_member *self;
    uint32_t *local_addrs = NULL;
    size_t local_count = 0U;
    int order = 0;
    int pending = 0;
    int bound_any = 0;
    int rcvbuf_logged = 1;
    int p;

    if (ctx == NULL || !is_group_type(ctx->service.type) || ctx->group_bind_retry_pending == 0 ||
        ctx->group_members == NULL || ctx->group_self_index < 0)
    {
        return 0;
    }

    if (cplat_monotonic_time_compare(&now, &ctx->group_next_bind_retry_at, &order) != CPLAT_OK || order < 0)
    {
        return 0;
    }

    if (ctx->health_interval.control == POTR_TIME_CONTROL_VALUE)
    {
        (void)cplat_monotonic_time_add_timespan(&now, &ctx->health_interval.value, &ctx->group_next_bind_retry_at);
    }

    if (enumerate_local_ipv4_addrs(&local_addrs, &local_count) != POTR_OK)
    {
        return 0;
    }

    self = &ctx->group_members[ctx->group_self_index];

    for (p = 0; p < ctx->n_path && p < (int)POTR_MAX_PATH; p++)
    {
        int rc;

        if (ctx->group_path_enabled[p] == 0U || ctx->sock[p] != CPLAT_INVALID_SOCKET)
        {
            continue;
        }

        rc = open_group_path_socket(ctx, p, self, local_addrs, local_count, 0, &rcvbuf_logged);
        if (rc == POTR_OK)
        {
            bound_any = 1;
        }
        else
        {
            pending = 1;
        }
    }

    cplat_free(local_addrs);
    ctx->group_bind_retry_pending = pending;

    return bound_any;
}

/*
 * 経路が使う自局の NIC の MTU から、1 パケットのペイロードの最大長を求め、全経路の最小値へ反映する。
 * local_address には、経路が使う自局のアドレスを指定する。設定にない場合は CPLAT_IPV4_ADDR_ANY とし、
 * 稼働中の NIC (ループバックを除く) の最小値を使う。
 * MTU を取得できない経路と、上限のない経路 (UINT32_MAX。Windows のループバックなど) は計算に含めない。
 * 使用中の MTU の変更は監視しない。
 */
static void apply_path_mtu(potr_context *ctx, int path_idx, uint32_t local_address)
{
    const uint32_t header_size = (uint32_t)(POTR_INTERNAL_IPV4_UDP_HEADER_SIZE + POTR_PACKET_HEADER_SIZE);
    uint32_t mtu = 0U;
    uint32_t limit = POTR_INTERNAL_PAYLOAD_MIN;
    uint32_t current;
    int query_result;

    query_result = cplat_net_local_ipv4_mtu(local_address, &mtu);
    if (query_result != CPLAT_OK)
    {
        char ip_str[CPLAT_IPV4_ADDR_TEXT_SIZE] = "";

        /* 失敗してもログの表示だけに影響するため、戻り値は明示的に破棄する。 */
        (void)cplat_ipv4_to_string(local_address, ip_str, sizeof(ip_str), NULL);
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
                   "mtu[service_id=%" PRId64 "]: path=%d addr=%s MTU is not available (rc=%d), not used for the"
                   " payload limit",
                   ctx->service.service_id, path_idx, ip_str, query_result);
        return;
    }

    if (mtu == UINT32_MAX)
    {
        return;
    }

    if (mtu >= header_size + POTR_INTERNAL_PAYLOAD_MIN)
    {
        limit = mtu - header_size;
    }
    else
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "mtu[service_id=%" PRId64 "]: path=%d mtu=%u is too small, using payload limit %u",
                   ctx->service.service_id, path_idx, (unsigned)mtu, (unsigned)limit);
    }

    current = cplat_atomic_load_u32(&ctx->mtu_payload_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    if (current != 0U && current <= limit)
    {
        return;
    }

    cplat_atomic_store_u32(&ctx->mtu_payload_limit, limit, CPLAT_MEMORY_ORDER_RELEASE);

    if (limit >= (uint32_t)ctx->global.max_payload)
    {
        return;
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
               "mtu[service_id=%" PRId64 "]: path=%d payload limit is %u (mtu=%u max_payload=%u)",
               ctx->service.service_id, path_idx, (unsigned)limit, (unsigned)mtu, (unsigned)ctx->global.max_payload);

    /* 設定の max_payload が小さい場合は、設定の検査で拒否している。 */
    if (ctx->service.auth == POTR_AUTH_CERT && limit < POTR_INTERNAL_AUTH_DATAGRAM_SIZE_MIN)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "mtu[service_id=%" PRId64 "]: path=%d payload limit %u (mtu=%u) is below %u, certificate handshake"
                   " cannot be completed",
                   ctx->service.service_id, path_idx, (unsigned)limit, (unsigned)mtu,
                   (unsigned)POTR_INTERNAL_AUTH_DATAGRAM_SIZE_MIN);
    }
}

static int enumerate_local_ipv4_addrs(uint32_t **addrs_out, size_t *count_out)
{
    size_t count = 0U;
    uint32_t *addrs = NULL;
    int rc;

    *addrs_out = NULL;
    *count_out = 0U;

    rc = cplat_net_local_ipv4_addresses(NULL, 0U, &count);
    if (rc != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    if (count == 0U)
    {
        return POTR_OK;
    }

    for (;;)
    {
        size_t actual = 0U;

        addrs = (uint32_t *)cplat_malloc(count * sizeof(uint32_t));
        if (addrs == NULL)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }

        rc = cplat_net_local_ipv4_addresses(addrs, count, &actual);
        if (rc == CPLAT_OK)
        {
            *addrs_out = addrs;
            *count_out = actual;
            return POTR_OK;
        }

        cplat_free(addrs);
        addrs = NULL;

        if (rc == CPLAT_ERR_BUFFER_TOO_SMALL && actual > count)
        {
            count = actual;
            continue;
        }

        return POTR_ERR_IO;
    }
}

static int local_addrs_contains(const uint32_t *addrs, size_t count, uint32_t target_nbo)
{
    size_t i;

    for (i = 0U; i < count; i++)
    {
        if (addrs[i] == target_nbo)
        {
            return 1;
        }
    }

    return 0;
}

static int open_group_path_socket(potr_context *ctx, int path_idx, const potr_internal_group_member *self,
                                  const uint32_t *local_addrs, size_t local_count, int is_open, int *rcvbuf_logged)
{
    uint32_t bind_ip = 0U;
    cplat_socket sock = CPLAT_INVALID_SOCKET;
    cplat_socket_watch *watch = NULL;
    int rc;

    if (ctx->group_has_bind_addr[path_idx] != 0U)
    {
        if (!local_addrs_contains(local_addrs, local_count, ctx->group_bind_addr[path_idx]))
        {
            char ip_str[CPLAT_IPV4_ADDR_TEXT_SIZE];
            (void)cplat_ipv4_to_string(ctx->group_bind_addr[path_idx], ip_str, sizeof(ip_str), NULL);
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "group_bind: service_id=%" PRId64
                       " member_id=%u path=%d addr=%s not assigned locally, will retry",
                       ctx->service.service_id, (unsigned)ctx->self_member_id, path_idx, ip_str);
            return POTR_ERR_NOT_FOUND;
        }

        bind_ip = ctx->group_bind_addr[path_idx];
    }
    else
    {
        size_t i;
        size_t match_count = 0U;

        for (i = 0U; i < local_count; i++)
        {
            if (potr_internal_ipv4_range_contains(&self->path_range[path_idx], local_addrs[i]) != 0)
            {
                match_count++;
                bind_ip = local_addrs[i];
            }
        }

        if (match_count == 0U)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "group_bind: service_id=%" PRId64
                       " member_id=%u path=%d no local address matches roster, will retry",
                       ctx->service.service_id, (unsigned)ctx->self_member_id, path_idx);
            return POTR_ERR_NOT_FOUND;
        }

        if (match_count > 1U)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "group_bind: service_id=%" PRId64
                       " member_id=%u path=%d multiple local addresses (%zu) match range",
                       ctx->service.service_id, (unsigned)ctx->self_member_id, path_idx, match_count);

            /* 開いた後の再試行では、アドレスが 1 つに決まるまで経路を開かずに試し続ける。 */
            if (is_open)
            {
                return POTR_ERR_INVALID_CONFIG;
            }

            return POTR_ERR_NOT_FOUND;
        }
    }

    rc = open_socket_unicast(ctx, bind_ip, ctx->service.port, rcvbuf_logged, &sock, &watch);
    if (rc != POTR_OK)
    {
        return rc;
    }

    if (ctx->udp_send_mutex[path_idx] != NULL)
    {
        cplat_local_lock_lock(ctx->udp_send_mutex[path_idx], cplat_timespan_infinity());
    }

    ctx->sock[path_idx] = sock;
    ctx->udp_watch[path_idx] = watch;
    ctx->group_local_addr[path_idx] = bind_ip;

    if (ctx->udp_send_mutex[path_idx] != NULL)
    {
        cplat_local_lock_unlock(ctx->udp_send_mutex[path_idx]);
    }

    /* 開くときと、後から使い始めるときの両方でここを通る。 */
    apply_path_mtu(ctx, path_idx, bind_ip);

    return POTR_OK;
}

/* 途中失敗時に作成済みの UDP 登録とソケットを逆順で回収する。 */
static void rollback_udp_paths(potr_context *ctx)
{
    int i;

    for (i = 0; i < ctx->n_path && i < (int)POTR_MAX_PATH; i++)
    {
        if (ctx->udp_watch[i] != NULL)
        {
            cplat_socket_watch_detach(ctx->udp_watch[i]);
            ctx->udp_watch[i] = NULL;
        }

        if (ctx->sock[i] != CPLAT_INVALID_SOCKET)
        {
            cplat_socket_close(ctx->sock[i]);
            ctx->sock[i] = CPLAT_INVALID_SOCKET;
        }
    }

    ctx->n_path = 0;
}

/* 作成済み UDP ソケットを watch へ登録する。失敗時はソケットを閉じてエラーを返す。 */
static int attach_udp_watch(cplat_socket sock, cplat_socket_watch **watch_out)
{
    cplat_error detail;
    int rc;

    *watch_out = NULL;
    cplat_error_clear(&detail);
    rc = cplat_socket_watch_attach(sock, watch_out, &detail);
    if (rc != CPLAT_OK)
    {
        POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail, "socket watch attach failed");
        cplat_socket_close(sock);
        return potr_internal_result_from_socket_result(rc, &detail);
    }

    return POTR_OK;
}

/*
 * UDP ソケットの OS 受信バッファーの拡大を要求し、結果を確認する。
 * 要求より小さい場合と確かめられない場合は、サービスごとに 1 回、警告を出力する。
 * 要求しない設定 (実効値 0) の場合は何もしない。失敗してもエラーにはせず続行する。
 */
static void configure_udp_receive_buffer(const cplat_socket sock, const potr_context *ctx, int *logged)
{
    uint32_t requested_size = resolve_udp_receive_buffer_size(&ctx->service, &ctx->global);
    cplat_error detail;
    size_t actual_size = 0U;
    int set_ret;
    int get_ret;

    if (requested_size == 0U)
    {
        return;
    }

    /*
     * OS の受信バッファーの拡大を要求する。
     * Linux は設定値を 2 倍にして保持し net.core.rmem_max で切り詰めるため、
     * 取得値そのものが要求値未満かで不足を判定する。
     * see: https://man7.org/linux/man-pages/man7/socket.7.html
     */
    set_ret = cplat_socket_set_receive_buffer_size(sock, (size_t)requested_size, &detail);
    get_ret = cplat_socket_get_receive_buffer_size(sock, &actual_size, NULL);

    if (*logged != 0)
    {
        return;
    }

    if (set_ret != CPLAT_OK || get_ret != CPLAT_OK || actual_size < (size_t)requested_size)
    {
        if (get_ret == CPLAT_OK)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "udp_receive_buffer_size[service_id=%" PRId64 "]: requested=%" PRIu32
                       " actual=%zu; check OS receive buffer settings (e.g. net.core.rmem_max on Linux)",
                       ctx->service.service_id, requested_size, actual_size);
        }
        else
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "udp_receive_buffer_size[service_id=%" PRId64 "]: requested=%" PRIu32
                       " actual=unknown; check OS receive buffer settings (e.g. net.core.rmem_max on Linux)",
                       ctx->service.service_id, requested_size);
        }

        *logged = 1;
    }
}

/*
 * 局あてのパケットを使うソケットを、ほかのソケットが同じアドレスとポートを使えない状態で bind する。
 * 共有を許すと、後から開いたプロセスが、先に開いたサービスあてのパケットを受け取ってしまうためである。
 * port は 0 の場合に OS が空いているポートを割り当てる。失敗時は記録して POTR_ERR_IO を返す。ソケットは閉じない。
 */
static int bind_socket_exclusive(const potr_context *ctx, const cplat_socket sock, const uint32_t address,
                                 const uint16_t port)
{
    cplat_ipv4_endpoint local = {0};
    cplat_error detail;

    local.address = address;
    local.port = cplat_hton16(port);

    if (cplat_socket_bind_udp_exclusive(sock, &local, &detail) != CPLAT_OK)
    {
        char ip_str[CPLAT_IPV4_ADDR_TEXT_SIZE] = "";

        /* 文字列化に失敗しても記録は続けるため、戻り値は明示的に破棄する。 */
        (void)cplat_ipv4_to_string(address, ip_str, sizeof(ip_str), NULL);
        POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail,
                                  "bind failed (service_id=%" PRId64 " addr=%s port=%u)", ctx->service.service_id,
                                  ip_str, (unsigned)port);
        return POTR_ERR_IO;
    }

    return POTR_OK;
}

/*
 * 片方向の受信役のソケットを、すべての自局アドレス (INADDR_ANY) のポートへ、ほかのソケットと共有できる状態で bind する。
 * 1 台の複数の受信役が、同じマルチキャスト グループまたはブロードキャスト アドレスのパケットを受け取れるようにするためである。
 * 共有を指定できない場合は、2 つ目以降の受信役が開けなくなるため、失敗とする。
 * 失敗時は記録して POTR_ERR_IO を返す。ソケットは閉じない。
 */
static int bind_socket_shared(const potr_context *ctx, const cplat_socket sock, const uint16_t port)
{
    cplat_ipv4_endpoint local = {0};
    cplat_error detail;

    if (cplat_socket_set_reuse_address(sock, 1, &detail) != CPLAT_OK)
    {
        POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail,
                                  "set_reuse_address failed (service_id=%" PRId64 " addr=0.0.0.0 port=%u)",
                                  ctx->service.service_id, (unsigned)port);
        return POTR_ERR_IO;
    }

    local.address = CPLAT_IPV4_ADDR_ANY;
    local.port = cplat_hton16(port);

    if (cplat_socket_bind(sock, &local, &detail) != CPLAT_OK)
    {
        POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail,
                                  "bind failed (service_id=%" PRId64 " addr=0.0.0.0 port=%u)", ctx->service.service_id,
                                  (unsigned)port);
        return POTR_ERR_IO;
    }

    return POTR_OK;
}

/*
 * ソケットを作成して bind・watch 登録する。成功時は POTR_OK を返す。
 * bind_addr: bind する IPv4 アドレス (ネットワーク バイト オーダー)。port: bind するポート番号 (0 = OS 自動選定)。
 */
static int open_socket_unicast(const potr_context *ctx, const uint32_t bind_addr, const uint16_t port,
                               int *rcvbuf_logged, cplat_socket *sock_out, cplat_socket_watch **watch_out)
{
    cplat_socket sock;
    cplat_error detail;
    int attach_ret;

    *sock_out = CPLAT_INVALID_SOCKET;
    *watch_out = NULL;

    if (cplat_socket_open(CPLAT_SOCKET_UDP, &sock, &detail) != CPLAT_OK)
    {
        POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail, "socket failed");
        return POTR_ERR_IO;
    }

    if (bind_socket_exclusive(ctx, sock, bind_addr, port) != POTR_OK)
    {
        cplat_socket_close(sock);
        return POTR_ERR_IO;
    }

    configure_udp_receive_buffer(sock, ctx, rcvbuf_logged);

    attach_ret = attach_udp_watch(sock, watch_out);
    if (attach_ret != POTR_OK)
    {
        return attach_ret;
    }

    *sock_out = sock;

    return POTR_OK;
}

/*
 * マルチキャスト ソケットを作成して bind・グループ参加・送信設定 (IF / TTL)・watch 登録する。
 * join_if: グループ参加と、送信者の bind と送信インターフェイスに使うアドレス (INADDR_ANY = OS 自動選択)。
 * is_receiver: 1 = 受信者、0 = 送信者。
 */
static int open_socket_multicast(const potr_context *ctx, int path_idx, const uint32_t join_if, const int is_receiver,
                                 int *rcvbuf_logged, cplat_socket *sock_out, cplat_socket_watch **watch_out)
{
    const potr_service_def *def = &ctx->service;
    cplat_socket sock;
    uint32_t group_addr;
    cplat_error detail;
    int bind_ret;
    int attach_ret;

    *sock_out = CPLAT_INVALID_SOCKET;
    *watch_out = NULL;

    if (cplat_socket_open(CPLAT_SOCKET_UDP, &sock, &detail) != CPLAT_OK)
    {
        POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail, "socket failed");
        return POTR_ERR_IO;
    }

    if (is_receiver)
    {
        bind_ret = bind_socket_shared(ctx, sock, def->dst_port);
    }
    else
    {
        /*
         * 送信者は、経路ごとの送信元アドレスへ bind する。
         * INADDR_ANY へ bind すると、同じ src_port を使う 2 つ目以降の経路が開けないためである。
         */
        bind_ret = bind_socket_exclusive(ctx, sock, join_if, def->src_port);
    }

    if (bind_ret != POTR_OK)
    {
        cplat_socket_close(sock);
        return POTR_ERR_IO;
    }

    /* マルチキャスト グループへ参加する (送受信ともに参加する)。 */
    if (api_paths_parse_ipv4(def->multicast_group, &group_addr) != POTR_OK)
    {
        cplat_socket_close(sock);
        return POTR_ERR_IO;
    }

    if (cplat_socket_join_multicast_group(sock, group_addr, join_if, &detail) != CPLAT_OK)
    {
        POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail, "join_multicast_group failed");
        cplat_socket_close(sock);
        return POTR_ERR_IO;
    }

    /* 送信者: マルチキャスト送信インターフェイスと実効 TTL を設定する。設定できない場合は失敗とする。 */
    if (!is_receiver)
    {
        unsigned int effective_ttl;

        if (cplat_socket_set_multicast_interface(sock, join_if, &detail) != CPLAT_OK)
        {
            POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail, "set_multicast_interface failed");
            cplat_socket_close(sock);
            return POTR_ERR_IO;
        }

        effective_ttl = potr_internal_config_effective_ttl(def->ttl);
        if (cplat_socket_set_multicast_ttl(sock, effective_ttl, &detail) != CPLAT_OK)
        {
            POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail,
                                      "set_multicast_ttl failed (service_id=%" PRId64 " path=%d ttl=%u)",
                                      def->service_id, path_idx, effective_ttl);
            cplat_socket_close(sock);
            return POTR_ERR_IO;
        }
    }

    configure_udp_receive_buffer(sock, ctx, rcvbuf_logged);

    attach_ret = attach_udp_watch(sock, watch_out);
    if (attach_ret != POTR_OK)
    {
        return attach_ret;
    }

    *sock_out = sock;

    return POTR_OK;
}

/*
 * ブロードキャスト ソケットを作成して bind・watch 登録する。
 * src_port: 送信者の送信元 bind ポート (0 = OS 自動選定)。
 * dst_port: 受信者の listen ポート / 送信者の送信先ポート (省略不可)。
 * src_if: 送信者が使用するローカル インターフェイス (INADDR_ANY = OS 自動選択)。
 * is_receiver: 1 = 受信者 (INADDR_ANY で bind)、0 = 送信者 (src_if で bind)。
 */
static int open_socket_broadcast(const potr_context *ctx, uint16_t src_port, uint16_t dst_port, const uint32_t src_if,
                                 const int is_receiver, int *rcvbuf_logged, cplat_socket *sock_out,
                                 cplat_socket_watch **watch_out)
{
    cplat_socket sock;
    cplat_error detail;
    int bind_ret;
    int attach_ret;

    *sock_out = CPLAT_INVALID_SOCKET;
    *watch_out = NULL;

    if (cplat_socket_open(CPLAT_SOCKET_UDP, &sock, &detail) != CPLAT_OK)
    {
        POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail, "socket failed");
        return POTR_ERR_IO;
    }

    if (cplat_socket_set_broadcast(sock, 1, &detail) != CPLAT_OK)
    {
        POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail, "set_broadcast failed");
        cplat_socket_close(sock);
        return POTR_ERR_IO;
    }

    /* 送信者は、経路ごとの送信元アドレスへ bind してインターフェイスを選択する。 */
    if (is_receiver)
    {
        bind_ret = bind_socket_shared(ctx, sock, dst_port);
    }
    else
    {
        bind_ret = bind_socket_exclusive(ctx, sock, src_if, src_port);
    }

    if (bind_ret != POTR_OK)
    {
        cplat_socket_close(sock);
        return POTR_ERR_IO;
    }

    configure_udp_receive_buffer(sock, ctx, rcvbuf_logged);

    attach_ret = attach_udp_watch(sock, watch_out);
    if (attach_ret != POTR_OK)
    {
        return attach_ret;
    }

    *sock_out = sock;

    return POTR_OK;
}
