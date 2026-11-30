/**
 *******************************************************************************
 *  @file           time.h
 *  @brief          porter 内部で使う時間幅変換を提供します。
 *
 *******************************************************************************
 */

#ifndef PORTER_INFRA_TIME_H
#define PORTER_INFRA_TIME_H

#include <cplat/clock/timespan.h>
#include <cplat/clock/monotonic_time.h>
#include <porter/porter_type.h>
#include <limits.h>
#include <stdint.h>

/* Temporary adapter for legacy state that has not yet moved to typed timestamps. */
static inline uint64_t potr_internal_monotonic_time_to_milliseconds(cplat_monotonic_time value)
{
    if (value.tv_sec < 0 || value.tv_nsec < 0)
    {
        return 0U;
    }
    if ((uint64_t)value.tv_sec > (UINT64_MAX - (uint64_t)value.tv_nsec / UINT64_C(1000000)) / UINT64_C(1000))
    {
        return UINT64_MAX;
    }
    return (uint64_t)value.tv_sec * UINT64_C(1000) + (uint64_t)value.tv_nsec / UINT64_C(1000000);
}

/**
 *  @brief          ミリ秒を時間幅へ変換します。
 *  @param[in]      milliseconds ミリ秒数です。INT_MAX は無期限、0 以下は即時を表します。
 *  @return         無期限または正規形の有限時間幅です。
 */
static inline cplat_timespan potr_internal_timespan_from_milliseconds(int64_t milliseconds)
{
    cplat_timespan result;
    if (milliseconds == INT_MAX)
    {
        result.tv_sec = 0;
        result.tv_nsec = -1;
    }
    else if (milliseconds <= 0)
    {
        result.tv_sec = 0;
        result.tv_nsec = 0;
    }
    else
    {
        result.tv_sec = milliseconds / 1000;
        result.tv_nsec = (milliseconds % 1000) * 1000000;
    }
    return result;
}

/**
 *  @brief          時間幅を旧ミリ秒処理へ接続する間だけ整数ミリ秒へ変換します。
 *  @param[in]      span 正規形の有限時間幅です。
 *  @return         0 以上 UINT32_MAX 以下のミリ秒数です。
 *
 *  ミリ秒単位で動作する未移行処理との接続に限って使用します。
 */
static inline uint32_t potr_internal_timespan_to_milliseconds(cplat_timespan span)
{
    int64_t milliseconds = 0;

    if (cplat_timespan_to_milliseconds(&span, &milliseconds) != CPLAT_OK || milliseconds <= 0)
    {
        return 0U;
    }
    if ((uint64_t)milliseconds > UINT32_MAX)
    {
        return UINT32_MAX;
    }
    return (uint32_t)milliseconds;
}

/**
 *  @brief          値として有効な設定時間幅を旧ミリ秒処理へ接続します。
 *  @param[in]      setting 時間幅と制御状態です。
 *  @return         VALUE の場合はミリ秒数、それ以外は 0 です。
 */
static inline uint32_t potr_internal_time_setting_to_milliseconds(potr_time_setting setting)
{
    if (setting.control != POTR_TIME_CONTROL_VALUE)
    {
        return 0U;
    }
    return potr_internal_timespan_to_milliseconds(setting.value);
}

#endif /* PORTER_INFRA_TIME_H */
