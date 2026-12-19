#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(void, potr_internal_flow_control_on_received, potr_context *ctx, potr_peer_id peer_id,
               uint32_t session_id, const cplat_utc_time *session_ts, uint32_t next_seq, int data_packet,
               size_t expanded_size)
{
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_call->potr_internal_flow_control_on_received(ctx, peer_id, session_id, session_ts, next_seq,
                                                             data_packet, expanded_size);
    }
}
