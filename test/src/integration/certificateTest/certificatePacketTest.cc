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

extern "C"
{
#include "../../../../prod/libsrc/porter/thread/thread_recv_validate.h"
}

// 相互認証の前には通常パケットと KEY が通信状態を変更しないことの確認
TEST(certificatePacketTest, preserves_state_before_authentication)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    std::vector<uint16_t> ports;
    // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));
    certificate_configuration configuration(POTR_TYPE_MULTICAST, 0, "client", "server", ports[0], ports[1]);
    potr_context context{};
    context.service = configuration.definition;
    context.global = global_configuration();
    context.role = POTR_ROLE_RECEIVER;
    context.n_path = 1;
    // [状態確認] - 通信状態の保護用ロックを用意する。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&context.callback_mutex));
    // [状態確認] - 認証情報を読み込み、ハンドシェイクは開始しない。
    ASSERT_EQ(POTR_OK, potr_internal_certificate_initialize(&context, &configuration.definition));
    std::array<uint8_t, POTR_PACKET_HEADER_SIZE> wire{};
    std::array<uint16_t, 7> flags{POTR_FLAG_DATA,   POTR_FLAG_PING, POTR_FLAG_REPORT, POTR_FLAG_NACK,
                                  POTR_FLAG_REJECT, POTR_FLAG_FIN,  POTR_FLAG_FIN_ACK};
    std::array<int, 7> results{};
    potr_packet packet{};
    cplat_ipv4_endpoint sender{};
    context.recv_window.next_seq = 81U;
    context.replay_window.highest = {0U, 91U};
    context.path_logical_alive[0] = 1;

    // Pre-Assert
    // Act
    for (size_t i = 0U; i < flags.size(); i++)
    {
        packet.flags = (uint16_t)(flags[i] | POTR_FLAG_ENCRYPTED);
        results[i] = thread_recv_authenticate_packet(
            &context, &packet, wire.data(), "test",
            0); // [手順 回数=7] - 相互認証の前に暗号化フラグ付きの通常パケットを入力する。
    }
    packet.flags = POTR_FLAG_KEY | POTR_FLAG_ENCRYPTED;
    (void)potr_internal_certificate_receive(&context, &packet, wire.data(), &sender,
                                            0); // [手順] - ハンドシェイク前に KEY を入力する。
    packet.flags = POTR_FLAG_DATA;
    int plaintext_result =
        thread_recv_authenticate_packet(&context, &packet, wire.data(), "test", 0); // [手順] - 平文の DATA を入力する。

    // Assert
    for (int result : results)
    {
        EXPECT_EQ(POTR_ERR_DISCONNECTED, result); // [確認_異常系 回数=7] - 未確立のパケットを拒否すること。
    }

    EXPECT_EQ(POTR_ERR_PROTOCOL, plaintext_result);   // [確認_異常系] - 証明書方式で平文を拒否すること。
    EXPECT_EQ(81U, context.recv_window.next_seq);     // [確認_異常系] - 受信ウィンドウを変更しないこと。
    EXPECT_EQ(0U, context.replay_window.highest.hi);  // [確認_異常系] - リプレイ窓の上位を変更しないこと。
    EXPECT_EQ(91U, context.replay_window.highest.lo); // [確認_異常系] - リプレイ窓の下位を変更しないこと。
    EXPECT_EQ(1, context.path_logical_alive[0]);      // [確認_異常系] - 経路状態を変更しないこと。
    EXPECT_EQ(0, context.peer_session_known);         // [確認_異常系] - 相手セッションを採用しないこと。
    EXPECT_EQ(0U, context.group_keys.current.number); // [確認_異常系] - KEY を採用しないこと。

    // Cleanup
    potr_internal_certificate_dispose(&context);
    cplat_local_lock_dispose(context.callback_mutex);
}

// 事前共有鍵方式では証明書方式の制御パケットを処理しないことの確認
TEST(certificatePacketTest, pre_shared_key_rejects_certificate_control_packets)
{
    // Arrange
    potr_context context{};
    context.n_path = 1;
    potr_packet packet{};
    cplat_ipv4_endpoint sender{};
    std::array<uint8_t, POTR_PACKET_HEADER_SIZE> wire{};

    // Pre-Assert
    // Act
    packet.flags = POTR_FLAG_HANDSHAKE;
    int handshake_result = potr_internal_certificate_receive(&context, &packet, wire.data(), &sender,
                                                             0); // [手順] - 事前共有鍵方式へ HANDSHAKE を入力する。
    packet.flags = POTR_FLAG_KEY | POTR_FLAG_ENCRYPTED;
    int key_result = potr_internal_certificate_receive(&context, &packet, wire.data(), &sender,
                                                       0); // [手順] - 事前共有鍵方式へ KEY を入力する。

    // Assert
    EXPECT_EQ(POTR_OK, handshake_result);            // [確認_異常系] - HANDSHAKE を通常受信へ渡さず消費すること。
    EXPECT_EQ(POTR_OK, key_result);                  // [確認_異常系] - KEY を通常受信へ渡さず消費すること。
    EXPECT_EQ(nullptr, context.certificate.session); // [確認_異常系] - 認証セッションを作らないこと。
    EXPECT_EQ(0, context.peer_session_known);        // [確認_異常系] - 相手セッションを変更しないこと。
}

// 証明書方式の multicast で監視対象の一覧をグループ鍵で封緘・検証して受理し、別のグループ鍵の一覧を破棄することの確認
TEST(certificatePacketTest, monitor_list_sealed_with_group_key_is_verified_and_wrong_key_is_rejected)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    potr_context sender_ctx{};
    potr_context wrong_sender_ctx{};
    potr_context receiver_ctx{};
    potr_internal_receiver sender_receiver{};
    potr_internal_receiver wrong_sender_receiver{};
    std::array<uint8_t, POTR_CRYPTO_KEY_SIZE> group_key{};
    std::array<uint8_t, POTR_CRYPTO_KEY_SIZE> wrong_group_key{};
    group_key.fill(0x5AU);
    wrong_group_key.fill(0xA5U);
    constexpr int64_t kServiceId = 41;
    constexpr int64_t kSenderSec = 500;
    constexpr int32_t kSenderNsec = 100;
    constexpr uint32_t kSenderSessionId = 1001U;
    constexpr int64_t kReceiverSec = 600;
    constexpr int32_t kReceiverNsec = 200;
    constexpr uint32_t kReceiverSessionId = 2002U;
    sender_ctx.service.type = POTR_TYPE_MULTICAST;
    sender_ctx.service.auth = POTR_AUTH_CERT;
    sender_ctx.service.service_id = kServiceId;
    sender_ctx.role = POTR_ROLE_SENDER;
    sender_ctx.n_path = 1;
    sender_ctx.session_id = kSenderSessionId;
    sender_ctx.session_ts.tv_sec = kSenderSec;
    sender_ctx.session_ts.tv_nsec = kSenderNsec;
    sender_ctx.group_keys.current.number = 1U;
    std::memcpy(sender_ctx.group_keys.current.secret, group_key.data(), POTR_CRYPTO_KEY_SIZE);
    sender_receiver.certificate.established = 1;
    sender_ctx.receivers = &sender_receiver;
    potr_internal_tx_session_init(&sender_ctx.tx_session);
    // [状態確認] - 正しい送信者の証明書保護ロックを生成できること。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&sender_ctx.certificate_mutex));
    // [状態確認] - 正しい送信者の状態保護ロックを生成できること。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&sender_ctx.callback_mutex));

    wrong_sender_ctx.service.type = POTR_TYPE_MULTICAST;
    wrong_sender_ctx.service.auth = POTR_AUTH_CERT;
    wrong_sender_ctx.service.service_id = kServiceId;
    wrong_sender_ctx.role = POTR_ROLE_SENDER;
    wrong_sender_ctx.n_path = 1;
    wrong_sender_ctx.session_id = kSenderSessionId;
    wrong_sender_ctx.session_ts.tv_sec = kSenderSec;
    wrong_sender_ctx.session_ts.tv_nsec = kSenderNsec;
    wrong_sender_ctx.group_keys.current.number = 1U;
    std::memcpy(wrong_sender_ctx.group_keys.current.secret, wrong_group_key.data(), POTR_CRYPTO_KEY_SIZE);
    wrong_sender_receiver.certificate.established = 1;
    wrong_sender_ctx.receivers = &wrong_sender_receiver;
    potr_internal_tx_session_init(&wrong_sender_ctx.tx_session);
    // [状態確認] - 別鍵の送信者の証明書保護ロックを生成できること。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&wrong_sender_ctx.certificate_mutex));
    // [状態確認] - 別鍵の送信者の状態保護ロックを生成できること。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&wrong_sender_ctx.callback_mutex));

    std::array<uint8_t, POTR_FLOW_CONTROL_MONITOR_PAYLOAD_MAX + POTR_CRYPTO_TAG_SIZE> recv_crypto_buf{};
    receiver_ctx.service.type = POTR_TYPE_MULTICAST;
    receiver_ctx.service.auth = POTR_AUTH_CERT;
    receiver_ctx.service.service_id = kServiceId;
    receiver_ctx.role = POTR_ROLE_RECEIVER;
    receiver_ctx.n_path = 1;
    receiver_ctx.session_id = kReceiverSessionId;
    receiver_ctx.session_ts.tv_sec = kReceiverSec;
    receiver_ctx.session_ts.tv_nsec = kReceiverNsec;
    receiver_ctx.peer_session_known = 1;
    receiver_ctx.peer_session_id = kSenderSessionId;
    receiver_ctx.peer_session_ts.tv_sec = kSenderSec;
    receiver_ctx.peer_session_ts.tv_nsec = kSenderNsec;
    receiver_ctx.group_keys.current.number = 1U;
    std::memcpy(receiver_ctx.group_keys.current.secret, group_key.data(), POTR_CRYPTO_KEY_SIZE);
    receiver_ctx.certificate.established = 1;
    receiver_ctx.certificate.peer_known = 1;
    {
        uint64_t sec_val = (uint64_t)kSenderSec;
        uint64_t nsec_val = (uint64_t)kSenderNsec;
        const size_t kSecLastIndex = POTR_IDENTITY_UTC_SEC_SIZE - 1U;
        const size_t kNsecLastIndex = POTR_IDENTITY_UTC_NSEC_SIZE - 1U;
        for (size_t i = 0U; i < POTR_IDENTITY_UTC_SEC_SIZE; i++)
        {
            receiver_ctx.certificate.peer_identity[POTR_IDENTITY_UTC_SEC_OFF + i] =
                (uint8_t)(sec_val >> ((kSecLastIndex - i) * 8U));
        }
        for (size_t i = 0U; i < POTR_IDENTITY_UTC_NSEC_SIZE; i++)
        {
            receiver_ctx.certificate.peer_identity[POTR_IDENTITY_UTC_NSEC_OFF + i] =
                (uint8_t)(nsec_val >> ((kNsecLastIndex - i) * 8U));
        }
        uint32_t sid_be = cplat_hton32(kSenderSessionId);
        std::memcpy(receiver_ctx.certificate.peer_identity + POTR_IDENTITY_ID_OFF, &sid_be, sizeof(sid_be));
    }
    receiver_ctx.recv_crypto_buf = recv_crypto_buf.data();
    receiver_ctx.recv_payload_capacity = static_cast<uint16_t>(recv_crypto_buf.size());
    receiver_ctx.global.max_payload = 100U;
    receiver_ctx.flow_control_config.capacity = 1000U;
    receiver_ctx.flow_control_config.suppress_percent = 80U;
    receiver_ctx.flow_control_config.resume_percent = 60U;
    receiver_ctx.flow_control_config.request_interval = cplat_timespan{0, 200000000};
    receiver_ctx.flow_control_config.request_lifetime = cplat_timespan{1, 0};
    // [状態確認] - 受信者の証明書保護ロックを生成できること。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&receiver_ctx.certificate_mutex));
    // [状態確認] - 受信者の状態保護ロックを生成できること。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&receiver_ctx.callback_mutex));
    // [状態確認] - 受信者のフロー制御資源を開始できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&receiver_ctx));

    potr_internal_packet_session_hdr sender_hdr{};
    sender_hdr.service_id = kServiceId;
    sender_hdr.session_tv_sec = kSenderSec;
    sender_hdr.session_tv_nsec = kSenderNsec;
    sender_hdr.session_id = kSenderSessionId;
    potr_internal_packet_session_hdr receiver_entry{};
    receiver_entry.service_id = kServiceId;
    receiver_entry.session_tv_sec = kReceiverSec;
    receiver_entry.session_tv_nsec = kReceiverNsec;
    receiver_entry.session_id = kReceiverSessionId;
    std::array<uint8_t, POTR_FLOW_CONTROL_MONITOR_PAYLOAD_MAX> payload_buf{};
    potr_packet list_pkt{};
    // [状態確認] - 受信者自身を含む監視対象の一覧パケットを組み立てられること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_flow_control_list(&list_pkt, &sender_hdr, payload_buf.data(),
                                                                    &receiver_entry, 1U));
    std::array<uint8_t, POTR_PACKET_HEADER_SIZE + POTR_FLOW_CONTROL_MONITOR_PAYLOAD_MAX + POTR_CRYPTO_TAG_SIZE>
        wrong_wire{};
    std::array<uint8_t, POTR_PACKET_HEADER_SIZE + POTR_FLOW_CONTROL_MONITOR_PAYLOAD_MAX + POTR_CRYPTO_TAG_SIZE>
        valid_wire{};
    size_t wrong_wire_len = wrong_wire.size();
    size_t valid_wire_len = valid_wire.size();
    potr_packet parsed_wrong{};
    potr_packet parsed_valid{};
    // [状態] - 証明書方式 multicast で同じグループ鍵を持つ送信者・受信者と、別のグループ鍵を持つ送信者を用意する。

    // Pre-Assert
    // Act
    int actual_wrong_seal = potr_internal_packet_seal_for_context(&wrong_sender_ctx, &wrong_sender_ctx.tx_session,
                                                                  &list_pkt, wrong_wire.data(), &wrong_wire_len);
    // [状態確認] - 別のグループ鍵で封緘したパケットを解析できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&parsed_wrong, wrong_wire.data(), wrong_wire_len));
    int actual_wrong_auth = thread_recv_authenticate_packet(&receiver_ctx, &parsed_wrong, wrong_wire.data(), "test", 0);
    if (actual_wrong_auth == POTR_OK)
    {
        potr_internal_flow_control_on_packet(&receiver_ctx, nullptr, &parsed_wrong);
    }
    int monitored_after_wrong = receiver_ctx.flow_monitored;
    // [手順] - 別のグループ鍵で封緘した監視対象の一覧を受信者で検証する。

    int actual_valid_seal = potr_internal_packet_seal_for_context(&sender_ctx, &sender_ctx.tx_session, &list_pkt,
                                                                  valid_wire.data(), &valid_wire_len);
    // [状態確認] - 正しいグループ鍵で封緘したパケットを解析できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&parsed_valid, valid_wire.data(), valid_wire_len));
    int actual_valid_auth = thread_recv_authenticate_packet(&receiver_ctx, &parsed_valid, valid_wire.data(), "test", 0);
    if (actual_valid_auth == POTR_OK)
    {
        potr_internal_flow_control_on_packet(&receiver_ctx, nullptr, &parsed_valid);
    }
    int monitored_after_valid = receiver_ctx.flow_monitored;
    // [手順] - 正しいグループ鍵で封緘した監視対象の一覧を受信者で検証し、受理させる。

    // Assert
    EXPECT_EQ(POTR_OK, actual_wrong_seal); // [確認_正常系] - 別のグループ鍵でも封緘自体は成功すること。
    // [確認_異常系] - 別のグループ鍵で封緘した監視対象の一覧は検証に失敗して破棄されること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_wrong_auth);
    EXPECT_EQ(0, monitored_after_wrong);   // [確認_異常系] - 検証失敗の一覧では監視対象として受理されないこと。
    EXPECT_EQ(POTR_OK, actual_valid_seal); // [確認_正常系] - 正しいグループ鍵で監視対象の一覧を封緘できること。
    EXPECT_EQ(POTR_OK, actual_valid_auth); // [確認_正常系] - 正しいグループ鍵で監視対象の一覧の検証に成功すること。
    // [確認_正常系] - 復号後に POTR_FLAG_ENCRYPTED が外れ、POTR_FLAG_FLOW_CONTROL が残ること。
    EXPECT_EQ((uint16_t)POTR_FLAG_FLOW_CONTROL, parsed_valid.flags);
    // [確認_正常系] - 検証に成功した監視対象の一覧を受理し、監視対象として登録されること。
    EXPECT_EQ(1, monitored_after_valid);

    // Cleanup
    potr_internal_flow_control_stop(&receiver_ctx);
    cplat_local_lock_dispose(receiver_ctx.callback_mutex);
    cplat_local_lock_dispose(receiver_ctx.certificate_mutex);
    cplat_local_lock_dispose(wrong_sender_ctx.callback_mutex);
    cplat_local_lock_dispose(wrong_sender_ctx.certificate_mutex);
    cplat_local_lock_dispose(sender_ctx.callback_mutex);
    cplat_local_lock_dispose(sender_ctx.certificate_mutex);
}
