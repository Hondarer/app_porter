#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_packet_build_flow_control_list, potr_packet *packet,
               const potr_internal_packet_session_hdr *shdr, uint8_t *payload,
               const potr_internal_packet_session_hdr *receivers, size_t count)
{
    int mock_ret = 0;
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_packet_build_flow_control_list(packet, shdr, payload, receivers, count);
    }
    return mock_ret;
}
