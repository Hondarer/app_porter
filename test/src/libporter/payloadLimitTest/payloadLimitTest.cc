#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/payload_limit.h>
#include <cplat/net/byteorder.h>
#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>

using namespace testing;

namespace
{

/** 受理したパケットと、採用する値の組です。 */
struct PayloadLimitParam
{
    const char *name;
    int encrypted;
    uint32_t announced;
    uint64_t counter_low;
    uint64_t highest_high;
    uint64_t highest_low;
    uint32_t counter_high;
    uint32_t expected;
};

void PrintTo(const PayloadLimitParam &, std::ostream *);
void PrintTo(const PayloadLimitParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", encrypted: " << p.encrypted << ", announced: " << p.announced
        << ", counter: " << p.counter_high << ":" << p.counter_low << ", highest: " << p.highest_high << ":"
        << p.highest_low << ", expected: " << p.expected;
}

} // namespace

class payloadLimitTest : public TestWithParam<PayloadLimitParam>
{
};

// 64 バイト以上で、暗号化ありでは最も新しいパケットの値だけを採用し、変わった場合だけ取り込むことの確認
TEST_P(payloadLimitTest, takes_only_valid_and_newest_value)
{
    // Arrange
    const PayloadLimitParam &param = GetParam();
    potr_internal_replay_window window = {};
    potr_packet packet = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    cplat_atomic_u32 limit = {};
    const uint16_t wire_flags =
        cplat_hton16(static_cast<uint16_t>(POTR_FLAG_PING | ((param.encrypted != 0) ? POTR_FLAG_ENCRYPTED : 0U)));
    std::memcpy(wire + POTR_PACKET_FLAGS_OFFSET, &wire_flags, sizeof(wire_flags));
    packet.max_receive_payload = static_cast<uint16_t>(param.announced);
    packet.tx_counter_high = param.counter_high;
    packet.tx_counter = param.counter_low;
    window.highest.hi = param.highest_high;
    window.highest.lo = param.highest_low;

    // [状態] - 自局の上限が param.announced、送出番号が param.counter_high と param.counter_low の、受理済みのパケットを用意する。
    // [状態] - 受信済みの最大の番号が param.highest_high と param.highest_low の、受信の記録を用意する。
    cplat_atomic_store_u32(&limit, 9000U, CPLAT_MEMORY_ORDER_RELAXED); // [状態] - いまの値を 9,000 とする。

    // Pre-Assert

    // Act
    // [手順] - 採用してよい値を取り出す。
    const uint32_t actual = potr_internal_payload_limit_from_packet(&window, &packet, wire);

    // [手順] - 同じパケットの値を 2 回取り込む。
    const int first_changed = potr_internal_payload_limit_observe(&limit, &window, &packet, wire);
    const int second_changed = potr_internal_payload_limit_observe(&limit, &window, &packet, wire);

    // Assert
    EXPECT_EQ(param.expected, actual); // [確認_正常系] - 採用する値が param.expected であること。

    // [確認_正常系] - 採用する値がある場合だけ、1 回目の取り込みで値が変わったことを返すこと。
    EXPECT_EQ((param.expected != 0U) ? 1 : 0, first_changed);
    EXPECT_EQ(0, second_changed); // [確認_正常系] - 同じ値の 2 回目の取り込みでは、変わらないことを返すこと。

    // [確認_正常系] - 採用する値がある場合はその値に、ない場合はいまの値のままになること。
    EXPECT_EQ((param.expected != 0U) ? param.expected : 9000U,
              cplat_atomic_load_u32(&limit, CPLAT_MEMORY_ORDER_RELAXED));
}

INSTANTIATE_TEST_SUITE_P(Packets, payloadLimitTest,
                         Values(PayloadLimitParam{"unknown", 0, 0U, 1U, 0U, 1U, 0U, 0U},
                                PayloadLimitParam{"below_minimum", 0, 63U, 1U, 0U, 1U, 0U, 0U},
                                PayloadLimitParam{"minimum", 0, 64U, 1U, 0U, 1U, 0U, 64U},
                                PayloadLimitParam{"maximum", 0, 65411U, 1U, 0U, 1U, 0U, 65411U},
                                PayloadLimitParam{"plain_ignores_counter", 0, 1276U, 1U, 0U, 9U, 0U, 1276U},
                                PayloadLimitParam{"encrypted_newest", 1, 1276U, 9U, 0U, 9U, 0U, 1276U},
                                PayloadLimitParam{"encrypted_older", 1, 1276U, 8U, 0U, 9U, 0U, 0U},
                                PayloadLimitParam{"encrypted_below_minimum", 1, 63U, 9U, 0U, 9U, 0U, 0U},
                                PayloadLimitParam{"encrypted_newest_after_low_wrap", 1, 1276U, 0U, 7U, 0U, 7U, 1276U},
                                PayloadLimitParam{"encrypted_older_before_low_wrap", 1, 1276U, 0U, 8U, 0U, 7U, 0U},
                                PayloadLimitParam{"encrypted_newest_above_96_bits", 1, 1276U, 3U, 0x200000007U, 3U, 7U,
                                                  1276U}),
                         [](const TestParamInfo<PayloadLimitParam> &param_info)
                         { return std::string(param_info.param.name); });
