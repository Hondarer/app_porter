#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

MOCK_WEAK_IMPL(int, potr_internal_auth_session_get_timeout, potr_internal_auth_session *session, int *has_timeout_out,
               cplat_timespan *timeout_out)
{
    int mock_ret = 0;
    if (_mock_porter != nullptr)
    {
        mock_ret = _mock_porter->potr_internal_auth_session_get_timeout(session, has_timeout_out, timeout_out);
    }
    return mock_ret;
}
