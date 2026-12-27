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
#include <porter/security/group_key.h>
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

// 認証に失敗した受信者が存在しても他の受信者へ配送できることの確認
TEST(certificateGroupTest, isolates_receiver_authentication_failure)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    auto global = global_configuration();
    std::vector<uint16_t> ports;
    // [状態] - 宛先、送信元、信頼しない受信者の返送用のポートを allocateTestPorts() で 3 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(3U, ports));
    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    certificate_configuration sender(POTR_TYPE_MULTICAST, 0, "server", "client", ports[0], ports[1]);
    certificate_configuration receiver(POTR_TYPE_MULTICAST, 0, "client", "server", ports[0], ports[1]);
    certificate_configuration untrusted(POTR_TYPE_MULTICAST, 0, "foreign", "server", ports[0], ports[1]);
    untrusted.definition.dst_port = ports[2];
    service_handle receiving;
    service_handle rejecting;
    service_handle sending;
    potr_context *rejected_context = nullptr;
    delivered.store(0U);
    // [状態確認] - 正規の受信者を開始する。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, receive_data, &receiving.value, nullptr));
    // [状態確認] - 別の返送用ポートから信頼しない証明書で認証する受信者を開始する。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &untrusted.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, receive_data, &rejecting.value, nullptr));
    // [状態確認] - 両受信者が認証を開始する送信者を開く。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         nullptr, &sending.value, nullptr));

    // Pre-Assert
    // Act
    bool actual_delivered = send_until_delivered(
        sending.value, 1U, std::chrono::seconds(10)); // [手順] - 不正な受信者の認証と並行してグループ DATA を送信する。
    // [状態確認] - 不正な受信者の鍵の状態を参照する。
    ASSERT_EQ(POTR_OK, potr_internal_handle_acquire(rejecting.value, &rejected_context));
    (void)cplat_local_lock_lock(rejected_context->certificate_mutex, cplat_timespan_infinity());
    int rejected_established = rejected_context->certificate.established;
    int rejected_group_key = rejected_context->group_keys.current.number;
    cplat_local_lock_unlock(rejected_context->certificate_mutex);
    potr_internal_handle_release(rejected_context);

    // Assert
    EXPECT_TRUE(actual_delivered);      // [確認_正常系] - 正規の受信者がグループ DATA を復号して受信すること。
    EXPECT_EQ(0, rejected_established); // [確認_異常系] - 不正な受信者の認証が確立しないこと。
    EXPECT_EQ(0, rejected_group_key);   // [確認_異常系] - 不正な受信者がグループ鍵を取得しないこと。
}

// グループ鍵を持たない受信者がハンドシェイクを再試行して KEY を取得することの確認
TEST(certificateGroupTest, retries_handshake_until_group_key_is_available)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    auto global = global_configuration();
    global.window_size = 128U;
    std::vector<uint16_t> ports;
    // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));
    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    certificate_configuration sender(POTR_TYPE_MULTICAST, 0, "server", "client", ports[0], ports[1]);
    certificate_configuration receiver(POTR_TYPE_MULTICAST, 0, "client", "server", ports[0], ports[1]);
    service_handle receiving;
    service_handle sending;
    potr_context *context = nullptr;
    delivered.store(0U);
    // [状態確認] - 受信者を開始する。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, receive_data, &receiving.value, nullptr));
    // [状態確認] - 送信者を開始する。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         nullptr, &sending.value, nullptr));
    // [状態確認] - グループ鍵を取得して DATA を受信する。
    ASSERT_TRUE(send_until_delivered(sending.value, 1U, std::chrono::seconds(10)));
    // [状態確認] - 受信者のグループ鍵を参照する。
    ASSERT_EQ(POTR_OK, potr_internal_handle_acquire(receiving.value, &context));
    (void)cplat_local_lock_lock(context->certificate_mutex, cplat_timespan_infinity());
    potr_internal_group_keys_clear(&context->group_keys); // [状態] - KEY が届かずグループ鍵を持たない状態にする。
    cplat_local_lock_unlock(context->certificate_mutex);
    potr_internal_handle_release(context);
    unsigned target = delivered.load() + 1U;

    // Pre-Assert
    // Act
    bool actual_delivered =
        send_until_delivered(sending.value, target,
                             std::chrono::seconds(10)); // [手順] - 周期的なハンドシェイクの再試行と KEY の再送を待つ。

    // Assert
    EXPECT_TRUE(actual_delivered); // [確認_正常系] - KEY を再取得して DATA の復号を再開すること。
}
