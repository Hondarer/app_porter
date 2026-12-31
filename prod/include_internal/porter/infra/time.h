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
#include <stdbool.h>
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

/**
 *  @brief          設定済みかどうかを値と一緒に保持する単調時刻です。
 *
 *  ゼロ初期化した値は未設定です。未設定を秒 0・ナノ秒 0 の時刻で表さないため、
 *  秒 0・ナノ秒 0 の時刻も設定済みとして保持できます。\n
 *  `value` を直接読むのは、`is_set` が true であることを確かめた分岐の中だけにします。
 */
typedef struct potr_internal_optional_monotonic_time
{
    cplat_monotonic_time value; /**< 単調時刻。is_set が true の場合だけ有効です。 */
    bool is_set;                /**< 設定済みか。 */
    uint8_t _pad[7];            /**< 8 [byte] アラインメント用の明示パディングです。 */
} potr_internal_optional_monotonic_time;

/**
 *  @brief          未設定の値を返します。
 *  @return         `value` が秒 0・ナノ秒 0、`is_set` が false の値です。
 */
static inline potr_internal_optional_monotonic_time potr_internal_optional_monotonic_time_none(void)
{
    potr_internal_optional_monotonic_time result = {{0, 0}, false, {0}};

    return result;
}

/**
 *  @brief          設定済みの値を返します。
 *  @param[in]      value 単調時刻です。
 *  @return         `value` を保持する設定済みの値です。
 */
static inline potr_internal_optional_monotonic_time
potr_internal_optional_monotonic_time_some(cplat_monotonic_time value)
{
    potr_internal_optional_monotonic_time result = {{0, 0}, true, {0}};

    result.value = value;

    return result;
}

/**
 *  @brief          設定済みかを返します。
 *  @param[in]      time 判定する値です。NULL 不可。
 *  @return         設定済みの場合は true です。
 */
static inline bool potr_internal_optional_monotonic_time_is_set(const potr_internal_optional_monotonic_time *time)
{
    return time->is_set;
}

/**
 *  @brief          単調時刻を設定します。
 *  @param[out]     time  設定先です。NULL 不可。
 *  @param[in]      value 単調時刻です。
 */
static inline void potr_internal_optional_monotonic_time_set(potr_internal_optional_monotonic_time *time,
                                                             cplat_monotonic_time value)
{
    *time = potr_internal_optional_monotonic_time_some(value);
}

/**
 *  @brief          未設定にします。
 *  @param[out]     time 対象です。NULL 不可。
 */
static inline void potr_internal_optional_monotonic_time_clear(potr_internal_optional_monotonic_time *time)
{
    *time = potr_internal_optional_monotonic_time_none();
}

/**
 *  @brief          設定済みの場合に単調時刻を取り出します。
 *  @param[in]      time      対象です。NULL 不可。
 *  @param[out]     value_out 単調時刻の格納先です。NULL 不可。設定済みの場合だけ書き込みます。
 *  @return         設定済みの場合は true です。
 */
static inline bool potr_internal_optional_monotonic_time_get(const potr_internal_optional_monotonic_time *time,
                                                             cplat_monotonic_time *value_out)
{
    if (!time->is_set)
    {
        return false;
    }

    *value_out = time->value;

    return true;
}

/**
 *  @brief          複数の局の送出の時機をずらすための乱数を、単調時刻から作ります。
 *  @param[in]      now     現在の単調時刻です。
 *  @param[in]      salt    局ごとに違う値です。自局のセッション識別子を渡します。
 *  @param[in]      count   値の個数です。1 以上を指定します。
 *  @return         0 以上 count 未満の値です。
 *
 *  時計の刻みが 1 ナノ秒より粗い環境では、ナノ秒の値の下位の桁が変わりません。
 *  刻みの粗さが結果に出ないように、ナノ秒の値を salt と混ぜてから使います。\n
 *  暗号の用途には使えません。
 */
static inline uint32_t potr_internal_spread_value(cplat_monotonic_time now, uint32_t salt, uint32_t count)
{
    uint64_t mixed = (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec;

    mixed ^= (uint64_t)salt << 32;
    mixed = (mixed ^ (mixed >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    mixed = (mixed ^ (mixed >> 27)) * UINT64_C(0x94D049BB133111EB);
    mixed ^= mixed >> 31;

    return (uint32_t)(mixed % (uint64_t)count);
}

#endif /* PORTER_INFRA_TIME_H */
