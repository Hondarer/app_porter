#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(void, potr_internal_trace_point_record_send, potr_context *ctx, int path_idx,
               const potr_packet *plain_packet, const uint8_t *wire, size_t wire_size,
               const cplat_ipv4_endpoint *endpoint, int send_result, int retransmit)
{
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_call->potr_internal_trace_point_record_send(ctx, path_idx, plain_packet, wire, wire_size, endpoint,
                                                            send_result, retransmit);
    }
}
