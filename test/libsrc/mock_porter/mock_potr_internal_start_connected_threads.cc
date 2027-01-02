#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_start_connected_threads, potr_context *ctx, int path_idx, uint64_t generation,
               const potr_internal_connected_threads_ops *ops)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_start_connected_threads(ctx, path_idx, generation, ops);
    }

    return mock_ret;
}
