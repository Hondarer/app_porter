#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
    #include <cplat/base/windows_sdk.h>
#elif defined(PLATFORM_LINUX)
    #include <netinet/in.h>
    #include <sys/socket.h>
#endif
#include <testfw.h>
#include <mock_openssl.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <cplat/trace/tracer.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <vector>
#include "certificate_test_support.h"

namespace
{

std::mutex s_trace_mutex;
std::vector<std::string> s_traces; /* WARNING と ERROR の診断ログ。 */

void record_trace(cplat_tracer_hook_entry *previous, cplat_tracer *tracer, cplat_trace_level level,
                  const cplat_utc_time *timestamp, const char *message, void *)
{
    if (level == CPLAT_TRACE_LEVEL_WARNING || level == CPLAT_TRACE_LEVEL_ERROR)
    {
        std::lock_guard<std::mutex> lock(s_trace_mutex);

        s_traces.emplace_back(message);
    }

    cplat_tracer_call_next_hook(previous, tracer, level, timestamp, message);
}

/* first と second の両方を含む診断ログがある場合に true を返す。 */
bool has_trace(const std::string &first, const std::string &second)
{
    std::lock_guard<std::mutex> lock(s_trace_mutex);

    for (const std::string &trace : s_traces)
    {
        if (trace.find(first) != std::string::npos && trace.find(second) != std::string::npos)
        {
            return true;
        }
    }

    return false;
}

/* first と second の両方を含む診断ログが残るまで、最長 10 秒待つ。 */
bool wait_for_trace(const std::string &first, const std::string &second)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);

    while (!has_trace(first, second))
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    return true;
}

/* 証明書の一覧の上限を確かめるための証明書を、設定に使わせる。 */
void use_limit_certificate(certificate_configuration &configuration, const std::string &name)
{
    const std::filesystem::path directory = std::filesystem::path(configuration.certificate).parent_path();

    configuration.certificate = (directory / (name + ".pem")).string();
    configuration.key = (directory / "limit-key.pem").string();
    configuration.definition.cert_file = configuration.certificate.c_str();
    configuration.definition.key_file = configuration.key.c_str();
}

/** ca.pem と limit_ca.pem の両方を信頼する CA のファイルを作り、破棄するときに削除します。 */
class both_authorities_file
{
  public:
    both_authorities_file(const std::string &path, const std::string &authority) : path_(path)
    {
        const std::filesystem::path directory = std::filesystem::path(authority).parent_path();
        std::ofstream output(path_, std::ios::binary | std::ios::trunc);

        for (const std::string &source : {authority, (directory / "limit_ca.pem").string()})
        {
            std::ifstream input(source, std::ios::binary);

            output << input.rdbuf() << "\n";
        }
    }

    ~both_authorities_file()
    {
        std::error_code error;

        std::filesystem::remove(path_, error);
    }

    both_authorities_file(const both_authorities_file &) = delete;
    both_authorities_file &operator=(const both_authorities_file &) = delete;

    const char *path() const
    {
        return path_.c_str();
    }

  private:
    std::string path_;
};

/** 自局の一覧の大きさが上限を超える構成です。 */
struct own_list_case
{
    const char *name;
    potr_type type;
    int uses_ca_file; /**< ca_file から組み立てる一覧なら 1。 */
};

void PrintTo(const own_list_case &value, std::ostream *output);
void PrintTo(const own_list_case &value, std::ostream *output)
{
    *output << "name: " << value.name;
}

} // namespace

class certificateListLimitTest : public testing::Test
{
  protected:
    // [サブ手順 名前=certificateListLimitTest.SetUp]
    void SetUp() override
    {
        {
            std::lock_guard<std::mutex> lock(s_trace_mutex);
            s_traces.clear();
        }

        delivered.store(0U);

        // [状態] - 宛先、送信元、上限を超える相手の返送用のポートを allocateTestPorts() で 3 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(3U, ports));

        // [状態] - WARNING と ERROR の診断ログを記録するフックを、porter のトレーサーに登録して開始する。
        cplat_tracer *tracer = potr_tracer_get();
        cplat_tracer_stop(tracer);
        hook = cplat_tracer_set_hook(tracer, record_trace, nullptr);
        ASSERT_NE(nullptr, hook); // [状態確認] - cplat_tracer_set_hook() の戻り値が nullptr 以外であること。

        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());
    }
    // [サブ手順終了]

    // [サブ手順 名前=certificateListLimitTest.TearDown]
    void TearDown() override
    {
        // [手順] - トレーサーを停止し、フックの登録を解除する。
        cplat_tracer_stop(potr_tracer_get());

        if (hook != nullptr)
        {
            cplat_tracer_remove_hook(potr_tracer_get(), hook);
        }
    }
    // [サブ手順終了]

    /* 自局の一覧の大きさの確認を通すため、証明書を 1 バイトと数えさせて、上限を超える証明書のサービスを開く。 */
    int open_over_limit(testing::NiceMock<Mock_openssl> &mock_openssl, const potr_global_config &settings,
                        const potr_service_def &definition, potr_role role, service_handle &handle)
    {
        ON_CALL(mock_openssl, i2d_X509(testing::_, testing::_, testing::_, testing::_, testing::_))
            .WillByDefault(testing::Return(1));
        const int ret = potr_service_open(&settings, &definition, role, 0U, nullptr, 0U, nullptr, 0U,
                                          role == POTR_ROLE_RECEIVER ? receive_data : nullptr, &handle.value, nullptr);
        ON_CALL(mock_openssl, i2d_X509(testing::_, testing::_, testing::_, testing::_, testing::_))
            .WillByDefault(delegate_real_i2d_X509);

        return ret;
    }

    std::vector<uint16_t> ports;
    cplat_tracer_hook_entry *hook = nullptr;
};

class certificateOwnListLimitTest : public certificateListLimitTest, public testing::WithParamInterface<own_list_case>
{
};

// 自局の証明書の一覧が 16384 バイトなら開け、1 バイトでも超えると理由を記録して POTR_ERR_INVALID_CONFIG を返すことの確認
// potr-req: id=POTR-SECURITY-FUNC-022; uuid=00fbda43-eec9-4901-ba2d-36a5ef0d083b
// [サブ手順参照 名前=certificateListLimitTest.SetUp]
TEST_P(certificateOwnListLimitTest, open_rejects_list_over_limit)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    const own_list_case &param = GetParam();
    const potr_global_config global = global_configuration();
    const std::string base = (param.uses_ca_file != 0) ? "limit_chain" : "limit_tls";
    certificate_configuration at_limit(param.type, 0, "client", "server", ports[0], ports[1]);
    certificate_configuration over_limit(param.type, 0, "client", "server", ports[0], ports[1]);

    // [状態] - 一覧の大きさが 16384 バイトになる証明書と、16385 バイトになる証明書の設定を用意する。
    use_limit_certificate(at_limit, base);
    use_limit_certificate(over_limit, base + "_over");
    const std::string limit_authority =
        (std::filesystem::path(at_limit.authority).parent_path() / "limit_ca.pem").string();

    if (param.uses_ca_file != 0)
    {
        at_limit.definition.ca_file = limit_authority.c_str();
        over_limit.definition.ca_file = limit_authority.c_str();
    } // [状態] - param.uses_ca_file が 1 なら、発行元の証明書を ca_file に設定する。

    service_handle rejected;
    service_handle opened;

    // Pre-Assert

    // Act
    // [手順] - 16385 バイトになる設定で、受信者を開く。
    const int over_ret = potr_service_open(&global, &over_limit.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U,
                                           nullptr, 0U, receive_data, &rejected.value, nullptr);

    // [手順] - 16384 バイトになる設定で、受信者を開く。
    const int limit_ret = potr_service_open(&global, &at_limit.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                            0U, receive_data, &opened.value, nullptr);

    // Assert
    // [確認_異常系 回数=PARAM] - over_ret が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, over_ret);

    // [確認_異常系 回数=PARAM] - サービス ID、大きさ、上限、証明書の数と、直し方が記録されること。
    EXPECT_TRUE(
        has_trace("certificate: certificate list too large (service_id=9361 size=16385 limit=16384 certificates=" +
                      std::string(param.uses_ca_file != 0 ? "2" : "1") + ")",
                  "; reduce the certificates in cert_file or ca_file"));
    EXPECT_EQ(POTR_OK, limit_ret); // [確認_正常系 回数=PARAM] - limit_ret が POTR_OK であること。
}
// [サブ手順参照 名前=certificateListLimitTest.TearDown]

INSTANTIATE_TEST_SUITE_P(lists, certificateOwnListLimitTest,
                         testing::Values(own_list_case{"udp_cert_file", POTR_TYPE_UNICAST, 0},
                                         own_list_case{"udp_ca_file", POTR_TYPE_UNICAST, 1},
                                         own_list_case{"tcp_cert_file", POTR_TYPE_TCP, 0},
                                         own_list_case{"tcp_ca_file", POTR_TYPE_TCP, 1}),
                         [](const testing::TestParamInfo<own_list_case> &param_info)
                         { return std::string(param_info.param.name); });

// UDP で、上限を超える一覧を送る受信者の鍵の確立が理由を残して失敗し、ほかの受信者への配送が続くことの確認
// potr-req: id=POTR-SECURITY-FUNC-022; uuid=00fbda43-eec9-4901-ba2d-36a5ef0d083b
// [サブ手順参照 名前=certificateListLimitTest.SetUp]
TEST_F(certificateListLimitTest, udp_peer_over_limit_does_not_stop_other_receiver)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    const potr_global_config global = global_configuration();
    certificate_configuration sender(POTR_TYPE_MULTICAST, 0, "server", "client", ports[0], ports[1]);
    certificate_configuration receiver(POTR_TYPE_MULTICAST, 0, "client", "server", ports[0], ports[1]);
    certificate_configuration over_limit(POTR_TYPE_MULTICAST, 0, "client", "server", ports[2], ports[1]);
    const both_authorities_file authorities("tmp_list_limit_udp.pem", sender.authority);
    sender.definition.ca_file = authorities.path();
    use_limit_certificate(over_limit, "limit_dtls_over");
    service_handle receiving;
    service_handle rejecting;
    service_handle sending;
    potr_context *rejected_context = nullptr;

    // [状態] - 2 つの CA を信頼する送信者を開く。
    // [状態確認] - 送信者の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         nullptr, &sending.value, nullptr));

    // [状態] - 上限を超える一覧を送る受信者を、自局の大きさの確認を通して開く。
    // [状態確認] - open_over_limit() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_over_limit(mock_openssl, global, over_limit.definition, POTR_ROLE_RECEIVER, rejecting));

    // Pre-Assert

    // Act
    // [手順] - 上限を超えたことを示す、鍵の確立の失敗の記録を待つ。
    const bool has_reason = wait_for_trace("certificate: authentication failed: ", "excessive message size");

    // [手順] - 通常の証明書の受信者を開き、データが届くまで送る。
    // [状態確認] - 受信者の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, receive_data, &receiving.value, nullptr));
    const bool is_delivered = send_until_delivered(sending.value, 5U, std::chrono::seconds(10));

    // [手順] - 上限を超える受信者の鍵の状態を参照する。
    // [状態確認] - potr_internal_handle_acquire() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_handle_acquire(rejecting.value, &rejected_context));
    (void)cplat_local_lock_lock(rejected_context->certificate_mutex, cplat_timespan_infinity());
    const int rejected_established = rejected_context->certificate.established;
    cplat_local_lock_unlock(rejected_context->certificate_mutex);
    potr_internal_handle_release(rejected_context);

    // Assert
    EXPECT_TRUE(has_reason);            // [確認_異常系] - 失敗の記録に "excessive message size" が含まれること。
    EXPECT_TRUE(is_delivered);          // [確認_正常系] - 通常の証明書の受信者に 5 件が届くこと。
    EXPECT_EQ(0, rejected_established); // [確認_異常系] - 上限を超える受信者の鍵が確立していないこと。
}
// [サブ手順参照 名前=certificateListLimitTest.TearDown]

// TCP で、上限を超える一覧を送る送信者の鍵の確立が理由を残して失敗し、その後の通常の送信者とは通信できることの確認
// potr-req: id=POTR-SECURITY-FUNC-022; uuid=00fbda43-eec9-4901-ba2d-36a5ef0d083b
// [サブ手順参照 名前=certificateListLimitTest.SetUp]
TEST_F(certificateListLimitTest, tcp_peer_over_limit_does_not_stop_next_sender)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    const potr_global_config global = global_configuration();
    certificate_configuration receiver(POTR_TYPE_TCP, 0, "server", "client", ports[0], ports[1]);
    certificate_configuration sender(POTR_TYPE_TCP, 0, "client", "server", ports[0], 0U);
    certificate_configuration over_limit(POTR_TYPE_TCP, 0, "client", "server", ports[0], 0U);
    receiver.definition.src_port = 0U;
    const both_authorities_file authorities("tmp_list_limit_tcp.pem", receiver.authority);
    receiver.definition.ca_file = authorities.path();
    use_limit_certificate(over_limit, "limit_tls_over");
    service_handle receiving;
    service_handle rejecting;
    service_handle sending;

    // [状態] - 2 つの CA を信頼する受信者を開く。
    // [状態確認] - 受信者の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, receive_data, &receiving.value, nullptr));

    // [状態] - 上限を超える一覧を送る送信者を、自局の大きさの確認を通して開く。
    // [状態確認] - open_over_limit() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_over_limit(mock_openssl, global, over_limit.definition, POTR_ROLE_SENDER, rejecting));

    // Pre-Assert

    // Act
    // [手順] - 上限を超えたことを示す、鍵の確立の失敗の記録を待つ。
    const bool has_reason = wait_for_trace("certificate: authentication failed: ", "excessive message size");

    // [手順] - 上限を超える送信者で送る。
    const int rejected_send_ret = potr_service_send(rejecting.value, POTR_PEER_NA, "cert", 4U, 0, nullptr);

    // [手順] - 上限を超える送信者を閉じる。
    (void)potr_service_close(rejecting.value); // 未接続のため、戻り値は明示的に破棄する。
    rejecting.value = nullptr;

    // [手順] - 通常の証明書の送信者を開き、データが届くまで送る。
    // [状態確認] - 送信者の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         nullptr, &sending.value, nullptr));
    const bool is_delivered = send_until_delivered(sending.value, 5U, std::chrono::seconds(10));

    // Assert
    EXPECT_TRUE(has_reason); // [確認_異常系] - 失敗の記録に "excessive message size" が含まれること。

    // [確認_異常系] - 上限を超える送信者の potr_service_send() の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, rejected_send_ret);
    EXPECT_TRUE(is_delivered); // [確認_正常系] - 通常の証明書の送信者の 5 件が届くこと。
}
// [サブ手順参照 名前=certificateListLimitTest.TearDown]
