#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter_test_owned_lock.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/window.h>
#include <cplat/net/byteorder.h>
#include "thread_recv_slot.h"
#include "thread_recv_window.h"
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{

/** 再送を要求された DATA の大きさと、要求した受信者の値の組です。 */
struct OversizedResendParam
{
    const char *name;
    int encrypt_enabled;
    uint32_t payload_size;
    uint32_t requester_limit;
    int expected_resend; /* 送信スレッドへ再送を渡す場合は 1、REJECT を返す場合は 0 */
};

void PrintTo(const OversizedResendParam &, std::ostream *);
void PrintTo(const OversizedResendParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", encrypt_enabled: " << p.encrypt_enabled << ", payload_size: " << p.payload_size
        << ", requester_limit: " << p.requester_limit << ", expected_resend: " << p.expected_resend;
}

} // namespace

class threadRecvWindowOversizedResendTest : public TestWithParam<OversizedResendParam>
{
};

// 要求した受信者が NACK で知らせた大きさを超える DATA は、再送せずに REJECT を返すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-046; uuid=e9ce8dde-3e09-4c04-b7a6-ed51d19f7539
TEST_P(threadRecvWindowOversizedResendTest, rejects_data_over_requester_limit)
{
    // Arrange
    const OversizedResendParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    std::vector<uint8_t> wire(POTR_PACKET_HEADER_SIZE + 1400U + 1U);
    std::vector<uint8_t> payload(param.payload_size, 0x5AU);
    std::vector<uint32_t> sent_flags;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.service.encrypt_enabled = param.encrypt_enabled;
    ctx.global.max_payload = 1400U;
    ctx.recv_payload_capacity = 1400U;
    ctx.n_path = 1;
    ctx.recv_buf = wire.data();
    potr_internal_tx_session_init(&ctx.tx_session);

    // [状態] - サービスの生存中に常にある、送信ウィンドウと相手の状態の排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    porter_test_owned_lock callback_lock(&ctx.callback_mutex);

    // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&ctx.send_window, 0U, 4U, 1400U, 1));
    potr_packet data = {};
    data.flags = cplat_hton16(POTR_FLAG_DATA);
    data.payload = payload.data();
    data.payload_size = cplat_hton16(static_cast<uint16_t>(payload.size()));

    // [状態確認] - potr_internal_window_send_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&ctx.send_window, &data));

    // [状態] - 平文が param.payload_size バイトの DATA を、通番 0 で送信ウィンドウに保持した局を用意する。
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    slot.send_window = &ctx.send_window;
    slot.send_window_mutex = ctx.send_window_mutex;
    slot.session_id = &ctx.session_id;
    slot.session_ts = &ctx.session_ts;
    slot.dest_addr = ctx.dest_addr;
    slot.reject_record = &ctx.reject_record;
    slot.tx_session = &ctx.tx_session;
    ctx.tx_session.next_counter_lo = 1U; // [状態] - 番号 0 で DATA を送り終えたことにする。

    // [状態] - 自局の上限に param.requester_limit を載せた、通番 0 の NACK を用意する。
    uint8_t nack_payload[POTR_NACK_PAYLOAD_SIZE] = {};
    nack_bitmap_set(nack_payload + POTR_NACK_OFF_BITMAP, 0U);
    potr_packet nack = {};
    nack.flags = POTR_FLAG_NACK;
    nack.payload = nack_payload;
    nack.payload_size = sizeof(nack_payload);
    nack.max_receive_payload = static_cast<uint16_t>(param.requester_limit);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が、param.expected_resend が 0 の場合だけ 1 回呼び出されること。
    // [Pre-Assert手順] - 送出したパケットの種別を残し、POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, _, _, _, _))
        .Times((param.expected_resend != 0) ? 0 : 1)
        .WillRepeatedly(
            [&](potr_context *, int, const void *bytes, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                potr_packet sent = {};
                (void)potr_internal_packet_parse(&sent, bytes, size);
                sent_flags.push_back(static_cast<uint32_t>(sent.flags) & (POTR_FLAG_DATA | POTR_FLAG_REJECT));
                return POTR_OK;
            });

    // Act
    thread_recv_window_on_nack(&slot, &nack); // [手順] - NACK を処理する。

    // Assert
    // [確認_正常系] - 送出したパケットが、param.expected_resend が 1 の場合はなく、0 の場合は REJECT の 1 個であること。
    EXPECT_EQ((param.expected_resend != 0) ? std::vector<uint32_t>{} : std::vector<uint32_t>{POTR_FLAG_REJECT},
              sent_flags);

    // [確認_正常系] - 通番 0 の再送を待つ印が、param.expected_resend と一致すること。
    EXPECT_EQ(param.expected_resend, potr_internal_window_send_is_resend_marked(&ctx.send_window, 0U));

    // [確認_正常系] - REJECT を返した場合だけ、未達を記録すること。
    EXPECT_EQ((param.expected_resend != 0) ? 0 : 1,
              cplat_atomic_load_i32(&ctx.has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE));

    // Cleanup
    potr_internal_window_dispose(&ctx.send_window);
}

INSTANTIATE_TEST_SUITE_P(Sizes, threadRecvWindowOversizedResendTest,
                         Values(OversizedResendParam{"plain_exact", 0, 1276U, 1276U, 1},
                                OversizedResendParam{"plain_one_over", 0, 1277U, 1276U, 0},
                                OversizedResendParam{"encrypted_exact", 1, 1260U, 1276U, 1},
                                OversizedResendParam{"encrypted_one_over", 1, 1261U, 1276U, 0},
                                OversizedResendParam{"minimum_limit", 0, 65U, 64U, 0},
                                OversizedResendParam{"invalid_limit_is_ignored", 0, 1376U, 63U, 1},
                                OversizedResendParam{"unknown_limit_is_ignored", 0, 1376U, 0U, 1}),
                         [](const TestParamInfo<OversizedResendParam> &param_info)
                         { return std::string(param_info.param.name); });
