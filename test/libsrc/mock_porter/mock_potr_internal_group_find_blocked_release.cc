#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(const potr_internal_released_session_entry *, potr_internal_group_find_blocked_release,
               const potr_context *ctx, potr_peer_id peer_id)
{
    const potr_internal_released_session_entry *mock_ret = nullptr;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_group_find_blocked_release(ctx, peer_id);
    }

    return mock_ret;
}
