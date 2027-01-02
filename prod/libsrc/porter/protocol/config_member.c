/**
 *******************************************************************************
 *  @file           config_member.c
 *  @brief          GROUP 名簿・CIDR 範囲・bind アドレス・自局メンバー ID 判定を実装します。
 *******************************************************************************
 */

#include <string.h>

#include <cplat/crt/stdlib.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>

#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/potr_context.h>
#include <porter/protocol/config_member.h>

static int parse_prefix_len(const char *text, uint8_t *prefix_out);
static int member_matches_local_addrs(const potr_member_def *member, const uint32_t *local_addrs, size_t local_count);
static int enumerate_local_ipv4(uint32_t **addrs_out, size_t *count_out);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_ipv4_range_parse(const char *text, potr_internal_ipv4_range *range_out)
{
    const char *slash;
    char addr_buf[POTR_ADDR_SIZE];
    uint32_t addr_nbo = 0U;
    uint32_t addr_hbo;
    uint32_t mask = 0xFFFFFFFFU;
    uint8_t prefix_len = 32U;
    uint8_t is_range = 0U;

    if (text == NULL || range_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (text[0] == '\0')
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    slash = strchr(text, '/');
    if (slash != NULL)
    {
        size_t addr_len = (size_t)(slash - text);

        if (addr_len == 0U || addr_len >= sizeof(addr_buf) || strchr(slash + 1, '/') != NULL)
        {
            return POTR_ERR_INVALID_CONFIG;
        }

        if (parse_prefix_len(slash + 1, &prefix_len) != POTR_OK)
        {
            return POTR_ERR_INVALID_CONFIG;
        }

        memcpy(addr_buf, text, addr_len);
        addr_buf[addr_len] = '\0';
        is_range = 1U;
    }
    else
    {
        size_t len = strlen(text);

        if (len >= sizeof(addr_buf))
        {
            return POTR_ERR_INVALID_CONFIG;
        }

        memcpy(addr_buf, text, len + 1U);
    }

    if (cplat_ipv4_parse(addr_buf, &addr_nbo) != CPLAT_OK)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    addr_hbo = cplat_ntoh32(addr_nbo);

    if (prefix_len == 0U)
    {
        mask = 0U;
    }
    else if (prefix_len < 32U)
    {
        mask = (uint32_t)(0xFFFFFFFFU << (32U - (unsigned int)prefix_len));
    }
    else
    {
        mask = 0xFFFFFFFFU;
    }

    memset(range_out, 0, sizeof(*range_out));
    range_out->network = addr_hbo & mask;
    range_out->mask = mask;
    range_out->prefix_len = prefix_len;
    range_out->is_range = is_range;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_ipv4_range_contains(const potr_internal_ipv4_range *range, uint32_t addr_nbo)
{
    uint32_t addr_hbo;

    if (range == NULL)
    {
        return 0;
    }

    addr_hbo = cplat_ntoh32(addr_nbo);

    return ((addr_hbo & range->mask) == range->network) ? 1 : 0;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_member_is_range(const potr_member_def *member)
{
    size_t i;

    if (member == NULL)
    {
        return 0;
    }

    for (i = 0U; i < (size_t)POTR_MAX_PATH; i++)
    {
        potr_internal_ipv4_range range;

        if (member->addr[i] == NULL || member->addr[i][0] == '\0')
        {
            continue;
        }

        if (potr_internal_ipv4_range_parse(member->addr[i], &range) == POTR_OK && range.is_range != 0U)
        {
            return 1;
        }
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

const potr_member_def *potr_internal_roster_find_member(const potr_service_def *service, uint32_t member_id)
{
    size_t i;

    if (service == NULL || service->members == NULL || member_id == 0U)
    {
        return NULL;
    }

    for (i = 0U; i < service->member_count; i++)
    {
        if (service->members[i].member_id == member_id)
        {
            return &service->members[i];
        }
    }

    return NULL;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_roster_validate(const potr_service_def *service, uint32_t self_member_id, int require_fixed_member,
                                  uint32_t effective_max_peers)
{
    size_t i;
    size_t j;
    size_t fixed_count = 0U;
    size_t remote_fixed_count = 0U;
    int has_range_member = 0;
    uint32_t max_peers;

    if (service == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (service->members == NULL || service->member_count == 0U)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    max_peers = (effective_max_peers == 0U) ? (uint32_t)POTR_DEFAULT_MAX_PEERS : effective_max_peers;

    for (i = 0U; i < service->member_count; i++)
    {
        const potr_member_def *m = &service->members[i];
        size_t path_count = 0U;
        int is_range = 0;

        if (m->member_id == 0U)
        {
            return POTR_ERR_INVALID_CONFIG;
        }

        for (j = 0U; j < i; j++)
        {
            if (service->members[j].member_id == m->member_id)
            {
                return POTR_ERR_INVALID_CONFIG;
            }
        }

        for (j = 0U; j < (size_t)POTR_MAX_PATH; j++)
        {
            potr_internal_ipv4_range range;

            if (m->addr[j] == NULL)
            {
                continue;
            }

            if (m->addr[j][0] == '\0' || potr_internal_ipv4_range_parse(m->addr[j], &range) != POTR_OK)
            {
                return POTR_ERR_INVALID_CONFIG;
            }

            if (range.is_range != 0U)
            {
                is_range = 1;
            }

            path_count++;
        }

        if (path_count == 0U)
        {
            return POTR_ERR_INVALID_CONFIG;
        }

        if (m->cert_name != NULL && m->cert_name[0] == '\0')
        {
            return POTR_ERR_INVALID_CONFIG;
        }

        if (is_range != 0)
        {
            has_range_member = 1;
        }
        else
        {
            fixed_count++;

            if (m->member_id != self_member_id)
            {
                remote_fixed_count++;
            }
        }
    }

    if (require_fixed_member != 0 && fixed_count == 0U)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    /*
     * max_peers は相手の数の上限であるため、自局を除いた固定の相手の数と比べる。
     * 自局が分からない場合は、名簿を共有するどの局から見ても超えないことを確かめる。範囲のメンバーがあれば、
     * その端局にとっては固定のメンバーがすべて相手になる。なければ、自局も固定のメンバーの 1 つである。
     */
    if (self_member_id == 0U && has_range_member == 0 && remote_fixed_count > 0U)
    {
        remote_fixed_count--;
    }

    if (remote_fixed_count > (size_t)max_peers)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_member_id_resolve(const potr_service_def *service, uint32_t *member_id_out)
{
    uint32_t *local_addrs = NULL;
    size_t local_count = 0U;
    size_t i;
    size_t match_count = 0U;
    uint32_t matched_id = 0U;
    int ret;

    if (service == NULL || member_id_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ret = potr_internal_roster_validate(service, 0U, 0, UINT32_MAX);
    if (ret != POTR_OK)
    {
        return ret;
    }

    ret = enumerate_local_ipv4(&local_addrs, &local_count);
    if (ret != POTR_OK)
    {
        return ret;
    }

    for (i = 0U; i < service->member_count; i++)
    {
        if (member_matches_local_addrs(&service->members[i], local_addrs, local_count) != 0)
        {
            match_count++;
            matched_id = service->members[i].member_id;

            if (match_count > 1U)
            {
                break;
            }
        }
    }

    cplat_free(local_addrs);

    if (match_count == 0U)
    {
        return POTR_ERR_NOT_FOUND;
    }

    if (match_count > 1U)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    *member_id_out = matched_id;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_validate_role_member_callback(potr_type type, potr_role role, uint32_t member_id,
                                                potr_recv_fn callback)
{
    if (is_group_type(type))
    {
        if (role != POTR_ROLE_MEMBER || member_id == 0U || callback == NULL)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }

        return POTR_OK;
    }

    if (role != POTR_ROLE_SENDER && role != POTR_ROLE_RECEIVER)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (member_id != 0U)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (role == POTR_ROLE_RECEIVER && callback == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (role == POTR_ROLE_SENDER && callback != NULL && !is_bidirectional_pair_type(type))
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (role == POTR_ROLE_SENDER && callback == NULL && is_bidirectional_pair_type(type))
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_bind_addrs_validate(const potr_service_def *service, uint32_t member_id,
                                      const char *const *bind_addrs, size_t bind_addr_count)
{
    const potr_member_def *self;
    size_t i;

    if (service == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (bind_addrs == NULL)
    {
        return (bind_addr_count == 0U) ? POTR_OK : POTR_ERR_INVALID_ARGUMENT;
    }

    if (!is_group_type(service->type))
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (bind_addr_count > (size_t)POTR_MAX_PATH)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    self = potr_internal_roster_find_member(service, member_id);
    if (self == NULL)
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    for (i = 0U; i < bind_addr_count; i++)
    {
        uint32_t addr_nbo = 0U;
        potr_internal_ipv4_range range;

        if (bind_addrs[i] == NULL || bind_addrs[i][0] == '\0')
        {
            continue;
        }

        if (self->addr[i] == NULL || self->addr[i][0] == '\0')
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }

        if (cplat_ipv4_parse(bind_addrs[i], &addr_nbo) != CPLAT_OK)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }

        if (potr_internal_ipv4_range_parse(self->addr[i], &range) != POTR_OK)
        {
            return POTR_ERR_INVALID_CONFIG;
        }

        if (potr_internal_ipv4_range_contains(&range, addr_nbo) == 0)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_auth_failure_service_stations(const potr_service_def *service, uint32_t effective_max_peers,
                                                uint64_t *stations_out)
{
    uint64_t max_stations = (uint64_t)POTR_AUTH_FAIL_MAX_STATIONS;

    if (service == NULL || stations_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (is_group_type(service->type))
    {
        uint64_t total = 0U;
        size_t i;
        size_t p;

        if (service->members == NULL || service->member_count == 0U)
        {
            return POTR_ERR_INVALID_CONFIG;
        }

        for (i = 0U; i < service->member_count; i++)
        {
            const potr_member_def *m = &service->members[i];
            uint64_t member_count = 1U;
            int has_path = 0;

            for (p = 0U; p < (size_t)POTR_MAX_PATH; p++)
            {
                potr_internal_ipv4_range range;
                uint64_t path_addrs;

                if (m->addr[p] == NULL || m->addr[p][0] == '\0')
                {
                    continue;
                }

                if (potr_internal_ipv4_range_parse(m->addr[p], &range) != POTR_OK)
                {
                    return POTR_ERR_INVALID_CONFIG;
                }

                has_path = 1;

                if (range.is_range != 0U)
                {
                    uint32_t host_bits = 32U - (uint32_t)range.prefix_len;

                    if (host_bits > 16U)
                    {
                        path_addrs = max_stations + 1U;
                    }
                    else
                    {
                        path_addrs = UINT64_C(1) << host_bits;
                    }

                    if (path_addrs > member_count)
                    {
                        member_count = path_addrs;
                    }
                }
            }

            if (has_path == 0)
            {
                return POTR_ERR_INVALID_CONFIG;
            }

            if (member_count > max_stations || total > max_stations - member_count)
            {
                *stations_out = max_stations + 1U;
                return POTR_OK;
            }

            total += member_count;
        }

        *stations_out = total;
        return POTR_OK;
    }

    if (service->type == POTR_TYPE_UNICAST_BIDIR_N1)
    {
        uint64_t mp = (effective_max_peers == 0U) ? (uint64_t)POTR_DEFAULT_MAX_PEERS : (uint64_t)effective_max_peers;

        if (mp >= max_stations)
        {
            *stations_out = max_stations + 1U;
        }
        else
        {
            *stations_out = mp + 1U;
        }

        return POTR_OK;
    }

    if (type_uses_shared_destination(service->type))
    {
        /* 受信局の数が設定から決まらない片方向の共通宛先は補正しない。 */
        *stations_out = 1U;
        return POTR_OK;
    }

    *stations_out = 2U;

    return POTR_OK;
}

static int parse_prefix_len(const char *text, uint8_t *prefix_out)
{
    unsigned int val = 0U;
    size_t i;

    if (text[0] == '\0')
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    /* 先頭 0 の複数桁表記 ("08" など) を拒否する。 */
    if (text[0] == '0' && text[1] != '\0')
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    for (i = 0U; text[i] != '\0'; i++)
    {
        if (text[i] < '0' || text[i] > '9')
        {
            return POTR_ERR_INVALID_CONFIG;
        }

        val = val * 10U + (unsigned int)(text[i] - '0');
        if (val > 32U)
        {
            return POTR_ERR_INVALID_CONFIG;
        }
    }

    *prefix_out = (uint8_t)val;

    return POTR_OK;
}

static int member_matches_local_addrs(const potr_member_def *member, const uint32_t *local_addrs, size_t local_count)
{
    size_t p;
    size_t a;

    for (p = 0U; p < (size_t)POTR_MAX_PATH; p++)
    {
        potr_internal_ipv4_range range;

        if (member->addr[p] == NULL || member->addr[p][0] == '\0')
        {
            continue;
        }

        if (potr_internal_ipv4_range_parse(member->addr[p], &range) != POTR_OK)
        {
            continue;
        }

        for (a = 0U; a < local_count; a++)
        {
            if (potr_internal_ipv4_range_contains(&range, local_addrs[a]) != 0)
            {
                return 1;
            }
        }
    }

    return 0;
}

static int enumerate_local_ipv4(uint32_t **addrs_out, size_t *count_out)
{
    size_t count = 0U;
    uint32_t *addrs = NULL;
    int rc;

    rc = cplat_net_local_ipv4_addresses(NULL, 0U, &count);
    if (rc != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    if (count == 0U)
    {
        *addrs_out = NULL;
        *count_out = 0U;
        return POTR_OK;
    }

    for (;;)
    {
        size_t actual = 0U;

        addrs = (uint32_t *)cplat_malloc(count * sizeof(uint32_t));
        if (addrs == NULL)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }

        rc = cplat_net_local_ipv4_addresses(addrs, count, &actual);
        if (rc == CPLAT_OK)
        {
            *addrs_out = addrs;
            *count_out = actual;
            return POTR_OK;
        }

        cplat_free(addrs);
        addrs = NULL;

        if (rc == CPLAT_ERR_BUFFER_TOO_SMALL && actual > count)
        {
            count = actual;
            continue;
        }

        return POTR_ERR_IO;
    }
}
