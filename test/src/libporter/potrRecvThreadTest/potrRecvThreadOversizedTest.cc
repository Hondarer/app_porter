#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <cplat/net/byteorder.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/trace/trace_point.h>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{

constexpr uint16_t kCapacity = 64U;
constexpr int64_t kServiceId = 10;

/** ヘッダーが示すペイロード長だけを持つ、受信バッファーを作ります。 */
std::vector<uint8_t> make_received(uint16_t claimed_payload)
{
    std::vector<uint8_t> wire(POTR_PACKET_HEADER_SIZE + (size_t)kCapacity + 1U, 0U);
    const uint16_t claimed_nbo = cplat_hton16(claimed_payload);

    std::memcpy(wire.data() + POTR_PACKET_PAYLOAD_SIZE_OFFSET, &claimed_nbo, sizeof(claimed_nbo));
    return wire;
}

/** 受信バッファーに入りきらないことを、OS がどう知らせるかの組です。 */
struct OversizedReceiveParam
{
    const char *name;
    size_t first_size;
    int first_result;
    int has_sender;
};

void PrintTo(const OversizedReceiveParam &, std::ostream *);
void PrintTo(const OversizedReceiveParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", first_result: " << p.first_result << ", first_size: " << p.first_size;
}

/** 大きすぎるパケットの記録の種類を決める、ヘッダーの組です。 */
struct OversizedHeaderParam
{
    const char *name;
    int64_t service_id;
    uint32_t claimed_payload;
    int parse_result;
    int expected_result;
    int expected_warnings;
};

void PrintTo(const OversizedHeaderParam &, std::ostream *);
void PrintTo(const OversizedHeaderParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", service_id: " << p.service_id << ", claimed_payload: " << p.claimed_payload
        << ", expected_result: " << p.expected_result;
}

} // namespace

class potrRecvThreadOversizedReceiveTest : public TestWithParam<OversizedReceiveParam>
{
};

// 受信容量を超えるデータグラムだけを記録して捨て、続く上限ちょうどのデータグラムを処理することの確認
TEST_P(potrRecvThreadOversizedReceiveTest, only_datagram_over_capacity_is_discarded)
{
    // Arrange
    const OversizedReceiveParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    std::vector<uint8_t> wire = make_received(1376U);
    cplat_thread_fn entry = nullptr;
    int received = 0;
    potr_packet pkt = {};
    pkt.service_id = kServiceId;
    pkt.flags = POTR_FLAG_PING;
    const cplat_ipv4_endpoint *recorded_sender = nullptr;
    // [状態] - 受信容量が 64 の、UNICAST_BIDIR の受信者を用意する。
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.service.service_id = kServiceId;
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(1);
    ctx.recv_payload_capacity = kCapacity;
    ctx.recv_buf = wire.data();
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    // [状態] - cplat_thread_create() から、entry にスレッド本体を保存して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(nullptr), SaveArg<1>(&entry), Return(CPLAT_OK)));
    // [状態] - cplat_socket_watch_wait_readable_multi() から、2 件を受信するまで経路 0 を受信可能にし、その後は停止するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                if (received == 2)
                {
                    cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                    return CPLAT_ERR_TIMEOUT;
                }
                ready[0] = 1U;
                return CPLAT_OK;
            });
    // [状態] - potr_internal_packet_parse() から、サービス ID が一致する PING を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));
    // [状態] - thread_recv_check_src_addr() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_check_src_addr(_, _)).WillByDefault(Return(1));
    // [状態] - potr_internal_certificate_receive() から POTR_ERR_NOT_FOUND を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_certificate_receive(_, _, _, _, _)).WillByDefault(Return(POTR_ERR_NOT_FOUND));
    // [状態] - thread_recv_slot_init_ctx() でスロットに ctx を設定するように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
        .WillByDefault([](thread_recv_slot *slot, potr_context *context) { slot->ctx = context; });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_recvfrom() が、受信容量より 1 バイト大きい長さを指定して 2 回呼び出されること。
    // [Pre-Assert手順] - 1 回目は param の結果と長さを返し、2 回目は上限ちょうどの長さを設定して CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat,
                cplat_socket_recvfrom(_, wire.data(), POTR_PACKET_HEADER_SIZE + (size_t)kCapacity + 1U, _, _, _))
        .Times(2)
        .WillRepeatedly(
            [&](cplat_socket, void *, size_t, cplat_ipv4_endpoint *sender, size_t *recv_len, cplat_error *)
            {
                received++;
                sender->address = cplat_hton32(0x7F000001U);
                sender->port = cplat_hton16(5000U);
                *recv_len = (received == 1) ? param.first_size : (POTR_PACKET_HEADER_SIZE + (size_t)kCapacity);
                return (received == 1) ? param.first_result : CPLAT_OK;
            });
    // [Pre-Assert確認_異常系] - 1 件目を、ヘッダーが示す長さと POTR_TRACE_DISCARD_TOO_LARGE を指定して 1 回記録すること。
    EXPECT_CALL(mock_porter,
                potr_internal_trace_point_record_recv(&ctx, 0, wire.data(), POTR_PACKET_HEADER_SIZE + 1376U, NotNull(),
                                                      _, static_cast<int>(POTR_TRACE_DISCARD_TOO_LARGE)))
        .WillOnce(SaveArg<5>(&recorded_sender)); // [Pre-Assert手順] - 記録に渡した送信元を残す。
    // [Pre-Assert確認_正常系] - 上限ちょうどの 2 件目だけを、1 回処理へ渡すこと。
    EXPECT_CALL(mock_porter,
                thread_recv_dispatch_packet(_, _, 0, _, wire.data(), POTR_PACKET_HEADER_SIZE + (size_t)kCapacity))
        .Times(1);

    // Act
    // [状態確認] - potr_internal_comm_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx));
    ASSERT_NE(nullptr, entry); // [状態確認] - entry が nullptr 以外であること。
    entry(&ctx);               // [手順] - 受信スレッドを同期実行する。

    // Assert
    EXPECT_EQ(2, received); // [確認_正常系] - 2 件とも受信したこと。
    // [確認_異常系] - 送信元を取得できる場合だけ、記録に送信元を渡すこと。
    EXPECT_EQ(param.has_sender != 0, recorded_sender != nullptr);
}

INSTANTIATE_TEST_SUITE_P(Os, potrRecvThreadOversizedReceiveTest,
                         Values(OversizedReceiveParam{"truncated", POTR_PACKET_HEADER_SIZE + (size_t)kCapacity + 1U,
                                                      CPLAT_OK, 1},
                                OversizedReceiveParam{"buffer_too_small", 0U, CPLAT_ERR_BUFFER_TOO_SMALL, 0}),
                         [](const TestParamInfo<OversizedReceiveParam> &param_info)
                         { return std::string(param_info.param.name); });

class potrRecvThreadOversizedHeaderTest : public TestWithParam<OversizedHeaderParam>
{
};

// 版とサービスが一致し、受信容量を超えると示すパケットだけを、大きすぎるパケットとして警告することの確認
TEST_P(potrRecvThreadOversizedHeaderTest, header_decides_record_and_warning)
{
    // Arrange
    const OversizedHeaderParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    std::vector<uint8_t> wire = make_received(static_cast<uint16_t>(param.claimed_payload));
    cplat_ipv4_endpoint sender = {};
    potr_packet pkt = {};
    pkt.service_id = param.service_id;
    sender.address = cplat_hton32(0x7F000001U); // [状態] - 受信容量が 64、サービス ID が 10 の受信者を用意する。
    ctx.service.service_id = kServiceId;
    ctx.recv_payload_capacity = kCapacity;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    // [状態] - potr_internal_packet_parse() から、param のサービス ID を設定して param の結果を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(param.parse_result)));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - param.expected_result を指定して 1 回記録すること。
    EXPECT_CALL(mock_porter,
                potr_internal_trace_point_record_recv(&ctx, 1, wire.data(), _, _, &sender, param.expected_result))
        .Times(1);
    // [Pre-Assert確認_異常系] - "packet too large" を含む WARNING を、param.expected_warnings 回出力すること。
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("packet too large")))
        .Times(param.expected_warnings);

    // Act
    // [手順] - 受信バッファーに入りきらなかったパケットを報告する。
    potr_internal_recv_report_oversized(&ctx, 1, wire.data(), &sender);

    // Assert
    // [確認_異常系] - 大きすぎるパケットの件数が、警告の回数と一致すること。
    EXPECT_EQ(static_cast<uint64_t>(param.expected_warnings),
              cplat_atomic_load_u64(&ctx.oversized_count, CPLAT_MEMORY_ORDER_RELAXED));
}

INSTANTIATE_TEST_SUITE_P(Headers, potrRecvThreadOversizedHeaderTest,
                         Values(OversizedHeaderParam{"over_capacity", kServiceId, kCapacity + 1U, POTR_OK,
                                                     static_cast<int>(POTR_TRACE_DISCARD_TOO_LARGE), 1},
                                OversizedHeaderParam{"other_version", kServiceId, kCapacity + 1U, POTR_ERR_PROTOCOL,
                                                     static_cast<int>(POTR_TRACE_DISCARD_MALFORMED), 0},
                                OversizedHeaderParam{"other_service", kServiceId + 1, kCapacity + 1U, POTR_OK,
                                                     static_cast<int>(POTR_TRACE_DISCARD_SERVICE_MISMATCH), 0},
                                OversizedHeaderParam{"length_mismatch", kServiceId, kCapacity, POTR_OK,
                                                     static_cast<int>(POTR_TRACE_DISCARD_MALFORMED), 0}),
                         [](const TestParamInfo<OversizedHeaderParam> &param_info)
                         { return std::string(param_info.param.name); });

// 大きすぎるパケットの警告を、件数が 1、2、4 のように 2 倍になるたびにだけ出すことの確認
TEST(potrRecvThreadOversizedTest, warning_is_written_each_time_count_doubles)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    std::vector<uint8_t> wire = make_received(1376U);
    cplat_ipv4_endpoint sender = {};
    potr_packet pkt = {};
    pkt.service_id = kServiceId;
    sender.address = cplat_hton32(0x7F000001U);
    sender.port = cplat_hton16(5000U);
    // [状態] - 受信容量が 64 の受信者を用意する。
    ctx.service.service_id = kServiceId;
    ctx.recv_payload_capacity = kCapacity;
    // [状態] - potr_internal_packet_parse() から、サービス ID が一致するパケットを設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

    // Pre-Assert
    InSequence order;
    // [Pre-Assert確認_異常系] - 1 件目で、送った長さ、受け取れる長さ、送信元、件数を含む WARNING を 1 回出力すること。
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                       HasSubstr("(payload=1376 receivable=64 src=127.0.0.1:5000 count=1)")))
        .Times(1);
    // [Pre-Assert確認_異常系] - 送信元を取得できない 2 件目で、送信元を unknown とした WARNING を 1 回出力すること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                                   HasSubstr("(payload=1376 receivable=64 src=unknown:0 count=2)")))
        .Times(1);
    // [Pre-Assert確認_異常系] - 4 件目で WARNING を 1 回出力すること。(3 件目と 5 件目では出力しないことの確認)
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("count=4)")))
        .Times(1);

    // Act
    for (int i = 0; i < 5; i++)
    {
        // [手順] - 大きすぎるパケットを 5 件報告する。2 件目だけ、送信元を渡さない。
        potr_internal_recv_report_oversized(&ctx, 0, wire.data(), (i == 1) ? nullptr : &sender);
    }

    // Assert
    // [確認_異常系] - 件数が 5 であること。
    EXPECT_EQ(5U, cplat_atomic_load_u64(&ctx.oversized_count, CPLAT_MEMORY_ORDER_RELAXED));
}

// 受信容量を決めていないコンテキストでは、受信スレッドを開始しないことの確認
TEST(potrRecvThreadOversizedTest, threads_do_not_start_without_receive_capacity)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {}; // [状態] - recv_payload_capacity が 0 のコンテキストを用意する。

    // Pre-Assert
    EXPECT_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .Times(0); // [Pre-Assert確認_異常系] - cplat_thread_create() が呼び出されないこと。

    // Act
    int actual_udp = potr_internal_comm_recv_thread_start(&ctx);   // [手順] - UDP の受信スレッドを開始する。
    int actual_tcp = potr_internal_tcp_recv_thread_start(&ctx, 0); // [手順] - TCP の受信スレッドを開始する。

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT,
              actual_udp); // [確認_異常系] - UDP の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT,
              actual_tcp); // [確認_異常系] - TCP の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
}
