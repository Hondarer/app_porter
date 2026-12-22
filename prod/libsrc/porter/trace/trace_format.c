/**
 *******************************************************************************
 *  @file           trace_format.c
 *  @brief          通信記録を pcapng のブロックへ組み立てます。
 *
 *  pcapng のブロックの配置は次の仕様に従います。\n
 *  see: https://www.ietf.org/archive/id/draft-ietf-opsawg-pcapng-03.html
 *
 *******************************************************************************
 */

#include <assert.h>
#include <string.h>

#include <porter/trace/trace_format.h>

/** Section Header Block の種別。 */
#define PCAPNG_BLOCK_SECTION_HEADER ((uint32_t)0x0A0D0D0AU)

/** Interface Description Block の種別。 */
#define PCAPNG_BLOCK_INTERFACE_DESCRIPTION ((uint32_t)0x00000001U)

/** Enhanced Packet Block の種別。 */
#define PCAPNG_BLOCK_ENHANCED_PACKET ((uint32_t)0x00000006U)

/** セクションのバイト オーダーを示す値。 */
#define PCAPNG_BYTE_ORDER_MAGIC ((uint32_t)0x1A2B3C4DU)

/** Section Header Block の長さ [byte] (オプションなし)。 */
#define PCAPNG_SECTION_HEADER_SIZE ((uint32_t)28U)

/** Interface Description Block の長さ [byte] (if_tsresol と終端のオプションを含む)。 */
#define PCAPNG_INTERFACE_DESCRIPTION_SIZE ((uint32_t)32U)

/** オプション if_tsresol のコード。 */
#define PCAPNG_OPTION_IF_TSRESOL ((uint16_t)9U)

/** if_tsresol の値。時刻の単位を 10 の -9 乗秒 (ナノ秒) にします。 */
#define PCAPNG_TSRESOL_NANOSECONDS ((uint8_t)9U)

/** 1 秒のナノ秒数。 */
#define NANOSECONDS_PER_SECOND ((uint64_t)1000000000U)

static_assert(POTR_TRACE_FORMAT_FILE_HEADER_SIZE ==
                  (size_t)PCAPNG_SECTION_HEADER_SIZE + (size_t)PCAPNG_INTERFACE_DESCRIPTION_SIZE,
              "porter: trace file header size mismatch");

/**
 *  @brief          Enhanced Packet Block の、パケット データより前の部分を書きます。
 *  @param[out]     out              書き込み先。
 *  @param[in]      block_size       ブロック全体の長さ [byte]。
 *  @param[in]      utc              ブロックの時刻。
 *  @param[in]      captured_size    ブロックに格納するパケット データの長さ [byte]。
 *  @param[in]      original_size    切り詰める前のパケット データの長さ [byte]。
 */
static void write_block_head(uint8_t *out, size_t block_size, const cplat_utc_time *utc, size_t captured_size,
                             size_t original_size);

static size_t padded_length(size_t size);
static void put_u16(uint8_t *out, uint16_t value);
static void put_u32(uint8_t *out, uint32_t value);
static void put_u64(uint8_t *out, uint64_t value);

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_format_write_file_header(uint8_t *out)
{
    uint8_t *idb = out + PCAPNG_SECTION_HEADER_SIZE;

    memset(out, 0, POTR_TRACE_FORMAT_FILE_HEADER_SIZE);

    put_u32(out, PCAPNG_BLOCK_SECTION_HEADER);
    put_u32(out + 4, PCAPNG_SECTION_HEADER_SIZE);
    put_u32(out + 8, PCAPNG_BYTE_ORDER_MAGIC);
    put_u16(out + 12, 1U); /* 形式の版 (major) */
    put_u16(out + 14, 0U); /* 形式の版 (minor) */

    /* 異常終了でも読み出せるよう、セクションの長さは「不明」(-1) にして、後から書き直さない。 */
    put_u64(out + 16, UINT64_MAX);
    put_u32(out + 24, PCAPNG_SECTION_HEADER_SIZE);

    put_u32(idb, PCAPNG_BLOCK_INTERFACE_DESCRIPTION);
    put_u32(idb + 4, PCAPNG_INTERFACE_DESCRIPTION_SIZE);
    put_u16(idb + 8, POTR_TRACE_FORMAT_LINKTYPE);

    /* idb + 10 は予約 (0)、idb + 12 の snaplen は 0 (上限なし) のままにする。 */
    put_u16(idb + 16, PCAPNG_OPTION_IF_TSRESOL);
    put_u16(idb + 18, 1U); /* オプションの値の長さ */
    idb[20] = PCAPNG_TSRESOL_NANOSECONDS;

    /* idb + 21 から 3 バイトは詰め物、idb + 24 から 4 バイトはオプションの終端 (0) である。 */
    put_u32(idb + 28, PCAPNG_INTERFACE_DESCRIPTION_SIZE);
}

/* Doxygen コメントは、宣言に記載 */

size_t potr_internal_trace_format_packet_block_size(size_t body_saved_size)
{
    return POTR_TRACE_FORMAT_BLOCK_HEAD_SIZE + padded_length(POTR_TRACE_FORMAT_PACKET_HEADER_SIZE + body_saved_size) +
           POTR_TRACE_FORMAT_BLOCK_TAIL_SIZE;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_format_write_packet_prefix(uint8_t *out, const potr_internal_trace_record *record,
                                                    const potr_internal_trace_format_packet_info *info)
{
    uint8_t *header = out + POTR_TRACE_FORMAT_BLOCK_HEAD_SIZE;
    uint32_t original_size;

    /* 元の本文の長さは、パケットの最大長 (64 KiB 未満) に収まる。収まらない値は上限に丸めて記録する。 */
    if (record->body_size > (size_t)UINT32_MAX)
    {
        original_size = UINT32_MAX;
    }
    else
    {
        original_size = (uint32_t)record->body_size;
    }

    write_block_head(out, potr_internal_trace_format_packet_block_size(info->body_saved_size), &info->utc,
                     POTR_TRACE_FORMAT_PACKET_HEADER_SIZE + info->body_saved_size,
                     POTR_TRACE_FORMAT_PACKET_HEADER_SIZE + (size_t)original_size);

    header[0] = POTR_TRACE_FORMAT_VERSION;
    header[1] = (uint8_t)POTR_TRACE_FORMAT_KIND_PACKET;
    put_u16(header + 2, (uint16_t)POTR_TRACE_FORMAT_PACKET_HEADER_SIZE);
    header[4] = record->direction;
    header[5] = info->service_type;
    header[6] = record->path_index;
    header[7] = record->result;
    put_u16(header + 8, record->record_flags);
    put_u16(header + 10, record->valid_fields);
    put_u16(header + 12, record->packet_flags);
    put_u16(header + 14, record->peer_port);
    memcpy(header + 16, record->peer_ipv4, sizeof(record->peer_ipv4));
    put_u32(header + 20, record->wire_size);
    put_u32(header + 24, original_size);
    put_u32(header + 28, info->body_saved_size);
    put_u64(header + 32, (uint64_t)info->service_id);
    put_u64(header + 40, (uint64_t)info->utc.tv_sec);
    put_u64(header + 48, (uint64_t)info->utc.tv_nsec);
    put_u64(header + 56, (uint64_t)info->monotonic.tv_sec);
    put_u64(header + 64, (uint64_t)info->monotonic.tv_nsec);
    put_u64(header + 72, (uint64_t)record->session_utc_sec);
    put_u64(header + 80, (uint64_t)record->session_utc_nsec);
    put_u32(header + 88, record->session_id);
    put_u32(header + 92, record->seq_num);
    put_u64(header + 96, record->tx_counter);
    put_u32(header + 104, record->member_id);
    put_u32(header + 108, record->tx_counter_high);
}

/* Doxygen コメントは、宣言に記載 */

size_t potr_internal_trace_format_write_packet_suffix(uint8_t *out, size_t body_saved_size)
{
    size_t data_length = POTR_TRACE_FORMAT_PACKET_HEADER_SIZE + body_saved_size;
    size_t padding = padded_length(data_length) - data_length;

    memset(out, 0, padding);
    put_u32(out + padding, (uint32_t)potr_internal_trace_format_packet_block_size(body_saved_size));

    return padding + POTR_TRACE_FORMAT_BLOCK_TAIL_SIZE;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_trace_format_write_summary(uint8_t *out, const potr_internal_trace_format_summary *summary)
{
    uint8_t *header = out + POTR_TRACE_FORMAT_BLOCK_HEAD_SIZE;

    write_block_head(out, POTR_TRACE_FORMAT_SUMMARY_BLOCK_SIZE, &summary->utc, POTR_TRACE_FORMAT_SUMMARY_HEADER_SIZE,
                     POTR_TRACE_FORMAT_SUMMARY_HEADER_SIZE);

    memset(header, 0, POTR_TRACE_FORMAT_SUMMARY_HEADER_SIZE);
    header[0] = POTR_TRACE_FORMAT_VERSION;
    header[1] = (uint8_t)POTR_TRACE_FORMAT_KIND_SUMMARY;
    put_u16(header + 2, (uint16_t)POTR_TRACE_FORMAT_SUMMARY_HEADER_SIZE);
    header[4] = summary->reason;
    put_u64(header + 8, (uint64_t)summary->service_id);
    put_u64(header + 16, (uint64_t)summary->utc.tv_sec);
    put_u64(header + 24, (uint64_t)summary->utc.tv_nsec);
    put_u64(header + 32, (uint64_t)summary->monotonic.tv_sec);
    put_u64(header + 40, (uint64_t)summary->monotonic.tv_nsec);
    put_u64(header + 48, summary->dropped_count);
    put_u64(header + 56, summary->discarded_count);

    put_u32(header + POTR_TRACE_FORMAT_SUMMARY_HEADER_SIZE, (uint32_t)POTR_TRACE_FORMAT_SUMMARY_BLOCK_SIZE);
}

/* Doxygen コメントは、宣言に記載 */

static void write_block_head(uint8_t *out, size_t block_size, const cplat_utc_time *utc, size_t captured_size,
                             size_t original_size)
{
    uint64_t timestamp = 0U;

    /* 1970 年より前の時刻は pcapng の時刻 (符号なし) で表せないため、0 にする。 */
    if (utc->tv_sec >= 0 && utc->tv_nsec >= 0)
    {
        timestamp = (uint64_t)utc->tv_sec * NANOSECONDS_PER_SECOND + (uint64_t)utc->tv_nsec;
    }

    put_u32(out, PCAPNG_BLOCK_ENHANCED_PACKET);
    put_u32(out + 4, (uint32_t)block_size);
    put_u32(out + 8, 0U); /* インターフェースの番号 */
    put_u32(out + 12, (uint32_t)(timestamp >> 32));
    put_u32(out + 16, (uint32_t)(timestamp & (uint64_t)UINT32_MAX));
    put_u32(out + 20, (uint32_t)captured_size);
    put_u32(out + 24, (uint32_t)original_size);
}

/* 4 バイト境界へ切り上げた長さを返す。 */
static size_t padded_length(size_t size)
{
    return (size + 3U) & ~(size_t)3U;
}

static void put_u16(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)(value & 0xFFU);
    out[1] = (uint8_t)((value >> 8) & 0xFFU);
}

static void put_u32(uint8_t *out, uint32_t value)
{
    put_u16(out, (uint16_t)(value & 0xFFFFU));
    put_u16(out + 2, (uint16_t)((value >> 16) & 0xFFFFU));
}

static void put_u64(uint8_t *out, uint64_t value)
{
    put_u32(out, (uint32_t)(value & (uint64_t)UINT32_MAX));
    put_u32(out + 4, (uint32_t)(value >> 32));
}
