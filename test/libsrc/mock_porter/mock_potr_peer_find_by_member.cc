#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter.h>

int delegate_real_potr_peer_find_by_member(potr_context *handle, uint32_t member_id, potr_peer_id *peer_id_out)
{
    static auto real_fn = reinterpret_cast<decltype(&potr_peer_find_by_member)>(
        resolveSharedSymbolOrExit(kLibPorterName, "potr_peer_find_by_member"));

    return real_fn(handle, member_id, peer_id_out);
}

MOCK_WEAK_IMPL(int, potr_peer_find_by_member, potr_context *handle, uint32_t member_id, potr_peer_id *peer_id_out)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_peer_find_by_member(handle, member_id, peer_id_out);
    }
    else
    {
        mock_ret = delegate_real_potr_peer_find_by_member(handle, member_id, peer_id_out);
    }

    if (getTraceLevel() > TRACE_NONE)
    {
        printf("  > %s %p, %u, %p", __func__, (void *)handle, (unsigned)member_id, (void *)peer_id_out);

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
