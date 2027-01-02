#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_flow_control_admit, potr_context *ctx, potr_peer_id peer_id, uint32_t session_id,
               const cplat_utc_time *session_ts, size_t size)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_flow_control_admit(ctx, peer_id, session_id, session_ts, size);
    }

    return mock_ret;
}
