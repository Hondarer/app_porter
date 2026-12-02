#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(void, potr_internal_flow_control_note_queue_full, potr_context *ctx,
               potr_internal_optional_monotonic_time now)
{
    if (_mock_porter != nullptr)
    {
        _mock_porter->potr_internal_flow_control_note_queue_full(ctx, now);
    }
}
