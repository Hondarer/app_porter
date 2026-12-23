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
TEST(potrAuthTest, datagram_loss_retransmits_after_real_timeout)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 0, "server");
    auth_configuration server("server", 0, "client");
    auth_pair pair;
    int open_ret = pair.open(client.config, server.config, POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM,
                             256); // [サブ手順参照 名前=auth_pair.open]
    ASSERT_EQ(POTR_OK, open_ret);  // [状態確認] - pair.open() の戻り値が POTR_OK であること。
    std::array<uint8_t, 65536> output = {};
    size_t length = 0;
    int has_timeout = 0;
    cplat_timespan timeout = cplat_timespan_zero();
    cplat_timespan maximum_timeout = {5, 0};
    int timeout_order = 0;
    potr_internal_auth_state state;
    // [状態確認] - 開始時の receive() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_session_receive(pair.client, nullptr, 0, &state));
    // [状態確認] - 最初の take_output() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_session_take_output(pair.client, output.data(), output.size(), &length));
    ASSERT_GT(length, 0U); // [状態確認] - 最初の出力長が 0 より大きいこと。
    // [状態確認] - get_timeout() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_session_get_timeout(pair.client, &has_timeout, &timeout));
    ASSERT_EQ(1, has_timeout); // [状態確認] - 再送期限があること。
    // [状態確認] - 期限の比較に成功すること。
    ASSERT_EQ(CPLAT_OK, cplat_timespan_compare(&timeout, &maximum_timeout, &timeout_order));
    ASSERT_LT(timeout_order, 0); // [状態確認] - 初回の再送期限が 5 秒より短いこと。

    // Pre-Assert
    // Act
    // [手順] - 最初のデータグラムを渡さず、OpenSSL の実時間の期限まで待機する。
    std::this_thread::sleep_for(std::chrono::seconds(timeout.tv_sec) + std::chrono::nanoseconds(timeout.tv_nsec) +
                                std::chrono::milliseconds(10));
    int actual_ret =
        potr_internal_auth_session_handle_timeout(pair.client, &state); // [手順] - 期限に到達した再送を処理する。
    size_t retransmitted_length = 0;
    int output_ret = potr_internal_auth_session_take_output(
        pair.client, output.data(), output.size(), &retransmitted_length); // [手順] - 再送データグラムを取り出す。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);        // [確認_正常系] - handle_timeout() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, output_ret);        // [確認_正常系] - 再送の take_output() の戻り値が POTR_OK であること。
    ASSERT_GT(retransmitted_length, 0U);   // [確認_正常系] - 再送の出力長が 0 より大きいこと。
    EXPECT_LE(retransmitted_length, 256U); // [確認_正常系] - 再送の出力長が 256 以下であること。

    // Act_2
    // [状態確認] - 再送を入力する receive() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_session_receive(pair.server, output.data(), retransmitted_length, &state));
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange]

    // Assert_2
    EXPECT_EQ(POTR_OK, pair.report.result); // [確認_正常系] - pair.report.result が POTR_OK であること。
    // [確認_正常系] - クライアントの状態が ESTABLISHED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.client_state);
    // [確認_正常系] - サーバーの状態が ESTABLISHED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.server_state);
    EXPECT_LE(pair.report.largest_output, 256U); // [確認_正常系] - 全出力の最大長が 256 以下であること。
}
// [サブ手順参照 名前=auth_pair.cleanup]

TEST(potrAuthTest, stream_accepts_arbitrary_fragments_and_has_no_timer)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 0, "server");
    auth_configuration server("server", 0, "client");
    auth_pair pair;
    int open_ret = pair.open(client.config, server.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
                             17); // [サブ手順参照 名前=auth_pair.open]
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - pair.open() の戻り値が POTR_OK であること。
    int has_timeout = 1;
    cplat_timespan timeout = {0, 1000000};
    potr_internal_auth_state state;

    // Pre-Assert
    // Act
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange]
    int timeout_ret = potr_internal_auth_session_get_timeout(pair.client, &has_timeout,
                                                             &timeout); // [手順] - ストリームのタイマーを取得する。
    int handle_ret =
        potr_internal_auth_session_handle_timeout(pair.client, &state); // [手順] - ストリームの期限処理を呼ぶ。

    // Assert
    // [確認_正常系] - クライアントの状態が ESTABLISHED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.client_state);
    // [確認_正常系] - サーバーの状態が ESTABLISHED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.server_state);
    EXPECT_LE(pair.report.largest_output, 17U);   // [確認_正常系] - 最大出力長が 17 以下であること。
    EXPECT_EQ(POTR_OK, timeout_ret);              // [確認_正常系] - get_timeout() の戻り値が POTR_OK であること。
    EXPECT_EQ(0, has_timeout);                    // [確認_正常系] - has_timeout が 0 であること。
    EXPECT_TRUE(cplat_timespan_is_zero(timeout)); // [確認_正常系] - timeout がゼロであること。
    EXPECT_EQ(POTR_OK, handle_ret);               // [確認_正常系] - handle_timeout() の戻り値が POTR_OK であること。
    // [確認_正常系] - 期限処理後も状態が ESTABLISHED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, state);
}
// [サブ手順参照 名前=auth_pair.cleanup]

TEST(potrAuthTest, datagram_capacity_error_preserves_whole_output)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 0, "server");
    auth_configuration server("server", 0, "client");
    auth_pair pair;
    int open_ret = pair.open(client.config, server.config,
                             POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM); // [サブ手順参照 名前=auth_pair.open]
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - pair.open() の戻り値が POTR_OK であること。
    potr_internal_auth_state state;
    // [状態確認] - 開始時の receive() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_session_receive(pair.client, nullptr, 0, &state));
    std::array<uint8_t, 1024> buffer = {};
    size_t length = 99;

    // Pre-Assert
    // Act
    int actual_ret = potr_internal_auth_session_take_output(pair.client, buffer.data(), 1,
                                                            &length); // [手順] - 容量 1 byte でデータグラムを取り出す。

    // Assert
    // [確認_異常系] - 容量不足の take_output() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, actual_ret);
    EXPECT_EQ(0U, length); // [確認_異常系] - 容量不足時の出力長が 0 であること。

    // Act_2
    actual_ret = potr_internal_auth_session_take_output(pair.client, buffer.data(), buffer.size(),
                                                        &length); // [手順] - 十分な容量で同じ出力を取り出す。

    // Assert_2
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 容量拡大後の take_output() の戻り値が POTR_OK であること。
    EXPECT_GT(length, 1U);          // [確認_正常系] - データグラムの出力長が 1 より大きいこと。
}
// [サブ手順参照 名前=auth_pair.cleanup]

TEST(potrAuthTest, credentials_validate_configuration)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration source("client", 0, "server");
    std::array<potr_internal_auth_config, 10> invalid;
    invalid.fill(source.config);
    invalid[0].cert_file = nullptr;
    invalid[1].key_file = nullptr;
    invalid[2].ca_file = nullptr;
    invalid[3].peer_name_count = 0;
    invalid[4].peer_names = nullptr;
    invalid[5].ca_file = "";
    invalid[6].cert_file = "";
    invalid[7].pinned_cert_count = 1;
    invalid[8].crl_file = "";
    const char *empty_name[] = {""};
    invalid[9].peer_names = empty_name;
    invalid[9].peer_name_count = 1;

    for (const auto &config : invalid)
    {
        potr_internal_auth_credentials *credentials = nullptr;
        // Pre-Assert
        // Act
        int actual_ret = potr_internal_auth_credentials_create(&config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
                                                               &credentials); // [手順] - 不正な設定で認証情報を作る。
        // Assert
        // [確認_異常系 回数=10] - 不正な設定の credentials_create() の戻り値が POTR_ERR_INVALID_CONFIG であること。
        EXPECT_EQ(POTR_ERR_INVALID_CONFIG, actual_ret);
        EXPECT_EQ(nullptr, credentials); // [確認_異常系 回数=10] - 不正な設定の出力が nullptr であること。
        potr_internal_auth_credentials_dispose(credentials);
    }
}

TEST(potrAuthTest, credentials_reject_missing_files_and_mismatched_key)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration missing("absent", 0, "server");
    auth_configuration mismatch("client", 0, "server");
    std::string other_key = data_path("server-key.pem");
    mismatch.config.key_file = other_key.c_str();
    potr_internal_auth_credentials *credentials = nullptr;

    // Pre-Assert
    // Act
    int missing_ret = potr_internal_auth_credentials_create(&missing.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
                                                            &credentials); // [手順] - 存在しないファイルを読み込む。
    int mismatch_ret =
        potr_internal_auth_credentials_create(&mismatch.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
                                              &credentials); // [手順] - 証明書と対応しない秘密鍵を読み込む。

    // Assert
    // [確認_異常系] - 不在ファイルの credentials_create() の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, missing_ret);
    // [確認_異常系] - 鍵が対応しない credentials_create() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, mismatch_ret);
    EXPECT_EQ(nullptr, credentials); // [確認_異常系] - 失敗時の出力が nullptr であること。
}

TEST(potrAuthTest, injects_context_and_certificate_loading_failures)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 0, "server");
    potr_internal_auth_credentials *credentials = nullptr;
    ON_CALL(mock_openssl, SSL_CTX_new(_, _, _, _))
        .WillByDefault(Return(nullptr)); // [状態] - SSL_CTX の生成を失敗させる。

    // Pre-Assert
    // Act
    int context_ret = potr_internal_auth_credentials_create(&client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
                                                            &credentials); // [手順] - SSL_CTX の生成失敗を注入する。
    ON_CALL(mock_openssl, SSL_CTX_new(_, _, _, _))
        .WillByDefault(Invoke(
            delegate_real_SSL_CTX_new)); // [状態] - SSL_CTX_new() から OpenSSL の処理へ委譲するように既定動作を設定する。
    ON_CALL(mock_openssl, SSL_CTX_use_certificate(_, _, _, _, _))
        .WillByDefault(Return(0)); // [状態] - エラー キューが空のまま自端の証明書の登録を失敗させる。
    int certificate_ret =
        potr_internal_auth_credentials_create(&client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
                                              &credentials); // [手順] - 自端の証明書の登録失敗を注入する。
    // [状態] - SSL_CTX_use_certificate() から OpenSSL の処理へ委譲するように既定動作を設定する。
    ON_CALL(mock_openssl, SSL_CTX_use_certificate(_, _, _, _, _))
        .WillByDefault(Invoke(delegate_real_SSL_CTX_use_certificate));
    auth_configuration pinned("client", 1, "server");
    ON_CALL(mock_openssl, PEM_read_bio_X509(_, _, _, _, _, _, _))
        .WillByDefault(Return(nullptr)); // [状態] - エラー キューが空のまま直接登録する証明書の解析を失敗させる。
    int pin_ret = potr_internal_auth_credentials_create(&pinned.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
                                                        &credentials); // [手順] - 直接登録の解析失敗を注入する。

    // Assert
    // [確認_異常系] - SSL_CTX の生成失敗時の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, context_ret);
    // [確認_異常系] - 分類情報のない証明書登録失敗時の戻り値が POTR_ERR_UNKNOWN であること。
    EXPECT_EQ(POTR_ERR_UNKNOWN, certificate_ret);
    // [確認_異常系] - 分類情報のない直接登録の解析失敗時の戻り値が POTR_ERR_UNKNOWN であること。
    EXPECT_EQ(POTR_ERR_UNKNOWN, pin_ret);
    EXPECT_EQ(nullptr, credentials); // [確認_異常系] - 失敗時の出力が nullptr であること。
}

TEST(potrAuthTest, injects_session_creation_failure)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 0, "server");
    auth_pair pair;
    // [状態確認] - credentials_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_credentials_create(&client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
                                                             &pair.client_credentials));
    ON_CALL(mock_openssl, SSL_new(_, _, _, _)).WillByDefault(Return(nullptr)); // [状態] - SSL の生成を失敗させる。

    // Pre-Assert
    // Act
    int actual_ret = potr_internal_auth_session_create(pair.client_credentials, POTR_INTERNAL_AUTH_ROLE_CLIENT, 512,
                                                       &pair.client); // [手順] - SSL の生成失敗を注入する。

    // Assert
    // [確認_異常系] - session_create() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, actual_ret);
    EXPECT_EQ(nullptr, pair.client); // [確認_異常系] - session の出力が nullptr であること。
}
// [サブ手順参照 名前=auth_pair.cleanup]

} // namespace

// PEM 内の複数の CRL をすべて信頼ストアへ登録することの確認
TEST(potrAuthTest, loads_every_revocation_list_in_pem)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_configuration client("client", 0, "server");
    const auto path =
        std::filesystem::temp_directory_path() /
        ("porter-crls-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".pem");
    std::ifstream source(data_path("crl.pem"), std::ios::binary);
    const std::string pem((std::istreambuf_iterator<char>(source)), std::istreambuf_iterator<char>());
    std::ofstream output(path, std::ios::binary);
    output << pem << pem;
    output.close();
    std::string revocations = path.string();
    client.config.crl_file = revocations.c_str();
    potr_internal_auth_credentials *credentials = nullptr;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 2 件の CRL を信頼ストアへ登録すること。
    // [Pre-Assert手順] - X509_STORE_add_crl() から OpenSSL の処理へ委譲する。
    EXPECT_CALL(mock_openssl, X509_STORE_add_crl(_, _, _, _, _))
        .Times(2)
        .WillRepeatedly(Invoke(delegate_real_X509_STORE_add_crl));

    // Act
    int actual_ret =
        potr_internal_auth_credentials_create(&client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
                                              &credentials); // [手順] - 2 件の CRL を格納した PEM を読み込む。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 複数 CRL の読み込みが成功すること。

    // Cleanup
    potr_internal_auth_credentials_dispose(credentials);
    std::filesystem::remove(path);
}

namespace
{

std::string read_binary_file(const std::string &path)
{
    std::ifstream input(std::filesystem::u8path(path), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
}

void write_binary_file_utf8(const std::string &utf8_path, const std::string &content)
{
    std::ofstream output(std::filesystem::u8path(utf8_path), std::ios::binary | std::ios::trunc);
    output.write(content.data(), static_cast<std::streamsize>(content.size()));
    output.close();
}

std::string make_temp_test_path(const std::string &stem, const std::string &ext)
{
    auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
    return (std::filesystem::temp_directory_path() / (stem + "-" + std::to_string(tick) + ext)).string();
}

} // namespace

// 非 ASCII の UTF-8 パスから全認証ファイルを読み込めることの確認
TEST(potrAuthTest, credentials_load_non_ascii_utf8_paths)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
    std::string dir_utf8 =
        std::filesystem::temp_directory_path().u8string() + "/porter-認証確認-" + std::to_string(tick);
    std::filesystem::create_directories(std::filesystem::u8path(dir_utf8));
    std::string cert_utf8 = dir_utf8 + "/自端証明書.pem";
    std::string key_utf8 = dir_utf8 + "/秘密鍵.pem";
    std::string ca_utf8 = dir_utf8 + "/認証局.pem";
    std::string crl_utf8 = dir_utf8 + "/失効一覧.pem";
    std::string pin_utf8 = dir_utf8 + "/相手証明書.pem";
    write_binary_file_utf8(cert_utf8, read_binary_file(data_path("client.pem")));
    write_binary_file_utf8(key_utf8, read_binary_file(data_path("client-key.pem")));
    write_binary_file_utf8(ca_utf8, read_binary_file(data_path("ca.pem")));
    write_binary_file_utf8(crl_utf8, read_binary_file(data_path("crl.pem")));
    write_binary_file_utf8(pin_utf8, read_binary_file(data_path("server.pem")));

    const char *pin_list[1] = {pin_utf8.c_str()};
    potr_internal_auth_config config = {};
    config.cert_file = cert_utf8.c_str();
    config.key_file = key_utf8.c_str();
    config.ca_file = ca_utf8.c_str();
    config.crl_file = crl_utf8.c_str();
    config.pinned_certs = pin_list;
    config.pinned_cert_count = 1U;
    config.peer_names = k_peer_names;
    config.peer_name_count = 2U;
    potr_internal_auth_credentials *credentials = nullptr;
    // [状態] - 日本語文字を含む UTF-8 パスへ全認証ファイルを配置する。

    // Pre-Assert

    // Act
    int actual_ret =
        potr_internal_auth_credentials_create(&config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
                                              &credentials); // [手順] - 非 ASCII の UTF-8 パスから認証情報を読み込む。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);  // [確認_正常系] - 非 ASCII の UTF-8 パスからの読み込みが成功すること。
    EXPECT_NE(nullptr, credentials); // [確認_正常系] - 認証情報のハンドルが生成されること。

    // Cleanup
    potr_internal_auth_credentials_dispose(credentials);
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::u8path(dir_utf8), ec);
}

// 認証ファイルの各役割で不在パスがすべて POTR_ERR_IO になることの確認
TEST(potrAuthTest, credentials_reject_missing_all_file_roles)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    std::string absent_cert = data_path("absent-cert.pem");
    std::string absent_key = data_path("absent-key.pem");
    std::string absent_ca = data_path("absent-ca.pem");
    std::string absent_crl = data_path("absent-crl.pem");
    std::string absent_pin = data_path("absent-pin.pem");
    const char *absent_pin_list[1] = {absent_pin.c_str()};

    auth_configuration missing_cert("client", 0, "server");
    missing_cert.config.cert_file = absent_cert.c_str();
    auth_configuration missing_key("client", 0, "server");
    missing_key.config.key_file = absent_key.c_str();
    auth_configuration missing_ca("client", 0, "server");
    missing_ca.config.ca_file = absent_ca.c_str();
    auth_configuration missing_crl("client", 0, "server");
    missing_crl.config.crl_file = absent_crl.c_str();
    auth_configuration missing_pin("client", 1, "server");
    missing_pin.config.pinned_certs = absent_pin_list;
    // [状態] - 証明書・秘密鍵・CA・CRL・直接登録の各パスだけを不在ファイルに設定する。

    // Pre-Assert

    // Act & Assert
    const potr_internal_auth_config *configs[] = {&missing_cert.config, &missing_key.config, &missing_ca.config,
                                                  &missing_crl.config, &missing_pin.config};
    for (const potr_internal_auth_config *config : configs)
    {
        potr_internal_auth_credentials *credentials = nullptr;
        int ret = potr_internal_auth_credentials_create(
            config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
            &credentials);               // [手順 回数=5] - 不在の認証ファイルを指定して認証情報を作る。
        EXPECT_EQ(POTR_ERR_IO, ret);     // [確認_異常系 回数=5] - 不在ファイルの戻り値が POTR_ERR_IO であること。
        EXPECT_EQ(nullptr, credentials); // [確認_異常系 回数=5] - 失敗時の出力が nullptr であること。
    }
}

// setvbuf() 失敗と fread() 中の ferror() 発生時に解析へ進まず POTR_ERR_IO を返し消去と解放を行うことの確認
TEST(potrAuthTest, credentials_reject_setvbuf_and_ferror_before_parsing)
{
    // Arrange
    auth_configuration client("client", 0, "server");
    const std::string cert_bytes = read_binary_file(data_path("client.pem"));

    // setvbuf() 失敗の検証
    {
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_stdio> mock_stdio;
        NiceMock<Mock_openssl> mock_openssl;
        potr_internal_auth_credentials *credentials = nullptr;

        // Pre-Assert
        // [Pre-Assert確認_異常系] - setvbuf() が 1 回呼び出されること。
        // [Pre-Assert手順] - setvbuf() から -1 を返す。
        EXPECT_CALL(mock_stdio, setvbuf).WillOnce(Return(-1));
        EXPECT_CALL(mock_openssl, BIO_new(_, _, _, _))
            .Times(0); // [Pre-Assert確認_異常系] - BIO_new() が呼び出されないこと。
        EXPECT_CALL(mock_openssl, PEM_read_bio_X509(_, _, _, _, _, _, _))
            .Times(0); // [Pre-Assert確認_異常系] - PEM_read_bio_X509() が呼び出されないこと。

        // Act
        int setvbuf_ret =
            potr_internal_auth_credentials_create(&client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials);

        // Assert
        // [確認_異常系] - potr_internal_auth_credentials_create() の戻り値が POTR_ERR_IO であること。
        EXPECT_EQ(POTR_ERR_IO, setvbuf_ret);
        EXPECT_EQ(nullptr, credentials); // [確認_異常系] - credentials が nullptr であること。
    }

    // 初回 fread() 直後の ferror() 検証
    {
        // Arrange_2
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_stdio> mock_stdio;
        NiceMock<Mock_openssl> mock_openssl;
        potr_internal_auth_credentials *credentials = nullptr;
        ON_CALL(mock_stdio, ferror(_, _, _, _))
            .WillByDefault(Return(1)); // [状態] - ferror() から 1 を返すように既定動作を設定する。

        // Pre-Assert_2
        EXPECT_CALL(mock_openssl, BIO_write(_, _, _, _, _, _))
            .Times(0); // [Pre-Assert確認_異常系] - BIO_write() が呼び出されないこと。
        EXPECT_CALL(mock_openssl, PEM_read_bio_X509(_, _, _, _, _, _, _))
            .Times(0); // [Pre-Assert確認_異常系] - PEM_read_bio_X509() が呼び出されないこと。
        // [Pre-Assert確認_異常系] - BIO_free() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - BIO_free() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, BIO_free(_, _, _, _))
            .Times(AtLeast(1))
            .WillRepeatedly(Invoke(delegate_real_BIO_free));
        // [Pre-Assert確認_異常系] - cplat_secure_zero() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - cplat_secure_zero() から製品 (prod) の処理へ委譲する。
        EXPECT_CALL(mock_cplat, cplat_secure_zero(_, _))
            .Times(AtLeast(1))
            .WillRepeatedly(Invoke(delegate_real_cplat_secure_zero));

        // Act_2
        int first_ferror_ret =
            potr_internal_auth_credentials_create(&client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials);

        // Assert_2
        // [確認_異常系] - potr_internal_auth_credentials_create() の戻り値が POTR_ERR_IO であること。
        EXPECT_EQ(POTR_ERR_IO, first_ferror_ret);
        EXPECT_EQ(nullptr, credentials); // [確認_異常系] - credentials が nullptr であること。
    }

    // 有効な PEM 全量読み取り直後の ferror() 検証 (EOF を確定させない)
    {
        // Arrange_3
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_stdio> mock_stdio;
        NiceMock<Mock_openssl> mock_openssl;
        potr_internal_auth_credentials *credentials = nullptr;
        size_t fread_call = 0U;
        // [状態] - fread() から、1 回目は証明書の内容を書き込んでそのバイト数を返し、2 回目以降は 0 を返すように既定動作を設定する。
        ON_CALL(mock_stdio, fread)
            .WillByDefault(
                [&](const char *, const int, const char *, void *buffer, size_t size, size_t count, FILE *) -> size_t
                {
                    ++fread_call;
                    if (fread_call == 1U)
                    {
                        size_t cap = size * count;
                        size_t copy_len = (std::min)(cap, cert_bytes.size());
                        std::memcpy(buffer, cert_bytes.data(), copy_len);
                        return copy_len;
                    }
                    return 0U;
                });
        // [状態] - ferror() から、fread() が 2 回以上呼び出された後は 1 を、それ以外は 0 を返すように既定動作を設定する。
        ON_CALL(mock_stdio, ferror(_, _, _, _))
            .WillByDefault([&](const char *, const int, const char *, FILE *) -> int
                           { return fread_call >= 2U ? 1 : 0; });

        // Pre-Assert_3
        // [Pre-Assert確認_異常系] - BIO_write() が 1 回呼び出されること。
        // [Pre-Assert手順] - BIO_write() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, BIO_write(_, _, _, _, _, _)).Times(1).WillOnce(Invoke(delegate_real_BIO_write));
        EXPECT_CALL(mock_openssl, PEM_read_bio_X509(_, _, _, _, _, _, _))
            .Times(0); // [Pre-Assert確認_異常系] - PEM_read_bio_X509() が呼び出されないこと。
        // [Pre-Assert確認_異常系] - BIO_free() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - BIO_free() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, BIO_free(_, _, _, _))
            .Times(AtLeast(1))
            .WillRepeatedly(Invoke(delegate_real_BIO_free));
        // [Pre-Assert確認_異常系] - cplat_secure_zero() が 2 回以上呼び出されること。
        // [Pre-Assert手順] - cplat_secure_zero() から製品 (prod) の処理へ委譲する。
        EXPECT_CALL(mock_cplat, cplat_secure_zero(_, _))
            .Times(AtLeast(2))
            .WillRepeatedly(Invoke(delegate_real_cplat_secure_zero));

        // Act_3
        int mid_ferror_ret =
            potr_internal_auth_credentials_create(&client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials);

        // Assert_3
        // [確認_異常系] - potr_internal_auth_credentials_create() の戻り値が POTR_ERR_IO であること。
        EXPECT_EQ(POTR_ERR_IO, mid_ferror_ret);
        EXPECT_EQ(nullptr, credentials); // [確認_異常系] - credentials が nullptr であること。
    }
}

// オープン後にファイルを差し替えても再オープンせず、同一ハンドルの内容をメモリ BIO で解析することの確認
TEST(potrAuthTest, credentials_read_opened_handle_without_reopening_path)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    NiceMock<Mock_openssl> mock_openssl;
    const std::string temp_cert = make_temp_test_path("porter-reopen", ".pem");
    write_binary_file_utf8(temp_cert, read_binary_file(data_path("client.pem")));

    auth_configuration client("client", 0, "server");
    client.config.cert_file = temp_cert.c_str();
    potr_internal_auth_credentials *credentials = nullptr;
    FILE *cert_fp = nullptr;
    bool replaced = false;
    // [状態] - 一時証明書ファイルを配置し、オープン後差し替えと単一オープンを監視する設定を用意する。

    // Pre-Assert
    EXPECT_CALL(mock_openssl, BIO_new_file(_, _, _, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - BIO_new_file() が呼び出されないこと。
    EXPECT_CALL(mock_openssl, SSL_CTX_use_certificate_chain_file(_, _, _, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - SSL_CTX_use_certificate_chain_file() が呼び出されないこと。
    EXPECT_CALL(mock_openssl, SSL_CTX_use_PrivateKey_file(_, _, _, _, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - SSL_CTX_use_PrivateKey_file() が呼び出されないこと。
    EXPECT_CALL(mock_openssl, SSL_CTX_load_verify_locations(_, _, _, _, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - SSL_CTX_load_verify_locations() が呼び出されないこと。
    // [Pre-Assert確認_正常系] - BIO_s_secmem() が 3 回以上呼び出されること。
    // [Pre-Assert手順] - BIO_s_secmem() から OpenSSL の処理へ委譲する。
    EXPECT_CALL(mock_openssl, BIO_s_secmem(_, _, _))
        .Times(AtLeast(3))
        .WillRepeatedly(Invoke(delegate_real_BIO_s_secmem));
    // [Pre-Assert確認_正常系] - BIO_ctrl() が BIO_C_SET_BUF_MEM_EOF_RETURN、0、nullptr を指定して 3 回以上呼び出されること。
    // [Pre-Assert手順] - BIO_ctrl() から OpenSSL の処理へ委譲する。
    EXPECT_CALL(mock_openssl, BIO_ctrl(_, _, _, _, BIO_C_SET_BUF_MEM_EOF_RETURN, 0L, nullptr))
        .Times(AtLeast(3))
        .WillRepeatedly(Invoke(delegate_real_BIO_ctrl));
    // [Pre-Assert確認_正常系] - cplat_fopen() が "rb" と等しい文字列、nullptr を指定して 3 回呼び出されること。
    // [Pre-Assert手順] - cplat_fopen() から、製品 (prod) の処理へ委譲し、temp_cert を開いたハンドルを cert_fp に記録して返す。
    EXPECT_CALL(mock_cplat, cplat_fopen(_, StrEq("rb"), nullptr))
        .Times(3)
        .WillRepeatedly(
            [&](const char *path, const char *mode, cplat_error *detail) -> FILE *
            {
                FILE *fp = delegate_real_cplat_fopen(path, mode, detail);
                if (path == temp_cert)
                {
                    cert_fp = fp;
                }
                return fp;
            });
    // [状態] - fclose() から、libc の処理へ委譲し、cert_fp を初めて閉じたときは証明書ファイルを破損させて、委譲先の戻り値を返すように既定動作を設定する。
    ON_CALL(mock_stdio, fclose)
        .WillByDefault(
            [&](const char *file, const int line, const char *func, FILE *fp) -> int
            {
                int ret = delegate_real_fclose(file, line, func, fp);
                if (fp == cert_fp && !replaced)
                {
                    replaced = true;
                    write_binary_file_utf8(temp_cert, "CORRUPTED_AFTER_CLOSE\n");
                }
                return ret;
            });
    // [状態] - fread() から、libc の処理へ委譲し、cert_fp を初めて読んだときは証明書ファイルを破損させて、委譲先の戻り値を返すように既定動作を設定する。
    ON_CALL(mock_stdio, fread)
        .WillByDefault(
            [&](const char *file, const int line, const char *func, void *buf, size_t size, size_t count,
                FILE *fp) -> size_t
            {
                size_t read_ret = delegate_real_fread(file, line, func, buf, size, count, fp);
                if (fp == cert_fp && !replaced)
                {
                    replaced = true;
                    write_binary_file_utf8(temp_cert, "CORRUPTED_BEFORE_EOF\n");
                }
                return read_ret;
            });

    // Act
    int actual_ret = potr_internal_auth_credentials_create(
        &client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
        &credentials); // [手順] - 読み取り開始直後に実ファイルを破損させながら認証情報を生成する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);  // [確認_正常系] - 再オープンせず開いたハンドル由来のメモリ BIO で成功すること。
    EXPECT_NE(nullptr, credentials); // [確認_正常系] - 認証情報が生成されること。
    EXPECT_TRUE(replaced);           // [確認_正常系] - 読み取り途中の実ファイル差し替えが実行されたこと。

    // Cleanup
    potr_internal_auth_credentials_dispose(credentials);
    std::error_code ec;
    std::filesystem::remove(std::filesystem::u8path(temp_cert), ec);
}

// 空・NUL 含み・未閉鎖・壊れた後続ブロック・不正ラベル・過剰ブロックを拒否することの確認
TEST(potrAuthTest, credentials_reject_invalid_pem_files)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    const std::string valid_cert = read_binary_file(data_path("client.pem"));
    const std::string valid_key = read_binary_file(data_path("client-key.pem"));
    const std::string temp_file = make_temp_test_path("porter-bad-pem", ".pem");
    const std::string nul_content = valid_cert + std::string("\0", 1) + "\n";

    struct bad_pem_case
    {
        const char *label;
        std::string content;
        int role;    // 0: cert_file, 1: key_file, 2: ca_file, 3: crl_file, 4: pinned_certs
        int pad = 0; /**< 明示的アラインメントです。0 を指定します。 */

        bad_pem_case(const char *case_label, int case_role, const std::string &case_content)
            : label(case_label), content(case_content), role(case_role)
        {
        }
    };
    const bad_pem_case cases[] = {
        {"empty_cert", 0, ""},
        {"empty_crl", 3, ""},
        {"nul_in_cert", 0, nul_content},
        {"non_pem_text", 0, "not a certificate\n"},
        {"unclosed_trailing_block", 0, valid_cert + "\n-----BEGIN CERTIFICATE-----\nAAAA\n"},
        {"broken_second_block", 0,
         valid_cert + "\n-----BEGIN CERTIFICATE-----\n!!!not-base64!!!\n-----END CERTIFICATE-----\n"},
        {"empty_pem_body", 0, "-----BEGIN CERTIFICATE-----\n\n-----END CERTIFICATE-----\n"},
        {"mismatched_end_label", 0, "-----BEGIN CERTIFICATE-----\nAAAA\n-----END X509 CERTIFICATE-----\n"},
        {"wrong_label_trailing_key_in_cert", 0, valid_cert + "\n" + valid_key},
        {"extra_key_block", 1, valid_key + "\n" + valid_key},
        {"extra_pinned_cert_block", 4, valid_cert + "\n" + valid_cert},
        {"wrong_label_cert_in_ca", 2, valid_key},
    };
    // [状態] - 異常 PEM 入力の各パターンを用意する。

    // Pre-Assert

    // Act & Assert
    for (const auto &test_case : cases)
    {
        SCOPED_TRACE(test_case.label);
        write_binary_file_utf8(temp_file, test_case.content);
        auth_configuration cfg("client", test_case.role == 4 ? 1 : 0, "server");
        const char *pin_list[1] = {temp_file.c_str()};
        if (test_case.role == 0)
        {
            cfg.config.cert_file = temp_file.c_str();
        }
        else if (test_case.role == 1)
        {
            cfg.config.key_file = temp_file.c_str();
        }
        else if (test_case.role == 2)
        {
            cfg.config.ca_file = temp_file.c_str();
        }
        else if (test_case.role == 3)
        {
            cfg.config.crl_file = temp_file.c_str();
        }
        else
        {
            cfg.config.pinned_certs = pin_list;
        }
        potr_internal_auth_credentials *credentials = nullptr;
        int ret = potr_internal_auth_credentials_create(&cfg.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials);
        // [確認_異常系 回数=12] - 壊れた・空・過剰な PEM ファイルが POTR_ERR_INVALID_CONFIG になること。
        EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
        EXPECT_EQ(nullptr, credentials); // [確認_異常系 回数=12] - 失敗時の出力が nullptr であること。
    }

    // Cleanup
    std::error_code ec;
    std::filesystem::remove(std::filesystem::u8path(temp_file), ec);
}

// PEM の境界の行が、保持する行頭の上限 (128 [byte]) ちょうどなら受け付け、1 [byte] 長ければ拒否することの確認
TEST(potrAuthTest, credentials_accept_pem_boundary_line_up_to_line_head_max_len)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    const std::string valid_cert = read_binary_file(data_path("client.pem"));
    const std::string temp_file = make_temp_test_path("porter-pem-line-head", ".pem");
    const std::string::size_type first_line_end = valid_cert.find('\n');
    const std::string begin_line = valid_cert.substr(0U, first_line_end);
    const std::string body = valid_cert.substr(first_line_end);
    const std::string max_len_content = begin_line + std::string(128U - begin_line.size(), ' ') + body;
    const std::string over_len_content = begin_line + std::string(129U - begin_line.size(), ' ') + body;
    // [状態] - BEGIN の行を末尾の空白で 128 [byte] と 129 [byte] にした証明書を用意する。
    ASSERT_EQ(std::string("-----BEGIN CERTIFICATE-----"), begin_line); // [状態確認] - 先頭の行が BEGIN の行であること。

    // Pre-Assert

    // Act & Assert
    write_binary_file_utf8(temp_file, max_len_content);
    auth_configuration max_len_cfg("client", 0, "server");
    max_len_cfg.config.cert_file = temp_file.c_str();
    potr_internal_auth_credentials *max_len_credentials = nullptr;
    int max_len_ret = potr_internal_auth_credentials_create(
        &max_len_cfg.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
        &max_len_credentials);               // [手順] - 128 [byte] の行の証明書で認証情報を生成する。
    EXPECT_EQ(POTR_OK, max_len_ret);         // [確認_正常系] - 128 [byte] の行を受け付けること。
    EXPECT_NE(nullptr, max_len_credentials); // [確認_正常系] - 認証情報が生成されること。
    potr_internal_auth_credentials_dispose(max_len_credentials);

    write_binary_file_utf8(temp_file, over_len_content);
    auth_configuration over_len_cfg("client", 0, "server");
    over_len_cfg.config.cert_file = temp_file.c_str();
    potr_internal_auth_credentials *over_len_credentials = nullptr;
    int over_len_ret = potr_internal_auth_credentials_create(
        &over_len_cfg.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
        &over_len_credentials);                       // [手順] - 129 [byte] の行の証明書で認証情報を生成する。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, over_len_ret); // [確認_異常系] - 129 [byte] の行を拒否すること。
    EXPECT_EQ(nullptr, over_len_credentials);         // [確認_異常系] - 失敗時の出力が nullptr であること。

    // Cleanup
    std::error_code ec;
    std::filesystem::remove(std::filesystem::u8path(temp_file), ec);
}

// 暗号化秘密鍵に対して reject_password を渡し、対話入力を行わず拒否することの確認
TEST(potrAuthTest, credentials_reject_encrypted_private_key_without_prompt)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    const std::string encrypted_key = "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
                                      "MIH0MF8GCSqGSIb3DQEFDTBSMDEGCSqGSIb3DQEFDDAkBBBtjh0QS1iJbcun+0qY\n"
                                      "5N7UAgIIADAMBggqhkiG9w0CCQUAMB0GCWCGSAFlAwQBKgQQuthp36pLCEihXsN/\n"
                                      "n03xGASBkEd8eFs/VFvPIShJKG2lBgRula4WoQHyzAL+h85LVxbwChrMMhM1MUNc\n"
                                      "6950HCMe+P/+Tgpx36+xX1lp4hxpbyLuga0/uvxGnXPlFmIrNxlAGHmEBquTJePH\n"
                                      "BLySf+zziNSIJ8tcKasmQ1jpCFS+Q7benAh+HHttljSSIiRhRLKourCSd2PjIdHP\n"
                                      "wA0/Zv6QZw==\n"
                                      "-----END ENCRYPTED PRIVATE KEY-----\n";
    const std::string temp_key = make_temp_test_path("porter-enc-key", ".pem");
    write_binary_file_utf8(temp_key, encrypted_key);
    auth_configuration client("client", 0, "server");
    client.config.key_file = temp_key.c_str();
    potr_internal_auth_credentials *credentials = nullptr;
    // [状態] - 暗号化された PKCS#8 秘密鍵ファイルを用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - reject_password コールバックが明示指定されること。
    // [Pre-Assert手順] - PEM_read_bio_PrivateKey() から OpenSSL の処理へ委譲する。
    EXPECT_CALL(mock_openssl, PEM_read_bio_PrivateKey(_, _, _, _, _, Ne(nullptr), nullptr))
        .Times(1)
        .WillOnce(Invoke(delegate_real_PEM_read_bio_PrivateKey));

    // Act
    int actual_ret = potr_internal_auth_credentials_create(&client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
                                                           &credentials); // [手順] - 暗号化秘密鍵を読み込む。

    // Assert
    // [確認_異常系] - 暗号化秘密鍵が POTR_ERR_INVALID_CONFIG で拒否されること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, actual_ret);
    EXPECT_EQ(nullptr, credentials); // [確認_異常系] - 失敗時の出力が nullptr であること。

    // Cleanup
    std::error_code ec;
    std::filesystem::remove(std::filesystem::u8path(temp_key), ec);
}

// 証明書チェーンの先頭と複数の中間証明書、および複数の CA 証明書を登録できることの確認
TEST(potrAuthTest, credentials_load_cert_chain_and_multiple_ca_certs)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    const std::string client_pem = read_binary_file(data_path("client.pem"));
    const std::string ca_pem = read_binary_file(data_path("ca.pem"));
    const std::string server_pem = read_binary_file(data_path("server.pem"));
    const std::string chain_file = make_temp_test_path("porter-chain", ".pem");
    const std::string multi_ca_file = make_temp_test_path("porter-multi-ca", ".pem");
    write_binary_file_utf8(chain_file, client_pem + "\n" + ca_pem + "\n" + server_pem);
    write_binary_file_utf8(multi_ca_file, ca_pem + "\n" + server_pem);

    auth_configuration client("client", 0, "server");
    client.config.cert_file = chain_file.c_str();
    client.config.ca_file = multi_ca_file.c_str();
    potr_internal_auth_credentials *credentials = nullptr;
    // [状態] - 自端証明書 + 2 個の後続チェーン証明書と、2 個の CA 証明書を含む PEM ファイルを用意する。

    // Pre-Assert
    EXPECT_CALL(mock_openssl, SSL_CTX_ctrl(_, _, _, _, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - SSL_CTX_ctrl() が任意の回数呼び出されること。
    // [Pre-Assert確認_正常系] - SSL_CTX_use_certificate() が 1 回呼び出されること。
    // [Pre-Assert手順] - SSL_CTX_use_certificate() から OpenSSL の処理へ委譲する。
    EXPECT_CALL(mock_openssl, SSL_CTX_use_certificate(_, _, _, _, _))
        .Times(1)
        .WillOnce(Invoke(delegate_real_SSL_CTX_use_certificate));
    // [Pre-Assert確認_正常系] - SSL_CTX_ctrl() が SSL_CTRL_EXTRA_CHAIN_CERT、0 を指定して 2 回呼び出されること。
    // [Pre-Assert手順] - SSL_CTX_ctrl() から OpenSSL の処理へ委譲する。
    EXPECT_CALL(mock_openssl, SSL_CTX_ctrl(_, _, _, _, SSL_CTRL_EXTRA_CHAIN_CERT, 0L, _))
        .Times(2)
        .WillRepeatedly(Invoke(delegate_real_SSL_CTX_ctrl));
    // [Pre-Assert確認_正常系] - X509_STORE_add_cert() が 2 回呼び出されること。
    // [Pre-Assert手順] - X509_STORE_add_cert() から OpenSSL の処理へ委譲する。
    EXPECT_CALL(mock_openssl, X509_STORE_add_cert(_, _, _, _, _))
        .Times(2)
        .WillRepeatedly(Invoke(delegate_real_X509_STORE_add_cert));

    // Act
    int actual_ret =
        potr_internal_auth_credentials_create(&client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM,
                                              &credentials); // [手順] - 証明書チェーンと複数 CA 証明書を読み込む。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);  // [確認_正常系] - チェーン証明書と複数 CA 証明書の登録が成功すること。
    EXPECT_NE(nullptr, credentials); // [確認_正常系] - 認証情報のハンドルが生成されること。

    // Cleanup
    potr_internal_auth_credentials_dispose(credentials);
    std::error_code ec;
    std::filesystem::remove(std::filesystem::u8path(chain_file), ec);
    std::filesystem::remove(std::filesystem::u8path(multi_ca_file), ec);
}

// OpenSSL 確保失敗・複数エラー キュー・未分類内部エラーの分類とローカル参照・BIO 解放の確認
TEST(potrAuthTest, credentials_classify_openssl_oom_and_queue_and_free_resources)
{
    // Arrange
    auth_configuration client("client", 0, "server");
    const std::string chain_file = make_temp_test_path("porter-chain-oom", ".pem");
    const std::string crl_file = data_path("crl.pem");
    write_binary_file_utf8(chain_file,
                           read_binary_file(data_path("client.pem")) + "\n" + read_binary_file(data_path("ca.pem")));
    // [状態] - 証明書チェーンと CRL のテスト用入力を用意する。

    auto setup_fake_errors =
        [](Mock_openssl &mock_openssl, std::vector<unsigned long> &fake_errors, bool &use_fake_queue)
    {
        // [状態] - ERR_clear_error() から、fake_errors を空にして use_fake_queue を false にし、OpenSSL の処理へ委譲するように既定動作を設定する。
        ON_CALL(mock_openssl, ERR_clear_error(_, _, _))
            .WillByDefault(
                [&](const char *file, const int line, const char *func)
                {
                    fake_errors.clear();
                    use_fake_queue = false;
                    delegate_real_ERR_clear_error(file, line, func);
                });
        // [状態] - ERR_get_error() から、use_fake_queue が false の場合は OpenSSL の処理へ委譲し、true の場合は fake_errors の先頭を取り出して返す (空の場合は 0 を返す) ように既定動作を設定する。
        ON_CALL(mock_openssl, ERR_get_error(_, _, _))
            .WillByDefault(
                [&](const char *file, const int line, const char *func) -> unsigned long
                {
                    if (!use_fake_queue)
                    {
                        return delegate_real_ERR_get_error(file, line, func);
                    }
                    if (fake_errors.empty())
                    {
                        return 0UL;
                    }
                    unsigned long next = fake_errors.front();
                    fake_errors.erase(fake_errors.begin());
                    return next;
                });
    };

    // 1. BIO_new() 確保失敗 -> POTR_ERR_OUT_OF_MEMORY と fclose() 実行
    {
        NiceMock<Mock_stdio> mock_stdio;
        NiceMock<Mock_openssl> mock_openssl;
        potr_internal_auth_credentials *credentials = nullptr;

        // Pre-Assert
        // [Pre-Assert確認_異常系] - BIO_new() が 1 回呼び出されること。
        // [Pre-Assert手順] - BIO_new() から nullptr を返す。
        EXPECT_CALL(mock_openssl, BIO_new(_, _, _, _)).WillOnce(Return(nullptr));
        // [Pre-Assert確認_異常系] - fclose() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - fclose() から libc の処理へ委譲する。
        EXPECT_CALL(mock_stdio, fclose).Times(AtLeast(1)).WillRepeatedly(Invoke(delegate_real_fclose));

        // Act
        int ret =
            potr_internal_auth_credentials_create(&client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials);

        // Assert
        // [確認_異常系] - potr_internal_auth_credentials_create() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
        EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, ret);
        EXPECT_EQ(nullptr, credentials); // [確認_異常系] - credentials が nullptr であること。
    }

    // 2. BIO_write() 拡張失敗 (ERR_R_MALLOC_FAILURE -> OOM) と BIO_free()
    {
        // Arrange_2
        NiceMock<Mock_openssl> mock_openssl;
        potr_internal_auth_credentials *credentials = nullptr;
        std::vector<unsigned long> fake_errors;
        bool use_fake_queue = false;
        setup_fake_errors(mock_openssl, fake_errors, use_fake_queue);

        // Pre-Assert_2
        // [Pre-Assert確認_異常系] - BIO_write() が 1 回呼び出されること。
        // [Pre-Assert手順] - BIO_write() から、模擬のエラー キューに ERR_R_MALLOC_FAILURE を積んで -1 を返す。
        EXPECT_CALL(mock_openssl, BIO_write(_, _, _, _, _, _))
            .WillOnce(
                [&](const char *, const int, const char *, BIO *, const void *, int) -> int
                {
                    fake_errors.push_back(ERR_PACK(ERR_LIB_CRYPTO, 0, ERR_R_MALLOC_FAILURE));
                    use_fake_queue = true;
                    return -1;
                });
        // [Pre-Assert確認_異常系] - BIO_free() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - BIO_free() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, BIO_free(_, _, _, _))
            .Times(AtLeast(1))
            .WillRepeatedly(Invoke(delegate_real_BIO_free));

        // Assert_2
        // [確認_異常系] - potr_internal_auth_credentials_create() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
        EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, potr_internal_auth_credentials_create(
                                              &client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials));
    }

    // 3. BIO_write() 失敗 (空キュー -> UNKNOWN) と BIO_free()
    {
        // Arrange_3
        NiceMock<Mock_openssl> mock_openssl;
        potr_internal_auth_credentials *credentials = nullptr;
        std::vector<unsigned long> fake_errors;
        bool use_fake_queue = false;
        setup_fake_errors(mock_openssl, fake_errors, use_fake_queue);

        // Pre-Assert_3
        // [Pre-Assert確認_異常系] - BIO_write() が 1 回呼び出されること。
        // [Pre-Assert手順] - BIO_write() から、模擬のエラー キューを空のまま有効にして 0 を返す。
        EXPECT_CALL(mock_openssl, BIO_write(_, _, _, _, _, _))
            .WillOnce(
                [&](const char *, const int, const char *, BIO *, const void *, int) -> int
                {
                    use_fake_queue = true;
                    return 0;
                });
        // [Pre-Assert確認_異常系] - BIO_free() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - BIO_free() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, BIO_free(_, _, _, _))
            .Times(AtLeast(1))
            .WillRepeatedly(Invoke(delegate_real_BIO_free));

        // Assert_3
        // [確認_異常系] - potr_internal_auth_credentials_create() の戻り値が POTR_ERR_UNKNOWN であること。
        EXPECT_EQ(POTR_ERR_UNKNOWN, potr_internal_auth_credentials_create(
                                        &client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials));
    }

    // 4. エラー キューの末尾が別エラーでも先頭の ERR_R_MALLOC_FAILURE を優先すること
    {
        // Arrange_4
        NiceMock<Mock_openssl> mock_openssl;
        potr_internal_auth_credentials *credentials = nullptr;
        std::vector<unsigned long> fake_errors;
        bool use_fake_queue = false;
        setup_fake_errors(mock_openssl, fake_errors, use_fake_queue);

        // Pre-Assert_4
        // [Pre-Assert確認_異常系] - PEM_read_bio_PrivateKey() が 1 回呼び出されること。
        // [Pre-Assert手順] - PEM_read_bio_PrivateKey() から、模擬のエラー キューに ERR_R_MALLOC_FAILURE と PEM_R_NO_START_LINE を順に積んで nullptr を返す。
        EXPECT_CALL(mock_openssl, PEM_read_bio_PrivateKey(_, _, _, _, _, _, _))
            .WillOnce(
                [&](const char *, const int, const char *, BIO *, EVP_PKEY **, pem_password_cb *, void *) -> EVP_PKEY *
                {
                    fake_errors.push_back(ERR_PACK(ERR_LIB_CRYPTO, 0, ERR_R_MALLOC_FAILURE));
                    fake_errors.push_back(ERR_PACK(ERR_LIB_PEM, 0, PEM_R_NO_START_LINE));
                    use_fake_queue = true;
                    return nullptr;
                });

        // Act_4
        int ret =
            potr_internal_auth_credentials_create(&client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials);

        // Assert_4
        // [確認_異常系] - potr_internal_auth_credentials_create() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
        EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, ret);
        // [確認_異常系] - fake_errors.empty() の戻り値が true であること。(エラー キューの全項目を取り出したことの確認)
        EXPECT_TRUE(fake_errors.empty());
    }

    // 5. SSL_CTX_use_certificate() 確保失敗時の X509_free() と BIO_free()
    {
        // Arrange_5
        NiceMock<Mock_openssl> mock_openssl;
        potr_internal_auth_credentials *credentials = nullptr;
        std::vector<unsigned long> fake_errors;
        bool use_fake_queue = false;
        setup_fake_errors(mock_openssl, fake_errors, use_fake_queue);

        // Pre-Assert_5
        // [Pre-Assert確認_異常系] - SSL_CTX_use_certificate() が 1 回呼び出されること。
        // [Pre-Assert手順] - SSL_CTX_use_certificate() から、模擬のエラー キューに ERR_R_MALLOC_FAILURE を積んで 0 を返す。
        EXPECT_CALL(mock_openssl, SSL_CTX_use_certificate(_, _, _, _, _))
            .WillOnce(
                [&](const char *, const int, const char *, SSL_CTX *, X509 *) -> int
                {
                    fake_errors.push_back(ERR_PACK(ERR_LIB_CRYPTO, 0, ERR_R_MALLOC_FAILURE));
                    use_fake_queue = true;
                    return 0;
                });
        // [Pre-Assert確認_異常系] - X509_free() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - X509_free() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, X509_free(_, _, _, _))
            .Times(AtLeast(1))
            .WillRepeatedly(Invoke(delegate_real_X509_free));
        // [Pre-Assert確認_異常系] - BIO_free() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - BIO_free() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, BIO_free(_, _, _, _))
            .Times(AtLeast(1))
            .WillRepeatedly(Invoke(delegate_real_BIO_free));

        // Assert_5
        // [確認_異常系] - potr_internal_auth_credentials_create() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
        EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, potr_internal_auth_credentials_create(
                                              &client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials));
    }

    // 6. SSL_CTX_add_extra_chain_cert() 失敗時の X509_free() と BIO_free()
    {
        // Arrange_6
        NiceMock<Mock_openssl> mock_openssl;
        potr_internal_auth_credentials *credentials = nullptr;
        std::vector<unsigned long> fake_errors;
        bool use_fake_queue = false;
        setup_fake_errors(mock_openssl, fake_errors, use_fake_queue);
        auth_configuration chain_cfg("client", 0, "server");
        chain_cfg.config.cert_file = chain_file.c_str();

        // Pre-Assert_6
        EXPECT_CALL(mock_openssl, SSL_CTX_ctrl(_, _, _, _, _, _, _))
            .Times(AnyNumber()); // [Pre-Assert確認_異常系] - SSL_CTX_ctrl() が任意の回数呼び出されること。
        // [Pre-Assert確認_異常系] - SSL_CTX_ctrl() が SSL_CTRL_EXTRA_CHAIN_CERT、0 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - SSL_CTX_ctrl() から、模擬のエラー キューに ERR_R_MALLOC_FAILURE を積んで 0 を返す。
        EXPECT_CALL(mock_openssl, SSL_CTX_ctrl(_, _, _, _, SSL_CTRL_EXTRA_CHAIN_CERT, 0L, _))
            .WillOnce(
                [&](const char *, const int, const char *, SSL_CTX *, int, long, void *) -> long
                {
                    fake_errors.push_back(ERR_PACK(ERR_LIB_CRYPTO, 0, ERR_R_MALLOC_FAILURE));
                    use_fake_queue = true;
                    return 0L;
                });
        // [Pre-Assert確認_異常系] - X509_free() が 2 回以上呼び出されること。
        // [Pre-Assert手順] - X509_free() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, X509_free(_, _, _, _))
            .Times(AtLeast(2))
            .WillRepeatedly(Invoke(delegate_real_X509_free));
        // [Pre-Assert確認_異常系] - BIO_free() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - BIO_free() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, BIO_free(_, _, _, _))
            .Times(AtLeast(1))
            .WillRepeatedly(Invoke(delegate_real_BIO_free));

        // Assert_6
        // [確認_異常系] - potr_internal_auth_credentials_create() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
        EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, potr_internal_auth_credentials_create(
                                              &chain_cfg.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials));
    }

    // 7. SSL_CTX_use_PrivateKey() 確保失敗時の EVP_PKEY_free()
    {
        // Arrange_7
        NiceMock<Mock_openssl> mock_openssl;
        potr_internal_auth_credentials *credentials = nullptr;
        std::vector<unsigned long> fake_errors;
        bool use_fake_queue = false;
        setup_fake_errors(mock_openssl, fake_errors, use_fake_queue);

        // Pre-Assert_7
        // [Pre-Assert確認_異常系] - SSL_CTX_use_PrivateKey() が 1 回呼び出されること。
        // [Pre-Assert手順] - SSL_CTX_use_PrivateKey() から、模擬のエラー キューに ERR_R_MALLOC_FAILURE を積んで 0 を返す。
        EXPECT_CALL(mock_openssl, SSL_CTX_use_PrivateKey(_, _, _, _, _))
            .WillOnce(
                [&](const char *, const int, const char *, SSL_CTX *, EVP_PKEY *) -> int
                {
                    fake_errors.push_back(ERR_PACK(ERR_LIB_CRYPTO, 0, ERR_R_MALLOC_FAILURE));
                    use_fake_queue = true;
                    return 0;
                });
        // [Pre-Assert確認_異常系] - EVP_PKEY_free() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - EVP_PKEY_free() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, EVP_PKEY_free(_, _, _, _))
            .Times(AtLeast(1))
            .WillRepeatedly(Invoke(delegate_real_EVP_PKEY_free));

        // Assert_7
        // [確認_異常系] - potr_internal_auth_credentials_create() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
        EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, potr_internal_auth_credentials_create(
                                              &client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials));
    }

    // 8. X509_STORE_add_cert() 確保失敗時の X509_free()
    {
        // Arrange_8
        NiceMock<Mock_openssl> mock_openssl;
        potr_internal_auth_credentials *credentials = nullptr;
        std::vector<unsigned long> fake_errors;
        bool use_fake_queue = false;
        setup_fake_errors(mock_openssl, fake_errors, use_fake_queue);

        // Pre-Assert_8
        // [Pre-Assert確認_異常系] - X509_STORE_add_cert() が 1 回呼び出されること。
        // [Pre-Assert手順] - X509_STORE_add_cert() から、模擬のエラー キューに ERR_R_MALLOC_FAILURE を積んで 0 を返す。
        EXPECT_CALL(mock_openssl, X509_STORE_add_cert(_, _, _, _, _))
            .WillOnce(
                [&](const char *, const int, const char *, X509_STORE *, X509 *) -> int
                {
                    fake_errors.push_back(ERR_PACK(ERR_LIB_CRYPTO, 0, ERR_R_MALLOC_FAILURE));
                    use_fake_queue = true;
                    return 0;
                });
        // [Pre-Assert確認_異常系] - X509_free() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - X509_free() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, X509_free(_, _, _, _))
            .Times(AtLeast(1))
            .WillRepeatedly(Invoke(delegate_real_X509_free));

        // Assert_8
        // [確認_異常系] - potr_internal_auth_credentials_create() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
        EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, potr_internal_auth_credentials_create(
                                              &client.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials));
    }

    // 9. X509_STORE_add_crl() 内部エラー時の UNKNOWN 分類と X509_CRL_free()・BIO_free()
    {
        // Arrange_9
        NiceMock<Mock_openssl> mock_openssl;
        potr_internal_auth_credentials *credentials = nullptr;
        std::vector<unsigned long> fake_errors;
        bool use_fake_queue = false;
        setup_fake_errors(mock_openssl, fake_errors, use_fake_queue);
        auth_configuration crl_cfg("client", 0, "server");
        crl_cfg.config.crl_file = crl_file.c_str();

        // Pre-Assert_9
        // [Pre-Assert確認_異常系] - X509_STORE_add_crl() が 1 回呼び出されること。
        // [Pre-Assert手順] - X509_STORE_add_crl() から、模擬のエラー キューに ERR_R_INTERNAL_ERROR を積んで 0 を返す。
        EXPECT_CALL(mock_openssl, X509_STORE_add_crl(_, _, _, _, _))
            .WillOnce(
                [&](const char *, const int, const char *, X509_STORE *, X509_CRL *) -> int
                {
                    fake_errors.push_back(ERR_PACK(ERR_LIB_CRYPTO, 0, ERR_R_INTERNAL_ERROR));
                    use_fake_queue = true;
                    return 0;
                });
        // [Pre-Assert確認_異常系] - X509_CRL_free() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - X509_CRL_free() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, X509_CRL_free(_, _, _, _))
            .Times(AtLeast(1))
            .WillRepeatedly(Invoke(delegate_real_X509_CRL_free));
        // [Pre-Assert確認_異常系] - BIO_free() が 1 回以上呼び出されること。
        // [Pre-Assert手順] - BIO_free() から OpenSSL の処理へ委譲する。
        EXPECT_CALL(mock_openssl, BIO_free(_, _, _, _))
            .Times(AtLeast(1))
            .WillRepeatedly(Invoke(delegate_real_BIO_free));

        // Assert_9
        // [確認_異常系] - potr_internal_auth_credentials_create() の戻り値が POTR_ERR_UNKNOWN であること。
        EXPECT_EQ(POTR_ERR_UNKNOWN, potr_internal_auth_credentials_create(
                                        &crl_cfg.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials));
    }

    // Cleanup
    std::error_code ec;
    std::filesystem::remove(std::filesystem::u8path(chain_file), ec);
}

/** DTLS の 1 データグラムの上限と、鍵を確立できるかどうかの組です。 */
struct datagram_size_case
{
    const char *name;
    size_t maximum;
    int chain;
    potr_internal_auth_state expected_client;
};

void PrintTo(const datagram_size_case &value, std::ostream *output);
void PrintTo(const datagram_size_case &value, std::ostream *output)
{
    *output << "name: " << value.name << ", maximum: " << value.maximum << ", chain: " << value.chain;
}

class potrAuthDatagramSizeTest : public TestWithParam<datagram_size_case>
{
};

// DTLS の 1 データグラムの上限が 256 の場合は鍵を確立でき、255 の場合は最初の出力から失敗することの確認
TEST_P(potrAuthDatagramSizeTest, handshake_needs_256_bytes_for_any_chain_length)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    const datagram_size_case &param = GetParam();
    auth_configuration client("client", 0, "server");
    auth_configuration server("server", 0, "client");
    const std::string client_chain = make_temp_test_path("porter-size-client", ".pem");
    const std::string server_chain = make_temp_test_path("porter-size-server", ".pem");
    const std::string authority = read_binary_file(data_path("ca.pem"));
    const std::string client_certificate = read_binary_file(data_path("client.pem"));
    const std::string server_certificate = read_binary_file(data_path("server.pem"));
    auth_pair pair;
    write_binary_file_utf8(client_chain, client_certificate + "\n" + authority + "\n" + server_certificate);
    write_binary_file_utf8(server_chain, server_certificate + "\n" + authority + "\n" + client_certificate);
    if (param.chain != 0)
    {
        // [状態] - param.chain が真の場合は、両端が 3 枚の証明書を送るようにする。
        client.config.cert_file = client_chain.c_str();
        server.config.cert_file = server_chain.c_str();
    }
    int open_ret = pair.open(client.config, server.config, POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM,
                             param.maximum); // [サブ手順参照 名前=auth_pair.open]
    ASSERT_EQ(POTR_OK, open_ret);            // [状態確認] - pair.open() の戻り値が POTR_OK であること。

    // Pre-Assert

    // Act
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange]

    // Assert
    // [確認_正常系] - クライアントの状態が param.expected_client であること。
    EXPECT_EQ(param.expected_client, pair.report.client_state);
    // [確認_正常系] - 鍵を確立できる場合だけ、データグラムを出力すること。
    EXPECT_EQ(param.expected_client == POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.delivered > 0U);
    EXPECT_LE(pair.report.largest_output, param.maximum); // [確認_正常系] - 全出力の最大長が上限以下であること。

    // Cleanup
    std::error_code ec;
    std::filesystem::remove(std::filesystem::u8path(client_chain), ec);
    std::filesystem::remove(std::filesystem::u8path(server_chain), ec);
}
// [サブ手順参照 名前=auth_pair.cleanup]

INSTANTIATE_TEST_SUITE_P(Sizes, potrAuthDatagramSizeTest,
                         Values(datagram_size_case{"below_minimum", POTR_INTERNAL_AUTH_DATAGRAM_SIZE_MIN - 1U, 0,
                                                   POTR_INTERNAL_AUTH_STATE_FAILED},
                                datagram_size_case{"minimum", POTR_INTERNAL_AUTH_DATAGRAM_SIZE_MIN, 0,
                                                   POTR_INTERNAL_AUTH_STATE_ESTABLISHED},
                                datagram_size_case{"below_minimum_chain", POTR_INTERNAL_AUTH_DATAGRAM_SIZE_MIN - 1U, 1,
                                                   POTR_INTERNAL_AUTH_STATE_FAILED},
                                datagram_size_case{"minimum_chain", POTR_INTERNAL_AUTH_DATAGRAM_SIZE_MIN, 1,
                                                   POTR_INTERNAL_AUTH_STATE_ESTABLISHED}),
                         [](const TestParamInfo<datagram_size_case> &param_info)
                         { return std::string(param_info.param.name); });

// 1 データグラムの最小値の定数が、OpenSSL のリンクの MTU の最小値と一致することの確認
TEST(potrAuthTest, datagram_size_minimum_matches_openssl)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    SSL_CTX *context = delegate_real_SSL_CTX_new(__FILE__, __LINE__, __func__,
                                                 delegate_real_DTLS_method(__FILE__, __LINE__, __func__));
    ASSERT_NE(nullptr, context); // [状態確認] - SSL_CTX_new() の戻り値が nullptr 以外であること。
    SSL *connection = delegate_real_SSL_new(__FILE__, __LINE__, __func__, context);
    ASSERT_NE(nullptr, connection); // [状態確認] - SSL_new() の戻り値が nullptr 以外であること。

    // Pre-Assert

    // Act
    // [手順] - DTLS_get_link_min_mtu() と同じ指定で、リンクの MTU の最小値を取得する。
    long actual_minimum =
        delegate_real_SSL_ctrl(__FILE__, __LINE__, __func__, connection, DTLS_CTRL_GET_LINK_MIN_MTU, 0, nullptr);

    // Assert
    // [確認_正常系] - 取得した値が POTR_INTERNAL_AUTH_DATAGRAM_SIZE_MIN と一致すること。
    EXPECT_EQ(static_cast<long>(POTR_INTERNAL_AUTH_DATAGRAM_SIZE_MIN), actual_minimum);

    // Cleanup
    delegate_real_SSL_free(__FILE__, __LINE__, __func__, connection);
    delegate_real_SSL_CTX_free(__FILE__, __LINE__, __func__, context);
}
