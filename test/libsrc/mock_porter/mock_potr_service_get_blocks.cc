#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter.h>

int delegate_real_potr_service_get_blocks(potr_context *handle, potr_block_info *items, size_t capacity, size_t *total)
{
    static auto real_fn = reinterpret_cast<decltype(&potr_service_get_blocks)>(
        resolveSharedSymbolOrExit(kLibPorterName, "potr_service_get_blocks"));

    return real_fn(handle, items, capacity, total);
}

MOCK_WEAK_IMPL(int, potr_service_get_blocks, potr_context *handle, potr_block_info *items, size_t capacity,
               size_t *total)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_service_get_blocks(handle, items, capacity, total);
    }
    else
    {
        mock_ret = delegate_real_potr_service_get_blocks(handle, items, capacity, total);
    }

    if (getTraceLevel() > TRACE_NONE)
    {
        printf("  > %s %p, %p, %zu, %p", __func__, (void *)handle, (void *)items, capacity, (void *)total);

        if (getTraceLevel() >= TRACE_DETAIL)
        {
            printf(" -> %d\n", mock_ret);
        }
        else
        {
            printf("\n");
        }
    }

    return mock_ret;
}
