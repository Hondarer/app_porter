/**
 *******************************************************************************
 *  @file           porter_test_clock.h
 *  @brief          porter が読む単調時計を、テストが進めたり止めたりするための補助です。
 *  @author         Tetsuo Honda
 *  @date           2026/12/30
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef PORTER_TEST_CLOCK_H
#define PORTER_TEST_CLOCK_H

#include <testfw.h>
#include <mock_cplat.h>
#include <cplat/base/result.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/sync/sync.h>
#include <algorithm>
#include <cstdint>
#include <map>
#include <mutex>

/**
 *  porter が読む単調時計を進めます。\n
 *  期限切れを確かめる段階だけで時計を進めることで、処理が遅れても、期限の前と後が入れ替わらないようにします。\n
 *  時計を止めている間は、期限も周期も来ません。
 */
class porter_test_clock
{
  public:
    /** porter が読む時刻を、この時計の時刻にします。 */
    void install(Mock_cplat &mock)
    {
        ON_CALL(mock, cplat_monotonic_time_now(testing::_))
            .WillByDefault([this](cplat_monotonic_time *out) { return read(out); });
    }

    /** 条件変数の時間切れも、この時計で数えます。長い待機に入っているスレッドが、進めた時計に従って起きます。 */
    void install_waits(Mock_cplat &mock)
    {
        ON_CALL(mock, cplat_condvar_wait(testing::_, testing::_, testing::_))
            .WillByDefault([this](cplat_condvar *cv, cplat_local_lock *lock, cplat_timespan timeout)
                           { return wait(cv, lock, timeout); });
        ON_CALL(mock, cplat_condvar_signal(testing::_))
            .WillByDefault(
                [this](cplat_condvar *cv)
                {
                    count_notification(cv);
                    delegate_real_cplat_condvar_signal(cv);
                });
        ON_CALL(mock, cplat_condvar_broadcast(testing::_))
            .WillByDefault(
                [this](cplat_condvar *cv)
                {
                    count_notification(cv);
                    delegate_real_cplat_condvar_broadcast(cv);
                });
    }

    /** 時計を進めます。 */
    void advance(int64_t milliseconds)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        offset_ms_ += milliseconds;
    }

    /** resume() を呼ぶまで、時計を止めます。 */
    void stop()
    {
        cplat_monotonic_time now = {};
        (void)read(&now);
        std::lock_guard<std::mutex> lock(mutex_);
        stopped_at_ = now;
        is_stopped_ = 1;
    }

    /** 止めた時計を、止めていた時間だけ進めて動かします。 */
    void resume()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        is_stopped_ = 0;
    }

  private:
    int read(cplat_monotonic_time *out)
    {
        const int ret = delegate_real_cplat_monotonic_time_now(out);
        std::lock_guard<std::mutex> lock(mutex_);

        if (ret != CPLAT_OK)
        {
            return ret;
        }

        if (is_stopped_ != 0)
        {
            *out = stopped_at_;
            return ret;
        }

        const int64_t nsec = static_cast<int64_t>(out->tv_nsec) + (offset_ms_ % 1000) * 1000000;

        out->tv_sec += offset_ms_ / 1000 + nsec / 1000000000;
        out->tv_nsec = nsec % 1000000000;

        return ret;
    }

    void count_notification(cplat_condvar *cv)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        notifications_[cv]++;
    }

    uint64_t notification_count(cplat_condvar *cv)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return notifications_[cv];
    }

    /*
     * 待機を短い間隔に区切り、その都度、時計が進んだかを見直す。
     * 間隔の終わりから次の待機までの間に届いた合図は、待っているスレッドがないため失われる。
     * 合図の回数を比べ、増えていれば、合図を受けたものとして戻る。
     */
    int wait(cplat_condvar *cv, cplat_local_lock *lock, cplat_timespan timeout)
    {
        constexpr int64_t kSliceNs = 10000000; /* 時計が進んだかを見直す間隔 */
        cplat_monotonic_time started = {};

        if (cplat_timespan_is_infinity(timeout) || read(&started) != CPLAT_OK)
        {
            return delegate_real_cplat_condvar_wait(cv, lock, timeout);
        }

        const uint64_t initial_count = notification_count(cv);
        const int64_t timeout_ns = static_cast<int64_t>(timeout.tv_sec) * 1000000000 + timeout.tv_nsec;
        int64_t remaining_ns = timeout_ns;

        for (;;)
        {
            const cplat_timespan slice = {0, std::max<int64_t>(std::min<int64_t>(remaining_ns, kSliceNs), 0)};
            const int ret = delegate_real_cplat_condvar_wait(cv, lock, slice);
            cplat_monotonic_time now = {};

            if (ret != CPLAT_ERR_TIMEOUT || read(&now) != CPLAT_OK)
            {
                return ret;
            }

            if (notification_count(cv) != initial_count)
            {
                return CPLAT_OK;
            }

            remaining_ns = timeout_ns - ((now.tv_sec - started.tv_sec) * 1000000000 + (now.tv_nsec - started.tv_nsec));

            if (remaining_ns <= 0)
            {
                return CPLAT_ERR_TIMEOUT;
            }
        }
    }

    std::mutex mutex_;
    std::map<cplat_condvar *, uint64_t> notifications_; /* 条件変数ごとの、合図の回数 */
    cplat_monotonic_time stopped_at_ = {};
    int64_t offset_ms_ = 0;
    int is_stopped_ = 0;
    int _pad = 0;
};

#endif /* PORTER_TEST_CLOCK_H */
