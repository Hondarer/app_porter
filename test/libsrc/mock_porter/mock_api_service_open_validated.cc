#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(int, api_service_open_validated, const potr_global_config *global, const potr_service_def *service,
               potr_role role, uint32_t member_id, const char *const *bind_addrs, size_t bind_addr_count,
               const potr_block_entry *blocks, size_t block_count, potr_recv_fn callback, potr_context **handle,
               const char *trace_config_path)
{
    int mock_ret = POTR_OK;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->api_service_open_validated(global, service, role, member_id, bind_addrs, bind_addr_count,
                                                         blocks, block_count, callback, handle, trace_config_path);
    }

    return mock_ret;
}
