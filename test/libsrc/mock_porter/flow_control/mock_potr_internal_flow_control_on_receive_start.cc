#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(void, potr_internal_flow_control_on_receive_start, potr_context *ctx, potr_peer_id peer_id,
               const potr_internal_receive_start *start, uint32_t next_seq)
{
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_call->potr_internal_flow_control_on_receive_start(ctx, peer_id, start, next_seq);
    }
}
