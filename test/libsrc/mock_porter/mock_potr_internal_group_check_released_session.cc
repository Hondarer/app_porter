#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_group_check_released_session, potr_context *ctx, uint32_t member_id,
               uint32_t session_id, const cplat_utc_time *session_ts, const potr_internal_u128 *full_counter,
               cplat_monotonic_time now, potr_internal_released_session_entry *expired_out)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_group_check_released_session(ctx, member_id, session_id, session_ts,
                                                                         full_counter, now, expired_out);
    }

    return mock_ret;
}
