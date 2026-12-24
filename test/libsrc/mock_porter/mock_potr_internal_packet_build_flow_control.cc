#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_packet_build_flow_control, potr_packet *packet,
               const potr_internal_packet_session_hdr *shdr, uint8_t *payload, potr_flow_control_state state,
               uint32_t send_limit, uint8_t reasons)
{
    int mock_ret = 0;
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret =
            mock_call->potr_internal_packet_build_flow_control(packet, shdr, payload, state, send_limit, reasons);
    }
    return mock_ret;
}
