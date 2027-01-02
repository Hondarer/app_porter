#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <cstring>
using namespace testing;

static void set_health_timeout(potr_context &ctx, int64_t milliseconds)
{
    ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_timeout.value = cplat_timespan{milliseconds / 1000, (milliseconds % 1000) * 1000000};
}

static void set_health_interval(potr_context &ctx, int64_t milliseconds)
{
    ctx.health_interval.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_interval.value = cplat_timespan{milliseconds / 1000, (milliseconds % 1000) * 1000000};
}

static cplat_monotonic_time monotonic_ms(int64_t milliseconds)
{
    return cplat_monotonic_time{milliseconds / 1000, (milliseconds % 1000) * 1000000};
}

static bool same_time(cplat_monotonic_time left, cplat_monotonic_time right)
{
    return left.tv_sec == right.tv_sec && left.tv_nsec == right.tv_nsec;
}

static bool same_time(cplat_monotonic_time left, potr_internal_optional_monotonic_time right)
{
    return right.is_set && same_time(left, right.value);
}

static cplat_monotonic_time add_ms(cplat_monotonic_time time, int64_t milliseconds)
{
    time.tv_sec += milliseconds / 1000;
    time.tv_nsec += (milliseconds % 1000) * 1000000;
    if (time.tv_nsec >= 1000000000)
    {
        ++time.tv_sec;
        time.tv_nsec -= 1000000000;
    }
    return time;
}

/* すべての経路のソケットを開いていない状態にする。届いているパケットが残っていないため、期限の時点で切断と判定される。 */
static void close_sockets(potr_context &ctx)
{
    for (cplat_socket &sock : ctx.sock)
    {
        sock = CPLAT_INVALID_SOCKET;
    }
}

TEST(threadRecvHealthTest, service_disabled)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 1;
    // [状態] - 受信済みセッションと監視期限を指定する。
    set_health_timeout(ctx, 0);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{10, 0});
    ctx.peer_port[0] = 123;
    ctx.dest_addr[0].address = 42;
    ctx.dest_addr[0].port = 123;
    ctx.pending_fin = 1;
    ctx.fin_target_seq = 7;
    ctx.peer_session_known = 1;
    ctx.recv_gap.pending = 1;
    ctx.remote_path_ping_state[0] = 1;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 100000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 100000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    InSequence sequence;
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .Times(0); // [Pre-Assert確認_正常系] - 監視有効時だけ時刻を取得すること。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(&slot))
        .Times(0); // [Pre-Assert確認_正常系] - 期限到達時だけパス状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - サービス期限到達時だけ切断すること。
    EXPECT_CALL(mock_porter, potr_internal_window_init(&ctx.recv_window, 0, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - 切断後に受信ウィンドウを初期化すること。
    EXPECT_CALL(mock_porter, thread_recv_wake_udp_interrupt_ping(&ctx, 0))
        .Times(0); // [Pre-Assert確認_正常系] - 有効なサービスの監視末尾で必要な起床を行うこと。
    // Act
    thread_recv_health_check_service(&slot); // [手順] - 1:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(123, ctx.peer_port[0]);            // [確認_正常系] - パス期限に従って送信元ポートを解除すること。
    EXPECT_EQ(42u, ctx.dest_addr[0].address);    // [確認_正常系] - 動的学習したアドレスを期限到達時に解除すること。
    EXPECT_EQ(123, ctx.dest_addr[0].port);       // [確認_正常系] - 動的学習した宛先ポートを期限到達時に解除すること。
    EXPECT_EQ(1, ctx.pending_fin);               // [確認_正常系] - サービス切断時だけ FIN を解除すること。
    EXPECT_EQ(7u, ctx.fin_target_seq);           // [確認_正常系] - サービス切断時だけ FIN 対象番号を初期化すること。
    EXPECT_EQ(1, ctx.peer_session_known);        // [確認_正常系] - サービス切断時だけセッションを解除すること。
    EXPECT_EQ(1, ctx.recv_gap.pending);          // [確認_正常系] - サービス切断時だけ欠番の待機を解除すること。
    EXPECT_EQ(1, ctx.remote_path_ping_state[0]); // [確認_正常系] - サービス切断時だけ相手の受信状態を消去すること。
}

TEST(threadRecvHealthTest, service_before)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 1;
    // [状態] - 受信済みセッションと監視期限を指定する。
    set_health_timeout(ctx, 100);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{10, 0});
    ctx.peer_port[0] = 123;
    ctx.dest_addr[0].address = 42;
    ctx.dest_addr[0].port = 123;
    ctx.pending_fin = 1;
    ctx.fin_target_seq = 7;
    ctx.peer_session_known = 1;
    ctx.recv_gap.pending = 1;
    ctx.remote_path_ping_state[0] = 1;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 99000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 99000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    InSequence sequence;
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .Times(1); // [Pre-Assert確認_正常系] - 監視有効時だけ時刻を取得すること。
    EXPECT_CALL(mock_porter, thread_recv_window_release_held(&slot))
        .Times(0); // [Pre-Assert確認_正常系] - 期限の前は、待たせていたデータを渡さないこと。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(&slot))
        .Times(0); // [Pre-Assert確認_正常系] - 期限到達時だけパス状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - サービス期限到達時だけ切断すること。
    EXPECT_CALL(mock_porter, potr_internal_window_init(&ctx.recv_window, 0, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - 切断後に受信ウィンドウを初期化すること。
    EXPECT_CALL(mock_porter, thread_recv_wake_udp_interrupt_ping(&ctx, 0))
        .Times(1); // [Pre-Assert確認_正常系] - 有効なサービスの監視末尾で必要な起床を行うこと。
    // Act
    thread_recv_health_check_service(&slot); // [手順] - 1:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(123, ctx.peer_port[0]);            // [確認_正常系] - パス期限に従って送信元ポートを解除すること。
    EXPECT_EQ(42u, ctx.dest_addr[0].address);    // [確認_正常系] - 動的学習したアドレスを期限到達時に解除すること。
    EXPECT_EQ(123, ctx.dest_addr[0].port);       // [確認_正常系] - 動的学習した宛先ポートを期限到達時に解除すること。
    EXPECT_EQ(1, ctx.pending_fin);               // [確認_正常系] - サービス切断時だけ FIN を解除すること。
    EXPECT_EQ(7u, ctx.fin_target_seq);           // [確認_正常系] - サービス切断時だけ FIN 対象番号を初期化すること。
    EXPECT_EQ(1, ctx.peer_session_known);        // [確認_正常系] - サービス切断時だけセッションを解除すること。
    EXPECT_EQ(1, ctx.recv_gap.pending);          // [確認_正常系] - サービス切断時だけ欠番の待機を解除すること。
    EXPECT_EQ(1, ctx.remote_path_ping_state[0]); // [確認_正常系] - サービス切断時だけ相手の受信状態を消去すること。
}

TEST(threadRecvHealthTest, service_at_deadline)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    close_sockets(ctx); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    ctx.recv_payload_capacity = 1376U;
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 1;
    // [状態] - 受信済みセッションと監視期限を指定する。
    set_health_timeout(ctx, 100);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{10, 0});
    ctx.peer_port[0] = 123;
    ctx.dest_addr[0].address = 42;
    ctx.dest_addr[0].port = 123;
    ctx.pending_fin = 1;
    ctx.fin_target_seq = 7;
    ctx.peer_session_known = 1;
    ctx.recv_gap.pending = 1;
    ctx.remote_path_ping_state[0] = 1;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 100000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 100000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    InSequence sequence;
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .Times(1); // [Pre-Assert確認_正常系] - 監視有効時だけ時刻を取得すること。
    EXPECT_CALL(mock_porter, thread_recv_window_release_held(&slot))
        .Times(1); // [Pre-Assert確認_正常系] - 経路の状態を同期する前に、待たせていたデータを渡し終えること。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(&slot))
        .Times(1); // [Pre-Assert確認_正常系] - 期限到達時だけパス状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx))
        .Times(1); // [Pre-Assert確認_正常系] - サービス期限到達時だけ切断すること。
    EXPECT_CALL(mock_porter, potr_internal_window_init(&ctx.recv_window, 0, _, 1376U))
        .Times(1); // [Pre-Assert確認_正常系] - 切断後に受信ウィンドウを、受信容量の 1,376 のまま初期化すること。
    EXPECT_CALL(mock_porter, thread_recv_wake_udp_interrupt_ping(&ctx, 1))
        .Times(1); // [Pre-Assert確認_正常系] - 有効なサービスの監視末尾で必要な起床を行うこと。
    // Act
    thread_recv_health_check_service(&slot); // [手順] - 1:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(0, ctx.peer_port[0]);              // [確認_正常系] - パス期限に従って送信元ポートを解除すること。
    EXPECT_EQ(0u, ctx.dest_addr[0].address);     // [確認_正常系] - 動的学習したアドレスを期限到達時に解除すること。
    EXPECT_EQ(0, ctx.dest_addr[0].port);         // [確認_正常系] - 動的学習した宛先ポートを期限到達時に解除すること。
    EXPECT_EQ(0, ctx.pending_fin);               // [確認_正常系] - サービス切断時だけ FIN を解除すること。
    EXPECT_EQ(0u, ctx.fin_target_seq);           // [確認_正常系] - サービス切断時だけ FIN 対象番号を初期化すること。
    EXPECT_EQ(0, ctx.peer_session_known);        // [確認_正常系] - サービス切断時だけセッションを解除すること。
    EXPECT_EQ(0, ctx.recv_gap.pending);          // [確認_正常系] - サービス切断時だけ欠番の待機を解除すること。
    EXPECT_EQ(0, ctx.remote_path_ping_state[0]); // [確認_正常系] - サービス切断時だけ相手の受信状態を消去すること。
}

TEST(threadRecvHealthTest, service_after_deadline)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    close_sockets(ctx); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 1;
    // [状態] - 受信済みセッションと監視期限を指定する。
    set_health_timeout(ctx, 100);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{10, 0});
    ctx.peer_port[0] = 123;
    ctx.dest_addr[0].address = 42;
    ctx.dest_addr[0].port = 123;
    ctx.pending_fin = 1;
    ctx.fin_target_seq = 7;
    ctx.peer_session_known = 1;
    ctx.recv_gap.pending = 1;
    ctx.remote_path_ping_state[0] = 1;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 101000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 101000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    InSequence sequence;
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .Times(1); // [Pre-Assert確認_正常系] - 監視有効時だけ時刻を取得すること。
    EXPECT_CALL(mock_porter, thread_recv_window_release_held(&slot))
        .Times(1); // [Pre-Assert確認_正常系] - 経路の状態を同期する前に、待たせていたデータを渡し終えること。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(&slot))
        .Times(1); // [Pre-Assert確認_正常系] - 期限到達時だけパス状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx))
        .Times(1); // [Pre-Assert確認_正常系] - サービス期限到達時だけ切断すること。
    EXPECT_CALL(mock_porter, potr_internal_window_init(&ctx.recv_window, 0, _, _))
        .Times(1); // [Pre-Assert確認_正常系] - 切断後に受信ウィンドウを初期化すること。
    EXPECT_CALL(mock_porter, thread_recv_wake_udp_interrupt_ping(&ctx, 1))
        .Times(1); // [Pre-Assert確認_正常系] - 有効なサービスの監視末尾で必要な起床を行うこと。
    // Act
    thread_recv_health_check_service(&slot); // [手順] - 1:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(0, ctx.peer_port[0]);              // [確認_正常系] - パス期限に従って送信元ポートを解除すること。
    EXPECT_EQ(0u, ctx.dest_addr[0].address);     // [確認_正常系] - 動的学習したアドレスを期限到達時に解除すること。
    EXPECT_EQ(0, ctx.dest_addr[0].port);         // [確認_正常系] - 動的学習した宛先ポートを期限到達時に解除すること。
    EXPECT_EQ(0, ctx.pending_fin);               // [確認_正常系] - サービス切断時だけ FIN を解除すること。
    EXPECT_EQ(0u, ctx.fin_target_seq);           // [確認_正常系] - サービス切断時だけ FIN 対象番号を初期化すること。
    EXPECT_EQ(0, ctx.peer_session_known);        // [確認_正常系] - サービス切断時だけセッションを解除すること。
    EXPECT_EQ(0, ctx.recv_gap.pending);          // [確認_正常系] - サービス切断時だけ欠番の待機を解除すること。
    EXPECT_EQ(0, ctx.remote_path_ping_state[0]); // [確認_正常系] - サービス切断時だけ相手の受信状態を消去すること。
}

// 最終受信時刻が設定済みで秒 0・ナノ秒 0 の場合に、未受信ではなくその時刻からの経過で期限を判定することの確認
TEST(threadRecvHealthTest, service_zero_time_last_recv_is_judged_by_elapsed_time)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    close_sockets(ctx); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 1;
    // [状態] - 秒 0・ナノ秒 0 の時刻に受信し、現在が 1 [s] で、監視期限が 100 [ms] の状態とする。
    set_health_timeout(ctx, 100);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{0, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{0, 0});
    ctx.peer_port[0] = 123;
    ctx.peer_session_known = 1;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 1;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx))
        .Times(1); // [Pre-Assert確認_正常系] - 秒 0 の受信時刻から期限を過ぎたため、サービスを切断すること。
    // Act
    thread_recv_health_check_service(&slot); // [手順] - 1:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(0, ctx.peer_port[0]); // [確認_正常系] - 秒 0 の受信時刻から経路の期限を判定し、ポートを解除すること。
    EXPECT_EQ(0, ctx.peer_session_known); // [確認_正常系] - 秒 0 の受信時刻から期限を判定し、セッションを解除すること。
    // [確認_正常系] - 切断の後に最終受信時刻を未設定にすること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&ctx.last_recv_at));
}

TEST(threadRecvHealthTest, service_inactive_service)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    close_sockets(ctx); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 1;
    // [状態] - 受信済みセッションと監視期限を指定する。
    set_health_timeout(ctx, 100);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{10, 0});
    ctx.peer_port[0] = 123;
    ctx.dest_addr[0].address = 42;
    ctx.dest_addr[0].port = 123;
    ctx.pending_fin = 1;
    ctx.fin_target_seq = 7;
    ctx.peer_session_known = 1;
    ctx.recv_gap.pending = 1;
    ctx.remote_path_ping_state[0] = 1;
    cplat_atomic_store_i32(&ctx.health_alive, 0, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 100000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 100000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    InSequence sequence;
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .Times(1); // [Pre-Assert確認_正常系] - 監視有効時だけ時刻を取得すること。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(&slot))
        .Times(1); // [Pre-Assert確認_正常系] - 期限到達時だけパス状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - サービス期限到達時だけ切断すること。
    EXPECT_CALL(mock_porter, potr_internal_window_init(&ctx.recv_window, 0, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - 切断後に受信ウィンドウを初期化すること。
    EXPECT_CALL(mock_porter, thread_recv_wake_udp_interrupt_ping(&ctx, 1))
        .Times(0); // [Pre-Assert確認_正常系] - 有効なサービスの監視末尾で必要な起床を行うこと。
    // Act
    thread_recv_health_check_service(&slot); // [手順] - 1:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(0, ctx.peer_port[0]);              // [確認_正常系] - パス期限に従って送信元ポートを解除すること。
    EXPECT_EQ(0u, ctx.dest_addr[0].address);     // [確認_正常系] - 動的学習したアドレスを期限到達時に解除すること。
    EXPECT_EQ(0, ctx.dest_addr[0].port);         // [確認_正常系] - 動的学習した宛先ポートを期限到達時に解除すること。
    EXPECT_EQ(1, ctx.pending_fin);               // [確認_正常系] - サービス切断時だけ FIN を解除すること。
    EXPECT_EQ(7u, ctx.fin_target_seq);           // [確認_正常系] - サービス切断時だけ FIN 対象番号を初期化すること。
    EXPECT_EQ(1, ctx.peer_session_known);        // [確認_正常系] - サービス切断時だけセッションを解除すること。
    EXPECT_EQ(1, ctx.recv_gap.pending);          // [確認_正常系] - サービス切断時だけ欠番の待機を解除すること。
    EXPECT_EQ(1, ctx.remote_path_ping_state[0]); // [確認_正常系] - サービス切断時だけ相手の受信状態を消去すること。
}

TEST(threadRecvHealthTest, peers_disabled)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    ctx.peers = &peer;
    ctx.max_peers = 1;
    set_health_timeout(ctx, 0);
    // [状態] - ピアとパスの受信時刻、監視状態を指定する。
    peer.active = 1;
    peer.dest_addr[0].address = 42;
    peer.dest_addr[0].port = 123;
    potr_internal_optional_monotonic_time_set(&peer.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&peer.last_recv_at, cplat_monotonic_time{10, 0});
    peer.remote_path_ping_state[0] = 1;
    cplat_atomic_store_i32(&peer.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 100000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 100000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    InSequence sequence;
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.peers_mutex, _))
        .Times(0); // [Pre-Assert確認_正常系] - 有効時だけピアのロックを取得すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_path_clear(&ctx, &peer, 0))
        .Times(0); // [Pre-Assert確認_正常系] - 期限に達したパスだけを解除すること。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(_))
        .Times(0); // [Pre-Assert確認_正常系] - パス解除後に状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peer))
        .Times(0); // [Pre-Assert確認_正常系] - ピア期限到達時だけ切断すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(&ctx, &peer))
        .Times(0); // [Pre-Assert確認_正常系] - 切断したピアを解放すること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(ctx.peers_mutex))
        .Times(0); // [Pre-Assert確認_正常系] - 起床前にロックを解放すること。
    EXPECT_CALL(mock_porter, potr_internal_health_thread_wake(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - ロック解放後に変化を通知すること。
    // Act
    thread_recv_health_check_peers(&ctx); // [手順] - N:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(1, peer.remote_path_ping_state[0]); // [確認_正常系] - ピア切断時だけ相手の受信状態を消去すること。
}

TEST(threadRecvHealthTest, peers_before)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    ctx.peers = &peer;
    ctx.max_peers = 1;
    set_health_timeout(ctx, 100);
    // [状態] - ピアとパスの受信時刻、監視状態を指定する。
    peer.active = 1;
    peer.dest_addr[0].address = 42;
    peer.dest_addr[0].port = 123;
    potr_internal_optional_monotonic_time_set(&peer.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&peer.last_recv_at, cplat_monotonic_time{10, 0});
    peer.remote_path_ping_state[0] = 1;
    cplat_atomic_store_i32(&peer.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 99000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 99000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_正常系] - 有効時だけピアのロックを取得すること。
    // [Pre-Assert手順] - ロック取得成功を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.peers_mutex, _)).Times(1).WillRepeatedly(Return(CPLAT_OK));
    EXPECT_CALL(mock_porter, potr_internal_peer_path_clear(&ctx, &peer, 0))
        .Times(0); // [Pre-Assert確認_正常系] - 期限に達したパスだけを解除すること。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(_))
        .Times(0); // [Pre-Assert確認_正常系] - パス解除後に状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peer))
        .Times(0); // [Pre-Assert確認_正常系] - ピア期限到達時だけ切断すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(&ctx, &peer))
        .Times(0); // [Pre-Assert確認_正常系] - 切断したピアを解放すること。
    // [Pre-Assert確認_正常系] - 起床前にロックを解放すること。
    // [Pre-Assert手順] - ロック解放成功を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(ctx.peers_mutex)).Times(1).WillRepeatedly(Return());
    EXPECT_CALL(mock_porter, potr_internal_health_thread_wake(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - ロック解放後に変化を通知すること。
    // Act
    thread_recv_health_check_peers(&ctx); // [手順] - N:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(1, peer.remote_path_ping_state[0]); // [確認_正常系] - ピア切断時だけ相手の受信状態を消去すること。
}

TEST(threadRecvHealthTest, peers_at_deadline)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    close_sockets(ctx); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    potr_internal_peer_context peer = {};
    ctx.peers = &peer;
    ctx.max_peers = 1;
    ctx.n_path = 1;
    set_health_timeout(ctx, 100);
    // [状態] - ピアとパスの受信時刻、監視状態を指定する。
    peer.active = 1;
    peer.dest_addr[0].address = 42;
    peer.dest_addr[0].port = 123;
    potr_internal_optional_monotonic_time_set(&peer.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&peer.last_recv_at, cplat_monotonic_time{10, 0});
    peer.remote_path_ping_state[0] = 1;
    cplat_atomic_store_i32(&peer.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 100000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 100000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_正常系] - 有効時だけピアのロックを取得すること。
    // [Pre-Assert手順] - ロック取得成功を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.peers_mutex, _)).Times(1).WillRepeatedly(Return(CPLAT_OK));
    EXPECT_CALL(mock_porter, potr_internal_peer_path_clear(&ctx, &peer, 0))
        .Times(1); // [Pre-Assert確認_正常系] - 期限に達したパスだけを解除すること。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(_))
        .Times(1); // [Pre-Assert確認_正常系] - パス解除後に状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peer))
        .Times(1); // [Pre-Assert確認_正常系] - ピア期限到達時だけ切断すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(&ctx, &peer))
        .Times(1); // [Pre-Assert確認_正常系] - 切断したピアを解放すること。
    // [Pre-Assert確認_正常系] - 起床前にロックを解放すること。
    // [Pre-Assert手順] - ロック解放成功を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(ctx.peers_mutex)).Times(1).WillRepeatedly(Return());
    EXPECT_CALL(mock_porter, potr_internal_health_thread_wake(&ctx))
        .Times(1); // [Pre-Assert確認_正常系] - ロック解放後に変化を通知すること。
    // Act
    thread_recv_health_check_peers(&ctx); // [手順] - N:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(0, peer.remote_path_ping_state[0]); // [確認_正常系] - ピア切断時だけ相手の受信状態を消去すること。
}

TEST(threadRecvHealthTest, peers_after_deadline)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    close_sockets(ctx); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    potr_internal_peer_context peer = {};
    ctx.peers = &peer;
    ctx.max_peers = 1;
    ctx.n_path = 1;
    set_health_timeout(ctx, 100);
    // [状態] - ピアとパスの受信時刻、監視状態を指定する。
    peer.active = 1;
    peer.dest_addr[0].address = 42;
    peer.dest_addr[0].port = 123;
    potr_internal_optional_monotonic_time_set(&peer.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&peer.last_recv_at, cplat_monotonic_time{10, 0});
    peer.remote_path_ping_state[0] = 1;
    cplat_atomic_store_i32(&peer.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 101000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 101000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_正常系] - 有効時だけピアのロックを取得すること。
    // [Pre-Assert手順] - ロック取得成功を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.peers_mutex, _)).Times(1).WillRepeatedly(Return(CPLAT_OK));
    EXPECT_CALL(mock_porter, potr_internal_peer_path_clear(&ctx, &peer, 0))
        .Times(1); // [Pre-Assert確認_正常系] - 期限に達したパスだけを解除すること。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(_))
        .Times(1); // [Pre-Assert確認_正常系] - パス解除後に状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peer))
        .Times(1); // [Pre-Assert確認_正常系] - ピア期限到達時だけ切断すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(&ctx, &peer))
        .Times(1); // [Pre-Assert確認_正常系] - 切断したピアを解放すること。
    // [Pre-Assert確認_正常系] - 起床前にロックを解放すること。
    // [Pre-Assert手順] - ロック解放成功を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(ctx.peers_mutex)).Times(1).WillRepeatedly(Return());
    EXPECT_CALL(mock_porter, potr_internal_health_thread_wake(&ctx))
        .Times(1); // [Pre-Assert確認_正常系] - ロック解放後に変化を通知すること。
    // Act
    thread_recv_health_check_peers(&ctx); // [手順] - N:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(0, peer.remote_path_ping_state[0]); // [確認_正常系] - ピア切断時だけ相手の受信状態を消去すること。
}

TEST(threadRecvHealthTest, peers_inactive_peer)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    ctx.peers = &peer;
    ctx.max_peers = 1;
    set_health_timeout(ctx, 100);
    // [状態] - ピアとパスの受信時刻、監視状態を指定する。
    peer.active = 0;
    peer.dest_addr[0].address = 42;
    peer.dest_addr[0].port = 123;
    potr_internal_optional_monotonic_time_set(&peer.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&peer.last_recv_at, cplat_monotonic_time{10, 0});
    peer.remote_path_ping_state[0] = 1;
    cplat_atomic_store_i32(&peer.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 100000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 100000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_正常系] - 有効時だけピアのロックを取得すること。
    // [Pre-Assert手順] - ロック取得成功を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.peers_mutex, _)).Times(1).WillRepeatedly(Return(CPLAT_OK));
    EXPECT_CALL(mock_porter, potr_internal_peer_path_clear(&ctx, &peer, 0))
        .Times(0); // [Pre-Assert確認_正常系] - 期限に達したパスだけを解除すること。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(_))
        .Times(0); // [Pre-Assert確認_正常系] - パス解除後に状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peer))
        .Times(0); // [Pre-Assert確認_正常系] - ピア期限到達時だけ切断すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(&ctx, &peer))
        .Times(0); // [Pre-Assert確認_正常系] - 切断したピアを解放すること。
    // [Pre-Assert確認_正常系] - 起床前にロックを解放すること。
    // [Pre-Assert手順] - ロック解放成功を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(ctx.peers_mutex)).Times(1).WillRepeatedly(Return());
    EXPECT_CALL(mock_porter, potr_internal_health_thread_wake(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - ロック解放後に変化を通知すること。
    // Act
    thread_recv_health_check_peers(&ctx); // [手順] - N:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(1, peer.remote_path_ping_state[0]); // [確認_正常系] - ピア切断時だけ相手の受信状態を消去すること。
}

TEST(threadRecvHealthTest, peers_dead_peer)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    ctx.peers = &peer;
    ctx.max_peers = 1;
    set_health_timeout(ctx, 100);
    // [状態] - ピアとパスの受信時刻、監視状態を指定する。
    peer.active = 1;
    peer.dest_addr[0].address = 42;
    peer.dest_addr[0].port = 123;
    potr_internal_optional_monotonic_time_set(&peer.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&peer.last_recv_at, cplat_monotonic_time{10, 0});
    peer.remote_path_ping_state[0] = 1;
    cplat_atomic_store_i32(&peer.health_alive, 0, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 100000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 100000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_正常系] - 有効時だけピアのロックを取得すること。
    // [Pre-Assert手順] - ロック取得成功を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.peers_mutex, _)).Times(1).WillRepeatedly(Return(CPLAT_OK));
    EXPECT_CALL(mock_porter, potr_internal_peer_path_clear(&ctx, &peer, 0))
        .Times(0); // [Pre-Assert確認_正常系] - 期限に達したパスだけを解除すること。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(_))
        .Times(0); // [Pre-Assert確認_正常系] - パス解除後に状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peer))
        .Times(0); // [Pre-Assert確認_正常系] - ピア期限到達時だけ切断すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(&ctx, &peer))
        .Times(0); // [Pre-Assert確認_正常系] - 切断したピアを解放すること。
    // [Pre-Assert確認_正常系] - 起床前にロックを解放すること。
    // [Pre-Assert手順] - ロック解放成功を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(ctx.peers_mutex)).Times(1).WillRepeatedly(Return());
    EXPECT_CALL(mock_porter, potr_internal_health_thread_wake(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - ロック解放後に変化を通知すること。
    // Act
    thread_recv_health_check_peers(&ctx); // [手順] - N:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(1, peer.remote_path_ping_state[0]); // [確認_正常系] - ピア切断時だけ相手の受信状態を消去すること。
}

TEST(threadRecvHealthTest, peers_path_only)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    close_sockets(ctx); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    potr_internal_peer_context peer = {};
    ctx.peers = &peer;
    ctx.max_peers = 1;
    ctx.n_path = 1;
    set_health_timeout(ctx, 100);
    // [状態] - ピアとパスの受信時刻、監視状態を指定する。
    peer.active = 1;
    peer.dest_addr[0].address = 42;
    peer.dest_addr[0].port = 123;
    potr_internal_optional_monotonic_time_set(&peer.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_clear(&peer.last_recv_at);
    peer.remote_path_ping_state[0] = 1;
    cplat_atomic_store_i32(&peer.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 100000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 100000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_正常系] - 有効時だけピアのロックを取得すること。
    // [Pre-Assert手順] - ロック取得成功を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.peers_mutex, _)).Times(1).WillRepeatedly(Return(CPLAT_OK));
    EXPECT_CALL(mock_porter, potr_internal_peer_path_clear(&ctx, &peer, 0))
        .Times(1); // [Pre-Assert確認_正常系] - 期限に達したパスだけを解除すること。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(_))
        .Times(1); // [Pre-Assert確認_正常系] - パス解除後に状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peer))
        .Times(0); // [Pre-Assert確認_正常系] - ピア期限到達時だけ切断すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(&ctx, &peer))
        .Times(0); // [Pre-Assert確認_正常系] - 切断したピアを解放すること。
    // [Pre-Assert確認_正常系] - 起床前にロックを解放すること。
    // [Pre-Assert手順] - ロック解放成功を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(ctx.peers_mutex)).Times(1).WillRepeatedly(Return());
    EXPECT_CALL(mock_porter, potr_internal_health_thread_wake(&ctx))
        .Times(1); // [Pre-Assert確認_正常系] - ロック解放後に変化を通知すること。
    // Act
    thread_recv_health_check_peers(&ctx); // [手順] - N:1 の受信期限を確認する。
    // Assert
    EXPECT_EQ(1, peer.remote_path_ping_state[0]); // [確認_正常系] - ピア切断時だけ相手の受信状態を消去すること。
}

TEST(threadRecvHealthTest, tcp_udp)
{
    // Arrange
    // [状態] - 通信方式と health の稼働状態を指定する。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    set_health_interval(ctx, 100);
    cplat_atomic_store_i32(&ctx.health_running[0], 1, CPLAT_MEMORY_ORDER_RELEASE);
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_tcp_health_thread_wake_all(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - 定周期 health 稼働時だけ全パスを起床すること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_ping_now(&ctx, 0))
        .Times(0); // [Pre-Assert確認_正常系] - TCP の状態変化時に health を起床できなければ即時 PING を送ること。
    // Act
    thread_recv_health_wake_tcp(&ctx, 0, 1); // [手順] - 状態変化の起床判断を行う。
}

TEST(threadRecvHealthTest, tcp_unchanged)
{
    // Arrange
    // [状態] - 通信方式と health の稼働状態を指定する。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    set_health_interval(ctx, 100);
    cplat_atomic_store_i32(&ctx.health_running[0], 1, CPLAT_MEMORY_ORDER_RELEASE);
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_tcp_health_thread_wake_all(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - 定周期 health 稼働時だけ全パスを起床すること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_ping_now(&ctx, 0))
        .Times(0); // [Pre-Assert確認_正常系] - TCP の状態変化時に health を起床できなければ即時 PING を送ること。
    // Act
    thread_recv_health_wake_tcp(&ctx, 0, 0); // [手順] - 状態変化の起床判断を行う。
}

TEST(threadRecvHealthTest, tcp_wake_running)
{
    // Arrange
    // [状態] - 通信方式と health の稼働状態を指定する。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    set_health_interval(ctx, 100);
    cplat_atomic_store_i32(&ctx.health_running[0], 1, CPLAT_MEMORY_ORDER_RELEASE);
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_tcp_health_thread_wake_all(&ctx))
        .Times(1); // [Pre-Assert確認_正常系] - 定周期 health 稼働時だけ全パスを起床すること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_ping_now(&ctx, 0))
        .Times(0); // [Pre-Assert確認_正常系] - TCP の状態変化時に health を起床できなければ即時 PING を送ること。
    // Act
    thread_recv_health_wake_tcp(&ctx, 0, 1); // [手順] - 状態変化の起床判断を行う。
}

TEST(threadRecvHealthTest, tcp_no_interval)
{
    // Arrange
    // [状態] - 通信方式と health の稼働状態を指定する。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    set_health_interval(ctx, 0);
    cplat_atomic_store_i32(&ctx.health_running[0], 1, CPLAT_MEMORY_ORDER_RELEASE);
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_tcp_health_thread_wake_all(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - 定周期 health 稼働時だけ全パスを起床すること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_ping_now(&ctx, 0))
        .Times(1); // [Pre-Assert確認_正常系] - TCP の状態変化時に health を起床できなければ即時 PING を送ること。
    // Act
    thread_recv_health_wake_tcp(&ctx, 0, 1); // [手順] - 状態変化の起床判断を行う。
}

TEST(threadRecvHealthTest, tcp_stopped_health)
{
    // Arrange
    // [状態] - 通信方式と health の稼働状態を指定する。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    set_health_interval(ctx, 100);
    cplat_atomic_store_i32(&ctx.health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_tcp_health_thread_wake_all(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - 定周期 health 稼働時だけ全パスを起床すること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_ping_now(&ctx, 0))
        .Times(1); // [Pre-Assert確認_正常系] - TCP の状態変化時に health を起床できなければ即時 PING を送ること。
    // Act
    thread_recv_health_wake_tcp(&ctx, 0, 1); // [手順] - 状態変化の起床判断を行う。
}

// 即時の PING の送信に失敗した場合に WARNING を出すことの確認
TEST(threadRecvHealthTest, tcp_immediate_ping_failure_traces_warning)
{
    // Arrange
    // [状態] - 定周期の health を使わない TCP の通信方式を指定する。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.service.service_id = 11;
    set_health_interval(ctx, 0);
    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_tcp_send_ping_now() が &ctx、0 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_tcp_send_ping_now() から POTR_ERR_IO を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_ping_now(&ctx, 0)).WillOnce(Return(POTR_ERR_IO));
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                                   HasSubstr("immediate PING send failed (result=")))
        .Times(
            1); // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が CPLAT_TRACE_LEVEL_WARNING、nullptr、"immediate PING send failed (result=" を含む文字列を指定して 1 回呼び出されること。
    // Act
    thread_recv_health_wake_tcp(&ctx, 0, 1); // [手順] - 状態変化の起床判断を行う。
}

// 未接続 (POTR_ERR_DISCONNECTED) の即時の PING では WARNING を出さないことの確認
TEST(threadRecvHealthTest, tcp_immediate_ping_disconnected_does_not_trace_warning)
{
    // Arrange
    // [状態] - 定周期の health を使わない TCP の通信方式を指定する。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.service.service_id = 11;
    set_health_interval(ctx, 0);
    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_tcp_send_ping_now() が &ctx、0 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_tcp_send_ping_now() から POTR_ERR_DISCONNECTED を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_ping_now(&ctx, 0)).WillOnce(Return(POTR_ERR_DISCONNECTED));
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, _, _))
        .Times(
            0); // [Pre-Assert確認_正常系] - CPLAT_TRACE_LEVEL_WARNING を指定した cplat_tracer_writef_at() の呼び出しがないこと。
    // Act
    thread_recv_health_wake_tcp(&ctx, 0, 1); // [手順] - 状態変化の起床判断を行う。
}

// 時刻差分を計算できない場合に受信状態を保持することの確認
TEST(threadRecvHealthTest, preserves_service_state_when_time_arithmetic_fails)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.n_path = 1;
    set_health_timeout(ctx, 100);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{10, 0});
    ctx.peer_port[0] = 123;
    ctx.pending_fin = 1; // [状態] - 接続中のパスを用意する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(Return(
            CPLAT_ERR_OUT_OF_RANGE)); // [状態] - cplat_monotonic_time_difference() から CPLAT_ERR_OUT_OF_RANGE を返すように既定動作を設定する。

    // Pre-Assert
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(_))
        .Times(0); // [Pre-Assert確認_異常系] - 計算失敗だけでは切断しないこと。

    // Act
    thread_recv_health_check_service(&slot); // [手順] - 時刻計算失敗中の監視を実行する。

    // Assert
    EXPECT_EQ(123, ctx.peer_port[0]); // [確認_異常系] - 接続情報を保持すること。
    EXPECT_EQ(1, ctx.pending_fin);    // [確認_正常系] - ctx.pending_fin が 1 であること。
}

// 時計取得失敗時に接続状態を更新せず致命的エラーを通知することの確認
TEST(threadRecvHealthTest, clock_failure_preserves_path_state)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.n_path = 1;
    set_health_timeout(ctx, 100);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{10, 0});
    ctx.peer_port[0] = 123;

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_monotonic_time_now() が 1 回呼び出されること。(監視用の時計を取得することの確認)
    // [Pre-Assert手順] - cplat_monotonic_time_now() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_)).WillOnce(Return(CPLAT_ERR_UNKNOWN));
    // [Pre-Assert確認_異常系] - thread_recv_disconnect_service_all_paths() が呼び出されないこと。(不正な時刻で切断を判断しないことの確認)
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(_)).Times(0);
    // [Pre-Assert確認_異常系] - potr_internal_send_queue_abort() が &ctx.send_queue、POTR_ERR_IO を指定して 1 回呼び出されること。(送信キューの待機を解除することの確認)
    EXPECT_CALL(mock_porter, potr_internal_send_queue_abort(&ctx.send_queue, POTR_ERR_IO)).Times(1);

    // Act
    thread_recv_health_check_service(&slot); // [手順] - 監視中の時刻取得を失敗させる。

    // Assert
    // [確認_異常系] - 呼び出し元へ入出力失敗を通知すること。
    EXPECT_EQ(POTR_ERR_IO, cplat_atomic_load_i32(&ctx.fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE));
    EXPECT_EQ(123, ctx.peer_port[0]); // [確認_異常系] - パス状態を変更しないこと。
}

// 妨げ記録もキュー満杯記録もない場合はロックや収集を行わずにゼロ時刻を返すことの確認
TEST(threadRecvHealthTest, slow_peers_idle_returns_zero_without_locking)
{
    // Arrange
    // [状態] - N:1 サーバーで flow_blocking_peers と flow_queue_full_pending が 0 のコンテキストを用意する。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.is_multi_peer = 1;
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 妨げ記録がないため収集関数が呼ばれないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_collect_slow_peers_locked(_, _, _, _, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 切断通知が呼ばれないこと。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(_, _)).Times(0);
    // [Pre-Assert確認_正常系] - ピア解放が呼ばれないこと。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(_, _)).Times(0);
    // Act
    // [手順] - 時刻 1000 [ms] で遅いピアの確認を呼ぶ。
    potr_internal_optional_monotonic_time next = thread_recv_health_check_slow_peers(&ctx, monotonic_ms(1000));
    // Assert
    // [確認_正常系] - 次回確認時刻が未設定であること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&next));
}

// 猶予時間に達した遅いピアをヘルス チェックのタイムアウトと同じ手順で切断し、送信側を起床させることの確認
TEST(threadRecvHealthTest, slow_peers_disconnects_same_as_health_timeout)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    cplat_local_lock *lock = reinterpret_cast<cplat_local_lock *>(0x100);
    ctx.service.service_id = 1;
    ctx.is_multi_peer = 1;
    ctx.peers_mutex = lock;
    ctx.flow_control_config.grace = cplat_timespan{0, 200000000};
    cplat_atomic_store_i32(&ctx.flow_blocking_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    peer.peer_id = 42U;
    peer.active = 1;
    peer.remote_path_ping_state[0] = POTR_PING_STATE_NORMAL;
    // [状態] - 妨げ記録がある N:1 サーバーと、ピア 42 を用意する。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 42U))
        .WillByDefault(Return(
            &peer)); // [状態] - &ctx、42U を指定した potr_internal_peer_find_by_id() から &peer を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_collect_slow_peers_locked(&ctx, _, _, _, _, _))
        .WillByDefault(
            [](potr_context *, cplat_monotonic_time, potr_peer_id *out_peers, cplat_timespan *out_accum, size_t,
               potr_internal_optional_monotonic_time *next_check) -> size_t
            {
                out_peers[0] = 42U;
                out_accum[0] = cplat_timespan{0, 200000000};
                potr_internal_optional_monotonic_time_set(next_check, monotonic_ms(1250));
                return 1U;
            }); // [状態] - 収集関数がピア 42 (積算 200 [ms]) と次回確認時刻 1250 を返すようにする。
    // Pre-Assert
    InSequence seq;
    // [Pre-Assert確認_正常系] - peers_mutex を取得すること。
    // [Pre-Assert手順] - cplat_local_lock_lock() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(lock, _)).Times(1).WillOnce(Return(CPLAT_OK));
    // [Pre-Assert確認_正常系] - peers_mutex 保持下で切断対象を収集すること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_collect_slow_peers_locked(&ctx, _, _, _, _, _)).Times(1);
    // [Pre-Assert確認_正常系] - ヘルス チェックのタイムアウトと同じ切断通知を呼ぶこと。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peer)).Times(1);
    // [Pre-Assert確認_正常系] - 切断通知の後にピアを解放すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(&ctx, &peer)).Times(1);
    // [Pre-Assert確認_正常系] - peers_mutex を解放すること。
    // [Pre-Assert手順] - cplat_local_lock_unlock() から戻る。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(lock)).Times(1).WillOnce(Return());
    // [Pre-Assert確認_正常系] - ロック解放後に送信キューの待機を起床させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(&ctx.send_queue)).Times(1);
    // Act
    // [手順] - 時刻 1200 [ms] で遅いピアの切断確認を呼ぶ。
    potr_internal_optional_monotonic_time next = thread_recv_health_check_slow_peers(&ctx, monotonic_ms(1200));
    // Assert
    EXPECT_TRUE(same_time(monotonic_ms(1250), next)); // [確認_正常系] - 次回確認時刻 1250 [ms] が返ること。
    // [確認_正常系] - ヘルス チェックのタイムアウトと同じく remote_path_ping_state が 0 クリアされること。
    EXPECT_EQ(0U, peer.remote_path_ping_state[0]);
}

// 次の判定予定時刻に達する前はロックと走査を省き、判定間隔の上限が POTR_INTERNAL_FLOW_RECHECK_MS を超えないことの確認
TEST(threadRecvHealthTest, slow_peers_skips_scan_before_next_check_and_clamps_interval)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    cplat_local_lock *lock = reinterpret_cast<cplat_local_lock *>(0x100);
    ctx.service.service_id = 1;
    ctx.is_multi_peer = 1;
    ctx.peers_mutex = lock;
    ctx.flow_control_config.grace = cplat_timespan{0, 200000000};
    cplat_atomic_store_i32(&ctx.flow_blocking_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - 妨げ記録が 1 件ある N:1 サーバーを用意する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(lock, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - lock を指定した cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(lock))
        .WillByDefault(
            Return()); // [状態] - lock を指定した cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_collect_slow_peers_locked(&ctx, _, _, _, _, _))
        .WillByDefault(
            [](potr_context *, cplat_monotonic_time now, potr_peer_id *, cplat_timespan *, size_t,
               potr_internal_optional_monotonic_time *next_check) -> size_t
            {
                potr_internal_optional_monotonic_time_set(next_check, add_ms(now, 200));
                return 0U;
            }); // [状態] - 収集関数が 200 [ms] 後を返すようにする (POTR_INTERNAL_FLOW_RECHECK_MS を超える値)。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 初回と予定時刻到達後の 2 回だけロックを取得すること (間隔内の呼び出しは省く)。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(lock, _)).Times(2);
    // [Pre-Assert確認_正常系] - 初回 (1000) と予定時刻到達後 (1050) の 2 回だけ収集が呼ばれること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_collect_slow_peers_locked(&ctx, _, _, _, _, _)).Times(2);
    // Act
    // [手順] - 時刻 1000 [ms] で初回判定する。
    potr_internal_optional_monotonic_time next1 = thread_recv_health_check_slow_peers(&ctx, monotonic_ms(1000));
    // [手順] - 予定時刻 (1050 [ms]) 未満の 1049 [ms] で呼ぶ。
    potr_internal_optional_monotonic_time next2 = thread_recv_health_check_slow_peers(&ctx, monotonic_ms(1049));
    // [手順] - 予定時刻 (1050 [ms]) で呼ぶ。
    potr_internal_optional_monotonic_time next3 = thread_recv_health_check_slow_peers(&ctx, monotonic_ms(1050));
    // Assert
    // [確認_正常系] - 200 [ms] 後の値を再確認間隔 50 [ms] で上限丸めすること。
    EXPECT_TRUE(same_time(monotonic_ms(1050), next1));
    // [確認_正常系] - 間隔内の呼び出しでは前回の予定時刻をそのまま返すこと。
    EXPECT_TRUE(same_time(next1.value, next2));
    // [確認_正常系] - 予定時刻到達後の呼び出しで次の予定時刻へ進むこと。
    EXPECT_TRUE(same_time(monotonic_ms(1100), next3));
}

// 判定予定時刻に達する前でも、妨げの記録が新しく増えた場合とキュー満杯が新しく記録された場合は即座に判定することの確認
TEST(threadRecvHealthTest, slow_peers_scans_immediately_on_new_blocking_or_queue_full)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    cplat_local_lock *lock = reinterpret_cast<cplat_local_lock *>(0x100);
    ctx.service.service_id = 1;
    ctx.is_multi_peer = 1;
    ctx.peers_mutex = lock;
    ctx.flow_control_config.grace = cplat_timespan{0, 200000000};
    cplat_atomic_store_i32(&ctx.flow_blocking_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - 妨げ記録が 1 件ある N:1 サーバーを用意する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(lock, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - lock を指定した cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(lock))
        .WillByDefault(
            Return()); // [状態] - lock を指定した cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_collect_slow_peers_locked(&ctx, _, _, _, _, _))
        .WillByDefault(
            [](potr_context *context, cplat_monotonic_time now, potr_peer_id *, cplat_timespan *, size_t,
               potr_internal_optional_monotonic_time *next_check) -> size_t
            {
                potr_internal_optional_monotonic_time_clear(&context->flow_queue_full_at);
                cplat_atomic_store_i32(&context->flow_queue_full_pending, 0, CPLAT_MEMORY_ORDER_RELEASE);
                potr_internal_optional_monotonic_time_set(
                    next_check, add_ms(now, static_cast<int64_t>(POTR_INTERNAL_FLOW_RECHECK_MS)));
                return 0U;
            }); // [状態] - 収集関数が再確認間隔 50 [ms] 後を返すようにする。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 初回、妨げ増加時、キュー満杯新規記録時の 3 回ロックを取得すること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(lock, _)).Times(3);
    // [Pre-Assert確認_正常系] - 予定時刻未満でも新しい記録のたびに即座に収集が呼ばれること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_collect_slow_peers_locked(&ctx, _, _, _, _, _)).Times(3);
    // Act
    potr_internal_optional_monotonic_time next1 = thread_recv_health_check_slow_peers(&ctx, monotonic_ms(1000));
    // [手順] - 時刻 1000 [ms] で初回判定する (次回 1050 [ms])。
    cplat_atomic_store_i32(&ctx.flow_blocking_peers, 2, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_optional_monotonic_time next2 = thread_recv_health_check_slow_peers(&ctx, monotonic_ms(1010));
    // [手順] - 妨げ記録増加後に時刻 1010 [ms] で呼ぶ。
    potr_internal_optional_monotonic_time_set(&ctx.flow_queue_full_at, monotonic_ms(1020));
    // [手順] - キュー満杯新規記録後に時刻 1020 [ms] で呼ぶ。
    cplat_atomic_store_i32(&ctx.flow_queue_full_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_optional_monotonic_time next3 = thread_recv_health_check_slow_peers(&ctx, monotonic_ms(1020));
    // Assert
    EXPECT_TRUE(same_time(monotonic_ms(1050), next1)); // [確認_正常系] - 初回の次回予定時刻が 1050 [ms] であること。
    EXPECT_TRUE(same_time(monotonic_ms(1060), next2)); // [確認_正常系] - 妨げの増加で即座に判定すること。
    EXPECT_TRUE(same_time(monotonic_ms(1070), next3)); // [確認_正常系] - キュー満杯記録で即座に判定すること。
}

// 遅いピアの切断で解放前にセッションが拒否表へ記録され、WARNING に受け入れない期間が出ることの確認
TEST(threadRecvHealthTest, slow_peers_records_disconnected_session_before_free)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    cplat_local_lock *lock = reinterpret_cast<cplat_local_lock *>(0x100);
    ctx.service.service_id = 1;
    ctx.is_multi_peer = 1;
    ctx.peers_mutex = lock;
    ctx.flow_control_config.grace = cplat_timespan{0, 200000000};
    cplat_atomic_store_i32(&ctx.flow_blocking_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    peer.peer_id = 42U;
    peer.active = 1;
    peer.peer_session_id = 777U;
    peer.peer_session_ts = {100, 200};
    peer.peer_session_known = 1;
    // [状態] - セッション (777, 100.200) を持つ遅いピア 42 と、猶予時間 200 [ms] の N:1 サーバーを用意する。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 42U))
        .WillByDefault(Return(
            &peer)); // [状態] - &ctx、42U を指定した potr_internal_peer_find_by_id() から &peer を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_collect_slow_peers_locked(&ctx, _, _, _, _, _))
        .WillByDefault(
            [](potr_context *, cplat_monotonic_time, potr_peer_id *out_peers, cplat_timespan *out_accum, size_t,
               potr_internal_optional_monotonic_time *next_check) -> size_t
            {
                out_peers[0] = 42U;
                out_accum[0] = cplat_timespan{0, 200000000};
                potr_internal_optional_monotonic_time_set(next_check, monotonic_ms(1250));
                return 1U;
            }); // [状態] - &ctx を指定した potr_internal_flow_control_collect_slow_peers_locked() から、遅い受信者として 42 と累積 0.2 秒を出力し、次の確認時刻に 1250 ミリ秒を設定して 1 を返すように既定動作を設定する。
    // Pre-Assert
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("reject=2.000000000s")))
        .Times(1); // [Pre-Assert確認_正常系] - 切断の WARNING に受け入れない期間 (reject=2.000000000s) が含まれること。
    {
        InSequence seq;
        // [Pre-Assert確認_正常系] - peers_mutex を取得すること。
        // [Pre-Assert手順] - cplat_local_lock_lock() から CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_local_lock_lock(lock, _)).Times(1).WillOnce(Return(CPLAT_OK));
        // [Pre-Assert確認_正常系] - 切断通知を呼ぶこと。
        EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peer)).Times(1);
        EXPECT_CALL(mock_porter,
                    potr_internal_flow_control_slow_peer_record_locked(&ctx, 777U, &peer.peer_session_ts, _))
            .Times(1); // [Pre-Assert確認_正常系] - ピアを解放する前に、セッションと切断時刻を拒否表へ記録すること。
        // [Pre-Assert確認_正常系] - 記録の後にピアを解放すること。
        EXPECT_CALL(mock_porter, potr_internal_peer_free(&ctx, &peer)).Times(1);
        // [Pre-Assert確認_正常系] - peers_mutex を解放すること。
        // [Pre-Assert手順] - cplat_local_lock_unlock() から戻る。
        EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(lock)).Times(1).WillOnce(Return());
    }
    // Act
    // [手順] - 時刻 1200 [ms] で遅いピアの切断確認を呼ぶ。
    potr_internal_optional_monotonic_time next = thread_recv_health_check_slow_peers(&ctx, monotonic_ms(1200));
    // Assert
    EXPECT_TRUE(same_time(monotonic_ms(1250), next)); // [確認_正常系] - 次回確認時刻 1250 [ms] が返ること。
}

// ヘルス チェックのタイムアウトで切断したピアは、遅いピアの拒否表へ記録しないことの確認
TEST(threadRecvHealthTest, health_timeout_does_not_record_slow_peer_reject)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peers[1] = {};
    cplat_local_lock *lock = reinterpret_cast<cplat_local_lock *>(0x100);
    ctx.service.service_id = 1;
    ctx.is_multi_peer = 1;
    ctx.peers = peers;
    ctx.max_peers = 1;
    ctx.peers_mutex = lock;
    set_health_timeout(ctx, 500);
    peers[0].peer_id = 99U;
    peers[0].active = 1;
    peers[0].peer_session_id = 888U;
    peers[0].peer_session_ts = {50, 0};
    peers[0].peer_session_known = 1;
    potr_internal_optional_monotonic_time_set(&peers[0].last_recv_at, {10, 0});
    cplat_atomic_store_i32(&peers[0].health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - タイムアウト期限を超過した N:1 ピア 99 を用意する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *ts)
            {
                ts->tv_sec = 20;
                ts->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 20 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(
            [](const cplat_monotonic_time *, const cplat_monotonic_time *, cplat_timespan *diff)
            {
                *diff = cplat_timespan{1, 0};
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_difference() から、出力引数に 1 秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(lock, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - lock を指定した cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(lock))
        .WillByDefault(
            Return()); // [状態] - lock を指定した cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - タイムアウトで切断通知を呼ぶこと。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peers[0])).Times(1);
    // [Pre-Assert確認_正常系] - タイムアウトでピアを解放すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(&ctx, &peers[0])).Times(1);
    // [Pre-Assert確認_正常系] - ヘルス チェックのタイムアウトでは拒否表へ記録しないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_slow_peer_record_locked(_, _, _, _)).Times(0);
    // Act
    thread_recv_health_check_peers(&ctx); // [手順] - N:1 のヘルス チェック タイムアウト確認を呼ぶ。
    // Assert
    EXPECT_EQ(0U, ctx.flow_slow_rejected_count); // [確認_正常系] - 拒否記録の件数が 0 のままであること。
}

// UNICAST_BIDIR の SENDER は src_addr が空かつ src_port が 0 でも経路タイムアウト後に固定宛先を保持することの確認
TEST(threadRecvHealthTest, service_sender_keeps_fixed_dest_addr_on_timeout)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    close_sockets(ctx); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    // [状態] - src_addr が空で src_port が 0 の UNICAST_BIDIR SENDER で、固定宛先を設定した状態を用意する。
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.src_addr[0][0] = '\0';
    ctx.service.src_port = 0;
    ctx.service.dst_port = 31000;
    ctx.n_path = 1;
    set_health_timeout(ctx, 100);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{10, 0});
    ctx.peer_port[0] = 31000;
    ctx.dest_addr[0].address = 0x0100007fU;
    ctx.dest_addr[0].port = 31000;
    ctx.peer_session_known = 1;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 100000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 100000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。

    // Pre-Assert
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(&slot))
        .Times(1); // [Pre-Assert確認_正常系] - 経路タイムアウト後にパス状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx))
        .Times(1); // [Pre-Assert確認_正常系] - サービス全体の切断処理を実行すること。
    EXPECT_CALL(mock_porter, potr_internal_window_init(&ctx.recv_window, 0, _, _))
        .Times(1); // [Pre-Assert確認_正常系] - 切断後に受信ウィンドウを初期化すること。

    // Act
    thread_recv_health_check_service(&slot); // [手順] - 1:1 の受信期限を確認する。

    // Assert
    EXPECT_EQ(0, ctx.peer_port[0]);                   // [確認_正常系] - 受信時の送信元ポート記録をクリアすること。
    EXPECT_EQ(0x0100007fU, ctx.dest_addr[0].address); // [確認_正常系] - SENDER の固定宛先アドレスを保持すること。
    EXPECT_EQ(31000, ctx.dest_addr[0].port);          // [確認_正常系] - SENDER の固定宛先ポートを保持すること。
    EXPECT_EQ(0, ctx.peer_session_known);             // [確認_正常系] - セッション既知フラグを初期化すること。
    // [確認_正常系] - 最終受信時刻をクリアすること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&ctx.last_recv_at));
}

// 固定の src_addr と src_port を持つ UNICAST_BIDIR RECEIVER は経路タイムアウト後に宛先を保持することの確認
TEST(threadRecvHealthTest, service_receiver_fixed_addr_and_port_preserved_on_timeout)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    close_sockets(ctx); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    // [状態] - src_addr と src_port の両方が設定で固定の UNICAST_BIDIR RECEIVER を用意する。
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    std::memcpy(ctx.service.src_addr[0], "127.0.0.1", sizeof("127.0.0.1"));
    ctx.service.src_port = 40000;
    ctx.n_path = 1;
    set_health_timeout(ctx, 100);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{10, 0});
    ctx.peer_port[0] = 40000;
    ctx.dest_addr[0].address = 0x0100007fU;
    ctx.dest_addr[0].port = 40000;
    ctx.peer_session_known = 1;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 100000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 100000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。

    // Pre-Assert
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(&slot))
        .Times(1); // [Pre-Assert確認_正常系] - 経路タイムアウト後にパス状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx))
        .Times(1); // [Pre-Assert確認_正常系] - サービス全体の切断処理を実行すること。

    // Act
    thread_recv_health_check_service(&slot); // [手順] - 1:1 の受信期限を確認する。

    // Assert
    EXPECT_EQ(0x0100007fU, ctx.dest_addr[0].address); // [確認_正常系] - 固定の送信元アドレスを保持すること。
    EXPECT_EQ(40000, ctx.dest_addr[0].port);          // [確認_正常系] - 固定の送信元ポートを保持すること。
}

// 固定の src_addr と動的 src_port(0) を持つ UNICAST_BIDIR RECEIVER はポートだけを消すことの確認
TEST(threadRecvHealthTest, service_receiver_fixed_addr_learned_port_clears_only_port)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    close_sockets(ctx); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    // [状態] - src_addr が固定で src_port が 0 の UNICAST_BIDIR RECEIVER を用意する。
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    std::memcpy(ctx.service.src_addr[0], "127.0.0.1", sizeof("127.0.0.1"));
    ctx.service.src_port = 0;
    ctx.n_path = 1;
    set_health_timeout(ctx, 100);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{10, 0});
    ctx.peer_port[0] = 40001;
    ctx.dest_addr[0].address = 0x0100007fU;
    ctx.dest_addr[0].port = 40001;
    ctx.peer_session_known = 1;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 100000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 100000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。

    // Pre-Assert
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(&slot))
        .Times(1); // [Pre-Assert確認_正常系] - 経路タイムアウト後にパス状態を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx))
        .Times(1); // [Pre-Assert確認_正常系] - サービス全体の切断処理を実行すること。

    // Act
    thread_recv_health_check_service(&slot); // [手順] - 1:1 の受信期限を確認する。

    // Assert
    EXPECT_EQ(0x0100007fU, ctx.dest_addr[0].address); // [確認_正常系] - 固定の送信元アドレスを保持すること。
    EXPECT_EQ(0, ctx.dest_addr[0].port);              // [確認_正常系] - 動的学習した宛先ポートを解除すること。
}

// 経路同期で health_alive が 0 へ遷移した直後もサービス全体の切断処理が 1 回だけ実行されることの確認
TEST(threadRecvHealthTest, service_full_disconnect_runs_once_when_sync_drops_health_alive)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    close_sockets(ctx); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    // [状態] - 経路状態の同期で health_alive が 1 から 0 へ落ちる 1 経路のサービスを用意する。
    ctx.service.service_id = 5;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.n_path = 1;
    set_health_timeout(ctx, 100);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{10, 0});
    ctx.peer_port[0] = 31000;
    ctx.dest_addr[0].address = 0x0100007fU;
    ctx.dest_addr[0].port = 31000;
    ctx.pending_fin = 1;
    ctx.fin_target_seq = 9;
    ctx.peer_session_known = 1;
    ctx.recv_gap.pending = 1;
    ctx.remote_path_ping_state[0] = POTR_PING_STATE_NORMAL;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 0;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<2>(cplat_timespan{0, 100000000}),
            Return(
                CPLAT_OK))); // [状態] - cplat_monotonic_time_difference() から、3 番目の引数に cplat_timespan{0, 100000000} を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_all_path_ping_states(_, _, _))
        .WillByDefault(
            Return(1)); // [状態] - thread_recv_set_all_path_ping_states() から 1 を返すように既定動作を設定する。

    // Pre-Assert
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("DISCONNECTED (timeout")))
        .Times(1); // [Pre-Assert確認_正常系] - タイムアウト切断の WARNING が 1 回だけ記録されること。
    {
        InSequence sequence;
        // [Pre-Assert確認_正常系] - 経路同期が 1 回だけ呼ばれること。
        // [Pre-Assert手順] - 経路同期の副作用として health_alive を 0 へ更新する。
        EXPECT_CALL(mock_porter, thread_recv_sync_path_state(&slot))
            .Times(1)
            .WillOnce([&](thread_recv_slot *)
                      { cplat_atomic_store_i32(&ctx.health_alive, 0, CPLAT_MEMORY_ORDER_RELEASE); });
        EXPECT_CALL(mock_porter,
                    thread_recv_set_all_path_ping_states(ctx.path_ping_state, POTR_MAX_PATH, POTR_PING_STATE_UNDEFINED))
            .Times(1); // [Pre-Assert確認_正常系] - 全経路の PING 受信状態を不定へ 1 回戻すこと。
        // [Pre-Assert確認_正常系] - サービス全体の切断処理が 1 回だけ呼ばれること。
        EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx)).Times(1);
        // [Pre-Assert確認_正常系] - 受信ウィンドウの初期化が 1 回だけ呼ばれること。
        EXPECT_CALL(mock_porter, potr_internal_window_init(&ctx.recv_window, 0, _, _)).Times(1);
        // [Pre-Assert確認_正常系] - 割り込み PING の起床が 1 回だけ呼ばれること。
        EXPECT_CALL(mock_porter, thread_recv_wake_udp_interrupt_ping(&ctx, 1)).Times(1);
    }

    // Act
    thread_recv_health_check_service(&slot); // [手順] - 1 回目の受信期限確認で全経路タイムアウトを処理する。
    thread_recv_health_check_service(
        &slot); // [手順] - 切断後に 2 回目の受信期限確認を呼び、重複実行されないことを確かめる。

    // Assert
    // [確認_正常系] - health_alive が 0 であること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_ACQUIRE));
    EXPECT_EQ(0, ctx.pending_fin);        // [確認_正常系] - pending_fin が 0 へ初期化されること。
    EXPECT_EQ(0U, ctx.fin_target_seq);    // [確認_正常系] - fin_target_seq が 0 へ初期化されること。
    EXPECT_EQ(0, ctx.peer_session_known); // [確認_正常系] - peer_session_known が 0 へ初期化されること。
    EXPECT_EQ(0, ctx.recv_gap.pending);   // [確認_正常系] - recv_gap.pending が 0 へ初期化されること。
    // [確認_正常系] - last_recv_at がクリアされること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&ctx.last_recv_at));
    EXPECT_EQ(0U, ctx.remote_path_ping_state[0]); // [確認_正常系] - remote_path_ping_state が消去されること。
}

// 複数経路の構成で片方だけがタイムアウトした場合にサービス全体の切断へ進まず正常経路を保持することの確認
TEST(threadRecvHealthTest, service_partial_path_timeout_preserves_healthy_path_and_session)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    close_sockets(ctx); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    // [状態] - 2 経路のうち経路 0 だけがタイムアウト期限に達し、経路 1 とサービス全体の最終受信時刻は新しい状態を用意する。
    ctx.n_path = 2;
    set_health_timeout(ctx, 100);
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[0], cplat_monotonic_time{10, 0});
    potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[1], cplat_monotonic_time{11, 0});
    potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{11, 0});
    ctx.peer_port[0] = 31000;
    ctx.peer_port[1] = 31001;
    ctx.dest_addr[0].address = 0x0100007fU;
    ctx.dest_addr[0].port = 31000;
    ctx.dest_addr[1].address = 0x0200007fU;
    ctx.dest_addr[1].port = 31001;
    ctx.pending_fin = 1;
    ctx.peer_session_known = 1;
    ctx.remote_path_ping_state[0] = POTR_PING_STATE_NORMAL;
    ctx.remote_path_ping_state[1] = POTR_PING_STATE_NORMAL;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 11;
                out->tv_nsec = 10000000;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 11 秒 10000000 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_difference(_, _, _))
        .WillByDefault(
            [](const cplat_monotonic_time *, const cplat_monotonic_time *past, cplat_timespan *out)
            {
                if (past->tv_sec == 10)
                {
                    *out = cplat_timespan{0, 100000000};
                }
                else
                {
                    *out = cplat_timespan{0, 10000000};
                }
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_difference() から、過去の時刻が 10 秒なら 100 ミリ秒、それ以外なら 10 ミリ秒を出力引数に設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_set_path_ping_state() から 1 を返すように既定動作を設定する。

    // Pre-Assert
    EXPECT_CALL(mock_porter, thread_recv_set_path_ping_state(&ctx.path_ping_state[0], POTR_PING_STATE_ABNORMAL))
        .Times(1); // [Pre-Assert確認_正常系] - 経路 0 だけを ABNORMAL にすること。
    EXPECT_CALL(mock_porter, thread_recv_set_path_ping_state(&ctx.path_ping_state[1], _))
        .Times(0); // [Pre-Assert確認_正常系] - 正常な経路 1 の状態を変更しないこと。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(&slot))
        .Times(1); // [Pre-Assert確認_正常系] - 経路 0 の変化を同期すること。
    EXPECT_CALL(mock_porter, thread_recv_set_all_path_ping_states(_, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - 全経路の PING 受信状態を不定へ戻さないこと。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - サービス全体の切断処理へ進まないこと。
    EXPECT_CALL(mock_porter, potr_internal_window_init(_, _, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - 受信ウィンドウを初期化しないこと。
    EXPECT_CALL(mock_porter, thread_recv_wake_udp_interrupt_ping(&ctx, 1))
        .Times(1); // [Pre-Assert確認_正常系] - 経路 0 の状態変化に伴う割り込み PING 起床を行うこと。

    // Act
    thread_recv_health_check_service(&slot); // [手順] - 1:1 の受信期限を確認する。

    // Assert
    EXPECT_EQ(0, ctx.peer_port[0]); // [確認_正常系] - タイムアウトした経路 0 の送信元ポートをクリアすること。
    // [確認_正常系] - タイムアウトした経路 0 の最終受信時刻をクリアすること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&ctx.path_last_recv_at[0]));
    EXPECT_EQ(31001, ctx.peer_port[1]);                   // [確認_正常系] - 正常な経路 1 の送信元ポートを保持すること。
    EXPECT_EQ(11, ctx.path_last_recv_at[1].value.tv_sec); // [確認_正常系] - 正常な経路 1 の最終受信時刻を保持すること。
    EXPECT_EQ(11, ctx.last_recv_at.value.tv_sec);         // [確認_正常系] - サービス全体の最終受信時刻を保持すること。
    EXPECT_EQ(1, ctx.peer_session_known);                 // [確認_正常系] - セッション既知状態を保持すること。
    EXPECT_EQ(1, ctx.pending_fin);                        // [確認_正常系] - FIN 保留状態を保持すること。
    // [確認_正常系] - 正常な経路 1 の相手受信状態を保持すること。
    EXPECT_EQ(POTR_PING_STATE_NORMAL, ctx.remote_path_ping_state[1]);
}
