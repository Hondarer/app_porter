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
    size_t text_length;
    size_t suffix_length;
    size_t number_length;
    size_t decimal_index;
    size_t integer_length;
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

    text_length = strlen(text);
    if (text_length == sizeof(infinity_text) - 1U && memcmp(text, infinity_text, text_length) == 0)
    {
        value.tv_sec = 0;
        value.tv_nsec = -1;
        *value_out = value;
        return POTR_INTERNAL_CONFIG_TIME_PARSE_OK;
    }

    if (text_length >= 2U && text[text_length - 2U] == 'm' && text[text_length - 1U] == 's')
    {
        suffix_length = 2U;
        units_per_second = 1000U;
        nanoseconds_per_unit = 1000000U;
    }
    else if (text_length >= 2U && text[text_length - 2U] == 'u' && text[text_length - 1U] == 's')
    {
        suffix_length = 2U;
        units_per_second = 1000000U;
        nanoseconds_per_unit = 1000U;
    }
    else if (text_length >= 2U && text[text_length - 2U] == 'n' && text[text_length - 1U] == 's')
    {
        suffix_length = 2U;
        units_per_second = 1000000000U;
        nanoseconds_per_unit = 1U;
    }
    else if (text_length >= 1U && text[text_length - 1U] == 's')
    {
        suffix_length = 1U;
        units_per_second = 1U;
        nanoseconds_per_unit = 1000000000U;
    }
    else
    {
        return POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID;
    }

    number_length = text_length - suffix_length;
    decimal_index = number_length;

    for (i = 0U; i < number_length; i++)
    {
        if (text[i] == '.')
        {
            if (decimal_index != number_length)
            {
                return POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID;
            }

            decimal_index = i;
        }
    }

    integer_length = decimal_index;
    if (integer_length == 0U)
    {
        return POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID;
    }

    for (i = 0U; i < integer_length; i++)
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

    if (decimal_index != number_length)
    {
        fraction_length = number_length - decimal_index - 1U;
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
