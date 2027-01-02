#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(potr_internal_peer_context *, potr_internal_peer_create_group_fixed, potr_context *ctx,
               const potr_internal_group_member *member)
{
    potr_internal_peer_context *mock_ret = nullptr;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_peer_create_group_fixed(ctx, member);
    }

    return mock_ret;
}
