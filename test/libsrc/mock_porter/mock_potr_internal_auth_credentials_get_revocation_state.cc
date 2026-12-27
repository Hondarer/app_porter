#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_porter.h>
#include <porter/porter_result.h>

MOCK_WEAK_IMPL(potr_internal_auth_revocation_state, potr_internal_auth_credentials_get_revocation_state,
               const potr_internal_auth_credentials *credentials)
{
    potr_internal_auth_revocation_state mock_ret = POTR_INTERNAL_AUTH_REVOCATION_STATE_NO_LIMIT;

    if (auto mock_call = TESTFW_MOCK_ACQUIRE(_mock_porter); mock_call)
    {
        mock_ret = mock_call->potr_internal_auth_credentials_get_revocation_state(credentials);
    }

    return mock_ret;
}
