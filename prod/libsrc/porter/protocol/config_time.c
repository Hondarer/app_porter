/**
 *******************************************************************************
 *  @file           config_time.c
 *  @brief          Porter の設定時間文字列を正確な時間幅へ変換します。
 *******************************************************************************
 */

#include <limits.h>
#include <stdint.h>
#include <string.h>

#include <porter/protocol/config_time.h>

/* Doxygen コメントは、宣言に記載 */

potr_internal_config_time_parse_result potr_internal_config_parse_timespan(const char *text, cplat_timespan *value_out)
{
    static const char infinity_text[] = "infinity";
    size_t text_len;
    size_t suffix_len;
    size_t number_len;
    size_t decimal_index;
    size_t integer_len;
    size_t fraction_length = 0U;
    size_t fraction_precision;
    size_t i;
    uint64_t units_per_second;
    uint64_t nanoseconds_per_unit;
    uint64_t integer_seconds = 0U;
    uint64_t integer_remainder = 0U;
    uint64_t fraction_nanoseconds = 0U;
    uint64_t nanoseconds;
    int integer_overflow = 0;
    cplat_timespan value;

    if (text == NULL || value_out == NULL)
    {
        return POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID;
    }

    text_len = strlen(text);
    if (text_len == sizeof(infinity_text) - 1U && memcmp(text, infinity_text, text_len) == 0)
    {
        value.tv_sec = 0;
        value.tv_nsec = -1;
        *value_out = value;
        return POTR_INTERNAL_CONFIG_TIME_PARSE_OK;
    }

    if (text_len >= 2U && text[text_len - 2U] == 'm' && text[text_len - 1U] == 's')
    {
        suffix_len = 2U;
        units_per_second = 1000U;
        nanoseconds_per_unit = 1000000U;
    }
    else if (text_len >= 2U && text[text_len - 2U] == 'u' && text[text_len - 1U] == 's')
    {
        suffix_len = 2U;
        units_per_second = 1000000U;
        nanoseconds_per_unit = 1000U;
    }
    else if (text_len >= 2U && text[text_len - 2U] == 'n' && text[text_len - 1U] == 's')
    {
        suffix_len = 2U;
        units_per_second = 1000000000U;
        nanoseconds_per_unit = 1U;
    }
    else if (text_len >= 1U && text[text_len - 1U] == 's')
    {
        suffix_len = 1U;
        units_per_second = 1U;
        nanoseconds_per_unit = 1000000000U;
    }
    else
    {
        return POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID;
    }

    number_len = text_len - suffix_len;
    decimal_index = number_len;

    for (i = 0U; i < number_len; i++)
    {
        if (text[i] == '.')
        {
            if (decimal_index != number_len)
            {
                return POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID;
            }

            decimal_index = i;
        }
    }

    integer_len = decimal_index;
    if (integer_len == 0U)
    {
        return POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID;
    }

    for (i = 0U; i < integer_len; i++)
    {
        unsigned int digit;

        if (text[i] < '0' || text[i] > '9')
        {
            return POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID;
        }

        digit = (unsigned int)(text[i] - '0');

        if (integer_overflow == 0)
        {
            uint64_t expanded_remainder = integer_remainder * 10U + digit;
            uint64_t carry_seconds = expanded_remainder / units_per_second;

            if (integer_seconds > ((uint64_t)INT64_MAX - carry_seconds) / 10U)
            {
                integer_overflow = 1;
            }
            else
            {
                integer_seconds = integer_seconds * 10U + carry_seconds;
                integer_remainder = expanded_remainder % units_per_second;
            }
        }
    }

    if (decimal_index != number_len)
    {
        fraction_length = number_len - decimal_index - 1U;
        if (fraction_length == 0U)
        {
            return POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID;
        }
    }

    fraction_precision = 0U;

    for (i = nanoseconds_per_unit; i > 1U; i /= 10U)
    {
        fraction_precision++;
    }

    for (i = 0U; i < fraction_length; i++)
    {
        unsigned int digit;

        if (text[decimal_index + 1U + i] < '0' || text[decimal_index + 1U + i] > '9')
        {
            return POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID;
        }

        digit = (unsigned int)(text[decimal_index + 1U + i] - '0');

        if (i < fraction_precision)
        {
            fraction_nanoseconds = fraction_nanoseconds * 10U + digit;
        }
        else if (digit != 0U)
        {
            return POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID;
        }
    }

    if (fraction_precision > fraction_length)
    {
        for (i = fraction_length; i < fraction_precision; i++)
        {
            fraction_nanoseconds *= 10U;
        }
    }

    if (integer_overflow != 0)
    {
        return POTR_INTERNAL_CONFIG_TIME_PARSE_OUT_OF_RANGE;
    }

    nanoseconds = integer_remainder * nanoseconds_per_unit + fraction_nanoseconds;
    value.tv_sec = (int64_t)integer_seconds;
    value.tv_nsec = (int64_t)nanoseconds;
    *value_out = value;

    return POTR_INTERNAL_CONFIG_TIME_PARSE_OK;
}
