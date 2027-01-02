#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(thread_recv_fin_result, thread_recv_fin_on_packet, thread_recv_slot *slot, const potr_packet *pkt,
               uint32_t *fin_target_seq_out)
{
    thread_recv_fin_result mock_ret = THREAD_RECV_FIN_IGNORED;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->thread_recv_fin_on_packet(slot, pkt, fin_target_seq_out);
    }

    return mock_ret;
}
