#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <cinttypes>
#include <testfw.h>
#include <mock_porter.h>
#include <porter.h>

int delegate_real_potr_service_send(potr_context *handle, potr_peer_id peer_id, const void *data, size_t size,
                                    int flags, potr_send_results *results)
{
    static auto real_fn =
        reinterpret_cast<decltype(&potr_service_send)>(resolveSharedSymbolOrExit(kLibPorterName, "potr_service_send"));

    return real_fn(handle, peer_id, data, size, flags, results);
}

MOCK_WEAK_IMPL(int, potr_service_send, potr_context *handle, potr_peer_id peer_id, const void *data, size_t size,
               int flags, potr_send_results *results)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_service_send(handle, peer_id, data, size, flags, results);
    }
    else
    {
        mock_ret = delegate_real_potr_service_send(handle, peer_id, data, size, flags, results);
    }

    if (getTraceLevel() > TRACE_NONE)
    {
        printf("  > %s %p, %" PRIu64 ", %p, %zu, %d, %p", __func__, (void *)handle, peer_id, data, size, flags,
               (void *)results);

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
