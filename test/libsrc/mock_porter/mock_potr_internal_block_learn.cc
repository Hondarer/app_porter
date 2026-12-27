#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(void, potr_internal_block_learn, potr_context *ctx, const potr_internal_peer_context *peer,
               uint32_t member_id, int path_idx, uint32_t address, uint32_t session_id,
               const cplat_utc_time *session_ts)
{
    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_call->potr_internal_block_learn(ctx, peer, member_id, path_idx, address, session_id, session_ts);
    }
}
