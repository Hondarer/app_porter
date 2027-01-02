#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <thread_recv_report.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, thread_recv_report_tick, potr_context *ctx, cplat_monotonic_time now)
{
    int mock_ret = POTR_OK;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->thread_recv_report_tick(ctx, now);
    }

    return mock_ret;
}
