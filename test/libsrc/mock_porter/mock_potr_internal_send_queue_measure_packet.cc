#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(size_t, potr_internal_send_queue_measure_packet, potr_internal_send_queue *q,
               const potr_internal_payload_elem *first, size_t offset, int match_peer, size_t packed_limit)
{
    size_t mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_send_queue_measure_packet(q, first, offset, match_peer, packed_limit);
    }

    return mock_ret;
}
