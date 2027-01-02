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
#include "potr_health_thread.inject.h"
#include <porter/thread/potr_health_thread.h>
#include <array>
#include <cstring>
#include <set>
#include <vector>

using namespace testing;

// 待機グループの PING を他経路の DATA が抑制しないことの確認
TEST(potrHealthThreadEmissionTest, standby_path_ping_is_not_suppressed_by_selected_path_data)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    std::vector<cplat_socket> emitted;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.health_interval = potr_time_setting{cplat_timespan{0, 100000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.n_path = 2;
    ctx.sock[0] = static_cast<cplat_socket>(7);
    ctx.sock[1] = static_cast<cplat_socket>(8);
    cplat_atomic_store_i32(&ctx.health_running[0], 1, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.health_send_state[0].last_valid_data_send_at = cplat_monotonic_time{1, 0};
    ctx.health_send_state[0].has_last_valid_data_send = 1;
    ctx.health_send_state[1].last_ping_send_at = cplat_monotonic_time{0, 800000000};
    ctx.health_send_state[1].has_last_ping_send = 1;

    // [状態] - 送信ウィンドウのロックを ctx.send_window_mutex へ作成する。
    // [状態確認] - delegate_real_cplat_local_lock_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.send_window_mutex));

    // [状態確認] - DATA と health 送信時刻を保護するロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.health_mutex[0]));

    // [状態] - cplat_monotonic_time_now() から、出力に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });
    potr_internal_tx_session_init(&ctx.tx_session);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 待機グループに PING を 1 回送ること。
    // [Pre-Assert手順] - 送出経路を記録し、ヘルス スレッドを停止する。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .Times(1)
        .WillOnce(
            [&](potr_context *c, int path_idx, const void *, size_t, const cplat_ipv4_endpoint *, cplat_error *)
            {
                emitted.push_back(c->sock[path_idx]);
                cplat_atomic_store_i32(&ctx.health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return POTR_OK;
            });

    // Act
    // [手順] - 経路 0 が DATA を送った直後に経路 1 の PING 期限を迎える。
    test_health_thread_run(&ctx);

    // Assert
    EXPECT_EQ((std::vector<cplat_socket>{8}), emitted); // [確認_正常系] - 待機経路だけに PING を送ること。

    // [確認_正常系] - ctx.health_send_state[1].last_ping_send_at.tv_sec が 1 であること。
    EXPECT_EQ(1, ctx.health_send_state[1].last_ping_send_at.tv_sec);

    // [確認_正常系] - ctx.health_send_state[1].last_ping_send_at.tv_nsec が 0 であること。
    EXPECT_EQ(0, ctx.health_send_state[1].last_ping_send_at.tv_nsec);

    // [確認_正常系] - 送った経路だけの PING 時刻を更新すること。
    EXPECT_EQ(1, ctx.health_send_state[1].has_last_ping_send);

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.health_mutex[0]);
}

// 同じ経路の PING 状態を二重に通知しないことの確認
TEST(potrHealthThreadEmissionTest, unchanged_ping_is_announced_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_TCP;
    ctx.tcp_conn_fd[0] = static_cast<cplat_socket>(7);
    potr_internal_tx_session_init(&ctx.tx_session);

    // [状態確認] - 経路の送信ロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.tcp_send_mutex[0]));

    // [状態確認] - 経路の送信ロックを取得できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_lock(ctx.tcp_send_mutex[0], cplat_timespan_infinity()));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 同じ状態の PING を 1 回だけ書き込むこと。
    // [Pre-Assert手順] - PING の書き込みに成功を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _)).WillOnce(Return(POTR_OK));

    // Act
    // [手順] - 同じ経路の状態を変更せずに 2 回通知する。
    int first = potr_internal_tcp_announce_ping_state_locked(&ctx, 0);
    int second = potr_internal_tcp_announce_ping_state_locked(&ctx, 0);

    // Assert
    EXPECT_EQ(POTR_OK, first);  // [確認_正常系] - 初回の通知が成功すること。
    EXPECT_EQ(POTR_OK, second); // [確認_正常系] - 通知を省略しても成功を返すこと。

    // Cleanup
    delegate_real_cplat_local_lock_unlock(ctx.tcp_send_mutex[0]);
    delegate_real_cplat_local_lock_dispose(ctx.tcp_send_mutex[0]);
}

// ヘルス処理の開始前には DATA の送信時刻を記録しないことの確認
TEST(potrHealthThreadEmissionTest, data_before_health_lock_creation_is_ignored)
{
    // Arrange
    potr_context ctx = {};

    // Act
    // [手順] - ロックの作成前に DATA の送信時刻を渡す。
    potr_internal_health_send_data_record(&ctx, 0, cplat_monotonic_time{1, 0});

    // Assert
    // [確認_正常系] - 送信時刻が未記録のままであること。
    EXPECT_EQ(0, ctx.health_send_state[0].has_last_valid_data_send);
}
