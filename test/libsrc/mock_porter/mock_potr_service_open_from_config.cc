#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>
#include <porter.h>

int delegate_real_potr_service_open_from_config(const char *config_path, int64_t service_id, potr_role role,
                                                potr_recv_fn callback, potr_context **handle)
{
    static auto real_fn = reinterpret_cast<decltype(&potr_service_open_from_config)>(
        resolveSharedSymbolOrExit(kLibPorterName, "potr_service_open_from_config"));

    return real_fn(config_path, service_id, role, callback, handle);
}

MOCK_WEAK_IMPL(int, potr_service_open_from_config, const char *config_path, int64_t service_id, potr_role role,
               potr_recv_fn callback, potr_context **handle)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_service_open_from_config(config_path, service_id, role, callback, handle);
    }
    else
    {
        mock_ret = delegate_real_potr_service_open_from_config(config_path, service_id, role, callback, handle);
    }

    if (getTraceLevel() > TRACE_NONE)
    {
        printf("  > %s %p, %lld, %d, %p, %p", __func__, (const void *)config_path, (long long)service_id, (int)role,
               (void *)callback, (void *)handle);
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
