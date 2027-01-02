#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_send_limiter_check, potr_internal_send_limiter *limiter, size_t size,
               size_t *available_out, cplat_timespan *wait_out)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_send_limiter_check(limiter, size, available_out, wait_out);
    }

    return mock_ret;
}
