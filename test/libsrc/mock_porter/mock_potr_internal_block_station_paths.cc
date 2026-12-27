#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(uint32_t, potr_internal_block_station_paths, potr_context *ctx, uint32_t member_id, uint32_t address)
{
    uint32_t mock_ret = 0U;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_block_station_paths(ctx, member_id, address);
    }

    return mock_ret;
}
