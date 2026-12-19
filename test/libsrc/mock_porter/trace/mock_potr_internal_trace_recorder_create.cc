#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, potr_internal_trace_recorder_create, const char *trace_path, int64_t service_id, potr_type type,
               potr_internal_trace_recorder **recorder_out)
{
    int mock_ret = POTR_OK;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_trace_recorder_create(trace_path, service_id, type, recorder_out);
    }
    else if (recorder_out != nullptr)
    {
        *recorder_out = nullptr;
    }

    return mock_ret;
}
