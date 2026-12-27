#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(cplat_timespan, potr_internal_group_key_renewal_resend_interval, const potr_context *ctx)
{
    cplat_timespan mock_ret = cplat_timespan_zero();

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_group_key_renewal_resend_interval(ctx);
    }

    return mock_ret;
}
