#ifndef PORTER_TEST_TRACE_FILE_H
#define PORTER_TEST_TRACE_FILE_H

#include <testfw.h>
#include <porter/trace/trace_format.h>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

/* 記録ファイルから読み取った、パケットの記録 1 件です。 */
struct porter_test_trace_packet
{
    int64_t utc_ns;          /* 観測時刻 (UTC)。1970 年からのナノ秒 */
    int64_t monotonic_ns;    /* 観測時刻 (単調時計) [ナノ秒] */
    int64_t session_tv_sec;  /* 送信者のセッション開始時刻の秒部 */
    int64_t session_tv_nsec; /* 送信者のセッション開始時刻のナノ秒部 */
    uint32_t session_id;     /* 送信者のセッション識別子 */
    uint32_t seq_num;        /* パケット通番 */
    uint32_t saved;          /* 保存した本文の長さ */
    uint32_t wire_size;      /* 通信時の長さ */
    uint16_t record_flags;   /* 記録の印 */
    uint16_t packet_flags;   /* パケット種別 */
    uint16_t peer_port;      /* 相手のポート */
    uint8_t direction;       /* 送受信の方向 */
    uint8_t result;          /* 結果 */

    /* 保存した本文 */
    std::vector<uint8_t> body;
};

/* リトル エンディアンで書かれた size バイト (8 以下) の値を読む。 */
inline uint64_t porter_test_read_le(const uint8_t *bytes, size_t size)
{
    uint64_t value = 0U;

    for (size_t i = size; i > 0U; i--)
    {
        value = (value << 8U) | bytes[i - 1U];
    }

    return value;
}

/* 8 バイトの秒部と 8 バイトのナノ秒部が続く時刻を読み、ナノ秒で返す。 */
inline int64_t porter_test_read_time_ns(const uint8_t *bytes)
{
    return static_cast<int64_t>(porter_test_read_le(bytes, 8U)) * INT64_C(1000000000) +
           static_cast<int64_t>(porter_test_read_le(bytes + 8, 8U));
}

/* サービス service_id の記録を、詳細度を全文として有効にする専用ファイルを書く。 */
inline void porter_test_write_trace_config(const std::string &path, int64_t service_id, const std::string &output_dir)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);

    out << "{ \"" << service_id << "\": { \"enabled\": true, \"output_dir\": \"" << output_dir
        << "\", \"verbosity\": \"full\" } }\n";
}

/* dir にある 1 個の記録ファイルを読み、パケットの記録を順に返す。形式が壊れている場合はテストを失敗させる。 */
inline std::vector<porter_test_trace_packet> porter_test_read_trace_packets(const std::string &dir)
{
    std::vector<porter_test_trace_packet> entries;
    std::vector<std::filesystem::path> files;

    for (const auto &item : std::filesystem::directory_iterator(dir))
    {
        files.push_back(item.path());
    }

    EXPECT_EQ(1U, files.size());

    if (files.size() != 1U)
    {
        return entries;
    }

    std::ifstream in(files[0].string(), std::ios::binary);
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    bool ok = data.size() >= POTR_TRACE_FORMAT_FILE_HEADER_SIZE && porter_test_read_le(data.data(), 4U) == 0x0A0D0D0AU;
    size_t position = POTR_TRACE_FORMAT_FILE_HEADER_SIZE;

    while (ok && position < data.size())
    {
        const uint8_t *block = data.data() + position;
        size_t block_size = 0U;

        if (data.size() - position >= 32U)
        {
            block_size = static_cast<size_t>(porter_test_read_le(block + 4, 4U));
        }

        if (block_size < 32U || block_size > data.size() - position || porter_test_read_le(block, 4U) != 6U ||
            porter_test_read_le(block + block_size - 4U, 4U) != block_size)
        {
            ok = false;
            break;
        }

        const uint8_t *header = block + POTR_TRACE_FORMAT_BLOCK_HEAD_SIZE;

        if (header[1] == POTR_TRACE_FORMAT_KIND_PACKET)
        {
            porter_test_trace_packet e = {};
            e.direction = header[4];
            e.result = header[7];
            e.record_flags = static_cast<uint16_t>(porter_test_read_le(header + 8, 2U));
            e.packet_flags = static_cast<uint16_t>(porter_test_read_le(header + 12, 2U));
            e.peer_port = static_cast<uint16_t>(porter_test_read_le(header + 14, 2U));
            e.wire_size = static_cast<uint32_t>(porter_test_read_le(header + 20, 4U));
            e.saved = static_cast<uint32_t>(porter_test_read_le(header + 28, 4U));
            e.utc_ns = porter_test_read_time_ns(header + 40);
            e.monotonic_ns = porter_test_read_time_ns(header + 56);
            e.session_tv_sec = static_cast<int64_t>(porter_test_read_le(header + 72, 8U));
            e.session_tv_nsec = static_cast<int64_t>(porter_test_read_le(header + 80, 8U));
            e.session_id = static_cast<uint32_t>(porter_test_read_le(header + 88, 4U));
            e.seq_num = static_cast<uint32_t>(porter_test_read_le(header + 92, 4U));

            const size_t body_offset =
                POTR_TRACE_FORMAT_BLOCK_HEAD_SIZE + static_cast<size_t>(porter_test_read_le(header + 2, 2U));
            if (body_offset > block_size || e.saved > block_size - body_offset)
            {
                ok = false;
                break;
            }

            e.body.assign(block + body_offset, block + body_offset + e.saved);
            entries.push_back(e);
        }

        position += block_size;
    }

    EXPECT_TRUE(ok);

    return entries;
}

#endif /* PORTER_TEST_TRACE_FILE_H */
