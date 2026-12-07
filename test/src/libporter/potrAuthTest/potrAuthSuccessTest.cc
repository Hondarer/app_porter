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
struct auth_success_parameter
{
    potr_internal_auth_transport transport;
    int mode;
};

void PrintTo(const auth_success_parameter &parameter, std::ostream *stream);
void PrintTo(const auth_success_parameter &parameter, std::ostream *stream)
{
    *stream << "transport: " << parameter.transport << ", mode: " << parameter.mode;
}

std::vector<auth_success_parameter> success_parameters()
{
    std::vector<auth_success_parameter> parameters;
    for (auto transport : {POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM, POTR_INTERNAL_AUTH_TRANSPORT_STREAM})
    {
        for (int mode : {0, 1, 2})
        {
            parameters.push_back({transport, mode});
        }
    }
    return parameters;
}
class potrAuthSuccessTest : public TestWithParam<auth_success_parameter>
{
};

// CA、直接登録、その両方の構成で DTLS / TLS の相互認証と鍵導出を確認する。
TEST_P(potrAuthSuccessTest, mutual_authentication_and_export)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auto [transport, mode] = GetParam();
    auth_configuration client("client", mode, "server");
    auth_configuration server("server", mode, "client");
    auth_pair pair;
    int open_ret = pair.open(client.config, server.config, transport); // [サブ手順参照 名前=auth_pair.open 回数=PARAM]
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - pair.open() の戻り値が POTR_OK であること。
    std::array<uint8_t, POTR_CRYPTO_KEY_SIZE> client_send = {}, client_receive = {}, server_send = {},
                                              server_receive = {};
    std::array<uint8_t, POTR_CRYPTO_KEY_SIZE> other_send = {}, other_receive = {};
    const uint8_t context[] = {1, 2, 3};
    const uint8_t other_context[] = {1, 2, 4};

    // Pre-Assert
    // Act
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // Assert
    ASSERT_EQ(POTR_OK, pair.report.result); // [確認_正常系 回数=PARAM] - pair.report.result が POTR_OK であること。
    ASSERT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED,
              pair.report.client_state); // [確認_正常系 回数=PARAM] - クライアントの状態が ESTABLISHED であること。
    ASSERT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED,
              pair.report.server_state);         // [確認_正常系 回数=PARAM] - サーバーの状態が ESTABLISHED であること。
    EXPECT_LE(pair.report.largest_output, 512U); // [確認_正常系 回数=PARAM] - 最大出力長が 512 以下であること。
    EXPECT_EQ(
        POTR_OK,
        potr_internal_auth_session_export_keys(
            pair.client, context, sizeof(context), client_send.data(),
            client_receive
                .data())); // [確認_正常系 回数=PARAM] - クライアントの export_keys() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK,
              potr_internal_auth_session_export_keys(
                  pair.server, context, sizeof(context), server_send.data(),
                  server_receive
                      .data())); // [確認_正常系 回数=PARAM] - サーバーの export_keys() の戻り値が POTR_OK であること。
    EXPECT_EQ(client_send,
              server_send); // [確認_正常系 回数=PARAM] - クライアントからサーバー方向の鍵が両端で一致すること。
    EXPECT_EQ(client_receive,
              server_receive); // [確認_正常系 回数=PARAM] - サーバーからクライアント方向の鍵が両端で一致すること。
    EXPECT_NE(client_send, client_receive); // [確認_正常系 回数=PARAM] - 2 方向の鍵が異なること。
    EXPECT_EQ(
        POTR_OK,
        potr_internal_auth_session_export_keys(
            pair.client, other_context, sizeof(other_context), other_send.data(),
            other_receive
                .data())); // [確認_正常系 回数=PARAM] - 異なる文脈の export_keys() の戻り値が POTR_OK であること。
    EXPECT_NE(client_send,
              other_send); // [確認_正常系 回数=PARAM] - 文脈を変えるとクライアントからサーバー方向の鍵が変わること。
    EXPECT_NE(client_receive,
              other_receive); // [確認_正常系 回数=PARAM] - 文脈を変えるとサーバーからクライアント方向の鍵が変わること。
    EXPECT_STREQ("",
                 potr_internal_auth_session_failure_reason(
                     pair.client)); // [確認_正常系 回数=PARAM] - 確立したクライアントの失敗理由が空文字列であること。
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(transports_and_trust, potrAuthSuccessTest, ValuesIn(success_parameters()));
} // namespace
