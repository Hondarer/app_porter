#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(void, potr_internal_receiver_record_reject, potr_context *ctx,
               const potr_internal_packet_session_hdr *requester, uint32_t seq_num, potr_internal_nack_sent sent,
               cplat_monotonic_time sent_at)
{
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_call->potr_internal_receiver_record_reject(ctx, requester, seq_num, sent, sent_at);
    }
}
