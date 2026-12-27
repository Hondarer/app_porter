/**
 *******************************************************************************
 *  @file           potr_udp_send_refusal.c
 *  @brief          OS に拒まれた UDP の送出を、診断ログに残します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/26
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <assert.h>
#include <inttypes.h>
#include <stdint.h>
#include <string.h>

#include <cplat/base/error.h>
#include <cplat/base/result.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/crt/stdio.h>
#include <cplat/crt/stdlib.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>

#include <porter/infra/potr_trace.h>
#include <porter/infra/potr_udp_send_refusal.h>
#include <porter/porter_result.h>

/** 同じエラーが続く間の、診断ログの出力の間隔 [秒]。 */
#define REPORT_INTERVAL_SECONDS 60

/** 状態を最初に確保する数。足りなくなるたびに 2 倍にする。 */
#define INITIAL_CAPACITY 8U

static_assert(POTR_UDP_SEND_REFUSAL_MAX % INITIAL_CAPACITY == 0U &&
                  ((POTR_UDP_SEND_REFUSAL_MAX / INITIAL_CAPACITY) &
                   (POTR_UDP_SEND_REFUSAL_MAX / INITIAL_CAPACITY - 1U)) == 0U,
              "porter: doubling INITIAL_CAPACITY must reach POTR_UDP_SEND_REFUSAL_MAX exactly");

static potr_internal_udp_send_refusal *find_refusal(const potr_internal_udp_send_refusals *refusals,
                                                    const cplat_ipv4_endpoint *endpoint);
static potr_internal_udp_send_refusal *add_refusal(potr_internal_udp_send_refusals *refusals);
static void note_sent(potr_context *ctx, int path_idx, const cplat_ipv4_endpoint *endpoint);
static void note_refused(potr_context *ctx, int path_idx, const cplat_ipv4_endpoint *endpoint, int result,
                         const cplat_error *detail);
static int is_same_error(const potr_internal_udp_send_refusal *refusal, int result, const cplat_error *detail);
static int is_report_due(const potr_internal_udp_send_refusal *refusal, const cplat_monotonic_time *now);
static void write_refused(const potr_context *ctx, int path_idx, const cplat_ipv4_endpoint *endpoint, int result,
                          const cplat_error *detail, uint64_t refused_count);

/* Doxygen コメントは、宣言に記載 */

void potr_internal_udp_send_refusal_note(potr_context *ctx, int path_idx, const cplat_ipv4_endpoint *endpoint,
                                         int result, const cplat_error *detail)
{
    if (result == POTR_OK)
    {
        /* 拒まれている宛先がない間は、送出のたびの負荷を増やさない。 */
        if (ctx->udp_send_refusals[path_idx].count != 0U)
        {
            note_sent(ctx, path_idx, endpoint);
        }
    }
    else if (result != POTR_ERR_CANCELED)
    {
        note_refused(ctx, path_idx, endpoint, result, detail);
    }
}

/* 宛先の状態を返す。拒まれていない宛先の場合は NULL を返す。 */
static potr_internal_udp_send_refusal *find_refusal(const potr_internal_udp_send_refusals *refusals,
                                                    const cplat_ipv4_endpoint *endpoint)
{
    uint32_t i;

    for (i = 0U; i < refusals->count; i++)
    {
        if (refusals->entries[i].endpoint.address == endpoint->address &&
            refusals->entries[i].endpoint.port == endpoint->port)
        {
            return &refusals->entries[i];
        }
    }

    return NULL;
}

/*
 * 新しい宛先の状態の領域を、0 で初期化して返す。メモリを確保できない場合は NULL を返す。
 * 上限に達している場合は、最後の出力が最も古い宛先の状態を捨てる。
 * 拒まれ続けている宛先は一定の間隔で出力するため、最も古いのは、送る相手でなくなった宛先である。
 */
static potr_internal_udp_send_refusal *add_refusal(potr_internal_udp_send_refusals *refusals)
{
    potr_internal_udp_send_refusal *refusal;

    if (refusals->count == POTR_UDP_SEND_REFUSAL_MAX)
    {
        uint32_t i;

        refusal = &refusals->entries[0];

        for (i = 1U; i < refusals->count; i++)
        {
            int order = 0;

            if (cplat_monotonic_time_compare(&refusals->entries[i].reported_at, &refusal->reported_at, &order) ==
                    CPLAT_OK &&
                order < 0)
            {
                refusal = &refusals->entries[i];
            }
        }
    }
    else
    {
        if (refusals->count == refusals->capacity)
        {
            const uint32_t capacity = (refusals->capacity == 0U) ? INITIAL_CAPACITY : refusals->capacity * 2U;
            potr_internal_udp_send_refusal *entries = (potr_internal_udp_send_refusal *)cplat_realloc(
                refusals->entries, (size_t)capacity, sizeof(*refusals->entries));

            if (entries == NULL)
            {
                return NULL;
            }

            refusals->entries = entries;
            refusals->capacity = capacity;
        }

        refusal = &refusals->entries[refusals->count];
        refusals->count++;
    }

    memset(refusal, 0, sizeof(*refusal));

    return refusal;
}

/* 送出できた宛先が拒まれていた場合は、回復したことを出力し、状態を捨てる。 */
static void note_sent(potr_context *ctx, int path_idx, const cplat_ipv4_endpoint *endpoint)
{
    potr_internal_udp_send_refusals *refusals = &ctx->udp_send_refusals[path_idx];
    potr_internal_udp_send_refusal *refusal = find_refusal(refusals, endpoint);
    char ip_str[CPLAT_IPV4_ADDR_TEXT_SIZE] = "";

    if (refusal == NULL)
    {
        return;
    }

    /* 診断のための変換であり、失敗した場合は宛先を空のまま出力するため、戻り値は明示的に破棄する。 */
    (void)cplat_ipv4_to_string(endpoint->address, ip_str, sizeof(ip_str), NULL);
    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
               "udp_send[service_id=%" PRId64 " path=%d]: %s:%u recovered, %" PRIu64 " packet(s) refused in total",
               ctx->service.service_id, path_idx, ip_str, (unsigned)cplat_ntoh16(endpoint->port), refusal->total_count);

    /* 順序に意味はないため、空いた位置を最後の状態で埋める。 */
    refusals->count--;
    *refusal = refusals->entries[refusals->count];
}

/* 拒まれた送出を数え、契機に当てはまる場合は出力する。 */
static void note_refused(potr_context *ctx, int path_idx, const cplat_ipv4_endpoint *endpoint, int result,
                         const cplat_error *detail)
{
    potr_internal_udp_send_refusals *refusals = &ctx->udp_send_refusals[path_idx];
    potr_internal_udp_send_refusal *refusal = find_refusal(refusals, endpoint);
    cplat_monotonic_time now = {0, 0};
    const int has_time = (cplat_monotonic_time_now(&now) == CPLAT_OK);

    if (refusal == NULL)
    {
        write_refused(ctx, path_idx, endpoint, result, detail, 0U);

        refusal = add_refusal(refusals);
        if (refusal == NULL)
        {
            return;
        }

        refusal->endpoint = *endpoint;
        refusal->total_count = 1U;
    }
    else
    {
        refusal->total_count++;
        refusal->unreported_count++;

        /* 時刻を取得できない場合は、経過時間による出力だけを見送る。 */
        if (is_same_error(refusal, result, detail) != 0 && (!has_time || is_report_due(refusal, &now) == 0))
        {
            return;
        }

        write_refused(ctx, path_idx, endpoint, result, detail, refusal->unreported_count);
    }

    refusal->unreported_count = 0U;
    refusal->result = result;
    refusal->detail = *detail;

    if (has_time)
    {
        refusal->reported_at = now;
    }
}

/* 前に出力したエラーと同じかを返す。OS のエラーがない失敗どうしは、結果コードで見分ける。 */
static int is_same_error(const potr_internal_udp_send_refusal *refusal, int result, const cplat_error *detail)
{
    return refusal->result == result && refusal->detail.domain == detail->domain &&
           refusal->detail.code == detail->code;
}

/* 前の出力から、出力の間隔を過ぎたかを返す。 */
static int is_report_due(const potr_internal_udp_send_refusal *refusal, const cplat_monotonic_time *now)
{
    const cplat_timespan interval = {REPORT_INTERVAL_SECONDS, 0};
    cplat_timespan elapsed = {0, 0};
    int order = 0;

    return cplat_monotonic_time_difference(now, &refusal->reported_at, &elapsed) == CPLAT_OK &&
           cplat_timespan_compare(&elapsed, &interval, &order) == CPLAT_OK && order >= 0;
}

/* 拒まれたことを出力する。refused_count は前の出力から拒まれた件数で、最初の出力では 0 を渡して省く。 */
static void write_refused(const potr_context *ctx, int path_idx, const cplat_ipv4_endpoint *endpoint, int result,
                          const cplat_error *detail, uint64_t refused_count)
{
    char ip_str[CPLAT_IPV4_ADDR_TEXT_SIZE] = "";
    char count_str[64] = "";
    const char *reason = (result == POTR_ERR_TIMEOUT) ? " (send buffer stayed full)" : "";

    /* 診断のための変換であり、失敗した場合は項目を空のまま出力するため、戻り値は明示的に破棄する。 */
    (void)cplat_ipv4_to_string(endpoint->address, ip_str, sizeof(ip_str), NULL);

    if (refused_count != 0U)
    {
        (void)cplat_snprintf(count_str, sizeof(count_str), ", %" PRIu64 " packet(s) refused since the last report",
                             refused_count);
    }

    if (cplat_error_is_set(detail))
    {
        POTR_TRACE_SOCKET_FAILURE(
            CPLAT_TRACE_LEVEL_WARNING, detail, "udp_send[service_id=%" PRId64 " path=%d]: %s:%u refused%s%s",
            ctx->service.service_id, path_idx, ip_str, (unsigned)cplat_ntoh16(endpoint->port), reason, count_str);
    }
    else
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "udp_send[service_id=%" PRId64 " path=%d]: %s:%u refused%s%s: result=%d",
                   ctx->service.service_id, path_idx, ip_str, (unsigned)cplat_ntoh16(endpoint->port), reason, count_str,
                   result);
    }
}
