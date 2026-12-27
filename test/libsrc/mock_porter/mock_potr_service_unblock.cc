#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter.h>

int delegate_real_potr_service_unblock(potr_context *handle, const potr_block_peer *peer, size_t path_index)
{
    static auto real_fn = reinterpret_cast<decltype(&potr_service_unblock)>(
        resolveSharedSymbolOrExit(kLibPorterName, "potr_service_unblock"));

    return real_fn(handle, peer, path_index);
}

MOCK_WEAK_IMPL(int, potr_service_unblock, potr_context *handle, const potr_block_peer *peer, size_t path_index)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_service_unblock(handle, peer, path_index);
    }
    else
    {
        mock_ret = delegate_real_potr_service_unblock(handle, peer, path_index);
    }

    if (getTraceLevel() > TRACE_NONE)
    {
        printf("  > %s %p, %p, %zu", __func__, (void *)handle, (const void *)peer, path_index);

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
