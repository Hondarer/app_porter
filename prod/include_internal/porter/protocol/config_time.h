/**
 *******************************************************************************
 *  @file           config_time.h
 *  @brief          Porter の設定時間文字列を時間幅へ変換する内部 API を提供します。
 *******************************************************************************
 */

#ifndef PORTER_PROTOCOL_CONFIG_TIME_H
#define PORTER_PROTOCOL_CONFIG_TIME_H

#include <cplat/clock/timespan.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /** 時間文字列の解析結果です。 */
    typedef enum potr_internal_config_time_parse_result
    {
        POTR_INTERNAL_CONFIG_TIME_PARSE_OK = 0,
        POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID = 1,
        POTR_INTERNAL_CONFIG_TIME_PARSE_OUT_OF_RANGE = 2
    } potr_internal_config_time_parse_result;

    /**
     *  @brief          設定ファイルの時間文字列を時間幅へ変換します。
     *  @param[in]      text 10 進数と `ns`、`us`、`ms`、`s` のいずれか、または `infinity` です。NULL は許可しません。
     *  @param[out]     value_out 解析結果です。NULL は許可しません。
     *  @retval         POTR_INTERNAL_CONFIG_TIME_PARSE_OK 解析に成功しました。
     *  @retval         POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID 引数または文字列表記が不正です。
     *  @retval         POTR_INTERNAL_CONFIG_TIME_PARSE_OUT_OF_RANGE 結果を時間幅で表現できません。
     *
     *  小数はナノ秒へ正確に変換できる場合だけ受理します。失敗時は出力先を変更しません。
     *
     *  @par            スレッド セーフ
     *  内部共有状態を使わず、出力先が異なる呼び出しは並行して実行できます。
     */
    potr_internal_config_time_parse_result potr_internal_config_parse_timespan(const char *text,
                                                                               cplat_timespan *value_out);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* PORTER_PROTOCOL_CONFIG_TIME_H */
