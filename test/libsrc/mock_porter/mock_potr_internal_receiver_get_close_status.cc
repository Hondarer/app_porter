#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(potr_internal_receiver_close_status, potr_internal_receiver_get_close_status, potr_context *ctx,
               cplat_monotonic_time now, uint32_t next_seq, potr_internal_optional_monotonic_time *until_out)
{
    potr_internal_receiver_close_status mock_ret{};

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_receiver_get_close_status(ctx, now, next_seq, until_out);
    }

    return mock_ret;
}
