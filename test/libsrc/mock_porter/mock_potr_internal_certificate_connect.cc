#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_certificate_connect, potr_context *ctx, cplat_socket socket,
               cplat_socket_watch *watch, cplat_socket_wait_cancel *cancel, int path_idx, const potr_packet *first,
               const uint8_t *first_wire)
{
    int mock_ret = POTR_OK;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret =
            mock_call->potr_internal_certificate_connect(ctx, socket, watch, cancel, path_idx, first, first_wire);
    }

    return mock_ret;
}
