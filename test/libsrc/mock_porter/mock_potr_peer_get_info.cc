#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter.h>

int delegate_real_potr_peer_get_info(potr_context *handle, potr_peer_id peer_id, potr_peer_info *info_out)
{
    static auto real_fn = reinterpret_cast<decltype(&potr_peer_get_info)>(
        resolveSharedSymbolOrExit(kLibPorterName, "potr_peer_get_info"));

    return real_fn(handle, peer_id, info_out);
}

MOCK_WEAK_IMPL(int, potr_peer_get_info, potr_context *handle, potr_peer_id peer_id, potr_peer_info *info_out)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_peer_get_info(handle, peer_id, info_out);
    }
    else
    {
        mock_ret = delegate_real_potr_peer_get_info(handle, peer_id, info_out);
    }

    if (getTraceLevel() > TRACE_NONE)
    {
        printf("  > %s %p, %llu, %p", __func__, (void *)handle, (unsigned long long)peer_id, (void *)info_out);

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
