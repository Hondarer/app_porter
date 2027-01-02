#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_flow_control_peer_state, potr_context *ctx, potr_peer_id peer_id,
               cplat_monotonic_time now, int *deferred, uint32_t *allowance)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_flow_control_peer_state(ctx, peer_id, now, deferred, allowance);
    }

    return mock_ret;
}
