#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_send_queue_waiter_wait_deferred, potr_internal_send_queue *q,
               const potr_internal_send_waiter *waiter, cplat_timespan timeout)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_send_queue_waiter_wait_deferred(q, waiter, timeout);
    }

    return mock_ret;
}
