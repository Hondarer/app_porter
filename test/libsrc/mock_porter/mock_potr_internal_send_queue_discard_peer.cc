#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(void, potr_internal_send_queue_discard_peer, potr_internal_send_queue *q, potr_peer_id peer_id,
               int result)
{
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_call->potr_internal_send_queue_discard_peer(q, peer_id, result);
    }
}
