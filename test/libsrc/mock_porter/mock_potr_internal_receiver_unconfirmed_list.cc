#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(size_t, potr_internal_receiver_unconfirmed_list, potr_context *ctx, cplat_monotonic_time now,
               uint32_t next_seq, size_t *position, potr_internal_packet_session_hdr *list, size_t capacity)
{
    size_t mock_ret = 0U;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_receiver_unconfirmed_list(ctx, now, next_seq, position, list, capacity);
    }

    return mock_ret;
}
