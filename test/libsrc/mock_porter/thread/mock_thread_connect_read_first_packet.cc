#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, thread_connect_read_first_packet, cplat_socket fd, cplat_socket_watch *watch,
               cplat_socket_wait_cancel *cancel, uint8_t *buf, size_t max_buf, size_t *len_out, cplat_timespan timeout)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->thread_connect_read_first_packet(fd, watch, cancel, buf, max_buf, len_out, timeout);
    }

    return mock_ret;
}
