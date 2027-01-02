#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/utc_time.h>
#include <cplat/crt/stdlib.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet_seal.h>
#include "thread_recv_validate.h"
#include "potr_recv_thread.inject.h"
#include <cplat/net/byteorder.h>
#include <cstring>

using namespace testing;

// この PING はセッション識別子と時刻がすべて 0 のため、受信判定に使う項目だけを読み取る。
static int parse_ping(potr_packet *packet, const void *buf, size_t size)
{
    if (size < POTR_PACKET_HEADER_SIZE)
    {
        return POTR_ERR_PROTOCOL;
    }

    const auto *wire = static_cast<const uint8_t *>(buf);
    *packet = {};
    std::memcpy(&packet->flags, wire + POTR_PACKET_FLAGS_OFFSET, sizeof(packet->flags));
    std::memcpy(&packet->payload_size, wire + POTR_PACKET_PAYLOAD_SIZE_OFFSET, sizeof(packet->payload_size));
    std::memcpy(&packet->seq_num, wire + POTR_PKT_OFF_SEQ_NUM, sizeof(packet->seq_num));
    std::memcpy(&packet->tx_counter, wire + POTR_PKT_OFF_TX_COUNTER, sizeof(packet->tx_counter));
    packet->flags = cplat_ntoh16(packet->flags);
    packet->payload_size = cplat_ntoh16(packet->payload_size);
    packet->seq_num = cplat_ntoh32(packet->seq_num);
    packet->tx_counter = cplat_ntoh64(packet->tx_counter);
    packet->payload = wire + POTR_PACKET_HEADER_SIZE;

    return packet->flags == (POTR_FLAG_PING | POTR_FLAG_ENCRYPTED) &&
                   size == POTR_PACKET_HEADER_SIZE + packet->payload_size
               ? POTR_OK
               : POTR_ERR_PROTOCOL;
}

static void use_receive_dependencies(Mock_porter &mock_porter, const uint8_t *key)
{
    ON_CALL(mock_porter, potr_internal_packet_build_ping(_, _, _, _, _, _))
        .WillByDefault(
            [](potr_packet *packet, const potr_internal_packet_session_hdr *, uint32_t seq, uint32_t window_size,
               const uint8_t *health, uint16_t size)
            {
                *packet = {};
                packet->flags = cplat_hton16(POTR_FLAG_PING);
                packet->seq_num = cplat_hton32(seq);
                packet->ack_num = cplat_hton32(window_size);
                packet->payload = health;
                packet->payload_size = cplat_hton16(size);
                return POTR_OK;
            });
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _)).WillByDefault(parse_ping);
    ON_CALL(mock_porter, thread_recv_authenticate_packet(_, _, _, _, _))
        .WillByDefault(
            [key](potr_context *ctx, potr_packet *packet, const uint8_t *wire, const char *, int)
            { return potr_internal_packet_open(packet, wire, key, ctx->recv_crypto_buf, ctx->recv_payload_capacity); });
    ON_CALL(mock_porter, thread_recv_replay_packet(_, _, _))
        .WillByDefault([](potr_internal_replay_window *window, const potr_packet *packet, const uint8_t *)
                       { return potr_internal_replay_window_accept(window, packet); });
}

// 認証後のリプレイ破棄で経路と受信ウィンドウとセッションを変更しないことの確認
TEST(potrRecvThreadEmissionTest, replayed_tcp_ping_does_not_change_receive_state)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    ctx.service.encrypt_enabled = 1;
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.recv_window.base_seq = 17;
    ctx.recv_window.next_seq = 19;
    ctx.peer_session_known = 1;
    ctx.peer_session_id = 7;
    ctx.path_logical_alive[0] = 1;
    cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_UNDEFINED, CPLAT_MEMORY_ORDER_RELAXED);
    potr_internal_optional_monotonic_time_set(&ctx.tcp_last_ping_recv_at[0], cplat_monotonic_time{123, 0});
    uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
    use_receive_dependencies(mock_porter, key);
    uint8_t plaintext[64] = {};
    ctx.recv_crypto_buf = plaintext;
    ctx.recv_payload_capacity = sizeof(plaintext);
    uint8_t health[POTR_MAX_PATH] = {};
    uint8_t wire[128] = {};
    size_t wire_size = sizeof(wire);
    potr_packet packet = {};
    potr_internal_tx_session sender = {};
    potr_internal_packet_session_hdr identity = {};

    // [状態確認] - リプレイする PING を構築できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_ping(&packet, &identity, 55, 256U, health, sizeof(health)));

    // [状態確認] - PING の暗号化が成功すること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_seal(&sender, &packet, key, wire, &wire_size));

    // [状態確認] - 認証済み受信記録の準備に使うヘッダーを解析できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&packet, wire, wire_size));

    // [状態確認] - 同じ送出通番を受信済みとして記録できること。
    ASSERT_EQ(POTR_OK, potr_internal_replay_window_accept(&ctx.replay_window, &packet));
    potr_internal_replay_window before = ctx.replay_window;

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 経路の PING 状態を更新しないこと。
    EXPECT_CALL(mock_porter, thread_recv_set_path_ping_state(_, _)).Times(0);

    // [Pre-Assert確認_異常系] - セッション採用処理を行わないこと。
    EXPECT_CALL(mock_porter, thread_recv_session_adopt(_, _)).Times(0);

    // [Pre-Assert確認_異常系] - 受信ウィンドウへ投入しないこと。
    EXPECT_CALL(mock_porter, potr_internal_window_recv_push(_, _)).Times(0);

    // [Pre-Assert確認_異常系] - 経路の最終受信時刻を取得しないこと。
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_)).Times(0);

    // Act
    // [手順] - 受信済みの認証付き PING を再受信する。
    int actual_ret =
        test_tcp_handle_packet(&ctx, &slot, wire, static_cast<uint16_t>(wire_size - POTR_PACKET_HEADER_SIZE), 1U);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);           // [確認_正常系] - ストリームを切断せず破棄すること。
    EXPECT_EQ(17U, ctx.recv_window.base_seq); // [確認_異常系] - ウィンドウの先頭を変更しないこと。
    EXPECT_EQ(19U, ctx.recv_window.next_seq); // [確認_異常系] - 受信通番を変更しないこと。
    EXPECT_EQ(1, ctx.peer_session_known);     // [確認_異常系] - セッション追跡状態を変更しないこと。
    EXPECT_EQ(7U, ctx.peer_session_id);       // [確認_異常系] - 相手セッション識別子を変更しないこと。
    EXPECT_EQ(1, ctx.path_logical_alive[0]);  // [確認_異常系] - 論理経路状態を変更しないこと。

    // [確認_異常系] - 経路の PING 受信状態を変更しないこと。
    EXPECT_EQ(POTR_PING_STATE_UNDEFINED, cplat_atomic_load_u8(&ctx.path_ping_state[0], CPLAT_MEMORY_ORDER_RELAXED));

    // [確認_異常系] - &ctx.tcp_last_ping_recv_at[0] を指定した potr_internal_optional_monotonic_time_is_set() の戻り値が true であること。
    EXPECT_TRUE(potr_internal_optional_monotonic_time_is_set(&ctx.tcp_last_ping_recv_at[0]));

    // [確認_異常系] - ctx.tcp_last_ping_recv_at[0].value.tv_sec が 123 であること。
    EXPECT_EQ(123, ctx.tcp_last_ping_recv_at[0].value.tv_sec);
    EXPECT_EQ(0, ctx.tcp_last_ping_recv_at[0].value.tv_nsec); // [確認_異常系] - 最終受信時刻を変更しないこと。

    // [確認_異常系] - リプレイ窓を変更しないこと。
    EXPECT_EQ(0, std::memcmp(&before, &ctx.replay_window, sizeof(before)));
}

// 相手の FIN を処理した TCP の接続では FIN_ACK だけを処理し、新しい接続では PING と FIN も処理することの確認
// potr-req: id=POTR-MULTIPATH-FUNC-018; uuid=131e9afe-45fe-4487-ad32-0aebb2841df3
TEST(potrRecvThreadEmissionTest, finished_tcp_connection_handles_only_fin_ack)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    const uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    uint16_t flags = 0U;
    int rets[4] = {};
    slot.ctx = &ctx;
    slot.recv_window = &ctx.recv_window;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_TCP;
    ctx.tcp_finished_generation[0] = 5U; // [状態] - 経路 0 の世代 5 の接続で、相手の FIN を処理した状態にする。

    // [状態] - potr_internal_packet_parse() から、flags の種別のパケットと POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(
            [&flags](potr_packet *packet, Unused, Unused)
            {
                *packet = {};
                packet->flags = flags;
                packet->ack_num = 9U;
                return POTR_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - セッションを採用する thread_recv_session_adopt() が、新しい接続の FIN の 1 回だけ呼び出されること。
    // [Pre-Assert手順] - 0 を返す。
    EXPECT_CALL(mock_porter, thread_recv_session_adopt(&slot, _)).WillOnce(Return(0));

    // [Pre-Assert確認_正常系] - 確認の通番 9 の thread_recv_fin_on_ack() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_fin_on_ack(&ctx, 9U)).Times(1);

    // Act
    flags = POTR_FLAG_PING;
    rets[0] = test_tcp_handle_packet(&ctx, &slot, wire, 0U, 5U); // [手順] - 世代 5 の接続の PING を処理する。
    flags = POTR_FLAG_FIN;
    rets[1] = test_tcp_handle_packet(&ctx, &slot, wire, 0U, 5U); // [手順] - 世代 5 の接続の FIN を処理する。
    flags = POTR_FLAG_FIN_ACK;
    rets[2] = test_tcp_handle_packet(&ctx, &slot, wire, 0U, 5U); // [手順] - 世代 5 の接続の FIN_ACK を処理する。
    flags = POTR_FLAG_FIN;

    // [手順] - つなぎ直した世代 6 の接続の FIN を処理する。
    rets[3] = test_tcp_handle_packet(&ctx, &slot, wire, 0U, 6U);

    // Assert
    for (const int ret : rets)
    {
        EXPECT_EQ(POTR_OK, ret); // [確認_正常系 回数=4] - 接続を切らずに処理を終えること。
    }
}

// 片方向 UDP の複数返送元の通番を独立して記録することの確認
TEST(potrRecvThreadEmissionTest, one_way_udp_replay_records_are_per_return_session)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_context ctx = {};
    potr_packet packet = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    uint16_t encrypted = cplat_hton16(POTR_FLAG_ENCRYPTED);
    std::memcpy(wire + POTR_PACKET_FLAGS_OFFSET, &encrypted, sizeof(encrypted));
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.service.max_peers = 2;

    // [状態確認] - 受信者表のロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.callback_mutex));
    uint8_t request[POTR_NACK_PAYLOAD_SIZE] = {};
    nack_bitmap_set(request + POTR_NACK_OFF_BITMAP, 0U); // [状態] - 1 つの番号の再送を求める NACK を用意する。
    packet.flags = POTR_FLAG_NACK;
    packet.payload = request;
    packet.payload_size = POTR_NACK_PAYLOAD_SIZE;
    ctx.tx_session.next_counter_lo = 1U; // [状態] - NACK に載せる送出番号 0 を使用済みとする。
    int actual_ret[4] = {};

    // Pre-Assert
    // Act
    // [手順] - セッション識別子の異なる返送元から同じ通番を受信し、各返送元で再受信する。
    packet.session_id = 2;
    actual_ret[0] = test_check_service_replay(&ctx, &packet, wire);
    packet.session_id = 1;
    actual_ret[1] = test_check_service_replay(&ctx, &packet, wire);
    actual_ret[2] = test_check_service_replay(&ctx, &packet, wire);
    packet.session_id = 2;
    actual_ret[3] = test_check_service_replay(&ctx, &packet, wire);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret[0]);           // [確認_正常系] - 最初の返送元を受理すること。
    EXPECT_EQ(POTR_OK, actual_ret[1]);           // [確認_正常系] - 小さい識別子の別返送元も受理すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret[2]); // [確認_異常系] - 同じ返送元の重複を破棄すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret[3]); // [確認_異常系] - 先の返送元の重複も破棄すること。

    // Cleanup
    while (ctx.receivers != nullptr)
    {
        potr_internal_receiver *source = ctx.receivers;
        ctx.receivers = source->next;
        cplat_free(source);
    }

    delegate_real_cplat_local_lock_dispose(ctx.callback_mutex);
}

// グループ鍵で保護したパケットを、再送攻撃の検査に合格した場合だけ、認証に合格したものとして記録することの確認
// potr-req: id=POTR-SECURITY-FUNC-020; uuid=4d4c5eac-4047-4837-a347-5b8a7d9b7e27
TEST(potrRecvThreadEmissionTest, only_packet_passing_replay_check_is_noted_as_authenticated)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_packet packet = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.service.auth = POTR_AUTH_CERT;
    packet.flags = POTR_FLAG_PING | POTR_FLAG_ENCRYPTED;
    packet.key_number = 3U;
    packet.tx_counter = 5U;

    // [状態] - multicast の受信者が、番号 3 の鍵で保護した、送出番号 5 の PING を受け取る条件を用意する。
    // [状態] - リプレイの検査を、実際の窓で行うように既定動作を設定する。
    use_receive_dependencies(mock_porter, nullptr);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_certificate_note_group_key() が、番号 3 と合格を指定して 1 回だけ呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_certificate_note_group_key(&ctx, 3U, 1)).Times(1);

    // Act
    const int first_ret = test_check_service_replay(&ctx, &packet, wire); // [手順] - PING を受信する。

    // [手順] - 同じ PING を、もう一度受信する。
    const int replayed_ret = test_check_service_replay(&ctx, &packet, wire);

    // Assert
    EXPECT_EQ(POTR_OK, first_ret);              // [確認_正常系] - 1 回目を受理すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, replayed_ret); // [確認_異常系] - 2 回目を破棄すること。
}
