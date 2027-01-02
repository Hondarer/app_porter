#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_packet_build_flow_control_query, potr_packet *packet,
               const potr_internal_packet_session_hdr *shdr, uint8_t *payload, uint32_t next_seq, uint32_t window_size,
               const potr_internal_packet_session_hdr *receivers, size_t count)
{
    int mock_ret = POTR_OK;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_packet_build_flow_control_query(packet, shdr, payload, next_seq,
                                                                            window_size, receivers, count);
    }

    return mock_ret;
}
