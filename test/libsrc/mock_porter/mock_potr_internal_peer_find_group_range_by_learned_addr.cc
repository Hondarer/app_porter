#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(potr_internal_peer_context *, potr_internal_peer_find_group_range_by_learned_addr,
               const potr_context *ctx, uint32_t member_id, int path_idx, const cplat_ipv4_endpoint *sender_addr)
{
    potr_internal_peer_context *mock_ret = nullptr;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret =
            mock_call->potr_internal_peer_find_group_range_by_learned_addr(ctx, member_id, path_idx, sender_addr);
    }

    return mock_ret;
}
