#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_auth_session_receive, potr_internal_auth_session *session, const uint8_t *in,
               const size_t in_size, potr_internal_auth_state *state_out)
{
    int mock_ret = 0;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_auth_session_receive(session, in, in_size, state_out);
    }

    return mock_ret;
}
