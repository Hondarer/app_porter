#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>
#include <porter/potr_flow_control.h>

MOCK_WEAK_IMPL(void, potr_internal_flow_control_tick, potr_context *ctx, cplat_monotonic_time now)
{
    if (_mock_porter != nullptr)
    {
        _mock_porter->potr_internal_flow_control_tick(ctx, now);
    }
}
