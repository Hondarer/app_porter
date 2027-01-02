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
#include <porter_test_tcp_peer.h>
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
#include <future>
#include <string>
#include <thread>
#include <vector>
#include <ostream>
#include "certificate_test_support.h"

// 証明書方式 TCP のハンドシェイク途中でサービスを閉じても、鍵の確立の期限を待たずに待機が解除されることの確認
TEST(certificateStopTest, tcp_stop_during_certificate_exchange_completes_quickly)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    potr_global_config global = global_configuration();

    /* 鍵の確立の期限になる監視の期限と、閉じる期限を、確かめる上限より十分に長くする。 */
    global.close_timeout = porter_test_time_setting_ms(60000U);      // [状態] - close の期限を 60 秒とする。
    global.tcp_health_timeout = porter_test_time_setting_ms(60000U); // [状態] - 監視の期限を 60 秒とする。

    std::vector<uint16_t> ports;
    ASSERT_TRUE(allocateTestPorts(2U, ports)); // [状態確認] - allocateTestPorts() の戻り値が true であること。

    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    const uint16_t port = ports[0];
    cplat_error detail{};

    certificate_configuration receiver_cfg(POTR_TYPE_TCP, 0, "client", "server", port, ports[1]);
    potr_context *receiver = nullptr;

    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver_cfg.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U,
                                         nullptr, 0U, receive_data, &receiver, nullptr));

    /* 相手側ソケットを接続したまま証明書ハンドシェイクを送らずに停止させる。 */
    cplat_socket client = CPLAT_INVALID_SOCKET;

    // [状態確認] - cplat_socket_open() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_socket_open(CPLAT_SOCKET_TCP, &client, &detail));
    cplat_ipv4_endpoint dst{};
    dst.address = cplat_hton32(0x7F000001U);
    dst.port = cplat_hton16(port);

    // [状態確認] - cplat_socket_connect() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_socket_connect(client, &dst, &detail));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // Act
    const auto start = std::chrono::steady_clock::now(); // [手順] - 停止の計測を開始する。

    // Assert
    // [確認_正常系] - potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(receiver));
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    EXPECT_LT(elapsed_ms, 10000); // [確認_正常系] - potr_service_close() の所要時間が 10000 [ms] 未満であること。

    // Cleanup
    cplat_socket_close(client);
}

// 鍵の確立に応じない相手へつないでいる間、送信がすぐに切断を返し、close が期限を待たずに戻ることの確認
TEST(certificateStopTest, send_and_close_do_not_wait_for_unanswered_key_establishment)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    potr_global_config global = global_configuration();

    /* 戻るまでの時間ではなく、期限と監視の期限を十分に長くしても戻ることで、待っていないことを確かめる。 */
    global.close_timeout = porter_test_time_setting_ms(120000U);      // [状態] - close の期限を 120 秒とする。
    global.tcp_health_timeout = porter_test_time_setting_ms(120000U); // [状態] - 監視の期限を 120 秒とする。
    std::vector<uint16_t> ports;
    ASSERT_TRUE(allocateTestPorts(1U, ports)); // [状態確認] - allocateTestPorts() の戻り値が true であること。

    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    porter_test_tcp_peer peer(ports[0], 9361);

    // [状態] - 接続だけを受け付け、鍵の確立に応じない相手を用意する。
    // [状態確認] - peer.start_listening() の戻り値が true であること。
    ASSERT_TRUE(peer.start_listening(0));
    certificate_configuration sender_cfg(POTR_TYPE_TCP, 0, "server", "client", ports[0], 0U);
    potr_context *sender = nullptr;

    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender_cfg.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr,
                                         0U, nullptr, &sender, nullptr));

    // [状態] - 送信役が、鍵の確立の最初のデータを書き、相手の応答を待つまで待つ。
    // [状態確認] - peer.accept_connection() の戻り値が true であること。
    ASSERT_TRUE(peer.accept_connection(0));
    std::promise<int> first_result;
    std::future<int> first_sent = first_result.get_future();
    std::promise<int> close_result;
    std::future<int> closed = close_result.get_future();

    // Pre-Assert

    // Act
    // [手順] - 別のスレッドで送信し、続けて、受け付けられなくなるまで送信を繰り返す。
    std::thread sending(
        [sender, &first_result]
        {
            int send_ret = potr_service_send(sender, POTR_PEER_NA, "cert", 4U, 0, nullptr);
            first_result.set_value(send_ret);
            while (send_ret == POTR_ERR_DISCONNECTED)
            {
                send_ret = potr_service_send(sender, POTR_PEER_NA, "cert", 4U, 0, nullptr);
            }
        });
    const bool sent_in_time = first_sent.wait_for(std::chrono::seconds(20)) == std::future_status::ready;

    // [手順] - 送信を繰り返している間に、送信役を閉じる。
    std::thread closing([sender, &close_result] { close_result.set_value(potr_service_close(sender)); });
    const bool closed_in_time = closed.wait_for(std::chrono::seconds(20)) == std::future_status::ready;
    peer.stop(); // 戻らない場合も後始末を終えられるように、接続を切って待機を解く。
    sending.join();
    closing.join();

    // Assert
    EXPECT_TRUE(sent_in_time);   // [確認_異常系] - 送信が、鍵の確立の終わりを待たずに戻っていること。
    EXPECT_TRUE(closed_in_time); // [確認_正常系] - potr_service_close() が、期限を待たずに戻っていること。

    // [確認_異常系] - 送信の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, first_sent.get());

    // [確認_正常系] - potr_service_close() の戻り値が POTR_OK であること。(受け付けたデータがないことの確認)
    EXPECT_EQ(POTR_OK, closed.get());
}
