#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(potr_internal_receive_notice, potr_internal_receive_notice_from_packet, const potr_packet *packet,
               uint8_t reasons)
{
    potr_internal_receive_notice mock_ret{};

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_receive_notice_from_packet(packet, reasons);
    }

    return mock_ret;
}
