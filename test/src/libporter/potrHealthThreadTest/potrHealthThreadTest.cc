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
#include <atomic>
#include <chrono>
#include <future>
#include <cstring>
#include <vector>

using namespace testing;

static cplat_timespan timespan_ms(int64_t milliseconds)
{
    return cplat_timespan{milliseconds / 1000, (milliseconds % 1000) * 1000000};
}

static bool same_time(cplat_monotonic_time left, cplat_monotonic_time right)
{
    return left.tv_sec == right.tv_sec && left.tv_nsec == right.tv_nsec;
}

static cplat_monotonic_time monotonic_ms(uint64_t milliseconds)
{
    return cplat_monotonic_time{static_cast<int64_t>(milliseconds / 1000U),
                                static_cast<int64_t>(milliseconds % 1000U) * 1000000};
}

static void set_health_interval(potr_context &ctx, int64_t milliseconds)
{
    ctx.health_interval.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_interval.value = timespan_ms(milliseconds);
}

TEST(potrHealthThreadTest, send_timestamp_helpers_keep_each_point_and_validity_together)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_context ctx = {};
    cplat_local_lock *lock = reinterpret_cast<cplat_local_lock *>(0x100);
    ctx.health_mutex[0] = lock;
    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が lock を指定して 3 回呼び出されること。
    // [Pre-Assert手順] - cplat_local_lock_lock() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(lock, _)).Times(3).WillRepeatedly(Return(CPLAT_OK));
    // [Pre-Assert確認_正常系] - cplat_local_lock_unlock() が lock を指定して 3 回呼び出されること。
    // [Pre-Assert手順] - cplat_local_lock_unlock() から戻る。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(lock)).Times(3).WillRepeatedly(Return());

    // Act
    potr_internal_health_send_ping_record(&ctx, 1, monotonic_ms(1234U));
    potr_internal_health_send_data_record(&ctx, 1, monotonic_ms(2345U));
    potr_internal_health_send_state state = potr_internal_health_send_state_load(&ctx, 1);

    // Assert
    // [確認_正常系] - monotonic_ms(1234U) と state.last_ping_send_at を比べた same_time() の戻り値が true であること。
    EXPECT_TRUE(same_time(monotonic_ms(1234U), state.last_ping_send_at));
    // [確認_正常系] - monotonic_ms(2345U) と state.last_valid_data_send_at を比べた same_time() の戻り値が true であること。
    EXPECT_TRUE(same_time(monotonic_ms(2345U), state.last_valid_data_send_at));
    EXPECT_EQ(1, state.has_last_ping_send);       // [確認_正常系] - state.has_last_ping_send が 1 であること。
    EXPECT_EQ(1, state.has_last_valid_data_send); // [確認_正常系] - state.has_last_valid_data_send が 1 であること。
}

TEST(potrHealthThreadTest, send_timestamp_helpers_leave_state_unchanged_when_lock_fails)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_context ctx = {};
    cplat_local_lock *lock = reinterpret_cast<cplat_local_lock *>(0x100);
    ctx.health_mutex[0] = lock;
    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_local_lock_lock() が lock を指定して 3 回呼び出されること。
    // [Pre-Assert手順] - cplat_local_lock_lock() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(lock, _)).Times(3).WillRepeatedly(Return(CPLAT_ERR_UNKNOWN));
    // [Pre-Assert確認_異常系] - lock を指定した cplat_local_lock_unlock() の呼び出しがないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(lock)).Times(0);

    // Act
    potr_internal_health_send_ping_record(&ctx, 1, monotonic_ms(1234U));
    potr_internal_health_send_data_record(&ctx, 1, monotonic_ms(2345U));
    potr_internal_health_send_state state = potr_internal_health_send_state_load(&ctx, 1);

    // Assert
    // [確認_異常系] - cplat_monotonic_time{} と state.last_ping_send_at を比べた same_time() の戻り値が true であること。(ロック失敗で ping の送信時刻を記録しないことの確認)
    EXPECT_TRUE(same_time(cplat_monotonic_time{}, state.last_ping_send_at));
    // [確認_異常系] - cplat_monotonic_time{} と state.last_valid_data_send_at を比べた same_time() の戻り値が true であること。(ロック失敗で DATA の送信時刻を記録しないことの確認)
    EXPECT_TRUE(same_time(cplat_monotonic_time{}, state.last_valid_data_send_at));
    EXPECT_EQ(0, state.has_last_ping_send);       // [確認_異常系] - state.has_last_ping_send が 0 であること。
    EXPECT_EQ(0, state.has_last_valid_data_send); // [確認_異常系] - state.has_last_valid_data_send が 0 であること。
}

// UDP health の thread 生成失敗で稼働状態を戻し、サービスの所有する同期資源を残すことの確認
TEST(potrHealthThreadTest, udp_thread_failure_keeps_service_sync)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    set_health_interval(ctx, 10);
    delegate_real_cplat_local_lock_create(&ctx.health_mutex[0]); // [状態] - サービスが生成済みのロックを設定する。
    delegate_real_cplat_condvar_create(&ctx.health_wakeup[0]);   // [状態] - サービスが生成済みの条件変数を設定する。
    auto *lock = ctx.health_mutex[0];
    auto *wakeup = ctx.health_wakeup[0];
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(Return(CPLAT_ERR_UNKNOWN)); // [状態] - 指定の生成処理を失敗させる。
    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_local_lock_dispose() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_dispose(_)).Times(0);
    // [Pre-Assert確認_異常系] - cplat_condvar_dispose() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_condvar_dispose(_)).Times(0);
    // Act
    int actual_ret = potr_internal_health_thread_start(&ctx); // [手順] - UDP health を開始する。
    // Assert
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual_ret);  // [確認_異常系] - 生成失敗を UNKNOWN に変換すること。
    EXPECT_EQ(lock, ctx.health_mutex[0]);     // [確認_異常系] - ctx.health_mutex[0] が lock と一致すること。
    EXPECT_EQ(wakeup, ctx.health_wakeup[0]);  // [確認_異常系] - ctx.health_wakeup[0] が wakeup と一致すること。
    EXPECT_EQ(nullptr, ctx.health_thread[0]); // [確認_異常系] - 未生成のスレッドを所有しないこと。
    // [確認_異常系] - 稼働状態を 0 に戻すこと。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.health_running[0], CPLAT_MEMORY_ORDER_RELAXED));
    // Cleanup
    delegate_real_cplat_condvar_dispose(ctx.health_wakeup[0]);
    delegate_real_cplat_local_lock_dispose(ctx.health_mutex[0]);
}

// UDP health の終了待ち後にハンドルを無効化し、二重 join を防ぐことの確認
TEST(potrHealthThreadTest, udp_stop_joins_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int token = 0;
    set_health_interval(ctx, 10);
    delegate_real_cplat_local_lock_create(&ctx.health_mutex[0]); // [状態] - サービスが生成済みのロックを設定する。
    delegate_real_cplat_condvar_create(&ctx.health_wakeup[0]);   // [状態] - サービスが生成済みの条件変数を設定する。

    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn, void *)
            {
                *out = reinterpret_cast<cplat_thread *>(&token);
                return CPLAT_OK;
            }); // [状態] - スレッド関数を実行せず生成済みハンドルを返す。
    (void)potr_internal_health_thread_start(&ctx);
    cplat_atomic_store_i32(&ctx.health_running[0], 0, CPLAT_MEMORY_ORDER_RELAXED);
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 稼働終了後のハンドルを 1 回だけ join すること。
    // [Pre-Assert手順] - join 成功を返す。
    EXPECT_CALL(mock_cplat, cplat_thread_join(ctx.health_thread[0], _)).WillOnce(Return(CPLAT_OK));
    // Act
    potr_internal_health_thread_stop(&ctx); // [手順] - 稼働終了した health の終了を待つ。
    potr_internal_health_thread_stop(&ctx); // [手順] - 二度目の停止を呼ぶ。
    // Assert
    EXPECT_EQ(nullptr, ctx.health_thread[0]); // [確認_正常系] - join 後のハンドルを NULL にすること。
    // Cleanup
    delegate_real_cplat_condvar_dispose(ctx.health_wakeup[0]);
    delegate_real_cplat_local_lock_dispose(ctx.health_mutex[0]);
}

// TCP health の終了待ち後にハンドルを無効化し、二重 join を防ぐことの確認
TEST(potrHealthThreadTest, tcp_stop_joins_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int token = 0;
    set_health_interval(ctx, 10);
    delegate_real_cplat_local_lock_create(&ctx.health_mutex[1]);
    delegate_real_cplat_condvar_create(&ctx.health_wakeup[1]);
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn, void *)
            {
                *out = reinterpret_cast<cplat_thread *>(&token);
                return CPLAT_OK;
            }); // [状態] - スレッド関数を実行せず生成済みハンドルを返す。
    (void)potr_internal_tcp_health_thread_start(&ctx, 1);
    cplat_atomic_store_i32(&ctx.health_running[1], 0, CPLAT_MEMORY_ORDER_RELAXED);
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 稼働終了後のハンドルを 1 回だけ join すること。
    // [Pre-Assert手順] - join 成功を返す。
    EXPECT_CALL(mock_cplat, cplat_thread_join(ctx.health_thread[1], _)).WillOnce(Return(CPLAT_OK));
    // Act
    potr_internal_tcp_health_thread_stop(&ctx, 1); // [手順] - 稼働終了した health の終了を待つ。
    potr_internal_tcp_health_thread_stop(&ctx, 1); // [手順] - 二度目の停止を呼ぶ。
    // Assert
    EXPECT_EQ(nullptr, ctx.health_thread[1]); // [確認_正常系] - join 後のハンドルを NULL にすること。
    delegate_real_cplat_condvar_dispose(ctx.health_wakeup[1]);
    delegate_real_cplat_local_lock_dispose(ctx.health_mutex[1]);
}

// health 無効時に同期資源やスレッドを生成しないことの確認
TEST(potrHealthThreadTest, disabled_health_does_not_allocate)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 無効時にロックを生成しないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_create(_)).Times(0);
    // [Pre-Assert確認_正常系] - 無効時にスレッドを生成しないこと。
    EXPECT_CALL(mock_cplat, cplat_thread_create(_, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 未起動の停止で join しないこと。
    EXPECT_CALL(mock_cplat, cplat_thread_join(_, _)).Times(0);
    // Act
    int actual_ret = potr_internal_health_thread_start(&ctx); // [手順] - 監視無効の UDP health を開始する。
    potr_internal_health_thread_stop(&ctx);                   // [手順] - 未起動の health を停止する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);           // [確認_正常系] - 無効時の開始が成功すること。
    EXPECT_EQ(nullptr, ctx.health_thread[0]); // [確認_正常系] - 未起動の状態のままであること。
}

// 同じ TCP health の停止が重なっても、先行する終了待ちが完了するまで後続を待たせることの確認
TEST(potrHealthThreadTest, concurrent_tcp_stop_waits_for_single_join)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int token = 0;
    std::promise<void> join_entered;
    std::promise<void> release_join;
    std::shared_future<void> join_gate = release_join.get_future().share();
    std::promise<void> stop_waiting;
    std::atomic<bool> wait_recorded(false);
    auto join_entered_future = join_entered.get_future();
    auto stop_waiting_future = stop_waiting.get_future();
    delegate_real_cplat_local_lock_create(&ctx.health_mutex[0]);
    delegate_real_cplat_condvar_create(&ctx.health_wakeup[0]);
    ctx.health_thread[0] = reinterpret_cast<cplat_thread *>(&token);
    // [状態] - cplat_thread_join() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_join(_, _)).WillByDefault(Return(CPLAT_OK));
    ON_CALL(mock_cplat, cplat_condvar_wait(ctx.health_wakeup[0], ctx.health_mutex[0], _))
        .WillByDefault(
            [&](cplat_condvar *cv, cplat_local_lock *mutex, cplat_timespan timeout)
            {
                if (!wait_recorded.exchange(true))
                {
                    stop_waiting.set_value();
                }
                return delegate_real_cplat_condvar_wait(cv, mutex, timeout);
            }); // [状態] - 後続の停止要求が条件変数で待機する位置を記録し、実際の待機へ委譲する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 並行する停止要求からの join が合計 1 回であること。
    // [Pre-Assert手順] - join の復帰をテスト本体が許可するまで待たせる。
    EXPECT_CALL(mock_cplat, cplat_thread_join(ctx.health_thread[0], _))
        .WillOnce(
            [&](cplat_thread *, cplat_timespan)
            {
                join_entered.set_value();
                join_gate.wait();
                return CPLAT_OK;
            });

    // Act
    auto first = std::async(std::launch::async, [&] { potr_internal_tcp_health_thread_stop(&ctx, 0); });
    // [手順] - 先行する停止要求を開始する。
    auto entered = join_entered_future.wait_for(std::chrono::seconds(10));
    // [手順] - 先行要求が join に入るまで最大 2 秒待つ。
    auto second = std::async(std::launch::async, [&] { potr_internal_tcp_health_thread_stop(&ctx, 0); });
    // [手順] - 後続の停止要求を開始する。
    auto waiting = stop_waiting_future.wait_for(std::chrono::seconds(10));
    // [手順] - 後続要求が先行要求の完了待ちに入るまで最大 2 秒待つ。
    auto second_status = second.wait_for(std::chrono::seconds(0));
    // [手順] - join 完了前の後続要求の復帰状態を取得する。
    release_join.set_value();
    // [手順] - 先行する join を復帰させる。
    first.get();
    // [手順] - 両方の停止要求の復帰を待つ。
    second.get();

    // Assert
    EXPECT_EQ(std::future_status::ready, entered);         // [確認_正常系] - 先行要求が join に入ること。
    EXPECT_EQ(std::future_status::ready, waiting);         // [確認_正常系] - 後続要求が先行要求の完了を待つこと。
    EXPECT_EQ(std::future_status::timeout, second_status); // [確認_正常系] - 回収完了前に後続要求が復帰しないこと。
    EXPECT_EQ(nullptr, ctx.health_thread[0]);              // [確認_正常系] - 回収後のハンドルが NULL であること。

    // Cleanup
    delegate_real_cplat_condvar_dispose(ctx.health_wakeup[0]);
    delegate_real_cplat_local_lock_dispose(ctx.health_mutex[0]);
}

// close 開始後は TCP health を再起動しないことの確認
TEST(potrHealthThreadTest, tcp_start_rejects_closing_context)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    set_health_interval(ctx, 10);
    cplat_atomic_store_i32(&ctx.close_requested, 1, CPLAT_MEMORY_ORDER_RELEASE);
    delegate_real_cplat_local_lock_create(&ctx.health_mutex[0]);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 終了処理中にスレッドを生成しないこと。
    EXPECT_CALL(mock_cplat, cplat_thread_create(_, _, _)).Times(0);

    // Act
    int ret = potr_internal_tcp_health_thread_start(&ctx, 0); // [手順] - 終了処理中に起動を要求する。

    // Assert
    EXPECT_EQ(POTR_ERR_CANCELED, ret);        // [確認_正常系] - 起動の中止を返すこと。
    EXPECT_EQ(nullptr, ctx.health_thread[0]); // [確認_正常系] - ハンドルを生成しないこと。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.health_mutex[0]);
}

// TCP の定周期の PING の送信に失敗した場合に、WARNING を出してスレッドを続けることの確認
TEST(potrHealthThreadTest, tcp_ping_send_failure_traces_warning)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_TCP;
    ctx.service.service_id = 11;
    set_health_interval(ctx, 10);
    ctx.tcp_conn_fd[0] = static_cast<cplat_socket>(7);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、スレッド本体を捕捉して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_wait(_, _, _))
        .WillByDefault(Return(
            CPLAT_ERR_TIMEOUT)); // [状態] - cplat_condvar_wait() から CPLAT_ERR_TIMEOUT を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_result_from_error(_))
        .WillByDefault(Return(
            POTR_ERR_IO)); // [状態] - potr_internal_result_from_error() から POTR_ERR_IO を返すように既定動作を設定する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_tcp_send_all_locked() が 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_tcp_send_all_locked() から、ctx.health_running[0] を 0 にして POTR_ERR_IO を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, nullptr, _))
        .WillOnce(
            [&](potr_context *, int, const void *, size_t, size_t *, cplat_error *)
            {
                cplat_atomic_store_i32(&ctx.health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return POTR_ERR_IO;
            });
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("PING send failed (result=")))
        .Times(
            1); // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が CPLAT_TRACE_LEVEL_WARNING、nullptr、"PING send failed (result=" を含む文字列を指定して 1 回呼び出されること。

    // Act
    int actual_ret =
        potr_internal_tcp_health_thread_start(&ctx, 0); // [手順] - potr_internal_tcp_health_thread_start() を呼び出す。
    ASSERT_NE(nullptr, entry);                          // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                   // [手順] - スレッド本体を同期で実行する。

    // Assert
    // [確認_正常系] - potr_internal_tcp_health_thread_start() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
}

// 終了の処理中 (POTR_ERR_CANCELED) の PING の送信では WARNING を出さないことの確認
TEST(potrHealthThreadTest, tcp_ping_canceled_does_not_trace_warning)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_TCP;
    ctx.service.service_id = 11;
    set_health_interval(ctx, 10);
    ctx.tcp_conn_fd[0] = static_cast<cplat_socket>(7);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int waits = 0;
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、スレッド本体を捕捉して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() が何もしないように既定動作を設定する。
    // [状態] - cplat_condvar_wait() から CPLAT_ERR_TIMEOUT を返し、2 回目の待機で ctx.health_running[0] を 0 にするように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_wait(_, _, _))
        .WillByDefault(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                if (++waits == 2)
                {
                    cplat_atomic_store_i32(&ctx.health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                }
                return CPLAT_ERR_TIMEOUT;
            });

    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(_, _, _, _, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_tcp_send_all_locked() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, _, _))
        .Times(
            0); // [Pre-Assert確認_正常系] - CPLAT_TRACE_LEVEL_WARNING を指定した cplat_tracer_writef_at() の呼び出しがないこと。

    // Act
    int actual_ret =
        potr_internal_tcp_health_thread_start(&ctx, 0); // [手順] - potr_internal_tcp_health_thread_start() を呼び出す。
    ASSERT_NE(nullptr, entry);                          // [状態確認] - スレッド本体を捕捉できたこと。
    cplat_atomic_store_i32(&ctx.close_requested, 1, CPLAT_MEMORY_ORDER_RELEASE); // [手順] - 終了の処理中の状態にする。
    entry(entry_arg); // [手順] - スレッド本体を同期で実行する。

    // Assert
    // [確認_正常系] - potr_internal_tcp_health_thread_start() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
    EXPECT_EQ(2, waits); // [確認_正常系] - 2 回待機したこと。(PING の送信を 1 回試みた後に終えたことの確認)
}

// TCP の経路で待機に失敗した場合に、ERROR を出してスレッドを続けることの確認
TEST(potrHealthThreadTest, tcp_wait_failure_traces_error)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_TCP;
    ctx.service.service_id = 11;
    set_health_interval(ctx, 10);
    ctx.tcp_conn_fd[0] = static_cast<cplat_socket>(7);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、スレッド本体を捕捉して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() が何もしないように既定動作を設定する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_condvar_wait() が 10 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - ctx.health_running[0] を 0 にし、cplat_condvar_wait() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(_, _,
                                               Truly([](cplat_timespan timeout)
                                                     { return timeout.tv_sec == 0 && timeout.tv_nsec == 10000000; })))
        .WillOnce(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                cplat_atomic_store_i32(&ctx.health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_UNKNOWN;
            });
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, nullptr, HasSubstr("wait failed (result=")))
        .Times(
            1); // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が CPLAT_TRACE_LEVEL_ERROR、nullptr、"wait failed (result=" を含む文字列を指定して 1 回呼び出されること。

    // Act
    int actual_ret =
        potr_internal_tcp_health_thread_start(&ctx, 0); // [手順] - potr_internal_tcp_health_thread_start() を呼び出す。
    ASSERT_NE(nullptr, entry);                          // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                   // [手順] - スレッド本体を同期で実行する。

    // Assert
    // [確認_正常系] - potr_internal_tcp_health_thread_start() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
}

// 片方向 UDP の PING の期限の待機に失敗した場合に、ERROR を出してスレッドを続けることの確認
TEST(potrHealthThreadTest, oneway_udp_wait_failure_traces_error)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.service.service_id = 11;
    ctx.role = POTR_ROLE_SENDER;
    ctx.n_path = 1;
    set_health_interval(ctx, 1000);
    delegate_real_cplat_local_lock_create(&ctx.health_mutex[0]); // [状態] - サービスが生成済みのロックを設定する。
    delegate_real_cplat_condvar_create(&ctx.health_wakeup[0]);   // [状態] - サービスが生成済みの条件変数を設定する。
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、スレッド本体を捕捉して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() が何もしないように既定動作を設定する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_condvar_wait() が 1 回呼び出されること。
    // [Pre-Assert手順] - ctx.health_running[0] を 0 にし、cplat_condvar_wait() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(_, _, _))
        .WillOnce(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                cplat_atomic_store_i32(&ctx.health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_UNKNOWN;
            });
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, nullptr, HasSubstr("wait failed (result=")))
        .Times(
            1); // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が CPLAT_TRACE_LEVEL_ERROR、nullptr、"wait failed (result=" を含む文字列を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .Times(
            0); // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が呼び出されないこと。(期限の前に PING を送らないことの確認)

    // Act
    int actual_ret =
        potr_internal_health_thread_start(&ctx); // [手順] - potr_internal_health_thread_start() を呼び出す。
    ASSERT_NE(nullptr, entry);                   // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                            // [手順] - スレッド本体を同期で実行する。

    // Assert
    // [確認_正常系] - potr_internal_health_thread_start() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);

    // Cleanup
    ON_CALL(mock_cplat, cplat_thread_join(_, _))
        .WillByDefault(Return(CPLAT_OK)); // [状態] - cplat_thread_join() が何もしないように既定動作を設定する。
    ctx.health_thread[0] = reinterpret_cast<cplat_thread *>(
        &entry); // [状態] - 生成済みのスレッドとして停止できるようにハンドルを設定する。
    potr_internal_health_thread_stop(&ctx);
    delegate_real_cplat_condvar_dispose(ctx.health_wakeup[0]);
    delegate_real_cplat_local_lock_dispose(ctx.health_mutex[0]);
}

// 1:1 双方向 UDP で、経路状態読み取り後から待機開始前に届いた起床要求を保持し、周期を待たず新しい状態を送ることの確認
// および、要求の消費後に届いた要求を送信完了時に消さず次の送信へ反映することの確認
TEST(potrHealthThreadTest, bidir_1to1_pending_wake_preserved_across_send_and_before_wait)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.service.service_id = 20;
    ctx.role = POTR_ROLE_SENDER;
    ctx.n_path = 1;
    set_health_interval(ctx, 60000);
    ctx.sock[0] = static_cast<cplat_socket>(10);
    ctx.dest_addr[0].address = 0x0100007FU;
    ctx.dest_addr[0].port = 5000U;
    cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_UNDEFINED, CPLAT_MEMORY_ORDER_RELEASE);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);
    delegate_real_cplat_local_lock_create(&ctx.health_mutex[0]);
    delegate_real_cplat_condvar_create(&ctx.health_wakeup[0]);

    std::promise<void> in_first_send;
    std::promise<void> release_first_send;
    std::promise<void> second_send_done;
    std::shared_future<void> first_send_gate = release_first_send.get_future().share();
    std::vector<uint8_t> sent_states;
    std::atomic<int> send_count(0);

    // [状態] - cplat_monotonic_time_now() から、出力引数に monotonic_ms(1000U) を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(DoAll(SetArgPointee<0>(monotonic_ms(1000U)), Return(CPLAT_OK)));
    // [状態] - potr_internal_udp_sendto() から、送信内容の状態を sent_states に記録し、1 回目は in_first_send を通知して待機し、2 回目は ctx.health_running[0] を 0 にして second_send_done を通知して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, _, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, const void *buf, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                potr_packet pkt = {};
                if (potr_internal_packet_parse(&pkt, static_cast<const uint8_t *>(buf), size) == POTR_OK &&
                    pkt.payload != nullptr && pkt.payload_size > 0U)
                {
                    sent_states.push_back(pkt.payload[0]);
                }
                int n = ++send_count;
                if (n == 1)
                {
                    /* 経路状態の読み取り後・次の待機開始前の障壁で停止する。 */
                    in_first_send.set_value();
                    first_send_gate.wait();
                }
                else if (n == 2)
                {
                    /* 2 回目の送信後に停止を指示する。 */
                    cplat_atomic_store_i32(&ctx.health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                    second_send_done.set_value();
                }
                return POTR_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 開始時即時送信と保持された起床要求により 60 秒の周期待機へ入らないこと。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(_, _, _)).Times(0);

    // Act
    // [確認_正常系] - potr_internal_health_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_health_thread_start(&ctx));
    // [状態確認] - in_first_send の完了を 5 秒以内に待てること。
    ASSERT_EQ(std::future_status::ready, in_first_send.get_future().wait_for(std::chrono::seconds(10)));
    /* 送信中 (消費後・次待機前) に状態を変更し、複数回の起床要求を集約発行する。 */
    cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_NORMAL, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_health_thread_wake(&ctx);
    potr_internal_health_thread_wake(&ctx);
    release_first_send.set_value();
    // [状態確認] - second_send_done の完了を 5 秒以内に待てること。
    ASSERT_EQ(std::future_status::ready, second_send_done.get_future().wait_for(std::chrono::seconds(10)));

    potr_internal_health_thread_stop(&ctx);
    /* 停止後に起床側が呼んでも、health_mutex[0] は破棄されていないため安全に復帰すること。 */
    potr_internal_health_thread_wake(&ctx);

    // Assert
    ASSERT_EQ(2U, sent_states.size());                    // [確認_正常系] - sent_states.size() が 2 であること。
    EXPECT_EQ(POTR_PING_STATE_UNDEFINED, sent_states[0]); // [確認_正常系] - 1 回目は初期状態で即時送信すること。
    EXPECT_EQ(POTR_PING_STATE_NORMAL, sent_states[1]);    // [確認_正常系] - 2 回目は周期を待たず新状態を送ること。

    // Cleanup
    delegate_real_cplat_condvar_dispose(ctx.health_wakeup[0]);
    delegate_real_cplat_local_lock_dispose(ctx.health_mutex[0]);
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

// N:1 双方向 UDP でも、経路状態読み取り後から待機開始前の起床要求を保持して即座に新しい状態を送ることの確認
TEST(potrHealthThreadTest, bidir_n1_pending_wake_preserved_across_send_and_before_wait)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    peer.active = 1;
    peer.peer_id = 1U;
    peer.dest_addr[0].address = 0x0100007FU;
    peer.dest_addr[0].port = 5001U;
    cplat_atomic_store_u8(&peer.path_ping_state[0], POTR_PING_STATE_UNDEFINED, CPLAT_MEMORY_ORDER_RELEASE);

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.service.service_id = 21;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.is_multi_peer = 1;
    ctx.n_path = 1;
    ctx.max_peers = 1;
    ctx.peers = &peer;
    set_health_interval(ctx, 60000);
    ctx.sock[0] = static_cast<cplat_socket>(10);
    delegate_real_cplat_local_lock_create(&ctx.peers_mutex);
    delegate_real_cplat_local_lock_create(&peer.send_window_mutex);
    delegate_real_cplat_local_lock_create(&ctx.health_mutex[0]);
    delegate_real_cplat_condvar_create(&ctx.health_wakeup[0]);

    std::promise<void> in_first_send;
    std::promise<void> release_first_send;
    std::promise<void> second_send_done;
    std::shared_future<void> first_send_gate = release_first_send.get_future().share();
    std::vector<uint8_t> sent_states;
    std::atomic<int> send_count(0);

    // [状態] - cplat_monotonic_time_now() から、出力引数に monotonic_ms(1000U) を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(DoAll(SetArgPointee<0>(monotonic_ms(1000U)), Return(CPLAT_OK)));
    // [状態] - potr_internal_udp_sendto() から、送信内容の状態を sent_states に記録し、1 回目は in_first_send を通知して待機し、2 回目は ctx.health_running[0] を 0 にして second_send_done を通知して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, _, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, const void *buf, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                potr_packet pkt = {};
                if (potr_internal_packet_parse(&pkt, static_cast<const uint8_t *>(buf), size) == POTR_OK &&
                    pkt.payload != nullptr && pkt.payload_size > 0U)
                {
                    sent_states.push_back(pkt.payload[0]);
                }
                int n = ++send_count;
                if (n == 1)
                {
                    in_first_send.set_value();
                    first_send_gate.wait();
                }
                else if (n == 2)
                {
                    cplat_atomic_store_i32(&ctx.health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                    second_send_done.set_value();
                }
                return POTR_OK;
            });

    // Act
    // [確認_正常系] - potr_internal_health_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_health_thread_start(&ctx));
    // [状態確認] - in_first_send の完了を 5 秒以内に待てること。
    ASSERT_EQ(std::future_status::ready, in_first_send.get_future().wait_for(std::chrono::seconds(10)));
    cplat_atomic_store_u8(&peer.path_ping_state[0], POTR_PING_STATE_ABNORMAL, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_health_thread_wake(&ctx);
    release_first_send.set_value();
    // [状態確認] - second_send_done の完了を 5 秒以内に待てること。
    ASSERT_EQ(std::future_status::ready, second_send_done.get_future().wait_for(std::chrono::seconds(10)));

    potr_internal_health_thread_stop(&ctx);

    // Assert
    ASSERT_EQ(2U, sent_states.size());                    // [確認_正常系] - sent_states.size() が 2 であること。
    EXPECT_EQ(POTR_PING_STATE_UNDEFINED, sent_states[0]); // [確認_正常系] - 1 回目は初期状態で即時送信すること。
    EXPECT_EQ(POTR_PING_STATE_ABNORMAL, sent_states[1]);  // [確認_正常系] - 2 回目は周期を待たず更新状態を送ること。

    // Cleanup
    delegate_real_cplat_condvar_dispose(ctx.health_wakeup[0]);
    delegate_real_cplat_local_lock_dispose(ctx.health_mutex[0]);
    delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
    delegate_real_cplat_local_lock_dispose(peer.send_window_mutex);
}

// UDP PING 送信失敗時に last_ping_send_at を更新しないこと、見せかけの起床で期限を延長しないことの確認
TEST(potrHealthThreadTest, udp_ping_failure_preserves_last_ping_send_at_and_spurious_wakeup_keeps_deadline)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.service.service_id = 22;
    ctx.role = POTR_ROLE_SENDER;
    ctx.n_path = 1;
    set_health_interval(ctx, 100);
    ctx.sock[0] = static_cast<cplat_socket>(10);
    ctx.health_send_state[0].last_ping_send_at = monotonic_ms(2000U);
    ctx.health_send_state[0].has_last_ping_send = 1;
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);
    delegate_real_cplat_local_lock_create(&ctx.health_mutex[0]);
    delegate_real_cplat_condvar_create(&ctx.health_wakeup[0]);

    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    uint64_t now_ms = 2000U;
    std::vector<int> wait_timeouts;

    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、スレッド本体を捕捉して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - cplat_monotonic_time_now() から、出力引数に now_ms の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = monotonic_ms(now_ms);
                return CPLAT_OK;
            });
    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_condvar_wait() が ctx.health_wakeup[0]、ctx.health_mutex[0] を指定して 2 回呼び出されること。
    // [Pre-Assert手順] - cplat_condvar_wait() から 1 回目は、タイムアウト値を wait_timeouts に記録し 40 ms 進めて CPLAT_OK を返し、2 回目は、タイムアウト値を wait_timeouts に記録し 60 ms 進めて CPLAT_ERR_TIMEOUT を返す。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(ctx.health_wakeup[0], ctx.health_mutex[0], _))
        .WillOnce(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan timeout)
            {
                int64_t timeout_ms = 0;
                (void)cplat_timespan_to_milliseconds(&timeout, &timeout_ms);
                /* 見せかけの起床: 40 ms 経過して CPLAT_OK で復帰 (pending == 0)。 */
                wait_timeouts.push_back((int)timeout_ms);
                now_ms += 40U;
                return CPLAT_OK;
            })
        .WillOnce(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan timeout)
            {
                int64_t timeout_ms = 0;
                (void)cplat_timespan_to_milliseconds(&timeout, &timeout_ms);
                /* 残り 60 ms で期限切れ。 */
                wait_timeouts.push_back((int)timeout_ms);
                now_ms += 60U;
                return CPLAT_ERR_TIMEOUT;
            });
    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が ctx のアドレス、0 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_udp_sendto() から、ctx.health_running[0] を 0 にして POTR_ERR_IO を返す。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, _, _, _, _))
        .WillOnce(
            [&](potr_context *, int, const void *, size_t, const cplat_ipv4_endpoint *, cplat_error *)
            {
                cplat_atomic_store_i32(&ctx.health_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return POTR_ERR_IO;
            });

    // Act
    // [確認_正常系] - potr_internal_health_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_health_thread_start(&ctx));
    ASSERT_NE(nullptr, entry); // [状態確認] - entry が nullptr 以外であること。
    entry(entry_arg);

    // Assert
    // [確認_正常系] - 見せかけの起床で期限を延長せず残り 60 ms で待つこと。
    EXPECT_EQ((std::vector<int>{100, 60}), wait_timeouts);
    // [確認_異常系] - monotonic_ms(2000U) と ctx.health_send_state[0].last_ping_send_at を比べた same_time() の戻り値が true であること。
    EXPECT_TRUE(same_time(monotonic_ms(2000U), ctx.health_send_state[0].last_ping_send_at));
    // [確認_異常系] - PING 送信失敗時に last_ping_send_at を更新しないこと。
    EXPECT_EQ(1, ctx.health_send_state[0].has_last_ping_send);

    // Cleanup
    delegate_real_cplat_condvar_dispose(ctx.health_wakeup[0]);
    delegate_real_cplat_local_lock_dispose(ctx.health_mutex[0]);
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}
