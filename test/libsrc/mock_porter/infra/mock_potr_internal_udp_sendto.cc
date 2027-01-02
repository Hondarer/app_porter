#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_udp_sendto, potr_context *ctx, int path_idx, const void *buf, size_t size,
               const cplat_ipv4_endpoint *endpoint, cplat_error *detail_out)
{
    int mock_ret = POTR_OK;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_udp_sendto(ctx, path_idx, buf, size, endpoint, detail_out);
    }

    return mock_ret;
}
