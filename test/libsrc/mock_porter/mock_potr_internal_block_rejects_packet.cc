#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_block_rejects_packet, potr_context *ctx, const potr_packet *packet, int path_idx,
               uint32_t address, int has_peer)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_block_rejects_packet(ctx, packet, path_idx, address, has_peer);
    }

    return mock_ret;
}
