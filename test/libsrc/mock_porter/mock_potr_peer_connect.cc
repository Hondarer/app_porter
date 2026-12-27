#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter.h>

int delegate_real_potr_peer_connect(potr_context *handle, const potr_block_peer *peer)
{
    static auto real_fn =
        reinterpret_cast<decltype(&potr_peer_connect)>(resolveSharedSymbolOrExit(kLibPorterName, "potr_peer_connect"));

    return real_fn(handle, peer);
}

MOCK_WEAK_IMPL(int, potr_peer_connect, potr_context *handle, const potr_block_peer *peer)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_peer_connect(handle, peer);
    }
    else
    {
        mock_ret = delegate_real_potr_peer_connect(handle, peer);
    }

    if (getTraceLevel() > TRACE_NONE)
    {
        printf("  > %s %p, %p", __func__, (void *)handle, (const void *)peer);

        if (getTraceLevel() >= TRACE_DETAIL)
        {
            printf(" -> %d\n", mock_ret);
        }
        else
        {
            printf("\n");
        }
    }

    return mock_ret;
}
