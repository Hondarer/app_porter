/**
 *******************************************************************************
 *  @file           traceFormatTest.cc
 *  @brief          通信記録を pcapng のブロックへ組み立てる処理の単体テストです。
 *******************************************************************************
 */

#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>

#include <mock_cplat.h>
#include <porter/trace/trace_format.h>

#include <cstdint>
#include <cstring>

using namespace testing;

namespace
{
uint16_t le16(const uint8_t *p)
{
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t le32(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t le64(const uint8_t *p)
{
    return static_cast<uint64_t>(le32(p)) | (static_cast<uint64_t>(le32(p + 4)) << 32);
}

class TraceFormatTest : public Test
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
};
} // namespace

// 記録ファイルの先頭が、pcapng の Section Header Block と、利用者定義のリンク種別の Interface Description Block であることを確認する。
// potr-req: id=POTR-TRACE-COMP-002; uuid=7b508806-2418-4b2d-8010-2f31135bf5f0
TEST_F(TraceFormatTest, FileHeader_IsSectionHeaderAndUserLinktypeInterface)
{
    // Arrange
    uint8_t out[POTR_TRACE_FORMAT_FILE_HEADER_SIZE]; // [状態] - 60 バイトの書き込み先を 0xEE で埋めて用意する。
    std::memset(out, 0xEE, sizeof(out));

    // Pre-Assert

    // Act
    // [手順] - potr_internal_trace_format_write_file_header() を呼び出す。
    potr_internal_trace_format_write_file_header(out);

    // Assert
    EXPECT_EQ(0x0A0D0D0AU,
              le32(out)); // [確認_正常系] - 先頭のブロック種別が Section Header Block (0x0A0D0D0A) であること。
    EXPECT_EQ(28U, le32(out + 4)); // [確認_正常系] - Section Header Block の長さが 28 であること。
    EXPECT_EQ(0x1A2B3C4DU,
              le32(out + 8));      // [確認_正常系] - バイト順の印が、リトル エンディアンの 0x1A2B3C4D であること。
    EXPECT_EQ(1U, le16(out + 12)); // [確認_正常系] - pcapng の版の上位が 1 であること。
    EXPECT_EQ(0U, le16(out + 14)); // [確認_正常系] - pcapng の版の下位が 0 であること。
    EXPECT_EQ(UINT64_MAX, le64(out + 16)); // [確認_正常系] - セクションの長さが、未指定を表す -1 であること。
    EXPECT_EQ(28U, le32(out + 24));        // [確認_正常系] - Section Header Block の末尾の長さが 28 であること。
    EXPECT_EQ(1U,
              le32(out + 28)); // [確認_正常系] - 2 個目のブロック種別が Interface Description Block (1) であること。
    EXPECT_EQ(32U, le32(out + 32));  // [確認_正常系] - Interface Description Block の長さが 32 であること。
    EXPECT_EQ(147U, le16(out + 36)); // [確認_正常系] - リンク種別が LINKTYPE_USER0 (147) であること。
    EXPECT_EQ(9U, le16(out + 44));   // [確認_正常系] - オプションの番号が if_tsresol (9) であること。
    EXPECT_EQ(1U, le16(out + 46));   // [確認_正常系] - if_tsresol の長さが 1 であること。
    EXPECT_EQ(9U, out[48]);          // [確認_正常系] - 時刻の分解能が 10 の -9 乗 (ナノ秒) であること。
    EXPECT_EQ(0U, le32(out + 52));   // [確認_正常系] - オプションの終端 (opt_endofopt) があること。
    EXPECT_EQ(32U, le32(out + 56));  // [確認_正常系] - Interface Description Block の末尾の長さが 32 であること。
}

// パケットの記録 1 件が 1 個の Enhanced Packet Block になり、版番号付きの記録ヘッダーに観測内容が入ることを確認する。
// potr-req: id=POTR-TRACE-COMP-002; uuid=7b508806-2418-4b2d-8010-2f31135bf5f0
TEST_F(TraceFormatTest, PacketPrefix_HasVersionedRecordHeader)
{
    // Arrange
    uint8_t out[POTR_TRACE_FORMAT_PACKET_PREFIX_SIZE];
    potr_internal_trace_record record;
    potr_internal_trace_format_packet_info info;
    std::memset(out, 0xEE, sizeof(out));
    std::memset(&record, 0, sizeof(record));
    std::memset(&info, 0, sizeof(info));
    // [状態] - 送信、経路 2、結果 1、再送の印、全項目が有効、メンバー ID 7、本文 100 バイトの観測内容を用意する。
    record.direction = POTR_TRACE_DIRECTION_SEND;
    record.path_index = 2U;
    record.result = POTR_TRACE_RESULT_SEND_FAILED;
    record.record_flags = POTR_TRACE_RECORD_FLAG_RETRANSMIT;
    record.valid_fields = 0x003FU;
    record.packet_flags = 0x1234U;
    record.peer_port = 5001U;
    record.peer_ipv4[0] = 192U;
    record.peer_ipv4[1] = 168U;
    record.peer_ipv4[2] = 1U;
    record.peer_ipv4[3] = 10U;
    record.wire_size = 1400U;
    record.session_id = 0xA1B2C3D4U;
    record.seq_num = 77U;
    record.session_utc_sec = 1700000000;
    record.session_utc_nsec = 123;
    record.tx_counter = 0x0102030405060708ULL;
    record.tx_counter_high = 0x1A2B3C4DU;
    record.member_id = 7U;
    record.body_size = 100U;
    // [状態] - サービス ID 1031、通信種別 3、UTC 2 秒 + 5 ナノ秒、単調時計 9 秒 + 7 ナノ秒、保存する本文 10 バイトを用意する。
    info.service_id = 1031;
    info.service_type = 3U;
    info.utc.tv_sec = 2;
    info.utc.tv_nsec = 5;
    info.monotonic.tv_sec = 9;
    info.monotonic.tv_nsec = 7;
    info.body_saved_size = 10U;

    // Pre-Assert

    // Act
    // [手順] - potr_internal_trace_format_write_packet_prefix() を呼び出す。
    potr_internal_trace_format_write_packet_prefix(out, &record, &info);
    // [手順] - potr_internal_trace_format_packet_block_size(10) を呼び出す。
    size_t block_size = potr_internal_trace_format_packet_block_size(10U);

    // Assert
    const uint8_t *header = out + POTR_TRACE_FORMAT_BLOCK_HEAD_SIZE;
    EXPECT_EQ(156U, block_size);    // [確認_正常系] - ブロックの長さが 28 + 112 + 10 + 詰め物 2 + 4 = 156 であること。
    EXPECT_EQ(6U, le32(out));       // [確認_正常系] - ブロック種別が Enhanced Packet Block (6) であること。
    EXPECT_EQ(156U, le32(out + 4)); // [確認_正常系] - ブロックの先頭の長さが 156 であること。
    EXPECT_EQ(0U, le32(out + 8));   // [確認_正常系] - インターフェイスの番号が 0 であること。
    // [確認_正常系] - 時刻が UTC のナノ秒 (2,000,000,005) で、上位と下位に分かれていること。
    EXPECT_EQ(2000000005ULL, (static_cast<uint64_t>(le32(out + 12)) << 32) | le32(out + 16));
    EXPECT_EQ(122U, le32(out + 20));           // [確認_正常系] - 取り込んだ長さが 112 + 10 = 122 であること。
    EXPECT_EQ(212U, le32(out + 24));           // [確認_正常系] - 元の長さが 112 + 100 = 212 であること。
    EXPECT_EQ(1U, header[0]);                  // [確認_正常系] - 記録ヘッダーの版が 1 であること。
    EXPECT_EQ(1U, header[1]);                  // [確認_正常系] - 記録の種類がパケット (1) であること。
    EXPECT_EQ(112U, le16(header + 2));         // [確認_正常系] - 記録ヘッダーの長さが 112 であること。
    EXPECT_EQ(1U, header[4]);                  // [確認_正常系] - 方向が送信 (1) であること。
    EXPECT_EQ(3U, header[5]);                  // [確認_正常系] - 通信種別が 3 であること。
    EXPECT_EQ(2U, header[6]);                  // [確認_正常系] - 経路の番号が 2 であること。
    EXPECT_EQ(1U, header[7]);                  // [確認_正常系] - 結果が 1 であること。
    EXPECT_EQ(0x0001U, le16(header + 8));      // [確認_正常系] - 記録の印が再送 (0x0001) であること。
    EXPECT_EQ(0x003FU, le16(header + 10));     // [確認_正常系] - 有効な項目が 0x003F であること。
    EXPECT_EQ(0x1234U, le16(header + 12));     // [確認_正常系] - パケット ヘッダーのフラグが 0x1234 であること。
    EXPECT_EQ(5001U, le16(header + 14));       // [確認_正常系] - 相手のポートが 5001 であること。
    EXPECT_EQ(192U, header[16]);               // [確認_正常系] - 相手のアドレスの 1 バイト目が 192 であること。
    EXPECT_EQ(10U, header[19]);                // [確認_正常系] - 相手のアドレスの 4 バイト目が 10 であること。
    EXPECT_EQ(1400U, le32(header + 20));       // [確認_正常系] - データグラムの長さが 1400 であること。
    EXPECT_EQ(100U, le32(header + 24));        // [確認_正常系] - 元の本文の長さが 100 であること。
    EXPECT_EQ(10U, le32(header + 28));         // [確認_正常系] - 保存した本文の長さが 10 であること。
    EXPECT_EQ(1031U, le64(header + 32));       // [確認_正常系] - サービス ID が 1031 であること。
    EXPECT_EQ(2U, le64(header + 40));          // [確認_正常系] - UTC の秒部が 2 であること。
    EXPECT_EQ(5U, le64(header + 48));          // [確認_正常系] - UTC のナノ秒部が 5 であること。
    EXPECT_EQ(9U, le64(header + 56));          // [確認_正常系] - 単調時計の秒部が 9 であること。
    EXPECT_EQ(7U, le64(header + 64));          // [確認_正常系] - 単調時計のナノ秒部が 7 であること。
    EXPECT_EQ(1700000000U, le64(header + 72)); // [確認_正常系] - セッション開始時刻の秒部が 1700000000 であること。
    EXPECT_EQ(123U, le64(header + 80));        // [確認_正常系] - セッション開始時刻のナノ秒部が 123 であること。
    EXPECT_EQ(0xA1B2C3D4U, le32(header + 88)); // [確認_正常系] - セッション識別子が 0xA1B2C3D4 であること。
    EXPECT_EQ(77U, le32(header + 92));         // [確認_正常系] - パケット通番が 77 であること。
    EXPECT_EQ(0x0102030405060708ULL, le64(header + 96)); // [確認_正常系] - 送出通番が 0x0102030405060708 であること。
    EXPECT_EQ(7U, le32(header + 104));                   // [確認_正常系] - 送信者のメンバー ID が 7 であること。
    EXPECT_EQ(0x1A2B3C4DU, le32(header + 108));          // [確認_正常系] - 送出通番の上位が 0x1A2B3C4D であること。
}

// パケットの記録の末尾が、4 バイト境界までの詰め物と、先頭と同じブロックの長さであることを確認する。
// potr-req: id=POTR-TRACE-COMP-002; uuid=7b508806-2418-4b2d-8010-2f31135bf5f0
TEST_F(TraceFormatTest, PacketSuffix_PadsToFourBytesAndRepeatsLength)
{
    // Arrange
    uint8_t out0[POTR_TRACE_FORMAT_PACKET_SUFFIX_MAX];
    uint8_t out1[POTR_TRACE_FORMAT_PACKET_SUFFIX_MAX];
    uint8_t out4[POTR_TRACE_FORMAT_PACKET_SUFFIX_MAX];
    std::memset(out0, 0xEE, sizeof(out0)); // [状態] - 書き込み先を 0xEE で埋めて用意する。
    std::memset(out1, 0xEE, sizeof(out1));
    std::memset(out4, 0xEE, sizeof(out4));

    // Pre-Assert

    // Act
    // [手順] - 保存した本文の長さ 0、1、4 で potr_internal_trace_format_write_packet_suffix() を呼び出す。
    size_t length0 = potr_internal_trace_format_write_packet_suffix(out0, 0U);
    size_t length1 = potr_internal_trace_format_write_packet_suffix(out1, 1U);
    size_t length4 = potr_internal_trace_format_write_packet_suffix(out4, 4U);

    // Assert
    EXPECT_EQ(4U, length0);          // [確認_正常系] - 本文 0 バイトでは、詰め物なしで 4 バイトであること。
    EXPECT_EQ(144U, le32(out0));     // [確認_正常系] - 本文 0 バイトの末尾の長さが 28 + 112 + 4 = 144 であること。
    EXPECT_EQ(7U, length1);          // [確認_正常系] - 本文 1 バイトでは、詰め物 3 バイトを含む 7 バイトであること。
    EXPECT_EQ(0U, out1[0]);          // [確認_正常系] - 詰め物の 1 バイト目が 0 であること。
    EXPECT_EQ(0U, out1[2]);          // [確認_正常系] - 詰め物の 3 バイト目が 0 であること。
    EXPECT_EQ(148U, le32(out1 + 3)); // [確認_正常系] - 本文 1 バイトの末尾の長さが 148 であること。
    EXPECT_EQ(4U, length4);          // [確認_正常系] - 本文 4 バイトでは、詰め物なしで 4 バイトであること。
    EXPECT_EQ(148U, le32(out4));     // [確認_正常系] - 本文 4 バイトの末尾の長さが 148 であること。
    // [確認_正常系] - potr_internal_trace_format_packet_block_size(1) が 148 であること。
    EXPECT_EQ(148U, potr_internal_trace_format_packet_block_size(1U));
}

// 集計の記録が、欠落した件数、捨てた件数、理由を持つ 1 個のブロックになることを確認する。
// potr-req: id=POTR-TRACE-FUNC-043; uuid=6a3d145b-f8bf-4e86-b0d3-b06b66c1c54e
// potr-req: id=POTR-TRACE-FUNC-072; uuid=fd0704c9-01ff-4d4e-96f4-cb5ec85457e0
TEST_F(TraceFormatTest, Summary_HasCountsAndReason)
{
    // Arrange
    uint8_t out[POTR_TRACE_FORMAT_SUMMARY_BLOCK_SIZE];
    potr_internal_trace_format_summary summary;
    std::memset(out, 0xEE, sizeof(out));
    std::memset(&summary, 0, sizeof(summary));
    // [状態] - サービス ID 1031、欠落 12 件、捨てた記録 34 件、理由が close の期限の集計を用意する。
    summary.service_id = 1031;
    summary.utc.tv_sec = 3;
    summary.utc.tv_nsec = 4;
    summary.monotonic.tv_sec = 5;
    summary.monotonic.tv_nsec = 6;
    summary.dropped_count = 12U;
    summary.discarded_count = 34U;
    summary.reason = POTR_TRACE_SUMMARY_REASON_CLOSE_DEADLINE;

    // Pre-Assert

    // Act
    // [手順] - potr_internal_trace_format_write_summary() を呼び出す。
    potr_internal_trace_format_write_summary(out, &summary);

    // Assert
    const uint8_t *header = out + POTR_TRACE_FORMAT_BLOCK_HEAD_SIZE;
    EXPECT_EQ(6U, le32(out));           // [確認_正常系] - ブロック種別が Enhanced Packet Block (6) であること。
    EXPECT_EQ(96U, le32(out + 4));      // [確認_正常系] - ブロックの先頭の長さが 96 であること。
    EXPECT_EQ(64U, le32(out + 20));     // [確認_正常系] - 取り込んだ長さが 64 であること。
    EXPECT_EQ(64U, le32(out + 24));     // [確認_正常系] - 元の長さが 64 であること。
    EXPECT_EQ(1U, header[0]);           // [確認_正常系] - 記録ヘッダーの版が 1 であること。
    EXPECT_EQ(2U, header[1]);           // [確認_正常系] - 記録の種類が集計 (2) であること。
    EXPECT_EQ(64U, le16(header + 2));   // [確認_正常系] - 記録ヘッダーの長さが 64 であること。
    EXPECT_EQ(6U, header[4]);           // [確認_正常系] - 理由が close の期限 (6) であること。
    EXPECT_EQ(1031U, le64(header + 8)); // [確認_正常系] - サービス ID が 1031 であること。
    EXPECT_EQ(3U, le64(header + 16));   // [確認_正常系] - UTC の秒部が 3 であること。
    EXPECT_EQ(6U, le64(header + 40));   // [確認_正常系] - 単調時計のナノ秒部が 6 であること。
    EXPECT_EQ(12U, le64(header + 48));  // [確認_正常系] - 欠落した件数が 12 であること。
    EXPECT_EQ(34U, le64(header + 56));  // [確認_正常系] - 捨てた件数が 34 であること。
    EXPECT_EQ(96U, le32(out + 92));     // [確認_正常系] - ブロックの末尾の長さが 96 であること。
}
