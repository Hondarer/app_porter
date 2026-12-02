#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>
#include <porter/protocol/receiver_report.h>

MOCK_WEAK_IMPL(int, potr_internal_receiver_flow_suppressed, potr_context *ctx, cplat_monotonic_time now,
               uint32_t next_seq, size_t *tracked, potr_internal_optional_monotonic_time *until_out)
{
    int mock_ret = 0;
    if (_mock_porter != nullptr)
    {
        mock_ret = _mock_porter->potr_internal_receiver_flow_suppressed(ctx, now, next_seq, tracked, until_out);
    }
    return mock_ret;
}
