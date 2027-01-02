#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_certificate_key_for_peer, potr_context *ctx,
               const struct potr_internal_peer_context *peer, int sending, uint8_t *key)
{
    int mock_ret = POTR_ERR_DISCONNECTED;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_certificate_key_for_peer(ctx, peer, sending, key);
    }

    return mock_ret;
}
