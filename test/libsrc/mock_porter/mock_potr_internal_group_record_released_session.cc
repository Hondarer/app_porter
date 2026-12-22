#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(void, potr_internal_group_record_released_session, potr_context *ctx, potr_internal_released_kind kind, uint32_t member_id, uint32_t session_id, const cplat_utc_time *session_ts, potr_internal_u128 max_counter, cplat_monotonic_time now)
{
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_call->potr_internal_group_record_released_session(ctx, kind, member_id, session_id, session_ts, max_counter, now);
    }
}
