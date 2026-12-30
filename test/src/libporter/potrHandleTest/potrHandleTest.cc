#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <thread>
#include <chrono>
#include <atomic>
#include <future>

using namespace testing;

// 受付済み参照を保持し、close の受付停止後の操作と重複 close を決定的に検証する。
TEST(potrHandleTest, close_waits_for_reference_and_rejects_late_entries)
{
    // Arrange
    potr_context ctx = {};
    // [状態確認] - potr_internal_handle_prepare() が成功すること。
    ASSERT_EQ(POTR_OK, potr_internal_handle_prepare(&ctx));
    potr_context *handle = potr_internal_handle_public(&ctx);
    potr_context *active = nullptr;
    // [状態確認] - 先行 API の使用中参照を確保できること。
    ASSERT_EQ(POTR_OK, potr_internal_handle_acquire(handle, &active));
    std::atomic<int> close_ret(POTR_ERR_UNKNOWN);
    std::atomic<bool> finished(false);
    int late_ret = POTR_OK;
    potr_context *later = nullptr;
    // Pre-Assert
    // Act
    std::thread closer(
        [&]
        {
            potr_context *closing = nullptr;
            close_ret.store(potr_internal_handle_begin_close(handle, &closing));
            finished.store(true);
        }); // [手順] - 別スレッドから close の受付を停止し、参照返却を待つ。
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    do
    {
        late_ret = potr_internal_handle_acquire(handle, &later);
        if (late_ret == POTR_OK)
        {
            potr_internal_handle_release(later);
        }
        std::this_thread::yield();
    } while (late_ret == POTR_OK && std::chrono::steady_clock::now() < deadline);
    bool waited = !finished.load();
    int duplicate_ret = POTR_ERR_UNKNOWN;
    if (late_ret == POTR_ERR_CANCELED)
    {
        duplicate_ret = potr_internal_handle_begin_close(handle, &later);
    }
    potr_internal_handle_release(active); // [手順] - 先行 API の参照を返して close を進める。
    closer.join();
    potr_internal_handle_end_close(&ctx); // [手順] - 資源回収済みとしてハンドルを無効化する。
    int stale_ret = potr_internal_handle_acquire(handle, &later);
    // [手順] - close 完了後の古いハンドルを使用する。
    // Assert
    EXPECT_EQ(POTR_ERR_CANCELED, late_ret);        // [確認_異常系] - 受付停止後の API を拒否すること。
    EXPECT_TRUE(waited);                           // [確認_正常系] - 先行参照を返す前に close が完了しないこと。
    EXPECT_EQ(POTR_ERR_CANCELED, duplicate_ret);   // [確認_異常系] - 進行中の重複 close を拒否すること。
    EXPECT_EQ(POTR_OK, close_ret.load());          // [確認_正常系] - 参照返却後に close が進むこと。
    EXPECT_EQ(POTR_ERR_INVALID_HANDLE, stale_ret); // [確認_異常系] - 古いハンドルを識別すること。
    // Cleanup
    potr_internal_handle_discard(&ctx);
}

// 終了済みの公開値を再利用せず、終了後の close を無効ハンドルとして拒否することの確認
TEST(potrHandleTest, closed_value_is_not_reused)
{
    // Arrange
    potr_context first = {};
    potr_context second = {};
    ASSERT_EQ(POTR_OK, potr_internal_handle_prepare(&first)); // [状態確認] - 最初のハンドルを準備できること。
    potr_context *old_handle = potr_internal_handle_public(&first);
    potr_context *resolved = nullptr;
    // Pre-Assert
    // Act
    int initial = potr_internal_handle_begin_close(old_handle, &resolved);
    // [手順] - 最初の終了処理を開始する。
    potr_internal_handle_end_close(&first);
    // [手順] - 資源回収済みとして終了を記録する。
    int closed_again = potr_internal_handle_begin_close(old_handle, &resolved);
    // [手順] - 終了後に close を再度要求する。
    int prepared = potr_internal_handle_prepare(&second);
    int stale = potr_internal_handle_acquire(old_handle, &resolved);
    // [手順] - 新しいハンドルを作成した後に古い値を使用する。
    // Assert
    EXPECT_EQ(POTR_OK, initial); // [確認_正常系] - 最初の終了処理を受け付けること。
    // [確認_異常系] - 終了後の close を無効ハンドルとして拒否すること。
    EXPECT_EQ(POTR_ERR_INVALID_HANDLE, closed_again);
    EXPECT_EQ(POTR_OK, prepared);                                // [確認_正常系] - 新しいハンドルを準備できること。
    EXPECT_NE(old_handle, potr_internal_handle_public(&second)); // [確認_正常系] - 終了済みの公開値を再利用しないこと。
    EXPECT_EQ(POTR_ERR_INVALID_HANDLE, stale); // [確認_異常系] - 古い値から新しいコンテキストへ到達しないこと。
    // Cleanup
    potr_internal_handle_discard(&second);
    potr_internal_handle_discard(&first);
}

class potrHandleFatalErrorTest : public testing::TestWithParam<int>
{
};

// サービスを継続できない場合に、通常操作をその原因で拒否し、close だけを受け付けることの確認
TEST_P(potrHandleFatalErrorTest, rejects_normal_operation_but_allows_close)
{
    // Arrange
    potr_context ctx = {};
    ASSERT_EQ(POTR_OK, potr_internal_handle_prepare(&ctx)); // [状態確認] - ハンドルを準備できること。
    potr_context *handle = potr_internal_handle_public(&ctx);
    potr_context *resolved = nullptr;
    cplat_atomic_store_i32(&ctx.fatal_error, GetParam(), CPLAT_MEMORY_ORDER_RELEASE);
    // Pre-Assert
    // Act
    int actual_ret_normal = potr_internal_handle_acquire(handle, &resolved);
    potr_context *resolved_normal = resolved;
    int actual_ret_close = potr_internal_handle_begin_close(handle, &resolved);
    // [手順] - 継続できない状態で、通常操作と close を要求する。
    // Assert
    EXPECT_EQ(GetParam(), actual_ret_normal); // [確認_異常系] - 通常操作を、継続できない原因で拒否すること。
    EXPECT_EQ(nullptr, resolved_normal);      // [確認_異常系] - 通常操作で通信コンテキストを取得できないこと。
    EXPECT_EQ(POTR_OK, actual_ret_close);     // [確認_正常系] - close による資源回収を受け付けること。
    // Cleanup
    potr_internal_handle_end_close(&ctx);
    potr_internal_handle_discard(&ctx);
}

INSTANTIATE_TEST_SUITE_P(causes, potrHandleFatalErrorTest,
                         testing::Values(POTR_ERR_OUT_OF_MEMORY, POTR_ERR_IO, POTR_ERR_DISCONNECTED));

// TCP で受付済み API が参照を保持したまま close 期限を超過した場合に、キュー中断と全経路の閉じる要求を発行してから参照回収を待つことの確認
TEST(potrHandleTest, tcp_close_deadline_timeout_aborts_queue_and_requests_close_all)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_TCP;
    ctx.global.tcp_close_timeout.value = cplat_timespan{0, 50000000};
    ctx.global.tcp_close_timeout.control = POTR_TIME_CONTROL_VALUE;
    // [状態] - 送信キューのミューテックスを生成する。
    // [状態確認] - cplat_local_lock_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx.send_queue.mutex));
    // [状態] - 送信キューの not_empty 条件変数を生成する。
    // [状態確認] - cplat_condvar_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_condvar_create(&ctx.send_queue.not_empty));
    // [状態] - 送信キューの not_full 条件変数を生成する。
    // [状態確認] - cplat_condvar_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_condvar_create(&ctx.send_queue.not_full));
    // [状態] - 送信キューの progress 条件変数を生成する。
    // [状態確認] - cplat_condvar_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_condvar_create(&ctx.send_queue.progress));
    // [状態] - 送信キューの drained 条件変数を生成する。
    // [状態確認] - cplat_condvar_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_condvar_create(&ctx.send_queue.drained));
    // [状態] - ハンドルを準備する。
    // [状態確認] - potr_internal_handle_prepare() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_handle_prepare(&ctx));
    potr_context *handle = potr_internal_handle_public(&ctx);
    potr_context *active = nullptr;
    // [状態] - 先行 API の使用中参照を確保する。
    // [状態確認] - potr_internal_handle_acquire() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_handle_acquire(handle, &active));

    std::promise<void> abort_called;
    // [状態] - potr_internal_tcp_close_deadline_publish() から戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_tcp_close_deadline_publish(&ctx)).WillByDefault(Return());
    // [状態] - potr_internal_tcp_close_remaining() から、has_out に 1、rem_out に 0 を設定して POTR_ERR_TIMEOUT を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_tcp_close_remaining(&ctx, _, _))
        .WillByDefault(
            [](potr_context *, int *has_out, cplat_timespan *rem_out)
            {
                if (has_out != nullptr)
                {
                    *has_out = 1;
                }
                if (rem_out != nullptr)
                {
                    *rem_out = cplat_timespan_zero();
                }
                return POTR_ERR_TIMEOUT;
            });

    // Pre-Assert
    {
        InSequence seq;
        // [Pre-Assert確認_正常系] - potr_internal_tcp_close_deadline_publish() が ctx のアドレスを指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_tcp_close_deadline_publish(&ctx)).Times(1);
        // [Pre-Assert確認_正常系] - potr_internal_tcp_conn_request_close_all() が ctx のアドレスを指定して 1 回呼び出されること。
        // [Pre-Assert手順] - potr_internal_tcp_conn_request_close_all() から、abort_called に完了を通知して戻る。
        EXPECT_CALL(mock_porter, potr_internal_tcp_conn_request_close_all(&ctx))
            .WillOnce([&](potr_context *) { abort_called.set_value(); });
    }

    // Act
    int close_ret = POTR_ERR_UNKNOWN;
    std::thread closer(
        [&]
        {
            potr_context *closing = nullptr;
            close_ret = potr_internal_handle_begin_close(handle, &closing);
        });
    // [状態確認] - abort_called の完了を 10 秒以内に待てること。
    ASSERT_EQ(std::future_status::ready, abort_called.get_future().wait_for(std::chrono::seconds(10)));
    potr_internal_handle_release(active);
    closer.join();

    // Assert
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系] - close_ret が POTR_OK であること。
    // [確認_異常系] - ctx.send_queue.failure が POTR_ERR_CANCELED であること。
    EXPECT_EQ(POTR_ERR_CANCELED, ctx.send_queue.failure);
    // [確認_正常系] - ctx.tcp_publish_stopped を読んだ cplat_atomic_load_i32() の戻り値が 1 であること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.tcp_publish_stopped, CPLAT_MEMORY_ORDER_ACQUIRE));

    // Cleanup
    potr_internal_handle_end_close(&ctx);
    potr_internal_handle_discard(&ctx);
    cplat_condvar_dispose(ctx.send_queue.drained);
    cplat_condvar_dispose(ctx.send_queue.progress);
    cplat_condvar_dispose(ctx.send_queue.not_full);
    cplat_condvar_dispose(ctx.send_queue.not_empty);
    cplat_local_lock_dispose(ctx.send_queue.mutex);
}

// TCP を閉じるときに、受付済みの API の終わりを待つ前に、公開前の接続の準備を中断することの確認
TEST(potrHandleTest, tcp_close_stops_connect_preparation_before_waiting_for_references)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_context *active = nullptr;
    std::promise<void> prep_stopped;
    std::future<void> prep_stopped_future = prep_stopped.get_future();
    int publish_stopped = 0;
    int close_ret = POTR_ERR_UNKNOWN;
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    // [状態] - ハンドルを準備する。
    // [状態確認] - potr_internal_handle_prepare() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_handle_prepare(&ctx));
    potr_context *handle = potr_internal_handle_public(&ctx);
    // [状態] - 先行 API の使用中参照を確保する。
    // [状態確認] - potr_internal_handle_acquire() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_handle_acquire(handle, &active));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_tcp_connect_prep_stop() が ctx のアドレスを指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_tcp_connect_prep_stop() から、公開を止めた記録を読み、prep_stopped に通知して戻る。
    EXPECT_CALL(mock_porter, potr_internal_tcp_connect_prep_stop(&ctx))
        .WillOnce(
            [&](potr_context *target)
            {
                publish_stopped = cplat_atomic_load_i32(&target->tcp_publish_stopped, CPLAT_MEMORY_ORDER_ACQUIRE);
                prep_stopped.set_value();
            });

    // Act
    std::thread closer(
        [&]
        {
            potr_context *closing = nullptr;
            close_ret = potr_internal_handle_begin_close(handle, &closing);
        }); // [手順] - 参照が残っている状態で、別のスレッドから閉じる処理を始める。
    // [手順] - 参照を返却しないまま、接続の準備の中断を待つ。
    std::future_status actual_status = prep_stopped_future.wait_for(std::chrono::seconds(10));
    potr_internal_handle_release(active); // [手順] - 参照を返却する。
    closer.join();

    // Assert
    // [確認_正常系] - 参照を返却する前に、接続の準備の中断が通知されること。
    EXPECT_EQ(std::future_status::ready, actual_status);
    EXPECT_EQ(1, publish_stopped); // [確認_正常系] - 接続の公開を止めた後に中断すること。
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系] - potr_internal_handle_begin_close() の戻り値が POTR_OK であること。

    // Cleanup
    potr_internal_handle_end_close(&ctx);
    potr_internal_handle_discard(&ctx);
}
