/**
 *******************************************************************************
 *  @file           potr_service_open_from_config.c
 *  @brief          設定ファイルから porter サービスを開始する potr_service_open_from_config 関数を提供します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/28
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <inttypes.h>

#include <cJSON.h>
#include <cJSON_PatchCheck.h>

#include <cplat/crt/stdlib.h>
#include <cplat/runtime/memory_lock.h>

#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/porter_spec.h>
#include <porter/infra/potr_trace.h>
#include <porter/protocol/config.h>
#include <porter/protocol/config_decode.h>
#include <porter/protocol/config_document.h>
#include <porter/protocol/config_report.h>
#include <porter/protocol/config_trace.h>
#include "api_open_internal.h"

/* Doxygen コメントは、宣言に記載 */

int potr_service_open_from_config(const char *config_path, int64_t service_id, potr_role role, uint32_t member_id,
                                  const char *const *bind_addrs, size_t bind_addr_count, const potr_block_entry *blocks,
                                  size_t block_count, potr_recv_fn callback, potr_context **handle)
{
    potr_global_config global;
    potr_internal_config_service owned = {0};
    potr_internal_config_reporter reporter;
    cJSON *root = NULL;
    char *trace_config_path = NULL;
    const char *config_label;
    uint32_t role_mask;
    int result;

    if (config_path != NULL)
    {
        config_label = config_path;
    }
    else
    {
        config_label = "(null)";
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_service_open_from_config: service_id=%" PRId64 " config=%s", service_id,
               config_label);

    if (config_path == NULL || handle == NULL ||
        (role != POTR_ROLE_SENDER && role != POTR_ROLE_RECEIVER && role != POTR_ROLE_MEMBER))
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_service_open_from_config: invalid argument"
                   " (config_path=%p handle=%p role=%d)",
                   (const void *)config_path, (const void *)handle, (int)role);
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (role == POTR_ROLE_SENDER)
    {
        role_mask = POTR_CONFIG_ROLE_SENDER;
    }
    else if (role == POTR_ROLE_RECEIVER)
    {
        role_mask = POTR_CONFIG_ROLE_RECEIVER;
    }
    else
    {
        role_mask = POTR_CONFIG_ROLE_MEMBER;
    }

    potr_internal_config_reporter_init(&reporter, config_path, NULL, NULL, 1);

    result = potr_internal_config_document_load(config_path, &reporter, &root);
    if (result != POTR_OK)
    {
        if (result == POTR_ERR_IO)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "potr_service_open_from_config: service_id=%" PRId64 " config '%s' read failed", service_id,
                       config_path);
        }
        else if (result == POTR_ERR_OUT_OF_MEMORY)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "potr_service_open_from_config: service_id=%" PRId64 " config '%s' out of memory", service_id,
                       config_path);
        }
        else
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "potr_service_open_from_config: service_id=%" PRId64 " config '%s' has %zu error(s)", service_id,
                       config_path, reporter.issue_count);
        }

        return result;
    }

    result =
        potr_internal_config_decode_target_service(root, service_id, role_mask, member_id, &global, &owned, &reporter);
    if (result != POTR_OK)
    {
        cjson_app_cJSON_Delete(root);

        if (result == POTR_ERR_NOT_FOUND)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "potr_service_open_from_config: service_id=%" PRId64 " not found in '%s'", service_id,
                       config_path);
        }
        else if (result == POTR_ERR_OUT_OF_MEMORY)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "potr_service_open_from_config: service_id=%" PRId64 " config '%s' out of memory", service_id,
                       config_path);
        }
        else
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "potr_service_open_from_config: service_id=%" PRId64 " config '%s' has %zu error(s)", service_id,
                       config_path, reporter.issue_count);
        }

        return result;
    }

    owned.document = root;

    /*
     * サービス設定のパスから、通信記録の専用ファイルのパスを導く。
     * 導いたパスが OS の扱える長さを超える場合は、通信記録を利用せずにサービスを開き、理由を 1 回残す。
     */
    result = potr_internal_trace_config_derive_path(config_path, &trace_config_path);
    if (result == POTR_ERR_INVALID_ARGUMENT)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "potr_service_open_from_config: service_id=%" PRId64
                   " trace config path derived from '%s' is too long, packet trace is not used",
                   service_id, config_path);
        trace_config_path = NULL;
        result = POTR_OK;
    }

    if (result == POTR_OK)
    {
        result = api_service_open_validated(&global, &owned.definition, role, member_id, bind_addrs, bind_addr_count,
                                            blocks, block_count, callback, handle, trace_config_path);
    }
    else
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_service_open_from_config: service_id=%" PRId64 " config '%s' out of memory", service_id,
                   config_path);
    }

    cplat_free(trace_config_path);
    potr_internal_config_service_dispose(&owned);

    cplat_secure_zero(&owned.definition,
                      sizeof(owned.definition)); /* service は AES 鍵を平文で保持するため、復帰前に消去する */

    return result;
}
