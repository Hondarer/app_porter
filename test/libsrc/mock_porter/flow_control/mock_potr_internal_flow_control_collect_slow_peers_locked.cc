#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(size_t, potr_internal_flow_control_collect_slow_peers_locked, potr_context *ctx,
               cplat_monotonic_time now, potr_peer_id *out_peers, cplat_timespan *out_accum, size_t max_out,
               potr_internal_optional_monotonic_time *next_check)
{
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        return mock_call->potr_internal_flow_control_collect_slow_peers_locked(ctx, now, out_peers, out_accum,
                                                                                  max_out, next_check);
    }
    return 0U;
}
