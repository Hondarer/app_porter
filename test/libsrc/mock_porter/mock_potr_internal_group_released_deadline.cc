#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(cplat_monotonic_time, potr_internal_group_released_deadline, const potr_context *ctx,
               cplat_monotonic_time now)
{
    cplat_monotonic_time mock_ret = {0, 0};

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_group_released_deadline(ctx, now);
    }

    return mock_ret;
}
