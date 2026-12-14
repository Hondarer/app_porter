/**
 *******************************************************************************
 *  @file           potr_trace_config_validate_file.c
 *  @brief          トレース専用ファイルの検証 API (potr_trace_config_validate_file) を実装します。
 *******************************************************************************
 */

#include <cplat/crt/stdlib.h>

#include <porter/porter_result.h>
#include <porter/porter_spec.h>
#include <porter/protocol/config_report.h>
#include <porter/protocol/config_trace.h>

/* Doxygen コメントは、宣言に記載 */

int POTR_API potr_trace_config_validate_file(const char *trace_path, const potr_config_validate_options *options,
                                             size_t *issue_count)
{
    potr_config_issue_fn on_issue = NULL;
    void *user_data = NULL;
    potr_internal_config_reporter reporter;
    int ret;

    if (issue_count != NULL)
    {
        *issue_count = 0U;
    }

    if (trace_path == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (options != NULL)
    {
        if (options->reserved != 0U || (options->roles & ~(uint32_t)POTR_CONFIG_ROLE_ALL) != 0U)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }

        /* 専用ファイルの検査は役割に依存しないため、roles は範囲だけを検査する。on_auth_file と on_service は呼ばない。 */
        on_issue = options->on_issue;
        user_data = options->user_data;
    }

    potr_internal_config_reporter_init(&reporter, trace_path, on_issue, user_data, 0);

    ret = potr_internal_trace_config_validate(trace_path, &reporter);

    if (issue_count != NULL)
    {
        *issue_count = reporter.issue_count;
    }

    return ret;
}
