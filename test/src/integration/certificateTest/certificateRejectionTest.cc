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

// 信頼されない証明書を持つ相手とは通信を確立しないことの確認
TEST(certificateRejectionTest, rejects_untrusted_authority)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    auto global = global_configuration();
    std::vector<uint16_t> ports;
    // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));
    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    certificate_configuration sender(POTR_TYPE_UNICAST_BIDIR, 0, "foreign", "client", ports[0], ports[1]);
    certificate_configuration receiver(POTR_TYPE_UNICAST_BIDIR, 0, "client", "foreign", ports[0], ports[1]);
    service_handle receiving;
    service_handle sending;
    delivered.store(0U);
    // [状態確認] - 受信側のサービスが開くこと。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, receive_data, &receiving.value, nullptr));
    // [状態確認] - 信頼しない CA の証明書を持つサービスが開くこと。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         receive_data, &sending.value, nullptr));

    // Pre-Assert
    // Act
    bool actual_delivered = send_until_delivered(
        sending.value, 1U, std::chrono::seconds(3)); // [手順] - 認証を再試行する間も DATA を送信できないことを調べる。

    // Assert
    EXPECT_FALSE(actual_delivered); // [確認_異常系] - 相互認証に失敗した相手の DATA が届かないこと。
}
