#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(void, potr_internal_send_queue_wait_flow, potr_internal_send_queue *q, uint64_t *generation,
               cplat_timespan timeout)
{
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_call->potr_internal_send_queue_wait_flow(q, generation, timeout);
    }
}
