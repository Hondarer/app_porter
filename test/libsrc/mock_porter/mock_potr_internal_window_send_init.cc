#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_window_send_init, potr_internal_window *win, uint32_t initial_seq,
               uint16_t window_size, uint16_t max_payload, int can_resend)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_window_send_init(win, initial_seq, window_size, max_payload, can_resend);
    }

    return mock_ret;
}
