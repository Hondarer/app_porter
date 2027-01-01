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
#include <porter/potr_type_properties.h>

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
 * NACK のペイロードで、要求する側が相手のセッションから受け入れた最大の送出番号の長さ [byte]。
 * 下位 96 ビットを、ヘッダーと同じ並び (tx_counter_high、tx_counter、ネットワーク バイト オーダー) で格納する。
 */
#define POTR_NACK_COUNTER_SIZE (POTR_PKT_SIZE_TX_COUNTER_HIGH + POTR_PKT_SIZE_TX_COUNTER)

/** NACK のペイロードで、欠けた番号のビット列が始まる位置 [byte]。 */
#define POTR_NACK_OFF_BITMAP POTR_NACK_COUNTER_SIZE

/** NACK の 1 つのビット列で表す番号の数。window_size の最大値と同じため、欠けた番号を 1 つの要求で必ず表せる。 */
#define POTR_NACK_BITMAP_BITS POTR_MAX_WINDOW_SIZE

/**
 * 欠けた番号のビット列の長さ [byte]。
 * k 番目のビット (先頭のバイトの最下位ビットを 0 番目とする) が 1 なら、ack_num + k の番号を求める。
 */
#define POTR_NACK_BITMAP_SIZE (POTR_NACK_BITMAP_BITS / 8U)

/** NACK のペイロード長 [byte]。window_size によらず同じ長さとする。 */
#define POTR_NACK_PAYLOAD_SIZE (POTR_NACK_OFF_BITMAP + POTR_NACK_BITMAP_SIZE)

static_assert(POTR_NACK_COUNTER_SIZE == 12U &&
                  POTR_PKT_OFF_TX_COUNTER == POTR_PKT_OFF_TX_COUNTER_HIGH + POTR_PKT_SIZE_TX_COUNTER_HIGH,
              "porter: nack payload must hold the 96-bit transmit counter");
static_assert(POTR_NACK_BITMAP_BITS % 8U == 0U && POTR_NACK_PAYLOAD_SIZE == 44U,
              "porter: nack payload must be 44 bytes");

/** 1 パケットのペイロードの最大長として扱う下限 [byte]。設定の max_payload の下限と同じ。 */
#define POTR_INTERNAL_PAYLOAD_MIN 64U

/* max_payload の下限で開いた局どうしでも、欠けた番号を 1 つの NACK で求められるようにする。 */
static_assert(POTR_NACK_PAYLOAD_SIZE + POTR_CRYPTO_TAG_SIZE <= POTR_INTERNAL_PAYLOAD_MIN,
              "porter: nack payload must fit in the minimum payload limit");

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

/** REJECT のペイロード長 [byte]。再送を求めた相手のセッション識別子を格納する。 */
#define POTR_REJECT_PAYLOAD_SIZE POTR_IDENTITY_SIZE

/** window_size として知らせる値の下限。設定の window_size の下限と同じ。 */
#define POTR_INTERNAL_WINDOW_SIZE_MIN 2U

/**
 * フロー制御パケット (抑制の要求、解除) のペイロード長 [byte]。
 * 先頭 1 [byte] が状態 (POTR_FLOW_CONTROL_STATE_*)、続く 4 [byte] が送出上限 (uint32、ネットワーク バイト オーダー)、
 * 最後の 1 [byte] が理由 (POTR_FLOW_CONTROL_REASON_*)。
 * 受信者を載せた問い合わせを除くフロー制御パケットのうちで最も長いため、ペイロードの格納先の大きさにも使う。
 */
#define POTR_FLOW_CONTROL_PAYLOAD_SIZE 6U

/**
 * フロー制御パケット (上限なし: POTR_FLOW_CONTROL_STATE_UNLIMITED) のペイロード長 [byte]。
 * 先頭 1 [byte] が状態、続く 4 [byte] が 0。理由は持たない。
 */
#define POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE 5U

/**
 * フロー制御パケット (問い合わせ: POTR_FLOW_CONTROL_STATE_QUERY) の、受信者を載せない場合のペイロード長 [byte]。
 * 状態 1 [byte] のみ。1 対 1 の通信種別で使う。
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
    (POTR_FLOW_CONTROL_REASON_CAPACITY | POTR_FLOW_CONTROL_REASON_TRACE | POTR_FLOW_CONTROL_REASON_SKIPPED | \
     POTR_FLOW_CONTROL_REASON_PENDING | POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT)

static_assert(POTR_FLOW_CTRL_OFF_LIMIT == POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE - 4U &&
                  POTR_FLOW_CTRL_OFF_REASONS == POTR_FLOW_CTRL_OFF_LIMIT + 4U &&
                  POTR_FLOW_CONTROL_PAYLOAD_SIZE == POTR_FLOW_CTRL_OFF_REASONS + 1U,
              "porter: flow control reasons must follow the 4-byte send limit");
static_assert(POTR_FLOW_CONTROL_REASON_MASK == POTR_FLOW_CONTROL_REASON_CAPACITY + POTR_FLOW_CONTROL_REASON_TRACE +
                                                   POTR_FLOW_CONTROL_REASON_SKIPPED + POTR_FLOW_CONTROL_REASON_PENDING +
                                                   POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT &&
                  POTR_FLOW_CONTROL_REASON_MASK <= UINT8_MAX,
              "porter: flow control reason bits must fit in 1 byte and must not overlap");
static_assert(POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE == POTR_FLOW_CTRL_OFF_STATE + 1U,
              "porter: flow control query payload must hold the state only");

/** 受信者を載せた問い合わせのペイロードで、受信者の数 (1 [byte]) が始まる位置 [byte]。 */
#define POTR_FLOW_CTRL_OFF_QUERY_COUNT 1U

/** 受信者を載せた問い合わせのペイロードで、受信者のセッション識別子の並びが始まる位置 [byte]。 */
#define POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS 2U

/**
 * 1 つの問い合わせに載せる受信者の数の上限。
 * 載せた受信者は一斉に返信する。返信が集中して送信側の受信バッファーがあふれないように制限する。
 */
#define POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX 64U

/** 受信者を載せた問い合わせのペイロード長の上限 [byte]。 */
#define POTR_FLOW_CONTROL_QUERY_PAYLOAD_MAX \
    (POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_SIZE * POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX)

static_assert(POTR_FLOW_CTRL_OFF_QUERY_COUNT == POTR_FLOW_CTRL_OFF_STATE + 1U &&
                  POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS == POTR_FLOW_CTRL_OFF_QUERY_COUNT + 1U,
              "porter: receivers must follow the 1-byte count in a flow control query");
static_assert(POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX >= 1U && POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX <= UINT8_MAX,
              "porter: receivers in a flow control query must fit in the 1-byte count");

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
 *  - 「送出上限を運ばない」印と、「途中のデータを利用者へ渡せなかった」印または「処理待ちのデータがある」印の両方が立っている。送出上限を載せない通知は、番号も載せないためである。
 */
static inline int flow_control_reasons_valid(potr_flow_control_state state, uint32_t send_limit, uint8_t reasons)
{
    const int has_capacity = (reasons & POTR_FLOW_CONTROL_REASON_CAPACITY) != 0U;
    const int has_trace = (reasons & POTR_FLOW_CONTROL_REASON_TRACE) != 0U;
    const int has_skipped = (reasons & POTR_FLOW_CONTROL_REASON_SKIPPED) != 0U;
    const int has_pending = (reasons & POTR_FLOW_CONTROL_REASON_PENDING) != 0U;
    const int has_no_send_limit = (reasons & POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT) != 0U;

    if (((uint32_t)reasons & ~(uint32_t)POTR_FLOW_CONTROL_REASON_MASK) != 0U)
    {
        return 0;
    }

    if (has_no_send_limit && (send_limit != 0U || has_skipped || has_pending))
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
 *  @brief          開封済みの問い合わせに載っている受信者の数を返します。
 *  @param[in]      packet  状態が問い合わせの、開封済みのフロー制御パケット (payload_size はホスト バイト オーダー)。
 *                          NULL は許可しません。
 *  @return         受信者の数。受信者を載せない形の場合、数が 1 から POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX の範囲に
 *                  ない場合、ペイロード長が「2 + 20 × 受信者の数」でない場合は 0。
 *                  数を返す値関数のため共通結果コードの適用対象外。
 */
static inline size_t flow_control_query_receiver_count(const potr_packet *packet)
{
    size_t count;

    if (packet->payload == NULL || packet->payload_size < POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS)
    {
        return 0U;
    }

    count = (size_t)packet->payload[POTR_FLOW_CTRL_OFF_QUERY_COUNT];

    if (count > POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX ||
        (size_t)packet->payload_size != POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_SIZE * count)
    {
        return 0U;
    }

    return count;
}

/**
 *  @brief          PING、問い合わせ、範囲を載せない DATA の ack_num に載る window_size の値が正しいかを返します。
 *  @param[in]      window_size  ack_num の値。
 *  @return         2 から POTR_MAX_WINDOW_SIZE の範囲にある場合は 1、それ以外は 0。
 *                  失敗モードのない述語のため共通結果コードの適用対象外。
 */
static inline int packet_window_size_is_valid(uint32_t window_size)
{
    return window_size >= POTR_INTERNAL_WINDOW_SIZE_MIN && window_size <= POTR_MAX_WINDOW_SIZE;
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
 *  @return         形式が正しい場合は POTR_OK、ペイロード長が状態に合わない場合 (受信者を載せない問い合わせは 1 [byte]、
 *                  受信者を載せた問い合わせは「2 + 20 × 受信者の数」[byte]、上限なしは 5 [byte]、抑制の要求と解除は 6 [byte])、
 *                  受信者の数が 1 から POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX の範囲にない場合、状態が不正な場合、
 *                  上限なしで送出上限の欄が 0 でない場合、理由と送出上限の組み合わせが意味を持たない場合
 *                  (flow_control_reasons_valid()) は POTR_ERR_PROTOCOL を返します。失敗時の出力は不定です。
 *
 *  送出上限はネットワーク バイト オーダーの 4 [byte] を、バイトの並びから組み立てます。\n
 *  seq_num と ack_num に使える値と、通信種別に合う問い合わせの形は通信種別で異なるため、ここでは調べません
 *  (flow_control_is_well_formed())。
 */
static inline int flow_control_payload_decode(const potr_packet *packet, potr_flow_control_state *state,
                                              uint32_t *send_limit, uint8_t *reasons)
{
    uint8_t raw_state;
    uint32_t limit;

    if (packet->payload == NULL || packet->payload_size == 0U)
    {
        return POTR_ERR_PROTOCOL;
    }

    /* ペイロードの 1 [byte] の値は、検証を終えてから状態の型へ変換する。 */
    raw_state = packet->payload[POTR_FLOW_CTRL_OFF_STATE];
    if (raw_state == POTR_FLOW_CONTROL_STATE_QUERY)
    {
        if (packet->payload_size != POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE &&
            flow_control_query_receiver_count(packet) == 0U)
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
 *  @brief          開封済みのフロー制御パケットの形式が、通信種別に対して正しいかを返します。
 *  @param[in]      type    自分のサービスの通信種別。
 *  @param[in]      packet  開封済みのフロー制御パケット (payload_size はホスト バイト オーダー)。NULL は許可しません。
 *  @return         状態、ペイロード長、理由と送出上限の組み合わせ、seq_num と ack_num がどれも正しい場合は 1、
 *                  それ以外は 0。失敗モードのない述語のため共通結果コードの適用対象外。
 *
 *  TCP では、問い合わせと「途中のデータを利用者へ渡せなかった」印を使わず、seq_num と ack_num は 0 です。\n
 *  UDP では、上限なしを使いません。問い合わせの ack_num は相手の window_size で、受信者を載せた形は
 *  multicast と broadcast だけが使います。送出上限を載せた抑制の要求と解除の seq_num と ack_num は、
 *  番号が一巡するため、すべての値を受け付けます。\n
 *  受けた側の役割で、その状態を使うかどうかは調べません。
 */
static inline int flow_control_is_well_formed(potr_type type, const potr_packet *packet)
{
    potr_flow_control_state state;
    uint32_t send_limit = 0U;
    uint8_t reasons = 0U;

    if (flow_control_payload_decode(packet, &state, &send_limit, &reasons) != POTR_OK)
    {
        return 0;
    }

    if (is_tcp_type(type))
    {
        return state != POTR_FLOW_CONTROL_STATE_QUERY && packet->seq_num == 0U && packet->ack_num == 0U &&
               (reasons & (POTR_FLOW_CONTROL_REASON_SKIPPED | POTR_FLOW_CONTROL_REASON_PENDING)) == 0U;
    }

    if (state == POTR_FLOW_CONTROL_STATE_UNLIMITED)
    {
        return 0;
    }

    if (state == POTR_FLOW_CONTROL_STATE_QUERY)
    {
        const int has_receivers = flow_control_query_receiver_count(packet) != 0U;

        return packet_window_size_is_valid(packet->ack_num) && has_receivers == type_uses_shared_destination(type);
    }

    return (reasons & POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT) == 0U || (packet->seq_num == 0U && packet->ack_num == 0U);
}

/**
 *  @brief          ペイロードに並ぶセッション識別子を取り出します。
 *  @param[in]      identity  セッション識別子の先頭 (POTR_IDENTITY_SIZE [byte])。NULL は許可しません。
 *  @param[out]     session   セッション識別子の格納先 (service_id と member_id は変更しません)。NULL は許可しません。
 *
 *  ネットワーク バイト オーダーの値を、バイトの並びから組み立てます。
 */
static inline void session_identity_decode(const uint8_t *identity, potr_internal_packet_session_hdr *session)
{
    uint64_t tv_sec = 0U;
    uint64_t tv_nsec = 0U;
    uint32_t session_id = 0U;
    size_t i;

    for (i = POTR_IDENTITY_UTC_SEC_OFF; i < POTR_IDENTITY_UTC_SEC_OFF + POTR_IDENTITY_UTC_SEC_SIZE; i++)
    {
        tv_sec = (tv_sec << 8) | (uint64_t)identity[i];
    }

    for (i = POTR_IDENTITY_ID_OFF; i < POTR_IDENTITY_ID_OFF + POTR_IDENTITY_ID_SIZE; i++)
    {
        session_id = (session_id << 8) | (uint32_t)identity[i];
    }

    for (i = POTR_IDENTITY_UTC_NSEC_OFF; i < POTR_IDENTITY_UTC_NSEC_OFF + POTR_IDENTITY_UTC_NSEC_SIZE; i++)
    {
        tv_nsec = (tv_nsec << 8) | (uint64_t)identity[i];
    }

    session->session_tv_sec = (int64_t)tv_sec;
    session->session_id = session_id;
    session->session_tv_nsec = (int64_t)tv_nsec;
}

/**
 *  @brief          ペイロードに並ぶセッション識別子が、指定したセッションのものかを返します。
 *  @param[in]      identity    セッション識別子の先頭 (POTR_IDENTITY_SIZE [byte])。NULL は許可しません。
 *  @param[in]      session_id  比べるセッションの識別子。
 *  @param[in]      session_ts  比べるセッションの開始時刻。NULL は許可しません。
 *  @return         一致する場合は 1、しない場合は 0。失敗モードのない述語のため共通結果コードの適用対象外。
 */
static inline int session_identity_matches(const uint8_t *identity, uint32_t session_id,
                                           const cplat_utc_time *session_ts)
{
    potr_internal_packet_session_hdr session = {0, 0, 0U, 0U, 0};

    session_identity_decode(identity, &session);

    return session.session_id == session_id && session.session_tv_sec == session_ts->tv_sec &&
           session.session_tv_nsec == session_ts->tv_nsec;
}

/**
 *  @brief          送信側の window_size を運ぶ DATA または PING かを返します。
 *  @param[in]      type    通信種別。
 *  @param[in]      packet  開封済みの DATA または PING。NULL は許可しません。
 *  @return         ack_num に window_size が載る場合は 1、それ以外は 0。
 *                  失敗モードのない述語のため共通結果コードの適用対象外。
 *
 *  再送を行う UDP の PING と、送出上限を載せない DATA が当てはまります。
 */
static inline int packet_carries_window_size(potr_type type, const potr_packet *packet)
{
    return is_reliable_udp_type(type) &&
           ((packet->flags & POTR_FLAG_PING) != 0U ||
            ((packet->flags & POTR_FLAG_DATA) != 0U && (packet->flags & POTR_FLAG_SEND_LIMIT) == 0U));
}

/**
 *  @brief          NACK のビット列で、指定した位置の番号を求めているかを返します。
 *  @param[in]      bitmap  ビット列の先頭 (POTR_NACK_BITMAP_SIZE [byte])。NULL は許可しません。
 *  @param[in]      index   位置 (0 以上 POTR_NACK_BITMAP_BITS 未満)。ack_num + index の番号を表します。
 *  @return         求めている場合は 1、いない場合は 0。失敗モードのない述語のため共通結果コードの適用対象外。
 */
static inline int nack_bitmap_test(const uint8_t *bitmap, size_t index)
{
    return ((uint32_t)bitmap[index / 8U] >> (index % 8U)) & 1U;
}

/**
 *  @brief          NACK のビット列に、指定した位置の番号を求める印を付けます。
 *  @param[in,out]  bitmap  ビット列の先頭 (POTR_NACK_BITMAP_SIZE [byte])。NULL は許可しません。
 *  @param[in]      index   位置 (0 以上 POTR_NACK_BITMAP_BITS 未満)。
 */
static inline void nack_bitmap_set(uint8_t *bitmap, size_t index)
{
    bitmap[index / 8U] = (uint8_t)(bitmap[index / 8U] | (1U << (index % 8U)));
}

/**
 *  @brief          開封済みの NACK のペイロードの形式が正しいかを返します。
 *  @param[in]      packet  開封済みの NACK (payload_size はホスト バイト オーダー)。NULL は許可しません。
 *  @return         ペイロード長が POTR_NACK_PAYLOAD_SIZE で、ビット列の 0 番目が 1 の場合は 1、それ以外は 0。
 *                  失敗モードのない述語のため共通結果コードの適用対象外。
 */
static inline int nack_is_well_formed(const potr_packet *packet)
{
    return packet->payload != NULL && packet->payload_size == POTR_NACK_PAYLOAD_SIZE &&
           nack_bitmap_test(packet->payload + POTR_NACK_OFF_BITMAP, 0U) != 0;
}

/**
 *  @brief          開封済みの REJECT のペイロードの形式が正しいかを返します。
 *  @param[in]      packet  開封済みの REJECT (payload_size はホスト バイト オーダー)。NULL は許可しません。
 *  @return         ペイロード長が POTR_REJECT_PAYLOAD_SIZE の場合は 1、それ以外は 0。
 *                  失敗モードのない述語のため共通結果コードの適用対象外。
 */
static inline int reject_is_well_formed(const potr_packet *packet)
{
    return packet->payload != NULL && packet->payload_size == POTR_REJECT_PAYLOAD_SIZE;
}

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          NACK パケットを構築します。欠けている番号を、1 つの要求にまとめて求めます。
     *  @param[out]     packet       構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr         セッション識別ヘッダーへのポインター。
     *  @param[in]      nack_num     欠けている最初の番号。
     *  @param[out]     payload      ペイロードの格納先 (POTR_NACK_PAYLOAD_SIZE [byte])。NULL は許可しません。
     *                               packet->payload が指すため、packet を使い終わるまで保持してください。
     *  @param[in]      counter_high 要求先のセッションから受け入れた最大の送出番号の下位 96 ビットのうち、上位 32 ビット。
     *  @param[in]      counter_low  同じ送出番号の下位 64 ビット。
     *  @param[in]      bitmap       求める番号のビット列 (POTR_NACK_BITMAP_SIZE [byte])。NULL は許可しません。
     *                               nack_bitmap_set() で作ります。k 番目のビットは nack_num + k の番号を表します。
     *  @return         成功時は POTR_OK、引数が NULL の場合とビット列の 0 番目が 0 の場合は
     *                  POTR_ERR_INVALID_ARGUMENT を返します。
     */
    extern int potr_internal_packet_build_nack(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                               uint32_t nack_num, uint8_t *payload, uint32_t counter_high,
                                               uint64_t counter_low, const uint8_t *bitmap);

    /**
     *  @brief          フロー制御パケットを構築します。
     *  @param[out]     packet      構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr        送出する側自身のセッション識別ヘッダーへのポインター。
     *  @param[out]     payload     ペイロードの格納先 (POTR_FLOW_CONTROL_PAYLOAD_SIZE [byte] 以上)。
     *                              packet->payload はこの領域を指すため、封緘が終わるまで有効であること。
     *  @param[in]      state       状態 (POTR_FLOW_CONTROL_STATE_SUPPRESS、POTR_FLOW_CONTROL_STATE_RESUME、
     *                              または POTR_FLOW_CONTROL_STATE_UNLIMITED)。
     *  @param[in]      send_limit  送出上限 (送信側が送出してよい DATA の通番の上限。この通番以上を送出しない)。
     *                              状態が上限なしの場合と、理由に
     *                              POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT を立てる場合は 0 を指定すること。
     *  @param[in]      reasons     理由のビット (POTR_FLOW_CONTROL_REASON_*)。
     *                              状態が上限なしの場合は 0 を指定すること。
     *  @param[in]      received_next  受信側が次に受け取る番号。seq_num に格納します。
     *  @param[in]      received_first 受信側が受け取り始めた番号。ack_num に格納します。
     *                              TCP の場合、状態が上限なしの場合、理由に POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT を立てる
     *                              場合は、received_next と received_first に 0 を指定すること。
     *  @return         成功時は POTR_OK、引数または状態の値が不正な場合、上限なしで send_limit または
     *                  reasons が 0 でない場合、理由と送出上限の組み合わせが意味を持たない場合
     *                  (flow_control_reasons_valid()) は POTR_ERR_INVALID_ARGUMENT を返します。
     *
     *  通番を消費せず、ウィンドウに登録しません (NACK・再送の対象外)。\n
     *  ペイロードは先頭 1 [byte] が状態、続く 4 [byte] がネットワーク バイト オーダーの送出上限です。
     *  抑制の要求と解除では、その後に理由 1 [byte] が続きます。
     */
    extern int potr_internal_packet_build_flow_control(potr_packet *packet,
                                                       const potr_internal_packet_session_hdr *shdr, uint8_t *payload,
                                                       potr_flow_control_state state, uint32_t send_limit,
                                                       uint8_t reasons, uint32_t received_next,
                                                       uint32_t received_first);

    /**
     *  @brief          問い合わせのフロー制御パケットを構築します。
     *  @param[out]     packet      構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr        送出する側自身のセッション識別ヘッダーへのポインター。
     *  @param[out]     payload     ペイロードの格納先。受信者を載せる場合は POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS +
     *                              POTR_IDENTITY_SIZE × count [byte] 以上、載せない場合は 1 [byte] 以上。
     *                              packet->payload はこの領域を指すため、封緘が終わるまで有効であること。
     *  @param[in]      next_seq    送出する側が次に使う DATA の番号。seq_num に格納します。
     *  @param[in]      window_size 送出する側の window_size。ack_num に格納します。
     *  @param[in]      receivers   範囲を求める受信者のセッション識別子の配列 (service_id と member_id は使いません)。
     *                              count が 0 の場合は NULL を指定できます。
     *  @param[in]      count       受信者の数 (POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX 以下)。
     *                              multicast と broadcast では 1 以上、1 対 1 の通信種別では 0 を指定すること。
     *  @return         成功時は POTR_OK、引数が不正な場合は POTR_ERR_INVALID_ARGUMENT を返します。
     *
     *  通番を消費せず、ウィンドウに登録しません (NACK・再送の対象外)。
     */
    extern int potr_internal_packet_build_flow_control_query(potr_packet *packet,
                                                             const potr_internal_packet_session_hdr *shdr,
                                                             uint8_t *payload, uint32_t next_seq, uint32_t window_size,
                                                             const potr_internal_packet_session_hdr *receivers,
                                                             size_t count);

    /**
     *  @brief          PING パケットを構築します。
     *  @param[out]     packet             構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr               セッション識別ヘッダーへのポインター。
     *  @param[in]      seq_num            通番 (ウィンドウ管理に使用)。
     *  @param[in]      window_size        送出する側の window_size。再送を行う UDP の通信種別以外では 0 を指定すること。
     *                                     ack_num に格納します。
     *  @param[in]      health_payload     パス PING 受信状態ペイロードへのポインター (POTR_PING_STATE_* 値の配列)。
     *                                     NULL の場合はペイロードなし (payload_size=0)。
     *  @param[in]      health_payload_size ペイロード長 [byte]。通常 POTR_MAX_PATH。health_payload が NULL の場合は無視。
     *  @return         成功時は POTR_OK、引数が不正な場合は POTR_ERR_INVALID_ARGUMENT を返します。
     *
     *  ヘルス チェック パケットです。\n
     *  通番には送信側の next_seq (次に送出する DATA に割り当てる通番) を格納します。\n
     *  PING はウィンドウに登録されません (NACK・再送の対象外)。\n
     *  受信者は seq_num を上限として、欠番をまとめて NACK で求めます。\n
     *  ペイロードには POTR_MAX_PATH バイトのパス受信状態 (POTR_PING_STATE_*) を格納します。
     */
    extern int potr_internal_packet_build_ping(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                               uint32_t seq_num, uint32_t window_size, const uint8_t *health_payload,
                                               uint16_t health_payload_size);

    /**
     *  @brief          再送不能通知 (REJECT) パケットを構築します。
     *  @param[out]     packet      構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr        セッション識別ヘッダーへのポインター。
     *  @param[in]      seq_num     再送不能な通番。ack_num フィールドに格納します。
     *  @param[out]     payload     ペイロードの格納先 (POTR_REJECT_PAYLOAD_SIZE [byte])。NULL は許可しません。
     *                              packet->payload が指すため、packet を使い終わるまで保持してください。
     *  @param[in]      requester   再送を求めた相手のセッション識別子 (service_id と member_id は使いません)。NULL は許可しません。
     *  @return         成功時は POTR_OK、引数が不正な場合は POTR_ERR_INVALID_ARGUMENT を返します。
     *
     *  受信者から NACK を受け取ったが、送信ウィンドウに該当パケットが存在しない場合と、待つのをやめた受信者から
     *  NACK を受け取った場合に、送信者が返すパケットです。\n
     *  受信者は、載っている識別子が自分のもので、通知された通番が自身の欠番に当たる場合に切断を通知して受信の状態を破棄し、
     *  次に届いたパケットから受信を再開します。\n
     *  multicast と broadcast では、DATA と同じ宛先へ送ります。1 台で複数の受信者が同じポートを使う場合は、個別の宛先へ送っても
     *  1 つの受信者にしか届かないためです。このため、だれへの返信かを、載せた識別子で見分けます。\n
     *  FIN を保留中の場合は、即時に FIN を発火して終了します。
     */
    extern int potr_internal_packet_build_reject(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                                 uint32_t seq_num, uint8_t *payload,
                                                 const potr_internal_packet_session_hdr *requester);

    /**
     *  @brief          正常終了通知 (FIN) パケットを構築します。
     *  @param[out]     packet      構築結果を格納するパケット構造体へのポインター。
     *  @param[in]      shdr        セッション識別ヘッダーへのポインター。
     *  @param[in]      received_next  自分が次に受け取る番号 (途中のデータを利用者へ渡せなかったことがあれば、最初に渡せなかった番号)。
     *                              seq_num に格納します。unicast_bidir と unicast_bidir_n1 以外では 0 を指定すること。
     *  @return         成功時は POTR_OK、引数が不正な場合は POTR_ERR_INVALID_ARGUMENT を返します。
     *
     *  送信者が potr_service_close 時に送出する終了通知パケットです。ペイロードなし。\n
     *  `POTR_FLAG_FIN_TARGET_VALID` と `ack_num` の設定は呼び出し側が行います。\n
     *  受信者は target 付き FIN の場合のみ `ack_num` を参照して
     *  受信ウィンドウ追い付き後まで DISCONNECTED を遅延できます。
     */
    extern int potr_internal_packet_build_fin(potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
                                              uint32_t received_next);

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
     *  @param[in]      window_size     送出する側の window_size。再送を行う UDP の通信種別以外では 0 を指定すること。
     *                                  ack_num に格納します。範囲を載せる場合は、呼び出し側が ack_num を書き換えます。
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
                                                 uint32_t seq_num, const void *packed_payload, size_t payload_size,
                                                 uint32_t window_size);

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
