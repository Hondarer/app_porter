#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_flow_control_resolve, const potr_service_def *service,
               const potr_global_config *global, potr_role role, const potr_time_setting *effective_health_interval,
               potr_internal_flow_control_config *config)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret =
            mock_call->potr_internal_flow_control_resolve(service, global, role, effective_health_interval, config);
    }

    return mock_ret;
}
