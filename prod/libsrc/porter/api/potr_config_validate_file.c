/**
 *******************************************************************************
 *  @file           potr_config_validate_file.c
 *  @brief          設定ファイル全体を検証する potr_config_validate_file 関数を提供します。
 *******************************************************************************
 */

#include <cJSON.h>
#include <cJSON_PatchCheck.h>

#include <cplat/crt/file.h>
#include <cplat/crt/stdlib.h>
#include <cplat/crt/unistd.h>

#include <porter/porter_result.h>
#include <porter/porter_spec.h>
#include <porter/protocol/config_decode.h>
#include <porter/protocol/config_document.h>
#include <porter/protocol/config_report.h>
#include <porter/protocol/config_trace.h>

/* Doxygen コメントは、宣言に記載 */

int POTR_API potr_config_validate_file(const char *config_path, const potr_config_validate_options *options,
                                       size_t *issue_count)
{
    uint32_t roles = POTR_CONFIG_ROLE_ALL;
    potr_config_issue_fn on_issue = NULL;
    potr_config_file_fn on_auth_file = NULL;
    potr_config_service_fn on_service = NULL;
    void *user_data = NULL;
    potr_internal_config_reporter reporter;
    cJSON *root = NULL;
    int ret;
    int main_ret;
    char *trace_path = NULL;

    if (issue_count != NULL)
    {
        *issue_count = 0U;
    }

    if (config_path == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (options != NULL)
    {
        if (options->reserved != 0U || (options->roles & ~(uint32_t)POTR_CONFIG_ROLE_ALL) != 0U)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }

        roles = options->roles;
        on_issue = options->on_issue;
        on_auth_file = options->on_auth_file;
        on_service = options->on_service;
        user_data = options->user_data;
    }

    potr_internal_config_reporter_init(&reporter, config_path, on_issue, user_data, 0);

    ret = potr_internal_config_document_load(config_path, &reporter, &root);
    if (ret == POTR_OK)
    {
        ret = potr_internal_config_decode_validate_all(root, roles, on_service, on_auth_file, user_data, &reporter);
        cjson_app_cJSON_Delete(root);
    }

    main_ret = ret;

    /* トレース設定ファイルがあれば検証する。 */
    ret = potr_internal_trace_config_derive_path(config_path, &trace_path);
    if (ret == POTR_OK && trace_path != NULL)
    {
        /* ファイルの存在確認 (なければスキップ)。 */
        if (cplat_access(trace_path, CPLAT_ACCESS_FMT_F_OK, NULL) == 0)
        {
            potr_internal_config_reporter trace_reporter;

            potr_internal_config_reporter_init(&trace_reporter, trace_path, on_issue, user_data, 0);
            ret = potr_internal_trace_config_validate(trace_path, &trace_reporter);

            /* トレース設定ファイルの誤り件数をメインの reporter に加算。 */
            reporter.issue_count += trace_reporter.issue_count;

            if (ret == POTR_ERR_OUT_OF_MEMORY)
            {
                cplat_free(trace_path);

                if (issue_count != NULL)
                {
                    *issue_count = reporter.issue_count;
                }

                return POTR_ERR_OUT_OF_MEMORY;
            }

            /* トレース設定ファイルの誤りがあれば、メインの結果を更新。 */
            if (ret == POTR_ERR_INVALID_CONFIG && main_ret == POTR_OK)
            {
                main_ret = POTR_ERR_INVALID_CONFIG;
            }
        }

        cplat_free(trace_path);
    }
    else if (ret == POTR_ERR_OUT_OF_MEMORY)
    {
        if (issue_count != NULL)
        {
            *issue_count = reporter.issue_count;
        }

        return POTR_ERR_OUT_OF_MEMORY;
    }

    if (issue_count != NULL)
    {
        *issue_count = reporter.issue_count;
    }

    return main_ret;
}
