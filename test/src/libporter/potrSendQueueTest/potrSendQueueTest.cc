#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/infra/potr_send_queue.h>

#include <atomic>
#include <chrono>
#include <string.h>
#include <thread>

using namespace testing;

static cplat_timespan SpanMs(int64_t milliseconds)
{
    cplat_timespan span = {0, 0};
    EXPECT_EQ(CPLAT_OK, cplat_timespan_from_milliseconds(milliseconds, &span));
    return span;
}

class potrSendQueueTest : public Test
{
  protected:
    // [サブ手順 名前=potrSendQueueTest.SetUp]
    void SetUp() override
    {
        memset(&q, 0, sizeof(q));
        // [状態確認] - potr_internal_send_queue_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_init(&q, 4, 16));
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrSendQueueTest.TearDown]
    void TearDown() override
    {
        potr_internal_send_queue_dispose(&q);
    }
    // [サブ手順終了]

    potr_internal_send_queue q;
};

// 空キューの参照系 API が空とタイムアウトを区別した結果コードを返すことの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, empty_queue_returns_empty_and_timeout)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_payload_elem elem; // [状態] - エントリを 1 件も積んでいない送信キューを用意する。

    // Pre-Assert

    // Act
    int actual_ret_peek = potr_internal_send_queue_peek(
        &q, &elem); // [手順] - 空キューを指定して potr_internal_send_queue_peek() を呼び出す。
    int actual_ret_try_pop = potr_internal_send_queue_try_pop(
        &q, &elem); // [手順] - 空キューを指定して potr_internal_send_queue_try_pop() を呼び出す。
    int actual_ret_timed = potr_internal_send_queue_peek_timed(
        &q, &elem,
        SpanMs(
            10)); // [手順] - 空キューと timeout=10 [ms] を指定して potr_internal_send_queue_peek_timed() を呼び出す。

    // Assert
    // [確認_異常系] - potr_internal_send_queue_peek() の戻り値が POTR_ERR_EMPTY であること。
    EXPECT_EQ(POTR_ERR_EMPTY, actual_ret_peek);
    // [確認_異常系] - potr_internal_send_queue_try_pop() の戻り値が POTR_ERR_EMPTY であること。
    EXPECT_EQ(POTR_ERR_EMPTY, actual_ret_try_pop);
    // [確認_異常系] - potr_internal_send_queue_peek_timed() の戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, actual_ret_timed);
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 満杯キューへの push が POTR_ERR_FULL を返すことの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, push_to_full_queue_returns_full)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    size_t i;

    for (i = 0; i < 4; i++)
    {
        // [状態] - depth=4 のキューに 4 件を積んで満杯にする。
        // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    }

    // Pre-Assert

    // Act
    int actual_ret_full = potr_internal_send_queue_push(
        &q, 0, 0, payload,
        sizeof(
            payload)); // [手順] - 満杯のキューに 5 件目のペイロードを指定して potr_internal_send_queue_push() を呼び出す。

    // Assert
    // [確認_異常系] - 満杯時の potr_internal_send_queue_push() の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(POTR_ERR_FULL, actual_ret_full);
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 停止済み (running=0) の満杯キューへの push_wait が POTR_ERR_CANCELED を返すことの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, push_wait_returns_canceled_when_stopped)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x11, 0x22, 0x33, 0x44};
    cplat_atomic_i32 running = CPLAT_ATOMIC_INIT(0); // [状態] - 実行フラグ running を 0 (停止済み) とする。
    size_t i;

    for (i = 0; i < 4; i++)
    {
        // [状態] - キューを満杯にしておく。
        // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    }

    // Pre-Assert

    // Act
    int actual_ret = potr_internal_send_queue_push_wait(
        &q, 0, 0, payload, sizeof(payload),
        &running); // [手順] - 満杯のキューと停止済みの実行フラグを指定して potr_internal_send_queue_push_wait() を呼び出す。

    // Assert
    // [確認_異常系] - potr_internal_send_queue_push_wait() の戻り値が POTR_ERR_CANCELED であること。
    EXPECT_EQ(POTR_ERR_CANCELED, actual_ret);
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 受け皿の範囲が、登録済みのエントリの次の番号から、指定した数の分になることの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, waiter_begin_covers_next_entries)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    cplat_atomic_i32 running = CPLAT_ATOMIC_INIT(1); // [状態] - 実行フラグ running を 1 (実行中) とする。
    potr_internal_send_waiter waiter;
    // [状態] - 受け皿の登録の前に、別のメッセージの 1 件を登録する。
    // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));

    // Pre-Assert

    // Act
    potr_internal_send_queue_lock_push(&q);                 // [手順] - 登録用ロックを取得する。
    potr_internal_send_queue_waiter_begin(&q, &waiter, 2U); // [手順] - 2 件分の受け皿を登録する。
    // [手順] - 自身の 1 件目を potr_internal_send_queue_push() で登録する。
    int actual_ret1 = potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload));
    // [手順] - 自身の 2 件目を potr_internal_send_queue_push_wait() で登録する。
    int actual_ret2 = potr_internal_send_queue_push_wait(&q, 0, 0, payload, sizeof(payload), &running);
    potr_internal_send_queue_unlock_push(&q); // [手順] - 登録用ロックを解放する。
    uint64_t pushed_seq = q.pushed_seq;
    int actual_result = potr_internal_send_queue_waiter_end(&q, &waiter); // [手順] - 受け皿の登録を外す。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret1);    // [確認_正常系] - 1 件目の登録が成功すること。
    EXPECT_EQ(POTR_OK, actual_ret2);    // [確認_正常系] - 2 件目の登録が成功すること。
    EXPECT_EQ(3U, pushed_seq);          // [確認_正常系] - 登録済みの件数が 3 であること。
    EXPECT_EQ(2U, waiter.first_ticket); // [確認_正常系] - 受け皿の範囲の最初の番号が 2 であること。
    EXPECT_EQ(3U, waiter.last_ticket);  // [確認_正常系] - 受け皿の範囲の最後の番号が 3 であること。
    EXPECT_EQ(POTR_OK, actual_result);  // [確認_正常系] - 失敗の記録がない受け皿の結果が POTR_OK であること。
    EXPECT_EQ(nullptr, q.waiters);      // [確認_正常系] - 登録を外した後に、登録中の受け皿がないこと。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 破棄で、登録用ロックと完了通知の条件変数を解放することの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, dispose_releases_push_mutex_and_progress)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const void *push_mutex = q.push_mutex;
    const void *progress = q.progress;

    // Pre-Assert

    // Act
    potr_internal_send_queue_dispose(&q); // [手順] - キューを破棄する。

    // Assert
    EXPECT_NE(nullptr, push_mutex);   // [確認_正常系] - 破棄の前に、登録用ロックが生成されていること。
    EXPECT_NE(nullptr, progress);     // [確認_正常系] - 破棄の前に、完了通知の条件変数が生成されていること。
    EXPECT_EQ(nullptr, q.push_mutex); // [確認_正常系] - 破棄後に登録用ロックが NULL であること。
    EXPECT_EQ(nullptr, q.progress);   // [確認_正常系] - 破棄後に完了通知の条件変数が NULL であること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 受け皿の待機が、範囲の最後のエントリの完了で解除されることの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, waiter_wait_returns_after_entries_complete)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    cplat_atomic_i32 running = CPLAT_ATOMIC_INIT(1);
    potr_internal_payload_elem elem;
    potr_internal_send_waiter waiter;
    std::atomic<int> waiter_done(0);
    size_t i;

    potr_internal_send_queue_waiter_begin(&q, &waiter, 2U); // [状態] - 2 件分の受け皿を登録する。
    for (i = 0; i < 2; i++)
    {
        // [状態] - 2 件を登録する。
        // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    }
    std::thread waiting(
        [&]()
        {
            potr_internal_send_queue_waiter_wait(&q, &waiter);
            waiter_done.store(1);
        }); // [状態] - 別スレッドで、受け皿の範囲のエントリの完了を待つ。

    // Pre-Assert

    // Act
    // [手順] - 1 件目を取り出す。
    // [状態確認] - potr_internal_send_queue_pop() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_pop(&q, &elem, &running));
    potr_internal_send_queue_complete(&q); // [手順] - 1 件目を完了させる。
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    int done_after_first = waiter_done.load();
    // [手順] - 2 件目を取り出す。
    // [状態確認] - potr_internal_send_queue_pop() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_pop(&q, &elem, &running));
    potr_internal_send_queue_complete(&q); // [手順] - 2 件目を完了させる。
    waiting.join();
    int actual_result = potr_internal_send_queue_waiter_end(&q, &waiter); // [手順] - 受け皿の登録を外す。

    // Assert
    EXPECT_EQ(0, done_after_first);    // [確認_正常系] - 1 件目の完了だけでは待ちが解除されないこと。
    EXPECT_EQ(1, waiter_done.load());  // [確認_正常系] - 2 件目の完了で待ちが解除されること。
    EXPECT_EQ(2U, q.completed_seq);    // [確認_正常系] - 完了済み件数が 2 であること。
    EXPECT_EQ(POTR_OK, actual_result); // [確認_正常系] - 受け皿の結果が POTR_OK であること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 並行する複数のメッセージのうち、送信できなかったものの受け皿だけに失敗を記録することの確認 (AC-13)
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, complete_failed_records_only_to_covering_waiter)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    cplat_atomic_i32 running = CPLAT_ATOMIC_INIT(1);
    potr_internal_payload_elem elem;
    potr_internal_send_waiter waiters[3];
    size_t i;

    for (i = 0; i < 3; i++)
    {
        // [状態] - 1 件ずつの 3 つのメッセージについて、受け皿とエントリを登録する。
        potr_internal_send_queue_waiter_begin(&q, &waiters[i], 1U);
        // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    }
    // [状態] - 待たずに送るメッセージとして、受け皿のない 4 件目のエントリを登録する。
    // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));

    // Pre-Assert

    // Act
    for (i = 0; i < 4; i++)
    {
        // [手順] - 4 件を順に取り出す。
        // [状態確認] - potr_internal_send_queue_pop() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_pop(&q, &elem, &running));
        if (i == 1U || i == 3U)
        {
            // [手順] - 2 件目と 4 件目を失敗で完了させる。
            potr_internal_send_queue_complete_failed(&q, POTR_ERR_DISCONNECTED);
        }
        else
        {
            potr_internal_send_queue_complete(&q); // [手順] - 1 件目と 3 件目を成功で完了させる。
        }
    }
    // [手順] - 登録した順と異なる順 (2 番目、1 番目、3 番目) で、受け皿の登録を外す。
    int actual_second = potr_internal_send_queue_waiter_end(&q, &waiters[1]);
    int actual_first = potr_internal_send_queue_waiter_end(&q, &waiters[0]);
    int actual_third = potr_internal_send_queue_waiter_end(&q, &waiters[2]);

    // Assert
    EXPECT_EQ(POTR_OK, actual_first); // [確認_正常系] - 後のメッセージが失敗しても、1 番目の結果が POTR_OK であること。
    // [確認_異常系] - 送信できなかった 2 番目の結果が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_second);
    EXPECT_EQ(POTR_OK,
              actual_third);        // [確認_正常系] - 前後のメッセージが失敗しても、3 番目の結果が POTR_OK であること。
    EXPECT_EQ(4U, q.completed_seq); // [確認_正常系] - 送信失敗も完了済み件数に数えること。
    EXPECT_EQ(nullptr, q.waiters);  // [確認_正常系] - 登録中の受け皿がないこと。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 1 つのメッセージの複数のエントリが失敗した場合に、最初の失敗の結果コードを返すことの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, waiter_keeps_first_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    const int results[3] = {POTR_OK, POTR_ERR_IO, POTR_ERR_DISCONNECTED};
    cplat_atomic_i32 running = CPLAT_ATOMIC_INIT(1);
    potr_internal_payload_elem elem;
    potr_internal_send_waiter waiter;
    size_t i;

    potr_internal_send_queue_waiter_begin(&q, &waiter, 3U); // [状態] - 3 件分の受け皿を登録する。
    for (i = 0; i < 3; i++)
    {
        // [状態] - 3 件を登録する。
        // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    }

    // Pre-Assert

    // Act
    for (i = 0; i < 3; i++)
    {
        // [手順] - 3 件を順に取り出す。
        // [状態確認] - potr_internal_send_queue_pop() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_pop(&q, &elem, &running));
        if (results[i] == POTR_OK)
        {
            potr_internal_send_queue_complete(&q); // [手順] - 1 件目を成功で完了させる。
        }
        else
        {
            // [手順] - 2 件目を POTR_ERR_IO、3 件目を POTR_ERR_DISCONNECTED で完了させる。
            potr_internal_send_queue_complete_failed(&q, results[i]);
        }
    }
    int actual_result = potr_internal_send_queue_waiter_end(&q, &waiter); // [手順] - 受け皿の登録を外す。

    // Assert
    EXPECT_EQ(POTR_ERR_IO, actual_result); // [確認_異常系] - 受け皿の結果が、最初の失敗の POTR_ERR_IO であること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 登録を外した受け皿には、その後の失敗を書かないことの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, waiter_is_not_written_after_end)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    cplat_atomic_i32 running = CPLAT_ATOMIC_INIT(1);
    potr_internal_payload_elem elem;
    potr_internal_send_waiter waiter;

    potr_internal_send_queue_waiter_begin(&q, &waiter, 1U); // [状態] - 1 件分の受け皿を登録する。
    // [状態] - 1 件を登録して取り出す。
    // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    // [状態確認] - potr_internal_send_queue_pop() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_pop(&q, &elem, &running));

    // Pre-Assert

    // Act
    int actual_result = potr_internal_send_queue_waiter_end(&q, &waiter); // [手順] - 完了の前に、受け皿の登録を外す。
    potr_internal_send_queue_complete_failed(&q, POTR_ERR_IO); // [手順] - 取り出した 1 件を失敗で完了させる。

    // Assert
    EXPECT_EQ(POTR_OK, actual_result); // [確認_正常系] - 完了の前の結果が POTR_OK であること。
    EXPECT_EQ(POTR_OK, waiter.result); // [確認_正常系] - 登録を外した受け皿の result が変わらないこと。
    EXPECT_EQ(1U, q.completed_seq);    // [確認_正常系] - 完了済み件数が 1 であること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 停止済み (running=0) の空キューからの pop が POTR_ERR_CANCELED を返すことの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, pop_returns_canceled_when_stopped)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_payload_elem elem;
    cplat_atomic_i32 running =
        CPLAT_ATOMIC_INIT(0); // [状態] - エントリのない空キューと、値 0 (停止済み) の実行フラグ running を用意する。

    // Pre-Assert

    // Act
    int actual_ret = potr_internal_send_queue_pop(
        &q, &elem,
        &running); // [手順] - 空のキューと停止済みの実行フラグを指定して potr_internal_send_queue_pop() を呼び出す。

    // Assert
    // [確認_異常系] - potr_internal_send_queue_pop() の戻り値が POTR_ERR_CANCELED であること。
    EXPECT_EQ(POTR_ERR_CANCELED, actual_ret);
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 空きが要求数以上なら check_space が POTR_OK を返すことの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, check_space_returns_ok_when_space_is_enough)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};

    // Pre-Assert

    // Act
    int actual_ret_empty = potr_internal_send_queue_check_space(
        &q,
        4); // [手順] - エントリを積んでいない depth=4 のキューへ、容量と同じ 4 件を指定して potr_internal_send_queue_check_space() を呼び出す。
    // [手順] - 1 件を登録する。
    // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    int actual_ret_one = potr_internal_send_queue_check_space(
        &q,
        3); // [手順] - 1 件登録済みのキューへ、容量 - 1 の 3 件を指定して potr_internal_send_queue_check_space() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_empty); // [確認_正常系] - 空のキューで容量と同じ件数の確認が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret_one);   // [確認_正常系] - 1 件登録済みで容量 - 1 の件数の確認が POTR_OK であること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 空きが不足する場合に check_space が POTR_ERR_FULL を返し、キューの件数を変えないことの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, check_space_returns_full_when_space_is_short)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    // [状態] - 1 件を登録済みにする。
    // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    size_t count_before = q.count;

    // Pre-Assert

    // Act
    int actual_ret = potr_internal_send_queue_check_space(
        &q,
        4); // [手順] - 1 件登録済みの depth=4 のキューへ、容量と同じ 4 件を指定して potr_internal_send_queue_check_space() を呼び出す。

    // Assert
    // [確認_異常系] - potr_internal_send_queue_check_space() の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(POTR_ERR_FULL, actual_ret);
    EXPECT_EQ(count_before, q.count); // [確認_正常系] - 確認の前後でキューの件数が変わらないこと。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 送出中 (inflight) のエントリも check_space の空きを減らし、完了後に戻ることの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, check_space_counts_inflight_entries)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    potr_internal_payload_elem elem;
    // [状態] - 1 件を登録する。
    // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    // [状態] - 登録した 1 件を取り出して送出中にする。
    // [状態確認] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&q, &elem));

    // Pre-Assert

    // Act
    int actual_ret_inflight = potr_internal_send_queue_check_space(
        &q,
        4); // [手順] - 送出中の 1 件がある状態で、容量と同じ 4 件を指定して potr_internal_send_queue_check_space() を呼び出す。
    potr_internal_send_queue_complete(&q); // [手順] - 送出中の 1 件を完了させる。
    int actual_ret_completed = potr_internal_send_queue_check_space(
        &q, 4); // [手順] - 完了後に、容量と同じ 4 件を指定して potr_internal_send_queue_check_space() を呼び出す。

    // Assert
    // [確認_異常系] - 送出中の 1 件が空きを減らし、戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(POTR_ERR_FULL, actual_ret_inflight);
    EXPECT_EQ(POTR_OK, actual_ret_completed); // [確認_正常系] - 完了後は空きが戻り、戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 待機中断理由が設定されている場合に check_space がその原因コードを返すことの確認
// (テストのビルド定義に potr_send_queue_abort.c を取り込んでいないため、failure を直接設定する)
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, check_space_returns_failure_when_aborted)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    q.failure = POTR_ERR_IO; // [状態] - 待機中断理由 failure に POTR_ERR_IO を設定する。

    // Pre-Assert

    // Act
    int actual_ret = potr_internal_send_queue_check_space(
        &q,
        1); // [手順] - 待機中断理由が設定されたキューへ 1 件を指定して potr_internal_send_queue_check_space() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_ERR_IO, actual_ret); // [確認_異常系] - 戻り値が待機中断理由の原因コード POTR_ERR_IO であること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// defer が番号を返して完了済み件数だけを進め、complete_deferred が送出中の件数だけを減らすことの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, defer_advances_completed_seq_and_complete_deferred_releases_inflight)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    potr_internal_payload_elem elem;
    // [状態] - 1 件を登録する。
    // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    // [状態] - 登録した 1 件を取り出して送出中にする。
    // [状態確認] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&q, &elem));

    // Pre-Assert

    // Act
    uint64_t ticket = potr_internal_send_queue_defer(&q); // [手順] - 取り出した 1 件を保留する。

    // Assert
    EXPECT_EQ(1U, ticket);          // [確認_正常系] - 保留したエントリの番号が 1 であること。
    EXPECT_EQ(1U, q.completed_seq); // [確認_正常系] - 保留により完了済み件数が 1 増えること。
    EXPECT_EQ(1U, q.inflight);      // [確認_正常系] - 保留では送出中の件数が減らないこと。

    // Act_2
    // [手順] - 受け皿がない番号を指定して potr_internal_send_queue_complete_deferred() を呼び出す。
    potr_internal_send_queue_complete_deferred(&q, ticket, POTR_ERR_DISCONNECTED);

    // Assert_2
    EXPECT_EQ(0U, q.inflight);      // [確認_正常系] - 送出中の件数が 1 減って 0 になること。
    EXPECT_EQ(1U, q.completed_seq); // [確認_正常系] - 完了済み件数が変わらないこと。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 保留したエントリが、後続のメッセージの完了待ちを止めないことの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, deferred_entry_does_not_block_waiter_of_next_entry)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    potr_internal_payload_elem elem;
    potr_internal_send_waiter waiter;
    std::atomic<int> waiter_done(0);
    // [状態] - 受け皿のない 1 件目を登録する。
    // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    potr_internal_send_queue_waiter_begin(&q, &waiter, 1U); // [状態] - 2 件目の受け皿を登録する。
    // [状態] - 2 件目を登録する。
    // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    std::thread waiting(
        [&]()
        {
            potr_internal_send_queue_waiter_wait(&q, &waiter);
            waiter_done.store(1);
        }); // [状態] - 別スレッドで 2 件目の完了を待つ。

    // Pre-Assert

    // Act
    // [手順] - 1 件目を取り出す。
    // [状態確認] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&q, &elem));
    (void)potr_internal_send_queue_defer(&q); // [手順] - 1 件目を保留する。
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    int done_after_defer = waiter_done.load();
    // [手順] - 2 件目を取り出す。
    // [状態確認] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&q, &elem));
    potr_internal_send_queue_complete(&q); // [手順] - 2 件目を完了させる。
    waiting.join();
    // [手順] - ほかのメッセージの保留が残る状態で、保留の待機を呼び出す。
    int actual_deferred = potr_internal_send_queue_waiter_wait_deferred(&q, &waiter, SpanMs(10));
    int actual_result = potr_internal_send_queue_waiter_end(&q, &waiter); // [手順] - 受け皿の登録を外す。

    // Assert
    EXPECT_EQ(0, done_after_defer); // [確認_正常系] - 1 件目の保留だけでは 2 件目の待ちが解除されないこと。
    // [確認_正常系] - 保留した 1 件目の完了を待たず、2 件目の完了で待ちが解除されること。
    EXPECT_EQ(1, waiter_done.load());
    EXPECT_EQ(2U, q.completed_seq); // [確認_正常系] - 完了済み件数が 2 であること。
    // [確認_正常系] - 自身のエントリの保留がないため、保留の待機の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_deferred);
    EXPECT_EQ(POTR_OK, actual_result); // [確認_正常系] - 2 件目の結果が POTR_OK であること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 保留したエントリの結果を、保留の完了の時点で自身の受け皿に記録し、待機を終えることの確認 (AC-13)
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, complete_deferred_records_result_to_waiter)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    potr_internal_payload_elem elem;
    potr_internal_send_waiter waiters[2];
    uint64_t tickets[2] = {0U, 0U};
    size_t i;

    for (i = 0; i < 2; i++)
    {
        // [状態] - 1 件ずつの 2 つのメッセージについて、受け皿とエントリを登録し、取り出して保留する。
        potr_internal_send_queue_waiter_begin(&q, &waiters[i], 1U);
        // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
        // [状態確認] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&q, &elem));
        tickets[i] = potr_internal_send_queue_defer(&q);
    }

    // Pre-Assert

    // Act
    potr_internal_send_queue_waiter_wait(&q, &waiters[0]); // [手順] - 1 番目の完了または保留を待つ。
    // [手順] - 保留が残る状態で、1 番目の保留の完了を待つ。
    int actual_while_deferred = potr_internal_send_queue_waiter_wait_deferred(&q, &waiters[0], SpanMs(10));
    // [手順] - 1 番目を POTR_ERR_DISCONNECTED、2 番目を POTR_OK で完了させる。
    potr_internal_send_queue_complete_deferred(&q, tickets[0], POTR_ERR_DISCONNECTED);
    potr_internal_send_queue_complete_deferred(&q, tickets[1], POTR_OK);
    int actual_after_complete = potr_internal_send_queue_waiter_wait_deferred(&q, &waiters[0], SpanMs(10));
    int actual_first = potr_internal_send_queue_waiter_end(&q, &waiters[0]);
    int actual_second = potr_internal_send_queue_waiter_end(&q, &waiters[1]);

    // Assert
    // [確認_異常系] - 保留が残る間は、保留の待機の戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, actual_while_deferred);
    // [確認_正常系] - 保留の完了の後は、保留の待機の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_after_complete);
    // [確認_異常系] - 保留の後に送出できなかった 1 番目の結果が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_first);
    EXPECT_EQ(POTR_OK, actual_second); // [確認_正常系] - 送出できた 2 番目の結果が POTR_OK であること。
    EXPECT_EQ(0U, q.inflight);         // [確認_正常系] - 送出中の件数が 0 であること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 待機中断理由を設定すると、保留が残っていても保留の待機を終えることの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, waiter_wait_deferred_ends_when_queue_is_aborted)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    potr_internal_payload_elem elem;
    potr_internal_send_waiter waiter;
    potr_internal_send_queue_waiter_begin(&q, &waiter, 1U); // [状態] - 1 件分の受け皿を登録する。
    // [状態] - 1 件を登録し、取り出して保留する。
    // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    // [状態確認] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&q, &elem));
    (void)potr_internal_send_queue_defer(&q);

    // Pre-Assert

    // Act
    q.failure = POTR_ERR_IO; // [手順] - 待機中断理由 failure に POTR_ERR_IO を設定する。
    // [手順] - 保留が残る状態で、上限なしの保留の待機を呼び出す。
    int actual_ret = potr_internal_send_queue_waiter_wait_deferred(&q, &waiter, cplat_timespan_infinity());
    int actual_result = potr_internal_send_queue_waiter_end(&q, &waiter); // [手順] - 受け皿の登録を外す。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);    // [確認_正常系] - 保留の待機の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_result); // [確認_正常系] - 失敗の記録がないため、受け皿の結果が POTR_OK であること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 保留したエントリが残る間は排出済みにならず、complete_deferred 後に wait_drained が戻ることの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, deferred_entry_blocks_drained_until_complete_deferred)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    potr_internal_payload_elem elem;
    std::atomic<int> waiter_done(0);
    // [状態] - 1 件を登録する。
    // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    // [状態] - 登録した 1 件を取り出す。
    // [状態確認] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&q, &elem));
    uint64_t ticket = potr_internal_send_queue_defer(&q); // [状態] - 取り出した 1 件を保留する。
    std::thread waiter(
        [&]()
        {
            potr_internal_send_queue_wait_drained(&q);
            waiter_done.store(1);
        }); // [状態] - 別スレッドで排出済みになるまで待つ。

    // Pre-Assert

    // Act
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    int done_while_deferred = waiter_done.load();
    size_t count_while_deferred = q.count;
    size_t inflight_while_deferred = q.inflight;
    // [手順] - 保留したエントリを potr_internal_send_queue_complete_deferred() で完了させる。
    potr_internal_send_queue_complete_deferred(&q, ticket, POTR_OK);
    waiter.join();

    // Assert
    EXPECT_EQ(0U, count_while_deferred);    // [確認_正常系] - 保留中もキュー内のエントリ数が 0 であること。
    EXPECT_EQ(1U, inflight_while_deferred); // [確認_正常系] - 保留中は送出中の件数が 1 のままであること。
    // [確認_正常系] - 保留中は potr_internal_send_queue_wait_drained() が戻らないこと。
    EXPECT_EQ(0, done_while_deferred);
    EXPECT_EQ(1, waiter_done.load()); // [確認_正常系] - 完了後に potr_internal_send_queue_wait_drained() が戻ること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 保留したエントリが容量を占有し続けることの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, deferred_entry_keeps_occupying_capacity)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    potr_internal_payload_elem elem;
    potr_internal_send_queue small_q;
    memset(&small_q, 0, sizeof(small_q));
    // [状態] - 容量 2 の送信キューを別に用意する。
    // [状態確認] - potr_internal_send_queue_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_init(&small_q, 2, 16));
    // [状態] - 1 件を登録する。
    // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&small_q, 0, 0, payload, sizeof(payload)));
    // [状態] - 登録した 1 件を取り出す。
    // [状態確認] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&small_q, &elem));
    (void)potr_internal_send_queue_defer(&small_q); // [状態] - 取り出した 1 件を保留する。

    // Pre-Assert

    // Act
    int actual_ret_second = potr_internal_send_queue_push(
        &small_q, 0, 0, payload,
        sizeof(payload)); // [手順] - 保留中に 2 件目を potr_internal_send_queue_push() で登録する。
    int actual_ret_third = potr_internal_send_queue_push(
        &small_q, 0, 0, payload,
        sizeof(payload)); // [手順] - 保留中に 3 件目を potr_internal_send_queue_push() で登録する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_second); // [確認_正常系] - 保留中でも残りの 1 件は登録できること。
    // [確認_異常系] - 保留したエントリが容量を占有するため、3 件目は POTR_ERR_FULL であること。
    EXPECT_EQ(POTR_ERR_FULL, actual_ret_third);

    // 後始末
    potr_internal_send_queue_dispose(&small_q);
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 通知回数が呼び出し元の値と異なる場合に、wait_flow が待たずに戻り、通知回数を更新することの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, wait_flow_returns_immediately_when_generation_differs)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    uint64_t generation = 0U;
    potr_internal_send_queue_wake_flow(
        &q); // [状態] - potr_internal_send_queue_wake_flow() を 1 回呼び、通知回数を 1 にする。

    // Pre-Assert

    // Act
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    potr_internal_send_queue_wait_flow(
        &q, &generation,
        SpanMs(
            5000)); // [手順] - generation=0 と timeout=5000 [ms] を指定して potr_internal_send_queue_wait_flow() を呼び出す。
    long long elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

    // Assert
    EXPECT_LT(elapsed_ms, 1000); // [確認_正常系] - timeout_ms を待たずに戻ること。
    EXPECT_EQ(1U, generation);   // [確認_正常系] - generation が現在の通知回数 1 へ更新されること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 通知回数が同じ場合に、wait_flow が timeout まで待って戻ることの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, wait_flow_waits_until_timeout_when_generation_is_same)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    uint64_t generation = 0U; // [状態] - 通知を受けていないキューと、現在値と同じ generation=0 を用意する。

    // Pre-Assert

    // Act
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    potr_internal_send_queue_wait_flow(
        &q, &generation,
        SpanMs(
            50)); // [手順] - generation=0 と timeout=50 [ms] を指定して potr_internal_send_queue_wait_flow() を呼び出す。
    long long elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

    // Assert
    EXPECT_GE(elapsed_ms, 30); // [確認_正常系] - 30 ms 以上待ってから戻ること。
    EXPECT_EQ(0U, generation); // [確認_正常系] - 通知がないため generation が 0 のままであること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 待機中の wake_flow で、wait_flow が timeout を待たずに戻ることの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, wait_flow_returns_when_wake_flow_is_called)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    uint64_t generation = 0U;
    long long elapsed_ms = -1;
    std::thread waiter(
        [&]()
        {
            std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
            potr_internal_send_queue_wait_flow(&q, &generation, SpanMs(5000));
            elapsed_ms =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        }); // [状態] - 別スレッドで generation=0、timeout_ms=5000 の potr_internal_send_queue_wait_flow() を呼び出して待たせる。

    // Pre-Assert

    // Act
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    potr_internal_send_queue_wake_flow(&q); // [手順] - 待機中に potr_internal_send_queue_wake_flow() を呼び出す。
    waiter.join();

    // Assert
    EXPECT_GE(elapsed_ms, 0);    // [確認_正常系] - 待機スレッドが戻っていること。
    EXPECT_LT(elapsed_ms, 3000); // [確認_正常系] - timeout_ms を待たずに戻ること。
    EXPECT_EQ(1U, generation);   // [確認_正常系] - generation が 1 増えていること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 満杯のキューで待機中断理由が設定されている場合に、push が空き不足より先に原因コードを返すことの確認
// (送信 API は、断片が 1 つのメッセージで check_space を省き push だけを呼ぶため、check_space と同じ優先順位であることを確かめる)
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, push_returns_failure_before_full)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    size_t i;

    for (i = 0; i < 4; i++)
    {
        // [状態] - depth=4 のキューに 4 件を積んで満杯にする。
        // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    }
    q.failure = POTR_ERR_IO; // [状態] - 待機中断理由 failure に POTR_ERR_IO を設定する。

    // Pre-Assert

    // Act
    int actual_push = potr_internal_send_queue_push(
        &q, 0, 0, payload,
        sizeof(
            payload)); // [手順] - 満杯で待機中断理由が設定されたキューへ potr_internal_send_queue_push() を呼び出す。
    int actual_check = potr_internal_send_queue_check_space(
        &q, 1); // [手順] - 同じキューへ 1 件を指定して potr_internal_send_queue_check_space() を呼び出す。

    // Assert
    // [確認_異常系] - push の戻り値が待機中断理由の原因コード POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, actual_push);
    // [確認_異常系] - check_space の戻り値も POTR_ERR_IO であり、同じ優先順位であること。
    EXPECT_EQ(POTR_ERR_IO, actual_check);
    EXPECT_EQ(4U, q.count); // [確認_異常系] - キューの件数が 4 のままであること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 送り終えていないエントリの数が、取り出したエントリと保留したエントリも含むことの確認
TEST_F(potrSendQueueTest, count_unsent_includes_inflight_and_deferred_entries)
{
    // Arrange
    // [サブ手順参照 名前=potrSendQueueTest.SetUp]
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    potr_internal_payload_elem elem;
    for (int i = 0; i < 3; i++)
    {
        // [状態確認] - 3 件の登録に成功すること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
    }

    // Pre-Assert

    // Act
    const size_t actual_queued = potr_internal_send_queue_count_unsent(&q); // [手順] - 3 件を登録した後に調べる。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&q, &elem));        // [状態確認] - 1 件目を取り出せること。
    (void)potr_internal_send_queue_defer(&q);
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&q, &elem)); // [状態確認] - 2 件目を取り出せること。
    const size_t actual_taken =
        potr_internal_send_queue_count_unsent(&q); // [手順] - 1 件を保留し、1 件を取り出した後に調べる。
    potr_internal_send_queue_complete(&q);
    const size_t actual_completed =
        potr_internal_send_queue_count_unsent(&q); // [手順] - 取り出した 1 件を完了した後に調べる。

    // Assert
    EXPECT_EQ(3U, actual_queued);    // [確認_正常系] - actual_queued が 3 であること。
    EXPECT_EQ(3U, actual_taken);     // [確認_正常系] - actual_taken が 3 のままであること。
    EXPECT_EQ(2U, actual_completed); // [確認_正常系] - actual_completed が 2 であること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 送信の完了していないエントリの有無が、登録、取り出し、完了のそれぞれの後に正しく返ることの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, has_unsent_covers_queued_and_inflight_entries)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    potr_internal_payload_elem elem;
    potr_internal_send_queue uninitialized; // [状態] - 未初期化 (全項目が 0) の送信キューを用意する。
    memset(&uninitialized, 0, sizeof(uninitialized));

    // Pre-Assert

    // Act
    int actual_uninitialized =
        potr_internal_send_queue_has_unsent(&uninitialized);    // [手順] - 未初期化のキューについて調べる。
    int actual_empty = potr_internal_send_queue_has_unsent(&q); // [手順] - 空のキューについて調べる。
    int push_ret = potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload));
    int actual_queued = potr_internal_send_queue_has_unsent(&q); // [手順] - 1 件を登録した後に調べる。
    int pop_ret = potr_internal_send_queue_try_pop(&q, &elem);
    int actual_inflight = potr_internal_send_queue_has_unsent(&q); // [手順] - 1 件を取り出した後に調べる。
    potr_internal_send_queue_complete(&q);
    int actual_completed = potr_internal_send_queue_has_unsent(&q); // [手順] - 取り出した 1 件を完了した後に調べる。

    // Assert
    EXPECT_EQ(0, actual_uninitialized); // [確認_正常系] - 未初期化のキューでは 0 であること。
    EXPECT_EQ(0, actual_empty);         // [確認_正常系] - 空のキューでは 0 であること。
    EXPECT_EQ(POTR_OK, push_ret);  // [確認_正常系] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    EXPECT_EQ(1, actual_queued);   // [確認_正常系] - 登録の後は 1 であること。
    EXPECT_EQ(POTR_OK, pop_ret);   // [確認_正常系] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
    EXPECT_EQ(1, actual_inflight); // [確認_正常系] - 取り出した後、完了する前は 1 であること。
    EXPECT_EQ(0, actual_completed); // [確認_正常系] - 完了の後は 0 であること。
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]

// 取り出した後に送信できなかったエントリを、送信の中断後の失敗だけ「送信されずに残った」と数えることの確認
// [サブ手順参照 名前=potrSendQueueTest.SetUp]
TEST_F(potrSendQueueTest, has_unsent_counts_only_failures_after_abort)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    potr_internal_payload_elem elem;
    for (int i = 0; i < 3; ++i)
    {
        // [状態] - 3 件を登録し、すべて取り出して送信中にする。
        // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q, 0, 0, payload, sizeof(payload)));
        // [状態確認] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&q, &elem));
    }

    // Pre-Assert

    // Act
    potr_internal_send_queue_complete_failed(&q,
                                             POTR_ERR_DISCONNECTED); // [手順] - 中断の前に、1 件目を失敗で完了する。
    uint64_t actual_before_abort = q.aborted_count;
    q.failure = POTR_ERR_IO;               // [手順] - 待機中断理由 failure に POTR_ERR_IO を設定する。
    potr_internal_send_queue_complete(&q); // [手順] - 2 件目を成功で完了する。
    uint64_t actual_after_success = q.aborted_count;
    potr_internal_send_queue_complete_failed(&q, POTR_ERR_IO);   // [手順] - 3 件目を失敗で完了する。
    int actual_unsent = potr_internal_send_queue_has_unsent(&q); // [手順] - 残ったエントリの有無を調べる。

    // Assert
    EXPECT_EQ(0U, actual_before_abort);  // [確認_正常系] - 中断の前の失敗を数えないこと。
    EXPECT_EQ(0U, actual_after_success); // [確認_正常系] - 中断の後でも、成功を数えないこと。
    EXPECT_EQ(0U, q.count + q.inflight); // [確認_正常系] - キューと送信中のエントリがないこと。
    // [確認_異常系] - potr_internal_send_queue_has_unsent() の戻り値が 1 であること。(中断の後の失敗を数えることの確認)
    EXPECT_EQ(1, actual_unsent);
}
// [サブ手順参照 名前=potrSendQueueTest.TearDown]
