/**
 *******************************************************************************
 *  @file           packet.h
 *  @brief          パケットを構築および解析する内部 API を提供します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *  @hideincludedbygraph
 *
 *******************************************************************************
 */

/*
 * このヘッダーは多数のソース ファイルから参照されるため、
 * @hideincludedbygraph によって "Included by" グラフを無効にする。
 */

#ifndef POTR_PROTOCOL_PACKET_H
#define POTR_PROTOCOL_PACKET_H

#include <assert.h>
#include <stddef.h>
#include <stdint.h>

#include <cplat/clock/utc_time.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/porter_type.h>

/** パケット ヘッダーの固定長 [byte]。POTR_PACKET_HEADER_WIRE_SIZE (96 [byte]) と一致します。 */
#define POTR_PACKET_HEADER_SIZE ((size_t)POTR_PACKET_HEADER_WIRE_SIZE)

/** potr_packet のワイヤー フォーマットで payload_size が始まる位置 [byte]。 */
#define POTR_PACKET_PAYLOAD_SIZE_OFFSET 30U

/** 版を確定するために先行して読むヘッダー長 [byte]。protocol_version の末尾までです。 */
#define POTR_PACKET_VERSION_PREFIX_SIZE 40U

/** potr_packet のワイヤー フォーマットで flags が始まる位置 [byte]。 */
#define POTR_PACKET_FLAGS_OFFSET 28U

/*
 * 外側パケットのワイヤー ヘッダーの各項目の位置 (POTR_PKT_OFF_*) と幅 (POTR_PKT_SIZE_*) [byte]。
 * 並びと幅は potr_packet のメンバーと一致させる (packet.c の static_assert で確かめる)。
 */
#define POTR_PKT_OFF_SERVICE_ID           0U
#define POTR_PKT_SIZE_SERVICE_ID          8U
#define POTR_PKT_OFF_SESSION_UTC_SEC      8U
#define POTR_PKT_SIZE_SESSION_UTC_SEC     8U
#define POTR_PKT_OFF_SESSION_ID           16U
#define POTR_PKT_SIZE_SESSION_ID          4U
#define POTR_PKT_OFF_SEQ_NUM              20U
#define POTR_PKT_SIZE_SEQ_NUM             4U
#define POTR_PKT_OFF_ACK_NUM              24U
#define POTR_PKT_SIZE_ACK_NUM             4U
#define POTR_PKT_OFF_FLAGS                POTR_PACKET_FLAGS_OFFSET
#define POTR_PKT_SIZE_FLAGS               2U
#define POTR_PKT_OFF_PAYLOAD_SIZE         POTR_PACKET_PAYLOAD_SIZE_OFFSET
#define POTR_PKT_SIZE_PAYLOAD_SIZE        2U
#define POTR_PKT_OFF_MAX_RECEIVE_PAYLOAD  32U
#define POTR_PKT_SIZE_MAX_RECEIVE_PAYLOAD 2U
#define POTR_PKT_OFF_KEY_NUMBER           34U
#define POTR_PKT_SIZE_KEY_NUMBER          1U
#define POTR_PKT_OFF_TIME_STATE           35U
#define POTR_PKT_SIZE_TIME_STATE          1U
#define POTR_PKT_OFF_PROTOCOL_VERSION     36U
#define POTR_PKT_SIZE_PROTOCOL_VERSION    4U
#define POTR_PKT_OFF_MEMBER_ID            40U
#define POTR_PKT_SIZE_MEMBER_ID           4U
#define POTR_PKT_OFF_TX_COUNTER_HIGH      44U
#define POTR_PKT_SIZE_TX_COUNTER_HIGH     4U
#define POTR_PKT_OFF_TX_COUNTER           48U
#define POTR_PKT_SIZE_TX_COUNTER          8U
#define POTR_PKT_OFF_TX_UTC_SEC           56U
#define POTR_PKT_SIZE_TX_UTC_SEC          8U
#define POTR_PKT_OFF_TX_UTC_NSEC          64U
#define POTR_PKT_SIZE_TX_UTC_NSEC         8U
#define POTR_PKT_OFF_ELAPSED_SEC          72U
#define POTR_PKT_SIZE_ELAPSED_SEC         8U
#define POTR_PKT_OFF_ELAPSED_NSEC         80U
#define POTR_PKT_SIZE_ELAPSED_NSEC        8U
#define POTR_PKT_OFF_SESSION_UTC_NSEC     88U
#define POTR_PKT_SIZE_SESSION_UTC_NSEC    8U

/**
 * NACK のペイロード長 [byte]。
 * 要求する側が相手のセッションから受け入れた最大の送出番号の下位 96 ビットを、ヘッダーと同じ並び
 * (tx_counter_high、tx_counter、ネットワーク バイト オーダー) で格納する。
 */
#define POTR_NACK_PAYLOAD_SIZE (POTR_PKT_SIZE_TX_COUNTER_HIGH + POTR_PKT_SIZE_TX_COUNTER)

static_assert(POTR_NACK_PAYLOAD_SIZE == 12U &&
                  POTR_PKT_OFF_TX_COUNTER == POTR_PKT_OFF_TX_COUNTER_HIGH + POTR_PKT_SIZE_TX_COUNTER_HIGH,
              "porter: nack payload must hold the 96-bit transmit counter");

/** 1 パケットのペイロードの最大長として扱う下限 [byte]。設定の max_payload の下限と同じ。 */
#define POTR_INTERNAL_PAYLOAD_MIN 64U

/** 一般的な Ethernet の MTU [byte]。 */
#define POTR_INTERNAL_ETHERNET_MTU 1500U

/** IPv4 ヘッダー (オプションなし、20 [byte]) と UDP ヘッダー (8 [byte]) の合計の長さ [byte]。 */
#define POTR_INTERNAL_IPV4_UDP_HEADER_SIZE 28U

/**
 * 一般的な Ethernet の MTU に 1 個の IP パケットとして収まる、ペイロードの最大長 [byte]。
 * どの局も、この長さまでは、自局の max_payload によらず受け取れるようにします。
 */
#define POTR_INTERNAL_ETHERNET_PAYLOAD_MAX \
    (POTR_INTERNAL_ETHERNET_MTU - POTR_INTERNAL_IPV4_UDP_HEADER_SIZE - POTR_PACKET_HEADER_WIRE_SIZE)

/*
 * パック コンテナー内のペイロード エレメントのヘッダーの各項目の幅と位置 [byte]。
 * flags (POTR_ELEM_HDR_FLAGS_SIZE) の直後に payload_size (POTR_ELEM_HDR_PLEN_SIZE) を置く。
 */
#define POTR_ELEM_HDR_FLAGS_SIZE 2U
#define POTR_ELEM_HDR_PLEN_OFF   POTR_ELEM_HDR_FLAGS_SIZE
#define POTR_ELEM_HDR_PLEN_SIZE  4U

static_assert(POTR_ELEM_HDR_PLEN_OFF + POTR_ELEM_HDR_PLEN_SIZE == POTR_PAYLOAD_ELEM_HDR_SIZE,
              "porter: payload element header layout mismatch");

/*
 * セッション識別子 (UTC 秒、UTC ナノ秒、session_id) を並べたワイヤー表現の、
 * 各項目の位置と幅、および全体の長さ [byte]。ネットワーク バイト オーダーとする。
 */
#define POTR_IDENTITY_UTC_SEC_OFF   0U
#define POTR_IDENTITY_UTC_SEC_SIZE  8U
#define POTR_IDENTITY_UTC_NSEC_OFF  (POTR_IDENTITY_UTC_SEC_OFF + POTR_IDENTITY_UTC_SEC_SIZE)
#define POTR_IDENTITY_UTC_NSEC_SIZE 8U
#define POTR_IDENTITY_ID_OFF        (POTR_IDENTITY_UTC_NSEC_OFF + POTR_IDENTITY_UTC_NSEC_SIZE)
#define POTR_IDENTITY_ID_SIZE       4U
#define POTR_IDENTITY_SIZE          (POTR_IDENTITY_ID_OFF + POTR_IDENTITY_ID_SIZE)

static_assert(POTR_IDENTITY_UTC_NSEC_OFF == 8U && POTR_IDENTITY_ID_OFF == 16U && POTR_IDENTITY_SIZE == 20U,
              "porter: session identity layout mismatch");

/**
 * フロー制御パケット (抑制の要求、解除) のペイロード長 [byte]。
 * 先頭 1 [byte] が状態 (POTR_FLOW_CONTROL_STATE_*)、続く 4 [byte] が送出上限 (uint32、ネットワーク バイト オーダー)、
 * 最後の 1 [byte] が理由 (POTR_FLOW_CONTROL_REASON_*)。
 * 監視対象の一覧を除くフロー制御パケットのうちで最も長いため、ペイロードの格納先の大きさにも使う。
 */
#define POTR_FLOW_CONTROL_PAYLOAD_SIZE 6U

/**
 * フロー制御パケット (上限なし: POTR_FLOW_CONTROL_STATE_UNLIMITED) のペイロード長 [byte]。
 * 先頭 1 [byte] が状態、続く 4 [byte] が 0。理由は持たない。
 */
#define POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE 5U

/**
 * フロー制御パケット (問い合わせ: POTR_FLOW_CONTROL_STATE_QUERY) のペイロード長 [byte]。
 * 状態 1 [byte] のみ。
 */
#define POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE 1U

/** フロー制御パケットのペイロードで、状態 (1 [byte]) が始まる位置 [byte]。 */
#define POTR_FLOW_CTRL_OFF_STATE 0U

/** フロー制御パケットのペイロードで、送出上限 (4 [byte]) が始まる位置 [byte]。問い合わせのペイロードには、送出上限がない。 */
#define POTR_FLOW_CTRL_OFF_LIMIT 1U

/** フロー制御パケットのペイロードで、理由 (1 [byte]) が始まる位置 [byte]。抑制の要求と解除だけが持つ。 */
#define POTR_FLOW_CTRL_OFF_REASONS 5U

/** 送信側が解釈する理由のビットの全体。ほかのビットを立てたパケットは破棄する。 */
#define POTR_FLOW_CONTROL_REASON_MASK \
    (POTR_FLOW_CONTROL_REASON_CAPACITY | POTR_FLOW_CONTROL_REASON_TRACE | POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT)

static_assert(POTR_FLOW_CTRL_OFF_LIMIT == POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE - 4U &&
                  POTR_FLOW_CTRL_OFF_REASONS == POTR_FLOW_CTRL_OFF_LIMIT + 4U &&
                  POTR_FLOW_CTRL_OFF_REASONS == POTR_FLOW_CONTROL_PAYLOAD_SIZE - 1U,
              "porter: flow control reasons must follow the 4-byte send limit");
static_assert(POTR_FLOW_CONTROL_REASON_MASK == POTR_FLOW_CONTROL_REASON_CAPACITY + POTR_FLOW_CONTROL_REASON_TRACE +
                                                   POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT &&
                  POTR_FLOW_CONTROL_REASON_MASK <= UINT8_MAX,
              "porter: flow control reason bits must fit in 1 byte and must not overlap");
static_assert(POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE == POTR_FLOW_CTRL_OFF_STATE + 1U,
              "porter: flow control query payload must hold the state only");

/** 監視対象の一覧のペイロードで、受信者のセッション識別子の前に置く部分の長さ [byte] (状態 1 [byte] と台数 1 [byte])。 */
#define POTR_FLOW_CONTROL_MONITOR_HEADER_SIZE 2U

/**
 * 監視対象の一覧のペイロードで、受信者 1 台分のセッション識別子の長さ [byte]。
 * セッション識別子の並び (UTC 秒 8 [byte]、UTC ナノ秒 8 [byte]、session_id 4 [byte]、ネットワーク バイト オーダー)。
 */
#define POTR_FLOW_CONTROL_MONITOR_ENTRY_SIZE 20U

/** 監視対象の一覧のペイロード長の上限 [byte]。 */
#define POTR_FLOW_CONTROL_MONITOR_PAYLOAD_MAX \
    (POTR_FLOW_CONTROL_MONITOR_HEADER_SIZE + \
     POTR_FLOW_CONTROL_MONITOR_ENTRY_SIZE * POTR_FLOW_CONTROL_MONITORED_RECEIVER_MAX)

/**
 *  @brief  パケットに付与するセッション識別情報。
 *
 *  potr_service_open 時に決定し、全パケットのヘッダーに格納します。\n
 *  session_tv_sec / session_tv_nsec はワイヤ フォーマット (session header) の鏡像であり、
 *  幅が仕様で決まっているため固定幅型を維持します。\n
 *  cplat_utc_time との変換には session_ts_to_hdr() / session_ts_from_hdr() を使用します。
 */
typedef struct potr_internal_packet_session_hdr
{
    int64_t service_id;      /**< サービス識別子。 */
    int64_t session_tv_sec;  /**< セッション開始時刻 秒部。 */
    uint32_t session_id;     /**< セッション識別子 (乱数)。 */
    uint32_t member_id;      /**< 送信者のメンバー ID (非 GROUP 種別では 0)。 */
    int64_t session_tv_nsec; /**< セッション開始 UTC ナノ秒部。 */
} potr_internal_packet_session_hdr;

/**
 *  @brief          UTC 時刻をワイヤ用の固定幅セッション時刻フィールドへ変換します。
 *  @param[in]      ts       変換元のセッション開始時刻。
 *  @param[out]     tv_sec   ワイヤ フィールド (int64_t) の格納先。
 *  @param[out]     tv_nsec  ワイヤ フィールド (int32_t) の格納先。
 *
 *  ワイヤ フィールドは幅が仕様で固定されているため、縮小変換を本関数に集約します。\n
 *  正規化済みの tv_nsec (0 以上 999,999,999 以下) は int32_t の表現範囲内に収まります。
 */
static inline void session_ts_to_hdr(const cplat_utc_time *ts, int64_t *tv_sec, int64_t *tv_nsec)
{
    *tv_sec = (int64_t)ts->tv_sec;
    *tv_nsec = (int32_t)ts->tv_nsec;
}

/**
 *  @brief          ワイヤ用の固定幅セッション時刻フィールドを UTC 時刻へ変換します。
 *  @param[in]      tv_sec   ワイヤ フィールド (int64_t) の値。
 *  @param[in]      tv_nsec  ワイヤ フィールド (int32_t) の値。
 *  @param[out]     ts       変換結果の格納先。
 */
static inline void session_ts_from_hdr(int64_t tv_sec, int64_t tv_nsec, cplat_utc_time *ts)
{
    ts->tv_sec = tv_sec;
    ts->tv_nsec = (int64_t)tv_nsec;
}

/**
 *  @brief          正規形セッション時刻を順序比較します。
 *  @param[in]      left  左側のセッション時刻。
 *  @param[in]      right 右側のセッション時刻。
 *  @return         left が前なら負、等しければ 0、後なら正です。
 */
static inline int session_ts_compare(const cplat_utc_time *left, const cplat_utc_time *right)
{
    int order = 0;
    (void)cplat_utc_time_compare(left, right, &order);

    return order;
}

/**
 *  @brief          抑制の要求と解除の、理由と送出上限の組み合わせが意味を持つかを返します。
 *  @param[in]      state       状態 (POTR_FLOW_CONTROL_STATE_SUPPRESS または POTR_FLOW_CONTROL_STATE_RESUME)。
 *  @param[in]      send_limit  送出上限の欄の値。
 *  @param[in]      reasons     理由のビット (POTR_FLOW_CONTROL_REASON_*)。
 *  @return         意味を持つ場合は 1、持たない場合は 0。失敗モードのない述語のため共通結果コードの適用対象外。
 *
 *  次の組み合わせは意味を持ちません。組み立てる側は作らず、受けた側はパケットを破棄します。
 *  - 定義していないビットが立っている。
 *  - 抑制の要求に、抑制の理由 (容量、通信記録) が 1 つもない。
 *  - 抑制の要求で、容量と「送出上限を運ばない」印の両方が立っている。容量を使う受信側は、必ず送出上限を使うためである。
 *  - 解除に、抑制の理由が残っている。
 *  - 「送出上限を運ばない」印が立っているのに、送出上限の欄が 0 でない。
 */
static inline int flow_control_reasons_valid(potr_flow_control_state state, uint32_t send_limit, uint8_t reasons)
{
    const int has_capacity = (reasons & POTR_FLOW_CONTROL_REASON_CAPACITY) != 0U;
    const int has_trace = (reasons & POTR_FLOW_CONTROL_REASON_TRACE) != 0U;
    const int has_no_send_limit = (reasons & POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT) != 0U;

    if (((uint32_t)reasons & ~(uint32_t)POTR_FLOW_CONTROL_REASON_MASK) != 0U)
    {
        return 0;
    }

    if (has_no_send_limit && send_limit != 0U)
    {
        return 0;
    }

    if (state == POTR_FLOW_CONTROL_STATE_RESUME)
    {
        return !has_capacity && !has_trace;
    }

    return (has_capacity || has_trace) && !(has_capacity && has_no_send_limit);
}

/**
 *  @brief          開封済みのフロー制御パケットから、状態、送出上限、理由を取り出します。
 *  @param[in]      packet      開封済みのフロー制御パケット (payload_size はホスト バイト オーダー)。NULL は許可しません。
 *  @param[out]     state       状態 (POTR_FLOW_CONTROL_STATE_*) の格納先。NULL は許可しません。
 *  @param[out]     send_limit  送出上限の格納先。状態が問い合わせまたは上限なしの場合と、理由に
 *                              POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT が立っている場合は 0 を格納します。
 *                              NULL は許可しません。
 *  @param[out]     reasons     理由のビット (POTR_FLOW_CONTROL_REASON_*) の格納先。状態が抑制の要求と解除以外の場合は
 *                              0 を格納します。NULL は許可しません。
 *  @return         形式が正しい場合は POTR_OK、ペイロード長が状態に合わない場合 (問い合わせは 1 [byte]、
 *                  上限なしは 5 [byte]、抑制の要求と解除は 6 [byte])、状態が不正な場合 (監視対象の一覧を含む)、
 *                  上限なしで送出上限の欄が 0 でない場合、理由と送出上限の組み合わせが意味を持たない場合
 *                  (flow_control_reasons_valid())、seq_num または ack_num が 0 でない場合は
 *                  POTR_ERR_PROTOCOL を返します。失敗時の出力は不定です。
 *
 *  送出上限はネットワーク バイト オーダーの 4 [byte] を、バイトの並びから組み立てます。
 */
static inline int flow_control_payload_decode(const potr_packet *packet, potr_flow_control_state *state,
                                              uint32_t *send_limit, uint8_t *reasons)
{
    uint8_t raw_state;
    uint32_t limit;

    if (packet->payload == NULL || packet->payload_size == 0U || packet->seq_num != 0U || packet->ack_num != 0U)
    {
        return POTR_ERR_PROTOCOL;
    }

    /* ペイロードの 1 [byte] の値は、検証を終えてから状態の型へ変換する。 */
    raw_state = packet->payload[POTR_FLOW_CTRL_OFF_STATE];
    if (raw_state == POTR_FLOW_CONTROL_STATE_QUERY)
    {
        if (packet->payload_size != POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE)
        {
            return POTR_ERR_PROTOCOL;
        }

        *state = POTR_FLOW_CONTROL_STATE_QUERY;
        *send_limit = 0U;
        *reasons = 0U;
        return POTR_OK;
    }

    if (raw_state == POTR_FLOW_CONTROL_STATE_SUPPRESS || raw_state == POTR_FLOW_CONTROL_STATE_RESUME)
    {
        if (packet->payload_size != POTR_FLOW_CONTROL_PAYLOAD_SIZE)
        {
            return POTR_ERR_PROTOCOL;
        }
    }
    else if (raw_state != POTR_FLOW_CONTROL_STATE_UNLIMITED ||
             packet->payload_size != POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE)
    {
        return POTR_ERR_PROTOCOL;
    }
    else
    {
        /* 上限なしで、ペイロード長が合っている。 */
    }

    limit = ((uint32_t)packet->payload[POTR_FLOW_CTRL_OFF_LIMIT] << 24) |
            ((uint32_t)packet->payload[POTR_FLOW_CTRL_OFF_LIMIT + 1U] << 16) |
            ((uint32_t)packet->payload[POTR_FLOW_CTRL_OFF_LIMIT + 2U] << 8) |
            (uint32_t)packet->payload[POTR_FLOW_CTRL_OFF_LIMIT + 3U];

    if (raw_state == POTR_FLOW_CONTROL_STATE_UNLIMITED)
    {
        if (limit != 0U)
        {
            return POTR_ERR_PROTOCOL;
        }

        *reasons = 0U;
    }
    else
    {
        *reasons = packet->payload[POTR_FLOW_CTRL_OFF_REASONS];

        if (!flow_control_reasons_valid((potr_flow_control_state)raw_state, limit, *reasons))
        {
            return POTR_ERR_PROTOCOL;
        }
    }

    *state = (potr_flow_control_state)raw_state;
    *send_limit = limit;

    return POTR_OK;
}

/**
 *  @brief          開封済みの監視対象の一覧のパケットを検査し、台数を取り出します。
 *  @param[in]      packet  開封済みのフロー制御パケット (payload_size はホスト バイト オーダー)。NULL は許可しません。
 *  @param[out]     count   台数の格納先。NULL は許可しません。
 *  @return         形式が正しい場合は POTR_OK、状態が POTR_FLOW_CONTROL_STATE_MONITOR でない場合、
 *                  台数が 1 から POTR_FLOW_CONTROL_MONITORED_RECEIVER_MAX の範囲にない場合、
 *                  ペイロード長が「2 + 20 × 台数」でない場合、seq_num または ack_num が 0 でない場合は
 *                  POTR_ERR_PROTOCOL を返します。失敗時の出力は不定です。
 */
static inline int flow_control_monitor_decode(const potr_packet *packet, size_t *count)
{
    if (packet->payload == NULL || packet->payload_size < POTR_FLOW_CONTROL_MONITOR_HEADER_SIZE ||
        packet->seq_num != 0U || packet->ack_num != 0U || packet->payload[0] != POTR_FLOW_CONTROL_STATE_MONITOR)
    {
        return POTR_ERR_PROTOCOL;
    }

    *count = (size_t)packet->payload[1];
    if (*count < 1U || *count > POTR_FLOW_CONTROL_MONITORED_RECEIVER_MAX ||
        (size_t)packet->payload_size !=
            POTR_FLOW_CONTROL_MONITOR_HEADER_SIZE + POTR_FLOW_CONTROL_MONITOR_ENTRY_SIZE * *count)
    {
        return POTR_ERR_PROTOCOL;
    }

    return POTR_OK;
}

/**
 *  @brief          開封済みのフロー制御パケットの形式が正しいかを返します。
 *  @param[in]      packet  開封済みのフロー制御パケット (payload_size はホスト バイト オーダー)。NULL は許可しません。
 *  @return         状態、ペイロード長、理由と送出上限の組み合わせがどれも正しい場合は 1、それ以外は 0。
 *                  失敗モードのない述語のため共通結果コードの適用対象外。
 *
 *  受けた側の通信種別と役割で、その状態を使うかどうかは調べません。
 */
static inline int flow_control_is_well_formed(const potr_packet *packet)
{
    potr_flow_control_state state;
    uint32_t send_limit = 0U;
    uint8_t reasons = 0U;
    size_t count = 0U;

    return flow_control_payload_decode(packet, &state, &send_limit, &reasons) == POTR_OK ||
           flow_control_monitor_decode(packet, &count) == POTR_OK;
}

/**
 *  @brief          検査済みの監視対象の一覧から、index 番目の受信者のセッション識別子を取り出します。
 *  @param[in]      packet      flow_control_monitor_decode() で検査済みのパケット。NULL は許可しません。
 *  @param[in]      index       取り出す受信者の位置 (0 以上、台数未満)。
 *  @param[out]     session     セッション識別子の格納先 (service_id は変更しません)。NULL は許可しません。
 *
 *  ネットワーク バイト オーダーの値を、バイトの並びから組み立てます。
 */
static inline void flow_control_monitor_entry(const potr_packet *packet, size_t index,
                                              potr_internal_packet_session_hdr *session)
{
    const uint8_t *entry =
        packet->payload + POTR_FLOW_CONTROL_MONITOR_HEADER_SIZE + POTR_FLOW_CONTROL_MONITOR_ENTRY_SIZE * index;
    uint64_t tv_sec = 0U;
    uint64_t tv_nsec = 0U;
    uint32_t session_id = 0U;
    size_t i;

    for (i = POTR_IDENTITY_UTC_SEC_OFF; i < POTR_IDENTITY_UTC_SEC_OFF + POTR_IDENTITY_UTC_SEC_SIZE; i++)
    {
        tv_sec = (tv_sec << 8) | (uint64_t)entry[i];
    }

    for (i = POTR_IDENTITY_ID_OFF; i < POTR_IDENTITY_ID_OFF + POTR_IDENTITY_ID_SIZE; i++)
    {
        session_id = (session_id << 8) | (uint32_t)entry[i];
    }

    for (i = POTR_IDENTITY_UTC_NSEC_OFF; i < POTR_IDENTITY_UTC_NSEC_OFF + POTR_IDENTITY_UTC_NSEC_SIZE; i++)
    {
        tv_nsec = (tv_nsec << 8) | (uint64_t)entry[i];
    }

    session->session_tv_sec = (int64_t)tv_sec;
    session->session_id = session_id;
    session->session_tv_nsec = (int64_t)tv_nsec;
}

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          NACK パケットを構築します。
     *  @param[out]     packet       構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr         セッション識別ヘッダーへのポインター。
     *  @param[in]      nack_num     再送要求する通番。
     *  @param[out]     payload      ペイロードの格納先 (POTR_NACK_PAYLOAD_SIZE [byte])。NULL は許可しません。
     *                               packet->payload が指すため、packet を使い終わるまで保持してください。
     *  @param[in]      counter_high 要求先のセッションから受け入れた最大の送出番号の下位 96 ビットのうち、上位 32 ビット。
     *  @param[in]      counter_low  同じ送出番号の下位 64 ビット。
     *  @return         成功時は POTR_OK、引数が不正な場合は POTR_ERR_INVALID_ARGUMENT を返します。
     */
    extern int potr_internal_packet_build_nack(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                               uint32_t nack_num, uint8_t *payload, uint32_t counter_high,
                                               uint64_t counter_low);

    /**
     *  @brief          フロー制御パケットを構築します。
     *  @param[out]     packet      構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr        送出する側自身のセッション識別ヘッダーへのポインター。
     *  @param[out]     payload     ペイロードの格納先 (問い合わせは 1 [byte] 以上、それ以外は POTR_FLOW_CONTROL_PAYLOAD_SIZE [byte])。
     *                              packet->payload はこの領域を指すため、封緘が終わるまで有効であること。
     *  @param[in]      state       状態 (POTR_FLOW_CONTROL_STATE_SUPPRESS、POTR_FLOW_CONTROL_STATE_RESUME、
     *                              POTR_FLOW_CONTROL_STATE_QUERY、または POTR_FLOW_CONTROL_STATE_UNLIMITED)。
     *  @param[in]      send_limit  送出上限 (送信側が送出してよい DATA の通番の上限。この通番以上を送出しない)。
     *                              状態が問い合わせまたは上限なしの場合と、理由に
     *                              POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT を立てる場合は 0 を指定すること。
     *  @param[in]      reasons     理由のビット (POTR_FLOW_CONTROL_REASON_*)。
     *                              状態が問い合わせまたは上限なしの場合は 0 を指定すること。
     *  @return         成功時は POTR_OK、引数または状態の値が不正な場合、問い合わせまたは上限なしで send_limit または
     *                  reasons が 0 でない場合、理由と送出上限の組み合わせが意味を持たない場合
     *                  (flow_control_reasons_valid()) は POTR_ERR_INVALID_ARGUMENT を返します。
     *
     *  通番を消費せず、ウィンドウに登録しません (NACK・再送の対象外)。seq_num と ack_num は常に 0 です。\n
     *  状態が問い合わせの場合、ペイロードは状態 1 [byte] のみです。それ以外の場合、ペイロードは先頭 1 [byte] が状態、
     *  続く 4 [byte] がネットワーク バイト オーダーの送出上限です。抑制の要求と解除では、その後に理由 1 [byte] が続きます。
     */
    extern int potr_internal_packet_build_flow_control(potr_packet *packet,
                                                       const potr_internal_packet_session_hdr *shdr, uint8_t *payload,
                                                       potr_flow_control_state state, uint32_t send_limit,
                                                       uint8_t reasons);

    /**
     *  @brief          監視対象の一覧のフロー制御パケットを構築します。
     *  @param[out]     packet      構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr        送出する側 (multicast と broadcast の送信者) 自身のセッション識別ヘッダーへのポインター。
     *  @param[out]     payload     ペイロードの格納先 (POTR_FLOW_CONTROL_MONITOR_PAYLOAD_MAX [byte] 以上)。
     *                              packet->payload はこの領域を指すため、封緘が終わるまで有効であること。
     *  @param[in]      receivers   監視対象の受信者のセッション識別子の配列 (service_id は使いません)。
     *  @param[in]      count       受信者の台数 (1 以上、POTR_FLOW_CONTROL_MONITORED_RECEIVER_MAX 以下)。
     *  @return         成功時は POTR_OK、引数が NULL の場合と台数が範囲にない場合は POTR_ERR_INVALID_ARGUMENT を返します。
     *
     *  ペイロードは、先頭 1 [byte] が状態 (POTR_FLOW_CONTROL_STATE_MONITOR)、次の 1 [byte] が台数、
     *  続いて台数分の受信者のセッション識別子 (1 台 20 [byte]、ヘッダーと同じ並びのネットワーク バイト オーダー) です。\n
     *  通番を消費せず、ウィンドウに登録しません (NACK・再送の対象外)。seq_num と ack_num は常に 0 です。
     */
    extern int potr_internal_packet_build_flow_control_list(potr_packet *packet,
                                                            const potr_internal_packet_session_hdr *shdr,
                                                            uint8_t *payload,
                                                            const potr_internal_packet_session_hdr *receivers,
                                                            size_t count);

    /**
     *  @brief          PING パケットを構築します。
     *  @param[out]     packet             構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr               セッション識別ヘッダーへのポインター。
     *  @param[in]      seq_num            通番 (ウィンドウ管理に使用)。
     *  @param[in]      health_payload     パス PING 受信状態ペイロードへのポインター (POTR_PING_STATE_* 値の配列)。
     *                                     NULL の場合はペイロードなし (payload_size=0)。
     *  @param[in]      health_payload_size ペイロード長 [byte]。通常 POTR_MAX_PATH。health_payload が NULL の場合は無視。
     *  @return         成功時は POTR_OK、引数が不正な場合は POTR_ERR_INVALID_ARGUMENT を返します。
     *
     *  ヘルス チェック パケットです。\n
     *  通番には送信側の next_seq (次に送出する DATA に割り当てる通番) を格納します。\n
     *  PING はウィンドウに登録されません (NACK・再送の対象外)。\n
     *  ack_num は常に 0。受信者は seq_num を上限として欠番を一括 NACK します。\n
     *  ペイロードには POTR_MAX_PATH バイトのパス受信状態 (POTR_PING_STATE_*) を格納します。
     */
    extern int potr_internal_packet_build_ping(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                               uint32_t seq_num, const uint8_t *health_payload,
                                               uint16_t health_payload_size);

    /**
     *  @brief          再送不能通知 (REJECT) パケットを構築します。
     *  @param[out]     packet      構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr        セッション識別ヘッダーへのポインター。
     *  @param[in]      seq_num     再送不能な通番。ack_num フィールドに格納します。
     *  @return         成功時は POTR_OK、引数が不正な場合は POTR_ERR_INVALID_ARGUMENT を返します。
     *
     *  受信者から NACK を受け取ったが、送信ウィンドウに該当パケットが存在しない場合に送信者が返すパケットです。\n
     *  受信者は通知された通番が自身の欠番に当たる場合に切断を通知して受信の状態を破棄し、次に届いたパケットから受信を再開します。\n
     *  FIN を保留中の場合は、即時に FIN を発火して終了します。
     */
    extern int potr_internal_packet_build_reject(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                                 uint32_t seq_num);

    /**
     *  @brief          正常終了通知 (FIN) パケットを構築します。
     *  @param[out]     packet      構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr        セッション識別ヘッダーへのポインター。
     *  @return         成功時は POTR_OK、引数が不正な場合は POTR_ERR_INVALID_ARGUMENT を返します。
     *
     *  送信者が potr_service_close 時に送出する終了通知パケットです。ペイロードなし。\n
     *  `POTR_FLAG_FIN_TARGET_VALID` と `ack_num` の設定は呼び出し側が行います。\n
     *  受信者は target 付き FIN の場合のみ `ack_num` を参照して
     *  受信ウィンドウ追い付き後まで DISCONNECTED を遅延できます。
     */
    extern int potr_internal_packet_build_fin(potr_packet *packet, const potr_internal_packet_session_hdr *shdr);

    /**
     *  @brief          FIN 完了応答 (FIN_ACK) パケットを構築します。
     *  @param[out]     packet          構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr            セッション識別ヘッダーへのポインター。
     *  @param[in]      fin_target_seq  完了した FIN target 通番。
     *  @return         成功時は POTR_OK、引数が不正な場合は POTR_ERR_INVALID_ARGUMENT を返します。
     */
    extern int potr_internal_packet_build_fin_ack(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                                  uint32_t fin_target_seq);

    /**
     *  @brief          データ パケット (パック コンテナー) を構築します。
     *  @param[out]     out             構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr            セッション識別ヘッダーへのポインター。
     *  @param[in]      seq_num         外側パケットの通番。再送・順序整列に使用します。
     *  @param[in]      packed_payload  送信スレッドが構築したペイロード エレメント列。
     *  @param[in]      payload_size    packed_payload のバイト数。
     *  @return         成功時は POTR_OK、引数が不正な場合は POTR_ERR_INVALID_ARGUMENT を返します。
     *
     *  すべてのデータ パケットはパック コンテナー形式で送受信します。\n
     *  ペイロード エレメントが 1 件のみの場合も同じ形式を使用します。\n
     *  再送・順序整列の単位は外側パケット (本関数が構築する UDP ペイロード) であり、
     *  通番は外側パケットの seq_num フィールドで管理します。\n
     *  ペイロード エレメントの形式は flags(2) + payload_size(4) + payload(N) です。\n
     *  受信者は POTR_FLAG_DATA を検出後 potr_internal_packet_unpack_next() でペイロード エレメントを展開します。
     */
    extern int potr_internal_packet_build_packed(potr_packet *out, const potr_internal_packet_session_hdr *shdr,
                                                 uint32_t seq_num, const void *packed_payload, size_t payload_size);

    /**
     *  @brief          データ パケットから次のペイロード エレメントを取り出します。
     *  @param[in]      container  potr_internal_packet_parse() 済みのデータ パケット (POTR_FLAG_DATA)。
     *  @param[in,out]  offset     コンテナー payload 内の読み取り位置。呼び出し毎に更新。
     *  @param[out]     elem_out   取り出したペイロード エレメントを格納する構造体へのポインター。
     *  @return         ペイロード エレメントを取り出せた場合は POTR_OK、引数が NULL の場合は
     *                  POTR_ERR_INVALID_ARGUMENT、末尾に達した場合は POTR_ERR_EOF、
     *                  エレメントが不正な場合は POTR_ERR_PROTOCOL を返します。
     *
     *  ペイロード エレメントの形式は flags(2) + payload_size(4) + payload(N) です。\n
     *  通番は外側パケットで管理するためペイロード エレメントには含まれません。\n
     *  container->payload_size はホスト バイト オーダー (potr_internal_packet_parse() 変換済み) で参照します。\n
     *  elem_out の session 情報は container から引き継ぎます。
     */
    extern int potr_internal_packet_unpack_next(const potr_packet *container, size_t *offset, potr_packet *elem_out);

    /**
     *  @brief          受信バイト列をパケット構造体に解析します。
     *  @param[out]     packet      解析結果を格納するパケット構造体へのポインター。
     *  @param[in]      buf         受信バイト列へのポインター。
     *  @param[in]      buf_size    受信バイト列の長さ。
     *  @return         成功時は POTR_OK、引数が NULL の場合は POTR_ERR_INVALID_ARGUMENT、
     *                  受信データが不正 (ヘッダー長未満、バージョン不一致、長さ不整合) な場合は
     *                  POTR_ERR_PROTOCOL を返します。
     *
     *  各フィールドをホスト バイト オーダーに変換して構造体に格納します。
     */
    extern int potr_internal_packet_parse(potr_packet *packet, const void *buf, size_t buf_size);

    /**
     *  @brief          パケットのヘッダー + ペイロードの合計バイト数を返します。
     *  @param[in]      packet  対象のパケット構造体へのポインター。
     *                          potr_internal_packet_build_*() で構築した NBO パケットを渡すこと。
     *                          potr_internal_packet_parse() 済み (ホスト バイト オーダー) のパケットを
     *                          渡すと payload_size の ntohs 変換が二重になり誤値を返します。
     *  @return         パケットの送信サイズ [byte]。packet が NULL の場合は 0。
     *
     *  UDP 送信時に sendto() へ渡すバイト数を求めるために使用します。\n
     *  内部で ntohs(packet->payload_size) を呼び出すため、引数は必ず NBO 状態で渡してください。
     */
    extern size_t potr_internal_packet_wire_size(const potr_packet *packet);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_PROTOCOL_PACKET_H */
