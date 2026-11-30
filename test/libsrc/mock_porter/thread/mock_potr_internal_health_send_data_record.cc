#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(void, potr_internal_health_send_data_record, potr_context *ctx, int path_idx,
               cplat_monotonic_time sent_at)
{
    if (_mock_porter != nullptr)
    {
        _mock_porter->potr_internal_health_send_data_record(ctx, path_idx, sent_at);
    }
}
