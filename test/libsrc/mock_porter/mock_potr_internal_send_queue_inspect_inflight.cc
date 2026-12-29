#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(void, potr_internal_send_queue_inspect_inflight, potr_internal_send_queue *q, size_t entries,
               int *has_accepted_end, int *has_unnotified)
{
    *has_accepted_end = 0;
    *has_unnotified = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_call->potr_internal_send_queue_inspect_inflight(q, entries, has_accepted_end, has_unnotified);
    }
}
