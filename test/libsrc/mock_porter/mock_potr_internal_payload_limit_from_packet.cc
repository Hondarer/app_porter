#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(uint32_t, potr_internal_payload_limit_from_packet, const potr_internal_replay_window *window,
               const potr_packet *packet, const uint8_t *wire_header)
{
    uint32_t mock_ret = 0U;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_payload_limit_from_packet(window, packet, wire_header);
    }

    return mock_ret;
}
