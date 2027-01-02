#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>
#include <porter.h>

int delegate_real_potr_service_get_type(const char *config_path, int64_t service_id, potr_type *type)
{
    static auto real_fn = reinterpret_cast<decltype(&potr_service_get_type)>(
        resolveSharedSymbolOrExit(kLibPorterName, "potr_service_get_type"));

    return real_fn(config_path, service_id, type);
}

MOCK_WEAK_IMPL(int, potr_service_get_type, const char *config_path, int64_t service_id, potr_type *type)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_service_get_type(config_path, service_id, type);
    }
    else
    {
        mock_ret = delegate_real_potr_service_get_type(config_path, service_id, type);
    }

    if (getTraceLevel() > TRACE_NONE)
    {
        printf("  > %s %p, %lld, %p", __func__, (const void *)config_path, (long long)service_id, (void *)type);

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
