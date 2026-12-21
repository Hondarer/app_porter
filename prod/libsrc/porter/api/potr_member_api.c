/**
 *******************************************************************************
 *  @file           potr_member_api.c
 *  @brief          自局メンバー ID の判定とピア検索・情報取得の公開 API を実装します。
 *******************************************************************************
 */

#include <cJSON.h>

#include <cplat/net/endpoint.h>

#include <porter/porter_result.h>
#include <porter/porter_spec.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/protocol/config.h>
#include <porter/protocol/config_decode.h>
#include <porter/protocol/config_document.h>
#include <porter/protocol/config_member.h>
#include <porter/protocol/config_report.h>

/* Doxygen コメントは、宣言に記載 */

int potr_member_id_resolve(const potr_service_def *service, uint32_t *member_id_out)
{
    return potr_internal_member_id_resolve(service, member_id_out);
}

/* Doxygen コメントは、宣言に記載 */

int potr_member_id_resolve_from_config(const char *config_path, int64_t service_id, uint32_t *member_id_out)
{
    potr_global_config global;
    potr_internal_config_service owned = {0};
    potr_internal_config_reporter reporter;
    cJSON *root = NULL;
    int result;

    if (config_path == NULL || member_id_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    potr_internal_config_reporter_init(&reporter, config_path, NULL, NULL, 0);

    result = potr_internal_config_document_load(config_path, &reporter, &root);
    if (result != POTR_OK)
    {
        return result;
    }

    result = potr_internal_config_decode_target_service(root, service_id, POTR_CONFIG_ROLE_MEMBER, &global, &owned,
                                                        &reporter);
    if (result != POTR_OK)
    {
        cjson_app_cJSON_Delete(root);
        return result;
    }

    owned.document = root;
    result = potr_internal_member_id_resolve(&owned.definition, member_id_out);
    potr_internal_config_service_dispose(&owned);

    return result;
}

/* Doxygen コメントは、宣言に記載 */

int potr_peer_find_by_member(potr_context *handle, uint32_t member_id, potr_peer_id *peer_id_out)
{
    potr_context *ctx = NULL;
    int ret;

    if (handle == NULL || member_id == 0U || peer_id_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ret = potr_internal_handle_acquire(handle, &ctx);
    if (ret != POTR_OK)
    {
        return ret;
    }

    if (!is_group_type(ctx->service.type))
    {
        ret = POTR_ERR_UNSUPPORTED;
    }
    else
    {
        ret = POTR_ERR_NOT_FOUND;
    }

    potr_internal_handle_release(ctx);

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int potr_peer_find_by_address(potr_context *handle, const char *address, potr_peer_id *peer_id_out)
{
    potr_context *ctx = NULL;
    uint32_t addr_nbo = 0U;
    int ret;

    if (handle == NULL || address == NULL || address[0] == '\0' || peer_id_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (cplat_ipv4_parse(address, &addr_nbo) != CPLAT_OK)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ret = potr_internal_handle_acquire(handle, &ctx);
    if (ret != POTR_OK)
    {
        return ret;
    }

    if (!is_group_type(ctx->service.type))
    {
        ret = POTR_ERR_UNSUPPORTED;
    }
    else
    {
        ret = POTR_ERR_NOT_FOUND;
    }

    potr_internal_handle_release(ctx);

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int potr_peer_get_info(potr_context *handle, potr_peer_id peer_id, potr_peer_info *info_out)
{
    potr_context *ctx = NULL;
    int ret;

    if (handle == NULL || peer_id == POTR_PEER_NA || peer_id == POTR_PEER_ALL || info_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ret = potr_internal_handle_acquire(handle, &ctx);
    if (ret != POTR_OK)
    {
        return ret;
    }

    if (!is_group_type(ctx->service.type))
    {
        ret = POTR_ERR_UNSUPPORTED;
    }
    else
    {
        ret = POTR_ERR_NOT_FOUND;
    }

    potr_internal_handle_release(ctx);

    return ret;
}
