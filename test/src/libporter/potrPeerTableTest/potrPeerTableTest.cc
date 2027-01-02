#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <mock_string.h>
#include <porter/porter_result.h>
#include <porter/potr_peer_table.h>
#include <porter/protocol/packet_seal.h>
#include <porter/potr_delivery.h>
#include <algorithm>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

// N:1 ピアテーブルの allocation 失敗時にテーブルを残さないことの確認
TEST(potrPeerTableTest, allocation_failure_does_not_retain_table)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.max_peers = 2;
    ON_CALL(mock_cplat, cplat_calloc(_, _))
        .WillByDefault(Return(nullptr)); // [状態] - cplat_calloc() から nullptr を返すように既定動作を設定する。
    // Act
    int actual_ret = potr_internal_peer_table_init(&ctx); // [手順] - ピアテーブルの初期化を失敗させる。
    // Assert
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, actual_ret); // [確認_異常系] - 失敗原因に対応した分類を返すこと。
    EXPECT_EQ(nullptr, ctx.peers);                 // [確認_異常系] - テーブルを残さないこと。
    EXPECT_EQ(nullptr, ctx.peers_mutex);           // [確認_異常系] - ロックを残さないこと。
}

// N:1 ピアテーブルの mutex 失敗時にテーブルを残さないことの確認
TEST(potrPeerTableTest, mutex_failure_does_not_retain_table)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.max_peers = 2;
    ON_CALL(mock_cplat, cplat_local_lock_create(_))
        .WillByDefault(Return(
            CPLAT_ERR_UNKNOWN)); // [状態] - cplat_local_lock_create() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    // Act
    int actual_ret = potr_internal_peer_table_init(&ctx); // [手順] - ピアテーブルの初期化を失敗させる。
    // Assert
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual_ret); // [確認_異常系] - 失敗原因に対応した分類を返すこと。
    EXPECT_EQ(nullptr, ctx.peers);           // [確認_異常系] - テーブルを残さないこと。
    EXPECT_EQ(nullptr, ctx.peers_mutex);     // [確認_異常系] - ロックを残さないこと。
}

// N:1 テーブルの通常破棄で所有ポインターを未生成状態へ戻すことの確認
TEST(potrPeerTableTest, dispose_clears_ownership)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.max_peers = 2;
    (void)potr_internal_peer_table_init(&ctx);
    // Act
    potr_internal_peer_table_dispose(&ctx); // [手順] - 初期化したテーブルを破棄する。
    potr_internal_peer_table_dispose(&ctx); // [手順] - 再度破棄を呼ぶ。
    // Assert
    EXPECT_EQ(nullptr, ctx.peers);       // [確認_正常系] - テーブルを NULL にすること。
    EXPECT_EQ(nullptr, ctx.peers_mutex); // [確認_正常系] - ロックを NULL にすること。
}

// ピアの送信ロック生成失敗時にウィンドウを破棄して未使用へ戻すことの確認
TEST(potrPeerTableTest, peer_mutex_failure_rolls_back_windows)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    ctx.peers = &peer;
    ctx.max_peers = 1;
    cplat_ipv4_endpoint sender = {};
    ON_CALL(mock_cplat, cplat_random_bytes(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_random_bytes() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_utc_time_now(_))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_utc_time_now() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_window_init(_, _, _, _))
        .WillByDefault(
            Return(POTR_OK)); // [状態] - potr_internal_window_init() から POTR_OK を返すように既定動作を設定する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_local_lock_create() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_local_lock_create() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_create(_)).WillOnce(Return(CPLAT_ERR_UNKNOWN));
    EXPECT_CALL(mock_porter, potr_internal_window_dispose(&peer.recv_window))
        .Times(
            1); // [Pre-Assert確認_異常系] - potr_internal_window_dispose() が peer.recv_window を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_window_dispose(&peer.send_window))
        .Times(
            1); // [Pre-Assert確認_異常系] - potr_internal_window_dispose() が peer.send_window を指定して 1 回呼び出されること。

    // Act
    auto *result = potr_internal_peer_create(&ctx, &sender, 0); // [手順] - ピア生成中のロック作成を失敗させる。

    // Assert
    EXPECT_EQ(nullptr, result); // [確認_異常系] - ピアの生成に失敗すること。
    EXPECT_EQ(0, peer.active);  // [確認_異常系] - スロットを未使用へ戻すこと。
    EXPECT_EQ(0, ctx.n_peers);  // [確認_異常系] - ピア数を増やさないこと。
}

namespace
{

/** ピアの送信ウィンドウの控えの大きさを確かめる組です。 */
struct SendHistoryParam
{
    const char *name;
    potr_type type;
    int expected_payload;
};

void PrintTo(const SendHistoryParam &, std::ostream *);
void PrintTo(const SendHistoryParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", expected_payload: " << p.expected_payload;
}

} // namespace

class potrPeerTableSendHistoryTest : public TestWithParam<SendHistoryParam>
{
};

// ピアの送信ウィンドウが、再送する種別では控えを持ち、RAW の GROUP では通番だけを管理すること、受信ウィンドウが受信容量の長さを持つことの確認
TEST_P(potrPeerTableSendHistoryTest, only_retransmitting_type_keeps_history)
{
    // Arrange
    const SendHistoryParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    potr_internal_group_member member = {};
    cplat_ipv4_endpoint sender = {};
    int actual_payload = -1;
    int actual_can_resend = -1;
    int actual_recv_payload = -1;
    ctx.peers = &peer;
    ctx.max_peers = 1;
    ctx.service.type = param.type;
    ctx.global.window_size = 4U;
    ctx.global.max_payload = 64U;
    ctx.recv_payload_capacity = 1376U;
    ctx.global.max_message_size = 64U;
    member.member_id =
        2U; // [状態] - 通信種別が param.type、max_payload が 64、受信容量が 1,376 のサービスと、固定の相手を用意する。
    // [状態] - &peer.send_window を指定した potr_internal_window_send_init() から、max_payload と can_resend を残して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_window_send_init(&peer.send_window, _, _, _, _))
        .WillByDefault(
            [&](potr_internal_window *, uint32_t, uint16_t, uint16_t max_payload, int can_resend)
            {
                actual_payload = max_payload;
                actual_can_resend = can_resend;
                return POTR_OK;
            });
    // [状態] - &peer.recv_window を指定した potr_internal_window_init() から、max_payload を残して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_window_init(&peer.recv_window, _, _, _))
        .WillByDefault(DoAll(SaveArg<3>(&actual_recv_payload), Return(POTR_OK)));

    // Pre-Assert

    // Act
    potr_internal_peer_context *created;
    if (param.type == POTR_TYPE_UNICAST_RAW_GROUP)
    {
        created = potr_internal_peer_create_group_fixed(&ctx, &member);
        // [状態確認] - 固定の相手の受信状態を確保する potr_internal_peer_ensure_recv_state() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_peer_ensure_recv_state(&ctx, &peer));
    }
    else
    {
        created = potr_internal_peer_create(&ctx, &sender, 0);
    } // [手順] - 通信種別に合った関数で、ピアを作る。

    // Assert
    EXPECT_EQ(&peer, created); // [確認_正常系] - ピアを作れること。
    // [確認_正常系] - 送信ウィンドウの max_payload が param.expected_payload であること。
    EXPECT_EQ(param.expected_payload, actual_payload);
    // [確認_正常系] - 控えを持つ種別だけ、再送の記録の領域を求めること。
    EXPECT_EQ((param.expected_payload != 0) ? 1 : 0, actual_can_resend);
    // [確認_正常系] - 受信ウィンドウの max_payload が、受信容量の 1,376 であること。
    EXPECT_EQ(1376, actual_recv_payload);

    // Cleanup
    potr_internal_peer_free(&ctx, created);
}

INSTANTIATE_TEST_SUITE_P(Types, potrPeerTableSendHistoryTest,
                         Values(SendHistoryParam{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 64},
                                SendHistoryParam{"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP, 0}),
                         [](const TestParamInfo<SendHistoryParam> &param_info)
                         { return std::string(param_info.param.name); });

// 受信状態を確保した直後は、再送の検査を通った最初の受信の通番を、受信ウィンドウの基点にすることの確認
TEST(potrPeerTableTest, first_accepted_packet_decides_recv_window_base)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    // [状態] - 断片の結合の領域が 64 バイトのサービスと、受信状態がないピアを用意する。
    ctx.global.max_message_size = 64U;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_window_recv_reset() が通番 200 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_window_recv_reset(&peer.recv_window, 200U)).Times(1);

    // Act
    int actual_ret = potr_internal_peer_ensure_recv_state(&ctx, &peer); // [手順] - 受信状態を確保する。
    potr_internal_recv_rebase rebase_after_alloc = peer.recv_rebase;
    potr_internal_peer_rebase_recv_window(&peer, 200U); // [手順] - 最初に受け入れたパケットの通番 200 で基点を決める。
    potr_internal_peer_rebase_recv_window(&peer, 201U); // [手順] - 続くパケットの通番 201 で、もう一度呼ぶ。

    // Assert
    // [確認_正常系] - potr_internal_peer_ensure_recv_state() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
    // [確認_正常系] - 確保した直後の peer.recv_rebase が POTR_INTERNAL_RECV_REBASE_ANY であること。
    EXPECT_EQ(POTR_INTERNAL_RECV_REBASE_ANY, rebase_after_alloc);
    // [確認_正常系] - peer.recv_rebase が POTR_INTERNAL_RECV_REBASE_NONE であること。
    EXPECT_EQ(POTR_INTERNAL_RECV_REBASE_NONE, peer.recv_rebase);

    // Cleanup
    potr_internal_peer_release_recv_state(&peer);
}

namespace
{

/** 切断した相手の同じセッションを、時刻と番号を変えて検査する条件です。 */
struct ReleasedCheckParam
{
    const char *name;
    int64_t checked_at_sec;           /**< 100 秒の時点で切断した相手を検査する時刻 [秒]。 */
    uint64_t counter;                 /**< 届いたパケットの完全な番号。0 は、番号を比べないことを表す。 */
    potr_internal_released_kind kind; /**< 切断の種別。 */
    int is_fixed;                     /**< 固定の相手なら 1、範囲の端局なら 0。 */
    int expected_ret;
    int _pad;
};

void PrintTo(const ReleasedCheckParam &, std::ostream *);
void PrintTo(const ReleasedCheckParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", kind: " << static_cast<int>(p.kind) << ", is_fixed: " << p.is_fixed
        << ", checked_at_sec: " << p.checked_at_sec << ", counter: " << p.counter
        << ", expected_ret: " << p.expected_ret;
}

} // namespace

class potrPeerTableReleasedCheckTest : public TestWithParam<ReleasedCheckParam>
{
};

// 切断した相手の同じセッションについて、FIN では監視の期限の間は受け入れず、期限の後と期限切れでは、受け取った最大の番号より大きい番号だけを、時間によらず受け入れることの確認 (AC-11)
TEST_P(potrPeerTableReleasedCheckTest, accepts_same_session_only_with_larger_counter)
{
    // Arrange
    const ReleasedCheckParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peers[2] = {};
    potr_internal_released_session_entry released[2] = {};
    const cplat_utc_time session_ts = {2000, 0};
    const cplat_monotonic_time released_at = {100, 0};
    const potr_internal_u128 max_counter = {0U, 9U};
    const potr_internal_u128 counter = {0U, param.counter};
    const potr_internal_u128 *counter_ptr = &counter;
    ctx.peers = peers;
    ctx.max_peers = 2;
    ctx.group_released = released;
    ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_timeout.value = cplat_timespan{10, 0};
    if (param.is_fixed != 0)
    {
        peers[0].active = 1;
        peers[0].is_fixed = 1;
        peers[0].member_id = 3U;
        peers[0].peer_session_known = 1;
        peers[0].peer_session_id = 42U;
        peers[0].peer_session_ts = session_ts;
        peers[0].replay_window.known = 1;
        peers[0].replay_window.highest = max_counter;
        potr_internal_group_mark_fixed_released(&ctx, &peers[0], param.kind, released_at);
    }
    else
    {
        potr_internal_group_record_released_session(&ctx, param.kind, 3U, 42U, &session_ts, max_counter, released_at);
    }
    // [状態] - 番号 9 まで受け取ったメンバー 3、セッション 42 の相手を、100 秒の時点で param.kind により切断する (監視の期限は 10 秒)。
    if (param.counter == 0U)
    {
        counter_ptr = nullptr;
    }

    // Pre-Assert

    // Act
    // [手順] - param.checked_at_sec の時点で、param.counter の番号を指定して同じセッションを検査する。
    int actual_ret = potr_internal_group_check_released_session(&ctx, 3U, 42U, &session_ts, counter_ptr,
                                                                cplat_monotonic_time{param.checked_at_sec, 0}, nullptr);

    // Assert
    // [確認_正常系] - potr_internal_group_check_released_session() の戻り値が param.expected_ret であること。
    EXPECT_EQ(param.expected_ret, actual_ret);
}

INSTANTIATE_TEST_SUITE_P(
    Boundaries, potrPeerTableReleasedCheckTest,
    Values(ReleasedCheckParam{"fixed_fin_larger_before_deadline", 109, 10U, POTR_INTERNAL_RELEASED_CLOSED, 1,
                              POTR_ERR_PROTOCOL, 0},
           ReleasedCheckParam{"fixed_fin_larger_at_deadline", 110, 10U, POTR_INTERNAL_RELEASED_CLOSED, 1, POTR_OK, 0},
           ReleasedCheckParam{"fixed_fin_same_after_long_time", 100000, 9U, POTR_INTERNAL_RELEASED_CLOSED, 1,
                              POTR_ERR_PROTOCOL, 0},
           ReleasedCheckParam{"fixed_fin_without_counter_before_deadline", 109, 0U, POTR_INTERNAL_RELEASED_CLOSED, 1,
                              POTR_ERR_PROTOCOL, 0},
           ReleasedCheckParam{"fixed_fin_without_counter_at_deadline", 110, 0U, POTR_INTERNAL_RELEASED_CLOSED, 1,
                              POTR_OK, 0},
           ReleasedCheckParam{"fixed_expired_larger", 100, 10U, POTR_INTERNAL_RELEASED_EXPIRED, 1, POTR_OK, 0},
           ReleasedCheckParam{"fixed_expired_same_after_long_time", 100000, 9U, POTR_INTERNAL_RELEASED_EXPIRED, 1,
                              POTR_ERR_PROTOCOL, 0},
           ReleasedCheckParam{"range_fin_larger_before_deadline", 109, 10U, POTR_INTERNAL_RELEASED_CLOSED, 0,
                              POTR_ERR_PROTOCOL, 0},
           ReleasedCheckParam{"range_fin_larger_at_deadline", 110, 10U, POTR_INTERNAL_RELEASED_CLOSED, 0, POTR_OK, 0},
           ReleasedCheckParam{"range_fin_same_after_long_time", 100000, 9U, POTR_INTERNAL_RELEASED_CLOSED, 0,
                              POTR_ERR_PROTOCOL, 0},
           ReleasedCheckParam{"range_fin_without_counter_before_deadline", 109, 0U, POTR_INTERNAL_RELEASED_CLOSED, 0,
                              POTR_ERR_PROTOCOL, 0},
           ReleasedCheckParam{"range_fin_without_counter_at_deadline", 110, 0U, POTR_INTERNAL_RELEASED_CLOSED, 0,
                              POTR_OK, 0},
           ReleasedCheckParam{"range_expired_larger", 100, 10U, POTR_INTERNAL_RELEASED_EXPIRED, 0, POTR_OK, 0},
           ReleasedCheckParam{"range_expired_same_after_long_time", 100000, 9U, POTR_INTERNAL_RELEASED_EXPIRED, 0,
                              POTR_ERR_PROTOCOL, 0}),
    [](const TestParamInfo<ReleasedCheckParam> &param_info) { return std::string(param_info.param.name); });

// 固定の相手を切断した後は、切断の前に届かなかった番号も含めて、最大の番号以下のパケットを再送攻撃の検出の窓が破棄することの確認
TEST(potrPeerTableTest, released_fixed_peer_rejects_unreceived_smaller_counter)
{
    // Arrange
    // [状態確認] - 番号 5 を指定した potr_internal_replay_window_accept_full() の戻り値が POTR_OK であること。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    potr_packet packet = {};
    ctx.peers = &peer;
    ctx.max_peers = 1;
    peer.active = 1;
    peer.is_fixed = 1;
    peer.member_id = 2U;
    peer.peer_session_known = 1;
    peer.peer_session_id = 42U;
    peer.peer_session_ts = cplat_utc_time{2000, 0};
    packet.session_id = 42U;
    packet.session_tv_sec = 2000;
    potr_internal_replay_window_prepare(&peer.replay_window, &packet);
    // [状態確認] - 番号 9 を指定した potr_internal_replay_window_accept_full() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_replay_window_accept_full(&peer.replay_window, &packet, {0U, 5U}));
    // [状態] - 番号 5 と 9 を受け取り、6 から 8 が届いていない固定の相手を用意する。
    ASSERT_EQ(POTR_OK, potr_internal_replay_window_accept_full(&peer.replay_window, &packet, {0U, 9U}));

    // Pre-Assert

    // Act
    // [手順] - 期限切れの種別を指定して potr_internal_group_mark_fixed_released() を呼び出す。
    potr_internal_group_mark_fixed_released(&ctx, &peer, POTR_INTERNAL_RELEASED_EXPIRED, cplat_monotonic_time{100, 0});
    // [手順] - 届いていなかった番号 7 を指定して potr_internal_replay_window_accept_full() を呼び出す。
    int smaller_ret = potr_internal_replay_window_accept_full(&peer.replay_window, &packet, {0U, 7U});
    // [手順] - 番号 10 を指定して potr_internal_replay_window_accept_full() を呼び出す。
    int larger_ret = potr_internal_replay_window_accept_full(&peer.replay_window, &packet, {0U, 10U});

    // Assert
    // [確認_正常系] - peer.released_kind が POTR_INTERNAL_RELEASED_EXPIRED であること。
    EXPECT_EQ(POTR_INTERNAL_RELEASED_EXPIRED, peer.released_kind);
    // [確認_異常系] - 番号 7 の potr_internal_replay_window_accept_full() の戻り値が POTR_OK 以外であること。
    EXPECT_NE(POTR_OK, smaller_ret);
    // [確認_正常系] - 番号 10 の potr_internal_replay_window_accept_full() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, larger_ret);
}

// 同じセッションの相手を再び切断した場合に、記録を 1 件のまま更新し、最大の番号を小さくしないことの確認
TEST(potrPeerTableTest, record_of_same_session_is_updated_in_place)
{
    // Arrange
    // [状態] - 100 秒の時点で、最大の番号が 9 の FIN の記録を作る。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peers[2] = {};
    potr_internal_released_session_entry released[2] = {};
    const cplat_utc_time session_ts = {2000, 0};
    ctx.peers = peers;
    ctx.max_peers = 2;
    ctx.group_released = released;
    ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_timeout.value = cplat_timespan{10, 0};
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_CLOSED, 3U, 42U, &session_ts, {0U, 9U},
                                                cplat_monotonic_time{100, 0});

    // Pre-Assert

    // Act
    // [手順] - 200 秒の時点で、最大の番号が 8 の期限切れの記録を加える。
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_EXPIRED, 3U, 42U, &session_ts, {0U, 8U},
                                                cplat_monotonic_time{200, 0});
    uint64_t max_after_smaller = released[0].max_counter.lo;
    // [手順] - 300 秒の時点で、最大の番号が 20 の期限切れの記録を加える。
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_EXPIRED, 3U, 42U, &session_ts, {0U, 20U},
                                                cplat_monotonic_time{300, 0});

    // Assert
    EXPECT_EQ(9U, max_after_smaller);           // [確認_正常系] - max_after_smaller が 9 であること。
    EXPECT_EQ(20U, released[0].max_counter.lo); // [確認_正常系] - released[0].max_counter.lo が 20 であること。
    // [確認_正常系] - released[0].kind が POTR_INTERNAL_RELEASED_EXPIRED であること。
    EXPECT_EQ(POTR_INTERNAL_RELEASED_EXPIRED, released[0].kind);
    EXPECT_EQ(310, released[0].expire_at.tv_sec); // [確認_正常系] - released[0].expire_at.tv_sec が 310 であること。
    EXPECT_EQ(0, released[1].active);             // [確認_正常系] - released[1].active が 0 であること。
}

// 記録の枠が満杯なら、監視の期限の内にある FIN の記録以外を先に、古い順に捨てることの確認 (AC-11)
TEST(potrPeerTableTest, full_records_evict_oldest_except_fin_within_deadline)
{
    // Arrange
    // [状態] - 3 つの枠を、10 秒の FIN (セッション 1)、11 秒の期限切れ (セッション 2)、12 秒の FIN (セッション 3) で満杯にする。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peers[3] = {};
    potr_internal_released_session_entry released[3] = {};
    const cplat_utc_time session_ts = {2000, 0};
    const potr_internal_u128 counter = {0U, 9U};
    ctx.peers = peers;
    ctx.max_peers = 3;
    ctx.group_released = released;
    ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_timeout.value = cplat_timespan{100, 0};
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_CLOSED, 3U, 1U, &session_ts, counter,
                                                cplat_monotonic_time{10, 0});
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_EXPIRED, 3U, 2U, &session_ts, counter,
                                                cplat_monotonic_time{11, 0});
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_CLOSED, 3U, 3U, &session_ts, counter,
                                                cplat_monotonic_time{12, 0});

    // Pre-Assert

    // Act
    // [手順] - 13 秒の時点で、FIN の記録 (セッション 4) を加える。
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_CLOSED, 3U, 4U, &session_ts, counter,
                                                cplat_monotonic_time{13, 0});
    uint32_t after_first[3] = {released[0].session_id, released[1].session_id, released[2].session_id};
    // [手順] - すべての FIN の記録が期限の内にある 14 秒の時点で、期限切れの記録 (セッション 5) を加える。
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_EXPIRED, 3U, 5U, &session_ts, counter,
                                                cplat_monotonic_time{14, 0});
    uint32_t after_second[3] = {released[0].session_id, released[1].session_id, released[2].session_id};
    // [手順] - セッション 3 の FIN の記録だけが期限を過ぎた 112 秒の時点で、FIN の記録 (セッション 6) を加える。
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_CLOSED, 3U, 6U, &session_ts, counter,
                                                cplat_monotonic_time{112, 0});
    uint32_t after_third[3] = {released[0].session_id, released[1].session_id, released[2].session_id};

    // Assert
    // [確認_正常系] - after_first が 1、4、3 であること。(期限の内にある FIN の記録より先に、期限切れの記録を捨てることの確認)
    EXPECT_THAT(after_first, ElementsAre(1U, 4U, 3U));
    // [確認_正常系] - after_second が 5、4、3 であること。(すべてが期限の内にある FIN の記録なら、最も古いものを捨てることの確認)
    EXPECT_THAT(after_second, ElementsAre(5U, 4U, 3U));
    // [確認_正常系] - after_third が 5、4、6 であること。(期限を過ぎた FIN の記録と期限切れの記録のうち、最も古いものを捨てることの確認)
    EXPECT_THAT(after_third, ElementsAre(5U, 4U, 6U));
}

// セッションの新旧の比較を、切断から監視の期限が過ぎた時点でやめることの確認 (AC-11)
TEST(potrPeerTableTest, older_session_is_new_after_released_deadline)
{
    // Arrange
    // [状態] - 開始時刻が 2000 秒のセッション 42 で通信した後、期限切れで切断し、110 秒に監視の期限が過ぎる固定の相手を用意する。
    potr_internal_peer_context peer = {};
    const cplat_utc_time known_ts = {2000, 0};
    const cplat_utc_time older_ts = {1000, 0};
    peer.peer_session_known = 1;
    peer.peer_session_id = 42U;
    peer.peer_session_ts = known_ts;
    peer.released_kind = POTR_INTERNAL_RELEASED_EXPIRED;
    peer.released_expire_at = cplat_monotonic_time{110, 0};

    // Pre-Assert

    // Act
    // [手順] - 期限の 1 ナノ秒前に、開始時刻が 1000 秒のセッションを比べる。
    int before = group_compare_peer_session(&peer, 7U, &older_ts, cplat_monotonic_time{109, 999999999});
    // [手順] - 期限の時点で、開始時刻が 1000 秒のセッションを比べる。
    int after = group_compare_peer_session(&peer, 7U, &older_ts, cplat_monotonic_time{110, 0});
    // [手順] - 期限の時点で、同じセッションを比べる。
    int same = group_compare_peer_session(&peer, 42U, &known_ts, cplat_monotonic_time{110, 0});
    peer.released_kind = POTR_INTERNAL_RELEASED_NONE;
    // [手順] - 切断していない状態で、開始時刻が 1000 秒のセッションを比べる。
    int connected = group_compare_peer_session(&peer, 7U, &older_ts, cplat_monotonic_time{110, 0});

    // Assert
    EXPECT_GT(0, before);    // [確認_正常系] - before が 0 より小さいこと。
    EXPECT_LT(0, after);     // [確認_正常系] - after が 0 より大きいこと。
    EXPECT_EQ(0, same);      // [確認_正常系] - same が 0 であること。
    EXPECT_GT(0, connected); // [確認_正常系] - connected が 0 より小さいこと。
}

// ピアを解放したときに、送信の速さの制限の残量を待っている送信スレッドを起こすことの確認
// potr-req: id=POTR-DELIVERY-FUNC-010; uuid=9c2e3912-5eb9-4657-989f-b3d5717f0f7d
TEST(potrPeerTableTest, freed_peer_wakes_send_thread)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    int active_when_woken = -1;
    ctx.is_multi_peer = 1;
    ctx.n_peers = 1;
    peer.active = 1;
    peer.peer_id = 7U; // [状態] - 使用中のピアを 1 つ持つ、多対一のサービスを用意する。
    // [状態] - potr_internal_send_queue_wake_flow() から、呼び出された時点の peer.active を残すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_wake_flow(&ctx.send_queue))
        .WillByDefault([&](potr_internal_send_queue *) { active_when_woken = peer.active; });

    // Pre-Assert

    // Act
    potr_internal_peer_free(&ctx, &peer); // [手順] - ピアを解放する。

    // Assert
    EXPECT_EQ(0, active_when_woken); // [確認_正常系] - 使用中でなくなった後に起こすこと。
}

// 届いたことを確かめていない DATA が残るピアを解放したときに、未達を 1 回記録し、閉じる処理の待機を起こすことの確認
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST(potrPeerTableTest, freed_peer_with_unconfirmed_data_is_reported)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peers[2] = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    ctx.n_peers = 2;
    ctx.peers = peers;
    ctx.max_peers = 2;

    // [状態] - 番号 9 まで送り、番号 4 まで届いたことを確かめたピア 7 と、すべて届いたことを確かめたピア 8 を用意する。
    for (size_t i = 0U; i < 2U; i++)
    {
        peers[i].active = 1;
        peers[i].peer_id = 7U + i;
        peers[i].send_window.next_seq = 10U;
        peers[i].delivery.confirmed_seq = (i == 0U) ? 5U : 10U;
    }

    // Pre-Assert
    // [Pre-Assert確認_正常系] - すべて届いたことを確かめたピア 8 では、potr_internal_report_undelivered() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_report_undelivered(_, 8U, _, _, _)).Times(0);
    // [Pre-Assert確認_異常系] - potr_internal_report_undelivered() が、ピア 7、相手がいなくなった理由、確かめた番号の次 5、送った番号の次 10 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_report_undelivered(&ctx, 7U, POTR_UNDELIVERED_REASON_PEER_GONE, 5U, 10U))
        .Times(1);
    // [Pre-Assert確認_正常系] - potr_internal_delivery_notify() が、解放のたびに 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_delivery_notify(&ctx)).Times(2);

    // Act
    potr_internal_peer_free(&ctx, &peers[0]); // [手順] - 確かめていない DATA が残るピアを解放する。
    potr_internal_peer_free(&ctx, &peers[0]); // [手順] - 同じピアを、もう一度解放する。
    potr_internal_peer_free(&ctx, &peers[1]); // [手順] - すべて届いたことを確かめたピアを解放する。

    // Assert
    EXPECT_EQ(0, ctx.n_peers); // [確認_正常系] - 使用中のピアがないこと。
}

// 再送をしない GROUP のピアを解放しても、未達を記録しないことの確認
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST(potrPeerTableTest, freed_group_peer_is_not_reported)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP; // [状態] - DATA を送った GROUP のピアを用意する。
    ctx.is_multi_peer = 1;
    ctx.n_peers = 1;
    peer.active = 1;
    peer.peer_id = 7U;
    peer.send_window.next_seq = 10U;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_report_undelivered() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_report_undelivered(_, _, _, _, _)).Times(0);

    // Act
    potr_internal_peer_free(&ctx, &peer); // [手順] - ピアを解放する。

    // Assert
    EXPECT_EQ(0, peer.active); // [確認_正常系] - 使用中でなくなること。
}

// ピアへの FIN に、最初に渡せなかった番号と、送った番号の次を載せることの確認
// potr-req: id=POTR-SERVICE-FUNC-005; uuid=b556164c-2c90-4636-b4d3-1ba8d1adfd35
TEST(potrPeerTableTest, fin_carries_received_and_sent_sequence)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    uint32_t received_next = 0U;
    uint32_t sent_next = 0U;
    uint16_t flags = 0U;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.sock[0] = static_cast<cplat_socket>(9);
    peer.active = 1;
    peer.dest_addr[0].address = cplat_hton32(0x7F000001U);
    peer.dest_addr[0].port = cplat_hton16(5000U);
    peer.send_window.next_seq = 40U;
    peer.send_has_data = 1; // [状態] - 番号 39 まで DATA を送ったピアを用意する。
    // [状態] - potr_internal_receive_start_fin_seq() から 23 を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_receive_start_fin_seq(&peer.receive_start)).WillByDefault(Return(23U));
    int recorder_token = 0;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&recorder_token);
    // [状態] - potr_internal_trace_point_record_send() から、送ったパケットの番号とフラグを残して戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_trace_point_record_send(_, _, _, _, _, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, const potr_packet *plain_packet, const uint8_t *, size_t,
                const cplat_ipv4_endpoint *, int, int)
            {
                received_next = cplat_ntoh32(plain_packet->seq_num);
                sent_next = cplat_ntoh32(plain_packet->ack_num);
                flags = cplat_ntoh16(plain_packet->flags);
            });

    // Pre-Assert

    // Act
    potr_internal_peer_send_fin(&ctx, &peer); // [手順] - ピアへ FIN を送る。

    // Assert
    EXPECT_EQ(23U, received_next); // [確認_正常系] - 受け取った番号の次が 23 であること。
    EXPECT_EQ(40U, sent_next);     // [確認_正常系] - 送った番号の次が 40 であること。
    // [確認_正常系] - FIN と、番号が有効であることを表すフラグが付くこと。
    EXPECT_EQ(POTR_FLAG_FIN | POTR_FLAG_FIN_TARGET_VALID, flags & (POTR_FLAG_FIN | POTR_FLAG_FIN_TARGET_VALID));
}

// 閉じる期限を過ぎた後も、使用中のすべてのピアへ、すべての経路で FIN を送ることの確認
// potr-req: id=POTR-SERVICE-FUNC-005; uuid=b556164c-2c90-4636-b4d3-1ba8d1adfd35
TEST(potrPeerTableTest, fin_is_sent_to_all_peers_after_close_deadline)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peers[3] = {};
    std::vector<const cplat_ipv4_endpoint *> destinations;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.sock[0] = static_cast<cplat_socket>(9);
    ctx.sock[1] = static_cast<cplat_socket>(10);
    ctx.peers = peers;
    ctx.max_peers = 3;
    for (size_t i = 0U; i < 3U; i++)
    {
        peers[i].active = (i != 1U) ? 1 : 0;
        for (size_t path = 0U; path < 2U; path++)
        {
            peers[i].dest_addr[path].address = cplat_hton32(0x7F000001U);
            peers[i].dest_addr[path].port = cplat_hton16(5000U);
        }
    } // [状態] - 3 個の位置のうち 2 個を使用中とし、経路を 2 本とする。
    // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    // [状態] - potr_internal_close_is_expired() から、期限を過ぎたことを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_close_is_expired(_)).WillByDefault(Return(1));
    // [状態] - potr_internal_udp_sendto_fin() から、宛先を残し、送信の空きがないまま待ち終えたことを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_udp_sendto_fin(_, _, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, const void *, size_t, const cplat_ipv4_endpoint *endpoint)
            {
                destinations.push_back(endpoint);
                return POTR_ERR_TIMEOUT;
            });

    // Pre-Assert

    // Act
    potr_internal_peer_table_send_fin(&ctx); // [手順] - 全ピアへ FIN を送る。

    // Assert
    // [確認_正常系] - 使用中の 2 個のピアへ、2 本の経路で 1 回ずつ送ること。
    EXPECT_EQ((std::vector<const cplat_ipv4_endpoint *>{&peers[0].dest_addr[0], &peers[0].dest_addr[1],
                                                        &peers[2].dest_addr[0], &peers[2].dest_addr[1]}),
              destinations);
}
