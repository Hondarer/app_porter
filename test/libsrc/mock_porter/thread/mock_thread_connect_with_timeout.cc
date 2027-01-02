#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(cplat_socket, thread_connect_with_timeout, potr_context *ctx, int path_idx,
               cplat_socket_wait_cancel *cancel, cplat_socket_watch **watch_out)
{
    cplat_socket mock_ret = CPLAT_INVALID_SOCKET;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->thread_connect_with_timeout(ctx, path_idx, cancel, watch_out);
    }

    return mock_ret;
}
