#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_send_queue_discard_reason, potr_internal_send_queue *q, uint64_t epoch)
{
    int mock_ret = POTR_ERR_DISCONNECTED;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_send_queue_discard_reason(q, epoch);
    }

    return mock_ret;
}
