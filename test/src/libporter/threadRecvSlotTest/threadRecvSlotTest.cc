/**
 *******************************************************************************
 *  @file           threadRecvSlotTest.cc
 *  @brief          受信スロットの展開先境界 (max_message_size) とコールバック抑止を検証します。
 *
 *******************************************************************************
 */
#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <cplat/compress/compress.h>
#include <cplat/sync/atomic.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include "thread_recv_slot.h"
#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

using namespace testing;

namespace
{

void dummy_callback(const int64_t service_id, const potr_peer_id peer_id, const potr_event event, const void *data,
                    const size_t size)
{
    (void)service_id;
    (void)peer_id;
    (void)event;
    (void)data;
    (void)size;
}

} // namespace

// max_message_size ちょうどの圧縮メッセージが展開され DATA コールバックへ渡ることの確認
TEST(threadRecvSlotTest, compressed_message_at_max_message_size_delivers_data)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    constexpr size_t kMaxMessageSize = 256;
    std::vector<uint8_t> plain(kMaxMessageSize, 0x41);
    std::vector<uint8_t> compressed(CPLAT_COMPRESS_HEADER_SIZE + kMaxMessageSize + 64U);
    size_t compressed_len = compressed.size();
    // [状態確認] - max_message_size ちょうどのテスト入力を圧縮できること。
    ASSERT_EQ(CPLAT_OK, cplat_compress(compressed.data(), &compressed_len, plain.data(), plain.size()));

    potr_context ctx = {};
    std::vector<uint8_t> recv_compress_buf(kMaxMessageSize);
    std::vector<uint8_t> frag_buf(kMaxMessageSize);
    ctx.service.service_id = 1;
    ctx.global.max_message_size = kMaxMessageSize;
    ctx.compress_buf_size = kMaxMessageSize;
    ctx.recv_compress_buf = recv_compress_buf.data();
    ctx.frag_buf = frag_buf.data();
    ctx.callback = dummy_callback;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);

    thread_recv_slot slot = {};
    thread_recv_slot_init_ctx(&slot, &ctx);

    potr_packet elem = {};
    elem.flags = POTR_FLAG_COMPRESSED;
    elem.payload = compressed.data();
    elem.payload_size = static_cast<uint16_t>(compressed_len);

    std::vector<uint8_t> actual_delivered;
    // [状態] - 展開先サイズを max_message_size と一致させた受信スロットと境界ちょうど入力を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_callback_emit() が 1 回呼ばれること。
    // [Pre-Assert手順] - 渡された展開データを actual_delivered へ保存する。
    EXPECT_CALL(mock_porter, potr_internal_callback_emit(&ctx, POTR_PEER_NA, POTR_EVENT_DATA, _, kMaxMessageSize))
        .Times(1)
        .WillOnce(
            [&](potr_context *, potr_peer_id, potr_event, const void *data, size_t size)
            {
                const auto *bytes = static_cast<const uint8_t *>(data);
                actual_delivered.assign(bytes, bytes + size);
            });

    // Act
    thread_recv_slot_deliver_payload_elem(&slot, &elem);
    // [手順] - max_message_size ちょうどの圧縮エレメントを受信スロットへ渡す。

    // Assert
    EXPECT_EQ(plain, actual_delivered); // [確認_正常系] - 展開結果が元データと一致すること。
    // [確認_正常系] - 単一圧縮パケットの展開後の大きさが slot.packet_expanded_size に記録されること。
    EXPECT_EQ(kMaxMessageSize, slot.packet_expanded_size);
}

// max_message_size を 1 バイト超過する圧縮メッセージは展開失敗し DATA コールバックを呼ばないことの確認
TEST(threadRecvSlotTest, compressed_message_one_over_max_message_size_skips_data_callback)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    constexpr size_t kMaxMessageSize = 256;
    std::vector<uint8_t> over_plain(kMaxMessageSize + 1U, 0x42);
    std::vector<uint8_t> compressed(CPLAT_COMPRESS_HEADER_SIZE + over_plain.size() + 64U);
    size_t compressed_len = compressed.size();
    // [状態確認] - max_message_size + 1 のテスト入力を圧縮できること。
    ASSERT_EQ(CPLAT_OK, cplat_compress(compressed.data(), &compressed_len, over_plain.data(), over_plain.size()));

    potr_context ctx = {};
    std::vector<uint8_t> recv_compress_buf(kMaxMessageSize);
    std::vector<uint8_t> frag_buf(kMaxMessageSize);
    ctx.service.service_id = 1;
    ctx.global.max_message_size = kMaxMessageSize;
    ctx.compress_buf_size = kMaxMessageSize;
    ctx.recv_compress_buf = recv_compress_buf.data();
    ctx.frag_buf = frag_buf.data();
    ctx.callback = dummy_callback;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);

    thread_recv_slot slot = {};
    thread_recv_slot_init_ctx(&slot, &ctx);

    potr_packet elem = {};
    elem.flags = POTR_FLAG_COMPRESSED;
    elem.payload = compressed.data();
    elem.payload_size = static_cast<uint16_t>(compressed_len);
    // [状態] - 展開先サイズを max_message_size に保ったまま 1 バイト超過の圧縮入力を用意する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 上限超過時は DATA コールバックを呼ばないこと。
    EXPECT_CALL(mock_porter, potr_internal_callback_emit(_, _, POTR_EVENT_DATA, _, _)).Times(0);

    // Act
    thread_recv_slot_deliver_payload_elem(&slot, &elem);
    // [手順] - max_message_size + 1 の圧縮エレメントを受信スロットへ渡す。

    // Assert
    // [確認_異常系] - Pre-Assert の Times(0) を満たし DATA コールバックを呼ばないこと。
}

// 分割受信後に結合した圧縮メッセージが max_message_size ちょうどなら展開成功することの確認
TEST(threadRecvSlotTest, fragmented_compressed_message_at_max_message_size_delivers_data)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    constexpr size_t kMaxMessageSize = 256;
    std::vector<uint8_t> plain(kMaxMessageSize, 0x43);
    std::vector<uint8_t> compressed(CPLAT_COMPRESS_HEADER_SIZE + kMaxMessageSize + 64U);
    size_t compressed_len = compressed.size();
    // [状態確認] - max_message_size ちょうどの入力を cplat_compress() で圧縮できること。
    ASSERT_EQ(CPLAT_OK, cplat_compress(compressed.data(), &compressed_len, plain.data(), plain.size()));
    ASSERT_GE(compressed_len, 2U); // [状態確認] - 圧縮結果が 2 フラグメントへ分割できる長さ (2 バイト以上) であること。

    potr_context ctx = {};
    std::vector<uint8_t> recv_compress_buf(kMaxMessageSize);
    std::vector<uint8_t> frag_buf(kMaxMessageSize);
    ctx.service.service_id = 1;
    ctx.global.max_message_size = kMaxMessageSize;
    ctx.compress_buf_size = kMaxMessageSize;
    ctx.recv_compress_buf = recv_compress_buf.data();
    ctx.frag_buf = frag_buf.data();
    ctx.callback = dummy_callback;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);

    thread_recv_slot slot = {};
    thread_recv_slot_init_ctx(&slot, &ctx);

    size_t split = compressed_len / 2U;
    potr_packet frag1 = {};
    frag1.flags = POTR_FLAG_COMPRESSED | POTR_FLAG_MORE_FRAG;
    frag1.payload = compressed.data();
    frag1.payload_size = static_cast<uint16_t>(split);

    potr_packet frag2 = {};
    frag2.flags = POTR_FLAG_CONTINUATION;
    frag2.payload = compressed.data() + split;
    frag2.payload_size = static_cast<uint16_t>(compressed_len - split);

    std::vector<uint8_t> actual_delivered;
    // [状態] - 境界ちょうどの圧縮データを 2 フラグメントへ分割した受信入力を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_callback_emit() が 1 回呼ばれること。
    // [Pre-Assert手順] - 結合展開後のデータを actual_delivered へ保存する。
    EXPECT_CALL(mock_porter, potr_internal_callback_emit(&ctx, POTR_PEER_NA, POTR_EVENT_DATA, _, kMaxMessageSize))
        .Times(1)
        .WillOnce(
            [&](potr_context *, potr_peer_id, potr_event, const void *data, size_t size)
            {
                const auto *bytes = static_cast<const uint8_t *>(data);
                actual_delivered.assign(bytes, bytes + size);
            });

    // Act
    thread_recv_slot_deliver_payload_elem(&slot, &frag1); // [手順] - 1 個目のパケットとして、最初の断片を渡す。
    slot.packet_expanded_size = 0U;
    slot.packet_has_fragment = 0;
    thread_recv_slot_deliver_payload_elem(&slot, &frag2); // [手順] - 2 個目のパケットとして、最後の断片を渡す。

    // Assert
    EXPECT_EQ(plain, actual_delivered); // [確認_正常系] - 展開結果が元データと一致すること。
    // [確認_正常系] - 2 フラグメント圧縮メッセージの 1 パケットあたりの展開後の大きさが記録されること。
    EXPECT_EQ((kMaxMessageSize + 1U) / 2U, slot.packet_expanded_size);
}

// 1 つのパケットに同じメッセージの断片が 2 個ある場合に、1 パケットあたりの展開後の大きさを、パケットの数で求めることの確認
TEST(threadRecvSlotTest, fragments_in_same_packet_are_counted_as_one_packet)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    constexpr size_t kMaxMessageSize = 256;
    const std::vector<uint8_t> plain(kMaxMessageSize, 0x5AU);
    std::vector<uint8_t> compressed(kMaxMessageSize + 64U);
    size_t compressed_len = compressed.size();
    // [状態確認] - cplat_compress() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_compress(compressed.data(), &compressed_len, plain.data(), plain.size()));
    ASSERT_GE(compressed_len, 3U); // [状態確認] - 3 個の断片に分けられる長さであること。
    potr_context ctx = {};
    std::vector<uint8_t> recv_compress_buf(kMaxMessageSize);
    std::vector<uint8_t> frag_buf(kMaxMessageSize);
    ctx.service.service_id = 1;
    ctx.global.max_message_size = kMaxMessageSize;
    ctx.compress_buf_size = kMaxMessageSize;
    ctx.recv_compress_buf = recv_compress_buf.data();
    ctx.frag_buf = frag_buf.data();
    ctx.callback = dummy_callback;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    thread_recv_slot slot = {};
    thread_recv_slot_init_ctx(&slot, &ctx);
    potr_packet first = {};
    first.flags = POTR_FLAG_COMPRESSED | POTR_FLAG_MORE_FRAG;
    first.payload = compressed.data();
    first.payload_size = 1U;
    potr_packet middle = first;
    middle.flags = POTR_FLAG_COMPRESSED | POTR_FLAG_MORE_FRAG | POTR_FLAG_CONTINUATION;
    middle.payload = compressed.data() + 1U;
    potr_packet last = middle;
    last.flags = POTR_FLAG_COMPRESSED | POTR_FLAG_CONTINUATION;
    last.payload = compressed.data() + 2U;
    last.payload_size = static_cast<uint16_t>(compressed_len - 2U);
    // [状態] - 圧縮したメッセージを 3 個に分けた断片を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_callback_emit() が、展開後の長さを指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_callback_emit(&ctx, POTR_PEER_NA, POTR_EVENT_DATA, _, kMaxMessageSize))
        .Times(1);

    // Act
    thread_recv_slot_deliver_payload_elem(&slot, &first);
    thread_recv_slot_deliver_payload_elem(&slot, &middle); // [手順] - 1 個目のパケットとして、2 個の断片を渡す。
    slot.packet_expanded_size = 0U;
    slot.packet_has_fragment = 0;
    thread_recv_slot_deliver_payload_elem(&slot, &last); // [手順] - 2 個目のパケットとして、最後の断片を渡す。

    // Assert
    // [確認_正常系] - 1 パケットあたりの大きさが、展開後の大きさを断片の数の 3 ではなく、パケットの数の 2 で割った値であること。
    EXPECT_EQ((kMaxMessageSize + 1U) / 2U, slot.packet_expanded_size);
}

// 分割受信後に結合した圧縮メッセージが max_message_size + 1 のときは DATA コールバックを呼ばないことの確認
TEST(threadRecvSlotTest, fragmented_compressed_message_one_over_max_message_size_skips_data_callback)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    constexpr size_t kMaxMessageSize = 256;
    std::vector<uint8_t> over_plain(kMaxMessageSize + 1U, 0x44);
    std::vector<uint8_t> compressed(CPLAT_COMPRESS_HEADER_SIZE + over_plain.size() + 64U);
    size_t compressed_len = compressed.size();
    // [状態確認] - max_message_size + 1 の入力を cplat_compress() で圧縮できること。
    ASSERT_EQ(CPLAT_OK, cplat_compress(compressed.data(), &compressed_len, over_plain.data(), over_plain.size()));
    ASSERT_GE(compressed_len, 2U); // [状態確認] - 圧縮結果が 2 フラグメントへ分割できる長さ (2 バイト以上) であること。

    potr_context ctx = {};
    std::vector<uint8_t> recv_compress_buf(kMaxMessageSize);
    std::vector<uint8_t> frag_buf(kMaxMessageSize);
    ctx.service.service_id = 1;
    ctx.global.max_message_size = kMaxMessageSize;
    ctx.compress_buf_size = kMaxMessageSize;
    ctx.recv_compress_buf = recv_compress_buf.data();
    ctx.frag_buf = frag_buf.data();
    ctx.callback = dummy_callback;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);

    thread_recv_slot slot = {};
    thread_recv_slot_init_ctx(&slot, &ctx);

    size_t split = compressed_len / 2U;
    potr_packet frag1 = {};
    frag1.flags = POTR_FLAG_COMPRESSED | POTR_FLAG_MORE_FRAG;
    frag1.payload = compressed.data();
    frag1.payload_size = static_cast<uint16_t>(split);

    potr_packet frag2 = {};
    frag2.flags = POTR_FLAG_CONTINUATION;
    frag2.payload = compressed.data() + split;
    frag2.payload_size = static_cast<uint16_t>(compressed_len - split);
    // [状態] - max_message_size + 1 の圧縮データを 2 フラグメントへ分割した受信入力を用意する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 上限超過時は結合後の展開失敗により DATA コールバックを呼ばないこと。
    EXPECT_CALL(mock_porter, potr_internal_callback_emit(_, _, POTR_EVENT_DATA, _, _)).Times(0);

    // Act
    thread_recv_slot_deliver_payload_elem(&slot, &frag1);
    thread_recv_slot_deliver_payload_elem(&slot, &frag2);
    // [手順] - 1 バイト超過データの分割フラグメントを順次受信スロットへ渡す。

    // Assert
    // [確認_異常系] - Pre-Assert の Times(0) を満たし DATA コールバックを呼ばないこと。
}

// 非圧縮の先頭断片では通知せず、最終断片の受信時に結合結果だけを通知することの確認
TEST(threadRecvSlotTest, plain_fragments_deliver_once_on_completion)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint8_t buffer[8] = {};
    ctx.frag_buf = buffer;
    ctx.global.max_message_size = sizeof(buffer);
    ctx.callback = dummy_callback;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    thread_recv_slot slot = {};
    thread_recv_slot_init_ctx(&slot, &ctx);
    uint8_t data[] = {'C', 'D'};
    potr_packet first = {};
    first.payload = data;
    first.payload_size = 1U;
    first.flags = POTR_FLAG_MORE_FRAG;
    potr_packet last = {};
    last.payload = data + 1;
    last.payload_size = 1U;
    last.flags = POTR_FLAG_CONTINUATION;
    // [状態] - 接続中のスロットに対して非圧縮の断片 C と D を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_callback_emit() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_callback_emit(_, _, _, _, _)).Times(0);

    // Act
    thread_recv_slot_deliver_payload_elem(&slot, &first); // [手順] - 先頭断片 C を渡す。

    // Assert
    EXPECT_EQ(1U, ctx.frag_packet_count); // [確認_正常系] - ctx.frag_packet_count が 1 であること。

    // Pre-Assert_2
    // [Pre-Assert確認_正常系] - potr_internal_callback_emit() が &ctx、POTR_PEER_NA、POTR_EVENT_DATA、先頭 2 バイトが "CD" の本文、2U を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_callback_emit(
                                 &ctx, POTR_PEER_NA, POTR_EVENT_DATA,
                                 Truly([](const void *body) { return std::memcmp(body, "CD", 2U) == 0; }), 2U))
        .Times(1);

    // Act_2
    thread_recv_slot_deliver_payload_elem(&slot, &last); // [手順] - 最終断片 D を渡す。

    // Assert_2
    EXPECT_EQ(0U, ctx.frag_packet_count); // [確認_正常系] - ctx.frag_packet_count が 0 であること。
}

namespace
{

/** 受信スロットへ渡すエレメント 1 個の、フラグと本文の組です。 */
using ElementInput = std::pair<uint16_t, std::string>;

/** 分割したメッセージの一部が届かない場合に、受信スロットへ渡すエレメントと、通知されるメッセージの組です。 */
struct FragmentLossParam
{
    const char *name;
    std::vector<ElementInput> inputs;
    std::vector<std::string> expected; /**< 通知されるメッセージ。 */
};

void PrintTo(const FragmentLossParam &, std::ostream *);
void PrintTo(const FragmentLossParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", inputs:";
    for (const ElementInput &input : p.inputs)
    {
        *os << " " << input.first << "/" << input.second;
    }
    *os << ", expected:";
    for (const std::string &message : p.expected)
    {
        *os << " " << message;
    }
}

constexpr uint16_t kFirst = POTR_FLAG_MORE_FRAG;                           /**< 先頭の断片。 */
constexpr uint16_t kMiddle = POTR_FLAG_MORE_FRAG | POTR_FLAG_CONTINUATION; /**< 途中の断片。 */
constexpr uint16_t kLast = POTR_FLAG_CONTINUATION;                         /**< 最後の断片。 */

} // namespace

class threadRecvSlotFragmentLossTest : public TestWithParam<FragmentLossParam>
{
};

// 分割したメッセージの一部が届かない場合に、断片だけを通知せず、後続のメッセージをすべて通知することの確認 (AC-31)
TEST_P(threadRecvSlotFragmentLossTest, notifies_only_complete_messages)
{
    // Arrange
    const FragmentLossParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint8_t buffer[8] = {};
    ctx.frag_buf = buffer;
    ctx.global.max_message_size = sizeof(buffer);
    ctx.callback = dummy_callback;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    thread_recv_slot slot = {};
    thread_recv_slot_init_ctx(&slot, &ctx);
    std::vector<std::string> delivered;
    // [状態] - 接続中のスロットを用意し、メッセージの大きさの上限を 8 バイトとする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_callback_emit() が &ctx、POTR_PEER_NA、POTR_EVENT_DATA を指定して param.expected.size() 回呼び出されること。
    // [Pre-Assert手順] - 渡された本文を delivered へ加える。
    EXPECT_CALL(mock_porter, potr_internal_callback_emit(&ctx, POTR_PEER_NA, POTR_EVENT_DATA, _, _))
        .Times(static_cast<int>(param.expected.size()))
        .WillRepeatedly([&](potr_context *, potr_peer_id, potr_event, const void *body, size_t size)
                        { delivered.emplace_back(static_cast<const char *>(body), size); });

    // Act
    for (const ElementInput &input : param.inputs)
    {
        potr_packet elem = {};
        std::vector<uint8_t> body(input.second.begin(), input.second.end());
        elem.flags = input.first;
        elem.payload = body.data();
        elem.payload_size = static_cast<uint16_t>(body.size());
        // [手順] - param.inputs の順に、エレメントを thread_recv_slot_deliver_payload_elem() へ渡す。
        thread_recv_slot_deliver_payload_elem(&slot, &elem);
    }

    // Assert
    // [確認_正常系] - delivered が param.expected と一致すること。
    EXPECT_EQ(param.expected, delivered);
    EXPECT_EQ(0U, ctx.frag_buf_size); // [確認_正常系] - ctx.frag_buf_size が 0 であること。
}

INSTANTIATE_TEST_SUITE_P(
    Fragments, threadRecvSlotFragmentLossTest,
    Values(FragmentLossParam{"first_lost_then_single", {{kMiddle, "b"}, {kLast, "c"}, {0U, "X"}}, {"X"}},
           FragmentLossParam{
               "first_lost_then_fragmented", {{kLast, "b"}, {kFirst, "D"}, {kMiddle, "E"}, {kLast, "F"}}, {"DEF"}},
           FragmentLossParam{"last_not_sent_then_single", {{kFirst, "a"}, {kMiddle, "b"}, {0U, "X"}}, {"X"}},
           FragmentLossParam{"last_not_sent_then_fragmented", {{kFirst, "a"}, {kFirst, "D"}, {kLast, "E"}}, {"DE"}},
           FragmentLossParam{"over_max_message_size_then_single",
                             {{kFirst, "aaaaaaa"}, {kMiddle, "bb"}, {kLast, "c"}, {0U, "X"}},
                             {"X"}},
           FragmentLossParam{"only_last_received", {{kLast, "c"}}, {}},
           FragmentLossParam{"no_loss", {{0U, "X"}, {kFirst, "D"}, {kMiddle, "E"}, {kLast, "F"}}, {"X", "DEF"}}),
    [](const TestParamInfo<FragmentLossParam> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** 圧縮していないメッセージの長さと、利用側へ渡すかどうかの組です。 */
struct MessageLimitParam
{
    const char *name;
    std::vector<uint16_t> element_sizes;
    int64_t expected_deliveries;
};

void PrintTo(const MessageLimitParam &, std::ostream *);
void PrintTo(const MessageLimitParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", elements: " << p.element_sizes.size()
        << ", expected_deliveries: " << p.expected_deliveries;
}

} // namespace

class threadRecvSlotMessageLimitTest : public TestWithParam<MessageLimitParam>
{
};

// 圧縮していないメッセージが max_message_size を超える場合だけ、1 パケットでも分割でも捨てて警告することの確認
// potr-req: id=POTR-MESSAGE-FUNC-011; uuid=5ed98dfc-1856-4e98-9d96-fbe3efd90577
TEST_P(threadRecvSlotMessageLimitTest, message_over_limit_is_dropped_with_warning)
{
    // Arrange
    const MessageLimitParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    constexpr size_t kMaxMessageSize = 512U;
    const std::vector<uint8_t> input(1000U, 0x43U);
    std::vector<uint8_t> frag_buf(kMaxMessageSize);
    potr_context ctx = {};
    thread_recv_slot slot = {};
    // [状態] - max_message_size が 512 で、接続中の受信スロットを用意する。
    ctx.service.service_id = 1;
    ctx.global.max_message_size = kMaxMessageSize;
    ctx.frag_buf = frag_buf.data();
    ctx.callback = dummy_callback;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    thread_recv_slot_init_ctx(&slot, &ctx);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 上限ちょうどの 512 バイトのデータを、param.expected_deliveries 回通知すること。
    EXPECT_CALL(mock_porter, potr_internal_callback_emit(&ctx, POTR_PEER_NA, POTR_EVENT_DATA, _, kMaxMessageSize))
        .Times(static_cast<int>(param.expected_deliveries));
    // [Pre-Assert確認_異常系] - ほかの出力を、任意の回数行うこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    // [Pre-Assert確認_異常系] - 通知しない場合は、"message too large" を含む WARNING を 1 回出力すること。
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("message too large")))
        .Times(static_cast<int>(1 - param.expected_deliveries));

    // Act
    for (size_t i = 0U; i < param.element_sizes.size(); i++)
    {
        potr_packet elem = {};

        elem.payload = input.data();
        elem.payload_size = param.element_sizes[i];
        elem.flags = static_cast<uint16_t>(((i > 0U) ? POTR_FLAG_CONTINUATION : 0U) |
                                           ((i + 1U < param.element_sizes.size()) ? POTR_FLAG_MORE_FRAG : 0U));
        thread_recv_slot_deliver_payload_elem(&slot, &elem); // [手順] - メッセージの断片を、先頭から順に渡す。
    }

    // Assert
    EXPECT_EQ(0U, ctx.frag_buf_size); // [確認_正常系] - 結合の途中の断片が残らないこと。
}

INSTANTIATE_TEST_SUITE_P(Messages, threadRecvSlotMessageLimitTest,
                         Values(MessageLimitParam{"single_512", {512U}, 1}, MessageLimitParam{"single_513", {513U}, 0},
                                MessageLimitParam{"single_1000", {1000U}, 0},
                                MessageLimitParam{"fragments_512", {500U, 12U}, 1},
                                MessageLimitParam{"last_fragment_over", {500U, 13U}, 0},
                                MessageLimitParam{"middle_fragment_over", {500U, 500U, 500U}, 0}),
                         [](const TestParamInfo<MessageLimitParam> &param_info)
                         { return std::string(param_info.param.name); });

// 上限を超えるメッセージの警告を、件数が 1、2、4 のように 2 倍になるたびにだけ出すことの確認
TEST(threadRecvSlotTest, too_large_message_warning_is_written_each_time_count_doubles)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const std::vector<uint8_t> input(1000U, 0x43U);
    potr_context ctx = {};
    thread_recv_slot slot = {};
    potr_packet elem = {};
    // [状態] - max_message_size が 512 で、接続中の受信スロットを用意する。
    ctx.service.service_id = 1;
    ctx.global.max_message_size = 512U;
    ctx.callback = dummy_callback;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    thread_recv_slot_init_ctx(&slot, &ctx);
    elem.payload = input.data();
    elem.payload_size = 1000U;

    // Pre-Assert
    InSequence order;
    // [Pre-Assert確認_異常系] - 1 件目で、受信した長さ、上限、件数を含む WARNING を 1 回出力すること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                                   HasSubstr("(received=1000 max_message_size=512 count=1)")))
        .Times(1);
    // [Pre-Assert確認_異常系] - 2 件目で WARNING を 1 回出力すること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("count=2)")))
        .Times(1);
    // [Pre-Assert確認_異常系] - 4 件目で WARNING を 1 回出力すること。(3 件目と 5 件目では出力しないことの確認)
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("count=4)")))
        .Times(1);

    // Act
    for (int i = 0; i < 5; i++)
    {
        thread_recv_slot_deliver_payload_elem(&slot, &elem); // [手順] - 1,000 バイトのメッセージを 5 件渡す。
    }

    // Assert
    // [確認_異常系] - 件数が 5 であること。
    EXPECT_EQ(5U, cplat_atomic_load_u64(&ctx.oversized_message_count, CPLAT_MEMORY_ORDER_RELAXED));
}

namespace
{

/** TCP で DATA を受け取ったときの状況ごとの、捨てた記録と通知キューの超過です。 */
struct DroppedDataParam
{
    const char *name;
    potr_type type;
    int is_alive;          /**< 論理接続が成立している場合は 1。 */
    uint16_t flags;        /**< エレメントのフラグ。 */
    uint16_t payload_size; /**< エレメントの長さ。max_message_size は 512 である。 */
    int is_admitted;       /**< 通知キューの容量に収まる場合は 1。 */
    int expected_dropped;  /**< 期待する、捨てた記録。 */
    int expected_overflow; /**< 期待する、通知キューの超過。 */
};

void PrintTo(const DroppedDataParam &, std::ostream *);
void PrintTo(const DroppedDataParam &p, std::ostream *os)
{
    *os << p.name;
}

} // namespace

class threadRecvSlotDroppedDataTest : public TestWithParam<DroppedDataParam>
{
};

// TCP で、受け取った DATA を通知キューへ入れずに捨てた場合だけ、接続の状態にその記録を残すことの確認
TEST_P(threadRecvSlotDroppedDataTest, dropped_data_is_recorded_only_for_tcp)
{
    // Arrange
    const DroppedDataParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const std::vector<uint8_t> input(1000U, 0x43U);
    std::vector<uint8_t> frag_buf(512U);
    std::vector<uint8_t> expand_buf(512U);
    potr_context ctx = {};
    thread_recv_slot slot = {};
    potr_packet elem = {};
    ctx.service.service_id = 1;
    ctx.service.type = param.type; // [状態] - 通信種別を param.type にする。
    ctx.global.max_message_size = 512U;
    ctx.frag_buf = frag_buf.data();
    ctx.recv_compress_buf = expand_buf.data();
    ctx.compress_buf_size = expand_buf.size();
    ctx.callback = dummy_callback;
    // [状態] - 論理接続の成立を param.is_alive にする。
    cplat_atomic_store_i32(&ctx.health_alive, param.is_alive, CPLAT_MEMORY_ORDER_RELEASE);
    thread_recv_slot_init_ctx(&slot, &ctx);
    elem.payload = input.data();
    elem.payload_size = param.payload_size;
    elem.flags = param.flags;
    // [状態] - potr_internal_flow_control_admit() から param.is_admitted に応じた結果を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_admit(_, _, _, _, _))
        .WillByDefault(Return((param.is_admitted != 0) ? POTR_OK : POTR_ERR_FULL));

    // Pre-Assert

    // Act
    thread_recv_slot_deliver_payload_elem(&slot, &elem); // [手順] - エレメントを受信スロットへ渡す。

    // Assert
    // [確認_正常系 回数=PARAM] - 捨てた記録が param.expected_dropped であること。
    EXPECT_EQ(param.expected_dropped, ctx.tcp_recv_data_dropped);
    // [確認_正常系 回数=PARAM] - 通知キューの超過の記録が param.expected_overflow であること。
    EXPECT_EQ(param.expected_overflow, slot.flow_overflow);
}

INSTANTIATE_TEST_SUITE_P(
    Drops, threadRecvSlotDroppedDataTest,
    Values(DroppedDataParam{"tcp_delivered", POTR_TYPE_TCP, 1, 0U, 512U, 1, 0, 0},
           DroppedDataParam{"tcp_too_large", POTR_TYPE_TCP, 1, 0U, 513U, 1, 1, 0},
           DroppedDataParam{"tcp_decompress_failed", POTR_TYPE_TCP_BIDIR, 1, POTR_FLAG_COMPRESSED, 100U, 1, 1, 0},
           DroppedDataParam{"tcp_not_connected", POTR_TYPE_TCP, 0, 0U, 100U, 1, 1, 0},
           DroppedDataParam{"tcp_continuation_without_first", POTR_TYPE_TCP, 1, POTR_FLAG_CONTINUATION, 100U, 1, 1, 0},
           DroppedDataParam{"tcp_callback_queue_full", POTR_TYPE_TCP, 1, 0U, 100U, 0, 1, 1},
           DroppedDataParam{"udp_too_large", POTR_TYPE_UNICAST, 1, 0U, 513U, 1, 0, 0}),
    [](const TestParamInfo<DroppedDataParam> &param_info) { return std::string(param_info.param.name); });
