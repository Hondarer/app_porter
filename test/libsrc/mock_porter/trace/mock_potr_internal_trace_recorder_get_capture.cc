#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_trace_recorder_get_capture, const potr_internal_trace_recorder *recorder,
               potr_internal_trace_capture *capture_out)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_trace_recorder_get_capture(recorder, capture_out);
    }
    else if (capture_out != nullptr)
    {
        *capture_out = {};
    }

    return mock_ret;
}
