#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>

#include <porter/infra/potr_send_limiter.h>
#include <porter/porter_result.h>

#include <cstdint>
#include <ostream>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

namespace
{

constexpr int64_t kNanosecondsPerSecond = 1000000000;

/** 送った時刻と長さの組です。 */
struct SentRecord
{
    int64_t at_ns;
    uint64_t size;
};

} // namespace

/** 残量の状態と、テストが進める時計を持ちます。 */
class potrSendLimiterTest : public Test
{
  protected:
    // [サブ手順 名前=potrSendLimiterTest.SetUp]
    void SetUp() override
    {
        // [状態] - cplat_monotonic_time_now() から、テストが進める時刻と clock_result_ を返すように既定動作を設定する。
        ON_CALL(mock_cplat_, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    if (clock_result_ == CPLAT_OK)
                    {
                        *out = now_;
                    }

                    return clock_result_;
                });
    }
    // [サブ手順終了]

    void TearDown() override
    {
        potr_internal_send_limiter_dispose(&limiter_);
    }

    /* 時計を進める。 */
    void Advance(int64_t seconds, int64_t nanoseconds)
    {
        const int64_t total = now_.tv_nsec + nanoseconds;

        now_.tv_sec += seconds + total / kNanosecondsPerSecond;
        now_.tv_nsec = total % kNanosecondsPerSecond;
    }

    NiceMock<Mock_cplat> mock_cplat_;
    potr_internal_send_limiter limiter_ = {};
    cplat_monotonic_time now_ = {1000, 0};
    int clock_result_ = CPLAT_OK;
    int pad_ = 0;
};

// 始めた直後は、集中許容量まで待たずに送れることの確認
TEST_F(potrSendLimiterTest, starts_full)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp]
    size_t available_full = 0U;
    size_t available_empty = 1U;
    cplat_timespan wait_full = {1, 1};
    cplat_timespan wait_empty = {0, 0};

    // Pre-Assert

    // Act
    // [手順] - 8,000 bit/s と集中許容量 2,944 バイトを指定して potr_internal_send_limiter_init() を呼び出す。
    const int init_ret = potr_internal_send_limiter_init(&limiter_, 8000U, 2944U);

    // [手順] - 時刻を進めずに、2,944 バイトを指定して potr_internal_send_limiter_check() を呼び出す。
    const int full_ret = potr_internal_send_limiter_check(&limiter_, 2944U, &available_full, &wait_full);

    // [手順] - 2,944 バイトを指定して potr_internal_send_limiter_consume() を呼び出す。
    const int consume_ret = potr_internal_send_limiter_consume(&limiter_, 2944U);

    // [手順] - 時刻を進めずに、1 バイトを指定して potr_internal_send_limiter_check() を呼び出す。
    const int empty_ret = potr_internal_send_limiter_check(&limiter_, 1U, &available_empty, &wait_empty);

    // Assert
    EXPECT_EQ(POTR_OK, init_ret); // [確認_正常系] - potr_internal_send_limiter_init() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, full_ret); // [確認_正常系] - 1 回目の確かめる操作の戻り値が POTR_OK であること。
    EXPECT_EQ(2944U, available_full); // [確認_正常系] - available_full が 2944 であること。
    EXPECT_EQ(0, wait_full.tv_sec);   // [確認_正常系] - wait_full.tv_sec が 0 であること。
    EXPECT_EQ(0, wait_full.tv_nsec);  // [確認_正常系] - wait_full.tv_nsec が 0 であること。
    EXPECT_EQ(POTR_OK, consume_ret);  // [確認_正常系] - 差し引く操作の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, empty_ret);    // [確認_正常系] - 2 回目の確かめる操作の戻り値が POTR_OK であること。
    EXPECT_EQ(0U, available_empty);   // [確認_正常系] - available_empty が 0 であること。
    EXPECT_EQ(0, wait_empty.tv_sec);  // [確認_正常系] - wait_empty.tv_sec が 0 であること。

    // [確認_正常系] - wait_empty.tv_nsec が 1000000 であること。(8 ビットがたまるまでの時間であることの確認)
    EXPECT_EQ(1000000, wait_empty.tv_nsec);
}

// 受け付けない値では始めず、資源を残さないことの確認
TEST_F(potrSendLimiterTest, init_rejects_invalid_values)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp]

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_local_lock_create() が呼び出されないこと。
    EXPECT_CALL(mock_cplat_, cplat_local_lock_create(_)).Times(0);

    // Act
    // [手順] - limiter に nullptr を指定して potr_internal_send_limiter_init() を呼び出す。
    const int null_ret = potr_internal_send_limiter_init(nullptr, 8000U, 1472U);

    // [手順] - 速度に 0 を指定して potr_internal_send_limiter_init() を呼び出す。
    const int zero_rate_ret = potr_internal_send_limiter_init(&limiter_, 0U, 1472U);

    // [手順] - 速度に上限を 1 超える値を指定して potr_internal_send_limiter_init() を呼び出す。
    const int over_rate_ret = potr_internal_send_limiter_init(&limiter_, POTR_INTERNAL_SEND_RATE_MAX + 1U, 1472U);

    // [手順] - 集中許容量に 0 を指定して potr_internal_send_limiter_init() を呼び出す。
    const int zero_burst_ret = potr_internal_send_limiter_init(&limiter_, 8000U, 0U);
    potr_internal_send_limiter_dispose(&limiter_); // [手順] - 失敗した状態を破棄する。
    potr_internal_send_limiter_dispose(nullptr);   // [手順] - nullptr を指定して破棄する。

    // Assert
    // [確認_異常系] - limiter が nullptr の場合の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_ret);

    // [確認_異常系] - 速度が 0 の場合の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, zero_rate_ret);

    // [確認_異常系] - 速度が上限を超える場合の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, over_rate_ret);

    // [確認_異常系] - 集中許容量が 0 の場合の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, zero_burst_ret);
    EXPECT_EQ(nullptr, limiter_.mutex); // [確認_異常系] - limiter_.mutex が nullptr であること。
}

// 時計とロックを用意できない場合に、理由を区別して返し、資源を残さないことの確認
TEST_F(potrSendLimiterTest, init_reports_resource_failure)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp]
    clock_result_ = CPLAT_ERR_UNKNOWN; // [状態] - 時計の取得を失敗させる。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_local_lock_create() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_local_lock_create() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat_, cplat_local_lock_create(_)).WillOnce(Return(CPLAT_ERR_UNKNOWN));

    // Act
    // [手順] - 時計を取得できない状態で potr_internal_send_limiter_init() を呼び出す。
    const int clock_ret = potr_internal_send_limiter_init(&limiter_, 8000U, 1472U);
    clock_result_ = CPLAT_OK; // [手順] - 時計を元に戻す。

    // [手順] - ロックを生成できない状態で potr_internal_send_limiter_init() を呼び出す。
    const int lock_ret = potr_internal_send_limiter_init(&limiter_, 8000U, 1472U);

    // Assert
    // [確認_異常系] - 時計を取得できない場合の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, clock_ret);

    // [確認_異常系] - ロックを生成できない場合の戻り値が POTR_ERR_UNKNOWN であること。
    EXPECT_EQ(POTR_ERR_UNKNOWN, lock_ret);
    EXPECT_EQ(nullptr, limiter_.mutex); // [確認_異常系] - limiter_.mutex が nullptr であること。
}

// 不正な引数と、集中許容量を超える長さでは、出力先を変えずに失敗を返すことの確認
TEST_F(potrSendLimiterTest, check_rejects_invalid_arguments)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp]
    size_t available = 77U;
    cplat_timespan wait = {5, 6};

    // [状態] - 集中許容量を 1,472 バイトとする。
    // [状態確認] - potr_internal_send_limiter_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_init(&limiter_, 8000U, 1472U));

    // Pre-Assert

    // Act
    // [手順] - limiter、available_out、wait_out のそれぞれに nullptr を指定して potr_internal_send_limiter_check() を呼び出す。
    const int null_limiter_ret = potr_internal_send_limiter_check(nullptr, 1U, &available, &wait);
    const int null_available_ret = potr_internal_send_limiter_check(&limiter_, 1U, nullptr, &wait);
    const int null_wait_ret = potr_internal_send_limiter_check(&limiter_, 1U, &available, nullptr);

    // [手順] - 集中許容量を 1 バイト超える長さを指定して potr_internal_send_limiter_check() を呼び出す。
    const int over_ret = potr_internal_send_limiter_check(&limiter_, 1473U, &available, &wait);

    // [手順] - limiter に nullptr を指定して potr_internal_send_limiter_consume() を呼び出す。
    const int null_consume_ret = potr_internal_send_limiter_consume(nullptr, 1U);

    // Assert
    // [確認_異常系] - limiter が nullptr の場合の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_limiter_ret);

    // [確認_異常系] - available_out が nullptr の場合の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_available_ret);

    // [確認_異常系] - wait_out が nullptr の場合の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_wait_ret);

    // [確認_異常系] - 集中許容量を超える場合の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, over_ret);

    // [確認_異常系] - limiter が nullptr の場合の差し引く操作の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_consume_ret);
    EXPECT_EQ(77U, available);  // [確認_異常系] - available が 77 であること。(出力先を変えないことの確認)
    EXPECT_EQ(5, wait.tv_sec);  // [確認_異常系] - wait.tv_sec が 5 であること。(出力先を変えないことの確認)
    EXPECT_EQ(6, wait.tv_nsec); // [確認_異常系] - wait.tv_nsec が 6 であること。(出力先を変えないことの確認)
}

namespace
{

/** 速度と長さから決まる待ち時間です。 */
struct WaitParam
{
    const char *name;
    uint64_t rate;
    int64_t expected_sec;
    int64_t expected_nsec;
    uint32_t size;
    uint32_t pad;
};

void PrintTo(const WaitParam &, std::ostream *);
void PrintTo(const WaitParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", rate: " << p.rate << ", size: " << p.size << ", wait: " << p.expected_sec << " s + "
        << p.expected_nsec << " ns";
}

} // namespace

class potrSendLimiterWaitTest : public potrSendLimiterTest, public WithParamInterface<WaitParam>
{
};

// 残量が 0 のときに返す時間が、必要な量がたまる最短の時間であることの確認
TEST_P(potrSendLimiterWaitTest, wait_is_the_shortest_time)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp 回数=PARAM]
    const WaitParam &param = GetParam();
    size_t available = 0U;
    cplat_timespan first = {0, 0};
    cplat_timespan before = {0, 0};
    cplat_timespan after = {1, 1};

    // [状態] - 速度を param.rate、集中許容量を param.size とする。
    // [状態確認] - potr_internal_send_limiter_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_init(&limiter_, param.rate, param.size));

    // [状態] - 集中許容量をすべて差し引き、残量を 0 にする。
    // [状態確認] - potr_internal_send_limiter_consume() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_consume(&limiter_, param.size));

    // Pre-Assert

    // Act
    // [手順] - param.size を指定して potr_internal_send_limiter_check() を呼び出す。
    const int first_ret = potr_internal_send_limiter_check(&limiter_, param.size, &available, &first);

    // [手順] - 返された時間より 1 ナノ秒短く進める。
    Advance(first.tv_sec - 1, first.tv_nsec + kNanosecondsPerSecond - 1);
    const int before_ret = potr_internal_send_limiter_check(&limiter_, param.size, &available, &before);
    Advance(0, 1); // [手順] - さらに 1 ナノ秒進める。
    const int after_ret = potr_internal_send_limiter_check(&limiter_, param.size, &available, &after);

    // Assert
    EXPECT_EQ(POTR_OK, first_ret);               // [確認_正常系] - 1 回目の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, before_ret);              // [確認_正常系] - 2 回目の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, after_ret);               // [確認_正常系] - 3 回目の戻り値が POTR_OK であること。
    EXPECT_EQ(param.expected_sec, first.tv_sec); // [確認_正常系] - first.tv_sec が param.expected_sec と一致すること。

    // [確認_正常系] - first.tv_nsec が param.expected_nsec と一致すること。
    EXPECT_EQ(param.expected_nsec, first.tv_nsec);

    // [確認_正常系] - before が 0 以外であること。(1 ナノ秒前には、まだ足りないことの確認)
    EXPECT_TRUE(before.tv_sec != 0 || before.tv_nsec != 0);
    EXPECT_EQ(0, after.tv_sec);               // [確認_正常系] - after.tv_sec が 0 であること。
    EXPECT_EQ(0, after.tv_nsec);              // [確認_正常系] - after.tv_nsec が 0 であること。
    EXPECT_EQ((size_t)param.size, available); // [確認_正常系] - available が param.size と一致すること。
}

INSTANTIATE_TEST_SUITE_P(Rates, potrSendLimiterWaitTest,
                         Values(WaitParam{"one_bit_per_second", 1U, 8, 0, 1U, 0U},
                                WaitParam{"three_bits_per_second", 3U, 2, 666666667, 1U, 0U},
                                WaitParam{"one_megabit", 1000000U, 0, 11776000, 1472U, 0U},
                                WaitParam{"hundred_megabits", 100000000U, 0, 117760, 1472U, 0U},
                                WaitParam{"below_ten_to_the_ninth", 999999999U, 0, 11777, 1472U, 0U},
                                WaitParam{"above_ten_to_the_ninth", 1000000001U, 0, 11776, 1472U, 0U},
                                WaitParam{"not_divisible_by_ten_to_the_ninth", 2500000000U, 0, 4711, 1472U, 0U},
                                WaitParam{"maximum_rate", POTR_INTERNAL_SEND_RATE_MAX, 0, 12, 1472U, 0U},
                                WaitParam{"maximum_rate_and_size", POTR_INTERNAL_SEND_RATE_MAX, 0, 34359739, UINT32_MAX,
                                          0U},
                                WaitParam{"minimum_rate_and_maximum_size", 1U, 34359738360, 0, UINT32_MAX, 0U}),
                         [](const TestParamInfo<WaitParam> &param_info) { return std::string(param_info.param.name); });

// 1 ビットに満たない分を捨てずに、次の計算へ繰り越すことの確認
TEST_F(potrSendLimiterTest, carries_fraction_over)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp]
    size_t available_before = 1U;
    size_t available_after = 0U;
    cplat_timespan wait_before = {0, 0};
    cplat_timespan wait_after = {1, 1};
    int failures = 0;

    // [状態] - 速度を 800 bit/s とする。1 ミリ秒で増える量は 0.8 ビットである。
    // [状態確認] - potr_internal_send_limiter_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_init(&limiter_, 800U, 100U));

    // [状態] - 残量を 0 にする。
    // [状態確認] - potr_internal_send_limiter_consume() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_consume(&limiter_, 100U));

    // Pre-Assert

    // Act
    for (int i = 0; i < 9; i++)
    {
        Advance(0, 1000000); // [手順] - 1 ミリ秒ずつ 9 回進め、そのたびに残量を計算させる。
        failures +=
            (potr_internal_send_limiter_check(&limiter_, 1U, &available_before, &wait_before) != POTR_OK) ? 1 : 0;
    }

    Advance(0, 1000000); // [手順] - 10 回目の 1 ミリ秒を進める。
    failures += (potr_internal_send_limiter_check(&limiter_, 1U, &available_after, &wait_after) != POTR_OK) ? 1 : 0;

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系] - 10 回の確かめる操作が、すべて POTR_OK を返すこと。

    // [確認_正常系] - available_before が 0 であること。(7.2 ビットでは足りないことの確認)
    EXPECT_EQ(0U, available_before);

    // [確認_正常系] - wait_before.tv_nsec が 1000000 であること。(端数の分を除いた、残りの 0.8 ビット分であることの確認)
    EXPECT_EQ(1000000, wait_before.tv_nsec);

    // [確認_正常系] - available_after が 1 であること。(ちょうど 8 ビットたまったことの確認)
    EXPECT_EQ(1U, available_after);
    EXPECT_EQ(0, wait_after.tv_nsec); // [確認_正常系] - wait_after.tv_nsec が 0 であること。
}

// 長い休止の後も、集中許容量を超えて増えず、計算があふれないことの確認
TEST_F(potrSendLimiterTest, long_pause_stops_at_burst_size)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp]
    const uint64_t rate = UINT64_C(1) << 39;

    /* 2 件目は、速度との積が 2^64 になり、uint64_t では 0 に戻る秒数 (約 388 日) である。 */
    const int64_t pauses[] = {3600, INT64_C(1) << 25, INT64_C(4000000000000000000)};
    std::vector<size_t> available;
    std::vector<int64_t> waits;
    int failures = 0;

    // [状態] - 2^39 bit/s の速度と、最大の集中許容量を使う。
    // [状態確認] - potr_internal_send_limiter_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_init(&limiter_, rate, UINT32_MAX));

    // Pre-Assert

    // Act
    for (const int64_t pause : pauses)
    {
        size_t after = 0U;
        cplat_timespan wait = {1, 1};

        // [手順] - 集中許容量の 3 倍を差し引いて負にし、1 時間、2^25 秒、4 × 10^18 秒のそれぞれだけ進める。
        for (int i = 0; i < 3; i++)
        {
            failures += (potr_internal_send_limiter_consume(&limiter_, UINT32_MAX) != POTR_OK) ? 1 : 0;
        }

        Advance(pause, 0);
        failures += (potr_internal_send_limiter_check(&limiter_, UINT32_MAX, &after, &wait) != POTR_OK) ? 1 : 0;
        available.push_back(after);
        waits.push_back(wait.tv_sec + wait.tv_nsec);
    }

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系] - すべての操作が POTR_OK を返すこと。

    // [確認_正常系] - available の 3 件が、すべて UINT32_MAX であること。
    EXPECT_THAT(available, ElementsAre(UINT32_MAX, UINT32_MAX, UINT32_MAX));
    EXPECT_THAT(waits, Each(0)); // [確認_正常系] - waits の 3 件が、すべて 0 であること。
}

// 休止の後に差し引いた分が、休止の時間で埋め合わされないことの確認
TEST_F(potrSendLimiterTest, consume_after_pause_is_not_refunded)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp]
    size_t available = 0U;
    cplat_timespan wait = {0, 0};

    // [状態] - 速度を 8,000 bit/s、集中許容量を 1,472 バイトとし、満杯のままにする。
    // [状態確認] - potr_internal_send_limiter_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_init(&limiter_, 8000U, 1472U));

    // Pre-Assert

    // Act
    Advance(3600, 0); // [手順] - 1 時間進める。

    // [手順] - 残量を確かめずに、112 バイトを指定して potr_internal_send_limiter_consume() を呼び出す。
    const int consume_ret = potr_internal_send_limiter_consume(&limiter_, 112U);

    // [手順] - 時刻を進めずに、1,472 バイトを指定して potr_internal_send_limiter_check() を呼び出す。
    const int check_ret = potr_internal_send_limiter_check(&limiter_, 1472U, &available, &wait);

    // Assert
    EXPECT_EQ(POTR_OK, consume_ret); // [確認_正常系] - 差し引く操作の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, check_ret);   // [確認_正常系] - 確かめる操作の戻り値が POTR_OK であること。
    EXPECT_EQ(1360U, available);     // [確認_正常系] - available が 1360 であること。(112 バイトを数えたことの確認)
    EXPECT_EQ(0, wait.tv_sec);       // [確認_正常系] - wait.tv_sec が 0 であること。

    // [確認_正常系] - wait.tv_nsec が 112000000 であること。(112 バイトがたまる時間であることの確認)
    EXPECT_EQ(112000000, wait.tv_nsec);
}

// 残量を超えて差し引いた分を、後の待ちで埋め合わせることの確認
TEST_F(potrSendLimiterTest, negative_balance_extends_wait)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp]
    size_t available_negative = 1U;
    size_t available_recovered = 0U;
    cplat_timespan wait_negative = {0, 0};
    cplat_timespan wait_recovered = {1, 1};

    // [状態] - 速度を 8,000 bit/s (1 ミリ秒に 1 バイト)、集中許容量を 1,000 バイトとする。
    // [状態確認] - potr_internal_send_limiter_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_init(&limiter_, 8000U, 1000U));

    // Pre-Assert

    // Act
    // [手順] - 残量より 500 バイト多い 1,500 バイトを差し引く。
    const int consume_ret = potr_internal_send_limiter_consume(&limiter_, 1500U);

    // [手順] - 700 バイトを指定して potr_internal_send_limiter_check() を呼び出す。
    const int negative_ret = potr_internal_send_limiter_check(&limiter_, 700U, &available_negative, &wait_negative);
    Advance(1, 200000000); // [手順] - 1.2 秒進める。

    // [手順] - もう一度 700 バイトを指定して potr_internal_send_limiter_check() を呼び出す。
    const int recovered_ret = potr_internal_send_limiter_check(&limiter_, 700U, &available_recovered, &wait_recovered);

    // Assert
    EXPECT_EQ(POTR_OK, consume_ret);   // [確認_正常系] - 差し引く操作の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, negative_ret);  // [確認_正常系] - 残量が負のときの戻り値が POTR_OK であること。
    EXPECT_EQ(0U, available_negative); // [確認_正常系] - available_negative が 0 であること。

    // [確認_正常系] - wait_negative.tv_sec が 1 であること。(超えた 500 バイトと、必要な 700 バイトの分であることの確認)
    EXPECT_EQ(1, wait_negative.tv_sec);
    EXPECT_EQ(200000000, wait_negative.tv_nsec); // [確認_正常系] - wait_negative.tv_nsec が 200000000 であること。
    EXPECT_EQ(POTR_OK, recovered_ret);           // [確認_正常系] - 1.2 秒後の戻り値が POTR_OK であること。
    EXPECT_EQ(700U, available_recovered);        // [確認_正常系] - available_recovered が 700 であること。
    EXPECT_EQ(0, wait_recovered.tv_sec);         // [確認_正常系] - wait_recovered.tv_sec が 0 であること。
    EXPECT_EQ(0, wait_recovered.tv_nsec);        // [確認_正常系] - wait_recovered.tv_nsec が 0 であること。
}

// 残量の計算の範囲を超えて差し引いても、値が一巡しないことの確認
TEST_F(potrSendLimiterTest, huge_consumption_does_not_wrap)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp]
    size_t available = 1U;
    cplat_timespan wait = {0, 0};

    // [状態] - 最大の速度を使う。
    // [状態確認] - potr_internal_send_limiter_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_init(&limiter_, POTR_INTERNAL_SEND_RATE_MAX, 1472U));

    // Pre-Assert

    // Act
    // [手順] - SIZE_MAX を指定して potr_internal_send_limiter_consume() を 2 回呼び出す。
    const int first_ret = potr_internal_send_limiter_consume(&limiter_, SIZE_MAX);
    const int second_ret = potr_internal_send_limiter_consume(&limiter_, SIZE_MAX);

    // [手順] - 1 バイトを指定して potr_internal_send_limiter_check() を呼び出す。
    const int check_ret = potr_internal_send_limiter_check(&limiter_, 1U, &available, &wait);

    // Assert
    EXPECT_EQ(POTR_OK, first_ret);  // [確認_正常系] - 1 回目の差し引く操作の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, second_ret); // [確認_正常系] - 2 回目の差し引く操作の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, check_ret);  // [確認_正常系] - 確かめる操作の戻り値が POTR_OK であること。
    EXPECT_EQ(0U, available);       // [確認_正常系] - available が 0 であること。

    // [確認_正常系] - wait.tv_sec が INT64_MAX / 2 / 10^12 であること。(下限で止まり、待つ時間を求められることの確認)
    EXPECT_EQ(INT64_MAX / 2 / INT64_C(1000000000000), wait.tv_sec);
}

// 時計を取得できない場合に、残量を増やさず、差し引きだけを行うことの確認
TEST_F(potrSendLimiterTest, clock_failure_is_reported)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp]
    size_t available = 77U;
    size_t available_after = 0U;
    cplat_timespan wait = {5, 6};
    cplat_timespan wait_after = {1, 1};

    // [状態] - 速度を 8,000 bit/s (1 ミリ秒に 1 バイト)、集中許容量を 1,000 バイトとし、残量を 0 にする。
    // [状態確認] - potr_internal_send_limiter_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_init(&limiter_, 8000U, 1000U));

    // [状態確認] - potr_internal_send_limiter_consume() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_consume(&limiter_, 1000U));

    // Pre-Assert

    // Act
    Advance(0, 300000000);             // [手順] - 300 ミリ秒進める。
    clock_result_ = CPLAT_ERR_UNKNOWN; // [手順] - 時計の取得を失敗させる。

    // [手順] - 1 バイトを指定して potr_internal_send_limiter_check() を呼び出す。
    const int check_ret = potr_internal_send_limiter_check(&limiter_, 1U, &available, &wait);

    // [手順] - 100 バイトを指定して potr_internal_send_limiter_consume() を呼び出す。
    const int consume_ret = potr_internal_send_limiter_consume(&limiter_, 100U);
    clock_result_ = CPLAT_OK; // [手順] - 時計を元に戻す。

    // [手順] - 200 バイトを指定して potr_internal_send_limiter_check() を呼び出す。
    const int after_ret = potr_internal_send_limiter_check(&limiter_, 200U, &available_after, &wait_after);

    // Assert
    EXPECT_EQ(POTR_ERR_IO, check_ret);   // [確認_異常系] - 確かめる操作の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, consume_ret); // [確認_異常系] - 差し引く操作の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(77U, available);           // [確認_異常系] - available が 77 であること。(出力先を変えないことの確認)
    EXPECT_EQ(5, wait.tv_sec);           // [確認_異常系] - wait.tv_sec が 5 であること。(出力先を変えないことの確認)
    EXPECT_EQ(6, wait.tv_nsec);          // [確認_異常系] - wait.tv_nsec が 6 であること。(出力先を変えないことの確認)
    EXPECT_EQ(POTR_OK, after_ret);       // [確認_正常系] - 時計を戻した後の戻り値が POTR_OK であること。

    // [確認_正常系] - available_after が 200 であること。(300 バイト増え、100 バイトを差し引いたことの確認)
    EXPECT_EQ(200U, available_after);
    EXPECT_EQ(0, wait_after.tv_nsec); // [確認_正常系] - wait_after.tv_nsec が 0 であること。
}

// 時刻が前回より前の場合に、残量を増やさず、後で同じ時間を 2 回数えないことの確認
TEST_F(potrSendLimiterTest, earlier_time_does_not_refill)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp]
    size_t available_earlier = 1U;
    size_t available_later = 0U;
    cplat_timespan wait = {0, 0};

    // [状態] - 速度を 8,000 bit/s (1 ミリ秒に 1 バイト)、集中許容量を 1,000 バイトとし、残量を 0 にする。
    // [状態確認] - potr_internal_send_limiter_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_init(&limiter_, 8000U, 1000U));

    // [状態確認] - potr_internal_send_limiter_consume() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_consume(&limiter_, 1000U));

    // Pre-Assert

    // Act
    Advance(-1, 500000000); // [手順] - 0.5 秒前の時刻に戻す。
    const int earlier_ret = potr_internal_send_limiter_check(&limiter_, 1U, &available_earlier, &wait);
    Advance(0, 600000000); // [手順] - 最初の時刻の 0.1 秒後に進める。
    const int later_ret = potr_internal_send_limiter_check(&limiter_, 1U, &available_later, &wait);

    // Assert
    EXPECT_EQ(POTR_OK, earlier_ret);  // [確認_正常系] - 時刻を戻したときの戻り値が POTR_OK であること。
    EXPECT_EQ(0U, available_earlier); // [確認_正常系] - available_earlier が 0 であること。
    EXPECT_EQ(POTR_OK, later_ret);    // [確認_正常系] - 時刻を進めた後の戻り値が POTR_OK であること。

    // [確認_正常系] - available_later が 100 であること。(0.1 秒分だけ増えたことの確認)
    EXPECT_EQ(100U, available_later);
}

namespace
{

/** 上限の式を確かめる条件です。 */
struct BoundParam
{
    const char *name;
    uint64_t rate;
    int64_t max_pause_ns;
    uint32_t burst_size;
    uint32_t seed;
};

void PrintTo(const BoundParam &, std::ostream *);
void PrintTo(const BoundParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", rate: " << p.rate << ", burst: " << p.burst_size
        << ", max pause: " << p.max_pause_ns << " ns, seed: " << p.seed;
}

} // namespace

class potrSendLimiterBoundTest : public potrSendLimiterTest, public WithParamInterface<BoundParam>
{
};

// 休止、待ち、待たない送信が混ざっても、任意の区間で送った量が「速度 × 時間 + 集中許容量」以下であることの確認
TEST_P(potrSendLimiterBoundTest, any_interval_stays_within_limit)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp 回数=PARAM]
    const BoundParam &param = GetParam();
    std::mt19937 engine(param.seed); // [状態] - 種を param.seed とする乱数の列を用意する。
    std::vector<SentRecord> sent;
    int64_t elapsed_ns = 0;
    int failures = 0;
    int premature = 0;
    int violations = 0;

    // [状態] - 速度を param.rate、集中許容量を param.burst_size とする。
    // [状態確認] - potr_internal_send_limiter_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_init(&limiter_, param.rate, param.burst_size));

    // Pre-Assert

    // Act
    for (int i = 0; i < 400; i++)
    {
        const uint32_t action = engine() % 8U;
        const size_t size = 1U + engine() % param.burst_size;
        size_t available = 0U;
        cplat_timespan wait = {0, 0};
        int64_t pause_ns = 0;

        if (action == 0U)
        {
            // [手順] - 8 回に 1 回の割合で、最大 param.max_pause_ns だけ休む。
            const uint64_t upper = engine();
            const uint64_t lower = engine();

            pause_ns = static_cast<int64_t>(((upper << 31) ^ lower) % static_cast<uint64_t>(param.max_pause_ns));
        }
        else if (action == 1U)
        {
            // [手順] - 8 回に 1 回の割合で、制御パケットとして、残量を確かめずに 112 バイトを差し引く。
            failures += (potr_internal_send_limiter_consume(&limiter_, 112U) != POTR_OK) ? 1 : 0;
        }
        else
        {
            // [手順] - それ以外では、乱数で決めた長さを、残量を確かめ、足りなければ返された時間だけ待ってから差し引く。
            failures += (potr_internal_send_limiter_check(&limiter_, size, &available, &wait) != POTR_OK) ? 1 : 0;
            Advance(wait.tv_sec, wait.tv_nsec);
            elapsed_ns += wait.tv_sec * kNanosecondsPerSecond + wait.tv_nsec;
            failures += (potr_internal_send_limiter_check(&limiter_, size, &available, &wait) != POTR_OK) ? 1 : 0;
            premature += (available < size) ? 1 : 0;
            failures += (potr_internal_send_limiter_consume(&limiter_, size) != POTR_OK) ? 1 : 0;
            sent.push_back(SentRecord{elapsed_ns, size});
        }

        Advance(0, pause_ns);
        elapsed_ns += pause_ns;
    }

    // Assert
    for (size_t first = 0U; first < sent.size(); first++)
    {
        uint64_t total_bits = 0U;

        for (size_t last = first; last < sent.size(); last++)
        {
            const int64_t interval_ns = sent[last].at_ns - sent[first].at_ns;
            const uint64_t interval_sec = static_cast<uint64_t>(interval_ns / kNanosecondsPerSecond);
            const uint64_t interval_rest = static_cast<uint64_t>(interval_ns % kNanosecondsPerSecond);
            const uint64_t earned_bits = param.rate * interval_sec + (param.rate / 1000000000U) * interval_rest +
                                         (param.rate % 1000000000U) * interval_rest / 1000000000U;

            total_bits += sent[last].size * 8U;
            violations += (total_bits > earned_bits + (uint64_t)param.burst_size * 8U) ? 1 : 0;
        }
    }

    EXPECT_EQ(0, failures);       // [確認_正常系] - すべての操作が POTR_OK を返すこと。
    EXPECT_EQ(0, premature);      // [確認_正常系] - 返された時間だけ待った後は、必ず必要な量がたまっていること。
    EXPECT_LT(200U, sent.size()); // [確認_正常系] - sent.size() の戻り値が 200 より大きいこと。

    // [確認_正常系] - violations が 0 であること。(送った時刻を両端とするすべての区間で、上限の式を満たすことの確認)
    EXPECT_EQ(0, violations);
}

INSTANTIATE_TEST_SUITE_P(Rates, potrSendLimiterBoundTest,
                         Values(BoundParam{"one_byte_per_second", 8U, INT64_C(3600000000000), 1472U, 1U},
                                BoundParam{"odd_rate", 12345677U, 50000000, 2944U, 2U},
                                BoundParam{"hundred_megabits", 100000000U, 30000000, 250000U, 3U},
                                BoundParam{"above_ten_to_the_ninth", 2345678901U, 1000000, 15000U, 4U},
                                BoundParam{"maximum_rate", POTR_INTERNAL_SEND_RATE_MAX, 100000, 11776U, 5U}),
                         [](const TestParamInfo<BoundParam> &param_info)
                         { return std::string(param_info.param.name); });

// 複数のスレッドから同時に差し引いても、すべての分を数えることの確認
TEST_F(potrSendLimiterTest, concurrent_consumption_is_counted)
{
    // Arrange
    // [サブ手順参照 名前=potrSendLimiterTest.SetUp]
    std::vector<std::thread> threads;
    size_t available = 1U;
    cplat_timespan wait = {0, 0};

    // [状態] - 速度を 8,000 bit/s、集中許容量を 8,001 バイトとする。
    // [状態確認] - potr_internal_send_limiter_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_limiter_init(&limiter_, 8000U, 8001U));

    // Pre-Assert

    // Act
    for (int t = 0; t < 4; t++)
    {
        // [手順] - 4 つのスレッドから、それぞれ 1 バイトを 2,000 回差し引く。
        threads.emplace_back(
            [this]()
            {
                for (int i = 0; i < 2000; i++)
                {
                    (void)potr_internal_send_limiter_consume(&limiter_, 1U);
                }
            });
    }

    for (std::thread &thread : threads)
    {
        thread.join();
    }

    // [手順] - すべてのスレッドの終了後に、1 バイトを指定して potr_internal_send_limiter_check() を呼び出す。
    const int check_ret = potr_internal_send_limiter_check(&limiter_, 1U, &available, &wait);

    // Assert
    EXPECT_EQ(POTR_OK, check_ret); // [確認_正常系] - potr_internal_send_limiter_check() の戻り値が POTR_OK であること。
    EXPECT_EQ(1U, available);      // [確認_正常系] - available が 1 であること。(8,000 回の分をすべて数えたことの確認)
}
