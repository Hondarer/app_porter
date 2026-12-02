#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(potr_internal_optional_monotonic_time, thread_recv_health_check_slow_peers, potr_context *ctx,
               cplat_monotonic_time now)
{
    if (_mock_porter != nullptr)
    {
        return _mock_porter->thread_recv_health_check_slow_peers(ctx, now);
    }
    return potr_internal_optional_monotonic_time_none();
}
