#include <testfw.h>
#include <mock_openssl.h>
#include <mock_cplat.h>
#include <mock_stdio.h>
#include <mock_string.h>
#include <porter/porter_result.h>
#include <porter/security/potr_auth.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <ostream>
#include <vector>

#include "potrAuthTestSupport.h"

namespace
{
struct rejection_case
{
    const char *identity;
    const char *name;
    const char *reason;
    int mode;
    bool use_crl;
    uint8_t padding[3] = {};

    rejection_case(const char *id, int m, const char *n, bool crl, const char *r)
        : identity(id), name(n), reason(r), mode(m), use_crl(crl)
    {
    }
};
struct rejection_parameter
{
    rejection_case rejection;
    potr_internal_auth_transport transport;
    bool reject_client;
    uint8_t padding[3] = {};

    rejection_parameter(potr_internal_auth_transport t, const rejection_case &r, bool rc)
        : rejection(r), transport(t), reject_client(rc)
    {
    }
};

void PrintTo(const rejection_parameter &parameter, std::ostream *stream);
void PrintTo(const rejection_parameter &parameter, std::ostream *stream)
{
    const rejection_case &rejection = parameter.rejection;
    *stream << "transport: " << parameter.transport << ", rejection: {identity: \"" << rejection.identity
            << "\", mode: " << rejection.mode << ", name: ";
    if (rejection.name == nullptr)
    {
        *stream << "nullptr";
    }
    else
    {
        *stream << '"' << rejection.name << '"';
    }
    *stream << ", use_crl: " << rejection.use_crl << ", reason: \"" << rejection.reason
            << "\"}, reject_client: " << parameter.reject_client;
}

std::vector<rejection_parameter> rejection_parameters()
{
    const rejection_case cases[] = {{"foreign", 0, nullptr, false, "untrusted CA"},
                                    {"server", 0, "unmatched", false, "name mismatch"},
                                    {"expired", 0, nullptr, false, "expired"},
                                    {"expired", 1, nullptr, false, "expired"},
                                    {"revoked", 0, nullptr, true, "revoked"},
                                    {"unregistered", 1, nullptr, false, "not registered"},
                                    {"same_key", 1, nullptr, false, "not registered"},
                                    {"wildcard", 0, "child.porter.test", false, "name mismatch"},
                                    {"common_name", 0, "porter.test", false, "name mismatch"},
                                    {"client", 0, "PORTER.TEST", false, "name mismatch"},
                                    {"server", 0, "urn:porter", false, "name mismatch"}};
    std::vector<rejection_parameter> parameters;
    for (auto transport : {POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM, POTR_INTERNAL_AUTH_TRANSPORT_STREAM})
    {
        for (const auto &rejection : cases)
        {
            for (bool reject_client : {false, true})
            {
                parameters.push_back({transport, rejection, reject_client});
            }
        }
    }
    return parameters;
}
class potrAuthRejectionTest : public TestWithParam<rejection_parameter>
{
};

// 同じ拒否条件をクライアント証明書とサーバー証明書の双方へ適用する。
TEST_P(potrAuthRejectionTest, rejects_certificate_with_reason)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    const auto &parameter = GetParam();
    const potr_internal_auth_transport transport = parameter.transport;
    const rejection_case &rejection = parameter.rejection;
    const bool reject_client = parameter.reject_client;
    const char *client_identity = "client";
    const char *server_identity = rejection.identity;
    if (reject_client)
    {
        client_identity = rejection.identity;
        server_identity = "server";
    }
    auth_configuration client(client_identity, rejection.mode, "server");
    auth_configuration server(server_identity, rejection.mode, "client");
    potr_internal_auth_config *verifier = &client.config;
    if (reject_client)
    {
        verifier = &server.config;
    }
    const char *names[] = {rejection.name};
    if (rejection.name != nullptr)
    {
        verifier->peer_names = names;
        verifier->peer_name_count = 1;
    }
    std::string crl = data_path("crl.pem");
    if (rejection.use_crl)
    {
        verifier->crl_file = crl.c_str();
    }
    auth_pair pair;
    int open_ret = pair.open(client.config, server.config, transport); // [サブ手順参照 名前=auth_pair.open 回数=PARAM]
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - pair.open() の戻り値が POTR_OK であること。

    // Pre-Assert
    // Act
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]
    potr_internal_auth_state state = pair.report.client_state;
    potr_internal_auth_session *session = pair.client;
    if (reject_client)
    {
        state = pair.report.server_state;
        session = pair.server;
    }

    // Assert
    EXPECT_EQ(
        POTR_OK,
        pair.report.result); // [確認_異常系 回数=PARAM] - 認証の拒否時も pair.report.result が POTR_OK であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_FAILED,
              state); // [確認_異常系 回数=PARAM] - 証明書を検証した側の状態が FAILED であること。
    EXPECT_THAT(potr_internal_auth_session_failure_reason(session),
                HasSubstr(rejection.reason)); // [確認_異常系 回数=PARAM] - 失敗理由が rejection.reason を含むこと。
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(transports_and_reasons, potrAuthRejectionTest, ValuesIn(rejection_parameters()));
} // namespace
