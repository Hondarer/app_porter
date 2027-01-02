/**
 *******************************************************************************
 *  @file           certificateGroupTest.cc
 *  @brief          GROUP の証明書方式のハンドシェイクについて、やり直し、再送、複製の扱いを検証します。
 *
 *  認証の処理は mock_porter の mock で置き換え、認証の状態と出力をテストが決めます。
 *  時刻はテストが指定するため、実時間を待ちません。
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
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/potr_context.h>
#include <porter/protocol/packet.h>
#include <porter/security/certificate.h>
#include <porter/security/group_key.h>
#include <porter/trace/trace_point.h>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace testing;

namespace
{

/** 自局または相手とする固定のメンバーの ID (小さい側)。 */
constexpr uint32_t kSmallMember = 1U;

/** 自局または相手とする固定のメンバーの ID (大きい側)。 */
constexpr uint32_t kLargeMember = 2U;

/** 相手のセッションの識別子。 */
constexpr uint32_t kPeerSessionId = 0x55U;

/** 開始側の再試行の間隔 [ms]。 */
constexpr uint32_t kRetryIntervalMs = 1000U;

/** 同時に使える仮の枠とピアの数。 */
constexpr int kMaxPeers = 2;

/** 確立済みの認証セッションの番号。 */
constexpr uintptr_t kEstablishedSession = 9U;

/** 認証セッションの代わりに渡す値。mock だけが受け取り、参照しない。 */
potr_internal_auth_session *fakeSession(uintptr_t number)
{
    return reinterpret_cast<potr_internal_auth_session *>(0x1000U * number);
}

/** ミリ秒単位の値を単調時刻へ変換します。 */
cplat_monotonic_time monotonicMs(uint32_t milliseconds)
{
    return cplat_monotonic_time{static_cast<int64_t>(milliseconds / 1000U),
                                static_cast<int64_t>(milliseconds % 1000U) * 1000000};
}

/** 乱数がすべて random_byte の、断片化していない ClientHello を作ります。 */
std::vector<uint8_t> clientHello(uint8_t random_byte)
{
    std::vector<uint8_t> payload(80U, 0U);

    payload[0] = 22U; /* handshake のレコード */
    payload[13] = 1U; /* ClientHello */
    std::memset(payload.data() + 27U, random_byte, POTR_INTERNAL_DTLS_RANDOM_SIZE);

    return payload;
}

/** 相手の最後の flight に当たる、暗号化済みの handshake のレコードを作ります。 */
std::vector<uint8_t> finalFlight()
{
    std::vector<uint8_t> payload(60U, 0U);

    payload[0] = 22U; /* handshake のレコード */
    payload[4] = 1U;  /* epoch 1 */

    return payload;
}

} // namespace

class certificateGroupTest : public Test
{
  protected:
    // [サブ手順 名前=certificateGroupTest.SetUp]
    void SetUp() override
    {
        ctx = static_cast<potr_context *>(std::calloc(1U, sizeof(potr_context)));
        ASSERT_NE(nullptr, ctx); // [状態確認] - コンテキストを確保できること。
        ctx->service.auth = POTR_AUTH_CERT;
        ctx->service.type = POTR_TYPE_UNICAST_RAW_GROUP;
        ctx->service.service_id = 42;
        ctx->service.port = 12345U;
        ctx->global.max_payload = 1400U;
        ctx->role = POTR_ROLE_MEMBER;
        ctx->is_multi_peer = 1;
        ctx->n_path = 2;
        ctx->sock[0] = static_cast<cplat_socket>(7);
        ctx->sock[1] = static_cast<cplat_socket>(8);
        ctx->session_id = 0x99U;
        ctx->session_ts.tv_sec = 1000;
        ctx->peers = peers;
        ctx->max_peers = kMaxPeers;
        ctx->group_handshakes = handshakes;
        ctx->group_members = members;
        ctx->group_member_count = 2U;
        ctx->health_interval.control = POTR_TIME_CONTROL_VALUE;
        ctx->health_interval.value = cplat_timespan{kRetryIntervalMs / 1000U, 0};
        ctx->health_timeout.control = POTR_TIME_CONTROL_VALUE;
        ctx->health_timeout.value = cplat_timespan{10, 0};
        members[0].member_id = kSmallMember;
        members[1].member_id = kLargeMember;
        members[0].path_present[0] = 1U;
        members[0].path_present[1] = 1U;
        members[1].path_present[0] = 1U;
        members[1].path_present[1] = 1U;
        peers[0].active = 1;
        peers[0].is_fixed = 1;
        peers[0].peer_id = 1U;
        potr_internal_tx_session_init(&ctx->tx_session);
        // [状態] - 固定のメンバー 1 と 2 を持ち、再試行の間隔が 1 秒、経路が 2 本の、証明書方式の unicast_raw_group を用意する。
        // [状態確認] - certificate_mutex を作成できること。
        ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx->certificate_mutex));
        // [状態確認] - callback_mutex を作成できること。
        ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx->callback_mutex));
        // [状態確認] - peers_mutex を作成できること。
        ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx->peers_mutex));

        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = now;
                    return CPLAT_OK;
                }); // [状態] - cplat_monotonic_time_now() から、テストが進める時刻を返すように既定動作を設定する。
        // [状態] - potr_internal_peer_find_group_fixed() から相手の固定のピアを返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_peer_find_group_fixed(_, _)).WillByDefault(Return(&peers[0]));
        // [状態] - potr_internal_auth_session_create() から、作成ごとに異なる認証セッションを返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
            .WillByDefault(
                [this](Unused, Unused, Unused, potr_internal_auth_session **session_out)
                {
                    created_count++;
                    *session_out = fakeSession(created_count);
                    return POTR_OK;
                });
        // [状態] - potr_internal_auth_session_receive() から、テストが決めた認証の状態を返し、出力を 1 件用意するように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _))
            .WillByDefault(
                [this](Unused, Unused, Unused, potr_internal_auth_state *state_out)
                {
                    *state_out = auth_state;
                    has_output = 1;
                    return POTR_OK;
                });
        // [状態] - potr_internal_auth_session_take_output() から、用意した出力を 1 回だけ返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_auth_session_take_output(_, _, _, _))
            .WillByDefault(
                [this](Unused, uint8_t *out, Unused, size_t *size_out)
                {
                    *size_out = 0U;
                    if (has_output != 0)
                    {
                        out[0] = 22U;
                        *size_out = 1U;
                        has_output = 0;
                    }

                    return POTR_OK;
                });
        // [状態] - potr_internal_auth_session_export_keys() から、0xC1 と 0x51 を並べた鍵を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_auth_session_export_keys(_, _, _, _, _))
            .WillByDefault(
                [](Unused, Unused, Unused, uint8_t *client_key, uint8_t *server_key)
                {
                    std::memset(client_key, 0xC1, POTR_CRYPTO_KEY_SIZE);
                    std::memset(server_key, 0x51, POTR_CRYPTO_KEY_SIZE);
                    return POTR_OK;
                });
        // [状態] - potr_internal_udp_sendto() が、送出した経路を記録して POTR_OK を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [this](Unused, int path_idx, Unused, Unused, Unused, Unused)
                {
                    sent_paths.push_back(path_idx);
                    return POTR_OK;
                });
    }
    // [サブ手順終了]

    // [サブ手順 名前=certificateGroupTest.TearDown]
    void TearDown() override
    {
        if (ctx == nullptr)
        {
            return;
        }

        // [手順] - 仮の枠とピアの認証の状態、ロック、コンテキストを破棄する。
        for (int i = 0; i < kMaxPeers; i++)
        {
            potr_internal_certificate_state_dispose(&handshakes[i].certificate);
            potr_internal_certificate_state_dispose(&peers[i].certificate);
        }

        cplat_local_lock_dispose(ctx->peers_mutex);
        cplat_local_lock_dispose(ctx->callback_mutex);
        cplat_local_lock_dispose(ctx->certificate_mutex);
        std::free(ctx);
        ctx = nullptr;
    }
    // [サブ手順終了]

    // [サブ手順 名前=certificateGroupTest.UseServer]
    void UseServer()
    {
        // [状態] - 自局を ID 2 とし、ID 1 の相手が開始する、開始側でない局にする。
        ctx->group_self_index = 1;
        ctx->self_member_id = kLargeMember;
        peers[0].member_id = kSmallMember;
    }
    // [サブ手順終了]

    // [サブ手順 名前=certificateGroupTest.UseClient]
    void UseClient()
    {
        // [状態] - 自局を ID 1 とし、ID 2 の相手へ自局から開始する、開始側の局にする。
        ctx->group_self_index = 0;
        ctx->self_member_id = kSmallMember;
        peers[0].member_id = kLargeMember;
    }
    // [サブ手順終了]

    // [サブ手順 名前=certificateGroupTest.EstablishPeer]
    void EstablishPeer(uint8_t client_random)
    {
        // [状態] - 相手のセッション 0x55 で、乱数が client_random の ClientHello による鍵 (受信の鍵 0x11) を確立済みにする。
        peers[0].peer_session_known = 1;
        peers[0].peer_session_id = kPeerSessionId;
        peers[0].peer_session_ts.tv_sec = 2000;
        peers[0].replay_window.known = 1;
        peers[0].send_drop_epoch = 5U;
        peers[0].certificate.established = 1;
        peers[0].certificate.session = fakeSession(kEstablishedSession);
        peers[0].certificate.local_identifier = ctx->session_id;
        peers[0].certificate.local_timestamp = ctx->session_ts;
        std::memset(peers[0].certificate.receive_key, 0x11, POTR_CRYPTO_KEY_SIZE);
        std::memset(peers[0].certificate.client_random, client_random, POTR_INTERNAL_DTLS_RANDOM_SIZE);
        peers[0].certificate.client_random_known = 1;
        peers[0].certificate.destination[0].address = 0x0100007FU;
        peers[0].certificate.destination[0].port = 0x3930U;
    }
    // [サブ手順終了]

    // [サブ手順 名前=certificateGroupTest.CollectRecords]
    void CollectRecords()
    {
        // [状態] - 通信記録を利用する状態にする。
        ctx->trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(0x300);
        // [状態] - potr_internal_trace_point_record_recv() に渡された結果を、recorded へ残すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_trace_point_record_recv(ctx, _, _, _, _, _, _))
            .WillByDefault(WithArg<6>([this](int result) { recorded.push_back(result); }));
    }
    // [サブ手順終了]

    /** 開始時刻が 2000 秒の相手のセッションからのハンドシェイクを、指定した時刻と経路で受信させる。 */
    int receiveAt(uint32_t milliseconds, const std::vector<uint8_t> &payload, int path_idx = 0,
                  uint32_t session_id = kPeerSessionId)
    {
        const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
        cplat_ipv4_endpoint sender = {};
        potr_packet packet = {};

        now = monotonicMs(milliseconds);
        packet.service_id = 42;
        packet.member_id = peers[0].member_id;
        packet.session_id = session_id;
        packet.session_tv_sec = 2000;
        packet.flags = POTR_FLAG_HANDSHAKE;
        packet.payload = payload.data();
        packet.payload_size = static_cast<uint16_t>(payload.size());
        sender.address = 0x0100007FU;
        sender.port = 0x3930U;

        return potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, path_idx);
    }

    /** 使用中の仮の枠の数を返す。 */
    int activeSlots() const
    {
        int count = 0;

        for (const potr_internal_group_handshake_slot &slot : handshakes)
        {
            count += slot.active;
        }

        return count;
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context *ctx = nullptr;
    potr_internal_peer_context peers[kMaxPeers] = {};
    potr_internal_group_handshake_slot handshakes[kMaxPeers] = {};
    potr_internal_group_member members[2] = {};
    cplat_monotonic_time now = {};
    potr_internal_auth_state auth_state = POTR_INTERNAL_AUTH_STATE_IN_PROGRESS;
    int has_output = 0; /**< 用意した出力が残っているなら 1。 */
    uintptr_t created_count = 0U;
    std::vector<int> sent_paths;
    std::vector<int> recorded; /**< 通信記録へ渡した、受信の結果。 */
};

// 相手が同じセッションでハンドシェイクをやり直して完了したら、確立済みでも新しい鍵へ替え、セッションの状態は残すことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, server_replaces_keys_when_same_session_completes_again)
{
    // Arrange
    UseServer();          // [サブ手順参照 名前=certificateGroupTest.UseServer]
    EstablishPeer(0xAAU); // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]

    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_peer_release_recv_state(_))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_peer_release_recv_state() が呼び出されないこと。

    // Act
    (void)receiveAt(100U, clientHello(0xBBU)); // [手順] - 時刻 100 [ms] に、乱数が違う ClientHello を受信する。
    uint8_t key_before_completion = peers[0].certificate.receive_key[0];
    auth_state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED;
    // [手順] - 時刻 200 [ms] に最後の flight を受信し、ハンドシェイクを完了させる。
    (void)receiveAt(200U, finalFlight());

    // Assert
    // [確認_正常系] - 完了の前の受信の鍵が 0x11 であること。(認証の前に確立済みの鍵を変更しないことの確認)
    EXPECT_EQ(0x11U, key_before_completion);
    // [確認_正常系] - 完了の後の受信の鍵が 0xC1 であること。
    EXPECT_EQ(0xC1U, peers[0].certificate.receive_key[0]);
    EXPECT_EQ(5U, peers[0].send_drop_epoch);    // [確認_正常系] - peers[0].send_drop_epoch が 5 のままであること。
    EXPECT_EQ(1, peers[0].replay_window.known); // [確認_正常系] - peers[0].replay_window.known が 1 のままであること。
    // [確認_正常系] - peers[0].last_recv_at が設定済みであること。(完了の時点から監視の期限を数えることの確認)
    EXPECT_TRUE(potr_internal_optional_monotonic_time_is_set(&peers[0].last_recv_at));
    EXPECT_EQ(0, activeSlots()); // [確認_正常系] - 使用中の仮の枠が 0 個であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 新しいセッションの鍵を採用する前に、callback_mutex を保持せずに、待たせていた DATA を渡し終えることの確認 (AC-10)
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, held_data_is_released_before_session_is_replaced)
{
    // Arrange
    UseServer();          // [サブ手順参照 名前=certificateGroupTest.UseServer]
    EstablishPeer(0xAAU); // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]
    int callback_mutex_depth = 0;
    int depth_at_release = -1;
    uint32_t session_at_release = 0U;
    // [状態] - callback_mutex の取得と解放から、保持の深さを数えて成功するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(ctx->callback_mutex, _))
        .WillByDefault(
            [&](cplat_local_lock *, cplat_timespan)
            {
                callback_mutex_depth++;
                return CPLAT_OK;
            });
    // [状態] - callback_mutex の解放で、保持の深さを 1 減らすように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(ctx->callback_mutex))
        .WillByDefault([&](cplat_local_lock *) { callback_mutex_depth--; });

    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_正常系] - 受信の状態の解放より前に、potr_internal_recv_release_held() が 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_recv_release_held() から、callback_mutex の保持の深さとセッションを残して戻る。
    EXPECT_CALL(mock_porter, potr_internal_recv_release_held(_, &peers[0]))
        .WillOnce(
            [&](potr_context *, potr_internal_peer_context *peer)
            {
                depth_at_release = callback_mutex_depth;
                session_at_release = peer->peer_session_id;
            });
    // [Pre-Assert確認_正常系] - potr_internal_peer_release_recv_state() が、その後に 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_peer_release_recv_state(&peers[0])).Times(1);

    // Act
    // [手順] - 識別子が大きい新しいセッション 0x56 の ClientHello と最後の flight を受信し、ハンドシェイクを完了させる。
    (void)receiveAt(100U, clientHello(0xBBU), 0, kPeerSessionId + 1U);
    auth_state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED;
    (void)receiveAt(200U, finalFlight(), 0, kPeerSessionId + 1U);

    // Assert
    // [確認_正常系] - 渡し終える時点で、callback_mutex を保持していないこと。(二重に取得しないことの確認)
    EXPECT_EQ(0, depth_at_release);
    EXPECT_EQ(kPeerSessionId,
              session_at_release);      // [確認_正常系] - 渡し終える時点のセッションが、前の 0x55 であること。
    EXPECT_EQ(0, callback_mutex_depth); // [確認_正常系] - 処理の後に、callback_mutex の取得と解放が釣り合うこと。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 同じセッションで鍵を確立し直した場合は、受信の状態を作り直さず、待たせていた DATA も渡さないことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, held_data_is_kept_when_same_session_rekeys)
{
    // Arrange
    UseServer();          // [サブ手順参照 名前=certificateGroupTest.UseServer]
    EstablishPeer(0xAAU); // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_recv_release_held() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_recv_release_held(_, _)).Times(0);
    // [Pre-Assert確認_正常系] - potr_internal_peer_release_recv_state() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_peer_release_recv_state(_)).Times(0);

    // Act
    // [手順] - 同じセッションの、別の乱数の ClientHello と最後の flight を受信し、ハンドシェイクを完了させる。
    (void)receiveAt(5000U, clientHello(0xBBU));
    auth_state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED;
    (void)receiveAt(5100U, finalFlight());

    // Assert
    // [確認_正常系] - 受信の鍵が、新しい鍵の 0xC1 であること。
    EXPECT_EQ(0xC1U, peers[0].certificate.receive_key[0]);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 再起動した相手のハンドシェイクが完了した時点で、前のセッションを終えて新しいセッションへ替えることの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, server_replaces_session_when_newer_session_completes)
{
    // Arrange
    UseServer();          // [サブ手順参照 名前=certificateGroupTest.UseServer]
    EstablishPeer(0xAAU); // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_peer_release_recv_state() が相手のピアを指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_peer_release_recv_state(&peers[0])).Times(1);

    // Act
    // [手順] - 時刻 100 [ms] に、識別子が大きい新しいセッション 0x56 の ClientHello を受信する。
    (void)receiveAt(100U, clientHello(0xBBU), 0, kPeerSessionId + 1U);
    uint32_t session_before_completion = peers[0].peer_session_id;
    uint8_t key_before_completion = peers[0].certificate.receive_key[0];
    auth_state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED;
    // [手順] - 時刻 200 [ms] に、新しいセッション 0x56 の最後の flight を受信し、ハンドシェイクを完了させる。
    (void)receiveAt(200U, finalFlight(), 0, kPeerSessionId + 1U);

    // Assert
    // [確認_正常系] - 完了の前の peers[0].peer_session_id が、前のセッション 0x55 のままであること。
    EXPECT_EQ(kPeerSessionId, session_before_completion);
    EXPECT_EQ(0x11U, key_before_completion); // [確認_正常系] - 完了の前の受信の鍵が 0x11 のままであること。
    // [確認_正常系] - 完了の後の peers[0].peer_session_id が、新しいセッション 0x56 であること。
    EXPECT_EQ(kPeerSessionId + 1U, peers[0].peer_session_id);
    // [確認_正常系] - 完了の後の受信の鍵が 0xC1 であること。
    EXPECT_EQ(0xC1U, peers[0].certificate.receive_key[0]);
    // [確認_正常系] - peers[0].send_drop_epoch が 6 であること。(前のセッション宛ての未送信の DATA を捨てることの確認)
    EXPECT_EQ(6U, peers[0].send_drop_epoch);
    // [確認_正常系] - peers[0].replay_window.known が 0 であること。(再送攻撃の検出の窓を作り直すことの確認)
    EXPECT_EQ(0, peers[0].replay_window.known);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 確立した後に相手の最後の flight が再び届いたら、仮の枠を使わず、確立済みの認証セッションで応答を送り直すことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, server_resends_last_flight_after_established)
{
    // Arrange
    UseServer();                                       // [サブ手順参照 名前=certificateGroupTest.UseServer]
    EstablishPeer(0xAAU);                              // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]
    auth_state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED; // [状態] - 認証セッションが確立済みを返すようにする。

    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_auth_session_create() が呼び出されないこと。
    // [Pre-Assert確認_正常系] - potr_internal_auth_session_receive() が確立済みの認証セッションを指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_receive(fakeSession(kEstablishedSession), _, _, _)).Times(1);

    // Act
    (void)receiveAt(100U, finalFlight()); // [手順] - 相手の最後の flight を、もう一度受信する。

    // Assert
    EXPECT_EQ(std::vector<int>({0}), sent_paths); // [確認_正常系] - 送出が経路 0 への 1 回であること。
    // [確認_正常系] - 受信の鍵が 0x11 のままであること。
    EXPECT_EQ(0x11U, peers[0].certificate.receive_key[0]);
    EXPECT_EQ(0, activeSlots()); // [確認_正常系] - 使用中の仮の枠が 0 個であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 確立した後に認証セッションが失敗しても、確立の状態と鍵を変更しないことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, server_keeps_keys_when_session_fails_after_established)
{
    // Arrange
    UseServer();                                  // [サブ手順参照 名前=certificateGroupTest.UseServer]
    EstablishPeer(0xAAU);                         // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]
    auth_state = POTR_INTERNAL_AUTH_STATE_FAILED; // [状態] - 認証セッションが失敗を返すようにする。

    // Pre-Assert

    // Act
    (void)receiveAt(100U, finalFlight()); // [手順] - 確立した後に、認証セッションを失敗させる flight を受信する。

    // Assert
    // [確認_異常系] - peers[0].certificate.established が 1 であること。
    EXPECT_EQ(1, peers[0].certificate.established);
    // [確認_異常系] - 受信の鍵が 0x11 のままであること。
    EXPECT_EQ(0x11U, peers[0].certificate.receive_key[0]);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 確立済みのハンドシェイクを始めた ClientHello の複製が遅れて届いても、新しい試行を始めないことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, server_ignores_late_duplicate_of_completed_client_hello)
{
    // Arrange
    UseServer();          // [サブ手順参照 名前=certificateGroupTest.UseServer]
    EstablishPeer(0xAAU); // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]

    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_auth_session_create() が呼び出されないこと。

    // Act
    // [手順] - 確立に使った ClientHello と同じ乱数の複製を、経路 1 で受信する。
    (void)receiveAt(100U, clientHello(0xAAU), 1);

    // Assert
    EXPECT_EQ(0, activeSlots()); // [確認_正常系] - 使用中の仮の枠が 0 個であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 開始側でない局は、ClientHello でないパケットでは仮の枠を使わないことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, server_does_not_use_slot_without_client_hello)
{
    // Arrange
    UseServer(); // [サブ手順参照 名前=certificateGroupTest.UseServer]

    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .Times(0); // [Pre-Assert確認_異常系] - potr_internal_auth_session_create() が呼び出されないこと。

    // Act
    (void)receiveAt(100U, finalFlight()); // [手順] - 未確立の相手から、ClientHello でないハンドシェイクを受信する。

    // Assert
    EXPECT_EQ(0, activeSlots()); // [確認_異常系] - 使用中の仮の枠が 0 個であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 開始側は、確立した後に別の経路から届いた flight の複製をきっかけに、新しい試行を始めないことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, client_does_not_start_attempt_from_received_flight)
{
    // Arrange
    UseClient();          // [サブ手順参照 名前=certificateGroupTest.UseClient]
    EstablishPeer(0xAAU); // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]

    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_auth_session_create() が呼び出されないこと。

    // Act
    (void)receiveAt(100U, finalFlight(), 1); // [手順] - 相手の最後の flight の複製を、経路 1 で受信する。

    // Assert
    EXPECT_EQ(0, activeSlots());     // [確認_正常系] - 使用中の仮の枠が 0 個であること。
    EXPECT_TRUE(sent_paths.empty()); // [確認_正常系] - 送出が 0 回であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 開始側でない局は、乱数が違う ClientHello を新しい試行として扱い、同じ乱数の ClientHello には届いた経路へ応答を送り直すことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, server_distinguishes_attempts_by_client_random)
{
    // Arrange
    UseServer(); // [サブ手順参照 名前=certificateGroupTest.UseServer]

    // Pre-Assert

    // Act
    // [手順] - 時刻 100 [ms] に、乱数 0xAA の ClientHello を経路 0 で受信する。
    (void)receiveAt(100U, clientHello(0xAAU));
    (void)receiveAt(101U, clientHello(0xAAU), 1); // [手順] - 時刻 101 [ms] に、同じ乱数の複製を経路 1 で受信する。
    uintptr_t created_by_duplicate = created_count;
    std::vector<int> sent_by_duplicate = sent_paths;
    // [手順] - 時刻 102 [ms] に、乱数 0xBB の ClientHello を経路 0 で受信する。
    (void)receiveAt(102U, clientHello(0xBBU));

    // Assert
    EXPECT_EQ(1U, created_by_duplicate); // [確認_正常系] - 複製を受けた時点の認証セッションの作成が 1 回であること。
    // [確認_正常系] - 複製を受けた時点の送出が、経路 0、経路 1 の順の 2 回であること。
    EXPECT_EQ(std::vector<int>({0, 1}), sent_by_duplicate);
    // [確認_正常系] - 乱数が違う ClientHello の後の認証セッションの作成が 2 回であること。
    EXPECT_EQ(2U, created_count);
    EXPECT_EQ(1, activeSlots()); // [確認_正常系] - 使用中の仮の枠が 1 個であること。
    // [確認_正常系] - 処理中の認証セッションが 2 回目に作成したものであること。
    EXPECT_EQ(fakeSession(2U), handshakes[0].certificate.session);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 開始側でない局は、DTLS の再送の期限が到来しても、時間による再送を行わないことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, server_does_not_retransmit_by_timer)
{
    // Arrange
    UseServer();                               // [サブ手順参照 名前=certificateGroupTest.UseServer]
    (void)receiveAt(100U, clientHello(0xAAU)); // [状態] - ClientHello を受信し、相手の応答を待つ試行を 1 つ用意する。
    // [状態] - potr_internal_auth_session_get_timeout() から再送の期限の到来 (残り 0 [ms]) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(1), SetArgPointee<2>(cplat_timespan_zero()), Return(POTR_OK)));

    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_auth_session_handle_timeout(_, _))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_auth_session_handle_timeout() が呼び出されないこと。

    // Act
    potr_internal_certificate_tick(ctx, monotonicMs(1200U)); // [手順] - 時刻 1200 [ms] に周期処理を行う。

    // Assert
    EXPECT_EQ(1, activeSlots()); // [確認_正常系] - 使用中の仮の枠が 1 個のままであること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 開始側は、再試行の時刻の直前には古い試行を再送せず、再試行の時刻に新しい試行だけを始めることの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, client_skips_retransmission_just_before_retry)
{
    // Arrange
    UseClient();                                          // [サブ手順参照 名前=certificateGroupTest.UseClient]
    potr_internal_certificate_tick(ctx, monotonicMs(0U)); // [状態] - 時刻 0 [ms] に最初の試行を始める。
    // [状態] - potr_internal_auth_session_get_timeout() から再送の期限の到来 (残り 0 [ms]) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(1), SetArgPointee<2>(cplat_timespan_zero()), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_auth_session_handle_timeout() が最初の認証セッションを指定して 1 回呼び出されること。
    // [Pre-Assert手順] - 認証の進行中を設定して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_handle_timeout(fakeSession(1U), _))
        .WillOnce(DoAll(SetArgPointee<1>(POTR_INTERNAL_AUTH_STATE_IN_PROGRESS), Return(POTR_OK)));

    // Act
    potr_internal_certificate_tick(ctx, monotonicMs(400U)); // [手順] - 再試行まで 600 [ms] の時点で周期処理を行う。
    potr_internal_certificate_tick(ctx, monotonicMs(700U)); // [手順] - 再試行まで 300 [ms] の時点で周期処理を行う。
    uintptr_t created_before_retry = created_count;
    potr_internal_certificate_tick(ctx, monotonicMs(1000U)); // [手順] - 再試行の時刻に周期処理を行う。

    // Assert
    EXPECT_EQ(1U, created_before_retry); // [確認_正常系] - 再試行の前の認証セッションの作成が 1 回であること。
    EXPECT_EQ(2U, created_count);        // [確認_正常系] - 再試行の後の認証セッションの作成が 2 回であること。
    EXPECT_EQ(1, activeSlots());         // [確認_正常系] - 使用中の仮の枠が 1 個であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 監視の期限が切れた相手へ、開始側が、いまの鍵を残したまま再試行し、完了した時点で新しい鍵に替えることの確認 (AC-12、AC-18)
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, client_retries_with_current_keys_after_timeout)
{
    // Arrange
    UseClient();          // [サブ手順参照 名前=certificateGroupTest.UseClient]
    EstablishPeer(0xAAU); // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]
    // [状態] - potr_internal_auth_session_get_timeout() から再送の期限の到来 (残り 0 [ms]) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(1), SetArgPointee<2>(cplat_timespan_zero()), Return(POTR_OK)));

    // Pre-Assert

    // Act
    potr_internal_certificate_tick(ctx, monotonicMs(100U)); // [手順] - 接続中の時刻に周期処理を行う。
    uintptr_t created_while_connected = created_count;
    peers[0].released_kind = POTR_INTERNAL_RELEASED_EXPIRED;
    // [手順] - 相手の監視の期限が切れた状態にして、周期処理を行う。
    potr_internal_certificate_tick(ctx, monotonicMs(200U));
    uintptr_t created_after_timeout = created_count;
    // [手順] - 相手の応答がないまま、再試行の間隔が過ぎた時刻に周期処理を行う。
    potr_internal_certificate_tick(ctx, monotonicMs(200U + kRetryIntervalMs));
    uintptr_t created_after_retry = created_count;
    uint8_t key_while_retrying = peers[0].certificate.receive_key[0];
    int established_while_retrying = peers[0].certificate.established;
    auth_state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED;
    // [手順] - 相手の最後の flight を受信し、ハンドシェイクを完了させる。
    (void)receiveAt(300U + kRetryIntervalMs, finalFlight());

    // Assert
    EXPECT_EQ(0U, created_while_connected);   // [確認_正常系] - created_while_connected が 0 であること。
    EXPECT_EQ(1U, created_after_timeout);     // [確認_正常系] - created_after_timeout が 1 であること。
    EXPECT_EQ(2U, created_after_retry);       // [確認_正常系] - created_after_retry が 2 であること。
    EXPECT_EQ(1, established_while_retrying); // [確認_正常系] - established_while_retrying が 1 であること。
    // [確認_正常系] - key_while_retrying が 0x11 であること。(再試行の間は、いまの鍵を使い続けることの確認)
    EXPECT_EQ(0x11U, key_while_retrying);
    // [確認_正常系] - peers[0].certificate.receive_key[0] が 0x51 であること。(完了した時点で新しい鍵に替わることの確認)
    EXPECT_EQ(0x51U, peers[0].certificate.receive_key[0]);
    // [確認_正常系] - peers[0].send_drop_epoch が 5 のままであること。(未送信の DATA を捨てないことの確認)
    EXPECT_EQ(5U, peers[0].send_drop_epoch);
    // [確認_正常系] - peers[0].released_kind が POTR_INTERNAL_RELEASED_NONE であること。
    EXPECT_EQ(POTR_INTERNAL_RELEASED_NONE, peers[0].released_kind);
    EXPECT_EQ(0, activeSlots()); // [確認_正常系] - activeSlots() の戻り値が 0 であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 監視の期限切れの後に始めたハンドシェイクを、相手からの受信が戻っても途中でやめないことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, client_continues_started_handshake_after_receive_resumes)
{
    // Arrange
    UseClient();          // [サブ手順参照 名前=certificateGroupTest.UseClient]
    EstablishPeer(0xAAU); // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]
    // [状態] - potr_internal_auth_session_get_timeout() から再送の期限の到来 (残り 0 [ms]) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(1), SetArgPointee<2>(cplat_timespan_zero()), Return(POTR_OK)));
    peers[0].released_kind = POTR_INTERNAL_RELEASED_EXPIRED;
    // [状態] - 監視の期限が切れた相手へのハンドシェイクを始めておく。
    potr_internal_certificate_tick(ctx, monotonicMs(100U));

    // Pre-Assert

    // Act
    peers[0].released_kind = POTR_INTERNAL_RELEASED_NONE;
    // [手順] - いまの鍵による受信が戻った状態にして、再試行の間隔が過ぎた時刻に周期処理を行う。
    potr_internal_certificate_tick(ctx, monotonicMs(100U + kRetryIntervalMs));
    uintptr_t created_after_resume = created_count;
    auth_state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED;
    // [手順] - 相手の最後の flight を受信し、ハンドシェイクを完了させる。
    (void)receiveAt(200U + kRetryIntervalMs, finalFlight());
    // [手順] - 完了の後に、周期処理を行う。
    potr_internal_certificate_tick(ctx, monotonicMs(200U + 3U * kRetryIntervalMs));

    // Assert
    EXPECT_EQ(2U, created_after_resume); // [確認_正常系] - created_after_resume が 2 であること。
    // [確認_正常系] - peers[0].certificate.receive_key[0] が 0x51 であること。
    EXPECT_EQ(0x51U, peers[0].certificate.receive_key[0]);
    // [確認_正常系] - created_count が 2 であること。(完了の後は、ハンドシェイクを始めないことの確認)
    EXPECT_EQ(2U, created_count);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// FIN を受けた相手へ、監視の期限を待たずにハンドシェイクを始めることの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, client_starts_handshake_without_waiting_after_fin)
{
    // Arrange
    UseClient(); // [サブ手順参照 名前=certificateGroupTest.UseClient]
    // [状態] - FIN を受けて鍵を捨て、10 秒に監視の期限が過ぎる相手を用意する。
    peers[0].peer_session_known = 1;
    peers[0].peer_session_id = kPeerSessionId;
    peers[0].released_kind = POTR_INTERNAL_RELEASED_CLOSED;
    peers[0].released_expire_at = monotonicMs(10000U);

    // Pre-Assert

    // Act
    potr_internal_certificate_tick(ctx, monotonicMs(100U)); // [手順] - 監視の期限の内の時刻に周期処理を行う。

    // Assert
    EXPECT_EQ(1U, created_count); // [確認_正常系] - created_count が 1 であること。
    EXPECT_EQ(1, activeSlots());  // [確認_正常系] - activeSlots() の戻り値が 1 であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 応答がまだない試行の間に接続を求めた場合は、試行を替えずに同じ ClientHello を送り直し、再試行までの間隔をその時点から数え直すことの確認 (AC-16)
// potr-req: id=POTR-SESSION-FUNC-019; uuid=2dbe7de8-6296-457b-afd2-59abdac840d8
TEST_F(certificateGroupTest, connect_resends_client_hello_of_unanswered_attempt)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupTest.SetUp]
    UseClient();                                          // [サブ手順参照 名前=certificateGroupTest.UseClient]
    potr_internal_certificate_tick(ctx, monotonicMs(0U)); // [状態] - 時刻 0 [ms] に、相手の応答がまだない試行を始める。

    // [状態] - potr_internal_auth_session_get_timeout() から再送の期限の到来 (残り 0 [ms]) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_get_timeout(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(1), SetArgPointee<2>(cplat_timespan_zero()), Return(POTR_OK)));

    // Pre-Assert

    // Act
    // [手順] - 再試行の時刻の 100 [ms] 前に、相手との接続を求める。
    potr_internal_certificate_group_connect(ctx, kLargeMember, monotonicMs(kRetryIntervalMs - 100U));
    const uintptr_t created_by_connect = created_count;
    const std::vector<int> sent_by_connect = sent_paths;

    // [手順] - 接続を求めなければ再試行する時刻に、周期処理を行う。
    potr_internal_certificate_tick(ctx, monotonicMs(kRetryIntervalMs));
    const uintptr_t created_before_retry = created_count;

    // [手順] - 接続を求めた時点から再試行の間隔が過ぎた時刻に、周期処理を行う。
    potr_internal_certificate_tick(ctx, monotonicMs(2U * kRetryIntervalMs - 100U));

    // Assert
    // [確認_正常系] - 接続を求めた時点の認証セッションの作成が 1 回のままであること。
    EXPECT_EQ(1U, created_by_connect);

    // [確認_正常系] - 接続を求めた時点の送出が、試行の開始と送り直しの、経路 0 と 1 への 2 組であること。
    EXPECT_EQ(std::vector<int>({0, 1, 0, 1}), sent_by_connect);

    // [確認_正常系] - 接続を求めた時点から間隔が過ぎるまでは、認証セッションの作成が 1 回のままであること。
    EXPECT_EQ(1U, created_before_retry);
    EXPECT_EQ(2U, created_count); // [確認_正常系] - 間隔が過ぎた後の認証セッションの作成が 2 回であること。
    EXPECT_EQ(1, activeSlots());  // [確認_正常系] - 使用中の仮の枠が 1 個であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 応答がまだない試行を、接続の求めで送り直した場合は、その時点から監視の期限が過ぎるまで仮の枠を保つことの確認 (AC-16)
// potr-req: id=POTR-SESSION-FUNC-019; uuid=2dbe7de8-6296-457b-afd2-59abdac840d8
TEST_F(certificateGroupTest, connect_extends_slot_of_unanswered_attempt)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupTest.SetUp]
    UseClient();                                          // [サブ手順参照 名前=certificateGroupTest.UseClient]
    potr_internal_certificate_tick(ctx, monotonicMs(0U)); // [状態] - 時刻 0 [ms] に、相手の応答がまだない試行を始める。

    // Pre-Assert

    // Act
    // [手順] - 監視の期限 (10 秒) の 100 [ms] 前に、相手との接続を求める。
    potr_internal_certificate_group_connect(ctx, kLargeMember, monotonicMs(9900U));
    potr_internal_certificate_tick(ctx, monotonicMs(10000U)); // [手順] - 試行の開始から 10 秒の時刻に周期処理を行う。

    // Assert
    EXPECT_EQ(1U, created_count); // [確認_正常系] - 認証セッションの作成が 1 回のままであること。
    EXPECT_EQ(1, activeSlots());  // [確認_正常系] - 使用中の仮の枠が 1 個であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 接続を求めた時点で、失敗した試行と、送るものを作れなかった試行を新しい試行に替え、相手の応答を受けた試行はそのまま続けることの確認 (AC-16)
// potr-req: id=POTR-SESSION-FUNC-019; uuid=2dbe7de8-6296-457b-afd2-59abdac840d8
TEST_F(certificateGroupTest, connect_replaces_only_attempt_that_cannot_complete)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupTest.SetUp]
    UseClient(); // [サブ手順参照 名前=certificateGroupTest.UseClient]
    int fails_output = 1;

    // [状態] - potr_internal_auth_session_take_output() から、1 回目はメモリの不足を、以後は用意した出力を 1 回だけ返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_take_output(_, _, _, _))
        .WillByDefault(
            [this, &fails_output](Unused, uint8_t *out, Unused, size_t *size_out)
            {
                *size_out = 0U;
                if (fails_output != 0)
                {
                    fails_output = 0;
                    return POTR_ERR_OUT_OF_MEMORY;
                }

                if (has_output != 0)
                {
                    out[0] = 22U;
                    *size_out = 1U;
                    has_output = 0;
                }

                return POTR_OK;
            });

    // [状態] - 時刻 0 [ms] に、送るものを作れなかった試行を始める。
    potr_internal_certificate_tick(ctx, monotonicMs(0U));

    // Pre-Assert

    // Act
    // [手順] - 送るものを作れなかった試行の間に、相手との接続を求める。
    potr_internal_certificate_group_connect(ctx, kLargeMember, monotonicMs(100U));
    const uintptr_t created_without_output = created_count;

    // [手順] - 相手の応答を受けた後に、相手との接続を求める。
    (void)receiveAt(200U, finalFlight());
    const size_t sent_before_answered = sent_paths.size();
    potr_internal_certificate_group_connect(ctx, kLargeMember, monotonicMs(300U));
    const uintptr_t created_after_answer = created_count;
    const size_t sent_after_answered = sent_paths.size();
    auth_state = POTR_INTERNAL_AUTH_STATE_FAILED;

    // [手順] - 次の応答で試行を失敗させた後に、相手との接続を求める。
    (void)receiveAt(400U, finalFlight());
    auth_state = POTR_INTERNAL_AUTH_STATE_IN_PROGRESS;
    potr_internal_certificate_group_connect(ctx, kLargeMember, monotonicMs(500U));

    // Assert
    // [確認_正常系] - 送るものを作れなかった試行の後の認証セッションの作成が 2 回であること。
    EXPECT_EQ(2U, created_without_output);

    // [確認_正常系] - 相手の応答を受けた試行の間は、認証セッションの作成が 2 回のままであること。
    EXPECT_EQ(2U, created_after_answer);

    // [確認_正常系] - 相手の応答を受けた試行の間は、接続を求めても送出しないこと。
    EXPECT_EQ(sent_before_answered, sent_after_answered);
    EXPECT_EQ(3U, created_count); // [確認_正常系] - 失敗した試行の後の認証セッションの作成が 3 回であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// FIN を受けて解放した範囲の端局が、同じセッションで鍵を確立し直した場合に、新しいピアが、記録した最大の番号以下を受信済みとして始めることの確認 (AC-18)
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, server_starts_returned_range_peer_from_recorded_counter)
{
    // Arrange
    UseServer(); // [サブ手順参照 名前=certificateGroupTest.UseServer]
    potr_internal_released_session_entry record = {};
    potr_packet packet = {};
    members[0].is_range = 1; // [状態] - 相手のメンバー 1 を、範囲のメンバーにする。
    record.active = 1;
    record.kind = POTR_INTERNAL_RELEASED_CLOSED;
    record.max_counter = potr_internal_u128{0U, 9U};
    // [状態] - potr_internal_group_check_released_session() から、最大の番号が 9 の記録と POTR_OK を返すように既定動作を設定する。(監視の期限の後の状態)
    ON_CALL(mock_porter,
            potr_internal_group_check_released_session(ctx, kSmallMember, kPeerSessionId, _, nullptr, _, NotNull()))
        .WillByDefault(DoAll(SetArgPointee<6>(record), Return(POTR_OK)));
    // [状態] - potr_internal_peer_create_group_range() から、空のピア &peers[1] を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_create_group_range(ctx, kSmallMember, _, 0, NotNull()))
        .WillByDefault(Return(&peers[1]));

    // Pre-Assert

    // Act
    (void)receiveAt(100U, clientHello(0xAAU)); // [手順] - 相手から ClientHello を受信する。
    auth_state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED;
    (void)receiveAt(200U, finalFlight()); // [手順] - 最後の flight を受信し、ハンドシェイクを完了させる。
    packet.session_id = kPeerSessionId;
    packet.session_tv_sec = 2000;
    // [手順] - 新しいピアの窓と番号 9 を指定して potr_internal_replay_window_accept_full() を呼び出す。
    int recorded_ret = potr_internal_replay_window_accept_full(&peers[1].replay_window, &packet, {0U, 9U});
    // [手順] - 新しいピアの窓と番号 10 を指定して potr_internal_replay_window_accept_full() を呼び出す。
    int larger_ret = potr_internal_replay_window_accept_full(&peers[1].replay_window, &packet, {0U, 10U});

    // Assert
    EXPECT_EQ(1,
              peers[1].certificate.established); // [確認_正常系] - peers[1].certificate.established が 1 であること。
    // [確認_正常系] - 番号 9 の potr_internal_replay_window_accept_full() の戻り値が POTR_OK 以外であること。
    EXPECT_NE(POTR_OK, recorded_ret);
    // [確認_正常系] - 番号 10 の potr_internal_replay_window_accept_full() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, larger_ret);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 期待する証明書名を設定できない場合に、名前の照合を緩めずに試行を失敗として扱うことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, server_fails_attempt_when_expected_name_cannot_be_set)
{
    // Arrange
    char cert_name[] = "node1.example.org";
    UseServer();                      // [サブ手順参照 名前=certificateGroupTest.UseServer]
    members[0].cert_name = cert_name; // [状態] - 相手のメンバーに、期待する証明書名を指定する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_auth_session_set_expected_peer_name() が "node1.example.org" と等しい文字列を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - POTR_ERR_OUT_OF_MEMORY を返す。
    EXPECT_CALL(mock_porter, potr_internal_auth_session_set_expected_peer_name(_, StrEq("node1.example.org")))
        .WillOnce(Return(POTR_ERR_OUT_OF_MEMORY));
    EXPECT_CALL(mock_porter, potr_internal_auth_session_receive(_, _, _, _))
        .Times(0); // [Pre-Assert確認_異常系] - potr_internal_auth_session_receive() が呼び出されないこと。

    // Act
    (void)receiveAt(100U, clientHello(0xAAU)); // [手順] - 相手から ClientHello を受信する。

    // Assert
    EXPECT_EQ(nullptr, handshakes[0].certificate.session); // [確認_異常系] - 仮の枠が認証セッションを持たないこと。
    EXPECT_EQ(1, handshakes[0].certificate.failed);        // [確認_異常系] - 仮の枠の試行が失敗の状態であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 仮の枠の不足で開始できない理由を、周期ごとに繰り返さず 1 回だけ記録することの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, client_logs_slot_shortage_once)
{
    // Arrange
    UseClient(); // [サブ手順参照 名前=certificateGroupTest.UseClient]
    // [状態] - すべての仮の枠を、別のメンバーの処理中の試行で使用中にする。
    for (potr_internal_group_handshake_slot &slot : handshakes)
    {
        slot.active = 1;
        slot.member_id = 77U;
    }

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が ERROR と "handshake_slots_full_for_start" を含む文字列を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, nullptr,
                                                   HasSubstr("handshake_slots_full_for_start")))
        .Times(1);

    // Act
    potr_internal_certificate_tick(ctx, monotonicMs(100U)); // [手順] - 時刻 100 [ms] に周期処理を行う。
    potr_internal_certificate_tick(ctx, monotonicMs(150U)); // [手順] - 時刻 150 [ms] に周期処理を行う。

    // Assert
    EXPECT_EQ(0U, created_count); // [確認_異常系] - 認証セッションの作成が 0 回であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 範囲の端局のハンドシェイクが完了した時点で相手の数の上限に達していたら、仮の枠を空け、上限の超過を通信記録に残すことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, server_records_peer_limit_when_completed_without_room)
{
    // Arrange
    UseServer();             // [サブ手順参照 名前=certificateGroupTest.UseServer]
    members[0].is_range = 1; // [状態] - 相手のメンバー 1 を、範囲のメンバーにする。
    ctx->trace_recorder =
        reinterpret_cast<potr_internal_trace_recorder *>(0x300); // [状態] - 通信記録を利用する状態にする。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が、受け入れの結果を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter,
                potr_internal_trace_point_record_recv(ctx, 0, _, _, _, _, static_cast<int>(POTR_TRACE_RESULT_OK)))
        .Times(1);
    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が、相手の数の上限の超過を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(ctx, 0, _, _, _, _,
                                                                   static_cast<int>(POTR_TRACE_DISCARD_PEER_LIMIT)))
        .Times(1);
    // [Pre-Assert確認_異常系] - potr_internal_peer_create_group_range() が 1 回呼び出されること。
    // [Pre-Assert手順] - 上限の超過を設定して nullptr を返す。
    EXPECT_CALL(mock_porter, potr_internal_peer_create_group_range(ctx, kSmallMember, _, 0, NotNull()))
        .WillOnce(DoAll(SetArgPointee<4>(1), Return(nullptr)));

    // Act
    (void)receiveAt(100U, clientHello(0xAAU)); // [手順] - 相手から ClientHello を受信する。
    auth_state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED;
    (void)receiveAt(200U, finalFlight()); // [手順] - 最後の flight を受信し、ハンドシェイクを完了させる。
    ctx->trace_recorder = nullptr;

    // Assert
    EXPECT_EQ(0, activeSlots()); // [確認_異常系] - 使用中の仮の枠が 0 個であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 仮の枠が満杯でハンドシェイクを破棄したら、受け入れではなく、資源の不足による破棄として通信記録に残すことの確認
// [サブ手順参照 名前=certificateGroupTest.SetUp]
TEST_F(certificateGroupTest, server_records_resource_shortage_when_slots_are_full)
{
    // Arrange
    UseServer(); // [サブ手順参照 名前=certificateGroupTest.UseServer]
    // [状態] - 通信記録を利用する状態にする。
    ctx->trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(0x300);
    // [状態] - すべての仮の枠を、別のメンバーの処理中の試行で使用中にする。
    for (potr_internal_group_handshake_slot &slot : handshakes)
    {
        slot.active = 1;
        slot.member_id = 77U;
    }

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が、資源の不足を指定して 1 回だけ呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(ctx, 0, _, _, _, _,
                                                                   static_cast<int>(POTR_TRACE_DISCARD_RESOURCE)))
        .Times(1);

    // Act
    (void)receiveAt(100U, clientHello(0xAAU)); // [手順] - 相手から ClientHello を受信する。
    ctx->trace_recorder = nullptr;

    // Assert
    EXPECT_EQ(0U, created_count); // [確認_異常系] - 認証セッションの作成が 0 回であること。
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// GROUP で、形式が不正な HANDSHAKE、時計を読み取れずに捨てた HANDSHAKE、名簿にない相手の HANDSHAKE を、理由とともに 1 件ずつ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(certificateGroupTest, server_records_reason_of_unusable_handshake)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupTest.SetUp]
    int clock_result = CPLAT_OK;
    UseServer();      // [サブ手順参照 名前=certificateGroupTest.UseServer]
    CollectRecords(); // [サブ手順参照 名前=certificateGroupTest.CollectRecords]
    // [状態] - cplat_monotonic_time_now() から、clock_result を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [this, &clock_result](cplat_monotonic_time *out)
            {
                *out = now;
                return clock_result;
            });

    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .Times(0); // [Pre-Assert確認_異常系] - potr_internal_auth_session_create() が呼び出されないこと。

    // Act
    (void)receiveAt(100U, std::vector<uint8_t>()); // [手順] - 認証のデータがない HANDSHAKE を受信する。
    clock_result = CPLAT_ERR_UNKNOWN;
    (void)receiveAt(200U, clientHello(0xAAU)); // [手順] - 時計を読み取れない状態で、ClientHello を受信する。
    clock_result = CPLAT_OK;
    peers[0].member_id = 77U;
    (void)receiveAt(300U, clientHello(0xAAU)); // [手順] - 名簿にないメンバー 77 から、ClientHello を受信する。

    // Assert
    EXPECT_EQ(0, activeSlots()); // [確認_異常系] - 使用中の仮の枠が 0 個であること。
    // [確認_異常系] - 記録が 1 回の受信につき 1 件で、順に、形式の不正、資源の不足、相手の不一致であること。
    EXPECT_EQ((std::vector<int>{POTR_TRACE_DISCARD_MALFORMED, POTR_TRACE_DISCARD_RESOURCE,
                                POTR_TRACE_DISCARD_SOURCE_MISMATCH}),
              recorded);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 開始側が、自局に進行中の鍵の確立がないときに届いた HANDSHAKE を、鍵を確立した後の複製を含めて、採用していないセッションからの入力として 1 件ずつ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(certificateGroupTest, client_records_flight_without_attempt)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupTest.SetUp]
    UseClient();      // [サブ手順参照 名前=certificateGroupTest.UseClient]
    CollectRecords(); // [サブ手順参照 名前=certificateGroupTest.CollectRecords]

    // Pre-Assert

    // Act
    (void)receiveAt(100U, finalFlight()); // [手順] - 試行を始めていない相手から、HANDSHAKE を受信する。
    EstablishPeer(0xAAU);                 // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]
    (void)receiveAt(200U, finalFlight(),
                    1); // [手順] - 鍵を確立した後に、相手の最後の flight の複製を、経路 1 で受信する。

    // Assert
    // [確認_異常系] - 記録が 1 回の受信につき 1 件で、どちらも、採用していないセッションであること。
    EXPECT_EQ((std::vector<int>{POTR_TRACE_DISCARD_SESSION, POTR_TRACE_DISCARD_SESSION}), recorded);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 開始側でない局が、確立済みの相手の最後の flight は応答に使った入力として、使わずに捨てた HANDSHAKE は理由とともに、1 件ずつ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(certificateGroupTest, server_records_result_of_last_flight)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupTest.SetUp]
    UseServer();      // [サブ手順参照 名前=certificateGroupTest.UseServer]
    CollectRecords(); // [サブ手順参照 名前=certificateGroupTest.CollectRecords]

    // Pre-Assert

    // Act
    (void)receiveAt(100U, finalFlight()); // [手順] - 未確立の相手から、ClientHello でない HANDSHAKE を受信する。
    EstablishPeer(0xAAU);                 // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]
    (void)receiveAt(200U, clientHello(0xAAU), 1); // [手順] - 確立に使った ClientHello の複製を、経路 1 で受信する。
    const size_t sent_before_flight = sent_paths.size();
    (void)receiveAt(300U, finalFlight()); // [手順] - 確立済みの相手から、最後の flight を受信する。
    const size_t sent_after_flight = sent_paths.size();
    auth_state = POTR_INTERNAL_AUTH_STATE_FAILED;
    (void)receiveAt(400U, finalFlight()); // [手順] - 送り直しに使う認証セッションが失敗する HANDSHAKE を受信する。
    (void)receiveAt(
        500U, finalFlight()); // [手順] - 送り直しに使う認証セッションが残っていない状態で、最後の flight を受信する。

    // Assert
    EXPECT_EQ(0U, sent_before_flight); // [確認_異常系] - 使わずに捨てた HANDSHAKE には、応答を送らないこと。
    EXPECT_GT(sent_after_flight, 0U);  // [確認_正常系] - 確立済みの相手の最後の flight には、応答を送り直すこと。
    // [確認_異常系] - 応答の数が、その後の 2 回の受信で増えないこと。
    EXPECT_EQ(sent_after_flight, sent_paths.size());
    // [確認_異常系] - 記録が 1 回の受信につき 1 件で、順に、採用していないセッション、採用していないセッション、受け入れ、認証の失敗、採用していないセッションであること。
    EXPECT_EQ((std::vector<int>{POTR_TRACE_DISCARD_SESSION, POTR_TRACE_DISCARD_SESSION, POTR_TRACE_RESULT_OK,
                                POTR_TRACE_DISCARD_AUTHENTICATION, POTR_TRACE_DISCARD_SESSION}),
              recorded);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 開始側でない局が、処理中の試行の複製は応答に使った入力として、認証に失敗した HANDSHAKE と、その後の待ち時間に届いた HANDSHAKE は破棄として、1 件ずつ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(certificateGroupTest, server_records_authentication_failure_and_retry_wait)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupTest.SetUp]
    UseServer();      // [サブ手順参照 名前=certificateGroupTest.UseServer]
    CollectRecords(); // [サブ手順参照 名前=certificateGroupTest.CollectRecords]

    // Pre-Assert

    // Act
    (void)receiveAt(100U, clientHello(0xAAU));    // [手順] - ClientHello を受信し、試行を始めさせる。
    (void)receiveAt(150U, clientHello(0xAAU), 1); // [手順] - 同じ試行の ClientHello の複製を、経路 1 で受信する。
    auth_state = POTR_INTERNAL_AUTH_STATE_FAILED;
    (void)receiveAt(200U, finalFlight()); // [手順] - 認証に失敗する HANDSHAKE を受信する。
    auth_state = POTR_INTERNAL_AUTH_STATE_IN_PROGRESS;
    // [手順] - 試行の開始から再試行の間隔 (1 秒) が過ぎる直前の 1099 [ms] に、新しい ClientHello を受信する。
    (void)receiveAt(1099U, clientHello(0xBBU));
    (void)receiveAt(1100U,
                    clientHello(0xBBU)); // [手順] - 再試行の間隔が過ぎた 1100 [ms] に、新しい ClientHello を受信する。

    // Assert
    // [確認_異常系] - 記録が 1 回の受信につき 1 件で、順に、受け入れ、受け入れ、認証の失敗、受け入れの拒否、受け入れであること。
    EXPECT_EQ((std::vector<int>{POTR_TRACE_RESULT_OK, POTR_TRACE_RESULT_OK, POTR_TRACE_DISCARD_AUTHENTICATION,
                                POTR_TRACE_DISCARD_REFUSED, POTR_TRACE_RESULT_OK}),
              recorded);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// GROUP で、認証セッションを作れずに捨てた ClientHello を、資源の不足として 1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(certificateGroupTest, server_records_session_shortage)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupTest.SetUp]
    UseServer();      // [サブ手順参照 名前=certificateGroupTest.UseServer]
    CollectRecords(); // [サブ手順参照 名前=certificateGroupTest.CollectRecords]
    // [状態] - potr_internal_auth_session_create() から POTR_ERR_OUT_OF_MEMORY を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _)).WillByDefault(Return(POTR_ERR_OUT_OF_MEMORY));

    // Pre-Assert

    // Act
    (void)receiveAt(100U, clientHello(0xAAU)); // [手順] - 相手から ClientHello を受信する。

    // Assert
    // [確認_異常系] - 記録が 1 件だけで、資源の不足であること。
    EXPECT_EQ((std::vector<int>{POTR_TRACE_DISCARD_RESOURCE}), recorded);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// 範囲の端局のハンドシェイクが完了した時点で、上限の超過以外の理由でピアを作れなければ、資源の不足として 1 件だけ記録し、仮の枠を空けることの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(certificateGroupTest, server_records_peer_shortage_at_completion)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupTest.SetUp]
    UseServer();             // [サブ手順参照 名前=certificateGroupTest.UseServer]
    CollectRecords();        // [サブ手順参照 名前=certificateGroupTest.CollectRecords]
    members[0].is_range = 1; // [状態] - 相手のメンバー 1 を、範囲のメンバーにする。
    // [状態] - potr_internal_peer_create_group_range() から、上限の超過でないことを設定して nullptr を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_create_group_range(_, _, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<4>(0), Return(nullptr)));

    // Pre-Assert

    // Act
    (void)receiveAt(100U, clientHello(0xAAU)); // [手順] - ClientHello を受信し、試行を始めさせる。
    auth_state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED;
    (void)receiveAt(200U, finalFlight()); // [手順] - 最後の flight を受信し、ハンドシェイクを完了させる。

    // Assert
    EXPECT_EQ(0, activeSlots()); // [確認_異常系] - 使用中の仮の枠が 0 個であること。
    // [確認_異常系] - 記録が 1 回の受信につき 1 件で、順に、受け入れ、資源の不足であること。
    EXPECT_EQ((std::vector<int>{POTR_TRACE_RESULT_OK, POTR_TRACE_DISCARD_RESOURCE}), recorded);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// ハンドシェイクが完了した時点で、固定のメンバーのピアが見つからなければ、相手の不一致として 1 件だけ記録し、仮の枠を空けることの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(certificateGroupTest, server_records_missing_fixed_peer_at_completion)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupTest.SetUp]
    UseServer();      // [サブ手順参照 名前=certificateGroupTest.UseServer]
    CollectRecords(); // [サブ手順参照 名前=certificateGroupTest.CollectRecords]
    // [状態] - potr_internal_peer_find_group_fixed() から nullptr を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_find_group_fixed(_, _)).WillByDefault(Return(nullptr));

    // Pre-Assert

    // Act
    (void)receiveAt(100U, clientHello(0xAAU)); // [手順] - ClientHello を受信し、試行を始めさせる。
    auth_state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED;
    (void)receiveAt(200U, finalFlight()); // [手順] - 最後の flight を受信し、ハンドシェイクを完了させる。

    // Assert
    EXPECT_EQ(0, activeSlots()); // [確認_異常系] - 使用中の仮の枠が 0 個であること。
    // [確認_異常系] - 記録が 1 回の受信につき 1 件で、順に、受け入れ、相手の不一致であること。
    EXPECT_EQ((std::vector<int>{POTR_TRACE_RESULT_OK, POTR_TRACE_DISCARD_SOURCE_MISMATCH}), recorded);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// ハンドシェイクが完了した時点で、相手の新しいセッションを採用済みなら、採用していないセッションからの入力として記録し、確立済みの鍵を替えないことの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(certificateGroupTest, server_records_older_session_at_completion)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupTest.SetUp]
    const uint32_t older_session = kPeerSessionId - 1U;
    UseServer();          // [サブ手順参照 名前=certificateGroupTest.UseServer]
    EstablishPeer(0xAAU); // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]
    CollectRecords();     // [サブ手順参照 名前=certificateGroupTest.CollectRecords]

    // Pre-Assert

    // Act
    (void)receiveAt(100U, clientHello(0xCCU), 0,
                    older_session); // [手順] - 古いセッションから、ClientHello を受信する。
    auth_state = POTR_INTERNAL_AUTH_STATE_ESTABLISHED;
    (void)receiveAt(200U, finalFlight(), 0, older_session); // [手順] - 古いセッションのハンドシェイクを完了させる。

    // Assert
    EXPECT_EQ(0x11, peers[0].certificate.receive_key[0]); // [確認_異常系] - 確立済みの受信の鍵が変わらないこと。
    // [確認_異常系] - 記録が 1 回の受信につき 1 件で、順に、受け入れ、採用していないセッションであること。
    EXPECT_EQ((std::vector<int>{POTR_TRACE_RESULT_OK, POTR_TRACE_DISCARD_SESSION}), recorded);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]

// GROUP では使わない鍵のパケットを、受け取らない種別として 1 件だけ記録し、鍵を受け取らないことの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(certificateGroupTest, group_key_packet_is_recorded_as_malformed)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupTest.SetUp]
    const uint8_t payload[POTR_INTERNAL_KEY_PAYLOAD_SIZE + POTR_CRYPTO_TAG_SIZE] = {};
    const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
    cplat_ipv4_endpoint sender = {};
    potr_packet packet = {};
    UseServer();          // [サブ手順参照 名前=certificateGroupTest.UseServer]
    EstablishPeer(0xAAU); // [サブ手順参照 名前=certificateGroupTest.EstablishPeer]
    CollectRecords();     // [サブ手順参照 名前=certificateGroupTest.CollectRecords]
    // [状態] - 鍵を確立済みの相手からの、鍵のパケットを用意する。
    packet.service_id = 42;
    packet.member_id = peers[0].member_id;
    packet.session_id = kPeerSessionId;
    packet.session_tv_sec = 2000;
    packet.flags = POTR_FLAG_KEY | POTR_FLAG_ENCRYPTED;
    packet.payload = payload;
    packet.payload_size = static_cast<uint16_t>(sizeof(payload));

    // Pre-Assert

    // Act
    // [手順] - 鍵のパケットを受信する。
    const int actual_ret = potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                // [確認_異常系] - パケットを処理して POTR_OK を返すこと。
    EXPECT_EQ(0U, ctx->group_keys.current.number); // [確認_異常系] - グループ鍵を受け取らないこと。
    // [確認_異常系] - 記録が 1 件だけで、受け取らない種別であること。
    EXPECT_EQ((std::vector<int>{POTR_TRACE_DISCARD_MALFORMED}), recorded);
}
// [サブ手順参照 名前=certificateGroupTest.TearDown]
