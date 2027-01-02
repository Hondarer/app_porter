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
#include <ostream>
#include <string>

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

    // [手順] - close 完了後の古いハンドルを使用する。
    int stale_ret = potr_internal_handle_acquire(handle, &later);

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

    // [手順] - 新しいハンドルを作成した後に古い値を使用する。
    int stale = potr_internal_handle_acquire(old_handle, &resolved);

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
    // [手順] - 継続できない状態で、通常操作と close を要求する。
    int actual_ret_normal = potr_internal_handle_acquire(handle, &resolved);
    potr_context *resolved_normal = resolved;
    int actual_ret_close = potr_internal_handle_begin_close(handle, &resolved);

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

namespace
{

/** 期限を過ぎたときに、受付済みの API を待つ処理が中断する対象を確かめる条件です。 */
struct CloseDeadlineParam
{
    const char *name;
    potr_type type;
    int expected_close_all; /**< 全経路を閉じる要求の回数。 */
};

void PrintTo(const CloseDeadlineParam &, std::ostream *);
void PrintTo(const CloseDeadlineParam &p, std::ostream *os)
{
    *os << p.name << ", expected_close_all: " << p.expected_close_all;
}

} // namespace

class potrHandleCloseDeadlineTest : public testing::TestWithParam<CloseDeadlineParam>
{
};

INSTANTIATE_TEST_SUITE_P(types, potrHandleCloseDeadlineTest,
                         testing::Values(CloseDeadlineParam{"tcp", POTR_TYPE_TCP, 1},
                                         CloseDeadlineParam{"unicast", POTR_TYPE_UNICAST, 0},
                                         CloseDeadlineParam{"multicast", POTR_TYPE_MULTICAST, 0},
                                         CloseDeadlineParam{"broadcast", POTR_TYPE_BROADCAST, 0},
                                         CloseDeadlineParam{"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 0},
                                         CloseDeadlineParam{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 0}),
                         [](const testing::TestParamInfo<CloseDeadlineParam> &p) { return std::string(p.param.name); });

// 受付済み API が参照を保持したまま閉じる期限を超過した場合に、送信キューを中断し、TCP だけは全経路の閉じる要求も出してから、参照の回収を待つことの確認
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_P(potrHandleCloseDeadlineTest, timeout_aborts_queue_before_references_return)
{
    // Arrange
    const CloseDeadlineParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = param.type; // [状態] - param.type の、データを送る側のサービスとする。
    ctx.role = POTR_ROLE_SENDER;
    ctx.global.close_timeout.value = cplat_timespan{0, 50000000};
    ctx.global.close_timeout.control = POTR_TIME_CONTROL_VALUE;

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

    std::promise<void> wait_started;
    std::atomic<int> abort_result{POTR_OK};
    std::atomic<int> wait_count{0};

    // [状態] - potr_internal_close_deadline_publish() から戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_close_deadline_publish(&ctx)).WillByDefault(Return());

    // [状態] - potr_internal_close_remaining() から、has_out に 1、rem_out に 0 を設定して POTR_ERR_TIMEOUT を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_close_remaining(&ctx, _, _))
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

    // [状態] - cplat_condvar_wait() から、最初の呼び出しだけ、その時点の送信キューの中断の理由を残して wait_started に通知し、実関数へ渡すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_wait(_, _, _))
        .WillByDefault(
            [&](cplat_condvar *condvar, cplat_local_lock *lock, cplat_timespan timeout)
            {
                if (wait_count.fetch_add(1) == 0)
                {
                    abort_result.store(ctx.send_queue.failure);
                    wait_started.set_value();
                }
                return delegate_real_cplat_condvar_wait(condvar, lock, timeout);
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - potr_internal_close_deadline_publish() が ctx のアドレスを指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_close_deadline_publish(&ctx)).Times(1);

    // [Pre-Assert確認_正常系 回数=PARAM] - potr_internal_tcp_conn_request_close_all() が param.expected_close_all 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_conn_request_close_all(&ctx)).Times(param.expected_close_all);

    // Act
    int close_ret = POTR_ERR_UNKNOWN;
    std::thread closer(
        [&]
        {
            potr_context *closing = nullptr;
            close_ret = potr_internal_handle_begin_close(handle, &closing);
        });

    // [手順] - 参照の返却を待ち始めるまで待つ。
    const std::future_status wait_status = wait_started.get_future().wait_for(std::chrono::seconds(10));
    potr_internal_handle_release(active); // [手順] - 参照を返す。
    closer.join();

    // Assert
    // [確認_正常系 回数=PARAM] - 参照の返却を待ち始めたこと。
    EXPECT_EQ(std::future_status::ready, wait_status);
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系 回数=PARAM] - close_ret が POTR_OK であること。

    // [確認_異常系 回数=PARAM] - 参照の返却を待ち始める前に、送信キューを POTR_ERR_CANCELED で中断していること。
    EXPECT_EQ(POTR_ERR_CANCELED, abort_result.load());

    // [確認_正常系 回数=PARAM] - 新しい接続の公開を止めるのは、TCP だけであること。
    EXPECT_EQ(param.expected_close_all, cplat_atomic_load_i32(&ctx.tcp_publish_stopped, CPLAT_MEMORY_ORDER_ACQUIRE));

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
