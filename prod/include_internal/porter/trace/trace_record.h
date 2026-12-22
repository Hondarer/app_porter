/**
 *******************************************************************************
 *  @file           trace_record.h
 *  @brief          通信記録の記録点が渡す観測内容の型を定義します。
 *
 *  送受信の記録点は、観測したパケット 1 件を @ref potr_internal_trace_record に詰めて
 *  potr_internal_trace_recorder_record() へ渡します。
 *
 *******************************************************************************
 */

#ifndef POTR_TRACE_TRACE_RECORD_H
#define POTR_TRACE_TRACE_RECORD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /** 記録の送受信の方向。 */
    typedef enum potr_internal_trace_direction
    {
        POTR_TRACE_DIRECTION_SEND = 1, /**< 送信。 */
        POTR_TRACE_DIRECTION_RECV = 2  /**< 受信。 */
    } potr_internal_trace_direction;

    /** 記録の結果。送信の成否と、受信の検証結果を表します。 */
    typedef enum potr_internal_trace_result
    {
        POTR_TRACE_RESULT_OK = 0, /**< 送信に成功した、または受信した入力を受け入れた。 */
        POTR_TRACE_RESULT_SEND_FAILED =
            1, /**< 送信に失敗した (一括送信や連結した書き込みの途中で送れなかった分を含む)。 */
        POTR_TRACE_RESULT_RECV_DISCARD_BASE =
            16 /**< 受信した入力を破棄した理由の先頭の値。この値以上を、破棄の理由ごとに割り当てます。 */
    } potr_internal_trace_result;

    /** 本文の種別。本文の保存を許可するかの判定に使います。 */
    typedef enum potr_internal_trace_body_kind
    {
        POTR_TRACE_BODY_KIND_NONE = 0,         /**< 本文を残さない (KEY、種別が不明なパケット、検証に失敗した入力)。 */
        POTR_TRACE_BODY_KIND_DATA = 1,         /**< DATA とその再送。 */
        POTR_TRACE_BODY_KIND_PING = 2,         /**< PING。 */
        POTR_TRACE_BODY_KIND_REPORT = 3,       /**< REPORT。 */
        POTR_TRACE_BODY_KIND_FLOW_CONTROL = 4, /**< FLOW_CONTROL。 */
        POTR_TRACE_BODY_KIND_HANDSHAKE = 5     /**< HANDSHAKE。 */
    } potr_internal_trace_body_kind;

/** 記録の印: 送信側で再送と判定した。 */
#define POTR_TRACE_RECORD_FLAG_RETRANSMIT ((uint16_t)0x0001U)
/** 記録の印: 保存した本文が平文である (封緘の前、または開封と検証の成功の後の表現)。 */
#define POTR_TRACE_RECORD_FLAG_BODY_PLAINTEXT ((uint16_t)0x0002U)

/** 有効な項目: packet_flags (パケット種別)。 */
#define POTR_TRACE_RECORD_VALID_PACKET_FLAGS ((uint16_t)0x0001U)
/** 有効な項目: セッション識別情報 (session_utc_sec、session_utc_nsec、session_id)。 */
#define POTR_TRACE_RECORD_VALID_SESSION ((uint16_t)0x0002U)
/** 有効な項目: パケット通番 (seq_num)。 */
#define POTR_TRACE_RECORD_VALID_SEQ_NUM ((uint16_t)0x0004U)
/** 有効な項目: 送出通番 (tx_counter、tx_counter_high)。 */
#define POTR_TRACE_RECORD_VALID_TX_COUNTER ((uint16_t)0x0008U)
/** 有効な項目: 相手の IP アドレスとポート (peer_ipv4、peer_port)。 */
#define POTR_TRACE_RECORD_VALID_PEER ((uint16_t)0x0010U)
/** 有効な項目: 送信者のメンバー ID (member_id)。メンバー ID を持たない通信種別では立てません。 */
#define POTR_TRACE_RECORD_VALID_MEMBER ((uint16_t)0x0020U)

    /**
     *  @brief          記録点が観測したパケット 1 件の内容です。
     *
     *  検証に失敗した入力では、読み取れない項目のビットを valid_fields から外し、値を 0 にします。\n
     *  観測時刻 (UTC と単調時計) は、potr_internal_trace_recorder_record() が呼び出しの時点で取得します。
     */
    typedef struct potr_internal_trace_record
    {
        uint8_t direction;        /**< 送受信の方向 (@ref potr_internal_trace_direction)。 */
        uint8_t path_index;       /**< 経路の番号 (0 から)。 */
        uint8_t result;           /**< 結果 (@ref potr_internal_trace_result)。 */
        uint8_t body_kind;        /**< 本文の種別 (@ref potr_internal_trace_body_kind)。 */
        uint16_t record_flags;    /**< 記録の印 (POTR_TRACE_RECORD_FLAG_* の OR)。 */
        uint16_t valid_fields;    /**< 有効な項目 (POTR_TRACE_RECORD_VALID_* の OR)。 */
        uint16_t packet_flags;    /**< パケット ヘッダーのフラグ (パケット種別)。ホスト バイト オーダー。 */
        uint16_t peer_port;       /**< 相手のポート。ホスト バイト オーダー。 */
        uint8_t peer_ipv4[4];     /**< 相手の IPv4 アドレス。ネットワーク上の並び。 */
        uint32_t wire_size;       /**< UDP データグラムまたは TCP の porter フレームの長さ [byte]。 */
        uint32_t session_id;      /**< セッション識別子。ホスト バイト オーダー。 */
        uint32_t seq_num;         /**< パケット通番。ホスト バイト オーダー。 */
        uint32_t member_id;       /**< 送信者のメンバー ID。ホスト バイト オーダー。 */
        int64_t session_utc_sec;  /**< セッション開始時刻の秒部。 */
        int64_t session_utc_nsec; /**< セッション開始時刻のナノ秒部。 */
        uint64_t tx_counter;      /**< 送出通番の下位 64 ビット。 */
        uint32_t tx_counter_high; /**< 送出通番の上位 32 ビット。ホスト バイト オーダー。 */
        uint32_t pad;             /**< 明示的アラインメントです。0 を指定します。 */
        const void *body;         /**< 本文の先頭。本文を渡さない場合は NULL。 */
        size_t body_size;         /**< 元の本文の長さ [byte]。 */
    } potr_internal_trace_record;

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_TRACE_TRACE_RECORD_H */
