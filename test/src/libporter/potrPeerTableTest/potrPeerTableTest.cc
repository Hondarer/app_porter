#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <mock_string.h>
#include <porter/porter_result.h>
#include <algorithm>
#include <cstring>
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

// 欠番による切断の後は、現在の基点より前の通番では基点を戻さないことの確認
TEST(potrPeerTableTest, forward_rebase_ignores_older_seq)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_internal_peer_context peer = {};
    peer.recv_window.base_seq = 100U;
    peer.recv_rebase = POTR_INTERNAL_RECV_REBASE_FORWARD; // [状態] - 基点 100 以降の通番を待つピアを用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_window_recv_reset() が通番 105 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_window_recv_reset(&peer.recv_window, 105U)).Times(1);

    // Act
    potr_internal_peer_rebase_recv_window(&peer, 99U); // [手順] - 基点より前の通番 99 で呼ぶ。
    potr_internal_recv_rebase rebase_after_old = peer.recv_rebase;
    potr_internal_peer_rebase_recv_window(&peer, 105U); // [手順] - 基点より先の通番 105 で呼ぶ。

    // Assert
    // [確認_正常系] - 古い通番の後の peer.recv_rebase が POTR_INTERNAL_RECV_REBASE_FORWARD のままであること。
    EXPECT_EQ(POTR_INTERNAL_RECV_REBASE_FORWARD, rebase_after_old);
    // [確認_正常系] - 先の通番の後の peer.recv_rebase が POTR_INTERNAL_RECV_REBASE_NONE であること。
    EXPECT_EQ(POTR_INTERNAL_RECV_REBASE_NONE, peer.recv_rebase);
}

// 範囲の端局を解放した記録 (個別切断と FIN) が、同じセッションの受信で期限を延ばさず、期限の後に受け入れることの確認
TEST(potrPeerTableTest, closed_record_of_range_peer_is_not_extended)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_released_session_entry released[2] = {};
    const cplat_utc_time session_ts = {2000, 0};
    ctx.group_released = released;
    ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_timeout.value = cplat_timespan{10, 0};
    ctx.max_peers = 2;
    potr_internal_peer_context peers[2] = {};
    ctx.peers = peers;
    // [状態] - 100 秒の時点で解放した、メンバー 3、セッション 42 の範囲の端局の記録を作る (監視の期限は 10 秒)。
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_CLOSED, 3U, 42U, &session_ts,
                                                potr_internal_u128{0U, 9U}, cplat_monotonic_time{100, 0});

    // Pre-Assert

    // Act
    int ret_early = potr_internal_group_check_released_session(
        &ctx, 3U, 42U, &session_ts, nullptr, cplat_monotonic_time{105, 0}, nullptr); // [手順] - 105 秒に検査する。
    // [手順] - 期限の直前に検査する。
    int ret_last = potr_internal_group_check_released_session(
        &ctx, 3U, 42U, &session_ts, nullptr, cplat_monotonic_time{109, 999999999}, nullptr);
    // [手順] - 期限の 110 秒に検査する。
    int ret_after = potr_internal_group_check_released_session(
        &ctx, 3U, 42U, &session_ts, nullptr, cplat_monotonic_time{110, 0}, nullptr);

    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, ret_early); // [確認_正常系] - 105 秒の戻り値が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, ret_last);  // [確認_正常系] - 期限の直前の戻り値が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_OK, ret_after);           // [確認_正常系] - 期限の 110 秒の戻り値が POTR_OK であること。
}

// 固定の相手の個別切断の記録が、同じセッションの受信で期限を延ばさず、期限の後に自局からの送信と受信を再開することの確認
TEST(potrPeerTableTest, explicit_record_of_fixed_peer_is_not_extended)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    const cplat_utc_time session_ts = {2000, 0};
    ctx.peers = &peer;
    ctx.max_peers = 1;
    ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_timeout.value = cplat_timespan{10, 0};
    peer.active = 1;
    peer.is_fixed = 1;
    peer.member_id = 2U;
    peer.peer_session_known = 1;
    peer.peer_session_id = 42U;
    peer.peer_session_ts = session_ts;
    potr_internal_group_mark_fixed_released(&ctx, &peer, 1, cplat_monotonic_time{100, 0});
    // [状態] - 100 秒の時点で個別切断した、メンバー 2、セッション 42 の固定の相手を用意する (監視の期限は 10 秒)。

    // Pre-Assert

    // Act
    int ret_last = potr_internal_group_check_released_session(
        &ctx, 2U, 42U, &session_ts, nullptr, cplat_monotonic_time{109, 0}, nullptr); // [手順] - 期限の前に検査する。
    // [手順] - 期限の直前に、送信を止めている相手かを判定する。
    int stopped_last = potr_internal_peer_group_explicit_disconnected(&peer, cplat_monotonic_time{109, 999999999});
    // [手順] - 期限の 110 秒に、送信を止めている相手かを判定する。
    int stopped_after = potr_internal_peer_group_explicit_disconnected(&peer, cplat_monotonic_time{110, 0});
    // [手順] - 期限の 110 秒に検査する。
    int ret_after = potr_internal_group_check_released_session(
        &ctx, 2U, 42U, &session_ts, nullptr, cplat_monotonic_time{110, 0}, nullptr);

    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, ret_last); // [確認_正常系] - 期限の前の検査の戻り値が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(1, stopped_last);             // [確認_正常系] - 期限の直前の判定が 1 (送信を止めている) であること。
    EXPECT_EQ(0, stopped_after);            // [確認_正常系] - 期限の 110 秒の判定が 0 (送信を再開する) であること。
    EXPECT_EQ(POTR_OK, ret_after);          // [確認_正常系] - 期限の 110 秒の検査の戻り値が POTR_OK であること。
}

// 記録の枠が満杯なら、期限切れの記録を先に捨て、次に FIN と個別切断の記録のうち最も古いものを捨てることの確認
TEST(potrPeerTableTest, full_records_evict_expired_then_oldest_closed)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peers[2] = {};
    potr_internal_released_session_entry released[2] = {};
    const cplat_utc_time session_ts = {2000, 0};
    const potr_internal_u128 counter = {0U, 9U};
    ctx.peers = peers;
    ctx.max_peers = 2;
    ctx.group_released = released;
    ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_timeout.value = cplat_timespan{100, 0};
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_CLOSED, 3U, 1U, &session_ts, counter,
                                                cplat_monotonic_time{10, 0});
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_EXPIRED, 3U, 2U, &session_ts, counter,
                                                cplat_monotonic_time{11, 0});
    // [状態] - 2 つの枠を、10 秒の切断の記録 (セッション 1) と、11 秒の期限切れの記録 (セッション 2) で満杯にする。

    // Pre-Assert

    // Act
    // [手順] - 切断の記録 (セッション 3) を加える。
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_CLOSED, 3U, 3U, &session_ts, counter,
                                                cplat_monotonic_time{12, 0});
    uint32_t first_ids[2] = {released[0].session_id, released[1].session_id};
    // [手順] - 切断の記録 (セッション 4) を加える。
    potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_CLOSED, 3U, 4U, &session_ts, counter,
                                                cplat_monotonic_time{13, 0});

    // Assert
    // [確認_正常系] - 1 回目の後の記録が、セッション 1 と 3 であること。(期限切れの記録を先に捨てることの確認)
    EXPECT_THAT(first_ids, ElementsAre(1U, 3U));
    // [確認_正常系] - released[0] が、最も古い記録に替わるセッション 4 であること。
    EXPECT_EQ(4U, released[0].session_id);
    EXPECT_EQ(3U, released[1].session_id); // [確認_正常系] - released[1] がセッション 3 のままであること。
}
