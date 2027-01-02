#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_certificate_key, potr_context *ctx, const potr_internal_tx_session *session,
               const potr_packet *packet, int sending, uint8_t *key, uint8_t *key_number_out)
{
    int mock_ret = POTR_ERR_DISCONNECTED;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_certificate_key(ctx, session, packet, sending, key, key_number_out);
    }

    return mock_ret;
}
