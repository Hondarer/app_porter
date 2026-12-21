#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
    #include <cplat/base/windows_sdk.h>
#elif defined(PLATFORM_LINUX)
    #include <netinet/in.h>
    #include <sys/socket.h>
#endif
#include <testfw.h>
#include <mock_openssl.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter/potr_context.h>
#include <porter/potr_flow_control.h>
#include <porter/potr_handle.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <cplat/crt/string.h>
#include <cplat/runtime/memory_lock.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#include <ostream>
#include "certificate_test_support.h"

class certificateTest : public testing::TestWithParam<certificate_case>
{
};

// 通信種別と信頼設定の各組み合わせで相互認証後に DATA を配送することの確認
TEST_P(certificateTest, sends_data_after_mutual_authentication)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    const auto type = GetParam().type;
    const auto mode = GetParam().trust;
    auto global = global_configuration();
    std::vector<uint16_t> ports;
    // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));
    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    certificate_configuration sender(type, mode, "server", "client", ports[0], ports[1]);
    certificate_configuration receiver(type, mode, "client", "server", ports[0], ports[1]);
    if (type == POTR_TYPE_UNICAST_BIDIR_N1)
    {
        sender.definition.type = POTR_TYPE_UNICAST_BIDIR;
    }
    service_handle receiving;
    service_handle sending;
    delivered.store(0U);
    connected_peer.store(POTR_PEER_NA);
    // [状態確認] - 受信側のサービスが開くこと。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, receive_data,
                                         &receiving.value, nullptr));
    potr_recv_fn sender_callback = nullptr;
    if (sender.definition.type == POTR_TYPE_UNICAST_BIDIR || sender.definition.type == POTR_TYPE_TCP_BIDIR)
    {
        sender_callback = receive_data;
    }
    // [状態確認] - 送信側のサービスが開くこと。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, sender_callback, &sending.value,
                                         nullptr));

    // Pre-Assert
    // Act
    bool actual_delivered = send_until_delivered(
        sending.value, 1U, std::chrono::seconds(10)); // [手順] - 認証と経路の確立を待ちながら DATA を送る。

    // Assert
    EXPECT_TRUE(actual_delivered); // [確認_正常系] - 証明書方式の DATA が受信コールバックに届くこと。
}

INSTANTIATE_TEST_SUITE_P(transports_and_trust, certificateTest, testing::ValuesIn(certificate_cases()));
