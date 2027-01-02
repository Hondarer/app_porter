#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_flow_control_slow_peer_rejected_locked, potr_context *ctx, uint32_t session_id,
               const cplat_utc_time *session_ts, cplat_monotonic_time now)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_flow_control_slow_peer_rejected_locked(ctx, session_id, session_ts, now);
    }

    return mock_ret;
}
