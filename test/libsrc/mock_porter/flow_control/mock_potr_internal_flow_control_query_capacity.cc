#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(size_t, potr_internal_flow_control_query_capacity, const potr_context *ctx)
{
    size_t mock_ret = (size_t)POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_flow_control_query_capacity(ctx);
    }

    return mock_ret;
}
