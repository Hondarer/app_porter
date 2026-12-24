/**
 *******************************************************************************
 *  @file           certificateTest.cc
 *  @brief          証明書方式のハンドシェイクの出力の失敗の診断と、クライアントの再試行と DTLS の再送の出力を確認します。
 *
 *  認証の処理は mock_porter の mock で置き換え、cplat_malloc の失敗で出力の失敗を起こします。
 *  再試行と再送の出力は、新しい試行の作成 (potr_internal_auth_session_create) と古い試行の再送
 *  (potr_internal_auth_session_handle_timeout) の呼び出しで判定します。
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>

#include <mock_cplat.h>
#include <mock_porter.h>
#include <cplat/net/byteorder.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/potr_context.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/receiver_report.h>
#include <porter/security/certificate.h>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace testing;

namespace
{
/** ミリ秒単位のテスト値を正規化済み時間幅へ変換します。 */
cplat_timespan timespan_ms(uint32_t milliseconds)
{
    cplat_timespan value;
    value.tv_sec = (int64_t)(milliseconds / 1000U);
    value.tv_nsec = (int64_t)(milliseconds % 1000U) * 1000000;
    return value;
}

/** ミリ秒単位のテスト値を単調時刻へ変換します。 */
bool same_time(cplat_monotonic_time left, cplat_monotonic_time right)
{
    return left.tv_sec == right.tv_sec && left.tv_nsec == right.tv_nsec;
}

cplat_monotonic_time monotonic_ms(uint32_t milliseconds)
{
    cplat_monotonic_time value;
    value.tv_sec = (int64_t)(milliseconds / 1000U);
    value.tv_nsec = (int64_t)(milliseconds % 1000U) * 1000000;
    return value;
}

/** テストの最大ペイロード長 [byte]。出力レコードの確保の大きさとして照合する。 */
constexpr uint16_t kMaxPayload = 1376U;

/** 認証セッションの代わりに渡す値。mock だけが受け取り、参照しない。 */
potr_internal_auth_session *const kFakeSession = reinterpret_cast<potr_internal_auth_session *>(0x1000);

/** 再試行で作成する新しい認証セッションの代わりに渡す値。mock だけが受け取り、参照しない。 */
potr_internal_auth_session *const kNewSession = reinterpret_cast<potr_internal_auth_session *>(0x2000);
} // namespace

class certificateTest : public Test
{
  protected:
    // [サブ手順 名前=certificateTest.SetUp]
    void SetUp() override
    {
        ctx = static_cast<potr_context *>(std::calloc(1U, sizeof(potr_context)));
        ASSERT_NE(nullptr, ctx); // [状態確認] - コンテキストを確保できること。
        ctx->service.auth = POTR_AUTH_CERT;
        ctx->service.service_id = 42;
        ctx->global.max_payload = kMaxPayload;
        ctx->recv_payload_capacity = kMaxPayload;
        ctx->n_path = 1;
        ctx->sock[0] = CPLAT_INVALID_SOCKET;
        // [状態] - 証明書方式、サービス ID 42、最大ペイロード長 1376、経路 1 本のコンテキストを用意する。
        // [状態確認] - certificate_mutex を作成できること。
        ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx->certificate_mutex));
        // [状態確認] - callback_mutex を作成できること。
        ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx->callback_mutex));
    }
    // [サブ手順終了]

    // [サブ手順 名前=certificateTest.TearDown]
    void TearDown() override
    {
        if (ctx == nullptr)
        {
            return;
        }

        while (ctx->receivers != nullptr)
        {
            potr_internal_receiver *receiver = ctx->receivers;

            ctx->receivers = receiver->next;
            potr_internal_certificate_state_dispose(&receiver->certificate);
            cplat_free(receiver);
        }
        potr_internal_certificate_state_dispose(&ctx->certificate);
        cplat_local_lock_dispose(ctx->callback_mutex);
        cplat_local_lock_dispose(ctx->certificate_mutex);
        std::free(ctx);
        ctx = nullptr;
        // [手順] - 受信者の管理表、認証の状態、ロック、コンテキストを破棄する。
    }
    // [サブ手順終了]

    // [サブ手順 名前=certificateTest.PrepareClient]
    void PrepareClient(Mock_porter &mock_porter, uint32_t retry_interval_ms)
    {
        ctx->service.type = POTR_TYPE_UNICAST;
        ctx->role = POTR_ROLE_RECEIVER;
        ctx->health_interval.value = timespan_ms(retry_interval_ms);
        ctx->health_interval.control = POTR_TIME_CONTROL_VALUE;
        // [状態] - 片方向 UDP の受信者 (クライアント側) で、再試行の周期を retry_interval_ms とする条件を用意する。
        // [状態] - potr_internal_auth_session_create() から新しい認証セッションを返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
            .WillByDefault(DoAll(SetArgPointee<3>(kNewSession), Return(POTR_OK)));
        // [状態] - potr_internal_auth_session_receive() から認証の進行中を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _))
            .WillByDefault(DoAll(SetArgPointee<3>(POTR_INTERNAL_AUTH_STATE_IN_PROGRESS), Return(POTR_OK)));
        // [状態] - potr_internal_auth_session_handle_timeout() から認証の進行中を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_auth_session_handle_timeout(_, _))
            .WillByDefault(DoAll(SetArgPointee<1>(POTR_INTERNAL_AUTH_STATE_IN_PROGRESS), Return(POTR_OK)));
        // [状態] - potr_internal_auth_session_take_output() から出力なし (0 byte) を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_auth_session_take_output(_, _, _, _))
            .WillByDefault(DoAll(SetArgPointee<3>(0U), Return(POTR_OK)));
    }
    // [サブ手順終了]

    potr_context *ctx = nullptr;
};

// 受信したハンドシェイクの出力の確保に失敗した場合に、WARNING のトレースを 1 回出すことの確認 (P-022)
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, receive_warns_when_handshake_output_fails)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const uint8_t payload[] = {22U, 1U, 2U, 3U};
    const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
    cplat_ipv4_endpoint sender = {};
    potr_packet packet = {};
    ctx->service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx->role = POTR_ROLE_RECEIVER;
    packet.service_id = 42;
    packet.flags = POTR_FLAG_HANDSHAKE;
    packet.payload = payload;
    packet.payload_size = (uint16_t)sizeof(payload);
    sender.address = 0x0100007FU;
    sender.port = 0x3930U;
    // [状態] - 双方向 UDP の受信者 (サーバー側) が、最初のハンドシェイクを受信する条件を用意する。
    // [状態] - potr_internal_auth_session_create() から認証セッションを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(kFakeSession), Return(POTR_OK)));
    // [状態] - potr_internal_auth_session_receive() から認証の進行中を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(POTR_INTERNAL_AUTH_STATE_IN_PROGRESS), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_malloc() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_malloc(_)).Times(AnyNumber());
    // [Pre-Assert確認_異常系] - 出力レコードの確保 (最大ペイロード長) が 1 回呼ばれること。
    // [Pre-Assert手順] - nullptr を返す。
    EXPECT_CALL(mock_cplat, cplat_malloc(kMaxPayload)).WillOnce(Return(nullptr));
    // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("handshake output failed")))
        .Times(1); // [Pre-Assert確認_異常系] - WARNING と出力の失敗を示す文字列でトレースが 1 回出力されること。

    // Act
    int actual_ret = potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);
    // [手順] - potr_internal_certificate_receive() でハンドシェイクを処理する。

    // Assert
    // [確認_異常系] - 出力の失敗でも potr_internal_certificate_receive() が POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, actual_ret);
}
// [サブ手順参照 名前=certificateTest.TearDown]

// N:1 モードで遅いピアとして拒否中のセッションからの HANDSHAKE を破棄し、認証開始・ピア生成・応答を行わないことの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, receive_drops_handshake_from_rejected_slow_peer_in_n1)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const uint8_t payload[] = {22U, 1U, 2U, 3U};
    const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
    cplat_ipv4_endpoint sender = {};
    potr_packet packet = {};
    ctx->service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx->role = POTR_ROLE_RECEIVER;
    ctx->is_multi_peer = 1;
    ctx->max_peers = 4;
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx->peers_mutex)); // [状態確認] - peers_mutex を作成できること。
    packet.service_id = 42;
    packet.session_id = 909U;
    packet.session_tv_sec = 700;
    packet.session_tv_nsec = 800;
    packet.flags = POTR_FLAG_HANDSHAKE;
    packet.payload = payload;
    packet.payload_size = (uint16_t)sizeof(payload);
    sender.address = 0x0100007FU;
    sender.port = 0x3930U;
    // [状態] - 証明書方式の N:1 サーバーで、拒否中の未知セッション (909, 700.800) から HANDSHAKE を受信する条件を用意する。
    // [状態] - cplat_monotonic_time_now() から、1500 [ms] の単調時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = monotonic_ms(1500U);
                return CPLAT_OK;
            });
    // [状態] - potr_internal_peer_find_by_session() から nullptr を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_find_by_session(ctx, 909U, _)).WillByDefault(Return(nullptr));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 未知のピアのハンドシェイクで遅いピア拒否の照合が行われること。
    // [Pre-Assert手順] - potr_internal_flow_control_slow_peer_rejected_locked() から、渡された現在時刻が 1500 [ms] であることを確かめて 1 を返す。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_slow_peer_rejected_locked(ctx, 909U, _, _))
        .Times(1)
        .WillOnce(
            [](potr_context *, uint32_t, const cplat_utc_time *, cplat_monotonic_time now)
            {
                EXPECT_TRUE(same_time(monotonic_ms(1500U), now));
                return 1;
            });
    // [Pre-Assert確認_正常系] - 拒否期間内は認証セッションを開始しないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 拒否期間内は新しいピアを作成しないこと。
    EXPECT_CALL(mock_porter, potr_internal_peer_create(_, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 拒否期間内は応答パケットを送出しないこと。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _)).Times(0);

    // Act
    int actual_ret = potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);
    // [手順] - potr_internal_certificate_receive() で拒否中のセッションの HANDSHAKE を処理する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);     // [確認_正常系] - パケットを消費 (破棄) して POTR_OK を返すこと。
    EXPECT_EQ(nullptr, ctx->receivers); // [確認_正常系] - 受信者 (ハンドシェイク状態) を作成しないこと。
    cplat_local_lock_dispose(ctx->peers_mutex);
    ctx->peers_mutex = nullptr;
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 認証の失敗でセッションを破棄した後の出力 (POTR_ERR_DISCONNECTED) では、出力の失敗の WARNING を出さないことの確認 (P-022)
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, receive_does_not_warn_when_session_is_disconnected)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const uint8_t payload[] = {22U, 1U, 2U, 3U};
    const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
    cplat_ipv4_endpoint sender = {};
    potr_packet packet = {};
    ctx->service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx->role = POTR_ROLE_RECEIVER;
    packet.service_id = 42;
    packet.flags = POTR_FLAG_HANDSHAKE;
    packet.payload = payload;
    packet.payload_size = (uint16_t)sizeof(payload);
    sender.address = 0x0100007FU;
    sender.port = 0x3930U;
    // [状態] - 双方向 UDP の受信者 (サーバー側) が、最初のハンドシェイクを受信する条件を用意する。
    // [状態] - potr_internal_auth_session_create() から認証セッションを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(kFakeSession), Return(POTR_OK)));
    // [状態] - potr_internal_auth_session_receive() から認証の失敗を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(POTR_INTERNAL_AUTH_STATE_FAILED), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_malloc() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_malloc(_)).Times(AnyNumber());
    // [Pre-Assert確認_異常系] - セッションの破棄後は出力レコードを確保しないこと。
    EXPECT_CALL(mock_cplat, cplat_malloc(kMaxPayload)).Times(0);
    // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("authentication failed")))
        .Times(1); // [Pre-Assert確認_異常系] - 認証の失敗の WARNING が 1 回出力されること。
    // [Pre-Assert確認_異常系] - 出力の失敗の WARNING を出力しないこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, HasSubstr("handshake output failed"))).Times(0);

    // Act
    int actual_ret = potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);
    // [手順] - potr_internal_certificate_receive() で認証に失敗するハンドシェイクを処理する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_異常系] - potr_internal_certificate_receive() が POTR_OK を返すこと。
    EXPECT_EQ(nullptr, ctx->certificate.session); // [確認_異常系] - 認証セッションが破棄されていること。
}
// [サブ手順参照 名前=certificateTest.TearDown]

// マルチキャストの送信者でグループ鍵の送出の確保に失敗した場合に、WARNING のトレースを 1 回出すことの確認 (P-023)
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, receive_warns_when_group_key_send_fails)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const uint8_t payload[] = {22U, 1U, 2U, 3U};
    const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
    cplat_ipv4_endpoint sender = {};
    potr_packet packet = {};
    ctx->service.type = POTR_TYPE_MULTICAST;
    ctx->role = POTR_ROLE_SENDER;
    packet.service_id = 42;
    packet.flags = POTR_FLAG_HANDSHAKE;
    packet.payload = payload;
    packet.payload_size = (uint16_t)sizeof(payload);
    sender.address = 0x0100007FU;
    sender.port = 0x3930U;
    // [状態] - マルチキャストの送信者 (サーバー側) が、受信者からハンドシェイクを受信する条件を用意する。
    // [状態] - potr_internal_auth_session_create() から認証セッションを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(kFakeSession), Return(POTR_OK)));
    // [状態] - potr_internal_auth_session_receive() から認証の確立を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(POTR_INTERNAL_AUTH_STATE_ESTABLISHED), Return(POTR_OK)));
    // [状態] - potr_internal_auth_session_export_keys() から鍵の導出の成功を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_export_keys(_, _, _, _, _)).WillByDefault(Return(POTR_OK));
    // [状態] - potr_internal_auth_session_take_output() から出力なし (0 byte) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_take_output(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(0U), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_malloc() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_malloc(_)).Times(AnyNumber());
    // [Pre-Assert確認_異常系] - グループ鍵の送出のパケットの確保が 1 回呼ばれること。
    // [Pre-Assert手順] - nullptr を返す。
    EXPECT_CALL(mock_cplat, cplat_malloc(POTR_PACKET_HEADER_SIZE + kMaxPayload)).WillOnce(Return(nullptr));
    // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    // [Pre-Assert確認_異常系] - WARNING とグループ鍵の送出の失敗を示す文字列でトレースが 1 回出力されること。
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("group key send failed")))
        .Times(1);

    // Act
    int actual_ret = potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);
    // [手順] - potr_internal_certificate_receive() で認証を確立するハンドシェイクを処理する。

    // Assert
    // [確認_異常系] - 送出の失敗でも potr_internal_certificate_receive() が POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, actual_ret);
    ASSERT_NE(nullptr, ctx->receivers); // [状態確認] - 受信者の管理エントリが作成されていること。
    // [確認_異常系] - 受信者との認証は確立した状態のままであること。
    EXPECT_NE(0, ctx->receivers->certificate.established);
}
// [サブ手順参照 名前=certificateTest.TearDown]

// DTLS の再送の出力の確保に失敗した場合に、WARNING のトレースを 1 回出すことの確認 (P-024)
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, tick_warns_when_retransmission_output_fails)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ctx->service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx->role = POTR_ROLE_RECEIVER;
    ctx->certificate.session = kFakeSession;
    // [状態] - 双方向 UDP の受信者 (サーバー側) が、認証の進行中のセッションを持つ状態を用意する。
    // [状態] - potr_internal_auth_session_get_timeout() から再送の期限の到来 (残り 0 [ms]) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(1), SetArgPointee<2>(cplat_timespan_zero()), Return(POTR_OK)));
    // [状態] - potr_internal_auth_session_handle_timeout() から認証の進行中を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_handle_timeout(_, _))
        .WillByDefault(DoAll(SetArgPointee<1>(POTR_INTERNAL_AUTH_STATE_IN_PROGRESS), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_malloc() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_malloc(_)).Times(AnyNumber());
    // [Pre-Assert確認_異常系] - 再送の出力レコードの確保が 1 回呼ばれること。
    // [Pre-Assert手順] - nullptr を返す。
    EXPECT_CALL(mock_cplat, cplat_malloc(kMaxPayload)).WillOnce(Return(nullptr));
    // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("handshake output failed")))
        .Times(1); // [Pre-Assert確認_異常系] - WARNING と出力の失敗を示す文字列でトレースが 1 回出力されること。

    // Act
    potr_internal_certificate_tick(
        ctx, monotonic_ms(1000U)); // [手順] - potr_internal_certificate_tick() で再送の期限を処理する。

    // Assert
    EXPECT_EQ(kFakeSession, ctx->certificate.session); // [確認_異常系] - 出力の失敗では認証セッションを破棄しないこと。
    EXPECT_NE(0, ctx->certificate.retransmitted);      // [確認_異常系] - 再送を試みた状態が記録されていること。
}
// [サブ手順参照 名前=certificateTest.TearDown]

// クライアントの最初の送出の確保に失敗した場合に、WARNING のトレースを 1 回出すことの確認 (P-025)
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, tick_warns_when_client_first_output_fails)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ctx->service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx->role = POTR_ROLE_SENDER;
    // [状態] - 双方向 UDP の送信者 (クライアント側) が、認証セッションを持たない状態を用意する。
    // [状態] - potr_internal_auth_session_create() から認証セッションを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(kFakeSession), Return(POTR_OK)));
    // [状態] - potr_internal_auth_session_receive() から認証の進行中を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(POTR_INTERNAL_AUTH_STATE_IN_PROGRESS), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - クライアントの役割で認証セッションを 1 回作成すること。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, POTR_INTERNAL_AUTH_ROLE_CLIENT, _, _)).Times(1);
    // [Pre-Assert確認_異常系] - cplat_malloc() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_malloc(_)).Times(AnyNumber());
    // [Pre-Assert確認_異常系] - 最初の送出の出力レコードの確保が 1 回呼ばれること。
    // [Pre-Assert手順] - nullptr を返す。
    EXPECT_CALL(mock_cplat, cplat_malloc(kMaxPayload)).WillOnce(Return(nullptr));
    // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("handshake output failed")))
        .Times(1); // [Pre-Assert確認_異常系] - WARNING と出力の失敗を示す文字列でトレースが 1 回出力されること。

    // Act
    potr_internal_certificate_tick(
        ctx, monotonic_ms(1000U)); // [手順] - potr_internal_certificate_tick() でクライアントの再試行を処理する。

    // Assert
    // [確認_異常系] - 出力の失敗では作成した認証セッションを破棄しないこと。
    EXPECT_EQ(kFakeSession, ctx->certificate.session);
}
// [サブ手順参照 名前=certificateTest.TearDown]

// DTLS の再送の期限と再試行の周期 (DTLS の初回の再送タイマーより短い) が同じ周期処理で到来した場合に、
// 古い試行を再送せず、新しい試行だけを開始することの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, tick_client_starts_only_new_attempt_when_retransmission_and_retry_are_due)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    PrepareClient(mock_porter, 500U); // [サブ手順参照 名前=certificateTest.PrepareClient]
    ctx->certificate.session = kFakeSession;
    ctx->certificate.retry_at = monotonic_ms(0U);
    // [状態] - 時刻 0 [ms] に開始し、まだ再送していない試行の認証セッションを持つ状態を用意する。
    // [状態] - potr_internal_auth_session_get_timeout() から再送の期限の到来 (残り 0 [ms]) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(1), SetArgPointee<2>(cplat_timespan_zero()), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 古い試行の再送 (potr_internal_auth_session_handle_timeout()) を呼ばないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_handle_timeout(_, _)).Times(0);
    // [Pre-Assert確認_正常系] - potr_internal_auth_session_dispose() が任意の回数呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_dispose(_)).Times(AnyNumber());
    // [Pre-Assert確認_正常系] - 古い試行の認証セッションを 1 回破棄すること。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_dispose(kFakeSession)).Times(1);
    // [Pre-Assert確認_正常系] - クライアントの役割で新しい試行の認証セッションを 1 回作成すること。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, POTR_INTERNAL_AUTH_ROLE_CLIENT, _, _)).Times(1);
    // [Pre-Assert確認_正常系] - potr_internal_auth_session_receive() が呼び出されないこと。(新しい試行の最初の flight 以外で呼び出さないことの確認)
    EXPECT_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 新しい試行の最初の flight (ClientHello) の生成を 1 回だけ行うこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_receive(kNewSession, nullptr, 0U, _)).Times(1);

    // Act
    potr_internal_certificate_tick(
        ctx, monotonic_ms(1000U)); // [手順] - 時刻 1000 [ms] で potr_internal_certificate_tick() を呼ぶ。

    // Assert
    EXPECT_EQ(kNewSession, ctx->certificate.session); // [確認_正常系] - 認証セッションが新しい試行のものに替わること。
    // [確認_正常系] - 試行の開始時刻が 1000 [ms] であること。
    EXPECT_TRUE(same_time(monotonic_ms(1000U), ctx->certificate.retry_at));
    EXPECT_EQ(0, ctx->certificate.retransmitted); // [確認_正常系] - 新しい試行は再送していない状態であること。
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 再送済みの試行で、DTLS の再送の期限と再試行の周期 (DTLS の再送タイマーより長い) が同じ周期処理で到来した場合に、
// 古い試行を再送せず、新しい試行だけを開始することの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, tick_client_starts_only_new_attempt_when_retransmitted_attempt_reaches_retry)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    PrepareClient(mock_porter, 3000U); // [サブ手順参照 名前=certificateTest.PrepareClient]
    ctx->certificate.session = kFakeSession;
    ctx->certificate.retry_at = monotonic_ms(0U);
    ctx->certificate.retransmitted = 1;
    // [状態] - 時刻 0 [ms] に開始し、すでに 1 回再送した試行の認証セッションを持つ状態を用意する。
    // [状態] - potr_internal_auth_session_get_timeout() から再送の期限の到来 (残り 0 [ms]) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(1), SetArgPointee<2>(cplat_timespan_zero()), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 古い試行の再送 (potr_internal_auth_session_handle_timeout()) を呼ばないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_handle_timeout(_, _)).Times(0);
    // [Pre-Assert確認_正常系] - クライアントの役割で新しい試行の認証セッションを 1 回作成すること。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, POTR_INTERNAL_AUTH_ROLE_CLIENT, _, _)).Times(1);
    // [Pre-Assert確認_正常系] - potr_internal_auth_session_receive() が呼び出されないこと。(新しい試行の最初の flight 以外で呼び出さないことの確認)
    EXPECT_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 新しい試行の最初の flight (ClientHello) の生成を 1 回だけ行うこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_receive(kNewSession, nullptr, 0U, _)).Times(1);

    // Act
    potr_internal_certificate_tick(
        ctx, monotonic_ms(3000U)); // [手順] - 時刻 3000 [ms] で potr_internal_certificate_tick() を呼ぶ。

    // Assert
    EXPECT_EQ(kNewSession, ctx->certificate.session); // [確認_正常系] - 認証セッションが新しい試行のものに替わること。
    // [確認_正常系] - 試行の開始時刻が 3000 [ms] であること。
    EXPECT_TRUE(same_time(monotonic_ms(3000U), ctx->certificate.retry_at));
    EXPECT_EQ(0, ctx->certificate.retransmitted); // [確認_正常系] - 新しい試行は再送していない状態であること。
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 再試行の周期が経過していない周期処理で DTLS の再送の期限が到来した場合に、古い試行の再送だけを行うことの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, tick_client_only_retransmits_when_retry_interval_has_not_elapsed)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    PrepareClient(mock_porter, 3000U); // [サブ手順参照 名前=certificateTest.PrepareClient]
    ctx->certificate.session = kFakeSession;
    ctx->certificate.retry_at = monotonic_ms(0U);
    // [状態] - 時刻 0 [ms] に開始し、まだ再送していない試行の認証セッションを持つ状態を用意する。
    // [状態] - potr_internal_auth_session_get_timeout() から再送の期限の到来 (残り 0 [ms]) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(1), SetArgPointee<2>(cplat_timespan_zero()), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 古い試行の認証セッションで再送 (potr_internal_auth_session_handle_timeout()) を 1 回呼ぶこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_handle_timeout(kFakeSession, _)).Times(1);
    // [Pre-Assert確認_正常系] - 認証セッションを破棄しないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_dispose(_)).Times(0);
    // [Pre-Assert確認_正常系] - 新しい試行の認証セッションを作成しないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _)).Times(0);

    // Act
    potr_internal_certificate_tick(
        ctx, monotonic_ms(1000U)); // [手順] - 時刻 1000 [ms] で potr_internal_certificate_tick() を呼ぶ。

    // Assert
    EXPECT_EQ(kFakeSession, ctx->certificate.session); // [確認_正常系] - 認証セッションが古い試行のままであること。
    // [確認_正常系] - 試行の開始時刻が 0 [ms] のままであること。
    EXPECT_TRUE(same_time(monotonic_ms(0U), ctx->certificate.retry_at));
    EXPECT_NE(0, ctx->certificate.retransmitted); // [確認_正常系] - 再送した状態が記録されていること。
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 前の周期処理で再送した試行は、DTLS の再送の期限が到来していなくても、再試行の周期の経過で再試行することの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, tick_client_retries_retransmitted_attempt_after_retry_interval)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    PrepareClient(mock_porter, 500U); // [サブ手順参照 名前=certificateTest.PrepareClient]
    ctx->certificate.session = kFakeSession;
    ctx->certificate.retry_at = monotonic_ms(0U);
    ctx->certificate.retransmitted = 1;
    // [状態] - 時刻 0 [ms] に開始し、すでに 1 回再送した試行の認証セッションを持つ状態を用意する。
    // [状態] - potr_internal_auth_session_get_timeout() から再送の期限の未到来 (残り 500 [ms]) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(1), SetArgPointee<2>(timespan_ms(500U)), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 古い試行の再送 (potr_internal_auth_session_handle_timeout()) を呼ばないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_handle_timeout(_, _)).Times(0);
    // [Pre-Assert確認_正常系] - クライアントの役割で新しい試行の認証セッションを 1 回作成すること。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, POTR_INTERNAL_AUTH_ROLE_CLIENT, _, _)).Times(1);

    // Act
    potr_internal_certificate_tick(
        ctx, monotonic_ms(1000U)); // [手順] - 時刻 1000 [ms] で potr_internal_certificate_tick() を呼ぶ。

    // Assert
    EXPECT_EQ(kNewSession, ctx->certificate.session); // [確認_正常系] - 認証セッションが新しい試行のものに替わること。
    // [確認_正常系] - 試行の開始時刻が 1000 [ms] であること。
    EXPECT_TRUE(same_time(monotonic_ms(1000U), ctx->certificate.retry_at));
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 再送の期限が到来せず、再送もしていない試行は、再試行の周期が経過しても再試行も再送もしないことの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, tick_client_keeps_attempt_without_retransmission)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    PrepareClient(mock_porter, 500U); // [サブ手順参照 名前=certificateTest.PrepareClient]
    ctx->certificate.session = kFakeSession;
    ctx->certificate.retry_at = monotonic_ms(0U);
    // [状態] - 時刻 0 [ms] に開始し、まだ再送していない試行の認証セッションを持つ状態を用意する。
    // [状態] - potr_internal_auth_session_get_timeout() から再送の期限の未到来 (残り 500 [ms]) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(1), SetArgPointee<2>(timespan_ms(500U)), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 再送 (potr_internal_auth_session_handle_timeout()) を呼ばないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_handle_timeout(_, _)).Times(0);
    // [Pre-Assert確認_正常系] - 新しい試行の認証セッションを作成しないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _)).Times(0);

    // Act
    potr_internal_certificate_tick(
        ctx, monotonic_ms(1000U)); // [手順] - 時刻 1000 [ms] で potr_internal_certificate_tick() を呼ぶ。

    // Assert
    EXPECT_EQ(kFakeSession, ctx->certificate.session); // [確認_正常系] - 認証セッションが進行中の試行のままであること。
    EXPECT_EQ(0, ctx->certificate.retransmitted);      // [確認_正常系] - 再送していない状態のままであること。
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 認証に失敗した後は、再試行の周期の経過で新しい試行を開始することの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, tick_client_retries_after_failure)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    PrepareClient(mock_porter, 500U); // [サブ手順参照 名前=certificateTest.PrepareClient]
    ctx->certificate.failed = 1;
    ctx->certificate.retry_at = monotonic_ms(0U);
    // [状態] - 時刻 0 [ms] に開始した試行が失敗し、認証セッションを破棄した状態を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 認証セッションがないため、再送の期限を問い合わせないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 再送 (potr_internal_auth_session_handle_timeout()) を呼ばないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_handle_timeout(_, _)).Times(0);
    // [Pre-Assert確認_正常系] - クライアントの役割で新しい試行の認証セッションを 1 回作成すること。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, POTR_INTERNAL_AUTH_ROLE_CLIENT, _, _)).Times(1);

    // Act
    potr_internal_certificate_tick(
        ctx, monotonic_ms(500U)); // [手順] - 時刻 500 [ms] で potr_internal_certificate_tick() を呼ぶ。

    // Assert
    EXPECT_EQ(kNewSession, ctx->certificate.session); // [確認_正常系] - 新しい試行の認証セッションを持つこと。
    EXPECT_EQ(0, ctx->certificate.failed);            // [確認_正常系] - 失敗の状態が解除されていること。
    // [確認_正常系] - 試行の開始時刻が 500 [ms] であること。
    EXPECT_TRUE(same_time(monotonic_ms(500U), ctx->certificate.retry_at));
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 認証に失敗した後は、再試行の周期が経過するまで新しい試行を開始しないことの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, tick_client_waits_retry_interval_after_failure)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    PrepareClient(mock_porter, 500U); // [サブ手順参照 名前=certificateTest.PrepareClient]
    ctx->certificate.failed = 1;
    ctx->certificate.retry_at = monotonic_ms(0U);
    // [状態] - 時刻 0 [ms] に開始した試行が失敗し、認証セッションを破棄した状態を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 新しい試行の認証セッションを作成しないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _)).Times(0);

    // Act
    potr_internal_certificate_tick(
        ctx, monotonic_ms(499U)); // [手順] - 時刻 499 [ms] で potr_internal_certificate_tick() を呼ぶ。

    // Assert
    EXPECT_EQ(nullptr, ctx->certificate.session); // [確認_正常系] - 認証セッションを持たないままであること。
    EXPECT_NE(0, ctx->certificate.failed);        // [確認_正常系] - 失敗の状態のままであること。
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 鍵の確立のパケットのヘッダーに、自局の上限を載せることの確認 (AC-30)
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, tick_client_puts_payload_limit_in_handshake_header)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    PrepareClient(mock_porter, 500U); // [サブ手順参照 名前=certificateTest.PrepareClient]
    ctx->certificate.retry_at = monotonic_ms(0U);
    ctx->sock[0] = (cplat_socket)5;
    ctx->peer_address[0] = 1U;
    ctx->peer_port[0] = 9000U; // [状態] - HANDSHAKE を送れる経路を 1 本用意する。
    std::vector<uint8_t> sent;
    // [状態] - potr_internal_packet_build_ping() から、渡された本文を持つパケットを設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_build_ping(_, _, _, _, _))
        .WillByDefault(
            [](potr_packet *packet, const potr_internal_packet_session_hdr *, uint32_t, const uint8_t *body,
               uint16_t body_size)
            {
                *packet = {};
                packet->payload = body;
                packet->payload_size = cplat_hton16(body_size);
                return POTR_OK;
            });
    // [状態] - potr_internal_udp_sendto() から、送出したパケットを sent へ残して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                const uint8_t *bytes = static_cast<const uint8_t *>(wire);
                sent.assign(bytes, bytes + size);
                return POTR_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_auth_session_take_output() が 2 回呼び出されること。
    // [Pre-Assert手順] - 1 回目は 10 バイトの出力、2 回目は出力なしを返す。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_take_output(kNewSession, _, _, _))
        .WillOnce(DoAll(SetArgPointee<3>(10U), Return(POTR_OK)))
        .WillOnce(DoAll(SetArgPointee<3>(0U), Return(POTR_OK)));

    // Act
    potr_internal_certificate_tick(
        ctx, monotonic_ms(100U)); // [手順] - 時刻 100 [ms] で potr_internal_certificate_tick() を呼ぶ。

    // Assert
    ASSERT_EQ(POTR_PACKET_HEADER_SIZE + 10U, sent.size()); // [確認_正常系] - HANDSHAKE を 1 個送出すること。
    // [確認_正常系] - ヘッダーの max_receive_payload が、最大ペイロード長と一致すること。
    EXPECT_EQ(kMaxPayload, (sent[32] << 8) | sent[33]);
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 認証セッションを持たない最初の周期処理では、再試行の周期を待たずに試行を開始することの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, tick_client_starts_first_attempt_without_session)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    PrepareClient(mock_porter, 500U); // [サブ手順参照 名前=certificateTest.PrepareClient]
    ctx->certificate.retry_at = monotonic_ms(0U);
    // [状態] - 認証セッションを持たず、失敗もしていない状態を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 再送 (potr_internal_auth_session_handle_timeout()) を呼ばないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_handle_timeout(_, _)).Times(0);
    // [Pre-Assert確認_正常系] - クライアントの役割で認証セッションを 1 回作成すること。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, POTR_INTERNAL_AUTH_ROLE_CLIENT, _, _)).Times(1);
    // [Pre-Assert確認_正常系] - potr_internal_auth_session_receive() が呼び出されないこと。(新しい試行の最初の flight 以外で呼び出さないことの確認)
    EXPECT_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 最初の flight (ClientHello) の生成を 1 回だけ行うこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_receive(kNewSession, nullptr, 0U, _)).Times(1);

    // Act
    potr_internal_certificate_tick(
        ctx, monotonic_ms(100U)); // [手順] - 時刻 100 [ms] で potr_internal_certificate_tick() を呼ぶ。

    // Assert
    EXPECT_EQ(kNewSession, ctx->certificate.session); // [確認_正常系] - 認証セッションを持つこと。
    // [確認_正常系] - 試行の開始時刻が 100 [ms] であること。
    EXPECT_TRUE(same_time(monotonic_ms(100U), ctx->certificate.retry_at));
}
// [サブ手順参照 名前=certificateTest.TearDown]

// TCP の鍵の確立の途中で、受信容量を超えるパケットだけを、大きすぎるパケットとして報告することの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, connect_reports_only_handshake_over_receive_capacity)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int watch_token = 0;
    int cancel_token = 0;
    cplat_socket_watch *watch = reinterpret_cast<cplat_socket_watch *>(&watch_token);
    cplat_socket_wait_cancel *cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_token);
    const uint8_t payload[] = {22U, 1U, 2U, 3U};
    potr_packet first = {};
    uint16_t claimed = 0U;
    int reads = 0;
    first.service_id = 42;
    first.flags = POTR_FLAG_HANDSHAKE;
    first.payload = payload;
    first.payload_size = static_cast<uint16_t>(sizeof(payload));
    ctx->service.type = POTR_TYPE_TCP_BIDIR;
    ctx->role = POTR_ROLE_RECEIVER;
    ctx->is_multi_peer = 0;
    // [状態] - TCP_BIDIR の待ち受け側が、最初の HANDSHAKE を受信済みで、続くパケットを読み取る条件を用意する。
    // [状態] - potr_internal_auth_session_create() から認証セッションを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(kFakeSession), Return(POTR_OK)));
    // [状態] - potr_internal_auth_session_receive() から認証の進行中を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(POTR_INTERNAL_AUTH_STATE_IN_PROGRESS), Return(POTR_OK)));
    // [状態] - potr_internal_auth_session_take_output() から出力なし (0 byte) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_take_output(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(0U), Return(POTR_OK)));
    // [状態] - cplat_socket_watch_wait_readable_multi() から、ready[0] に 1 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, cancel, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<4>(static_cast<unsigned char>(1U)), Return(CPLAT_OK)));
    // [状態] - cplat_socket_recv() から、1 回目はペイロード長が claimed のヘッダーを返し、2 回目は相手の切断として長さ 0 を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_recv(_, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket, void *out, size_t want, size_t *received, cplat_error *)
            {
                reads++;
                *received = 0U;
                if (reads == 1)
                {
                    uint8_t *header = static_cast<uint8_t *>(out);

                    std::memset(header, 0, want);
                    header[POTR_PACKET_PAYLOAD_SIZE_OFFSET] = static_cast<uint8_t>(claimed >> 8);
                    header[POTR_PACKET_PAYLOAD_SIZE_OFFSET + 1U] = static_cast<uint8_t>(claimed & 0xFFU);
                    *received = want;
                }
                return CPLAT_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 大きすぎるパケットの報告が 1 回だけ行われること。
    EXPECT_CALL(mock_porter, potr_internal_recv_report_oversized(ctx, 0, NotNull(), nullptr)).Times(1);

    // Act
    claimed = kMaxPayload; // [手順] - 受信容量ちょうどのペイロード長を示すパケットを読み取る。
    int actual_exact =
        potr_internal_certificate_connect(ctx, static_cast<cplat_socket>(7), watch, cancel, 0, &first, nullptr);
    reads = 0;
    claimed = static_cast<uint16_t>(kMaxPayload +
                                    1U); // [手順] - 受信容量を 1 バイト超えるペイロード長を示すパケットを読み取る。
    int actual_over =
        potr_internal_certificate_connect(ctx, static_cast<cplat_socket>(7), watch, cancel, 0, &first, nullptr);

    // Assert
    EXPECT_EQ(POTR_ERR_EOF, actual_exact); // [確認_正常系] - 受信容量ちょうどでは、ペイロードの読み取りまで進むこと。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_over); // [確認_異常系] - 受信容量を超えると POTR_ERR_PROTOCOL を返すこと。
}
// [サブ手順参照 名前=certificateTest.TearDown]

// TCP の鍵の確立でソケットへ渡せた長さを、一部だけ渡して失敗した場合も、送信の速さの制限の残量から差し引くことの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(certificateTest, connect_counts_sent_handshake_size)
{
    // Arrange
    // [サブ手順参照 名前=certificateTest.SetUp]
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int watch_token = 0;
    int cancel_token = 0;
    cplat_socket_watch *watch = reinterpret_cast<cplat_socket_watch *>(&watch_token);
    cplat_socket_wait_cancel *cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_token);
    const uint8_t payload[] = {22U, 1U, 2U, 3U};
    potr_packet first = {};
    int outputs = 0;
    int send_result = CPLAT_OK;
    std::vector<size_t> passed; /* ソケットへ渡そうとした長さ */
    std::vector<size_t> counted;
    first.service_id = 42;
    first.flags = POTR_FLAG_HANDSHAKE;
    first.payload = payload;
    first.payload_size = static_cast<uint16_t>(sizeof(payload));
    ctx->service.type = POTR_TYPE_TCP_BIDIR;
    ctx->role = POTR_ROLE_RECEIVER;
    // [状態] - TCP_BIDIR の待ち受け側が、最初の HANDSHAKE を受信済みの条件を用意する。
    // [状態] - potr_internal_auth_session_create() から認証セッションを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(kFakeSession), Return(POTR_OK)));
    // [状態] - potr_internal_auth_session_receive() から認証の進行中を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(POTR_INTERNAL_AUTH_STATE_IN_PROGRESS), Return(POTR_OK)));
    // [状態] - potr_internal_auth_session_take_output() から、1 回だけ 4 バイトの出力を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_take_output(_, _, _, _))
        .WillByDefault(
            [&outputs](potr_internal_auth_session *, uint8_t *out, size_t, size_t *out_size)
            {
                *out_size = (outputs++ == 0) ? 4U : 0U;
                std::memset(out, 0, *out_size);
                return POTR_OK;
            });
    // [状態] - cplat_socket_watch_send_all() から、成功ではすべて、失敗では 10 バイトを渡したものとして、send_result を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_send_all(watch, _, _, cancel, _, _, _))
        .WillByDefault(
            [&send_result, &passed](cplat_socket_watch *, const void *, size_t size, cplat_socket_wait_cancel *,
                                    cplat_timespan, size_t *sent, cplat_error *)
            {
                passed.push_back(size);
                *sent = (send_result == CPLAT_OK) ? size : 10U;
                return send_result;
            });
    // [状態] - CPLAT_ERR_TIMEOUT を指定した potr_internal_result_from_socket_result() から POTR_ERR_TIMEOUT を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_result_from_socket_result(CPLAT_ERR_TIMEOUT, _))
        .WillByDefault(Return(POTR_ERR_TIMEOUT));
    // [状態] - potr_internal_count_sent_size() に渡された長さを counted へ残すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_count_sent_size(ctx, _))
        .WillByDefault([&counted](potr_context *, size_t size) { counted.push_back(size); });

    // Pre-Assert

    // Act
    // [手順] - 4 バイトの出力をすべて渡せる接続で、鍵の確立を進める。続くパケットの読み取りは失敗する。
    (void)potr_internal_certificate_connect(ctx, static_cast<cplat_socket>(7), watch, cancel, 0, &first, nullptr);
    outputs = 0;
    send_result = CPLAT_ERR_TIMEOUT;
    // [手順] - 10 バイトだけを渡して期限に達する接続で、鍵の確立を進める。
    const int timeout_ret =
        potr_internal_certificate_connect(ctx, static_cast<cplat_socket>(7), watch, cancel, 0, &first, nullptr);

    // Assert
    ASSERT_EQ(2U, passed.size()); // [状態確認] - ソケットへ 2 回渡していること。
    // [確認_正常系] - counted が、すべて渡せた 1 回目の長さと、2 回目に渡せた 10 であること。
    EXPECT_EQ((std::vector<size_t>{passed[0], 10U}), counted);
    EXPECT_LE(POTR_PACKET_HEADER_SIZE, passed[0]); // [確認_正常系] - 1 回目の長さが、ヘッダーの長さ以上であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, timeout_ret);      // [確認_異常系] - timeout_ret が POTR_ERR_TIMEOUT であること。
}

// 鍵の確立の 1 パケットの長さを、1,376 と自局の max_payload の小さいほうにすることの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, tick_client_limits_handshake_to_length_every_peer_can_receive)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    const uint16_t max_payloads[] = {256U, 1376U, 9000U};
    std::vector<size_t> session_limits;
    std::vector<size_t> output_limits;
    PrepareClient(mock_porter, 500U); // [サブ手順参照 名前=certificateTest.PrepareClient]
    // [状態] - potr_internal_auth_session_create() から、出力上限を session_limits へ残して新しい認証セッションを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .WillByDefault(
            [&](const potr_internal_auth_credentials *, potr_internal_auth_role, size_t max_record_size,
                potr_internal_auth_session **out)
            {
                session_limits.push_back(max_record_size);
                *out = kNewSession;
                return POTR_OK;
            });
    // [状態] - potr_internal_auth_session_take_output() から、出力先の容量を output_limits へ残して出力なしを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_take_output(_, _, _, _))
        .WillByDefault(
            [&](potr_internal_auth_session *, uint8_t *, size_t out_capacity, size_t *out_size)
            {
                output_limits.push_back(out_capacity);
                *out_size = 0U;
                return POTR_OK;
            });

    // Pre-Assert

    // Act
    for (const uint16_t max_payload : max_payloads)
    {
        // [手順] - 自局の max_payload を 256、1,376、9,000 にして、それぞれで新しい鍵の確立を始める。
        potr_internal_certificate_state_dispose(&ctx->certificate);
        ctx->global.max_payload = max_payload;
        ctx->certificate.retry_at = monotonic_ms(0U);
        potr_internal_certificate_tick(ctx, monotonic_ms(100U));
    }

    // Assert
    // [確認_正常系] - 認証セッションの出力上限が、順に 256、1,376、1,376 であること。
    EXPECT_EQ((std::vector<size_t>{256U, 1376U, 1376U}), session_limits);
    // [確認_正常系] - 出力を取り出す領域の容量が、順に 256、1,376、1,376 であること。
    EXPECT_EQ((std::vector<size_t>{256U, 1376U, 1376U}), output_limits);
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 鍵の確立の大きさを自局の上限以下にし、途中で上限が小さくなっても先に作った出力を取り出せることの確認
// potr-req: id=POTR-SECURITY-FUNC-015; uuid=1fc75308-2448-42f8-b615-4c3e1e7ce748
TEST_F(certificateTest, tick_client_uses_own_limit_and_keeps_output_capacity)
{
    // Arrange
    // [サブ手順参照 名前=certificateTest.SetUp]
    NiceMock<Mock_porter> mock_porter;
    size_t output_capacity = 0U;
    PrepareClient(mock_porter, 500U); // [サブ手順参照 名前=certificateTest.PrepareClient]
    potr_internal_certificate_state_dispose(&ctx->certificate);
    ctx->global.max_payload = 1376U;
    ctx->certificate.retry_at = monotonic_ms(0U);
    // [状態] - max_payload が 1,376、MTU から求めた上限が 1,276 のクライアントを用意する。
    cplat_atomic_store_u32(&ctx->mtu_payload_limit, 1276U, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - potr_internal_auth_session_take_output() から、出力先の容量を残して出力なしを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_take_output(_, _, _, _))
        .WillByDefault(
            [&](potr_internal_auth_session *, uint8_t *, size_t out_capacity, size_t *out_size)
            {
                output_capacity = out_capacity;
                *out_size = 0U;
                return POTR_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_auth_session_create() が出力上限 1276 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_auth_session_create() から、自局の上限を 600 に下げた後、kNewSession を設定して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, _, 1276U, _))
        .WillOnce(
            [&](const potr_internal_auth_credentials *, potr_internal_auth_role, size_t,
                potr_internal_auth_session **out)
            {
                cplat_atomic_store_u32(&ctx->mtu_payload_limit, 600U, CPLAT_MEMORY_ORDER_RELEASE);
                *out = kNewSession;
                return POTR_OK;
            });

    // Act
    potr_internal_certificate_tick(
        ctx,
        monotonic_ms(100U)); // [手順] - 時刻 100 [ms] で potr_internal_certificate_tick() を呼び、鍵の確立を始める。

    // Assert
    // [確認_正常系] - 出力を取り出す領域の容量が、max_payload から決めた 1,376 のままであること。
    EXPECT_EQ(1376U, output_capacity);
}
// [サブ手順参照 名前=certificateTest.TearDown]
