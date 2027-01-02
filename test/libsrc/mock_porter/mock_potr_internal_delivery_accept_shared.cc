#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_delivery_accept_shared, potr_internal_delivery *delivery,
               const potr_internal_receive_notice *notice, uint32_t next_seq, cplat_monotonic_time now)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_delivery_accept_shared(delivery, notice, next_seq, now);
    }

    return mock_ret;
}
