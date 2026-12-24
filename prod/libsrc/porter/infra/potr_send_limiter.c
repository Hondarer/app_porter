/**
 *******************************************************************************
 *  @file           potr_send_limiter.c
 *  @brief          送信の速さの制限で使う、送ってよい量を管理します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/24
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <assert.h>
#include <stdint.h>
#include <string.h>

#include <cplat/base/platform.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/sync/sync.h>
#include <porter/infra/potr_send_limiter.h>
#include <porter/porter_result.h>

/** 1 秒のナノ秒数。1 ビット未満の端数の単位 (10 億分の 1 ビット) の数でもある。 */
#define NANOSECONDS_PER_SECOND UINT64_C(1000000000)

/** 1 秒のマイクロ秒数。 */
#define MICROSECONDS_PER_SECOND UINT64_C(1000000)

/** 1 マイクロ秒のナノ秒数。 */
#define NANOSECONDS_PER_MICROSECOND UINT64_C(1000)

/** 1 バイトのビット数。 */
#define BITS_PER_BYTE 8U

/** 残量の下限 [bit]。残量の計算が int64_t の範囲を超えないよう、これより小さくしない。 */
#define BALANCE_MIN (-(INT64_MAX / 2))

/*
 * 速度と、1 秒のナノ秒数の積は、uint64_t に収まらないため、分けて計算する。
 * 分けた後の積と、残量の差が収まることを、値の範囲から確かめる。
 */
static_assert(POTR_INTERNAL_SEND_RATE_MAX <= UINT64_MAX / MICROSECONDS_PER_SECOND,
              "porter: send rate limit must allow microsecond scaling in uint64_t");
static_assert((int64_t)UINT32_MAX * (int64_t)BITS_PER_BYTE <= INT64_MAX + BALANCE_MIN,
              "porter: the room of the send limiter must fit in int64_t");

static void refill_locked(potr_internal_send_limiter *limiter, const cplat_monotonic_time *now);
static cplat_timespan time_until_balance_locked(const potr_internal_send_limiter *limiter, int64_t target);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_limiter_init(potr_internal_send_limiter *limiter, uint64_t rate, uint32_t burst_size)
{
    if (limiter == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    memset(limiter, 0, sizeof(*limiter));

    if (rate == 0U || rate > POTR_INTERNAL_SEND_RATE_MAX || burst_size == 0U)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (cplat_monotonic_time_now(&limiter->updated_at) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    /* 同期資源生成 API に詳細原因がないため UNKNOWN とする。 */
    if (cplat_local_lock_create(&limiter->mutex) != CPLAT_OK)
    {
        limiter->mutex = NULL;
        return POTR_ERR_UNKNOWN;
    }

    limiter->rate = rate;
    limiter->capacity = (int64_t)burst_size * (int64_t)BITS_PER_BYTE;
    limiter->balance = limiter->capacity;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_limiter_dispose(potr_internal_send_limiter *limiter)
{
    if (limiter == NULL || limiter->mutex == NULL)
    {
        return;
    }

    cplat_local_lock_dispose(limiter->mutex);
    limiter->mutex = NULL;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_limiter_check(potr_internal_send_limiter *limiter, size_t size, size_t *available_out,
                                     cplat_timespan *wait_out)
{
    cplat_monotonic_time now;
    int64_t needed;

    if (limiter == NULL || available_out == NULL || wait_out == NULL ||
        size > (size_t)(limiter->capacity / (int64_t)BITS_PER_BYTE))
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    needed = (int64_t)size * (int64_t)BITS_PER_BYTE;
    cplat_local_lock_lock(limiter->mutex, cplat_timespan_infinity());

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        cplat_local_lock_unlock(limiter->mutex);
        return POTR_ERR_IO;
    }

    refill_locked(limiter, &now);
    *available_out = 0U;
    *wait_out = cplat_timespan_zero();

    if (limiter->balance > 0)
    {
        *available_out = (size_t)(limiter->balance / (int64_t)BITS_PER_BYTE);
    }

    if (limiter->balance < needed)
    {
        *wait_out = time_until_balance_locked(limiter, needed);
    }

    cplat_local_lock_unlock(limiter->mutex);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_limiter_consume(potr_internal_send_limiter *limiter, size_t size)
{
    cplat_monotonic_time now;
    int result = POTR_OK;

    if (limiter == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    cplat_local_lock_lock(limiter->mutex, cplat_timespan_infinity());

    /*
     * 差し引く前に、経過時間の分を増やし、満杯で止める。先に差し引くと、休止していた間の時間が差し引いた分を埋め、
     * 送った分を数えなかったことになるためである。
     */
    if (cplat_monotonic_time_now(&now) == CPLAT_OK)
    {
        refill_locked(limiter, &now);
    }
    else
    {
        result = POTR_ERR_IO;
    }

    if ((uint64_t)size > (uint64_t)(limiter->balance - BALANCE_MIN) / BITS_PER_BYTE)
    {
        limiter->balance = BALANCE_MIN;
    }
    else
    {
        limiter->balance -= (int64_t)size * (int64_t)BITS_PER_BYTE;
    }

    cplat_local_lock_unlock(limiter->mutex);

    return result;
}

/*
 * 前回からの経過時間の分だけ残量を増やし、上限で止める。呼び出し元は mutex を保持する。
 * 1 ビット未満の端数は fraction に残し、次の計算へ繰り越す。満杯になった場合は端数も捨てる。
 */
static void refill_locked(potr_internal_send_limiter *limiter, const cplat_monotonic_time *now)
{
    cplat_timespan elapsed;
    uint64_t room;
    uint64_t added;
    uint64_t scaled;

    /* 時刻が前回より前の場合は、増やさず、前回の時刻も変えない。 */
    if (cplat_monotonic_time_difference(now, &limiter->updated_at, &elapsed) != CPLAT_OK || elapsed.tv_sec < 0)
    {
        return;
    }

    limiter->updated_at = *now;
    room = (uint64_t)(limiter->capacity - limiter->balance);

    /* 満杯になる秒数を超えていれば、積を求めない。長い休止の後の積が、uint64_t の範囲を超えるためである。 */
    if ((uint64_t)elapsed.tv_sec > room / limiter->rate)
    {
        limiter->balance = limiter->capacity;
        limiter->fraction = 0U;
        return;
    }

    /* 1 秒未満の分は、速度を 10^9 の倍数と余りに分けて掛ける。どちらの積も 10^18 以下に収まる。 */
    scaled = (limiter->rate % NANOSECONDS_PER_SECOND) * (uint64_t)elapsed.tv_nsec + limiter->fraction;
    added = limiter->rate * (uint64_t)elapsed.tv_sec +
            (limiter->rate / NANOSECONDS_PER_SECOND) * (uint64_t)elapsed.tv_nsec + scaled / NANOSECONDS_PER_SECOND;

    if (added >= room)
    {
        limiter->balance = limiter->capacity;
        limiter->fraction = 0U;
        return;
    }

    limiter->balance += (int64_t)added;
    limiter->fraction = scaled % NANOSECONDS_PER_SECOND;
}

/*
 * 残量が target [bit] に達するまでの時間を、ナノ秒の単位へ切り上げて返す。呼び出し元は mutex を保持する。
 * target は、いまの残量より大きい値とする。
 */
static cplat_timespan time_until_balance_locked(const potr_internal_send_limiter *limiter, int64_t target)
{
    cplat_timespan wait = cplat_timespan_zero();

    /* 足りない量は、missing ビットと、10 億分の 1 ビット単位の rest の和である。rest は 1 以上 10^9 以下となる。 */
    const uint64_t missing = (uint64_t)(target - limiter->balance) - 1U;
    const uint64_t rest = NANOSECONDS_PER_SECOND - limiter->fraction;

    /* 1 秒未満の分は、マイクロ秒の単位で割った商と余りに分ける。余りだけをナノ秒の単位で割り、切り上げる。 */
    const uint64_t scaled = (missing % limiter->rate) * MICROSECONDS_PER_SECOND;
    const uint64_t nanoseconds =
        (scaled / limiter->rate) * NANOSECONDS_PER_MICROSECOND +
        ((scaled % limiter->rate) * NANOSECONDS_PER_MICROSECOND + rest + limiter->rate - 1U) / limiter->rate;

    /* 秒とナノ秒はどちらも表現できる範囲に収まり、失敗しないため、戻り値は明示的に破棄する。 */
    (void)cplat_timespan_from_parts((int64_t)(missing / limiter->rate), (int64_t)nanoseconds, &wait);

    return wait;
}
