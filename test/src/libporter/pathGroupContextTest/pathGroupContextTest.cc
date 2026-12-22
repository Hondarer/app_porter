/**
 *******************************************************************************
 *  @file           pathGroupContextTest.cc
 *  @brief          既存経路状態とピア別グループ選択の接続を検証します。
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
#include <porter/porter_result.h>
using namespace testing;

// N:1 の選択状態と切り替えがピアごとに独立していることの確認
TEST(pathGroupContextTest, n1_peers_select_independently)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peers[2] = {};
    potr_internal_path_group_result first = {};
    potr_internal_path_group_result second = {};
    potr_internal_path_group_result switched = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.service.path_group[0] = 1;
    ctx.service.path_group[1] = 3;
    ctx.health_interval = potr_time_setting{cplat_timespan{0, 10000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.health_timeout = potr_time_setting{cplat_timespan{0, 100000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.n_path = 2;
    ctx.sock[0] = static_cast<cplat_socket>(7);
    ctx.sock[1] = static_cast<cplat_socket>(8);
    peers[0].peer_id = 1;
    peers[1].peer_id = 2;
    for (size_t i = 0; i < 2; i++)
    {
        peers[i].dest_addr[0].address = peers[i].dest_addr[1].address = 1;
        peers[i].dest_addr[0].port = peers[i].dest_addr[1].port = 1;
    }
    // [状態] - 2 ピアの異なる論理接続状態を用意し、単一スレッドで判定する。
    peers[0].path_logical_alive[0] = 1;
    peers[1].path_logical_alive[1] = 1;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、1 秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - グループ選択で公開イベントを通知しないこと。
    EXPECT_CALL(mock_porter, potr_internal_callback_emit(_, _, _, _, _)).Times(0);
    // Act
    int actual_ret_first = potr_internal_path_group_select(&ctx, &peers[0], &first);
    int actual_ret_second = potr_internal_path_group_select(&ctx, &peers[1], &second);
    peers[0].path_logical_alive[0] = 0;
    peers[0].path_logical_alive[1] = 1;
    int actual_ret_switch = potr_internal_path_group_select(&ctx, &peers[0], &switched);
    // [手順] - 各ピアを選択し、1 者目だけを下位グループへ切り替える。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_first);              // [確認_正常系] - 1 者目を選択できること。
    EXPECT_EQ(POTR_OK, actual_ret_second);             // [確認_正常系] - 2 者目を選択できること。
    EXPECT_EQ(POTR_OK, actual_ret_switch);             // [確認_正常系] - 1 者目を切り替えられること。
    EXPECT_EQ(1U, first.data_paths);                   // [確認_正常系] - 1 者目は経路 0 を使うこと。
    EXPECT_EQ(2U, second.data_paths);                  // [確認_正常系] - 2 者目は経路 1 を使うこと。
    EXPECT_EQ(1U, switched.changed);                   // [確認_正常系] - 1 者目の変更を記録すること。
    EXPECT_EQ(3U, peers[1].path_group_state.selected); // [確認_正常系] - 2 者目の選択状態を維持すること。
    EXPECT_EQ(0U, ctx.path_group_state.selected);      // [確認_正常系] - サービス共通の選択状態を使わないこと。
}

// TCP の経路の選択が、送信の待機中も保持される tcp_send_mutex を取得せずに、接続の有無を採取することの確認
TEST(pathGroupContextTest, tcp_select_reads_connection_without_send_mutex)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_path_group_result result = {};
    ctx.service.type = POTR_TYPE_TCP;
    ctx.service.path_group[0] = 1;
    ctx.service.path_group[1] = 1;
    ctx.health_interval = potr_time_setting{cplat_timespan{0, 10000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.health_timeout = potr_time_setting{cplat_timespan{0, 100000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.n_path = 2;
    ctx.tcp_conn_fd[0] = static_cast<cplat_socket>(7); // [状態] - 経路 0 を接続済みにする。
    ctx.tcp_conn_fd[1] = CPLAT_INVALID_SOCKET;         // [状態] - 経路 1 を未接続にする。
    ctx.path_logical_alive[0] = 1;
    ctx.path_logical_alive[1] = 1;
    for (int i = 0; i < 2; i++)
    {
        delegate_real_cplat_local_lock_create(&ctx.tcp_send_mutex[i]);
        delegate_real_cplat_local_lock_create(&ctx.tcp_lifecycle_mutex[i]);
    }
    delegate_real_cplat_local_lock_create(&ctx.callback_mutex);
    // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が ctx.callback_mutex を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.callback_mutex, _)).Times(1);
    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が ctx.tcp_lifecycle_mutex[0] を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.tcp_lifecycle_mutex[0], _)).Times(1);
    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が ctx.tcp_lifecycle_mutex[1] を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.tcp_lifecycle_mutex[1], _)).Times(1);
    // [Pre-Assert確認_異常系] - ctx.tcp_send_mutex[0] を指定した cplat_local_lock_lock() の呼び出しがないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.tcp_send_mutex[0], _)).Times(0);
    // [Pre-Assert確認_異常系] - ctx.tcp_send_mutex[1] を指定した cplat_local_lock_lock() の呼び出しがないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.tcp_send_mutex[1], _)).Times(0);

    // Act
    int actual_ret = potr_internal_path_group_select(&ctx, nullptr, &result); // [手順] - TCP の経路を選択する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - potr_internal_path_group_select() の戻り値が POTR_OK であること。
    // [確認_正常系] - result.selected_paths が 1 であること。(接続済みの経路 0 だけを選択したことの確認)
    EXPECT_EQ(1U, result.selected_paths);

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.callback_mutex);
    for (int i = 0; i < 2; i++)
    {
        delegate_real_cplat_local_lock_dispose(ctx.tcp_lifecycle_mutex[i]);
        delegate_real_cplat_local_lock_dispose(ctx.tcp_send_mutex[i]);
    }
}
