#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(void, potr_internal_trace_point_record_recv, potr_context *ctx, int path_idx, const uint8_t *wire,
               size_t wire_size, const potr_packet *packet, const cplat_ipv4_endpoint *endpoint, int result)
{
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_call->potr_internal_trace_point_record_recv(ctx, path_idx, wire, wire_size, packet, endpoint, result);
    }
}
