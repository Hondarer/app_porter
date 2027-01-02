#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_receiver_flow_suppressed, potr_context *ctx, cplat_monotonic_time now,
               uint32_t next_seq, size_t *tracked, potr_internal_optional_monotonic_time *until_out,
               uint32_t *allowance_out)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret =
            mock_call->potr_internal_receiver_flow_suppressed(ctx, now, next_seq, tracked, until_out, allowance_out);
    }

    return mock_ret;
}
