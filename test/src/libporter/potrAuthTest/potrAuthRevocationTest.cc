/**
 *******************************************************************************
 *  @file           potrAuthRevocationTest.cc
 *  @brief          失効リストの読み直しと、確立済みの認証セッションの証明書の再検証を検証します。
 *******************************************************************************
 */
#include <testfw.h>
#include <mock_openssl.h>
#include <mock_cplat.h>
#include <porter/porter_result.h>
#include <porter/security/potr_auth.h>
#include <atomic>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "potrAuthTestSupport.h"

using namespace testing;

namespace
{

/** 差し替えられる失効リストのファイル。破棄するときに削除します。 */
class revocation_file
{
  public:
    explicit revocation_file(const std::string &name) : path_(std::filesystem::temp_directory_path() / unique_name())
    {
        replace(name);
        text_ = path_.string();
    }

    ~revocation_file()
    {
        std::error_code error;

        std::filesystem::remove(path_, error);
    }

    revocation_file(const revocation_file &) = delete;
    revocation_file &operator=(const revocation_file &) = delete;

    /** テスト用の失効リストの内容に置き換えます。 */
    void replace(const std::string &name) const
    {
        std::filesystem::copy_file(data_path(name), path_, std::filesystem::copy_options::overwrite_existing);
    }

    /** ファイルを削除します。 */
    void remove() const
    {
        std::filesystem::remove(path_);
    }

    const char *c_str() const
    {
        return text_.c_str();
    }

  private:
    static std::string unique_name()
    {
        static std::atomic<unsigned> count{0U};

        return "porter-revocation-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
               "-" + std::to_string(count.fetch_add(1U)) + ".pem";
    }

    std::filesystem::path path_;
    std::string text_;
};

/** 失効リストを読み直して、認証情報へ反映します。読み込みの結果を返します。 */
int reload(potr_internal_auth_credentials *credentials)
{
    potr_internal_auth_revocations *revocations = nullptr;
    const int ret = potr_internal_auth_revocations_load(credentials, &revocations);

    potr_internal_auth_credentials_apply_revocations(credentials, revocations);

    return ret;
}

class potrAuthRevocationTest : public TestWithParam<potr_internal_auth_transport>
{
  protected:
    // [サブ手順 名前=potrAuthRevocationTest.OpenPair]
    void OpenPair(auth_pair &pair, int server_mode)
    {
        auth_configuration client("client", 0, "server");
        auth_configuration server("server", server_mode, "client");
        server.config.crl_file = revocations.c_str();

        // [状態確認] - 失効リストを使うサーバーと、証明書 client.pem を使うクライアントの認証セッションを作れること。
        ASSERT_EQ(POTR_OK, pair.open(client.config, server.config, GetParam()));
    }
    // [サブ手順終了]

    revocation_file revocations{"crl.pem"};
};

} // namespace

// 失効リストを読み直した後の再検証で、失効した相手だけを不合格にすることの確認
// potr-req: id=POTR-SECURITY-FUNC-018; uuid=937cf768-6c4e-492d-b8a5-535bda01bdb4
TEST_P(potrAuthRevocationTest, reverify_rejects_certificate_revoked_after_establishment)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_pair pair;
    OpenPair(pair, 0); // [サブ手順参照 名前=potrAuthRevocationTest.OpenPair 回数=PARAM]
    pair.exchange();   // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // [状態確認] - サーバーの認証が完了していること。
    ASSERT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.server_state);

    // [状態確認] - 失効リストに載っていない間の再検証が POTR_OK を返すこと。
    ASSERT_EQ(POTR_OK, potr_internal_auth_session_reverify(pair.server));

    // Pre-Assert

    // Act
    const int same_reload_ret = reload(pair.server_credentials);            // [手順] - 同じ内容の失効リストを読み直す。
    const int valid_ret = potr_internal_auth_session_reverify(pair.server); // [手順] - 相手の証明書を再検証する。
    revocations.replace("client_revoked_crl.pem");

    // [手順] - client.pem を登録した失効リストを読み直す。
    const int revoked_reload_ret = reload(pair.server_credentials);
    const int revoked_ret = potr_internal_auth_session_reverify(pair.server); // [手順] - 相手の証明書を再検証する。
    potr_internal_auth_state state = POTR_INTERNAL_AUTH_STATE_IN_PROGRESS;

    // [手順] - 不合格の後の認証セッションの状態を取得する。
    const int receive_ret = potr_internal_auth_session_receive(pair.server, nullptr, 0U, &state);

    // Assert
    EXPECT_EQ(POTR_OK, same_reload_ret);       // [確認_正常系 回数=PARAM] - 同じ内容の読み直しが成功すること。
    EXPECT_EQ(POTR_OK, valid_ret);             // [確認_正常系 回数=PARAM] - 失効していない相手が合格すること。
    EXPECT_EQ(POTR_OK, revoked_reload_ret);    // [確認_正常系 回数=PARAM] - 新しい内容の読み直しが成功すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, revoked_ret); // [確認_異常系 回数=PARAM] - 失効した相手が不合格になること。

    // [確認_異常系 回数=PARAM] - 不合格の理由が失効であること。
    EXPECT_THAT(potr_internal_auth_session_failure_reason(pair.server), HasSubstr("certificate revoked"));
    EXPECT_EQ(POTR_OK, receive_ret); // [確認_異常系 回数=PARAM] - 状態の取得が成功すること。

    // [確認_異常系 回数=PARAM] - 不合格の後の状態が FAILED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_FAILED, state);
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

// 読み直した失効リストを、その後に始めた鍵の確立にも使うことの確認
// potr-req: id=POTR-SECURITY-FUNC-018; uuid=937cf768-6c4e-492d-b8a5-535bda01bdb4
TEST_P(potrAuthRevocationTest, new_session_uses_reloaded_revocations)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_pair pair;
    potr_internal_auth_session *new_server = nullptr;
    OpenPair(pair, 0); // [サブ手順参照 名前=potrAuthRevocationTest.OpenPair 回数=PARAM]
    revocations.replace("client_revoked_crl.pem");

    // [状態確認] - client.pem を登録した失効リストを読み直せること。
    ASSERT_EQ(POTR_OK, reload(pair.server_credentials));

    // [状態確認] - 読み直した後の認証情報から、新しい認証セッションを作れること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_session_create(pair.server_credentials, POTR_INTERNAL_AUTH_ROLE_SERVER, 512U,
                                                         &new_server));
    potr_internal_auth_session_dispose(pair.server);
    pair.server = new_server;

    // Pre-Assert

    // Act
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // Assert
    // [確認_異常系 回数=PARAM] - 失効した相手との認証が FAILED になること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_FAILED, pair.report.server_state);

    // [確認_異常系 回数=PARAM] - 不合格の理由が失効であること。
    EXPECT_THAT(potr_internal_auth_session_failure_reason(pair.server), HasSubstr("certificate revoked"));
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

// 鍵の確立の途中で失効リストが入れ替わった場合に、完了する前に新しい失効リストで検証することの確認
// potr-req: id=POTR-SECURITY-FUNC-018; uuid=937cf768-6c4e-492d-b8a5-535bda01bdb4
TEST_P(potrAuthRevocationTest, handshake_in_progress_uses_reloaded_revocations)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_pair pair;
    int verified_count = 0;
    OpenPair(pair, 0); // [サブ手順参照 名前=potrAuthRevocationTest.OpenPair 回数=PARAM]

    // [状態] - サーバーが相手の証明書を検証した直後に、client.pem を登録した失効リストへ入れ替わる条件を用意する。
    ON_CALL(mock_openssl, X509_verify_cert(_, _, _, _))
        .WillByDefault(
            [&](const char *file, const int line, const char *func, X509_STORE_CTX *store)
            {
                const int ret = delegate_real_X509_verify_cert(file, line, func, store);

                verified_count++;

                /* 1 回目はクライアントによるサーバーの証明書の検証、2 回目はサーバーによる検証である。 */
                if (verified_count == 2)
                {
                    revocations.replace("client_revoked_crl.pem");
                    EXPECT_EQ(POTR_OK, reload(pair.server_credentials));
                }

                return ret;
            });

    // Pre-Assert

    // Act
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // Assert
    EXPECT_EQ(3, verified_count); // [確認_正常系 回数=PARAM] - サーバーが、入れ替わった後にもう 1 回検証すること。

    // [確認_異常系 回数=PARAM] - 失効した相手との認証が ESTABLISHED にならず、FAILED になること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_FAILED, pair.report.server_state);
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

// 失効リストのファイルを読み取れない場合に、前回の失効リストを使い続けることの確認
// potr-req: id=POTR-SECURITY-FUNC-019; uuid=40057e69-90f4-4db7-b5a0-4effc8ba1118
TEST_P(potrAuthRevocationTest, unreadable_file_keeps_previous_revocations)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_pair pair;
    potr_internal_auth_revocations *loaded = reinterpret_cast<potr_internal_auth_revocations *>(0x1);
    OpenPair(pair, 0); // [サブ手順参照 名前=potrAuthRevocationTest.OpenPair 回数=PARAM]
    pair.exchange();   // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // [状態確認] - サーバーの認証が完了していること。
    ASSERT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.server_state);
    revocations.remove(); // [状態] - 失効リストのファイルを削除する。

    // Pre-Assert

    // Act
    // [手順] - 削除した失効リストを読み直し、読み取れなかった結果を反映する。
    const int absent_ret = potr_internal_auth_revocations_load(pair.server_credentials, &loaded);
    potr_internal_auth_credentials_apply_revocations(pair.server_credentials, loaded);
    const int kept_ret = potr_internal_auth_session_reverify(pair.server); // [手順] - 相手の証明書を再検証する。
    const potr_internal_auth_revocation_state kept_state =
        potr_internal_auth_credentials_get_revocation_state(pair.server_credentials); // [手順] - 状態を取得する。

    // Assert
    EXPECT_EQ(POTR_ERR_IO, absent_ret); // [確認_異常系 回数=PARAM] - 読み直しが POTR_ERR_IO を返すこと。
    EXPECT_EQ(nullptr, loaded);         // [確認_異常系 回数=PARAM] - 出力が NULL であること。
    EXPECT_EQ(POTR_OK, kept_ret);       // [確認_正常系 回数=PARAM] - 前回の失効リストで合格すること。

    // [確認_正常系 回数=PARAM] - 前回の失効リストの状態のままであること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_REVOCATION_STATE_CURRENT, kept_state);
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

// 更新予定を過ぎた失効リストでは相手を不合格にし、新しい失効リストを置くと認証できることの確認
// potr-req: id=POTR-SECURITY-FUNC-019; uuid=40057e69-90f4-4db7-b5a0-4effc8ba1118
TEST_P(potrAuthRevocationTest, expired_revocations_reject_every_peer_until_renewed)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_pair pair;
    potr_internal_auth_session *new_client = nullptr;
    potr_internal_auth_session *new_server = nullptr;
    OpenPair(pair, 0); // [サブ手順参照 名前=potrAuthRevocationTest.OpenPair 回数=PARAM]
    pair.exchange();   // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // [状態確認] - サーバーの認証が完了していること。
    ASSERT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.server_state);

    // Pre-Assert

    // Act
    revocations.replace("expired_crl.pem");
    const int expired_reload_ret = reload(pair.server_credentials); // [手順] - 更新予定を過ぎた失効リストを読み直す。
    const potr_internal_auth_revocation_state expired_state =
        potr_internal_auth_credentials_get_revocation_state(pair.server_credentials); // [手順] - 状態を取得する。
    const int expired_ret = potr_internal_auth_session_reverify(pair.server); // [手順] - 相手の証明書を再検証する。
    const std::string expired_reason = potr_internal_auth_session_failure_reason(pair.server);

    // Assert
    EXPECT_EQ(POTR_OK, expired_reload_ret); // [確認_正常系 回数=PARAM] - 読み直しは成功すること。

    // [確認_異常系 回数=PARAM] - 更新予定を過ぎた状態であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_REVOCATION_STATE_EXPIRED, expired_state);
    EXPECT_EQ(POTR_ERR_PROTOCOL, expired_ret); // [確認_異常系 回数=PARAM] - 失効していない相手も不合格になること。

    // [確認_異常系 回数=PARAM] - 理由が失効リストを使えないことであること。
    EXPECT_THAT(expired_reason, HasSubstr("revocation list unavailable or invalid"));

    // Act_2
    revocations.replace("crl.pem");
    const int renewed_reload_ret = reload(pair.server_credentials); // [手順] - 新しい失効リストを読み直す。

    // [状態確認] - 新しい認証セッションをクライアントに作れること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_session_create(pair.client_credentials, POTR_INTERNAL_AUTH_ROLE_CLIENT, 512U,
                                                         &new_client));

    // [状態確認] - 新しい認証セッションをサーバーに作れること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_session_create(pair.server_credentials, POTR_INTERNAL_AUTH_ROLE_SERVER, 512U,
                                                         &new_server));
    potr_internal_auth_session_dispose(pair.client);
    potr_internal_auth_session_dispose(pair.server);
    pair.client = new_client;
    pair.server = new_server;
    pair.report = exchange_report();
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // Assert_2
    EXPECT_EQ(POTR_OK, renewed_reload_ret); // [確認_正常系 回数=PARAM] - 読み直しが成功すること。

    // [確認_正常系 回数=PARAM] - 新しい失効リストを置いた後は、認証が完了すること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.server_state);
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

// 直接登録した相手の再検証では、失効リストを使わないことの確認
// potr-req: id=POTR-SECURITY-FUNC-018; uuid=937cf768-6c4e-492d-b8a5-535bda01bdb4
TEST_P(potrAuthRevocationTest, pinned_peer_is_not_checked_against_revocations)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_pair pair;
    OpenPair(pair, 2); // [サブ手順参照 名前=potrAuthRevocationTest.OpenPair 回数=PARAM]
    pair.exchange();   // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // [状態確認] - サーバーの認証が完了していること。
    ASSERT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.server_state);
    revocations.replace("client_revoked_crl.pem");

    // [状態確認] - client.pem を登録した失効リストを読み直せること。
    ASSERT_EQ(POTR_OK, reload(pair.server_credentials));

    // Pre-Assert

    // Act
    const int actual_ret = potr_internal_auth_session_reverify(pair.server); // [手順] - 相手の証明書を再検証する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系 回数=PARAM] - 直接登録した相手が合格すること。
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

// 再検証を、鍵の確立と同じ用途とセキュリティ レベルで行い、メモリの不足を不合格と区別することの確認
TEST_P(potrAuthRevocationTest, reverify_uses_handshake_conditions_and_reports_memory_shortage)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    auth_pair pair;
    OpenPair(pair, 0); // [サブ手順参照 名前=potrAuthRevocationTest.OpenPair 回数=PARAM]

    // [状態確認] - 認証の前の再検証が、相手の証明書がないため POTR_ERR_UNSUPPORTED を返すこと。
    ASSERT_EQ(POTR_ERR_UNSUPPORTED, potr_internal_auth_session_reverify(pair.server));
    pair.exchange(); // [サブ手順参照 名前=auth_pair.exchange 回数=PARAM]

    // [状態確認] - 両端の認証が完了していること。
    ASSERT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.client_state);

    // [状態確認] - サーバーの認証が完了していること。
    ASSERT_EQ(POTR_INTERNAL_AUTH_STATE_ESTABLISHED, pair.report.server_state);

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - サーバーの再検証が、クライアントの証明書の用途 ssl_client で 1 回検証すること。
    // [Pre-Assert手順] - X509_STORE_CTX_set_default() から OpenSSL の処理へ委譲する。
    EXPECT_CALL(mock_openssl, X509_STORE_CTX_set_default(_, _, _, _, StrEq("ssl_client")))
        .WillOnce(Invoke(delegate_real_X509_STORE_CTX_set_default));

    // [Pre-Assert確認_正常系 回数=PARAM] - クライアントの再検証が、サーバーの証明書の用途 ssl_server で 1 回検証すること。
    // [Pre-Assert手順] - X509_STORE_CTX_set_default() から OpenSSL の処理へ委譲する。
    EXPECT_CALL(mock_openssl, X509_STORE_CTX_set_default(_, _, _, _, StrEq("ssl_server")))
        .WillOnce(Invoke(delegate_real_X509_STORE_CTX_set_default));

    // [Pre-Assert確認_正常系 回数=PARAM] - セキュリティ レベルを、それぞれの接続から 1 回ずつ取得すること。
    // [Pre-Assert手順] - SSL_get_security_level() から 3 と 2 を返す。
    EXPECT_CALL(mock_openssl, SSL_get_security_level(_, _, _, _)).WillOnce(Return(3)).WillOnce(Return(2));
    Sequence levels;

    // [Pre-Assert確認_正常系 回数=PARAM] - 取得したレベル 3 を、1 回だけ検証の条件に使うこと。
    EXPECT_CALL(mock_openssl, X509_VERIFY_PARAM_set_auth_level(_, _, _, _, 3)).InSequence(levels);

    // [Pre-Assert確認_正常系 回数=PARAM] - 取得したレベル 2 を、レベル 3 の後に 1 回だけ検証の条件に使うこと。
    EXPECT_CALL(mock_openssl, X509_VERIFY_PARAM_set_auth_level(_, _, _, _, 2)).InSequence(levels);

    // [Pre-Assert確認_異常系 回数=PARAM] - X509_STORE_CTX_new() が 3 回呼び出されること。
    // [Pre-Assert手順] - 2 回は OpenSSL の処理へ委譲し、3 回目は nullptr を返す。
    EXPECT_CALL(mock_openssl, X509_STORE_CTX_new(_, _, _))
        .WillOnce(Invoke(delegate_real_X509_STORE_CTX_new))
        .WillOnce(Invoke(delegate_real_X509_STORE_CTX_new))
        .WillOnce(Return(nullptr));

    // Act
    const int server_ret = potr_internal_auth_session_reverify(pair.server); // [手順] - サーバー側で再検証する。
    const int client_ret = potr_internal_auth_session_reverify(pair.client); // [手順] - クライアント側で再検証する。

    // [手順] - メモリが不足する状態で再検証する。
    const int memory_ret = potr_internal_auth_session_reverify(pair.server);
    const int null_ret = potr_internal_auth_session_reverify(nullptr); // [手順] - NULL の認証セッションを渡す。

    // Assert
    EXPECT_EQ(POTR_OK, server_ret);                // [確認_正常系 回数=PARAM] - サーバー側が合格すること。
    EXPECT_EQ(POTR_OK, client_ret);                // [確認_正常系 回数=PARAM] - クライアント側が合格すること。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, memory_ret); // [確認_異常系 回数=PARAM] - メモリの不足を返すこと。

    // [確認_異常系 回数=PARAM] - NULL を POTR_ERR_INVALID_ARGUMENT で拒むこと。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_ret);
}
// [サブ手順参照 名前=auth_pair.cleanup 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(transports, potrAuthRevocationTest,
                         Values(POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM, POTR_INTERNAL_AUTH_TRANSPORT_STREAM));

// 更新予定までの残りが 24 時間を切ったかを、1 秒の単位で判定することの確認
// potr-req: id=POTR-SECURITY-FUNC-019; uuid=40057e69-90f4-4db7-b5a0-4effc8ba1118
TEST(potrAuthRevocationStateTest, warns_when_less_than_one_day_remains)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    NiceMock<Mock_cplat> mock_cplat;
    auth_configuration server("server", 0, "client");
    const std::string revocations = data_path("crl.pem");
    server.config.crl_file = revocations.c_str();
    potr_internal_auth_credentials *credentials = nullptr;
    potr_internal_auth_credentials *unlimited = nullptr;
    auth_configuration without_revocations("server", 0, "client");
    int64_t now = 0;

    // [状態確認] - 失効リストを使う認証情報を作れること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_credentials_create(&server.config, POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM,
                                                             &credentials));

    // [状態確認] - 失効リストを使わない認証情報を作れること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_credentials_create(&without_revocations.config,
                                                             POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM, &unlimited));

    // [状態] - 更新予定が時刻 1,000,000 になるように、X509_cmp_time() の既定動作を設定する。
    ON_CALL(mock_openssl, X509_cmp_time(_, _, _, _, _))
        .WillByDefault(
            [](Unused, Unused, Unused, Unused, const time_t *reference)
            {
                if (static_cast<time_t>(1000000) > *reference)
                {
                    return 1;
                }

                return -1;
            });

    // [状態] - cplat_utc_time_now() から now を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_utc_time_now(_))
        .WillByDefault(
            [&now](cplat_utc_time *out)
            {
                out->tv_sec = now;
                out->tv_nsec = 0;
                return CPLAT_OK;
            });

    // Pre-Assert

    // Act
    now = 1000000 - 86400;
    const potr_internal_auth_revocation_state day_state =
        potr_internal_auth_credentials_get_revocation_state(credentials); // [手順] - 残りが 24 時間の時刻で取得する。
    now++;
    const potr_internal_auth_revocation_state short_state = potr_internal_auth_credentials_get_revocation_state(
        credentials); // [手順] - 残りが 24 時間より 1 秒短い時刻で取得する。
    const potr_internal_auth_revocation_state unlimited_state =
        potr_internal_auth_credentials_get_revocation_state(unlimited); // [手順] - 失効リストのない認証情報で取得する。

    // Assert
    // [確認_正常系] - 残りが 24 時間では、警告の対象にしないこと。
    EXPECT_EQ(POTR_INTERNAL_AUTH_REVOCATION_STATE_CURRENT, day_state);

    // [確認_異常系] - 残りが 24 時間を切ると、警告の対象にすること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_REVOCATION_STATE_EXPIRING, short_state);

    // [確認_正常系] - 失効リストを使わない場合は、期限がないこと。
    EXPECT_EQ(POTR_INTERNAL_AUTH_REVOCATION_STATE_NO_LIMIT, unlimited_state);

    // Cleanup
    potr_internal_auth_credentials_dispose(unlimited);
    potr_internal_auth_credentials_dispose(credentials);
}

// 1 つのファイルに複数の失効リストがある場合に、最も早い更新予定で判定することの確認
// potr-req: id=POTR-SECURITY-FUNC-019; uuid=40057e69-90f4-4db7-b5a0-4effc8ba1118
TEST(potrAuthRevocationStateTest, earliest_next_update_is_used)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    const std::vector<std::vector<std::string>> orders = {{"crl.pem", "expired_crl.pem"},
                                                          {"expired_crl.pem", "crl.pem"}};

    for (const auto &order : orders)
    {
        SCOPED_TRACE(order.front());
        auth_configuration server("server", 0, "client");
        const std::filesystem::path path =
            std::filesystem::temp_directory_path() /
            ("porter-revocation-order-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
             ".pem");

        {
            std::ofstream output(path, std::ios::binary);

            for (const std::string &name : order)
            {
                std::ifstream input(data_path(name), std::ios::binary);
                output << input.rdbuf();
            }
        }

        // [状態] - 更新予定まで長い失効リストと、更新予定を過ぎた失効リストを、順序を変えて 1 つのファイルに書く。
        const std::string revocations = path.string();
        server.config.crl_file = revocations.c_str();
        potr_internal_auth_credentials *credentials = nullptr;

        // [状態確認] - 認証情報を作れること。
        ASSERT_EQ(POTR_OK, potr_internal_auth_credentials_create(&server.config, POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM,
                                                                 &credentials));

        // Pre-Assert

        // Act
        const potr_internal_auth_revocation_state state =
            potr_internal_auth_credentials_get_revocation_state(credentials); // [手順] - 状態を取得する。

        // Assert
        // [確認_異常系 回数=2] - 順序によらず、更新予定を過ぎた状態であること。
        EXPECT_EQ(POTR_INTERNAL_AUTH_REVOCATION_STATE_EXPIRED, state);

        // Cleanup
        potr_internal_auth_credentials_dispose(credentials);
        std::filesystem::remove(path);
    }
}

// 失効リストの読み直しで資源が不足した場合に、理由を返して何も残さないことの確認
TEST(potrAuthRevocationLoadTest, failure_returns_reason_without_output)
{
    // Arrange
    NiceMock<Mock_openssl> mock_openssl;
    NiceMock<Mock_cplat> mock_cplat;
    auth_configuration server("server", 0, "client");
    auth_configuration without_revocations("server", 0, "client");
    const std::string revocations = data_path("crl.pem");
    server.config.crl_file = revocations.c_str();
    potr_internal_auth_credentials *credentials = nullptr;
    potr_internal_auth_credentials *unlimited = nullptr;
    potr_internal_auth_revocations *const untouched = reinterpret_cast<potr_internal_auth_revocations *>(0x1);
    std::vector<potr_internal_auth_revocations *> outputs(5U, untouched);

    // [状態確認] - 失効リストを使う認証情報を作れること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_credentials_create(&server.config, POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM,
                                                             &credentials));

    // [状態確認] - 失効リストを使わない認証情報を作れること。
    ASSERT_EQ(POTR_OK, potr_internal_auth_credentials_create(&without_revocations.config,
                                                             POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM, &unlimited));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_calloc() が 3 回呼び出されること。
    // [Pre-Assert手順] - 1 回目は nullptr を返し、以後は確保する。
    EXPECT_CALL(mock_cplat, cplat_calloc(_, _))
        .WillOnce(Return(nullptr))
        .WillRepeatedly(Invoke(delegate_real_cplat_calloc));

    // [Pre-Assert確認_異常系] - X509_STORE_new() が 2 回呼び出されること。
    // [Pre-Assert手順] - 1 回目は nullptr を返し、2 回目は OpenSSL の処理へ委譲する。
    EXPECT_CALL(mock_openssl, X509_STORE_new(_, _, _))
        .WillOnce(Return(nullptr))
        .WillOnce(Invoke(delegate_real_X509_STORE_new));

    // [Pre-Assert確認_異常系] - X509_STORE_get1_all_certs() が 1 回呼び出されること。
    // [Pre-Assert手順] - nullptr を返す。
    EXPECT_CALL(mock_openssl, X509_STORE_get1_all_certs(_, _, _, _)).WillOnce(Return(nullptr));

    // Act
    // [手順] - 管理領域、証明書ストア、信頼する CA の一覧の順に確保を失敗させて、失効リストを読み直す。
    const int management_ret = potr_internal_auth_revocations_load(credentials, &outputs[0]);
    const int store_ret = potr_internal_auth_revocations_load(credentials, &outputs[1]);
    const int list_ret = potr_internal_auth_revocations_load(credentials, &outputs[2]);

    // [手順] - 失効リストのない認証情報と、NULL の認証情報で読み直す。
    const int unlimited_ret = potr_internal_auth_revocations_load(unlimited, &outputs[3]);
    const int null_ret = potr_internal_auth_revocations_load(nullptr, &outputs[4]);

    // [手順] - NULL の出力先を渡す。
    const int null_output_ret = potr_internal_auth_revocations_load(credentials, nullptr);

    // Assert
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, management_ret); // [確認_異常系] - 管理領域の不足を返すこと。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, store_ret);      // [確認_異常系] - 証明書ストアの不足を返すこと。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, list_ret);       // [確認_異常系] - 一覧の不足を返すこと。
    EXPECT_EQ(POTR_OK, unlimited_ret);                 // [確認_正常系] - 失効リストがない場合は成功すること。

    // [確認_異常系] - NULL の認証情報を POTR_ERR_INVALID_ARGUMENT で拒むこと。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_ret);

    // [確認_異常系] - NULL の出力先を POTR_ERR_INVALID_ARGUMENT で拒むこと。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_output_ret);
    EXPECT_THAT(outputs, Each(IsNull())); // [確認_異常系] - どの場合も出力が NULL であること。

    // Cleanup
    potr_internal_auth_credentials_dispose(unlimited);
    potr_internal_auth_credentials_dispose(credentials);
}
