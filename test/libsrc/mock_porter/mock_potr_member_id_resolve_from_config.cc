#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter.h>

int delegate_real_potr_member_id_resolve_from_config(const char *config_path, int64_t service_id,
                                                     uint32_t *member_id_out)
{
    static auto real_fn = reinterpret_cast<decltype(&potr_member_id_resolve_from_config)>(
        resolveSharedSymbolOrExit(kLibPorterName, "potr_member_id_resolve_from_config"));

    return real_fn(config_path, service_id, member_id_out);
}

MOCK_WEAK_IMPL(int, potr_member_id_resolve_from_config, const char *config_path, int64_t service_id,
               uint32_t *member_id_out)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_member_id_resolve_from_config(config_path, service_id, member_id_out);
    }
    else
    {
        mock_ret = delegate_real_potr_member_id_resolve_from_config(config_path, service_id, member_id_out);
    }

    if (getTraceLevel() > TRACE_NONE)
    {
        printf("  > %s %p, %lld, %p", __func__, (const void *)config_path, (long long)service_id,
               (void *)member_id_out);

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
