/**
 *******************************************************************************
 *  @file           trace_format.h
 *  @brief          通信記録を pcapng のブロックへ組み立てる処理を提供します。
 *
 *  記録ファイルは、Section Header Block、Interface Description Block (`LINKTYPE_USER0`) に続けて、
 *  記録 1 件を 1 個の Enhanced Packet Block として並べます。\n
 *  Enhanced Packet Block のパケット データは、版番号付きの記録ヘッダーと観測データ (保存した本文) です。\n
 *  多バイトの項目は、pcapng のブロックと記録ヘッダーのどちらもリトル エンディアンで書きます。
 *
 *  Table: 記録ヘッダーの共通部 (先頭 4 バイト)
 *
 *  | 位置 | 長さ | 項目 |
 *  | ---: | ---: | --- |
 *  | 0 | 1 | 記録ヘッダーの版 (@ref POTR_TRACE_FORMAT_VERSION)。通信プロトコルの版とは別に管理します。 |
 *  | 1 | 1 | 記録の種類 (@ref potr_internal_trace_format_kind)。 |
 *  | 2 | 2 | 記録ヘッダーの長さ [byte]。観測データは、この長さの直後から始まります。 |
 *
 *  Table: パケットの記録の記録ヘッダー (版 1、112 バイト)
 *
 *  | 位置 | 長さ | 項目 |
 *  | ---: | ---: | --- |
 *  | 4 | 1 | 送受信の方向 |
 *  | 5 | 1 | 通信種別 |
 *  | 6 | 1 | 経路の番号 |
 *  | 7 | 1 | 結果 |
 *  | 8 | 2 | 記録の印 |
 *  | 10 | 2 | 有効な項目 |
 *  | 12 | 2 | パケット ヘッダーのフラグ (パケット種別) |
 *  | 14 | 2 | 相手のポート |
 *  | 16 | 4 | 相手の IPv4 アドレス (ネットワーク上の並び) |
 *  | 20 | 4 | データグラムまたはフレームの長さ |
 *  | 24 | 4 | 元の本文の長さ |
 *  | 28 | 4 | 保存した本文の長さ |
 *  | 32 | 8 | サービス ID |
 *  | 40 | 8 | 観測時刻 (UTC) の秒部 |
 *  | 48 | 8 | 観測時刻 (UTC) のナノ秒部 |
 *  | 56 | 8 | 観測時刻 (単調時計) の秒部 |
 *  | 64 | 8 | 観測時刻 (単調時計) のナノ秒部 |
 *  | 72 | 8 | セッション開始時刻の秒部 |
 *  | 80 | 8 | セッション開始時刻のナノ秒部 |
 *  | 88 | 4 | セッション識別子 |
 *  | 92 | 4 | パケット通番 |
 *  | 96 | 8 | 送出通番の下位 64 ビット |
 *  | 104 | 4 | 送信者のメンバー ID |
 *  | 108 | 4 | 送出通番の上位 32 ビット |
 *
 *  項目を加えるときは末尾に置き、版を変えずに記録ヘッダーの長さを増やします。\n
 *  読み取り側は、記録ヘッダーの長さを確かめ、長さに含まれない項目がない記録 (104 バイトの記録など) も読めるようにします。
 *
 *  Table: 集計の記録の記録ヘッダー (版 1、64 バイト)
 *
 *  | 位置 | 長さ | 項目 |
 *  | ---: | ---: | --- |
 *  | 4 | 1 | 集計を残した理由 (@ref potr_internal_trace_format_summary_reason) |
 *  | 5 | 3 | 予約 (0) |
 *  | 8 | 8 | サービス ID |
 *  | 16 | 8 | 集計の時刻 (UTC) の秒部 |
 *  | 24 | 8 | 集計の時刻 (UTC) のナノ秒部 |
 *  | 32 | 8 | 集計の時刻 (単調時計) の秒部 |
 *  | 40 | 8 | 集計の時刻 (単調時計) のナノ秒部 |
 *  | 48 | 8 | 欠落した記録の件数 (空きに収まらなかった記録と、受付を止めた後の記録) |
 *  | 56 | 8 | 捨てた記録の件数 (受付済みで、書き出さずに捨てた記録) |
 *
 *******************************************************************************
 */

#ifndef POTR_TRACE_TRACE_FORMAT_H
#define POTR_TRACE_TRACE_FORMAT_H

#include <stddef.h>
#include <stdint.h>

#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/utc_time.h>

#include <porter/trace/trace_record.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

/** 記録ヘッダーの版。 */
#define POTR_TRACE_FORMAT_VERSION ((uint8_t)1U)

/** pcapng のリンク種別 (`LINKTYPE_USER0`)。 */
#define POTR_TRACE_FORMAT_LINKTYPE ((uint16_t)147U)

/** 記録ファイルの先頭に書く Section Header Block と Interface Description Block の合計の長さ [byte]。 */
#define POTR_TRACE_FORMAT_FILE_HEADER_SIZE ((size_t)60U)

/** Enhanced Packet Block の、パケット データより前の長さ [byte]。 */
#define POTR_TRACE_FORMAT_BLOCK_HEAD_SIZE ((size_t)28U)

/** Enhanced Packet Block の、パケット データより後の長さ [byte] (ブロックの長さの再掲)。 */
#define POTR_TRACE_FORMAT_BLOCK_TAIL_SIZE ((size_t)4U)

/** パケットの記録の記録ヘッダーの長さ [byte]。 */
#define POTR_TRACE_FORMAT_PACKET_HEADER_SIZE ((size_t)112U)

/** 集計の記録の記録ヘッダーの長さ [byte]。 */
#define POTR_TRACE_FORMAT_SUMMARY_HEADER_SIZE ((size_t)64U)

/** パケットの記録の、本文より前の長さ [byte] (ブロックの先頭と記録ヘッダー)。 */
#define POTR_TRACE_FORMAT_PACKET_PREFIX_SIZE (POTR_TRACE_FORMAT_BLOCK_HEAD_SIZE + POTR_TRACE_FORMAT_PACKET_HEADER_SIZE)

/** パケットの記録の、本文より後の長さの最大 [byte] (4 バイト境界への詰め物とブロックの長さの再掲)。 */
#define POTR_TRACE_FORMAT_PACKET_SUFFIX_MAX ((size_t)3U + POTR_TRACE_FORMAT_BLOCK_TAIL_SIZE)

/** 集計の記録 1 件のブロックの長さ [byte]。 */
#define POTR_TRACE_FORMAT_SUMMARY_BLOCK_SIZE \
    (POTR_TRACE_FORMAT_BLOCK_HEAD_SIZE + POTR_TRACE_FORMAT_SUMMARY_HEADER_SIZE + POTR_TRACE_FORMAT_BLOCK_TAIL_SIZE)

    /** 記録の種類。 */
    typedef enum potr_internal_trace_format_kind
    {
        POTR_TRACE_FORMAT_KIND_PACKET = 1, /**< パケットの記録。 */
        POTR_TRACE_FORMAT_KIND_SUMMARY = 2 /**< 集計の記録。 */
    } potr_internal_trace_format_kind;

    /** 集計を残した理由。 */
    typedef enum potr_internal_trace_format_summary_reason
    {
        POTR_TRACE_SUMMARY_REASON_DROPPED = 1,        /**< 記録の途中で欠落があった。 */
        POTR_TRACE_SUMMARY_REASON_DISABLED = 2,       /**< 記録を無効にした、または設定の猶予切れで止めた。 */
        POTR_TRACE_SUMMARY_REASON_STALLED = 3,        /**< 書き出しの停滞で記録を止めた (その後に閉じた場合を含む)。 */
        POTR_TRACE_SUMMARY_REASON_OUTPUT_FAILURE = 4, /**< 出力障害で記録を止めた。 */
        POTR_TRACE_SUMMARY_REASON_CLOSED = 5,         /**< サービスを閉じ、受付済みの記録を書き終えた。 */
        POTR_TRACE_SUMMARY_REASON_CLOSE_DEADLINE = 6, /**< サービスを閉じる操作の期限で打ち切った。 */
        POTR_TRACE_SUMMARY_REASON_LOW_DISK_SPACE = 7  /**< 空き容量の不足で記録を止めた (その後に閉じた場合を含む)。 */
    } potr_internal_trace_format_summary_reason;

    /** パケットの記録を組み立てるときに、記録点の観測内容へ加える項目です。 */
    typedef struct potr_internal_trace_format_packet_info
    {
        int64_t service_id;             /**< サービス ID。 */
        cplat_utc_time utc;             /**< 観測時刻 (UTC)。 */
        cplat_monotonic_time monotonic; /**< 観測時刻 (単調時計)。 */
        uint32_t body_saved_size;       /**< 保存する本文の長さ [byte]。 */
        uint8_t service_type;           /**< 通信種別 (potr_type の値)。 */
        uint8_t pad[3];                 /**< 明示的アラインメントです。0 を指定します。 */
    } potr_internal_trace_format_packet_info;

    /** 集計の記録の内容です。 */
    typedef struct potr_internal_trace_format_summary
    {
        int64_t service_id;             /**< サービス ID。 */
        cplat_utc_time utc;             /**< 集計の時刻 (UTC)。 */
        cplat_monotonic_time monotonic; /**< 集計の時刻 (単調時計)。 */
        uint64_t dropped_count;         /**< 欠落した記録の件数。 */
        uint64_t discarded_count;       /**< 捨てた記録の件数。 */
        uint8_t reason;                 /**< 集計を残した理由 (@ref potr_internal_trace_format_summary_reason)。 */
        uint8_t pad[7];                 /**< 明示的アラインメントです。0 を指定します。 */
    } potr_internal_trace_format_summary;

    /**
     *  @brief          記録ファイルの先頭に書くブロックを組み立てます。
     *  @param[out]     out  書き込み先。@ref POTR_TRACE_FORMAT_FILE_HEADER_SIZE バイト以上の領域。NULL は不可です。
     *
     *  時刻の分解能をナノ秒とする Interface Description Block を 1 個だけ置きます。
     */
    extern void potr_internal_trace_format_write_file_header(uint8_t *out);

    /**
     *  @brief          パケットの記録 1 件のブロックの長さを返します。
     *  @param[in]      body_saved_size   保存する本文の長さ [byte]。
     *  @return         ブロックの長さ [byte]。4 の倍数です。
     */
    extern size_t potr_internal_trace_format_packet_block_size(size_t body_saved_size);

    /**
     *  @brief          パケットの記録の、本文より前の部分を組み立てます。
     *  @param[out]     out     書き込み先。@ref POTR_TRACE_FORMAT_PACKET_PREFIX_SIZE バイト以上の領域。NULL は不可です。
     *  @param[in]      record  記録点の観測内容。NULL は不可です。
     *  @param[in]      info    観測内容へ加える項目。NULL は不可です。
     */
    extern void potr_internal_trace_format_write_packet_prefix(uint8_t *out, const potr_internal_trace_record *record,
                                                               const potr_internal_trace_format_packet_info *info);

    /**
     *  @brief          パケットの記録の、本文より後の部分を組み立てます。
     *  @param[out]     out               書き込み先。@ref POTR_TRACE_FORMAT_PACKET_SUFFIX_MAX バイト以上の領域。NULL は不可です。
     *  @param[in]      body_saved_size   保存する本文の長さ [byte]。
     *  @return         書き込んだ長さ [byte] (4 バイト境界への詰め物と、ブロックの長さの再掲)。
     */
    extern size_t potr_internal_trace_format_write_packet_suffix(uint8_t *out, size_t body_saved_size);

    /**
     *  @brief          集計の記録 1 件のブロックを組み立てます。
     *  @param[out]     out      書き込み先。@ref POTR_TRACE_FORMAT_SUMMARY_BLOCK_SIZE バイト以上の領域。NULL は不可です。
     *  @param[in]      summary  集計の内容。NULL は不可です。
     */
    extern void potr_internal_trace_format_write_summary(uint8_t *out,
                                                         const potr_internal_trace_format_summary *summary);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_TRACE_TRACE_FORMAT_H */
