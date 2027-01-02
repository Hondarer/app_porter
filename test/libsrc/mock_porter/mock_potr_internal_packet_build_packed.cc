#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_packet_build_packed, potr_packet *out, const potr_internal_packet_session_hdr *shdr,
               uint32_t seq_num, const void *packed_payload, size_t payload_size, uint32_t window_size)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret =
            mock_call->potr_internal_packet_build_packed(out, shdr, seq_num, packed_payload, payload_size, window_size);
    }

    return mock_ret;
}
