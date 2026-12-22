/**
 *******************************************************************************
 *  @file           potr_member_api.c
 *  @brief          自局メンバー ID の判定とピア検索・情報取得の公開 API を実装します。
 *******************************************************************************
 */

#include <string.h>

#include <cJSON.h>

#include <cplat/net/endpoint.h>
#include <cplat/sync/sync.h>

#include <porter/porter_result.h>
#include <porter/porter_spec.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/potr_peer_table.h>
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

    result = potr_internal_config_decode_target_service(root, service_id, POTR_CONFIG_ROLE_MEMBER, 0U, &global, &owned,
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
    else if (member_id == ctx->self_member_id)
    {
        ret = POTR_ERR_NOT_FOUND;
    }
    else
    {
        size_t m;
        const potr_internal_group_member *member = NULL;

        for (m = 0U; m < ctx->group_member_count; m++)
        {
            if (ctx->group_members[m].member_id == member_id)
            {
                member = &ctx->group_members[m];
                break;
            }
        }

        if (member == NULL)
        {
            ret = POTR_ERR_NOT_FOUND;
        }
        else if (member->is_range != 0)
        {
            ret = POTR_ERR_INVALID_ARGUMENT;
        }
        else
        {
            potr_internal_peer_context *peer;

            cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
            peer = potr_internal_peer_find_group_fixed(ctx, member_id);
            if (peer != NULL)
            {
                *peer_id_out = peer->peer_id;
                ret = POTR_OK;
            }
            else
            {
                ret = POTR_ERR_NOT_FOUND;
            }

            cplat_local_lock_unlock(ctx->peers_mutex);
        }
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
        int i;
        size_t matches = 0U;
        potr_peer_id matched_id = POTR_PEER_NA;

        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

        for (i = 0; i < ctx->max_peers; i++)
        {
            int p;
            int peer_matched = 0;
            const potr_internal_peer_context *peer = &ctx->peers[i];

            if (!peer->active)
            {
                continue;
            }

            /* 証明書方式で接続通知前のピアは検索で見つけない。 */
            if (ctx->service.auth == POTR_AUTH_CERT && peer->cert_pending_notify != 0)
            {
                continue;
            }

            for (p = 0; p < (int)POTR_MAX_PATH; p++)
            {
                if (!endpoint_is_unset(&peer->dest_addr[p]) && peer->dest_addr[p].address == addr_nbo)
                {
                    peer_matched = 1;
                    break;
                }
            }

            if (peer_matched != 0)
            {
                matches++;
                matched_id = peer->peer_id;

                if (matches > 1U)
                {
                    break;
                }
            }
        }

        cplat_local_lock_unlock(ctx->peers_mutex);

        if (matches == 0U)
        {
            ret = POTR_ERR_NOT_FOUND;
        }
        else if (matches > 1U)
        {
            ret = POTR_ERR_INVALID_ARGUMENT;
        }
        else
        {
            *peer_id_out = matched_id;
            ret = POTR_OK;
        }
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
        potr_internal_peer_context *peer;

        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
        peer = potr_internal_peer_find_by_id(ctx, peer_id);
        if (peer == NULL)
        {
            ret = POTR_ERR_NOT_FOUND;
        }
        else
        {
            int p;

            memset(info_out, 0, sizeof(*info_out));
            info_out->member_id = peer->member_id;

            for (p = 0; p < (int)POTR_MAX_PATH; p++)
            {
                if (!endpoint_is_unset(&peer->dest_addr[p]))
                {
                    size_t idx = info_out->path_count;
                    info_out->paths[idx].path_index = (size_t)p;
                    (void)cplat_ipv4_to_string(peer->dest_addr[p].address, info_out->paths[idx].address,
                                               sizeof(info_out->paths[idx].address), NULL);
                    info_out->path_count++;
                }
            }

            ret = POTR_OK;
        }

        cplat_local_lock_unlock(ctx->peers_mutex);
    }

    potr_internal_handle_release(ctx);

    return ret;
}
