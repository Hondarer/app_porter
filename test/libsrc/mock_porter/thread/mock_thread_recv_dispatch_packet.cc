#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, thread_recv_dispatch_packet, thread_recv_slot *slot, potr_packet *pkt, int path_idx,
               const cplat_ipv4_endpoint *sender, const uint8_t *wire, size_t wire_size)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->thread_recv_dispatch_packet(slot, pkt, path_idx, sender, wire, wire_size);
    }

    return mock_ret;
}
