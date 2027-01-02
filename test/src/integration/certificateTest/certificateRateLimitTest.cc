#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_openssl.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <ostream>
#include <string>
#include <thread>
#include <vector>
#include "certificate_test_support.h"

using namespace testing;

namespace
{

/* 接続する側の callback。DATA だけを数える。接続の通知は、受け付ける側の相手の識別子を残すため、受け取らない。 */
void count_data(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    delivered.fetch_add((event == POTR_EVENT_DATA) ? 1U : 0U);
}

struct CertificateRateParam
{
    const char *name;
    potr_type type;
    int is_receiver_limited; /* 受け付ける側に上限を設定する場合は 1、接続する側に設定する場合は 0 */
};

void PrintTo(const CertificateRateParam &, std::ostream *);
void PrintTo(const CertificateRateParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type)
        << ", is_receiver_limited: " << p.is_receiver_limited;
}

} // namespace

class certificateRateLimitTest : public TestWithParam<CertificateRateParam>
{
};

// 上限を大きく超える鍵の確立を、待たせずに終え、使った分だけ後の DATA を待たせることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-015; uuid=d0eba4a7-a32a-4079-83f3-9530649b3ca3
TEST_P(certificateRateLimitTest, handshake_is_not_delayed_by_limit)
{
    // Arrange
    const CertificateRateParam &param = GetParam();
    NiceMock<Mock_openssl> mock_openssl;
    potr_global_config global = global_configuration();
    std::vector<uint16_t> ports;

    // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    certificate_configuration sender(param.type, 0, "server", "client", ports[0], ports[1]);
    certificate_configuration receiver(param.type, 0, "client", "server", ports[0], ports[1]);
    potr_service_def &limited = (param.is_receiver_limited != 0) ? receiver.definition : sender.definition;

    if (param.type == POTR_TYPE_UNICAST_BIDIR_N1)
    {
        sender.definition.type = POTR_TYPE_UNICAST_BIDIR;
    }

    // [状態] - 片方の局に、毎秒 80 ビット、集中許容量を下限の 1,496 バイトとする上限を設定する。
    limited.send_rate_limit = 80U;
    limited.send_burst_size = 96U + global.max_payload;
    const bool is_bidirectional =
        sender.definition.type == POTR_TYPE_UNICAST_BIDIR || sender.definition.type == POTR_TYPE_TCP_BIDIR;
    service_handle receiving;
    service_handle sending;
    delivered.store(0U);
    connected_peer.store(UINT64_MAX);

    // [状態確認] - 受け付ける側のサービスが開くこと。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, receive_data, &receiving.value, nullptr));

    // Pre-Assert

    // Act
    const auto started = std::chrono::steady_clock::now();

    // [手順] - 接続する側のサービスを開き、受け付ける側への接続の通知を待つ。
    // [状態確認] - 接続する側のサービスが開くこと。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         is_bidirectional ? count_data : nullptr, &sending.value, nullptr));

    for (int i = 0; i < 1000 && connected_peer.load() == UINT64_MAX; i++)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    const bool connected = connected_peer.load() != UINT64_MAX;
    const auto connected_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    potr_context *limited_handle = (param.is_receiver_limited != 0) ? receiving.value : sending.value;
    const potr_peer_id peer = (param.type == POTR_TYPE_UNICAST_BIDIR_N1) ? connected_peer.load() : POTR_PEER_NA;

    // [手順] - 上限を設定した局から、1 件の DATA を、待ち合わせを指定せずに送る。相手より接続が遅れた場合は、受け付けられるまで、10 ミリ秒ごとに最長 10 秒やり直す。
    int send_ret = potr_service_send(limited_handle, peer, "cert", 4U, 0, nullptr);
    for (int i = 0; i < 1000 && send_ret == POTR_ERR_DISCONNECTED; i++)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        send_ret = potr_service_send(limited_handle, peer, "cert", 4U, 0, nullptr);
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    // Assert
    EXPECT_TRUE(connected);          // [確認_正常系] - 10 秒以内に、鍵の確立が終わり、接続の通知を受け取ること。
    EXPECT_EQ(POTR_OK, send_ret);    // [確認_正常系] - send_ret が POTR_OK であること。
    EXPECT_EQ(0U, delivered.load()); // [確認_正常系] - 鍵の確立で負になった残量が戻るまで、DATA を送らないこと。
    std::cout << "connected in " << connected_ms << " ms" << std::endl;

    // Cleanup
    /* 上限のある UDP の局は、閉じるときも残りを送り終えるまで待つ。先に相手を閉じ、残りを失敗とさせる。 */
    if (param.is_receiver_limited != 0)
    {
        (void)potr_service_close(sending.value);
        sending.value = nullptr;
    }
    else
    {
        (void)potr_service_close(receiving.value);
        receiving.value = nullptr;
    }
}

INSTANTIATE_TEST_SUITE_P(Types, certificateRateLimitTest,
                         Values(CertificateRateParam{"unicast_bidir_receiver", POTR_TYPE_UNICAST_BIDIR, 1},
                                CertificateRateParam{"unicast_bidir_sender", POTR_TYPE_UNICAST_BIDIR, 0},
                                CertificateRateParam{"unicast_bidir_n1_server", POTR_TYPE_UNICAST_BIDIR_N1, 1},
                                CertificateRateParam{"tcp_sender", POTR_TYPE_TCP, 0},
                                CertificateRateParam{"tcp_bidir_receiver", POTR_TYPE_TCP_BIDIR, 1}),
                         [](const TestParamInfo<CertificateRateParam> &param_info)
                         { return std::string(param_info.param.name); });
