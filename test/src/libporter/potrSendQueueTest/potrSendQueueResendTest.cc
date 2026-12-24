#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>

#include <porter/infra/potr_send_queue.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>

#include <chrono>
#include <cstdint>
#include <future>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

namespace
{

/** 要求が届かない場合に、待つスレッドの終わりをあきらめるまでの時間です。 */
constexpr std::chrono::seconds kGiveUp(10);

} // namespace

/** 容量が 8 件で、1 件が 16 バイトまでの送信キューを用意します。 */
class potrSendQueueResendTest : public Test
{
  protected:
    // [サブ手順 名前=potrSendQueueResendTest.SetUp]
    void SetUp() override
    {
        // [状態] - 容量が 8 件の送信キューを用意する。
        // [状態確認] - potr_internal_send_queue_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_init(&q_, 8, 16));
    }
    // [サブ手順終了]

    void TearDown() override
    {
        potr_internal_send_queue_dispose(&q_);
    }

    /* 排出の完了を 20 ミリ秒だけ待った結果を返す。 */
    int WaitDrainedBriefly()
    {
        cplat_monotonic_time deadline = {0, 0};
        cplat_timespan span = {0, 20000000};

        (void)cplat_monotonic_time_now(&deadline);
        (void)cplat_monotonic_time_add_timespan(&deadline, &span, &deadline);

        return potr_internal_send_queue_wait_drained_until(&q_, deadline);
    }

    /*
     * 待機中断理由を設定し、待つスレッドをすべて起こす。失敗した場合に、テストが終わらなくなるのを防ぐために使う。
     * テストのビルド定義に potr_send_queue_abort.c を取り込んでいないため、直接設定する。
     */
    void StopWaiting()
    {
        cplat_local_lock_lock(q_.mutex, cplat_timespan_infinity());
        q_.failure = POTR_ERR_CANCELED;
        cplat_condvar_broadcast(q_.not_empty);
        cplat_condvar_broadcast(q_.drained);
        cplat_condvar_broadcast(q_.flow_changed);
        cplat_local_lock_unlock(q_.mutex);
    }

    NiceMock<Mock_cplat> mock_cplat_;
    potr_internal_send_queue q_ = {};
    cplat_atomic_i32 running_ = CPLAT_ATOMIC_INIT(1);
    int pad_ = 0;
};

// 再送の要求がある間は、登録済みのエントリより先に再送を処理させることの確認
TEST_F(potrSendQueueResendTest, pop_yields_to_resend_request)
{
    // Arrange
    // [サブ手順参照 名前=potrSendQueueResendTest.SetUp]
    const uint8_t payload[4] = {0x01, 0x02, 0x03, 0x04};
    potr_internal_payload_elem elem = {};
    // [状態] - エントリを 2 件登録しておく。
    // [状態確認] - 1 件目の potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q_, 0, 0, payload, sizeof(payload)));
    // [状態確認] - 2 件目の potr_internal_send_queue_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q_, 0, 0, payload, sizeof(payload)));

    // Pre-Assert

    // Act
    const int taken_before = potr_internal_send_queue_take_resend(&q_); // [手順] - 要求する前に要求を受け取る。
    potr_internal_send_queue_request_resend(&q_);                       // [手順] - 再送を 2 回要求する。
    potr_internal_send_queue_request_resend(&q_);
    const int pop_requested = potr_internal_send_queue_pop(&q_, &elem, &running_); // [手順] - 取り出しを試みる。
    const size_t count_requested = q_.count;
    const int taken_first = potr_internal_send_queue_take_resend(&q_);            // [手順] - 要求を受け取る。
    const int taken_second = potr_internal_send_queue_take_resend(&q_);           // [手順] - もう一度、要求を受け取る。
    potr_internal_send_queue_finish_resend(&q_);                                  // [手順] - 処理を終える。
    const int pop_finished = potr_internal_send_queue_pop(&q_, &elem, &running_); // [手順] - もう一度、取り出す。

    // Assert
    EXPECT_EQ(
        0, taken_before); // [確認_正常系] - 要求の前の potr_internal_send_queue_take_resend() の戻り値が 0 であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT,
              pop_requested);       // [確認_正常系] - 要求中の取り出しの戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(2U, count_requested); // [確認_正常系] - count_requested が 2 であること。(取り出していないことの確認)
    EXPECT_EQ(1, taken_first);      // [確認_正常系] - 1 回目の受け取りの戻り値が 1 であること。
    EXPECT_EQ(0, taken_second); // [確認_正常系] - 2 回目の受け取りの戻り値が 0 であること。(件数を持たないことの確認)
    EXPECT_EQ(POTR_OK, pop_finished); // [確認_正常系] - 処理を終えた後の取り出しの戻り値が POTR_OK であること。
}

namespace
{

/** 送信スレッドの待ち方です。 */
enum class WaitKind
{
    kPop,
    kPeekTimed,
    kFlow
};

struct WakeParam
{
    const char *name;
    WaitKind kind;
    int pad;
};

void PrintTo(const WakeParam &, std::ostream *);
void PrintTo(const WakeParam &p, std::ostream *os)
{
    *os << "name: " << p.name;
}

} // namespace

class potrSendQueueResendWakeTest : public potrSendQueueResendTest, public WithParamInterface<WakeParam>
{
};

// 送信スレッドがどの待ち方をしている場合も、再送の要求で待機が解けることの確認
TEST_P(potrSendQueueResendWakeTest, request_wakes_waiting_thread)
{
    // Arrange
    // [サブ手順参照 名前=potrSendQueueResendTest.SetUp 回数=PARAM]
    const WakeParam &param = GetParam();
    // [状態] - 別のスレッドで、空のキューに対して param.kind の待ち方で 60 秒まで待つ。
    std::future<int> waiting = std::async(std::launch::async,
                                          [this, &param]()
                                          {
                                              potr_internal_payload_elem elem = {};
                                              const cplat_timespan timeout = {60, 0};
                                              uint64_t generation = 0U;

                                              if (param.kind == WaitKind::kPop)
                                              {
                                                  return potr_internal_send_queue_pop(&q_, &elem, &running_);
                                              }
                                              if (param.kind == WaitKind::kPeekTimed)
                                              {
                                                  return potr_internal_send_queue_peek_timed(&q_, &elem, timeout);
                                              }

                                              potr_internal_send_queue_wait_flow(&q_, &generation, timeout);
                                              return POTR_ERR_TIMEOUT;
                                          });
    const std::future_status before = waiting.wait_for(std::chrono::milliseconds(50));

    // Pre-Assert

    // Act
    potr_internal_send_queue_request_resend(&q_);               // [手順] - 再送を要求する。
    const std::future_status after = waiting.wait_for(kGiveUp); // [手順] - 待つスレッドが戻るまで待機する。
    if (after != std::future_status::ready)
    {
        cplat_atomic_store_i32(&running_, 0, CPLAT_MEMORY_ORDER_RELEASE);
        StopWaiting();
    }
    const int wait_ret = waiting.get();

    // Assert
    EXPECT_EQ(std::future_status::timeout,
              before); // [確認_正常系] - before が timeout であること。(要求の前は待っていることの確認)
    EXPECT_EQ(std::future_status::ready, after); // [確認_正常系] - after が ready であること。
    // [確認_正常系] - wait_ret が POTR_ERR_TIMEOUT であること。(エントリを取り出さずに戻ったことの確認)
    EXPECT_EQ(POTR_ERR_TIMEOUT, wait_ret);
}

INSTANTIATE_TEST_SUITE_P(Waits, potrSendQueueResendWakeTest,
                         Values(WakeParam{"pop", WaitKind::kPop, 0}, WakeParam{"peek_timed", WaitKind::kPeekTimed, 0},
                                WakeParam{"wait_flow", WaitKind::kFlow, 0}),
                         [](const TestParamInfo<WakeParam> &param_info) { return std::string(param_info.param.name); });

// 待ち始める前に再送の要求が届いていた場合は、待たずに戻ることの確認
TEST_F(potrSendQueueResendTest, peek_timed_does_not_wait_after_request)
{
    // Arrange
    // [サブ手順参照 名前=potrSendQueueResendTest.SetUp]
    const cplat_timespan timeout = {0, 1000000};
    potr_internal_payload_elem elem = {};
    potr_internal_send_queue_request_resend(&q_); // [状態] - 空のキューに、再送を要求しておく。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_condvar_wait() が呼び出されないこと。
    EXPECT_CALL(mock_cplat_, cplat_condvar_wait(_, _, _)).Times(0);

    // Act
    // [手順] - 1 ミリ秒の待ち時間を指定して potr_internal_send_queue_peek_timed() を呼び出す。
    const int actual_ret = potr_internal_send_queue_peek_timed(&q_, &elem, timeout);

    // Assert
    EXPECT_EQ(POTR_ERR_TIMEOUT, actual_ret); // [確認_正常系] - 戻り値が POTR_ERR_TIMEOUT であること。
}

// 再送の要求が残っている間は、排出の完了としないことの確認
TEST_F(potrSendQueueResendTest, resend_request_blocks_drained)
{
    // Arrange
    // [サブ手順参照 名前=potrSendQueueResendTest.SetUp]

    // Pre-Assert

    // Act
    const int empty_ret = WaitDrainedBriefly();   // [手順] - 何もないキューで、排出の完了を待つ。
    potr_internal_send_queue_request_resend(&q_); // [手順] - 再送を要求し、排出の完了を待つ。
    const int requested_ret = WaitDrainedBriefly();
    const int taken = potr_internal_send_queue_take_resend(&q_); // [手順] - 要求を受け取り、排出の完了を待つ。
    const int active_ret = WaitDrainedBriefly();
    potr_internal_send_queue_request_resend(&q_); // [手順] - 処理している間に、次の再送を要求する。
    potr_internal_send_queue_finish_resend(&q_);  // [手順] - 1 回目の処理を終え、排出の完了を待つ。
    const int next_ret = WaitDrainedBriefly();
    const int taken_next = potr_internal_send_queue_take_resend(&q_); // [手順] - 次の要求を受け取る。
    std::future<void> waiting =
        std::async(std::launch::async, [this]() { potr_internal_send_queue_wait_drained(&q_); });
    const std::future_status before = waiting.wait_for(std::chrono::milliseconds(50));
    potr_internal_send_queue_finish_resend(&q_); // [手順] - 別のスレッドが排出の完了を待つ間に、2 回目の処理を終える。
    const std::future_status after = waiting.wait_for(kGiveUp);
    if (after != std::future_status::ready)
    {
        StopWaiting();
    }
    waiting.get();

    // Assert
    EXPECT_EQ(POTR_OK, empty_ret); // [確認_正常系] - 何もない場合の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT,
              requested_ret);                // [確認_正常系] - 要求がある場合の戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(1, taken);                     // [確認_正常系] - 1 回目の受け取りの戻り値が 1 であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, active_ret); // [確認_正常系] - 処理している間の戻り値が POTR_ERR_TIMEOUT であること。
    // [確認_正常系] - 次の要求が残る場合の戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, next_ret);
    EXPECT_EQ(1, taken_next); // [確認_正常系] - 次の要求の受け取りの戻り値が 1 であること。
    // [確認_正常系] - before が timeout であること。(2 回目の処理を終えるまで待つことの確認)
    EXPECT_EQ(std::future_status::timeout, before);
    EXPECT_EQ(std::future_status::ready, after); // [確認_正常系] - after が ready であること。
}

// 待機を繰り返す呼び出し元が、待機中断理由を確かめられることの確認
// (テストのビルド定義に potr_send_queue_abort.c を取り込んでいないため、failure を直接設定する)
TEST_F(potrSendQueueResendTest, failure_is_readable)
{
    // Arrange
    // [サブ手順参照 名前=potrSendQueueResendTest.SetUp]

    // Pre-Assert

    // Act
    // [手順] - failure を設定する前に potr_internal_send_queue_get_failure() を呼び出す。
    const int before = potr_internal_send_queue_get_failure(&q_);
    q_.failure = POTR_ERR_TIMEOUT; // [手順] - 待機中断理由 failure に POTR_ERR_TIMEOUT を設定する。
    // [手順] - failure を設定した後に potr_internal_send_queue_get_failure() を呼び出す。
    const int after = potr_internal_send_queue_get_failure(&q_);

    // Assert
    EXPECT_EQ(POTR_OK, before);         // [確認_正常系] - 設定する前の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, after); // [確認_異常系] - 設定した後の戻り値が POTR_ERR_TIMEOUT であること。
}

namespace
{

/** 送信キューに登録するエントリです。 */
struct QueuedEntry
{
    potr_peer_id peer_id;
    uint64_t epoch;
    uint16_t flags;
    uint16_t size;
    uint32_t pad;
};

/** 取り出し済みの 1 件、後続のエントリ、上限の組と、求める長さです。 */
struct MeasureParam
{
    const char *name;
    QueuedEntry first;
    std::vector<QueuedEntry> queued;
    size_t offset;
    size_t packed_limit;
    size_t expected;
    int match_peer;
    int pad;
};

constexpr uint16_t kMore = POTR_FLAG_MORE_FRAG;
constexpr uint16_t kCont = POTR_FLAG_CONTINUATION;
constexpr uint16_t kMiddle = POTR_FLAG_MORE_FRAG | POTR_FLAG_CONTINUATION;

void PrintTo(const MeasureParam &, std::ostream *);
void PrintTo(const MeasureParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", first: " << p.first.size << ", offset: " << p.offset
        << ", queued: " << p.queued.size() << ", limit: " << p.packed_limit << ", expected: " << p.expected;
}

} // namespace

class potrSendQueueMeasureTest : public potrSendQueueResendTest, public WithParamInterface<MeasureParam>
{
};

// 次に送るパケットの長さを、送信スレッドが詰める規則のとおりに求め、エントリを取り出さないことの確認
TEST_P(potrSendQueueMeasureTest, measures_packed_length)
{
    // Arrange
    // [サブ手順参照 名前=potrSendQueueResendTest.SetUp 回数=PARAM]
    const MeasureParam &param = GetParam();
    const uint8_t payload[16] = {};
    potr_internal_payload_elem elem = {};
    potr_internal_payload_elem first = {};
    for (int i = 0; i < 7; i++)
    {
        // [状態] - 7 件を登録して取り出し、後続のエントリが領域の末尾をまたぐようにする。
        // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&q_, 0, 0, payload, 1U));
        // [状態確認] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&q_, &elem));
        potr_internal_send_queue_complete(&q_);
    }
    for (const QueuedEntry &entry : param.queued)
    {
        // [状態] - param.queued のエントリを登録する。
        // [状態確認] - potr_internal_send_queue_push_wait_epoch() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push_wait_epoch(&q_, entry.peer_id, entry.epoch, entry.flags,
                                                                    payload, entry.size, &running_));
    }
    first.peer_id = param.first.peer_id;
    first.peer_drop_epoch = param.first.epoch;
    first.flags = param.first.flags;
    first.payload_size = param.first.size; // [状態] - 取り出し済みの 1 件を param.first とする。

    // Pre-Assert

    // Act
    // [手順] - param の各値を指定して potr_internal_send_queue_measure_packet() を呼び出す。
    const size_t actual =
        potr_internal_send_queue_measure_packet(&q_, &first, param.offset, param.match_peer, param.packed_limit);

    // Assert
    EXPECT_EQ(param.expected, actual);        // [確認_正常系] - actual が param.expected と一致すること。
    EXPECT_EQ(param.queued.size(), q_.count); // [確認_正常系] - q_.count が param.queued.size() と一致すること。
}

/* エレメントのヘッダーは 6 バイトである。期待する長さは、エントリごとの「6 + データの長さ」の和になる。 */
INSTANTIATE_TEST_SUITE_P(
    Entries, potrSendQueueMeasureTest,
    Values(MeasureParam{"single", {0U, 0U, 0U, 10U, 0U}, {}, 0U, 64U, 16U, 0, 0},
           MeasureParam{"single_exactly_fits", {0U, 0U, 0U, 14U, 0U}, {}, 0U, 20U, 20U, 0, 0},
           MeasureParam{"single_over_limit", {0U, 0U, 0U, 16U, 0U}, {{0U, 0U, 0U, 1U, 0U}}, 0U, 20U, 20U, 0, 0},
           MeasureParam{"rest_of_single", {0U, 0U, 0U, 16U, 0U}, {}, 14U, 64U, 8U, 0, 0},
           MeasureParam{"packs_following_messages",
                        {0U, 0U, 0U, 4U, 0U},
                        {{0U, 0U, 0U, 5U, 0U}, {0U, 0U, 0U, 6U, 0U}},
                        0U,
                        33U,
                        33U,
                        0,
                        0},
           MeasureParam{"does_not_split_following_message",
                        {0U, 0U, 0U, 4U, 0U},
                        {{0U, 0U, 0U, 5U, 0U}, {0U, 0U, 0U, 6U, 0U}},
                        0U,
                        32U,
                        21U,
                        0,
                        0},
           MeasureParam{"stops_at_fragmented_message",
                        {0U, 0U, 0U, 4U, 0U},
                        {{0U, 0U, kMore, 5U, 0U}, {0U, 0U, kCont, 1U, 0U}},
                        0U,
                        64U,
                        10U,
                        0,
                        0},
           MeasureParam{"fragment_continues_into_next_message",
                        {0U, 0U, kMore, 4U, 0U},
                        {{0U, 0U, kMiddle, 5U, 0U}, {0U, 0U, kCont, 6U, 0U}, {0U, 0U, 0U, 3U, 0U}},
                        0U,
                        64U,
                        42U,
                        0,
                        0},
           MeasureParam{"fragment_is_split_at_limit",
                        {0U, 0U, kMore, 4U, 0U},
                        {{0U, 0U, kMiddle, 5U, 0U}, {0U, 0U, kCont, 6U, 0U}},
                        0U,
                        30U,
                        30U,
                        0,
                        0},
           MeasureParam{"no_room_for_next_fragment",
                        {0U, 0U, kMore, 4U, 0U},
                        {{0U, 0U, kMiddle, 5U, 0U}, {0U, 0U, kCont, 6U, 0U}},
                        0U,
                        27U,
                        21U,
                        0,
                        0},
           MeasureParam{"next_fragment_has_not_arrived", {0U, 0U, kMore, 4U, 0U}, {}, 0U, 64U, 10U, 0, 0},
           MeasureParam{"next_is_another_message", {0U, 0U, kMore, 4U, 0U}, {{0U, 0U, 0U, 5U, 0U}}, 0U, 64U, 10U, 0, 0},
           MeasureParam{"stops_at_other_peer",
                        {1U, 0U, 0U, 4U, 0U},
                        {{1U, 0U, 0U, 5U, 0U}, {2U, 0U, 0U, 6U, 0U}, {1U, 0U, 0U, 7U, 0U}},
                        0U,
                        64U,
                        21U,
                        1,
                        0},
           MeasureParam{"stops_at_other_epoch",
                        {1U, 3U, 0U, 4U, 0U},
                        {{1U, 3U, 0U, 5U, 0U}, {1U, 4U, 0U, 6U, 0U}},
                        0U,
                        64U,
                        21U,
                        1,
                        0},
           MeasureParam{"ignores_peer_when_not_matching",
                        {0U, 0U, 0U, 4U, 0U},
                        {{1U, 0U, 0U, 5U, 0U}, {2U, 0U, 0U, 6U, 0U}},
                        0U,
                        64U,
                        33U,
                        0,
                        0}),
    [](const TestParamInfo<MeasureParam> &param_info) { return std::string(param_info.param.name); });
