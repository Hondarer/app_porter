/**
 *******************************************************************************
 *  @file           thread_recv_report.c
 *  @brief          片方向 UDP 受信者の受信状態を周期的に報告します。
 *
 *******************************************************************************
 */
#include <cplat/crypto/random.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>
#include <porter/porter_result.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/trace/trace_point.h>
#include <porter/protocol/packet.h>
#include "thread_recv_report.h"

static int send_report(potr_context *ctx);

/* Doxygen コメントは、宣言に記載 */

int thread_recv_report_interval(const potr_context *ctx, cplat_timespan *interval_out)
{
    cplat_timespan interval = ctx->health_interval.value;

    if (ctx->service.type == POTR_TYPE_MULTICAST || ctx->service.type == POTR_TYPE_BROADCAST)
    {
        uint32_t random_value;
        int64_t interval_ns;
        int64_t jitter_ns;
        int64_t range;
        cplat_timespan jitter;

        if (cplat_timespan_to_nanoseconds(&interval, &interval_ns) != CPLAT_OK || interval_ns < 0 ||
            interval_ns > (INT64_MAX - 1) / 3)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }

        range = interval_ns / 2 + 1;

        if (cplat_random_bytes(&random_value, sizeof(random_value)) != CPLAT_OK)
        {
            return POTR_ERR_IO;
        }

        jitter_ns = (int64_t)((uint64_t)random_value % (uint64_t)range);
        if (cplat_timespan_from_nanoseconds(jitter_ns, &jitter) != CPLAT_OK ||
            cplat_timespan_add(&interval, &jitter, interval_out) != CPLAT_OK)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }
    }
    else
    {
        *interval_out = interval;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_report_tick(potr_context *ctx, cplat_monotonic_time now)
{
    cplat_timespan interval;
    cplat_monotonic_time next_report_at;
    int order = 0;
    int ret;

    if (ctx->role != POTR_ROLE_RECEIVER || !is_oneway_udp_type(ctx->service.type) || is_raw_type(ctx->service.type) ||
        ctx->health_interval.control != POTR_TIME_CONTROL_VALUE || cplat_timespan_is_zero(ctx->health_interval.value))
    {
        return POTR_OK;
    }

    if (potr_internal_optional_monotonic_time_is_set(&ctx->next_report_at) &&
        (cplat_monotonic_time_compare(&now, &ctx->next_report_at.value, &order) != CPLAT_OK || order < 0))
    {
        return POTR_OK;
    }

    ret = thread_recv_report_interval(ctx, &interval);
    if (ret != POTR_OK)
    {
        return ret;
    }

    if (!potr_internal_optional_monotonic_time_is_set(&ctx->next_report_at))
    {
        ret = cplat_monotonic_time_add_timespan(&now, &interval, &next_report_at);
        if (ret != CPLAT_OK)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }

        potr_internal_optional_monotonic_time_set(&ctx->next_report_at, next_report_at);
        return POTR_OK;
    }

    ret = cplat_monotonic_time_add_timespan(&now, &interval, &next_report_at);
    if (ret != CPLAT_OK)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    potr_internal_optional_monotonic_time_set(&ctx->next_report_at, next_report_at);

    return send_report(ctx);
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_report_on_adopted(potr_context *ctx)
{
    ctx->recv_report_consecutive_data = 0U;

    if (!thread_recv_report_tracks_lag(ctx) || ctx->flow_monitored != 0)
    {
        return POTR_OK;
    }

    /* 採用時の 1 回は間隔の制限の対象外とし、臨時・周期報告の前回時刻を変えない。 */
    return send_report(ctx);
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_report_on_data_accepted(potr_context *ctx, cplat_monotonic_time now)
{
    uint32_t threshold;
    cplat_timespan interval = ctx->flow_control_config.request_interval;
    cplat_timespan elapsed;
    int order = 0;
    int ret;

    if (!thread_recv_report_tracks_lag(ctx))
    {
        return POTR_OK;
    }

    ctx->recv_report_accepted_data++;

    /* 監視対象の受信者、および OS の受信バッファーの幅がない構成では、遅れの検出と臨時の送出を行わない。 */
    if (ctx->flow_monitored != 0 || ctx->flow_receive_buffer_width < 2U)
    {
        return POTR_OK;
    }

    ctx->recv_report_consecutive_data++;
    threshold = ctx->flow_receive_buffer_width / 2U;

    if (ctx->recv_report_consecutive_data < threshold)
    {
        return POTR_OK;
    }

    ctx->recv_report_consecutive_data = 0U;
    ctx->recv_report_lag_detected++;

    if (cplat_timespan_is_zero(interval))
    {
        if (cplat_timespan_from_milliseconds(POTR_DEFAULT_FLOW_CONTROL_REQUEST_INTERVAL_MS, &interval) != CPLAT_OK)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }
    }

    if (ctx->has_ad_hoc_report != 0 &&
        (cplat_monotonic_time_difference(&now, &ctx->last_ad_hoc_report_at, &elapsed) != CPLAT_OK ||
         cplat_timespan_compare(&elapsed, &interval, &order) != CPLAT_OK || order < 0))
    {
        return POTR_OK;
    }

    ret = send_report(ctx);
    if (ret != POTR_OK)
    {
        return ret;
    }

    ctx->has_ad_hoc_report = 1;
    ctx->last_ad_hoc_report_at = now;
    ctx->recv_report_lag_sent++;

    return POTR_OK;
}

/* 受信報告パケットを組み立て、全経路へ送出する。 */
static int send_report(potr_context *ctx)
{
    potr_packet packet;
    potr_internal_packet_session_hdr shdr;
    uint8_t states[POTR_MAX_PATH];
    int ret;
    int i;

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);
    copy_path_ping_state(states, ctx->path_ping_state, POTR_MAX_PATH);
    ret = potr_internal_packet_build_ping(&packet, &shdr, 0U, states, (uint16_t)POTR_MAX_PATH);
    if (ret != POTR_OK)
    {
        return ret;
    }

    packet.flags = cplat_hton16(POTR_FLAG_REPORT);

    /*
     * unicast、multicast、broadcast の受信者は、受信報告のヘッダーに、その時点の自身の許可数の上限と送出上限を載せる。
     * seq_num は許可数の上限 (1 以上 = ack_num に送出上限がある、0 = ない)、ack_num は送出上限である。
     * パケットの数と大きさは変わらない。
     */
    {
        uint32_t send_limit = 0U;
        uint32_t max_allowance = 0U;

        if (potr_internal_flow_control_report_limit(ctx, &send_limit, &max_allowance) != 0 && max_allowance != 0U)
        {
            packet.seq_num = cplat_hton32(max_allowance);
            packet.ack_num = cplat_hton32(send_limit);
        }
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        uint8_t wire[POTR_PACKET_HEADER_SIZE + POTR_MAX_PATH + POTR_CRYPTO_TAG_SIZE];
        size_t wire_size = sizeof(wire);
        cplat_ipv4_endpoint destination = {0};
        int send_result;

        destination.address = ctx->src_addr_resolved[i];
        if (destination.address == 0U)
        {
            destination.address = ctx->peer_address[i];
        }

        destination.port = cplat_hton16(ctx->service.src_port);

        if (ctx->service.src_port == 0U)
        {
            destination.port = ctx->peer_port[i];
        }

        if (ctx->sock[i] == CPLAT_INVALID_SOCKET || destination.port == 0U || destination.address == 0U)
        {
            continue;
        }

        ret = potr_internal_packet_seal_for_context(ctx, &ctx->tx_session, &packet, wire, &wire_size);
        if (ret == POTR_ERR_DISCONNECTED && ctx->service.auth == POTR_AUTH_CERT)
        {
            continue;
        }

        if (ret != POTR_OK)
        {
            return ret;
        }

        /* REPORT は次の周期に送り直すため、戻り値は記録にだけ使う。 */
        send_result = potr_internal_udp_sendto(ctx, i, wire, wire_size, &destination, NULL);
        potr_internal_trace_point_send(ctx, i, &packet, wire, wire_size, &destination, send_result, 0);
    }

    return POTR_OK;
}
