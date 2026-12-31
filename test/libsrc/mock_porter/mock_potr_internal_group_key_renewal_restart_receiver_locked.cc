#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(void, potr_internal_group_key_renewal_restart_receiver_locked, potr_context *ctx,
               potr_internal_certificate_state *state, potr_internal_receiver *receiver, cplat_monotonic_time now)
{
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_call->potr_internal_group_key_renewal_restart_receiver_locked(ctx, state, receiver, now);
    }
}
