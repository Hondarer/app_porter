#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_send_queue_push_wait_epoch, potr_internal_send_queue *q, potr_peer_id peer_id,
               uint64_t peer_drop_epoch, uint16_t flags, const void *payload, uint16_t payload_size,
               cplat_atomic_i32 *running)
{
    int mock_ret = POTR_OK;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_send_queue_push_wait_epoch(q, peer_id, peer_drop_epoch, flags, payload,
                                                                       payload_size, running);
    }

    return mock_ret;
}
