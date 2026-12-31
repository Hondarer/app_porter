/**
 *******************************************************************************
 *  @file           packet.c
 *  @brief          パケットの構築と解析を行う機能を提供します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/macro.h>
#include <cplat/base/platform.h>
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/porter_type.h>

#include <porter/protocol/packet.h>
#include <cplat/net/byteorder.h>

static_assert(POTR_PACKET_HEADER_SIZE == POTR_PACKET_HEADER_WIRE_SIZE, "porter: packet header wire size mismatch");
static_assert(POTR_PACKET_HEADER_WIRE_SIZE == 96U, "porter: packet header must be 96 bytes");
static_assert(POTR_INTERNAL_ETHERNET_PAYLOAD_MAX == 1376U, "porter: Ethernet payload maximum must be 1376 bytes");
static_assert(POTR_DEFAULT_MAX_PAYLOAD == POTR_INTERNAL_ETHERNET_PAYLOAD_MAX,
              "porter: default max_payload must be the Ethernet payload maximum");
static_assert(offsetof(potr_packet, max_receive_payload) == 32U, "porter: max_receive_payload offset mismatch");
static_assert(offsetof(potr_packet, key_number) == 34U, "porter: key_number offset mismatch");
static_assert(offsetof(potr_packet, time_state) == 35U, "porter: time_state offset mismatch");
static_assert(offsetof(potr_packet, member_id) == 40U, "porter: member_id offset mismatch");
static_assert(offsetof(potr_packet, tx_counter_high) == 44U, "porter: tx_counter_high offset mismatch");
static_assert(offsetof(potr_packet, tx_counter) == 48U, "porter: tx_counter offset mismatch");
static_assert(offsetof(potr_packet, tx_tv_sec) == 56U, "porter: tx UTC seconds offset mismatch");
static_assert(offsetof(potr_packet, tx_tv_nsec) == 64U, "porter: tx UTC nanoseconds offset mismatch");
static_assert(offsetof(potr_packet, elapsed_sec) == 72U, "porter: elapsed seconds offset mismatch");
static_assert(offsetof(potr_packet, elapsed_nsec) == 80U, "porter: elapsed nanoseconds offset mismatch");
static_assert(offsetof(potr_packet, session_tv_nsec) == 88U, "porter: session UTC nanoseconds offset mismatch");
static_assert(offsetof(potr_packet, payload) == 96U, "porter: payload offset mismatch");
static_assert(POTR_PACKET_PAYLOAD_SIZE_OFFSET == offsetof(potr_packet, payload_size),
              "porter: payload length offset mismatch");
static_assert(POTR_PACKET_FLAGS_OFFSET == offsetof(potr_packet, flags), "porter: flags offset mismatch");

/* ワイヤー ヘッダーの各項目の位置と幅が、potr_packet のメンバーと一致することを確かめる。 */
#define PACKET_FIELD_MATCHES(member, off, size) \
    (offsetof(potr_packet, member) == (off) && CPLAT_SIZEOF_MEMBER(potr_packet, member) == (size))
static_assert(PACKET_FIELD_MATCHES(service_id, POTR_PKT_OFF_SERVICE_ID, POTR_PKT_SIZE_SERVICE_ID),
              "porter: service_id layout mismatch");
static_assert(PACKET_FIELD_MATCHES(session_tv_sec, POTR_PKT_OFF_SESSION_UTC_SEC, POTR_PKT_SIZE_SESSION_UTC_SEC),
              "porter: session_tv_sec layout mismatch");
static_assert(PACKET_FIELD_MATCHES(session_id, POTR_PKT_OFF_SESSION_ID, POTR_PKT_SIZE_SESSION_ID),
              "porter: session_id layout mismatch");
static_assert(PACKET_FIELD_MATCHES(session_tv_nsec, POTR_PKT_OFF_SESSION_UTC_NSEC, POTR_PKT_SIZE_SESSION_UTC_NSEC),
              "porter: session_tv_nsec layout mismatch");
static_assert(PACKET_FIELD_MATCHES(seq_num, POTR_PKT_OFF_SEQ_NUM, POTR_PKT_SIZE_SEQ_NUM),
              "porter: seq_num layout mismatch");
static_assert(PACKET_FIELD_MATCHES(ack_num, POTR_PKT_OFF_ACK_NUM, POTR_PKT_SIZE_ACK_NUM),
              "porter: ack_num layout mismatch");
static_assert(PACKET_FIELD_MATCHES(flags, POTR_PKT_OFF_FLAGS, POTR_PKT_SIZE_FLAGS), "porter: flags layout mismatch");
static_assert(PACKET_FIELD_MATCHES(payload_size, POTR_PKT_OFF_PAYLOAD_SIZE, POTR_PKT_SIZE_PAYLOAD_SIZE),
              "porter: payload_size layout mismatch");
static_assert(PACKET_FIELD_MATCHES(max_receive_payload, POTR_PKT_OFF_MAX_RECEIVE_PAYLOAD,
                                   POTR_PKT_SIZE_MAX_RECEIVE_PAYLOAD),
              "porter: max_receive_payload layout mismatch");
static_assert(PACKET_FIELD_MATCHES(key_number, POTR_PKT_OFF_KEY_NUMBER, POTR_PKT_SIZE_KEY_NUMBER),
              "porter: key_number layout mismatch");
static_assert(PACKET_FIELD_MATCHES(time_state, POTR_PKT_OFF_TIME_STATE, POTR_PKT_SIZE_TIME_STATE),
              "porter: time_state layout mismatch");
static_assert(PACKET_FIELD_MATCHES(protocol_version, POTR_PKT_OFF_PROTOCOL_VERSION, POTR_PKT_SIZE_PROTOCOL_VERSION),
              "porter: protocol_version layout mismatch");
static_assert(PACKET_FIELD_MATCHES(member_id, POTR_PKT_OFF_MEMBER_ID, POTR_PKT_SIZE_MEMBER_ID),
              "porter: member_id layout mismatch");
static_assert(PACKET_FIELD_MATCHES(tx_counter_high, POTR_PKT_OFF_TX_COUNTER_HIGH, POTR_PKT_SIZE_TX_COUNTER_HIGH),
              "porter: tx_counter_high layout mismatch");
static_assert(PACKET_FIELD_MATCHES(tx_counter, POTR_PKT_OFF_TX_COUNTER, POTR_PKT_SIZE_TX_COUNTER),
              "porter: tx_counter layout mismatch");
static_assert(PACKET_FIELD_MATCHES(tx_tv_sec, POTR_PKT_OFF_TX_UTC_SEC, POTR_PKT_SIZE_TX_UTC_SEC),
              "porter: tx_tv_sec layout mismatch");
static_assert(PACKET_FIELD_MATCHES(tx_tv_nsec, POTR_PKT_OFF_TX_UTC_NSEC, POTR_PKT_SIZE_TX_UTC_NSEC),
              "porter: tx_tv_nsec layout mismatch");
static_assert(PACKET_FIELD_MATCHES(elapsed_sec, POTR_PKT_OFF_ELAPSED_SEC, POTR_PKT_SIZE_ELAPSED_SEC),
              "porter: elapsed_sec layout mismatch");
static_assert(PACKET_FIELD_MATCHES(elapsed_nsec, POTR_PKT_OFF_ELAPSED_NSEC, POTR_PKT_SIZE_ELAPSED_NSEC),
              "porter: elapsed_nsec layout mismatch");
static_assert(PACKET_FIELD_MATCHES(session_tv_nsec, POTR_PKT_OFF_SESSION_UTC_NSEC, POTR_PKT_SIZE_SESSION_UTC_NSEC),
              "porter: session_tv_nsec layout mismatch");
static_assert(POTR_PKT_OFF_SESSION_UTC_NSEC + POTR_PKT_SIZE_SESSION_UTC_NSEC == POTR_PACKET_HEADER_WIRE_SIZE,
              "porter: last header field must end at the header size");

/* 外側パケットのフラグは 16 ビットの flags に収まり、各ビットが重ならないことを確かめる。 */
#define PACKET_OUTER_FLAGS_ALL \
    (POTR_FLAG_DATA | POTR_FLAG_NACK | POTR_FLAG_PING | POTR_FLAG_REJECT | POTR_FLAG_FIN | POTR_FLAG_ENCRYPTED | \
     POTR_FLAG_FIN_TARGET_VALID | POTR_FLAG_FIN_ACK | POTR_FLAG_REPORT | POTR_FLAG_HANDSHAKE | POTR_FLAG_KEY | \
     POTR_FLAG_KEY_ACK | POTR_FLAG_FLOW_CONTROL)
#define PACKET_OUTER_FLAGS_SUM \
    (POTR_FLAG_DATA + POTR_FLAG_NACK + POTR_FLAG_PING + POTR_FLAG_REJECT + POTR_FLAG_FIN + POTR_FLAG_ENCRYPTED + \
     POTR_FLAG_FIN_TARGET_VALID + POTR_FLAG_FIN_ACK + POTR_FLAG_REPORT + POTR_FLAG_HANDSHAKE + POTR_FLAG_KEY + \
     POTR_FLAG_KEY_ACK + POTR_FLAG_FLOW_CONTROL)
static_assert(PACKET_OUTER_FLAGS_ALL <= UINT16_MAX && PACKET_OUTER_FLAGS_ALL == PACKET_OUTER_FLAGS_SUM,
              "porter: outer packet flags must fit in uint16_t and must not overlap");
#define PACKET_ELEM_FLAGS_ALL (POTR_FLAG_MORE_FRAG | POTR_FLAG_COMPRESSED | POTR_FLAG_CONTINUATION)
#define PACKET_ELEM_FLAGS_SUM (POTR_FLAG_MORE_FRAG + POTR_FLAG_COMPRESSED + POTR_FLAG_CONTINUATION)
static_assert(PACKET_ELEM_FLAGS_ALL <= UINT16_MAX && PACKET_ELEM_FLAGS_ALL == PACKET_ELEM_FLAGS_SUM,
              "porter: payload element flags must fit in uint16_t and must not overlap");

/* 大きさの上限が、ワイヤー形式の 16 ビットの長さとペイロード エレメントのヘッダーに収まることを確かめる。 */
static_assert(POTR_MAX_PAYLOAD <= UINT16_MAX && POTR_MAX_WINDOW_SIZE <= UINT16_MAX,
              "porter: payload and window limits must fit in uint16_t");
static_assert(POTR_PAYLOAD_ELEM_HDR_SIZE == 6U, "porter: payload element header must be 6 bytes");

/* フロー制御パケットのペイロードの形式を確かめる。 */
static_assert(POTR_FLOW_CONTROL_PAYLOAD_SIZE == 6U && POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE == 5U,
              "porter: flow control payload must be 6 bytes, or 5 bytes without reasons");
static_assert(POTR_FLOW_CONTROL_QUERY_PAYLOAD_MAX <= POTR_DEFAULT_MAX_PAYLOAD,
              "porter: flow control query payload must fit in the default max payload");

/**
 *  @brief          64 ビット値をホスト バイト オーダーからネットワーク バイト オーダーへ変換します。
 *  @param[in]      v       変換するホスト バイト オーダーの値。
 *  @return         ネットワーク バイト オーダーに変換した値。
 *
 *  @details
 *  `cplat_hton32()` を上位 32 ビットと下位 32 ビットに適用し、ワードを入れ替えて連結します。
 */
static uint64_t hton64(uint64_t v);

/**
 *  @brief          64 ビット値をネットワーク バイト オーダーからホスト バイト オーダーへ変換します。
 *  @param[in]      v       変換するネットワーク バイト オーダーの値。
 *  @return         ホスト バイト オーダーに変換した値。
 *
 *  @details
 *  変換は対称であるため、`hton64()` をそのまま再利用します。
 */
static uint64_t ntoh64(uint64_t v);

/**
 *  @brief          セッション識別フィールドをパケットにネットワーク バイト オーダーで書き込みます。
 *  @param[out]     packet  書き込み先パケット構造体へのポインター。
 *  @param[in]      shdr    セッション識別ヘッダーへのポインター。
 *
 *  @details
 *  `service_id`、`session_tv_sec`、`session_id`、`session_tv_nsec` をネットワーク バイト オーダーに変換して格納し、
 *  `protocol_version` に `POTR_PROTOCOL_VERSION` をネットワーク バイト オーダーで設定します。
 */
static void fill_session_hdr(potr_packet *packet, const potr_internal_packet_session_hdr *shdr);

static void put_network_order(uint8_t *destination, uint64_t value, size_t size);
static void put_session_identity(uint8_t *destination, const potr_internal_packet_session_hdr *session);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_build_nack(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                    uint32_t nack_num, uint8_t *payload, uint32_t counter_high, uint64_t counter_low,
                                    const uint8_t *bitmap)
{
    if (packet == NULL || shdr == NULL || payload == NULL || bitmap == NULL || nack_bitmap_test(bitmap, 0U) == 0)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    put_network_order(payload, counter_high, POTR_PKT_SIZE_TX_COUNTER_HIGH);
    put_network_order(payload + POTR_PKT_SIZE_TX_COUNTER_HIGH, counter_low, POTR_PKT_SIZE_TX_COUNTER);
    memcpy(payload + POTR_NACK_OFF_BITMAP, bitmap, POTR_NACK_BITMAP_SIZE);

    memset(packet, 0, POTR_PACKET_HEADER_SIZE);
    packet->payload = payload;
    fill_session_hdr(packet, shdr);
    packet->seq_num = 0;
    packet->ack_num = cplat_hton32(nack_num);
    packet->flags = cplat_hton16(POTR_FLAG_NACK);
    packet->payload_size = cplat_hton16((uint16_t)POTR_NACK_PAYLOAD_SIZE);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_build_flow_control(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                            uint8_t *payload, potr_flow_control_state state, uint32_t send_limit,
                                            uint8_t reasons, uint32_t received_next, uint32_t received_first)
{
    uint16_t payload_size;

    if (packet == NULL || shdr == NULL || payload == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (state == POTR_FLOW_CONTROL_STATE_UNLIMITED)
    {
        if (send_limit != 0U || reasons != 0U)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }
    }
    else if (state == POTR_FLOW_CONTROL_STATE_SUPPRESS || state == POTR_FLOW_CONTROL_STATE_RESUME)
    {
        if (!flow_control_reasons_valid(state, send_limit, reasons))
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }
    }
    else
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    payload[POTR_FLOW_CTRL_OFF_STATE] = (uint8_t)state;

    /* 送出上限はネットワーク バイト オーダーで格納する。解析側の flow_control_payload_decode() と対称にする。 */
    payload[POTR_FLOW_CTRL_OFF_LIMIT] = (uint8_t)(send_limit >> 24);
    payload[POTR_FLOW_CTRL_OFF_LIMIT + 1U] = (uint8_t)(send_limit >> 16);
    payload[POTR_FLOW_CTRL_OFF_LIMIT + 2U] = (uint8_t)(send_limit >> 8);
    payload[POTR_FLOW_CTRL_OFF_LIMIT + 3U] = (uint8_t)send_limit;

    if (state == POTR_FLOW_CONTROL_STATE_UNLIMITED)
    {
        payload_size = (uint16_t)POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE;
    }
    else
    {
        payload[POTR_FLOW_CTRL_OFF_REASONS] = reasons;
        payload_size = (uint16_t)POTR_FLOW_CONTROL_PAYLOAD_SIZE;
    }

    memset(packet, 0, POTR_PACKET_HEADER_SIZE);
    fill_session_hdr(packet, shdr);
    packet->seq_num = cplat_hton32(received_next);
    packet->ack_num = cplat_hton32(received_first);
    packet->flags = cplat_hton16(POTR_FLAG_FLOW_CONTROL);
    packet->payload = payload;
    packet->payload_size = cplat_hton16(payload_size);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_build_flow_control_query(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                                  uint8_t *payload, uint32_t next_seq, uint32_t window_size,
                                                  const potr_internal_packet_session_hdr *receivers, size_t count)
{
    size_t payload_size = POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE;
    size_t i;

    if (packet == NULL || shdr == NULL || payload == NULL || !packet_window_size_is_valid(window_size) ||
        count > POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX || (count != 0U && receivers == NULL))
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    payload[POTR_FLOW_CTRL_OFF_STATE] = (uint8_t)POTR_FLOW_CONTROL_STATE_QUERY;

    if (count != 0U)
    {
        payload[POTR_FLOW_CTRL_OFF_QUERY_COUNT] = (uint8_t)count;
        payload_size = POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_SIZE * count;

        for (i = 0U; i < count; i++)
        {
            put_session_identity(payload + POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_SIZE * i, &receivers[i]);
        }
    }

    memset(packet, 0, POTR_PACKET_HEADER_SIZE);
    fill_session_hdr(packet, shdr);
    packet->seq_num = cplat_hton32(next_seq);
    packet->ack_num = cplat_hton32(window_size);
    packet->flags = cplat_hton16(POTR_FLAG_FLOW_CONTROL);
    packet->payload = payload;
    packet->payload_size = cplat_hton16((uint16_t)payload_size);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_build_ping(potr_packet *packet, const potr_internal_packet_session_hdr *shdr, uint32_t seq_num,
                                    uint32_t window_size, const uint8_t *health_payload, uint16_t health_payload_size)
{
    if (packet == NULL || shdr == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    memset(packet, 0, POTR_PACKET_HEADER_SIZE);
    fill_session_hdr(packet, shdr);
    packet->seq_num = cplat_hton32(seq_num);
    packet->ack_num = cplat_hton32(window_size);
    packet->flags = cplat_hton16(POTR_FLAG_PING);

    if (health_payload != NULL)
    {
        packet->payload = health_payload;
        packet->payload_size = cplat_hton16(health_payload_size);
    }
    else
    {
        packet->payload = NULL;
        packet->payload_size = 0;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_build_reject(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                      uint32_t seq_num, uint8_t *payload,
                                      const potr_internal_packet_session_hdr *requester)
{
    if (packet == NULL || shdr == NULL || payload == NULL || requester == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    put_session_identity(payload, requester);

    memset(packet, 0, POTR_PACKET_HEADER_SIZE);
    packet->payload = payload;
    fill_session_hdr(packet, shdr);
    packet->seq_num = 0;
    packet->ack_num = cplat_hton32(seq_num);
    packet->flags = cplat_hton16(POTR_FLAG_REJECT);
    packet->payload_size = cplat_hton16((uint16_t)POTR_REJECT_PAYLOAD_SIZE);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_build_fin(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                   uint32_t received_next)
{
    if (packet == NULL || shdr == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    memset(packet, 0, POTR_PACKET_HEADER_SIZE);
    packet->payload = NULL;
    fill_session_hdr(packet, shdr);
    packet->seq_num = cplat_hton32(received_next);
    packet->ack_num = 0;
    packet->flags = cplat_hton16(POTR_FLAG_FIN);
    packet->payload_size = 0;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_build_fin_ack(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                       uint32_t fin_target_seq)
{
    if (packet == NULL || shdr == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    memset(packet, 0, POTR_PACKET_HEADER_SIZE);
    packet->payload = NULL;
    fill_session_hdr(packet, shdr);
    packet->seq_num = 0;
    packet->ack_num = cplat_hton32(fin_target_seq);
    packet->flags = cplat_hton16(POTR_FLAG_FIN_ACK);
    packet->payload_size = 0;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_build_packed(potr_packet *out, const potr_internal_packet_session_hdr *shdr, uint32_t seq_num,
                                      const void *packed_payload, size_t payload_size, uint32_t window_size)
{
    if (out == NULL || shdr == NULL || packed_payload == NULL || payload_size == 0 || payload_size > POTR_MAX_PAYLOAD)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    memset(out, 0, POTR_PACKET_HEADER_SIZE);
    fill_session_hdr(out, shdr);
    out->seq_num = cplat_hton32(seq_num);
    out->ack_num = cplat_hton32(window_size);
    out->flags = cplat_hton16(POTR_FLAG_DATA);
    out->payload_size = cplat_hton16((uint16_t)payload_size);

    /* ゼロ コピー: 呼び出し元バッファーを直接指す。 */
    out->payload = (const uint8_t *)packed_payload;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_unpack_next(const potr_packet *container, size_t *offset, potr_packet *elem_out)
{
    const uint8_t *p;
    uint16_t flags_nbo;
    uint32_t plen_nbo;
    uint32_t payload_size;

    if (container == NULL || offset == NULL || elem_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /* 末尾チェック (container->payload_size はホスト バイト オーダー)。 */
    if (*offset + POTR_PAYLOAD_ELEM_HDR_SIZE > (size_t)container->payload_size)
    {
        return POTR_ERR_EOF;
    }

    p = container->payload + *offset;

    memcpy(&flags_nbo, p, POTR_ELEM_HDR_FLAGS_SIZE);
    memcpy(&plen_nbo, p + POTR_ELEM_HDR_PLEN_OFF, POTR_ELEM_HDR_PLEN_SIZE);

    payload_size = cplat_ntoh32(plen_nbo);

    if (*offset + POTR_PAYLOAD_ELEM_HDR_SIZE + payload_size > (size_t)container->payload_size ||
        payload_size > POTR_MAX_PAYLOAD)
    {
        return POTR_ERR_PROTOCOL;
    }

    memset(elem_out, 0, POTR_PACKET_HEADER_SIZE);
    elem_out->payload = NULL;
    elem_out->service_id = container->service_id;
    elem_out->session_id = container->session_id;
    elem_out->session_tv_sec = container->session_tv_sec;
    elem_out->session_tv_nsec = container->session_tv_nsec;
    elem_out->protocol_version = container->protocol_version;
    elem_out->member_id = container->member_id;
    elem_out->ack_num = 0;
    elem_out->flags = cplat_ntoh16(flags_nbo);
    elem_out->payload_size = (uint16_t)payload_size;

    /*
     * ゼロ コピー: コンテナーのペイロード領域を直接指す。
     * コンテナーの生存期間中 (呼び出し元の処理完了まで) のみ有効である。
     */
    elem_out->payload = p + POTR_PAYLOAD_ELEM_HDR_SIZE;

    *offset += POTR_PAYLOAD_ELEM_HDR_SIZE + payload_size;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_parse(potr_packet *packet, const void *buf, size_t buf_size)
{
    const uint8_t *b = (const uint8_t *)buf;
    uint32_t tmp32;
    uint64_t tmp64;
    uint16_t tmp16;

    if (packet == NULL || buf == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /* ヘッダー長未満の受信データは不正パケットとして扱う。 */
    if (buf_size < POTR_PACKET_HEADER_SIZE)
    {
        return POTR_ERR_PROTOCOL;
    }

    memcpy(&tmp64, b + POTR_PKT_OFF_SERVICE_ID, POTR_PKT_SIZE_SERVICE_ID);
    packet->service_id = (int64_t)ntoh64(tmp64);
    memcpy(&tmp64, b + POTR_PKT_OFF_SESSION_UTC_SEC, POTR_PKT_SIZE_SESSION_UTC_SEC);
    packet->session_tv_sec = (int64_t)ntoh64(tmp64);
    memcpy(&tmp32, b + POTR_PKT_OFF_SESSION_ID, POTR_PKT_SIZE_SESSION_ID);
    packet->session_id = cplat_ntoh32(tmp32);
    memcpy(&tmp16, b + POTR_PKT_OFF_MAX_RECEIVE_PAYLOAD, POTR_PKT_SIZE_MAX_RECEIVE_PAYLOAD);
    packet->max_receive_payload = cplat_ntoh16(tmp16);
    packet->key_number = b[POTR_PKT_OFF_KEY_NUMBER];
    packet->time_state = b[POTR_PKT_OFF_TIME_STATE];
    memcpy(&tmp32, b + POTR_PKT_OFF_SEQ_NUM, POTR_PKT_SIZE_SEQ_NUM);
    packet->seq_num = cplat_ntoh32(tmp32);
    memcpy(&tmp32, b + POTR_PKT_OFF_ACK_NUM, POTR_PKT_SIZE_ACK_NUM);
    packet->ack_num = cplat_ntoh32(tmp32);
    memcpy(&tmp16, b + POTR_PKT_OFF_FLAGS, POTR_PKT_SIZE_FLAGS);
    packet->flags = cplat_ntoh16(tmp16);
    memcpy(&tmp16, b + POTR_PKT_OFF_PAYLOAD_SIZE, POTR_PKT_SIZE_PAYLOAD_SIZE);
    packet->payload_size = cplat_ntoh16(tmp16);
    memcpy(&tmp32, b + POTR_PKT_OFF_PROTOCOL_VERSION, POTR_PKT_SIZE_PROTOCOL_VERSION);
    packet->protocol_version = cplat_ntoh32(tmp32);
    memcpy(&tmp32, b + POTR_PKT_OFF_MEMBER_ID, POTR_PKT_SIZE_MEMBER_ID);
    packet->member_id = cplat_ntoh32(tmp32);
    memcpy(&tmp32, b + POTR_PKT_OFF_TX_COUNTER_HIGH, POTR_PKT_SIZE_TX_COUNTER_HIGH);
    packet->tx_counter_high = cplat_ntoh32(tmp32);
    memcpy(&tmp64, b + POTR_PKT_OFF_TX_COUNTER, POTR_PKT_SIZE_TX_COUNTER);
    packet->tx_counter = ntoh64(tmp64);
    memcpy(&tmp64, b + POTR_PKT_OFF_TX_UTC_SEC, POTR_PKT_SIZE_TX_UTC_SEC);
    packet->tx_tv_sec = (int64_t)ntoh64(tmp64);
    memcpy(&tmp64, b + POTR_PKT_OFF_TX_UTC_NSEC, POTR_PKT_SIZE_TX_UTC_NSEC);
    packet->tx_tv_nsec = (int64_t)ntoh64(tmp64);
    memcpy(&tmp64, b + POTR_PKT_OFF_ELAPSED_SEC, POTR_PKT_SIZE_ELAPSED_SEC);
    packet->elapsed_sec = (int64_t)ntoh64(tmp64);
    memcpy(&tmp64, b + POTR_PKT_OFF_ELAPSED_NSEC, POTR_PKT_SIZE_ELAPSED_NSEC);
    packet->elapsed_nsec = (int64_t)ntoh64(tmp64);
    memcpy(&tmp64, b + POTR_PKT_OFF_SESSION_UTC_NSEC, POTR_PKT_SIZE_SESSION_UTC_NSEC);
    packet->session_tv_nsec = (int64_t)ntoh64(tmp64);

    if (packet->protocol_version != POTR_PROTOCOL_VERSION || packet->payload_size > POTR_MAX_PAYLOAD ||
        packet->session_tv_nsec < 0 || packet->session_tv_nsec >= 1000000000LL ||
        /* 平文のパケットはグループ鍵で保護されない。暗号化したパケットの番号は、書き換えを認証で検出する。 */
        ((packet->flags & POTR_FLAG_ENCRYPTED) == 0U && packet->key_number != 0U) ||
        (packet->time_state & ~(POTR_TIME_STATE_TX_UTC_VALID | POTR_TIME_STATE_ELAPSED_VALID)) != 0U ||
        (((packet->time_state & POTR_TIME_STATE_TX_UTC_VALID) == 0U) &&
         (packet->tx_tv_sec != 0 || packet->tx_tv_nsec != 0)) ||
        (((packet->time_state & POTR_TIME_STATE_TX_UTC_VALID) != 0U) &&
         (packet->tx_tv_nsec < 0 || packet->tx_tv_nsec >= 1000000000LL)) ||
        (((packet->time_state & POTR_TIME_STATE_ELAPSED_VALID) == 0U) &&
         (packet->elapsed_sec != 0 || packet->elapsed_nsec != 0)) ||
        (((packet->time_state & POTR_TIME_STATE_ELAPSED_VALID) != 0U) &&
         (packet->elapsed_sec < 0 || packet->elapsed_nsec < 0 || packet->elapsed_nsec >= 1000000000LL)) ||
        (size_t)packet->payload_size + POTR_PACKET_HEADER_SIZE > buf_size)
    {
        return POTR_ERR_PROTOCOL;
    }

    /*
     * ゼロ コピー: 受信バッファー内のペイロード領域を直接指す。
     * 呼び出し元バッファー (recv_buf) の生存期間中のみ有効である。
     */
    packet->payload = b + POTR_PACKET_HEADER_SIZE;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

size_t potr_internal_packet_wire_size(const potr_packet *packet)
{
    if (packet == NULL)
    {
        return 0;
    }

    return POTR_PACKET_HEADER_SIZE + cplat_ntoh16(packet->payload_size);
}

/* Doxygen コメントは、宣言に記載 */

static uint64_t hton64(uint64_t v)
{
    uint32_t hi = cplat_hton32((uint32_t)(v >> 32));
    uint32_t lo = cplat_hton32((uint32_t)(v & 0xFFFFFFFFUL));

    return ((uint64_t)lo << 32) | (uint64_t)hi;
}

/* Doxygen コメントは、宣言に記載 */

static uint64_t ntoh64(uint64_t v)
{
    return hton64(v); /* 対称変換 */
}

/* Doxygen コメントは、宣言に記載 */

static void fill_session_hdr(potr_packet *packet, const potr_internal_packet_session_hdr *shdr)
{
    packet->service_id = (int64_t)hton64((uint64_t)shdr->service_id);
    packet->session_tv_sec = (int64_t)hton64((uint64_t)shdr->session_tv_sec);
    packet->session_id = cplat_hton32(shdr->session_id);

    /* UTC ナノ秒は非負の 64 ビット値としてネットワーク バイト オーダーへ変換します。 */
    packet->session_tv_nsec = (int64_t)hton64((uint64_t)shdr->session_tv_nsec);
    packet->protocol_version = cplat_hton32(POTR_PROTOCOL_VERSION);
    packet->member_id = cplat_hton32(shdr->member_id);
}

/* 値を、上位のバイトから順に size [byte] 書き込む (ネットワーク バイト オーダー)。 */
static void put_network_order(uint8_t *destination, uint64_t value, size_t size)
{
    size_t i;

    for (i = 0U; i < size; i++)
    {
        destination[i] = (uint8_t)(value >> (8U * (size - 1U - i)));
    }
}

/* セッション識別子を、ヘッダーと同じ並びで書き込む。解析側の session_identity_decode() と対称にする。 */
static void put_session_identity(uint8_t *destination, const potr_internal_packet_session_hdr *session)
{
    put_network_order(destination + POTR_IDENTITY_UTC_SEC_OFF, (uint64_t)session->session_tv_sec,
                      POTR_IDENTITY_UTC_SEC_SIZE);
    put_network_order(destination + POTR_IDENTITY_UTC_NSEC_OFF, (uint64_t)session->session_tv_nsec,
                      POTR_IDENTITY_UTC_NSEC_SIZE);
    put_network_order(destination + POTR_IDENTITY_ID_OFF, (uint64_t)session->session_id, POTR_IDENTITY_ID_SIZE);
}
