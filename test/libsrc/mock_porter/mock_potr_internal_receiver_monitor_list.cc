#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>
#include <porter/protocol/receiver_report.h>

MOCK_WEAK_IMPL(size_t, potr_internal_receiver_monitor_list, potr_context *ctx, cplat_monotonic_time now,
               potr_internal_packet_session_hdr *list, size_t capacity, int *changed)
{
    size_t mock_ret = 0U;
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_receiver_monitor_list(ctx, now, list, capacity, changed);
    }
    return mock_ret;
}
