#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_openssl.h>
#include <ostream>
#include <string>
#include <vector>
#include "potrAuthTestSupport.h"

namespace
{
/** 相手の証明書を信頼する方法 (auth_configuration の mode) と、セッションに期待する証明書名の組です。 */
struct expected_name_parameter
{
    const char *name;
    const char *expected_name;
    int mode;
    potr_internal_auth_state expected_state;
};

void PrintTo(const expected_name_parameter &parameter, std::ostream *stream);
void PrintTo(const expected_name_parameter &parameter, std::ostream *stream)
{
    *stream << "name: \"" << parameter.name << "\", mode: " << parameter.mode << ", expected_name: ";
    if (parameter.expected_name == nullptr)
    {
        *stream << "nullptr";
    }
    else
    {
        *stream << '"' << parameter.expected_name << '"';
    }
    *stream << ", expected_state: " << parameter.expected_state;
}

class potrAuthExpectedNameTest : public TestWithParam<expected_name_parameter>
{
};

// セッションに期待する証明書名を、CA による検証と直接登録のどちらでも照合し、名前がなければ直接登録の一致だけで受理することの確認
TEST_P(potrAuthExpectedNameTest, checks_expected_name_for_ca_and_pinned)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    const expected_name_parameter &parameter = GetParam();
    auth_configuration client("client", parameter.mode, "server");
    auth_configuration server("server", parameter.mode, "client");
    auth_pair pair;
    int open_ret = pair.open(client.config, server.config,
                             POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM); // [サブ手順参照 名前=auth_pair.open 回数=PARAM]
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - pair.open() の戻り値が POTR_OK であること。
    // [状態] - サーバーの session に、SAN の DNS 名が "porter.test" のクライアント証明書に期待する名前を設定する。
    int set_ret = potr_internal_auth_session_set_expected_peer_name(pair.server, parameter.expected_name);
    // [状態確認] - potr_internal_auth_session_set_expected_peer_name() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, set_ret);

    // Pre-Assert

    // Act
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // Assert
    // [確認_正常系 回数=PARAM] - サーバーの状態が parameter.expected_state であること。
    EXPECT_EQ(parameter.expected_state, pair.report.server_state);
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(
    trust_and_name, potrAuthExpectedNameTest,
    Values(expected_name_parameter{"ca_match", "porter.test", 0, POTR_INTERNAL_AUTH_STATE_ESTABLISHED},
           expected_name_parameter{"ca_mismatch", "urn:porter:peer", 0, POTR_INTERNAL_AUTH_STATE_FAILED},
           expected_name_parameter{"pinned_match", "porter.test", 1, POTR_INTERNAL_AUTH_STATE_ESTABLISHED},
           expected_name_parameter{"pinned_mismatch", "urn:porter:peer", 1, POTR_INTERNAL_AUTH_STATE_FAILED},
           expected_name_parameter{"pinned_without_name", nullptr, 1, POTR_INTERNAL_AUTH_STATE_ESTABLISHED},
           expected_name_parameter{"both_mismatch", "urn:porter:peer", 2, POTR_INTERNAL_AUTH_STATE_FAILED}),
    [](const TestParamInfo<expected_name_parameter> &param_info) { return std::string(param_info.param.name); });
} // namespace
