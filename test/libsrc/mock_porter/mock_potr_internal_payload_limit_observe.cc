#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_payload_limit_observe, cplat_atomic_u32 *limit,
               const potr_internal_replay_window *window, const potr_packet *packet, const uint8_t *wire_header)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_payload_limit_observe(limit, window, packet, wire_header);
    }

    return mock_ret;
}
