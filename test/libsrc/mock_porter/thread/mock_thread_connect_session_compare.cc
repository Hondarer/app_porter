#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(tcp_session_cmp, thread_connect_session_compare, const potr_context *ctx, const potr_packet *pkt)
{
    tcp_session_cmp mock_ret = TCP_SESSION_NEW;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->thread_connect_session_compare(ctx, pkt);
    }

    return mock_ret;
}
