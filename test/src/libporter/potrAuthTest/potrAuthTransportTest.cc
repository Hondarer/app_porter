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
struct transport_parameter
{
    potr_internal_auth_transport transport;
};

void PrintTo(const transport_parameter &parameter, std::ostream *stream);
void PrintTo(const transport_parameter &parameter, std::ostream *stream)
{
    *stream << "transport: " << parameter.transport;
}

class potrAuthTransportTest : public TestWithParam<transport_parameter>
{
};

TEST_P(potrAuthTransportTest, pin_accepts_independently_of_ca_name_and_revocation)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 2, "revoked");
    auth_configuration server("revoked", 2, "client");
    std::string crl = data_path("crl.pem");
    const char *names[] = {"unmatched"};
    client.config.crl_file = crl.c_str();
    client.config.peer_names = names;
    client.config.peer_name_count = 1;
    auth_pair pair;
    int open_ret =
        pair.open(client.config, server.config, GetParam().transport); // [サブ手順参照 名前=auth_pair.open 回数=PARAM]
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - pair.open() の戻り値が POTR_OK であること。

    // Pre-Assert
    // Act
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // Assert
    EXPECT_EQ(POTR_OK, pair.report.result); // [確認_正常系 回数=PARAM] - pair.report.result が POTR_OK であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED,
              pair.report.client_state); // [確認_正常系 回数=PARAM] - クライアントの状態が ESTABLISHED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED,
              pair.report.server_state); // [確認_正常系 回数=PARAM] - サーバーの状態が ESTABLISHED であること。
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

TEST_P(potrAuthTransportTest, ca_accepts_when_direct_registration_does_not_match)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 2, "unregistered");
    auth_configuration server("server", 2, "unregistered");
    auth_pair pair;
    int open_ret =
        pair.open(client.config, server.config, GetParam().transport); // [サブ手順参照 名前=auth_pair.open 回数=PARAM]
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - pair.open() の戻り値が POTR_OK であること。

    // Pre-Assert
    // Act
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // Assert
    EXPECT_EQ(POTR_OK, pair.report.result); // [確認_正常系 回数=PARAM] - pair.report.result が POTR_OK であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED,
              pair.report.client_state); // [確認_正常系 回数=PARAM] - クライアントの状態が ESTABLISHED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED,
              pair.report.server_state); // [確認_正常系 回数=PARAM] - サーバーの状態が ESTABLISHED であること。
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

TEST_P(potrAuthTransportTest, expired_certificate_is_rejected_even_when_registered)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 1, "expired");
    auth_configuration server("expired", 1, "client");
    auth_pair pair;
    int open_ret =
        pair.open(client.config, server.config, GetParam().transport); // [サブ手順参照 名前=auth_pair.open 回数=PARAM]
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - pair.open() の戻り値が POTR_OK であること。

    // Pre-Assert
    // Act
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // Assert
    EXPECT_EQ(POTR_OK, pair.report.result); // [確認_異常系 回数=PARAM] - pair.report.result が POTR_OK であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_FAILED,
              pair.report.client_state); // [確認_異常系 回数=PARAM] - クライアントの状態が FAILED であること。
    EXPECT_THAT(potr_internal_auth_session_failure_reason(pair.client),
                HasSubstr("expired")); // [確認_異常系 回数=PARAM] - 失敗理由が expired を含むこと。
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

TEST_P(potrAuthTransportTest, requires_peer_certificate)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 0, "server");
    auth_configuration server("server", 0, "client");
    auth_pair pair;
    // [状態] - クライアントの読み込みだけを省き、証明書を持たない SSL_CTX を作る。
    ON_CALL(mock_openssl, SSL_CTX_use_certificate(_, _, _, _, _))
        .WillByDefault(Return(1)); // [状態] - SSL_CTX_use_certificate() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_openssl, SSL_CTX_use_PrivateKey(_, _, _, _, _))
        .WillByDefault(Return(1)); // [状態] - SSL_CTX_use_PrivateKey() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_openssl, SSL_CTX_check_private_key(_, _, _, _))
        .WillByDefault(Return(1)); // [状態] - SSL_CTX_check_private_key() から 1 を返すように既定動作を設定する。
    ASSERT_EQ(
        POTR_OK,
        potr_internal_auth_credentials_create(
            &client.config, GetParam().transport,
            &pair.client_credentials)); // [状態確認] - 証明書なしの credentials_create() の戻り値が POTR_OK であること。
    ON_CALL(mock_openssl, SSL_CTX_use_certificate(_, _, _, _, _))
        .WillByDefault(Invoke(delegate_real_SSL_CTX_use_certificate));
    // [状態] - SSL_CTX_use_certificate() から OpenSSL の処理へ委譲するように既定動作を設定する。
    ON_CALL(mock_openssl, SSL_CTX_use_PrivateKey(_, _, _, _, _))
        .WillByDefault(Invoke(delegate_real_SSL_CTX_use_PrivateKey));
    // [状態] - SSL_CTX_use_PrivateKey() から OpenSSL の処理へ委譲するように既定動作を設定する。
    ON_CALL(mock_openssl, SSL_CTX_check_private_key(_, _, _, _))
        .WillByDefault(Invoke(delegate_real_SSL_CTX_check_private_key));
    // [状態] - SSL_CTX_check_private_key() から OpenSSL の処理へ委譲するように既定動作を設定する。
    ASSERT_EQ(
        POTR_OK,
        potr_internal_auth_credentials_create(
            &server.config, GetParam().transport,
            &pair.server_credentials)); // [状態確認] - サーバーの credentials_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_internal_auth_session_create(
                  pair.client_credentials, POTR_INTERNAL_AUTH_ROLE_CLIENT, 512,
                  &pair.client)); // [状態確認] - クライアントの session_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_session_create(
                           pair.server_credentials, POTR_INTERNAL_AUTH_ROLE_SERVER, 512,
                           &pair.server)); // [状態確認] - サーバーの session_create() の戻り値が POTR_OK であること。

    // Pre-Assert
    // Act
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // Assert
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_FAILED,
              pair.report.server_state); // [確認_異常系 回数=PARAM] - サーバーの状態が FAILED であること。
    EXPECT_THAT(
        potr_internal_auth_session_failure_reason(pair.server),
        HasSubstr(
            "certificate missing")); // [確認_異常系 回数=PARAM] - サーバーの失敗理由が certificate missing を含むこと。
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

TEST_P(potrAuthTransportTest, export_requires_established_and_preserves_output_on_failure)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 0, "server");
    auth_configuration server("server", 0, "client");
    auth_pair pair;
    int open_ret =
        pair.open(client.config, server.config, GetParam().transport); // [サブ手順参照 名前=auth_pair.open 回数=PARAM]
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - pair.open() の戻り値が POTR_OK であること。
    std::array<uint8_t, POTR_CRYPTO_KEY_SIZE> first, second;
    first.fill(0xa5);
    second.fill(0x5a);
    auto original_first = first;
    auto original_second = second;

    // Pre-Assert
    // Act
    int actual_ret = potr_internal_auth_session_export_keys(pair.client, nullptr, 0, first.data(),
                                                            second.data()); // [手順] - 確立前に鍵を導出する。

    // Assert
    EXPECT_EQ(
        POTR_ERR_UNSUPPORTED,
        actual_ret); // [確認_異常系 回数=PARAM] - 確立前の export_keys() の戻り値が POTR_ERR_UNSUPPORTED であること。
    EXPECT_EQ(original_first, first);   // [確認_異常系 回数=PARAM] - 第 1 出力が変わらないこと。
    EXPECT_EQ(original_second, second); // [確認_異常系 回数=PARAM] - 第 2 出力が変わらないこと。

    // Act_2
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]
    ASSERT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED,
              pair.report.client_state); // [状態確認] - クライアントの状態が ESTABLISHED であること。
    ON_CALL(mock_openssl, SSL_export_keying_material(_, _, _, _, _, _, _, _, _, _, _))
        .WillByDefault(DoAll(SetArrayArgument<4>(original_first.begin(), original_first.end()),
                             Return(0))); // [状態] - 導出途中で失敗させる。
    actual_ret = potr_internal_auth_session_export_keys(pair.client, nullptr, 0, first.data(),
                                                        second.data()); // [手順] - 鍵の導出を失敗させる。

    // Assert_2
    EXPECT_EQ(
        POTR_ERR_UNKNOWN,
        actual_ret); // [確認_異常系 回数=PARAM] - 導出失敗時の export_keys() の戻り値が POTR_ERR_UNKNOWN であること。
    EXPECT_EQ(original_first, first);   // [確認_異常系 回数=PARAM] - 導出失敗時も第 1 出力が変わらないこと。
    EXPECT_EQ(original_second, second); // [確認_異常系 回数=PARAM] - 導出失敗時も第 2 出力が変わらないこと。
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

// 相手に証明書を拒否された側の失敗理由が、汎用の理由に OpenSSL の理由の文字列を付けたものになることの確認
TEST_P(potrAuthTransportTest, rejected_side_failure_reason_includes_openssl_reason)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 0, "server");
    auth_configuration server("foreign", 0, "client");
    // [状態] - サーバーが信頼されない CA の証明書を使い、クライアントがサーバー証明書を拒否する構成を用意する。
    auth_pair pair;
    int open_ret =
        pair.open(client.config, server.config, GetParam().transport); // [サブ手順参照 名前=auth_pair.open 回数=PARAM]
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - pair.open() の戻り値が POTR_OK であること。
    pair.exchange();              // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]
    ASSERT_EQ(POTR_INTERNAL_AUTH_STATE_FAILED,
              pair.report.client_state); // [状態確認] - クライアントの状態が FAILED であること。
    potr_internal_auth_state server_state = pair.report.server_state;

    // Pre-Assert
    // Act
    pair.transfer(pair.client, pair.server,
                  server_state); // [手順] - クライアントの拒否の通知 (アラート) をサーバーへ渡す。

    // Assert
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_FAILED,
              server_state); // [確認_異常系 回数=PARAM] - サーバーの状態が FAILED であること。
    EXPECT_THAT(
        potr_internal_auth_session_failure_reason(pair.server),
        HasSubstr(
            "handshake failed or peer rejected certificate (OpenSSL: ")); // [確認_異常系 回数=PARAM] - サーバーの失敗理由が汎用の理由と OpenSSL の理由の文字列を含むこと。
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

// OpenSSL の理由の文字列が得られない場合は、失敗理由に OpenSSL のエラー コードを付けることの確認
TEST_P(potrAuthTransportTest, rejected_side_failure_reason_includes_openssl_code_without_reason_text)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 0, "server");
    auth_configuration server("foreign", 0, "client");
    // [状態] - サーバーが信頼されない CA の証明書を使い、クライアントがサーバー証明書を拒否する構成を用意する。
    ON_CALL(mock_openssl, ERR_reason_error_string(_, _, _, _)).WillByDefault(Return(nullptr));
    // [状態] - ERR_reason_error_string() から nullptr (未登録のコード) を返すように既定動作を設定する。
    auth_pair pair;
    int open_ret =
        pair.open(client.config, server.config, GetParam().transport); // [サブ手順参照 名前=auth_pair.open 回数=PARAM]
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - pair.open() の戻り値が POTR_OK であること。
    pair.exchange();              // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]
    ASSERT_EQ(POTR_INTERNAL_AUTH_STATE_FAILED,
              pair.report.client_state); // [状態確認] - クライアントの状態が FAILED であること。
    potr_internal_auth_state server_state = pair.report.server_state;

    // Pre-Assert
    // Act
    pair.transfer(pair.client, pair.server,
                  server_state); // [手順] - クライアントの拒否の通知 (アラート) をサーバーへ渡す。

    // Assert
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_FAILED,
              server_state); // [確認_異常系 回数=PARAM] - サーバーの状態が FAILED であること。
    EXPECT_THAT(
        potr_internal_auth_session_failure_reason(pair.server),
        HasSubstr(
            "handshake failed or peer rejected certificate (OpenSSL error 0x")); // [確認_異常系 回数=PARAM] - サーバーの失敗理由が汎用の理由と OpenSSL のエラー コードを含むこと。
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(transports, potrAuthTransportTest,
                         Values(transport_parameter{POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM},
                                transport_parameter{POTR_INTERNAL_AUTH_TRANSPORT_STREAM}));
} // namespace
