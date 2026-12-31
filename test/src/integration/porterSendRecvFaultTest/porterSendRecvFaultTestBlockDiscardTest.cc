#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <porter.h>
#include <porter_test_clock.h>
#include <porter_test_datagram_peer.h>
#include <porter_test_helper.h>
#include <cplat/crt/string.h>
#include <cstdint>
#include <string>
#include <vector>

using namespace testing;

namespace
{
constexpr int64_t kPackWaitMs = 300; /* メッセージをまとめるために待つ時間 */

/* 送信役から、待ち合わせを指定して 1 件を送る。 */
int send_text(potr_context *handle, const std::string &text)
{
    return potr_service_send(handle, POTR_PEER_NA, text.data(), text.size(), POTR_SEND_BLOCKING, nullptr);
}
} // namespace

// AC-15: 送信をまとめる待ちの間に送信役を閉塞すると、未送信のメッセージと再送の控えを捨て、すぐに解除した後も送らないことの確認
// potr-req: id=POTR-SESSION-FUNC-020; uuid=87986e22-1b50-40a7-8c12-591aaafbab2c
TEST(porterSendRecvFaultTestBlockDiscardTest, blocked_sender_discards_unsent_and_retained_messages)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    porter_test_clock clock;
    // [状態] - porter が読む単調時計と、条件変数の待機の時間切れを、テストから止められるようにする。
    clock.install(mock_cplat);
    clock.install_waits(mock_cplat);
    std::vector<uint16_t> ports;
    ASSERT_TRUE(allocateTestPorts(2U, ports)); // [状態確認] - allocateTestPorts() の戻り値が true であること。
    porter_test_datagram_peer peer;
    ASSERT_TRUE(peer.open(ports[0])); // [状態確認] - 受信役の代わりのソケットを開く戻り値が true であること。
    potr_global_config global = {};
    potr_service_def service = {};
    porter_test_init_global_time_settings(global);
    porter_test_init_service_time_settings(service);
    global.window_size = 16U;
    global.max_payload = 1376U;
    global.max_message_size = 8192U;
    global.send_queue_depth = 64U;
    service.service_id = 7504;
    service.type = POTR_TYPE_UNICAST;
    service.dst_port = ports[0];
    service.src_port = ports[1];
    service.pack_wait = porter_test_time_setting_ms(static_cast<uint64_t>(kPackWaitMs));
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");
    potr_context *sender = nullptr;

    // [状態] - メッセージをまとめるために 300 ミリ秒待つ、unicast の送信役を開く。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, nullptr,
                                         &sender, nullptr));

    // Pre-Assert

    // Act
    // [手順] - "first" を送り、届いた DATA の再送を求める。
    const int first_ret = send_text(sender, "first");
    const std::vector<uint8_t> first = peer.receiveData(10000);
    ASSERT_FALSE(first.empty()); // [状態確認] - "first" の DATA が届くこと。
    const bool first_nack = peer.sendNack(first);
    const std::vector<uint8_t> resent = peer.receiveData(10000);
    ASSERT_FALSE(resent.empty()); // [状態確認] - 閉塞の前の再送の要求では、DATA が届くこと。

    // [手順] - 閉塞の前に待ちが終わらないように時計を止めてから、"queued" を登録し、サービス全体を閉塞して、すぐに解除する。
    clock.stop();
    const int queued_ret = potr_service_send(sender, POTR_PEER_NA, "queued", 6U, 0, nullptr);
    const int block_ret = potr_service_block(sender, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const int unblock_ret = potr_service_unblock(sender, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);

    // [手順] - メッセージをまとめる待ちが終わるように時計を進めて動かし、"queued" の DATA を 700 ミリ秒待つ。
    clock.advance(kPackWaitMs);
    clock.resume();
    const std::vector<uint8_t> unsent = peer.receiveData(700);

    // [手順] - "first" の再送を改めて求め、DATA を 500 ミリ秒待つ。
    const bool second_nack = peer.sendNack(resent);
    const std::vector<uint8_t> retained = peer.receiveData(500);
    const int after_ret = send_text(sender, "after"); // [手順] - "after" を送る。
    const std::vector<uint8_t> after = peer.receiveData(10000);

    // Assert
    EXPECT_EQ(POTR_OK, first_ret);                  // [確認_正常系] - first_ret が POTR_OK であること。
    EXPECT_TRUE(first_nack);                        // [確認_正常系] - first_nack が true であること。
    EXPECT_EQ(POTR_OK, queued_ret);                 // [確認_正常系] - queued_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, block_ret);                  // [確認_正常系] - block_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, unblock_ret);                // [確認_正常系] - unblock_ret が POTR_OK であること。
    EXPECT_EQ(0U, unsent.size());                   // [確認_正常系] - "queued" の DATA が届かないこと。
    EXPECT_TRUE(second_nack);                       // [確認_正常系] - second_nack が true であること。
    EXPECT_EQ(0U, retained.size());                 // [確認_正常系] - "first" の DATA を再送しないこと。
    EXPECT_EQ(POTR_OK, after_ret);                  // [確認_正常系] - after_ret が POTR_OK であること。
    EXPECT_NE(0U, after.size());                    // [確認_正常系] - "after" の DATA が届くこと。

    // [確認_異常系] - "queued" を捨てたため、sender を閉じる戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, potr_service_close(sender));
}
