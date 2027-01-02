#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(const potr_internal_response_record *, potr_internal_window_send_resend_record,
               const potr_internal_window *win, uint32_t seq_num)
{
    const potr_internal_response_record *mock_ret{};

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_window_send_resend_record(win, seq_num);
    }

    return mock_ret;
}
