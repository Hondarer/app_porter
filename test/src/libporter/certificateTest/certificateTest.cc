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
#include <porter/security/group_key_renewal.h>
#include <porter/security/group_key.h>
#include <porter/trace/trace_point.h>
#include <cstdlib>
#include <cstring>
#include <ostream>
#include <string>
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

        // [手順] - 受信者の管理表、認証の状態、ロック、コンテキストを破棄する。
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
    // [手順] - potr_internal_certificate_receive() でハンドシェイクを処理する。
    int actual_ret = potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);

    // Assert
    // [確認_異常系] - 出力の失敗でも potr_internal_certificate_receive() が POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, actual_ret);
}
// [サブ手順参照 名前=certificateTest.TearDown]

// N:1 で、切断の通知の直後のように接続していない相手のうち、通常パケットをまだ受け取っていない相手だけを、周期処理で解放することの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_F(certificateTest, tick_frees_only_peers_without_normal_packets_in_n1)
{
    // Arrange
    // [サブ手順参照 名前=certificateTest.SetUp]
    NiceMock<Mock_porter> mock_porter;
    potr_internal_peer_context peers[2] = {};
    ctx->service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx->role = POTR_ROLE_RECEIVER;
    ctx->is_multi_peer = 1;
    ctx->peers = peers;
    ctx->max_peers = 2;
    ctx->health_timeout.control = POTR_TIME_CONTROL_VALUE;
    ctx->health_timeout.value = cplat_timespan{1, 0};
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx->peers_mutex)); // [状態確認] - peers_mutex を作成できること。
    peers[0].active = 1;
    peers[0].certificate.retry_at = monotonic_ms(0U);
    peers[1] = peers[0];

    // [状態] - 時刻 0 [ms] に鍵の確立を始めた、接続していない相手を 2 つ用意し、2 つ目だけ、1900 [ms] に通常パケットを受け取った状態にする。
    potr_internal_optional_monotonic_time_set(&peers[1].last_recv_at, monotonic_ms(1900U));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_peer_free() が、1 つ目の相手だけを指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(ctx, &peers[0])).Times(1);

    // [Pre-Assert確認_正常系] - potr_internal_peer_free() が、2 つ目の相手を指定して呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(ctx, &peers[1])).Times(0);

    // Act
    potr_internal_certificate_tick(ctx, monotonic_ms(2000U)); // [手順] - 時刻 2000 [ms] に周期処理を行う。

    // Assert
    cplat_local_lock_dispose(ctx->peers_mutex);
    ctx->peers_mutex = nullptr;
    ctx->peers = nullptr;
    ctx->max_peers = 0;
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
    // [手順] - potr_internal_certificate_receive() で拒否中のセッションの HANDSHAKE を処理する。
    int actual_ret = potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);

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
    // [手順] - potr_internal_certificate_receive() で認証に失敗するハンドシェイクを処理する。
    int actual_ret = potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);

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
    // [手順] - potr_internal_certificate_receive() で認証を確立するハンドシェイクを処理する。
    int actual_ret = potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);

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
    // [手順] - potr_internal_certificate_tick() で再送の期限を処理する。
    potr_internal_certificate_tick(ctx, monotonic_ms(1000U));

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
    // [手順] - potr_internal_certificate_tick() でクライアントの再試行を処理する。
    potr_internal_certificate_tick(ctx, monotonic_ms(1000U));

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
    // [手順] - 時刻 1000 [ms] で potr_internal_certificate_tick() を呼ぶ。
    potr_internal_certificate_tick(ctx, monotonic_ms(1000U));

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
    // [手順] - 時刻 3000 [ms] で potr_internal_certificate_tick() を呼ぶ。
    potr_internal_certificate_tick(ctx, monotonic_ms(3000U));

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
    // [手順] - 時刻 1000 [ms] で potr_internal_certificate_tick() を呼ぶ。
    potr_internal_certificate_tick(ctx, monotonic_ms(1000U));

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
    // [手順] - 時刻 1000 [ms] で potr_internal_certificate_tick() を呼ぶ。
    potr_internal_certificate_tick(ctx, monotonic_ms(1000U));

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
    // [手順] - 時刻 1000 [ms] で potr_internal_certificate_tick() を呼ぶ。
    potr_internal_certificate_tick(ctx, monotonic_ms(1000U));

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

    // [状態] - 時刻 0 [ms] に開始した試行が失敗し、認証セッションを破棄した状態を用意する。
    ctx->certificate.failed = 1;
    ctx->certificate.retry_at = monotonic_ms(0U);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 認証セッションがないため、再送の期限を問い合わせないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _)).Times(0);

    // [Pre-Assert確認_正常系] - 再送 (potr_internal_auth_session_handle_timeout()) を呼ばないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_handle_timeout(_, _)).Times(0);

    // [Pre-Assert確認_正常系] - クライアントの役割で新しい試行の認証セッションを 1 回作成すること。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, POTR_INTERNAL_AUTH_ROLE_CLIENT, _, _)).Times(1);

    // Act
    // [手順] - 時刻 500 [ms] で potr_internal_certificate_tick() を呼ぶ。
    potr_internal_certificate_tick(ctx, monotonic_ms(500U));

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

    // [状態] - 時刻 0 [ms] に開始した試行が失敗し、認証セッションを破棄した状態を用意する。
    ctx->certificate.failed = 1;
    ctx->certificate.retry_at = monotonic_ms(0U);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 新しい試行の認証セッションを作成しないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _)).Times(0);

    // Act
    // [手順] - 時刻 499 [ms] で potr_internal_certificate_tick() を呼ぶ。
    potr_internal_certificate_tick(ctx, monotonic_ms(499U));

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
    ON_CALL(mock_porter, potr_internal_packet_build_ping(_, _, _, _, _, _))
        .WillByDefault(
            [](potr_packet *packet, const potr_internal_packet_session_hdr *, uint32_t, uint32_t, const uint8_t *body,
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
    // [手順] - 時刻 100 [ms] で potr_internal_certificate_tick() を呼ぶ。
    potr_internal_certificate_tick(ctx, monotonic_ms(100U));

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

    // [状態] - 認証セッションを持たず、失敗もしていない状態を用意する。
    ctx->certificate.retry_at = monotonic_ms(0U);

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
    // [手順] - 時刻 100 [ms] で potr_internal_certificate_tick() を呼ぶ。
    potr_internal_certificate_tick(ctx, monotonic_ms(100U));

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

    // [手順] - 受信容量を 1 バイト超えるペイロード長を示すパケットを読み取る。
    claimed = static_cast<uint16_t>(kMaxPayload + 1U);
    int actual_over =
        potr_internal_certificate_connect(ctx, static_cast<cplat_socket>(7), watch, cancel, 0, &first, nullptr);

    // Assert
    EXPECT_EQ(POTR_ERR_EOF, actual_exact); // [確認_正常系] - 受信容量ちょうどでは、ペイロードの読み取りまで進むこと。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_over); // [確認_異常系] - 受信容量を超えると POTR_ERR_PROTOCOL を返すこと。
}
// [サブ手順参照 名前=certificateTest.TearDown]

// TCP の鍵の確立が、相手との通信の間は certificate_mutex を保持せず、確立した状態だけをサービスへ移すことの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, connect_does_not_hold_certificate_mutex_during_communication)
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
    int outputs = 0;
    int lock_depth = 0;
    std::vector<int> depth_during_send;
    std::vector<int> established_during_send;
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

    // [状態] - potr_internal_auth_session_receive() から認証の完了を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(POTR_INTERNAL_AUTH_STATE_ESTABLISHED), Return(POTR_OK)));

    // [状態] - potr_internal_auth_session_export_keys() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_export_keys(_, _, _, _, _)).WillByDefault(Return(POTR_OK));

    // [状態] - potr_internal_auth_session_take_output() から、1 回だけ 4 バイトの出力を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_take_output(_, _, _, _))
        .WillByDefault(
            [&outputs](potr_internal_auth_session *, uint8_t *out, size_t, size_t *out_size)
            {
                *out_size = (outputs++ == 0) ? 4U : 0U;
                std::memset(out, 0, *out_size);
                return POTR_OK;
            });

    // [状態] - cplat_local_lock_lock() から、certificate_mutex の保持の数を 1 増やし、実関数へ委譲するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(ctx->certificate_mutex, _))
        .WillByDefault(
            [&lock_depth](cplat_local_lock *mutex, cplat_timespan lock_timeout)
            {
                lock_depth++;
                return delegate_real_cplat_local_lock_lock(mutex, lock_timeout);
            });

    // [状態] - cplat_local_lock_unlock() から、certificate_mutex の保持の数を 1 減らし、実関数へ委譲するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(ctx->certificate_mutex))
        .WillByDefault(
            [&lock_depth](cplat_local_lock *mutex)
            {
                lock_depth--;
                delegate_real_cplat_local_lock_unlock(mutex);
            });

    // [状態] - cplat_socket_watch_send_all() から、保持の数とサービスの状態を残し、すべてを渡して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_send_all(watch, _, _, cancel, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *, const void *, size_t size, cplat_socket_wait_cancel *, cplat_timespan,
                size_t *sent, cplat_error *)
            {
                depth_during_send.push_back(lock_depth);
                established_during_send.push_back(ctx->certificate.established);
                *sent = size;
                return CPLAT_OK;
            });

    // Pre-Assert

    // Act
    // [手順] - 最初の HANDSHAKE で完了する相手と、鍵を確立する。
    int actual_ret =
        potr_internal_certificate_connect(ctx, static_cast<cplat_socket>(7), watch, cancel, 0, &first, nullptr);

    // Assert
    // [確認_正常系] - potr_internal_certificate_connect() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);

    // [確認_正常系] - 相手への送信が 1 回で、その間に certificate_mutex を保持していないこと。
    EXPECT_EQ((std::vector<int>{0}), depth_during_send);

    // [確認_正常系] - 通信を終えるまで、サービスの状態が確立前のままであること。
    EXPECT_EQ((std::vector<int>{0}), established_during_send);
    EXPECT_EQ(1, ctx->certificate.established);        // [確認_正常系] - 終了後に、鍵の導出が完了した状態であること。
    EXPECT_EQ(kFakeSession, ctx->certificate.session); // [確認_正常系] - 確立した認証セッションを持つこと。
    EXPECT_EQ(0, lock_depth); // [確認_正常系] - certificate_mutex の取得と解放の数が一致すること。
}
// [サブ手順参照 名前=certificateTest.TearDown]

// TCP の鍵の確立が通信の途中で失敗しても、サービスが持つ状態を変えないことの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_F(certificateTest, connect_failure_keeps_published_state)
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
    first.service_id = 42;
    first.flags = POTR_FLAG_HANDSHAKE;
    first.payload = payload;
    first.payload_size = static_cast<uint16_t>(sizeof(payload));
    ctx->service.type = POTR_TYPE_TCP_BIDIR;
    ctx->role = POTR_ROLE_RECEIVER;
    ctx->certificate.established = 1; // [状態] - 前の接続で確立した状態を、サービスが持つ条件を用意する。
    ctx->certificate.session = kNewSession;
    ctx->certificate.send_key[0] = 0x5AU;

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

    // [状態] - cplat_socket_recv() から、相手の切断として長さ 0 を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_recv(_, _, _, _, _)).WillByDefault(DoAll(SetArgPointee<3>(0U), Return(CPLAT_OK)));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 使用途中の認証セッションを 1 回破棄すること。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_dispose(kFakeSession)).Times(1);

    // [Pre-Assert確認_正常系] - サービスが持つ認証セッションを破棄しないこと。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_dispose(kNewSession)).Times(0);

    // Act
    // [手順] - 相手が途中で切断する接続で、鍵の確立を行う。
    int actual_ret =
        potr_internal_certificate_connect(ctx, static_cast<cplat_socket>(7), watch, cancel, 0, &first, nullptr);

    // Assert
    // [確認_異常系] - potr_internal_certificate_connect() の戻り値が POTR_ERR_EOF であること。
    EXPECT_EQ(POTR_ERR_EOF, actual_ret);
    EXPECT_EQ(1, ctx->certificate.established);       // [確認_正常系] - 確立済みのままであること。
    EXPECT_EQ(kNewSession, ctx->certificate.session); // [確認_正常系] - 認証セッションが変わらないこと。
    EXPECT_EQ(0x5AU, ctx->certificate.send_key[0]);   // [確認_正常系] - 送信の鍵が変わらないこと。

    // Cleanup
    ctx->certificate.session = nullptr;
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
    // [手順] - 時刻 100 [ms] で potr_internal_certificate_tick() を呼び、鍵の確立を始める。
    potr_internal_certificate_tick(ctx, monotonic_ms(100U));

    // Assert
    // [確認_正常系] - 出力を取り出す領域の容量が、max_payload から決めた 1,376 のままであること。
    EXPECT_EQ(1376U, output_capacity);
}
// [サブ手順参照 名前=certificateTest.TearDown]

namespace
{
/** 受けたパケットを捨てる、または受け入れる条件を作るときに変える対象です。 */
struct RecordSetup
{
    potr_context *ctx;
    potr_packet &packet;
    Mock_cplat &mock_cplat;
    Mock_porter &mock_porter;
};

/** HANDSHAKE の処理の結果と、通信記録に残す値の条件です。 */
struct HandshakeRecordCase
{
    const char *name;
    void (*prepare)(RecordSetup &setup);
    int expected_result;
    int expected_records_at_output; /* 応答を取り出す時点の記録の件数。取り出さない場合は -1 */
};

void PrintTo(const HandshakeRecordCase &, std::ostream *);
void PrintTo(const HandshakeRecordCase &p, std::ostream *os)
{
    *os << "name: " << p.name << ", expected_result: " << p.expected_result
        << ", expected_records_at_output: " << p.expected_records_at_output;
}

/** 証明書方式の N 対 1 のサーバーで、新しい相手の認証が完了する条件を作ります。 */
void prepare_n1_completion(RecordSetup &setup, int n_peers, potr_internal_peer_context *created)
{
    setup.ctx->service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    setup.ctx->is_multi_peer = 1;
    setup.ctx->max_peers = 2;
    setup.ctx->n_peers = n_peers;
    ON_CALL(setup.mock_porter, potr_internal_auth_session_receive(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(POTR_INTERNAL_AUTH_STATE_ESTABLISHED), Return(POTR_OK)));
    ON_CALL(setup.mock_porter, potr_internal_peer_create(setup.ctx, _, 0)).WillByDefault(Return(created));
}

/** 受信者 1 台を登録済みの、片方向の送信者にします。 */
void prepare_oneway_sender(RecordSetup &setup, uint16_t max_peers)
{
    potr_internal_receiver *registered =
        static_cast<potr_internal_receiver *>(cplat_calloc(1U, sizeof(potr_internal_receiver)));

    registered->active = 1;
    registered->session_id = 7U;
    setup.ctx->receivers = registered;
    setup.ctx->service.type = POTR_TYPE_UNICAST;
    setup.ctx->service.max_peers = max_peers;
    setup.ctx->role = POTR_ROLE_SENDER;
}

const HandshakeRecordCase kHandshakeRecordCases[] = {
    {"accepted", [](RecordSetup &) {}, POTR_TRACE_RESULT_OK, 1},
    {"clock_failure", [](RecordSetup &setup)
     { ON_CALL(setup.mock_cplat, cplat_monotonic_time_now(_)).WillByDefault(Return(CPLAT_ERR_UNKNOWN)); },
     POTR_TRACE_DISCARD_RESOURCE, -1},
    {"refused_slow_peer",
     [](RecordSetup &setup)
     {
         prepare_n1_completion(setup, 0, nullptr);
         ON_CALL(setup.mock_porter, potr_internal_flow_control_slow_peer_rejected_locked(setup.ctx, _, _, _))
             .WillByDefault(Return(1));
     },
     POTR_TRACE_DISCARD_REFUSED, -1},
    {"receiver_limit", [](RecordSetup &setup) { prepare_oneway_sender(setup, 1U); }, POTR_TRACE_DISCARD_PEER_LIMIT, -1},
    {"receiver_shortage",
     [](RecordSetup &setup)
     {
         prepare_oneway_sender(setup, 2U);
         ON_CALL(setup.mock_cplat, cplat_calloc(1U, sizeof(potr_internal_receiver))).WillByDefault(Return(nullptr));
     },
     POTR_TRACE_DISCARD_RESOURCE, -1},
    {"empty_payload", [](RecordSetup &setup) { setup.packet.payload_size = 0U; }, POTR_TRACE_DISCARD_MALFORMED, -1},
    {"nonzero_sequence", [](RecordSetup &setup) { setup.packet.seq_num = 1U; }, POTR_TRACE_DISCARD_MALFORMED, -1},
    {"waiting_retry",
     [](RecordSetup &setup)
     {
         setup.ctx->certificate.failed = 1;
         setup.ctx->certificate.retry_at = monotonic_ms(501U);
     },
     POTR_TRACE_DISCARD_REFUSED, -1},
    {"retry_elapsed",
     [](RecordSetup &setup)
     {
         setup.ctx->certificate.failed = 1;
         setup.ctx->certificate.retry_at = monotonic_ms(500U);
     },
     POTR_TRACE_RESULT_OK, 1},
    {"session_shortage",
     [](RecordSetup &setup)
     {
         ON_CALL(setup.mock_porter, potr_internal_auth_session_create(_, _, _, _))
             .WillByDefault(Return(POTR_ERR_OUT_OF_MEMORY));
     },
     POTR_TRACE_DISCARD_RESOURCE, -1},
    {"other_session",
     [](RecordSetup &setup)
     {
         setup.ctx->certificate.session = kFakeSession;
         setup.ctx->certificate.peer_known = 1;
     },
     POTR_TRACE_DISCARD_SOURCE_MISMATCH, -1},
    {"authentication_failure",
     [](RecordSetup &setup)
     {
         ON_CALL(setup.mock_porter, potr_internal_auth_session_receive(_, _, _, _))
             .WillByDefault(DoAll(SetArgPointee<3>(POTR_INTERNAL_AUTH_STATE_FAILED), Return(POTR_OK)));
     },
     POTR_TRACE_DISCARD_AUTHENTICATION, -1},
    {"n1_accepted",
     [](RecordSetup &setup)
     {
         static potr_internal_peer_context created;

         std::memset(static_cast<void *>(&created), 0, sizeof(created));
         prepare_n1_completion(setup, 1, &created);
     },
     POTR_TRACE_RESULT_OK, 0},
    {"n1_peer_limit", [](RecordSetup &setup) { prepare_n1_completion(setup, 2, nullptr); },
     POTR_TRACE_DISCARD_PEER_LIMIT, 0},
    {"n1_peer_shortage", [](RecordSetup &setup) { prepare_n1_completion(setup, 1, nullptr); },
     POTR_TRACE_DISCARD_RESOURCE, 0},
};
} // namespace

class certificateHandshakeRecordTest : public certificateTest, public WithParamInterface<HandshakeRecordCase>
{
};

// UDP の HANDSHAKE を、受け入れた場合も捨てた場合も 1 件だけ、捨てた理由とともに記録し、結果が決まっていれば応答より前に記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_P(certificateHandshakeRecordTest, handshake_is_recorded_once_with_reason)
{
    // Arrange
    // [サブ手順参照 名前=certificateTest.SetUp]
    const HandshakeRecordCase &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const uint8_t payload[] = {22U, 1U, 2U, 3U};
    const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
    cplat_ipv4_endpoint sender = {};
    potr_packet packet = {};
    std::vector<int> recorded; /* 通信記録へ渡した結果 */
    int records_at_output = -1;

    // [状態確認] - peers_mutex を作成できること。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx->peers_mutex));
    ctx->service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx->role = POTR_ROLE_RECEIVER;
    ctx->health_interval.value = timespan_ms(1000U);
    ctx->health_interval.control = POTR_TIME_CONTROL_VALUE;
    ctx->trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(0x300);
    packet.service_id = 42;
    packet.session_id = 5U;
    packet.session_tv_sec = 700;
    packet.flags = POTR_FLAG_HANDSHAKE;
    packet.payload = payload;
    packet.payload_size = static_cast<uint16_t>(sizeof(payload));
    sender.address = 0x0100007FU;
    sender.port = 0x3930U;

    // [状態] - 再試行の間隔が 1 秒で、通信記録を有効にした双方向 UDP のサーバー側が、セッション 5 の HANDSHAKE を受信する条件を用意する。
    // [状態] - cplat_monotonic_time_now() から、1500 [ms] の単調時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(DoAll(SetArgPointee<0>(monotonic_ms(1500U)), Return(CPLAT_OK)));

    // [状態] - potr_internal_auth_session_create() から認証セッションを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(kFakeSession), Return(POTR_OK)));

    // [状態] - potr_internal_auth_session_receive() から認証の進行中を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(POTR_INTERNAL_AUTH_STATE_IN_PROGRESS), Return(POTR_OK)));

    // [状態] - potr_internal_auth_session_take_output() から、その時点の記録の件数を残し、出力なし (0 byte) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_take_output(_, _, _, _))
        .WillByDefault(
            [&](Unused, Unused, Unused, size_t *out_size)
            {
                records_at_output = static_cast<int>(recorded.size());
                *out_size = 0U;
                return POTR_OK;
            });

    // [状態] - potr_internal_trace_point_record_recv() に渡された結果を、recorded へ残すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_trace_point_record_recv(ctx, 0, wire_header, _, &packet, &sender, _))
        .WillByDefault(WithArg<6>([&recorded](int result) { recorded.push_back(result); }));
    RecordSetup setup = {ctx, packet, mock_cplat, mock_porter};
    param.prepare(setup); // [状態] - param の名前が示す、受け入れる条件、または捨てる条件を作る。

    // Pre-Assert

    // Act
    // [手順] - potr_internal_certificate_receive() で HANDSHAKE を処理する。
    int actual_ret = potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - どの場合も、パケットを処理して POTR_OK を返すこと。

    // [確認_正常系] - 記録が 1 件だけで、値が param.expected_result であること。
    EXPECT_EQ((std::vector<int>{param.expected_result}), recorded);

    // [確認_正常系] - 応答を取り出す時点の記録の件数が、param.expected_records_at_output であること。
    EXPECT_EQ(param.expected_records_at_output, records_at_output);

    // Cleanup
    cplat_local_lock_dispose(ctx->peers_mutex);
    ctx->peers_mutex = nullptr;
}
// [サブ手順参照 名前=certificateTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Reasons, certificateHandshakeRecordTest, ValuesIn(kHandshakeRecordCases),
                         [](const TestParamInfo<HandshakeRecordCase> &param_info)
                         { return std::string(param_info.param.name); });

// グループ鍵のパケットを、受け入れた場合、再送攻撃の検査に合わない場合、長さが違う場合、番号が 0 の場合、予約が 0 でない場合、メモリが不足した場合、時計を読み取れない場合のそれぞれで、1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(certificateTest, receive_records_reason_of_discarded_group_key)
{
    // Arrange
    // [サブ手順参照 名前=certificateTest.SetUp]
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const uint8_t payload[POTR_INTERNAL_KEY_PAYLOAD_SIZE + POTR_CRYPTO_TAG_SIZE] = {};
    const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
    cplat_ipv4_endpoint sender = {};
    std::vector<int> recorded; /* 通信記録へ渡した結果 */
    size_t payload_size = sizeof(payload);
    uint8_t key_number = 1U;
    uint8_t reserved = 0U;
    int decrypt_result = CPLAT_OK;
    int clock_result = CPLAT_OK;
    ctx->service.type = POTR_TYPE_MULTICAST;
    ctx->role = POTR_ROLE_RECEIVER;
    ctx->certificate.session = kFakeSession;
    ctx->certificate.established = 1;
    ctx->certificate.peer_known = 1;
    ctx->trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(0x300);

    // [状態] - 通信記録を有効にした multicast の受信者が、識別子がすべて 0 のセッションの送信者と、認証を完了している条件を用意する。
    // [状態] - cplat_monotonic_time_now() から、clock_result を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&clock_result](cplat_monotonic_time *out)
            {
                *out = monotonic_ms(1500U);
                return clock_result;
            });

    // [状態] - cplat_crypto_decrypt() から、番号 key_number、予約の末尾 reserved、鍵 0xA5 の平文と、decrypt_result を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_crypto_decrypt(_, _, _, _, _, _, _, _))
        .WillByDefault(
            [&](uint8_t *out, size_t *out_size, Unused, Unused, Unused, Unused, Unused, Unused)
            {
                std::memset(out, 0xA5, POTR_INTERNAL_KEY_PAYLOAD_SIZE);
                out[0] = key_number;
                out[1] = 0U;
                out[2] = 0U;
                out[3] = reserved;
                *out_size = POTR_INTERNAL_KEY_PAYLOAD_SIZE;
                return decrypt_result;
            });

    // [状態] - potr_internal_trace_point_record_recv() に渡された結果を、recorded へ残すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_trace_point_record_recv(ctx, 0, wire_header, _, _, &sender, _))
        .WillByDefault(WithArg<6>([&recorded](int result) { recorded.push_back(result); }));
    const auto receive_key = [&](uint64_t counter)
    {
        potr_packet packet = {};

        packet.service_id = 42;
        packet.flags = POTR_FLAG_KEY | POTR_FLAG_ENCRYPTED;
        packet.payload = payload;
        packet.payload_size = static_cast<uint16_t>(payload_size);
        packet.tx_counter = counter;
        return potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);
    };

    // Pre-Assert

    // Act
    const int accepted_ret = receive_key(1U); // [手順] - 送出番号 1 の鍵のパケットを受信する。
    const int replayed_ret = receive_key(1U); // [手順] - 同じ送出番号の鍵のパケットを、もう一度受信する。
    payload_size = sizeof(payload) - 1U;
    const int short_ret = receive_key(2U); // [手順] - ペイロードが 1 バイト短い、送出番号 2 のパケットを受信する。
    payload_size = sizeof(payload) + 1U;
    const int long_ret = receive_key(2U); // [手順] - ペイロードが 1 バイト長い、送出番号 2 のパケットを受信する。
    payload_size = sizeof(payload);
    key_number = 0U;
    const int number_ret = receive_key(5U); // [手順] - 番号が 0 の、送出番号 5 のパケットを受信する。
    key_number = 2U;
    reserved = 1U;
    const int reserved_ret = receive_key(6U); // [手順] - 予約の末尾が 1 の、送出番号 6 のパケットを受信する。
    reserved = 0U;
    decrypt_result = CPLAT_ERR_OUT_OF_MEMORY;

    // [手順] - 開封の処理でメモリが不足する状態で、送出番号 7 のパケットを受信する。
    const int memory_ret = receive_key(7U);
    decrypt_result = CPLAT_OK;
    clock_result = CPLAT_ERR_UNKNOWN;
    const int clock_ret = receive_key(8U); // [手順] - 時計を読み取れない状態で、送出番号 8 の鍵のパケットを受信する。

    // Assert
    EXPECT_EQ(POTR_OK, accepted_ret); // [確認_正常系] - 受け入れた場合に POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, replayed_ret); // [確認_異常系] - 再送攻撃の検査に合わない場合に POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, short_ret);    // [確認_異常系] - ペイロードが短い場合に POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, long_ret);     // [確認_異常系] - ペイロードが長い場合に POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, number_ret);   // [確認_異常系] - 番号が 0 の場合に POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, reserved_ret); // [確認_異常系] - 予約が 0 でない場合に POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, memory_ret);   // [確認_異常系] - メモリが不足した場合に POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, clock_ret);    // [確認_異常系] - 時計を読み取れない場合に POTR_OK を返すこと。
    EXPECT_EQ(1U, ctx->group_keys.current.number); // [確認_正常系] - 番号 1 のグループ鍵を受け取っていること。
    EXPECT_EQ(0U, ctx->group_keys.next.number);    // [確認_異常系] - 予約が 0 でないパケットの鍵を保存しないこと。

    // [確認_異常系] - 記録が 1 回の受信につき 1 件で、順に、受け入れ、再送攻撃の検出、受け取らない形式が 4 件、資源の不足が 2 件であること。
    EXPECT_EQ(
        (std::vector<int>{POTR_TRACE_RESULT_OK, POTR_TRACE_DISCARD_REPLAY, POTR_TRACE_DISCARD_MALFORMED,
                          POTR_TRACE_DISCARD_MALFORMED, POTR_TRACE_DISCARD_MALFORMED, POTR_TRACE_DISCARD_MALFORMED,
                          POTR_TRACE_DISCARD_RESOURCE, POTR_TRACE_DISCARD_RESOURCE}),
        recorded);
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 受信者の返信を、受け入れた場合、再送攻撃の検査に合わない場合、長さが違う場合、番号が 0 の場合、待っていない番号の場合、知らない相手の場合のそれぞれで、1 件だけ記録し、全員の返信がそろった時点で鍵を替えることの確認
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_F(certificateTest, receive_switches_key_when_every_receiver_acknowledges)
{
    // Arrange
    // [サブ手順参照 名前=certificateTest.SetUp]
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const uint8_t payload[POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE + POTR_CRYPTO_TAG_SIZE + 1U] = {};
    const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
    cplat_ipv4_endpoint sender = {};
    std::vector<int> recorded; /* 通信記録へ渡した結果 */
    std::vector<int> rets;
    std::vector<unsigned> numbers; /* 受信のたびに調べた、いまの鍵の番号 */
    size_t payload_size = sizeof(payload) - 1U;
    uint8_t key_number = 2U;
    ctx->service.type = POTR_TYPE_MULTICAST;
    ctx->role = POTR_ROLE_SENDER;
    ctx->trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(0x300);
    ctx->group_keys.current.number = 1U;
    ctx->group_keys.next.number = 2U;
    ctx->group_key_renewal.distributing = 1;

    // [状態] - 通信記録を有効にした multicast の送信者が、セッション 1 と 2 の受信者へ番号 2 の鍵を配り、返信を待つ条件を用意する。
    for (uint32_t session_id = 1U; session_id <= 2U; session_id++)
    {
        potr_internal_receiver *receiver = static_cast<potr_internal_receiver *>(cplat_calloc(1U, sizeof(*receiver)));
        ASSERT_NE(nullptr, receiver); // [状態確認] - 受信者の領域を確保できること。
        receiver->session_id = session_id;
        receiver->certificate.session = kFakeSession;
        receiver->certificate.established = 1;
        receiver->certificate.peer_known = 1;
        receiver->certificate.key_number_waiting = 2U;

        /* 識別子の末尾 4 バイトは、ネットワーク バイト オーダーのセッション識別子。 */
        receiver->certificate.peer_identity[sizeof(receiver->certificate.peer_identity) - 1U] =
            static_cast<uint8_t>(session_id);
        receiver->next = ctx->receivers;
        ctx->receivers = receiver;
    }

    // [状態] - cplat_monotonic_time_now() から、1500 [ms] の単調時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(DoAll(SetArgPointee<0>(monotonic_ms(1500U)), Return(CPLAT_OK)));

    // [状態] - cplat_crypto_decrypt() から、番号 key_number の平文と CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_crypto_decrypt(_, _, _, _, _, _, _, _))
        .WillByDefault(
            [&](uint8_t *out, size_t *out_size, Unused, Unused, Unused, Unused, Unused, Unused)
            {
                std::memset(out, 0, POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE);
                out[0] = key_number;
                *out_size = POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE;
                return CPLAT_OK;
            });

    // [状態] - potr_internal_trace_point_record_recv() に渡された結果を、recorded へ残すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_trace_point_record_recv(ctx, 0, wire_header, _, _, &sender, _))
        .WillByDefault(WithArg<6>([&recorded](int result) { recorded.push_back(result); }));
    const auto receive_acknowledgement = [&](uint32_t session_id, uint64_t counter)
    {
        potr_packet packet = {};

        packet.service_id = 42;
        packet.session_id = session_id;
        packet.flags = POTR_FLAG_KEY_ACK | POTR_FLAG_ENCRYPTED;
        packet.payload = payload;
        packet.payload_size = static_cast<uint16_t>(payload_size);
        packet.tx_counter = counter;
        rets.push_back(potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0));
        numbers.push_back(ctx->group_keys.current.number);
    };

    // Pre-Assert

    // Act
    receive_acknowledgement(1U, 1U); // [手順] - セッション 1 の、送出番号 1 の返信を受信する。
    receive_acknowledgement(1U, 1U); // [手順] - 同じ返信を、もう一度受信する。
    receive_acknowledgement(3U, 1U); // [手順] - 知らないセッション 3 の返信を受信する。
    payload_size = sizeof(payload) - 2U;
    receive_acknowledgement(2U, 1U); // [手順] - ペイロードが 1 バイト短い、セッション 2 の返信を受信する。
    payload_size = sizeof(payload);
    receive_acknowledgement(2U, 1U); // [手順] - ペイロードが 1 バイト長い、セッション 2 の返信を受信する。
    payload_size = sizeof(payload) - 1U;
    key_number = 0U;
    receive_acknowledgement(2U, 2U); // [手順] - 番号が 0 の、セッション 2 の返信を受信する。
    key_number = 1U;
    receive_acknowledgement(2U, 3U); // [手順] - 待っていない番号 1 の、セッション 2 の返信を受信する。
    key_number = 2U;
    receive_acknowledgement(2U, 4U); // [手順] - 番号 2 の、セッション 2 の返信を受信する。
    const std::vector<unsigned> distributed_numbers = numbers;
    ctx->receivers->certificate.key_number_waiting = 2U;
    key_number = 1U;

    // [手順] - セッション 2 がいまの鍵 (番号 2) を受け取り直す状態で、前の番号 1 の返信を受信する。
    receive_acknowledgement(2U, 5U);

    // Assert
    EXPECT_EQ(std::vector<int>(9U, POTR_OK), rets); // [確認_正常系] - 9 回とも、パケットを処理して POTR_OK を返すこと。

    // [確認_正常系] - 7 回目まではいまの鍵の番号が 1 のままで、全員の返信がそろった 8 回目に 2 へ替わること。
    EXPECT_EQ((std::vector<unsigned>{1U, 1U, 1U, 1U, 1U, 1U, 1U, 2U}), distributed_numbers);

    // [確認_正常系] - 前の番号の返信では、番号 2 の返信を待つ状態が変わらないこと。
    EXPECT_EQ(2U, ctx->receivers->certificate.key_number_waiting);
    EXPECT_EQ(0, ctx->group_key_renewal.distributing); // [確認_正常系] - 鍵の配布が終わっていること。

    // [確認_異常系] - 記録が 1 回の受信につき 1 件で、順に、受け入れ、再送攻撃の検出、認証の失敗、受け取らない形式が 3 件、受け入れが 3 件であること。
    EXPECT_EQ(
        (std::vector<int>{POTR_TRACE_RESULT_OK, POTR_TRACE_DISCARD_REPLAY, POTR_TRACE_DISCARD_AUTHENTICATION,
                          POTR_TRACE_DISCARD_MALFORMED, POTR_TRACE_DISCARD_MALFORMED, POTR_TRACE_DISCARD_MALFORMED,
                          POTR_TRACE_RESULT_OK, POTR_TRACE_RESULT_OK, POTR_TRACE_RESULT_OK}),
        recorded);
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 鍵の配布中に受信者が鍵の確立をやり直した場合も、その受信者の返信を待ち、鍵を替えないことの確認
// potr-req: id=POTR-SECURITY-FUNC-020; uuid=4d4c5eac-4047-4837-a347-5b8a7d9b7e27
TEST_F(certificateTest, restarted_receiver_is_still_awaited)
{
    // Arrange
    // [サブ手順参照 名前=certificateTest.SetUp]
    NiceMock<Mock_porter> mock_porter;
    ctx->service.type = POTR_TYPE_MULTICAST;
    ctx->role = POTR_ROLE_SENDER;
    ctx->group_keys.current.number = 1U;
    ctx->group_keys.next.number = 2U;
    ctx->group_key_renewal.distributing = 1;

    // [状態] - multicast の送信者が、2 局の受信者へ番号 2 の鍵を配り、返信を待つ条件を用意する。
    for (uint32_t session_id = 1U; session_id <= 2U; session_id++)
    {
        potr_internal_receiver *receiver = static_cast<potr_internal_receiver *>(cplat_calloc(1U, sizeof(*receiver)));
        ASSERT_NE(nullptr, receiver); // [状態確認] - 受信者の領域を確保できること。
        receiver->session_id = session_id;
        receiver->certificate.session = kFakeSession;
        receiver->certificate.established = 1;
        receiver->certificate.key_number_waiting = 2U;
        receiver->next = ctx->receivers;
        ctx->receivers = receiver;
    }

    potr_internal_receiver *restarted_receiver = ctx->receivers;
    potr_internal_certificate_state *restarted = &restarted_receiver->certificate;
    restarted_receiver->active = 1;

    // [状態] - やり直す受信者が、送出上限を知らせている状態にする。
    restarted_receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 5U;
    potr_internal_certificate_state *other = &ctx->receivers->next->certificate;

    // Pre-Assert

    // Act
    // [手順] - 一方の受信者の鍵の確立をやり直させ、もう一方の受信者の返信を反映する。
    potr_internal_group_key_renewal_restart_receiver_locked(ctx, restarted, restarted_receiver, monotonic_ms(100U));
    potr_internal_group_key_renewal_acknowledge_locked(ctx, other, 2U, monotonic_ms(100U));

    // Assert
    EXPECT_EQ(nullptr, restarted->session); // [確認_正常系] - やり直した受信者の、古い認証セッションを破棄すること。

    // [確認_正常系] - やり直した受信者の、保持していた送出上限を捨てること。
    EXPECT_EQ(0U, restarted_receiver->flow_send_limit);
    EXPECT_EQ(0, restarted_receiver->active); // [確認_正常系] - やり直した受信者が、活動中でなくなること。

    // [確認_正常系] - いまの鍵の番号が 1 のままであること。
    EXPECT_EQ(1U, ctx->group_keys.current.number);
    EXPECT_EQ(1, ctx->group_key_renewal.distributing); // [確認_正常系] - 鍵の配布が続いていること。
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 監視を無効にした受信者が、知らない番号の鍵のパケットを受けたまま 10 秒を過ぎた場合に限り、鍵の確立をやり直すことの確認
// potr-req: id=POTR-SECURITY-FUNC-020; uuid=4d4c5eac-4047-4837-a347-5b8a7d9b7e27
TEST_F(certificateTest, tick_unmonitored_receiver_recovers_lost_group_key)
{
    // Arrange
    // [サブ手順参照 名前=certificateTest.SetUp]
    NiceMock<Mock_porter> mock_porter;
    PrepareClient(mock_porter, 500U); // [サブ手順参照 名前=certificateTest.PrepareClient]
    ctx->service.type = POTR_TYPE_MULTICAST;
    ctx->health_timeout.control = POTR_TIME_CONTROL_DISABLED;
    ctx->certificate.session = kFakeSession;
    ctx->certificate.established = 1;
    ctx->certificate.retry_at = monotonic_ms(0U);
    ctx->group_keys.current.number = 1U;
    ctx->group_keys.authenticated_at = monotonic_ms(1000U);

    // [状態] - 監視を無効にした multicast の受信者が、時刻 1000 [ms] に、番号 1 の鍵で最後に認証した状態を用意する。
    // [状態] - potr_internal_auth_session_get_timeout() から再送の期限の未到来 (残り 500 [ms]) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(1), SetArgPointee<2>(timespan_ms(500U)), Return(POTR_OK)));

    // Pre-Assert

    // Act
    potr_internal_certificate_tick(ctx, monotonic_ms(20000U)); // [手順] - 知らない番号を受けずに 19 秒が過ぎる。
    const potr_internal_auth_session *const quiet_session = ctx->certificate.session;
    ctx->group_keys.unknown_key_received = 1;                  // [手順] - 知らない番号の鍵のパケットを受ける。
    potr_internal_certificate_tick(ctx, monotonic_ms(10999U)); // [手順] - 最後の認証から 9999 [ms] の時点で処理する。
    const potr_internal_auth_session *const early_session = ctx->certificate.session;
    potr_internal_certificate_tick(ctx, monotonic_ms(11000U)); // [手順] - 最後の認証から 10000 [ms] の時点で処理する。

    // Assert
    // [確認_正常系] - 知らない番号を受けていない間は、認証セッションが替わらないこと。
    EXPECT_EQ(kFakeSession, quiet_session);
    EXPECT_EQ(kFakeSession, early_session); // [確認_正常系] - 10 秒が過ぎるまでは、認証セッションが替わらないこと。

    // [確認_正常系] - 10 秒が過ぎた時点で、認証セッションが新しい試行のものに替わること。
    EXPECT_EQ(kNewSession, ctx->certificate.session);
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 鍵のパケットを使わない役割や通信種別では、受け取らない種別として、N 対 1 で拒否中の相手からの場合は拒否として、1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(certificateTest, receive_records_group_key_of_unused_role)
{
    // Arrange
    // [サブ手順参照 名前=certificateTest.SetUp]
    struct Case
    {
        potr_type type;
        potr_role role;
        int refused; /* 遅いピアとして拒否中か */
        int expected_result;
    };

    // [状態] - グループ鍵を送る側、グループ鍵を使わない通信種別、N 対 1 のサーバーと、その相手が拒否中の場合の条件を用意する。
    const Case cases[] = {
        {POTR_TYPE_MULTICAST, POTR_ROLE_SENDER, 0, POTR_TRACE_DISCARD_MALFORMED},
        {POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER, 0, POTR_TRACE_DISCARD_MALFORMED},
        {POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_RECEIVER, 0, POTR_TRACE_DISCARD_MALFORMED},
        {POTR_TYPE_UNICAST_BIDIR_N1, POTR_ROLE_RECEIVER, 0, POTR_TRACE_DISCARD_MALFORMED},
        {POTR_TYPE_UNICAST_BIDIR_N1, POTR_ROLE_RECEIVER, 1, POTR_TRACE_DISCARD_REFUSED},
    };
    const uint8_t payload[POTR_INTERNAL_KEY_PAYLOAD_SIZE + POTR_CRYPTO_TAG_SIZE] = {};
    const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
    cplat_ipv4_endpoint sender = {};

    // [状態確認] - peers_mutex を作成できること。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx->peers_mutex));
    ctx->certificate.session = kFakeSession;
    ctx->certificate.established = 1;
    ctx->certificate.peer_known = 1;
    ctx->max_peers = 2;
    ctx->trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(0x300);

    for (const auto &item : cases)
    {
        SCOPED_TRACE(Message() << "type " << item.type << ", role " << item.role << ", refused " << item.refused);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_packet packet = {};
        ctx->service.type = item.type;
        ctx->role = item.role;
        ctx->is_multi_peer = 0;

        if (item.type == POTR_TYPE_UNICAST_BIDIR_N1)
        {
            ctx->is_multi_peer = 1;
        }

        packet.service_id = 42;
        packet.flags = POTR_FLAG_KEY | POTR_FLAG_ENCRYPTED;
        packet.payload = payload;
        packet.payload_size = static_cast<uint16_t>(sizeof(payload));

        // [状態] - potr_internal_flow_control_slow_peer_rejected_locked() から、条件ごとの refused を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_flow_control_slow_peer_rejected_locked(ctx, _, _, _))
            .WillByDefault(Return(item.refused));

        // Pre-Assert
        // [Pre-Assert確認_異常系 回数=5] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);

        // [Pre-Assert確認_異常系 回数=5] - potr_internal_trace_point_record_recv() が、条件ごとの expected_result を指定して 1 回だけ呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(ctx, 0, wire_header, _, &packet, &sender,
                                                                       item.expected_result))
            .Times(1);

        // Act
        // [手順] - 鍵のパケットを受信する。
        const int actual_ret = potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);

        // Assert
        EXPECT_EQ(POTR_OK, actual_ret);                // [確認_異常系 回数=5] - パケットを処理して POTR_OK を返すこと。
        EXPECT_EQ(0U, ctx->group_keys.current.number); // [確認_異常系 回数=5] - グループ鍵を受け取らないこと。
    }

    // Cleanup
    cplat_local_lock_dispose(ctx->peers_mutex);
    ctx->peers_mutex = nullptr;
}
// [サブ手順参照 名前=certificateTest.TearDown]

// 証明書方式でないサービスに届いた鍵のパケットを受け取らない種別として、HANDSHAKE を認証の失敗として、1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(certificateTest, receive_records_packets_of_other_auth_method)
{
    // Arrange
    // [サブ手順参照 名前=certificateTest.SetUp]
    // [状態] - 事前共有鍵方式の multicast と unicast_raw_group の各サービスに、鍵のパケットと HANDSHAKE が届く条件を用意する。
    const potr_type types[] = {POTR_TYPE_MULTICAST, POTR_TYPE_UNICAST_RAW_GROUP};
    const uint16_t kinds[] = {POTR_FLAG_KEY | POTR_FLAG_ENCRYPTED, POTR_FLAG_HANDSHAKE};
    const int expected_results[] = {POTR_TRACE_DISCARD_MALFORMED, POTR_TRACE_DISCARD_AUTHENTICATION};
    const uint8_t payload[POTR_INTERNAL_KEY_PAYLOAD_SIZE + POTR_CRYPTO_TAG_SIZE] = {};
    const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
    cplat_ipv4_endpoint sender = {};
    ctx->service.auth = POTR_AUTH_PSK;
    ctx->role = POTR_ROLE_RECEIVER;
    ctx->trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(0x300);

    for (const auto type : types)
    {
        for (size_t i = 0U; i < 2U; i++)
        {
            SCOPED_TRACE(Message() << "type " << type << ", flags " << kinds[i]);
            NiceMock<Mock_cplat> mock_cplat;
            NiceMock<Mock_porter> mock_porter;
            potr_packet packet = {};
            ctx->service.type = type;
            packet.service_id = 42;
            packet.flags = kinds[i];
            packet.payload = payload;
            packet.payload_size = static_cast<uint16_t>(sizeof(payload));

            // Pre-Assert
            // [Pre-Assert確認_異常系 回数=2*2] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
            EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);

            // [Pre-Assert確認_異常系 回数=2*2] - potr_internal_trace_point_record_recv() が、種別ごとの expected_results[i] を指定して 1 回だけ呼び出されること。
            EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(ctx, 0, wire_header, _, &packet, &sender,
                                                                           expected_results[i]))
                .Times(1);

            // Act
            // [手順] - パケットを受信する。
            const int actual_ret = potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);

            // Assert
            EXPECT_EQ(POTR_OK, actual_ret); // [確認_異常系 回数=2*2] - パケットを処理して POTR_OK を返すこと。
        }
    }
}
// [サブ手順参照 名前=certificateTest.TearDown]

namespace
{
/** TCP の鍵の確立で受けたパケットと、通信記録に残す値の条件です。 */
struct ConnectRecordCase
{
    const char *name;
    void (*prepare)(RecordSetup &setup);
    std::vector<int> expected_results; /* 記録する値。続くパケットを読み取る場合は 2 件 */
    int expected_ret;
    int reads_second; /* 続くパケットを読み取れるか */
};

void PrintTo(const ConnectRecordCase &, std::ostream *);
void PrintTo(const ConnectRecordCase &p, std::ostream *os)
{
    *os << "name: " << p.name << ", expected_ret: " << p.expected_ret << ", reads_second: " << p.reads_second;
}

/** 続くパケットの読み取りまで進まない条件です。 */
ConnectRecordCase first_only(const char *name, void (*prepare)(RecordSetup &setup), int expected_result,
                             int expected_ret)
{
    return ConnectRecordCase{name, prepare, {expected_result}, expected_ret, 0};
}
} // namespace

class certificateConnectRecordTest : public certificateTest, public WithParamInterface<ConnectRecordCase>
{
};

// TCP の鍵の確立で受けたパケットを、受け入れた場合も捨てた場合も 1 件だけ、捨てた理由とともに記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_P(certificateConnectRecordTest, stream_packet_is_recorded_once_with_reason)
{
    // Arrange
    // [サブ手順参照 名前=certificateTest.SetUp]
    const ConnectRecordCase &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int watch_token = 0;
    int cancel_token = 0;
    cplat_socket_watch *watch = reinterpret_cast<cplat_socket_watch *>(&watch_token);
    cplat_socket_wait_cancel *cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_token);
    const uint8_t payload[] = {22U, 1U, 2U, 3U};
    const uint8_t first_wire[POTR_PACKET_HEADER_SIZE + sizeof(payload)] = {};
    potr_packet first = {};
    std::vector<int> recorded; /* 通信記録へ渡した結果 */
    int reads = 0;
    ctx->service.type = POTR_TYPE_TCP_BIDIR;
    ctx->role = POTR_ROLE_RECEIVER;
    ctx->trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(0x300);
    first.service_id = 42;
    first.session_id = 5U;
    first.flags = POTR_FLAG_HANDSHAKE;
    first.payload = payload;
    first.payload_size = static_cast<uint16_t>(sizeof(payload));
    potr_packet second = first;
    second.session_id = 6U;

    // [状態] - 通信記録を有効にした TCP_BIDIR の待ち受け側が、セッション 5 の HANDSHAKE を先読みし、続けてセッション 6 の HANDSHAKE を受ける条件を用意する。
    // [状態] - cplat_monotonic_time_now() から、1500 [ms] の単調時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(DoAll(SetArgPointee<0>(monotonic_ms(1500U)), Return(CPLAT_OK)));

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

    // [状態] - cplat_socket_recv() から、param.reads_second が 1 の場合だけ、ペイロード長が 4 のヘッダーと 4 バイトのペイロードを返し、その後は相手の切断として長さ 0 を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_recv(_, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket, void *out, size_t want, size_t *received, cplat_error *)
            {
                reads++;
                *received = 0U;
                if (param.reads_second != 0 && reads <= 2)
                {
                    std::memset(out, 0, want);
                    if (reads == 1)
                    {
                        static_cast<uint8_t *>(out)[POTR_PACKET_PAYLOAD_SIZE_OFFSET + 1U] = 4U;
                    }
                    *received = want;
                }
                return CPLAT_OK;
            });

    // [状態] - potr_internal_packet_parse() から、セッション 6 の HANDSHAKE を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(second), Return(POTR_OK)));

    // [状態] - potr_internal_trace_point_record_recv() に渡された結果を、recorded へ残すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_trace_point_record_recv(ctx, 0, NotNull(), _, _, nullptr, _))
        .WillByDefault(WithArg<6>([&recorded](int result) { recorded.push_back(result); }));
    RecordSetup setup = {ctx, first, mock_cplat, mock_porter};
    param.prepare(setup); // [状態] - param の名前が示す、受け入れる条件、または捨てる条件を作る。

    // Pre-Assert

    // Act
    // [手順] - potr_internal_certificate_connect() で、鍵の確立を進める。
    int actual_ret =
        potr_internal_certificate_connect(ctx, static_cast<cplat_socket>(7), watch, cancel, 0, &first, first_wire);

    // Assert
    EXPECT_EQ(param.expected_ret, actual_ret); // [確認_正常系] - 戻り値が param.expected_ret であること。

    // [確認_正常系] - 記録が、受けたパケット 1 個につき 1 件で、値が param.expected_results であること。
    EXPECT_EQ(param.expected_results, recorded);
}
// [サブ手順参照 名前=certificateTest.TearDown]

INSTANTIATE_TEST_SUITE_P(
    Reasons, certificateConnectRecordTest,
    Values(first_only(
               "accepted", [](RecordSetup &) {}, POTR_TRACE_RESULT_OK, POTR_ERR_EOF),
           ConnectRecordCase{"other_session_follows",
                             [](RecordSetup &) {},
                             {POTR_TRACE_RESULT_OK, POTR_TRACE_DISCARD_SOURCE_MISMATCH},
                             POTR_ERR_PROTOCOL,
                             1},
           first_only(
               "out_of_memory",
               [](RecordSetup &setup)
               {
                   ON_CALL(setup.mock_cplat, cplat_malloc(POTR_PACKET_HEADER_SIZE + kMaxPayload))
                       .WillByDefault(Return(nullptr));
               },
               POTR_TRACE_DISCARD_RESOURCE, POTR_ERR_OUT_OF_MEMORY),
           first_only(
               "previous_connection_remains",
               [](RecordSetup &setup)
               {
                   setup.ctx->certificate.established = 1;
                   cplat_atomic_store_i32(&setup.ctx->tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELEASE);
               },
               POTR_TRACE_DISCARD_REFUSED, POTR_ERR_PROTOCOL),
           first_only(
               "clock_failure", [](RecordSetup &setup)
               { ON_CALL(setup.mock_cplat, cplat_monotonic_time_now(_)).WillByDefault(Return(CPLAT_ERR_UNKNOWN)); },
               POTR_TRACE_DISCARD_RESOURCE, POTR_ERR_IO),
           first_only(
               "session_shortage",
               [](RecordSetup &setup)
               {
                   ON_CALL(setup.mock_porter, potr_internal_auth_session_create(_, _, _, _))
                       .WillByDefault(Return(POTR_ERR_OUT_OF_MEMORY));
               },
               POTR_TRACE_DISCARD_RESOURCE, POTR_ERR_OUT_OF_MEMORY),
           first_only(
               "other_service", [](RecordSetup &setup) { setup.packet.service_id = 43; },
               POTR_TRACE_DISCARD_SERVICE_MISMATCH, POTR_ERR_PROTOCOL),
           first_only(
               "other_kind", [](RecordSetup &setup) { setup.packet.flags = POTR_FLAG_PING; },
               POTR_TRACE_DISCARD_AUTHENTICATION, POTR_ERR_PROTOCOL),
           first_only(
               "unused_key", [](RecordSetup &setup) { setup.packet.flags = POTR_FLAG_KEY | POTR_FLAG_ENCRYPTED; },
               POTR_TRACE_DISCARD_MALFORMED, POTR_ERR_PROTOCOL),
           first_only(
               "empty_payload", [](RecordSetup &setup) { setup.packet.payload_size = 0U; },
               POTR_TRACE_DISCARD_MALFORMED, POTR_ERR_PROTOCOL),
           first_only(
               "authentication_failure",
               [](RecordSetup &setup)
               {
                   ON_CALL(setup.mock_porter, potr_internal_auth_session_receive(_, _, _, _))
                       .WillByDefault(DoAll(SetArgPointee<3>(POTR_INTERNAL_AUTH_STATE_FAILED), Return(POTR_OK)));
               },
               POTR_TRACE_DISCARD_AUTHENTICATION, POTR_ERR_PROTOCOL)),
    [](const TestParamInfo<ConnectRecordCase> &param_info) { return std::string(param_info.param.name); });

/** 自端の証明書の一覧の大きさと、サービスを開けるかどうかの組です。 */
struct certificate_list_case
{
    const char *name;
    potr_type type;
    int measure_result;
    size_t count;
    size_t size;
    int expected_result;
    int expected_errors;
};

void PrintTo(const certificate_list_case &value, std::ostream *output);
void PrintTo(const certificate_list_case &value, std::ostream *output)
{
    *output << "name: " << value.name << ", size: " << value.size;
}

class certificateListTest : public certificateTest, public WithParamInterface<certificate_list_case>
{
};

// 自端の証明書の一覧が 16,384 バイトなら認証情報を使え、超えると記録を残して POTR_ERR_INVALID_CONFIG を返すことの確認
// [サブ手順参照 名前=certificateTest.SetUp]
TEST_P(certificateListTest, initialize_checks_own_certificate_list_size)
{
    // Arrange
    const certificate_list_case &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_internal_auth_credentials *const fake_credentials = reinterpret_cast<potr_internal_auth_credentials *>(0x3000);
    potr_service_def service = {};
    service.auth = POTR_AUTH_CERT;
    service.type = param.type;
    ctx->service.type = param.type; // [状態] - 種別を param.type とする。
    ctx->role = POTR_ROLE_RECEIVER;
    ctx->service.service_id = 1001;

    // [状態] - initialize が作成し直すため、共通の準備で作成した certificate_mutex を破棄する。
    cplat_local_lock_dispose(ctx->certificate_mutex);
    ctx->certificate_mutex = nullptr;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_auth_credentials_create() が 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_auth_credentials_create() から、認証情報を格納して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_auth_credentials_create(_, _, _))
        .WillOnce(DoAll(SetArgPointee<2>(fake_credentials), Return(POTR_OK)));

    // [Pre-Assert確認_正常系] - potr_internal_auth_credentials_measure_certificate_list() が、作成した認証情報を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - param の証明書の数、一覧の大きさ、結果コードを返す。
    EXPECT_CALL(mock_porter, potr_internal_auth_credentials_measure_certificate_list(fake_credentials, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(param.count), SetArgPointee<2>(param.size), Return(param.measure_result)));

    // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());

    // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が、ERROR と、仕様の文言で終わる文字列を指定して param.expected_errors 回呼び出されること。
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, nullptr,
                                       EndsWith("] certificate: certificate list too large (service_id=1001 size=16385"
                                                " limit=16384 certificates=3);"
                                                " reduce the certificates in cert_file or ca_file")))
        .Times(param.expected_errors);

    // Act
    // [手順] - potr_internal_certificate_initialize() を呼び出す。
    const int actual_ret = potr_internal_certificate_initialize(ctx, &service);

    // Assert
    // [確認_正常系] - potr_internal_certificate_initialize() の戻り値が param.expected_result と一致すること。
    EXPECT_EQ(param.expected_result, actual_ret);

    // [確認_正常系] - ctx->credentials が fake_credentials と一致すること。(失敗時も、解放する認証情報をコンテキストが持つことの確認)
    EXPECT_EQ(fake_credentials, ctx->credentials);
}
// [サブ手順参照 名前=certificateTest.TearDown]

INSTANTIATE_TEST_SUITE_P(
    Sizes, certificateListTest,
    Values(certificate_list_case{"udp_limit", POTR_TYPE_UNICAST, POTR_OK, 3U, 16384U, POTR_OK, 0},
           certificate_list_case{"udp_over_limit", POTR_TYPE_UNICAST, POTR_OK, 3U, 16385U, POTR_ERR_INVALID_CONFIG, 1},
           certificate_list_case{"tcp_limit", POTR_TYPE_TCP, POTR_OK, 3U, 16384U, POTR_OK, 0},
           certificate_list_case{"tcp_over_limit", POTR_TYPE_TCP, POTR_OK, 3U, 16385U, POTR_ERR_INVALID_CONFIG, 1},
           certificate_list_case{"measure_failure", POTR_TYPE_UNICAST, POTR_ERR_OUT_OF_MEMORY, 0U, 0U,
                                 POTR_ERR_OUT_OF_MEMORY, 0}),
    [](const TestParamInfo<certificate_list_case> &param_info) { return std::string(param_info.param.name); });
