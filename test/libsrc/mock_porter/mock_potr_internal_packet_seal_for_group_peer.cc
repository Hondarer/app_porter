#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_packet_seal_for_group_peer, potr_context *ctx,
               const struct potr_internal_peer_context *peer, const potr_packet *packet, uint8_t *wire,
               size_t *wire_size)
{
    int mock_ret = POTR_OK;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_packet_seal_for_group_peer(ctx, peer, packet, wire, wire_size);
    }

    return mock_ret;
}
