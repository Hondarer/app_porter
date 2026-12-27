#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(uint32_t, potr_internal_block_peer_paths, potr_context *ctx, const potr_internal_peer_context *peer)
{
    uint32_t mock_ret = 0U;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_block_peer_paths(ctx, peer);
    }

    return mock_ret;
}
