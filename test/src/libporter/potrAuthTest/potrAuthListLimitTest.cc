/**
 *******************************************************************************
 *  @file           potrAuthListLimitTest.cc
 *  @brief          証明書の一覧の大きさの数え方と、受け取る一覧の上限を確認します。
 *******************************************************************************
 */
#include <testfw.h>
#include <mock_openssl.h>
#include <porter/porter_result.h>
#include <porter/security/potr_auth.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <ostream>
#include <string>

#include "potrAuthTestSupport.h"

namespace
{

/** 2 つの証明書を続けて書いた PEM ファイルです。スコープを抜けると削除します。 */
class certificate_bundle
{
  public:
    certificate_bundle(const std::string &first, const std::string &second)
        : path_(
              (std::filesystem::temp_directory_path() /
               ("porter-list-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".pem"))
                  .string())
    {
        std::ofstream output(path_, std::ios::binary | std::ios::trunc);
        output << read(first) << "\n" << read(second);
    }

    ~certificate_bundle()
    {
        std::error_code error;
        std::filesystem::remove(path_, error);
    }

    certificate_bundle(const certificate_bundle &) = delete;
    certificate_bundle &operator=(const certificate_bundle &) = delete;

    const std::string &path() const
    {
        return path_;
    }

  private:
    static std::string read(const std::string &name)
    {
        std::ifstream input(data_path(name + ".pem"), std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    }

    std::string path_;
};

/** limit で始まる証明書を自端の証明書とする構成です。秘密鍵は共通です。 */
struct limit_configuration : auth_configuration
{
    limit_configuration(const char *identity, int mode) : auth_configuration(identity, mode, "client")
    {
        key = data_path("limit-key.pem");
        config.key_file = key.c_str();

        if (mode != 1)
        {
            authority = data_path("limit_ca.pem");
            config.ca_file = authority.c_str();
        }
    }
};

/** 送る証明書の一覧の構成と、数えた結果の組です。 */
struct list_size_case
{
    const char *name;
    const char *certificate;
    const char *following; /* 同じファイルに続けて書く証明書。続けない場合は nullptr。 */
    int mode;              /* 0 は ca_file だけ、1 は pinned_certs だけ、2 は両方。 */
    int padding;
    size_t expected_count;
    size_t expected_size;
};

void PrintTo(const list_size_case &value, std::ostream *output);
void PrintTo(const list_size_case &value, std::ostream *output)
{
    *output << "name: " << value.name;
}

/** 受け取る一覧の大きさと、鍵を確立できるかどうかの組です。 */
struct receive_limit_case
{
    const char *name;
    const char *certificate;
    potr_internal_auth_transport transport;
    int is_server_receiver;
    int is_accepted;
    int padding;
};

void PrintTo(const receive_limit_case &value, std::ostream *output);
void PrintTo(const receive_limit_case &value, std::ostream *output)
{
    *output << "name: " << value.name;
}

} // namespace

class potrAuthListSizeTest : public TestWithParam<list_size_case>
{
};

// 送る証明書の一覧の数と大きさを、cert_file の証明書の数と ca_file の有無に応じて求めることの確認
TEST_P(potrAuthListSizeTest, measures_certificates_to_send)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    const list_size_case &param = GetParam();
    limit_configuration own(param.certificate, param.mode);
    const certificate_bundle bundle(param.certificate, param.following == nullptr ? "client" : param.following);

    if (param.following != nullptr)
    {
        own.config.cert_file = bundle.path().c_str(); // [状態] - 2 つの証明書を cert_file に続けて書く。
    }

    const potr_internal_auth_transport transports[] = {POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM,
                                                       POTR_INTERNAL_AUTH_TRANSPORT_STREAM};

    for (const potr_internal_auth_transport transport : transports)
    {
        potr_internal_auth_credentials *credentials = nullptr;
        size_t actual_count = 0U;
        size_t actual_size = 0U;

        // [状態] - 認証情報を読み込む。
        // [状態確認] - potr_internal_auth_credentials_create() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_auth_credentials_create(&own.config, transport, &credentials));

        // Pre-Assert

        // Act
        // [手順] - potr_internal_auth_credentials_measure_certificate_list() を呼び出す。
        const int actual_ret =
            potr_internal_auth_credentials_measure_certificate_list(credentials, &actual_count, &actual_size);

        // Assert
        // [確認_正常系] - potr_internal_auth_credentials_measure_certificate_list() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, actual_ret);

        // [確認_正常系] - actual_count が param.expected_count と一致すること。
        EXPECT_EQ(param.expected_count, actual_count);

        // [確認_正常系] - actual_size が param.expected_size と一致すること。(UDP と TCP で同じ数え方であることの確認)
        EXPECT_EQ(param.expected_size, actual_size);

        // Cleanup
        potr_internal_auth_credentials_dispose(credentials);
    }
}

INSTANTIATE_TEST_SUITE_P(Lists, potrAuthListSizeTest,
                         Values(list_size_case{"pinned_only", "limit_tls", nullptr, 1, 0, 1U, 16384U},
                                list_size_case{"pinned_only_over", "limit_tls_over", nullptr, 1, 0, 1U, 16385U},
                                list_size_case{"built_from_ca_file", "limit_chain", nullptr, 0, 0, 2U, 16384U},
                                list_size_case{"built_from_ca_file_over", "limit_chain_over", nullptr, 0, 0, 2U,
                                               16385U},
                                list_size_case{"cert_file_only", "limit_chain", "limit_ca", 1, 0, 2U, 16384U},
                                list_size_case{"ca_file_not_added", "limit_chain", "limit_ca", 2, 0, 2U, 16384U}),
                         [](const TestParamInfo<list_size_case> &param_info)
                         { return std::string(param_info.param.name); });

// 送る証明書の一覧を求める関数が、引数の誤りと OpenSSL の失敗を結果コードで返すことの確認
TEST(potrAuthListSizeFailureTest, reports_invalid_arguments_and_openssl_failures)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    limit_configuration own("limit_chain", 0);
    potr_internal_auth_credentials *credentials = nullptr;
    size_t count = 1U;
    size_t size = 1U;

    // [状態] - 認証情報を読み込む。
    // [状態確認] - potr_internal_auth_credentials_create() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_internal_auth_credentials_create(&own.config, POTR_INTERNAL_AUTH_TRANSPORT_STREAM, &credentials));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - X509_STORE_CTX_new() が 1 回以上呼び出されること。
    // [Pre-Assert手順] - X509_STORE_CTX_new() から 1 回目は nullptr を返し、2 回目以降は OpenSSL の処理へ委譲する。
    EXPECT_CALL(mock_openssl, X509_STORE_CTX_new(_, _, _))
        .WillOnce(Return(nullptr))
        .WillRepeatedly(delegate_real_X509_STORE_CTX_new);

    // [Pre-Assert確認_異常系] - X509_STORE_CTX_get0_chain() が 1 回以上呼び出されること。
    // [Pre-Assert手順] - X509_STORE_CTX_get0_chain() から 1 回目は nullptr を返し、2 回目以降は OpenSSL の処理へ委譲する。
    EXPECT_CALL(mock_openssl, X509_STORE_CTX_get0_chain(_, _, _, _))
        .WillOnce(Return(nullptr))
        .WillRepeatedly(delegate_real_X509_STORE_CTX_get0_chain);

    // [Pre-Assert確認_異常系] - i2d_X509() が 1 回呼び出されること。
    // [Pre-Assert手順] - i2d_X509() から -1 を返す。
    EXPECT_CALL(mock_openssl, i2d_X509(_, _, _, _, _)).WillOnce(Return(-1));

    // Act
    // [手順] - 認証情報、数の出力先、大きさの出力先に、それぞれ nullptr を指定して呼び出す。
    const int actual_ret_credentials = potr_internal_auth_credentials_measure_certificate_list(nullptr, &count, &size);
    const int actual_ret_count = potr_internal_auth_credentials_measure_certificate_list(credentials, nullptr, &size);
    const int actual_ret_size = potr_internal_auth_credentials_measure_certificate_list(credentials, &count, nullptr);

    // [手順] - X509_STORE_CTX_new() が失敗する状態で呼び出す。
    const int actual_ret_memory = potr_internal_auth_credentials_measure_certificate_list(credentials, &count, &size);

    // [手順] - 一覧を組み立てられない状態で呼び出す。
    const int actual_ret_chain = potr_internal_auth_credentials_measure_certificate_list(credentials, &count, &size);

    // [手順] - i2d_X509() が失敗する状態で呼び出す。
    const int actual_ret_encode = potr_internal_auth_credentials_measure_certificate_list(credentials, &count, &size);

    // Assert
    // [確認_異常系] - 認証情報に nullptr を指定した場合の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, actual_ret_credentials);

    // [確認_異常系] - 数の出力先に nullptr を指定した場合の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, actual_ret_count);

    // [確認_異常系] - 大きさの出力先に nullptr を指定した場合の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, actual_ret_size);

    // [確認_異常系] - X509_STORE_CTX_new() の失敗時の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, actual_ret_memory);

    // [確認_異常系] - 一覧を組み立てられない場合の戻り値が POTR_ERR_UNKNOWN であること。
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual_ret_chain);

    // [確認_異常系] - i2d_X509() の失敗時の戻り値が POTR_ERR_UNKNOWN であること。
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual_ret_encode);
    EXPECT_EQ(0U, count); // [確認_異常系] - count が 0 であること。
    EXPECT_EQ(0U, size);  // [確認_異常系] - size が 0 であること。

    // Cleanup
    potr_internal_auth_credentials_dispose(credentials);
}

class potrAuthReceiveLimitTest : public TestWithParam<receive_limit_case>
{
};

// 受け取った証明書の一覧が 16,384 バイトなら鍵を確立でき、1 バイトでも超えると失敗し、ほかの相手とは確立できることの確認
TEST_P(potrAuthReceiveLimitTest, accepts_list_up_to_limit)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    const receive_limit_case &param = GetParam();
    limit_configuration sending(param.certificate, 1); // [状態] - 送る側の証明書の一覧を、証明書 1 つだけとする。
    auth_configuration receiving("client", 1, param.certificate);
    auth_configuration other("server", 1, "client");
    auth_configuration receiving_other("client", 1, "server");
    const char *const pinned[] = {receiving.pinned.c_str(), receiving_other.pinned.c_str()};
    receiving.config.pinned_certs = pinned; // [状態] - 受け取る側が、送る側と、もう 1 つの相手の証明書を登録する。
    receiving.config.pinned_cert_count = 2U;
    auth_pair pair;
    auth_pair other_pair;
    const bool is_server_receiver = param.is_server_receiver != 0;
    const potr_internal_auth_config &client_config = is_server_receiver ? sending.config : receiving.config;
    const potr_internal_auth_config &server_config = is_server_receiver ? receiving.config : sending.config;
    const potr_internal_auth_config &other_client_config = is_server_receiver ? other.config : receiving.config;
    const potr_internal_auth_config &other_server_config = is_server_receiver ? receiving.config : other.config;

    // [サブ手順参照 名前=auth_pair.open]
    const int open_ret = pair.open(client_config, server_config, param.transport, 1200U);
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - pair.open() の戻り値が POTR_OK であること。

    // [サブ手順参照 名前=auth_pair.open]
    const int other_open_ret = other_pair.open(other_client_config, other_server_config, param.transport, 1200U);
    ASSERT_EQ(POTR_OK, other_open_ret); // [状態確認] - other_pair.open() の戻り値が POTR_OK であること。

    // Pre-Assert

    // Act
    pair.exchange();       // [サブ手順参照 名前=auth_pair.exchange]
    other_pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange]

    // Assert
    const potr_internal_auth_session *const receiver = is_server_receiver ? pair.server : pair.client;
    const potr_internal_auth_state receiver_state =
        is_server_receiver ? pair.report.server_state : pair.report.client_state;

    if (param.is_accepted != 0)
    {
        // [確認_正常系] - pair.report.client_state が POTR_INTERNAL_AUTH_STATE_ESTABLISHED であること。
        EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.client_state);

        // [確認_正常系] - pair.report.server_state が POTR_INTERNAL_AUTH_STATE_ESTABLISHED であること。
        EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.server_state);
    }
    else
    {
        // [確認_異常系] - receiver_state が POTR_INTERNAL_AUTH_STATE_FAILED であること。
        EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_FAILED, receiver_state);

        // [確認_異常系] - potr_internal_auth_session_failure_reason() の戻り値が、上限を超えたことを表す文言であること。
        EXPECT_STREQ("handshake failed or peer rejected certificate (OpenSSL: excessive message size)",
                     potr_internal_auth_session_failure_reason(receiver));
    }

    // [確認_正常系] - other_pair.report.client_state が POTR_INTERNAL_AUTH_STATE_ESTABLISHED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, other_pair.report.client_state);

    // [確認_正常系] - other_pair.report.server_state が POTR_INTERNAL_AUTH_STATE_ESTABLISHED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, other_pair.report.server_state);
}
// [サブ手順参照 名前=auth_pair.cleanup]

INSTANTIATE_TEST_SUITE_P(
    Limits, potrAuthReceiveLimitTest,
    Values(receive_limit_case{"udp_server", "limit_dtls", POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM, 1, 1, 0},
           receive_limit_case{"udp_server_over", "limit_dtls_over", POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM, 1, 0, 0},
           receive_limit_case{"udp_client", "limit_dtls", POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM, 0, 1, 0},
           receive_limit_case{"udp_client_over", "limit_dtls_over", POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM, 0, 0, 0},
           receive_limit_case{"tcp_server", "limit_tls", POTR_INTERNAL_AUTH_TRANSPORT_STREAM, 1, 1, 0},
           receive_limit_case{"tcp_server_over", "limit_tls_over", POTR_INTERNAL_AUTH_TRANSPORT_STREAM, 1, 0, 0},
           receive_limit_case{"tcp_client", "limit_tls", POTR_INTERNAL_AUTH_TRANSPORT_STREAM, 0, 1, 0},
           receive_limit_case{"tcp_client_over", "limit_tls_over", POTR_INTERNAL_AUTH_TRANSPORT_STREAM, 0, 0, 0}),
    [](const TestParamInfo<receive_limit_case> &param_info) { return std::string(param_info.param.name); });
