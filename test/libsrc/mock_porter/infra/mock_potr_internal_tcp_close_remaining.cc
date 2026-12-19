#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_tcp_close_remaining, potr_context *ctx, int *has_deadline_out,
               cplat_timespan *remaining_out)
{
    int mock_ret = POTR_OK;
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_tcp_close_remaining(ctx, has_deadline_out, remaining_out);
    }
    return mock_ret;
}
