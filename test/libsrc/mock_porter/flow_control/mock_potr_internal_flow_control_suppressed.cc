#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_flow_control_suppressed, potr_context *ctx, cplat_monotonic_time now,
               cplat_timespan *wait, uint32_t *allowance)
{
    int mock_ret = 0;
    if (_mock_porter != nullptr)
    {
        mock_ret = _mock_porter->potr_internal_flow_control_suppressed(ctx, now, wait, allowance);
    }
    return mock_ret;
}
