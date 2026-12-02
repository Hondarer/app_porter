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

// 証明書方式 TCP のハンドシェイク途中でサービスを閉じても、待機が解除されて 1 秒以内に完了することの確認
TEST(certificateStopTest, tcp_stop_during_certificate_exchange_completes_quickly)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    potr_global_config global = global_configuration();
    global.tcp_close_timeout = porter_test_time_setting_ms(500U);

    std::vector<uint16_t> ports;
    ASSERT_TRUE(allocateTestPorts(2U, ports)); // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(
        porter_test_start_error_trace()); // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    const uint16_t port = ports[0];
    cplat_error detail{};

    certificate_configuration receiver_cfg(POTR_TYPE_TCP, 0, "client", "server", port, ports[1]);
    potr_context *receiver = nullptr;
    ASSERT_EQ(POTR_OK,
              potr_service_open(&global, &receiver_cfg.definition, POTR_ROLE_RECEIVER, receive_data,
                                &receiver)); // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。

    /* 相手側ソケットを接続したまま証明書ハンドシェイクを送らずに停止させる。 */
    cplat_socket client = CPLAT_INVALID_SOCKET;
    ASSERT_EQ(CPLAT_OK,
              cplat_socket_open(CPLAT_SOCKET_TCP, &client,
                                &detail)); // [状態確認] - cplat_socket_open() の戻り値が CPLAT_OK であること。
    cplat_ipv4_endpoint dst{};
    dst.address = cplat_hton32(0x7F000001U);
    dst.port = cplat_hton16(port);
    ASSERT_EQ(CPLAT_OK,
              cplat_socket_connect(client, &dst,
                                   &detail)); // [状態確認] - cplat_socket_connect() の戻り値が CPLAT_OK であること。
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // Act
    const auto start = std::chrono::steady_clock::now(); // [手順] - 停止の計測を開始する。

    // Assert
    EXPECT_EQ(POTR_OK,
              potr_service_close(receiver)); // [確認_正常系] - potr_service_close() の戻り値が POTR_OK であること。
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    EXPECT_LT(elapsed_ms, 1000); // [確認_正常系] - potr_service_close() の所要時間が 1000 [ms] 未満であること。

    // Cleanup
    cplat_socket_close(client);
}
