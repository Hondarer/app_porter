#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_packet_build_ping, potr_packet *packet, const potr_internal_packet_session_hdr *shdr,
               uint32_t seq_num, const uint8_t *health_payload, uint16_t health_payload_size)
{
    int mock_ret = 0;
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret =
            mock_call->potr_internal_packet_build_ping(packet, shdr, seq_num, health_payload, health_payload_size);
    }
    return mock_ret;
}
