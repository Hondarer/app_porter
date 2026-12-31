#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(void, potr_internal_receive_start_adopt, potr_internal_receive_start *start, uint32_t session_id,
               const cplat_utc_time *session_ts, uint32_t first_seq)
{
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_call->potr_internal_receive_start_adopt(start, session_id, session_ts, first_seq);
    }
}
