/**
 *******************************************************************************
 *  @file           payload_limit.c
 *  @brief          相手が知らせた 1 パケットのペイロードの上限を取り込みます。
 *  @author         Tetsuo Honda
 *  @date           2026/12/23
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <stdint.h>
#include <string.h>

#include <cplat/net/byteorder.h>
#include <cplat/sync/atomic.h>
#include <porter/porter_const.h>
#include <porter/porter_type.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/payload_limit.h>

static int is_newest_packet(const potr_internal_replay_window *window, const potr_packet *packet);

/* Doxygen コメントは、宣言に記載 */

uint32_t potr_internal_payload_limit_from_packet(const potr_internal_replay_window *window, const potr_packet *packet,
                                                 const uint8_t *wire_header)
{
    uint16_t wire_flags = 0U;

    if (packet->max_receive_payload < POTR_INTERNAL_PAYLOAD_MIN)
    {
        return 0U;
    }

    memcpy(&wire_flags, wire_header + POTR_PACKET_FLAGS_OFFSET, sizeof(wire_flags));

    if ((cplat_ntoh16(wire_flags) & POTR_FLAG_ENCRYPTED) != 0U && is_newest_packet(window, packet) == 0)
    {
        return 0U;
    }

    return (uint32_t)packet->max_receive_payload;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_payload_limit_observe(cplat_atomic_u32 *limit, const potr_internal_replay_window *window,
                                        const potr_packet *packet, const uint8_t *wire_header)
{
    uint32_t observed = potr_internal_payload_limit_from_packet(window, packet, wire_header);

    /* 値はほとんど変わらないため、変わった場合だけ書き込み、送信スレッドとのキャッシュの競合を避ける。 */
    if (observed == 0U || observed == cplat_atomic_load_u32(limit, CPLAT_MEMORY_ORDER_RELAXED))
    {
        return 0;
    }

    cplat_atomic_store_u32(limit, observed, CPLAT_MEMORY_ORDER_RELEASE);

    return 1;
}

/*
 * 受理したパケットの送出番号が、記録した最大の番号と一致するかを返す。
 * 受理したパケットの番号は、記録した最大の番号から POTR_REPLAY_WINDOW_BITS 未満の距離にあるため、
 * パケットに載る下位 96 ビットの一致だけで判定できる。
 */
static int is_newest_packet(const potr_internal_replay_window *window, const potr_packet *packet)
{
    return window->highest.lo == packet->tx_counter && (uint32_t)window->highest.hi == packet->tx_counter_high;
}
