/**
 *******************************************************************************
 *  @file           trace_point.c
 *  @brief          送受信の記録点が観測したパケットを、通信記録の記録へ詰めて渡します。
 *******************************************************************************
 */

#include <string.h>

#include <cplat/net/byteorder.h>

#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/trace/trace_point.h>
#include <porter/trace/trace_recorder.h>

/**
 *  @brief          パケット ヘッダーのフラグから、本文の種別を求めます。
 *  @param[in]      flags  パケット ヘッダーのフラグ (ホスト バイト オーダー)。
 *  @return         本文の種別。KEY、本文を持たない種別、種別が不明なパケットは POTR_TRACE_BODY_KIND_NONE。
 */
static uint8_t body_kind_of(uint16_t flags);

/**
 *  @brief          相手のエンドポイントを記録へ格納します。
 *  @param[in]      ctx       セッション コンテキスト。
 *  @param[in]      path_idx  経路の番号。
 *  @param[in]      endpoint  相手のエンドポイント。NULL の場合は、TCP の接続の相手を使います。
 *  @param[in,out]  record    格納先の記録。相手が分からない場合は、有効な項目に加えません。
 */
static void fill_peer(const potr_context *ctx, int path_idx, const cplat_ipv4_endpoint *endpoint,
                      potr_internal_trace_record *record);

/**
 *  @brief          解析済みのヘッダーの識別情報を記録へ格納し、有効な項目に加えます。
 *  @param[in]      packet      解析済みのパケット (ホスト バイト オーダー)。
 *  @param[in]      wire_flags  通信時の表現のフラグ (ホスト バイト オーダー)。
 *  @param[in,out]  record      格納先の記録。
 */
static void fill_identity(const potr_packet *packet, uint16_t wire_flags, potr_internal_trace_record *record);

/**
 *  @brief          通信時の表現のヘッダーから、フラグを読み取ります。
 *  @param[in]      wire  通信時の表現の先頭。ヘッダーの長さ以上あること。
 *  @return         フラグ (ホスト バイト オーダー)。
 */
static uint16_t wire_flags_of(const uint8_t *wire);

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_point_record_send(potr_context *ctx, int path_idx, const potr_packet *plain_packet,
                                           const uint8_t *wire, size_t wire_size, const cplat_ipv4_endpoint *endpoint,
                                           int send_result, int retransmit)
{
    potr_internal_trace_capture capture;
    potr_internal_trace_record record;
    potr_packet parsed;

    /* 記録していない間は、記録を組み立てずに戻る (ロックの取得も時刻の取得もしない)。 */
    if (wire == NULL || potr_internal_trace_recorder_get_capture(ctx->trace_recorder, &capture) == 0)
    {
        return;
    }

    memset(&record, 0, sizeof(record));
    record.direction = (uint8_t)POTR_TRACE_DIRECTION_SEND;
    record.path_index = (uint8_t)path_idx;
    record.wire_size = (uint32_t)wire_size;

    if (send_result == POTR_OK)
    {
        record.result = (uint8_t)POTR_TRACE_RESULT_OK;
    }
    else
    {
        record.result = (uint8_t)POTR_TRACE_RESULT_SEND_FAILED;
    }

    fill_peer(ctx, path_idx, endpoint, &record);

    if (potr_internal_packet_parse(&parsed, wire, wire_size) == POTR_OK)
    {
        uint16_t wire_flags = wire_flags_of(wire);

        fill_identity(&parsed, wire_flags, &record);
        record.body_kind = body_kind_of(wire_flags);

        /* 再送の印は DATA にだけ付ける。NACK や REJECT を送る経路から誤って渡されても付けない。 */
        if (retransmit != 0 && (wire_flags & POTR_FLAG_DATA) != 0U)
        {
            record.record_flags |= POTR_TRACE_RECORD_FLAG_RETRANSMIT;
        }

        /*
         * 平文の指定がある場合は、封緘の前の表現を渡す。HANDSHAKE は、指定によらず通信時の表現を渡す。
         * 本文の種別が NONE の記録は、recorder が本文を残さない。
         */
        if (capture.plaintext != 0 && plain_packet != NULL && record.body_kind != (uint8_t)POTR_TRACE_BODY_KIND_NONE &&
            record.body_kind != (uint8_t)POTR_TRACE_BODY_KIND_HANDSHAKE)
        {
            record.body = plain_packet->payload;
            record.body_size = (size_t)cplat_ntoh16(plain_packet->payload_size);
            record.record_flags |= POTR_TRACE_RECORD_FLAG_BODY_PLAINTEXT;
        }
        else
        {
            record.body = wire + POTR_PACKET_HEADER_SIZE;
            record.body_size = wire_size - POTR_PACKET_HEADER_SIZE;
        }
    }

    potr_internal_trace_recorder_record(ctx->trace_recorder, &record);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_point_record_recv(potr_context *ctx, int path_idx, const uint8_t *wire, size_t wire_size,
                                           const potr_packet *packet, const cplat_ipv4_endpoint *endpoint, int result)
{
    potr_internal_trace_capture capture;
    potr_internal_trace_record record;

    /* 記録していない間は、記録を組み立てずに戻る (ロックの取得も時刻の取得もしない)。 */
    if (wire == NULL || potr_internal_trace_recorder_get_capture(ctx->trace_recorder, &capture) == 0)
    {
        return;
    }

    memset(&record, 0, sizeof(record));
    record.direction = (uint8_t)POTR_TRACE_DIRECTION_RECV;
    record.path_index = (uint8_t)path_idx;
    record.wire_size = (uint32_t)wire_size;
    record.result = (uint8_t)result;
    fill_peer(ctx, path_idx, endpoint, &record);

    /* 解析できなかった入力は、読み取れない項目を有効にしない。 */
    if (packet != NULL && wire_size >= POTR_PACKET_HEADER_SIZE)
    {
        uint16_t wire_flags = wire_flags_of(wire);

        fill_identity(packet, wire_flags, &record);

        /* 検証に失敗した入力の本文は、詳細度にかかわらず残さない。 */
        if (result == (int)POTR_TRACE_RESULT_OK)
        {
            record.body_kind = body_kind_of(wire_flags);

            /*
             * 平文の指定がある場合は、開封と検証に成功した後の表現を渡す。
             * HANDSHAKE は、指定によらず通信時の表現を渡す。
             */
            if (capture.plaintext != 0 && record.body_kind != (uint8_t)POTR_TRACE_BODY_KIND_NONE &&
                record.body_kind != (uint8_t)POTR_TRACE_BODY_KIND_HANDSHAKE)
            {
                record.body = packet->payload;
                record.body_size = (size_t)packet->payload_size;
                record.record_flags |= POTR_TRACE_RECORD_FLAG_BODY_PLAINTEXT;
            }
            else
            {
                record.body = wire + POTR_PACKET_HEADER_SIZE;
                record.body_size = wire_size - POTR_PACKET_HEADER_SIZE;
            }
        }
    }

    potr_internal_trace_recorder_record(ctx->trace_recorder, &record);
}

/* Doxygen コメントは、宣言に記載 */

static uint8_t body_kind_of(uint16_t flags)
{
    /* KEY は鍵を運ぶため、ほかのビットとの組み合わせによらず本文を残さない。 */
    if ((flags & POTR_FLAG_KEY) != 0U)
    {
        return (uint8_t)POTR_TRACE_BODY_KIND_NONE;
    }

    if ((flags & POTR_FLAG_HANDSHAKE) != 0U)
    {
        return (uint8_t)POTR_TRACE_BODY_KIND_HANDSHAKE;
    }

    if ((flags & POTR_FLAG_DATA) != 0U)
    {
        return (uint8_t)POTR_TRACE_BODY_KIND_DATA;
    }

    if ((flags & POTR_FLAG_PING) != 0U)
    {
        return (uint8_t)POTR_TRACE_BODY_KIND_PING;
    }

    if ((flags & POTR_FLAG_REPORT) != 0U)
    {
        return (uint8_t)POTR_TRACE_BODY_KIND_REPORT;
    }

    if ((flags & POTR_FLAG_FLOW_CONTROL) != 0U)
    {
        return (uint8_t)POTR_TRACE_BODY_KIND_FLOW_CONTROL;
    }

    return (uint8_t)POTR_TRACE_BODY_KIND_NONE;
}

/* Doxygen コメントは、宣言に記載 */

static void fill_peer(const potr_context *ctx, int path_idx, const cplat_ipv4_endpoint *endpoint,
                      potr_internal_trace_record *record)
{
    uint32_t address;
    uint16_t port;

    if (endpoint != NULL)
    {
        address = endpoint->address;
        port = endpoint->port;
    }
    else if (path_idx >= 0 && path_idx < (int)POTR_MAX_PATH)
    {
        uint64_t packed = cplat_atomic_load_u64(&ctx->trace_tcp_peer[path_idx], CPLAT_MEMORY_ORDER_ACQUIRE);

        address = (uint32_t)(packed >> POTR_TRACE_POINT_ENDPOINT_ADDRESS_SHIFT);
        port = (uint16_t)(packed & POTR_TRACE_POINT_ENDPOINT_PORT_MASK);
    }
    else
    {
        address = 0U;
        port = 0U;
    }

    if (address == 0U && port == 0U)
    {
        return;
    }

    /* アドレスはネットワーク バイト オーダーの値で保持しているため、メモリ上の並びをそのまま写す。 */
    memcpy(record->peer_ipv4, &address, sizeof(record->peer_ipv4));
    record->peer_port = cplat_ntoh16(port);
    record->valid_fields |= POTR_TRACE_RECORD_VALID_PEER;
}

/* Doxygen コメントは、宣言に記載 */

static void fill_identity(const potr_packet *packet, uint16_t wire_flags, potr_internal_trace_record *record)
{
    record->packet_flags = wire_flags;
    record->session_id = packet->session_id;
    record->session_utc_sec = packet->session_tv_sec;
    record->session_utc_nsec = packet->session_tv_nsec;
    record->seq_num = packet->seq_num;
    record->tx_counter = packet->tx_counter;
    record->tx_counter_high = packet->tx_counter_high;
    record->valid_fields |= (uint16_t)(POTR_TRACE_RECORD_VALID_PACKET_FLAGS | POTR_TRACE_RECORD_VALID_SESSION |
                                       POTR_TRACE_RECORD_VALID_SEQ_NUM | POTR_TRACE_RECORD_VALID_TX_COUNTER);

    if (packet->member_id != 0U)
    {
        record->member_id = packet->member_id;
        record->valid_fields |= POTR_TRACE_RECORD_VALID_MEMBER;
    }
}

/* Doxygen コメントは、宣言に記載 */

static uint16_t wire_flags_of(const uint8_t *wire)
{
    uint16_t flags;

    memcpy(&flags, wire + POTR_PACKET_FLAGS_OFFSET, sizeof(flags));

    return cplat_ntoh16(flags);
}
