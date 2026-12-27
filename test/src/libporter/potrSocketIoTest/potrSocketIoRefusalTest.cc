#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <cplat/net/byteorder.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/infra/potr_udp_send_refusal.h>
#include <porter/porter_result.h>

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{

/** 診断ログの 1 行です。 */
struct LogLine
{
    int64_t level;
    std::string text;
};

bool operator==(const LogLine &left, const LogLine &right);
bool operator==(const LogLine &left, const LogLine &right)
{
    return left.level == right.level && left.text == right.text;
}

void PrintTo(const LogLine &, std::ostream *);
void PrintTo(const LogLine &line, std::ostream *os)
{
    *os << "level: " << line.level << ", text: " << line.text;
}

} // namespace

/** OS へ渡した UDP の送出の結果と時刻を決め、出力された診断ログを残します。 */
class potrSocketIoRefusalTest : public Test
{
  protected:
    static constexpr unsigned long kUnreachable = 101UL; /* 拒まれる理由にする、OS のエラーの番号 */
    static constexpr unsigned long kNoPermission = 1UL;
    static constexpr int kPaths = 2;

    // [サブ手順 名前=potrSocketIoRefusalTest.SetUp]
    void SetUp() override
    {
        // [状態] - UDP のソケットを登録した 2 つの経路を持つ、service_id が 1001 のサービスを用意する。
        ctx_.service.service_id = 1001;
        ctx_.n_path = kPaths;

        for (int i = 0; i < kPaths; i++)
        {
            ctx_.sock[i] = static_cast<cplat_socket>(10 + i);
            ctx_.udp_watch[i] = reinterpret_cast<cplat_socket_watch *>(&watch_tokens_[i]);
            delegate_real_cplat_local_lock_create(&ctx_.udp_send_mutex[i]);
        }

        // [状態] - cplat_monotonic_time_now() から、clock_result_ が CPLAT_OK なら now_ を設定し、clock_result_ を返すように既定動作を設定する。
        ON_CALL(mock_cplat_, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    if (clock_result_ == CPLAT_OK)
                    {
                        *out = now_;
                    }
                    return clock_result_;
                });

        // [状態] - cplat_socket_watch_sendto() から、error_code_ が 0 なら成功を、それ以外なら error_code_ の失敗を返すように既定動作を設定する。
        ON_CALL(mock_cplat_, cplat_socket_watch_sendto(_, _, _, _, _, _))
            .WillByDefault([this](cplat_socket_watch *, const void *, size_t size, const cplat_ipv4_endpoint *,
                                  size_t *sent, cplat_error *detail) { return finish_send(size, sent, detail); });

        // [状態] - cplat_tracer_writef_at() から、レベルと、発生位置を除いた文字列を logs_ に残して CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat_, cplat_tracer_writef_at(_, _, _, _))
            .WillByDefault(
                [this](cplat_tracer *, cplat_trace_level level, const cplat_utc_time *, const char *text)
                {
                    note_log(level, text);
                    return CPLAT_OK;
                });

        // [状態] - potr_internal_trace_socket_failure_at() から、レベルと、文脈にエラーの番号を続けた文字列を logs_ に残すように既定動作を設定する。
        ON_CALL(mock_porter_, potr_internal_trace_socket_failure_at(_, _, _, _, _))
            .WillByDefault([this](const char *, int, cplat_trace_level level, const cplat_error *detail,
                                  const char *context) { note_log(level, context + error_text(*detail)); });
    }
    // [サブ手順終了]

    void TearDown() override
    {
        for (int i = 0; i < kPaths; i++)
        {
            cplat_free(ctx_.udp_send_refusals[i].entries);
            delegate_real_cplat_local_lock_dispose(ctx_.udp_send_mutex[i]);
        }
    }

    /* 送出 1 回の結果を、error_code_ に従って設定する。 */
    int finish_send(size_t size, size_t *sent, cplat_error *detail) const
    {
        if (error_code_ != 0UL)
        {
            detail->domain = CPLAT_ERROR_DOMAIN_SOCKET_ERRNO;
            detail->result = CPLAT_ERR_UNKNOWN;
            detail->code = error_code_;
            return CPLAT_ERR_UNKNOWN;
        }

        *sent = size;

        return CPLAT_OK;
    }

    /* error_code を OS の結果として、ポート port の宛先へ 1 回送る。error_code が 0 の場合は成功させる。 */
    int send(unsigned long error_code, int path_idx = 0, uint32_t port = 5000U)
    {
        const uint8_t payload[4] = {1, 2, 3, 4};
        const cplat_ipv4_endpoint endpoint = endpoint_of(port);

        error_code_ = error_code;

        return potr_internal_udp_sendto(&ctx_, path_idx, payload, sizeof(payload), &endpoint, nullptr);
    }

    static cplat_ipv4_endpoint endpoint_of(uint32_t port)
    {
        cplat_ipv4_endpoint endpoint = {};

        endpoint.address = cplat_hton32(0x7F000001U);
        endpoint.port = cplat_hton16(static_cast<uint16_t>(port));

        return endpoint;
    }

    /* 診断ログの 1 行から、発生位置を除いて logs_ に残す。 */
    void note_log(cplat_trace_level level, const std::string &line)
    {
        const size_t start = line.find("udp_send[");

        if (start != std::string::npos)
        {
            logs_.push_back(LogLine{static_cast<int64_t>(level), line.substr(start)});
        }
    }

    /* 診断ログの文脈に続ける、エラーの番号の文字列を作る。 */
    static std::string error_text(const cplat_error &detail)
    {
        return ": domain=" + std::to_string(static_cast<int>(detail.domain)) + " code=" + std::to_string(detail.code);
    }

    /* 前に取り出した後に出力された診断ログを返す。 */
    std::vector<LogLine> take_logs()
    {
        std::vector<LogLine> logs;

        logs.swap(logs_);

        return logs;
    }

    /* 拒まれたことを知らせる、期待する 1 行を作る。 */
    static LogLine refused_line(const std::string &place, unsigned long code, const std::string &count = "")
    {
        return LogLine{CPLAT_TRACE_LEVEL_WARNING,
                       "udp_send[service_id=1001 " + place + " refused" + count +
                           ": domain=" + std::to_string(static_cast<int>(CPLAT_ERROR_DOMAIN_SOCKET_ERRNO)) +
                           " code=" + std::to_string(code)};
    }

    /* 回復したことを知らせる、期待する 1 行を作る。 */
    static LogLine recovered_line(const std::string &place, int64_t total)
    {
        return LogLine{CPLAT_TRACE_LEVEL_INFO, "udp_send[service_id=1001 " + place + " recovered, " +
                                                   std::to_string(total) + " packet(s) refused in total"};
    }

    static std::string since_last(int64_t count)
    {
        return ", " + std::to_string(count) + " packet(s) refused since the last report";
    }

    NiceMock<Mock_cplat> mock_cplat_;
    NiceMock<Mock_porter> mock_porter_;
    potr_context ctx_ = {};
    cplat_monotonic_time now_ = {1000, 500};
    unsigned long error_code_ = 0UL;
    int clock_result_ = CPLAT_OK;
    int watch_tokens_[kPaths] = {};
    int pad_ = 0; /* 明示的パディング */
    std::vector<LogLine> logs_;
};

// 拒まれ始めた送出で 1 回出力し、同じエラーが続く間は 60 秒ごとに、前の出力から拒まれた件数を添えて出力することの確認
// potr-req: id=POTR-TRANSPORT-FUNC-017; uuid=e48f3795-1beb-4a82-884b-b460b1066d2e
TEST_F(potrSocketIoRefusalTest, same_error_is_reported_every_60_seconds)
{
    // Arrange
    // [サブ手順参照 名前=potrSocketIoRefusalTest.SetUp]
    const std::string place = "path=0]: 127.0.0.1:5000";
    std::vector<int> results;

    // Pre-Assert

    // Act
    results.push_back(send(kUnreachable)); // [手順] - 同じエラーで 3 回拒ませる。
    results.push_back(send(kUnreachable));
    results.push_back(send(kUnreachable));
    const std::vector<LogLine> first_logs = take_logs();
    now_ = cplat_monotonic_time{1060, 499}; // [手順] - 最初の出力から 60 秒の 1 ナノ秒前に、もう 1 回拒ませる。
    results.push_back(send(kUnreachable));
    const std::vector<LogLine> logs_before_interval = take_logs();
    now_ = cplat_monotonic_time{1060, 500}; // [手順] - 最初の出力から 60 秒の時点で、もう 1 回拒ませる。
    results.push_back(send(kUnreachable));
    const std::vector<LogLine> logs_at_interval = take_logs();
    now_ = cplat_monotonic_time{1120, 499}; // [手順] - 次の 60 秒の 1 ナノ秒前と、60 秒の時点で、1 回ずつ拒ませる。
    results.push_back(send(kUnreachable));
    now_ = cplat_monotonic_time{1120, 500};
    results.push_back(send(kUnreachable));
    const std::vector<LogLine> logs_at_next_interval = take_logs();

    // Assert
    // [確認_異常系] - すべての送出が POTR_ERR_IO を返すこと。
    EXPECT_EQ(std::vector<int>(7U, POTR_ERR_IO), results);

    // [確認_正常系] - 拒まれ始めた 1 回だけを、経路、宛先、エラーを添えて、WARNING で出力すること。
    EXPECT_EQ((std::vector<LogLine>{refused_line(place, kUnreachable)}), first_logs);

    // [確認_正常系] - 60 秒に満たない間は出力しないこと。
    EXPECT_EQ(std::vector<LogLine>{}, logs_before_interval);

    // [確認_正常系] - 60 秒の時点で、前の出力から拒まれた 4 件を添えて出力すること。
    EXPECT_EQ((std::vector<LogLine>{refused_line(place, kUnreachable, since_last(4))}), logs_at_interval);

    // [確認_正常系] - 次の 60 秒の時点では、件数を数え直した 2 件を添えて出力すること。
    EXPECT_EQ((std::vector<LogLine>{refused_line(place, kUnreachable, since_last(2))}), logs_at_next_interval);
}

// エラーが変わったときは間隔を待たずに、回復したときは拒まれた合計を添えて出力し、その後に拒まれたら最初から数え直すことの確認
// potr-req: id=POTR-TRANSPORT-FUNC-017; uuid=e48f3795-1beb-4a82-884b-b460b1066d2e
TEST_F(potrSocketIoRefusalTest, changed_error_and_recovery_are_reported)
{
    // Arrange
    // [サブ手順参照 名前=potrSocketIoRefusalTest.SetUp]
    const std::string place = "path=0]: 127.0.0.1:5000";

    // Pre-Assert

    // Act
    (void)send(kUnreachable);
    (void)send(kUnreachable);
    (void)take_logs();         // [手順] - 同じエラーで 2 回拒ませる。
    (void)send(kNoPermission); // [手順] - エラーを変えて 2 回拒ませる。
    (void)send(kNoPermission);
    const std::vector<LogLine> changed_logs = take_logs();
    const int recovered_ret = send(0UL); // [手順] - 続けて 2 回成功させる。
    (void)send(0UL);
    const std::vector<LogLine> recovered_logs = take_logs();
    (void)send(kNoPermission); // [手順] - もう 1 回拒ませてから、成功させる。
    (void)send(0UL);
    const std::vector<LogLine> repeated_logs = take_logs();

    // Assert
    // [確認_正常系] - エラーが変わった 1 回だけを、前の出力から拒まれた 2 件を添えて出力すること。
    EXPECT_EQ((std::vector<LogLine>{refused_line(place, kNoPermission, since_last(2))}), changed_logs);
    EXPECT_EQ(POTR_OK, recovered_ret); // [確認_正常系] - 回復した送出が POTR_OK を返すこと。

    // [確認_正常系] - 回復した 1 回だけを、拒まれた合計の 4 件を添えて、INFO で出力すること。
    EXPECT_EQ((std::vector<LogLine>{recovered_line(place, 4)}), recovered_logs);

    // [確認_正常系] - 再び拒まれたことを、件数のない最初の出力とし、合計を 1 件から数え直すこと。
    EXPECT_EQ((std::vector<LogLine>{refused_line(place, kNoPermission), recovered_line(place, 1)}), repeated_logs);
}

// 拒まれている状態を、経路と宛先の組ごとに分けて扱うことの確認
// potr-req: id=POTR-TRANSPORT-FUNC-017; uuid=e48f3795-1beb-4a82-884b-b460b1066d2e
TEST_F(potrSocketIoRefusalTest, state_is_kept_for_each_path_and_endpoint)
{
    // Arrange
    // [サブ手順参照 名前=potrSocketIoRefusalTest.SetUp]

    // Pre-Assert

    // Act
    (void)send(kUnreachable, 0, 5000U); // [手順] - 2 つの経路と 2 つの宛先の、3 つの組で、2 回ずつ拒ませる。
    (void)send(kUnreachable, 0, 5001U);
    (void)send(kUnreachable, 1, 5000U);
    (void)send(kUnreachable, 0, 5000U);
    (void)send(kUnreachable, 0, 5001U);
    (void)send(kUnreachable, 1, 5000U);
    const std::vector<LogLine> refused_logs = take_logs();
    (void)send(0UL, 0, 5000U); // [手順] - 1 つの組だけを回復させ、ほかの組をもう 1 回拒ませる。
    (void)send(kUnreachable, 0, 5001U);
    (void)send(0UL, 1, 5001U); // [手順] - 拒まれていない組で成功させる。
    const std::vector<LogLine> partial_logs = take_logs();
    (void)send(0UL, 0, 5001U); // [手順] - 残りの組も回復させる。
    (void)send(0UL, 1, 5000U);
    const std::vector<LogLine> last_logs = take_logs();

    // Assert
    // [確認_正常系] - 3 つの組を 1 回ずつ出力すること。
    EXPECT_EQ((std::vector<LogLine>{refused_line("path=0]: 127.0.0.1:5000", kUnreachable),
                                    refused_line("path=0]: 127.0.0.1:5001", kUnreachable),
                                    refused_line("path=1]: 127.0.0.1:5000", kUnreachable)}),
              refused_logs);

    // [確認_正常系] - 回復した組だけを出力すること。
    EXPECT_EQ((std::vector<LogLine>{recovered_line("path=0]: 127.0.0.1:5000", 2)}), partial_logs);

    // [確認_正常系] - 残りの組の合計が、組ごとに拒まれた 3 件と 2 件であること。
    EXPECT_EQ((std::vector<LogLine>{recovered_line("path=0]: 127.0.0.1:5001", 3),
                                    recovered_line("path=1]: 127.0.0.1:5000", 2)}),
              last_logs);
}

// 送信バッファーの空きを待って期限に達した送出を拒まれたものとして出力し、サービスの終了で待機を解除された送出と、
// ソケットのない経路の送出は出力しないことの確認
// potr-req: id=POTR-TRANSPORT-FUNC-017; uuid=e48f3795-1beb-4a82-884b-b460b1066d2e
TEST_F(potrSocketIoRefusalTest, timeout_is_reported_but_cancel_and_closed_path_are_not)
{
    // Arrange
    // [サブ手順参照 名前=potrSocketIoRefusalTest.SetUp]
    int wait_result = CPLAT_ERR_CANCELED;

    // [状態] - cplat_socket_watch_sendto() から CPLAT_ERR_WOULD_BLOCK を返すように既定動作を設定する。
    ON_CALL(mock_cplat_, cplat_socket_watch_sendto(_, _, _, _, _, _)).WillByDefault(Return(CPLAT_ERR_WOULD_BLOCK));

    // [状態] - cplat_socket_watch_wait_writable() から wait_result を返すように既定動作を設定する。
    ON_CALL(mock_cplat_, cplat_socket_watch_wait_writable(_, _, _, _))
        .WillByDefault([&wait_result](cplat_socket_watch *, cplat_socket_wait_cancel *, cplat_timespan, cplat_error *)
                       { return wait_result; });

    // Pre-Assert

    // Act
    const int canceled_ret = send(0UL); // [手順] - 待機を解除された送出を行う。
    const std::vector<LogLine> canceled_logs = take_logs();
    wait_result = CPLAT_ERR_TIMEOUT;
    const int timeout_ret = send(0UL); // [手順] - 待機の期限に達した送出を行う。
    const std::vector<LogLine> timeout_logs = take_logs();
    ctx_.udp_watch[1] = nullptr;
    const int closed_ret = send(0UL, 1); // [手順] - ソケットの登録がない経路 1 で送出する。
    const std::vector<LogLine> closed_logs = take_logs();

    // Assert
    EXPECT_EQ(POTR_ERR_CANCELED, canceled_ret);       // [確認_異常系] - 解除された送出が POTR_ERR_CANCELED を返すこと。
    EXPECT_EQ(std::vector<LogLine>{}, canceled_logs); // [確認_正常系] - 解除された送出を出力しないこと。
    EXPECT_EQ(POTR_ERR_TIMEOUT, timeout_ret); // [確認_異常系] - 期限に達した送出が POTR_ERR_TIMEOUT を返すこと。

    // [確認_正常系] - 送信バッファーに空きができなかったことを、WARNING で出力すること。
    EXPECT_EQ((std::vector<LogLine>{LogLine{CPLAT_TRACE_LEVEL_WARNING,
                                            "udp_send[service_id=1001 path=0]: 127.0.0.1:5000 refused (send buffer "
                                            "stayed full): result=" +
                                                std::to_string(static_cast<int>(POTR_ERR_TIMEOUT))}}),
              timeout_logs);
    EXPECT_EQ(POTR_ERR_IO, closed_ret); // [確認_異常系] - ソケットのない経路の送出が POTR_ERR_IO を返すこと。
    EXPECT_EQ(std::vector<LogLine>{}, closed_logs); // [確認_正常系] - ソケットのない経路の送出を出力しないこと。
}

// 一括の送信でも、データグラムごとの結果を、宛先ごとに数えて出力することの確認
// potr-req: id=POTR-TRANSPORT-FUNC-017; uuid=e48f3795-1beb-4a82-884b-b460b1066d2e
TEST_F(potrSocketIoRefusalTest, batch_is_counted_for_each_datagram)
{
    // Arrange
    // [サブ手順参照 名前=potrSocketIoRefusalTest.SetUp]
    const std::string place = "path=0]: 127.0.0.1:5000";
    const uint8_t payload[4] = {1, 2, 3, 4};
    const cplat_ipv4_endpoint endpoint = endpoint_of(5000U);
    cplat_socket_datagram datagrams[3] = {};

    for (cplat_socket_datagram &datagram : datagrams)
    {
        datagram.buf = payload;
        datagram.size = sizeof(payload);
        datagram.endpoint = &endpoint;
    }

    // [状態] - cplat_socket_watch_sendto_multi() から、error_code_ が 0 ならすべての成功を、それ以外なら error_code_ の失敗を返すように既定動作を設定する。
    ON_CALL(mock_cplat_, cplat_socket_watch_sendto_multi(_, _, _, _, _))
        .WillByDefault([this](cplat_socket_watch *, const cplat_socket_datagram *, size_t count, size_t *sent,
                              cplat_error *detail) { return finish_send(count, sent, detail); });
    int refused_results[3] = {};
    int sent_results[3] = {};

    // Pre-Assert

    // Act
    error_code_ = kUnreachable; // [手順] - 3 個のデータグラムの一括の送信を拒ませてから、エラーを変えて 1 回拒ませる。
    const int refused_ret = potr_internal_udp_sendto_multi(&ctx_, 0, datagrams, 3U, refused_results);
    (void)send(kNoPermission);
    const std::vector<LogLine> refused_logs = take_logs();
    error_code_ = 0UL; // [手順] - 3 個のデータグラムの一括の送信を成功させる。
    const int sent_ret = potr_internal_udp_sendto_multi(&ctx_, 0, datagrams, 3U, sent_results);
    const std::vector<LogLine> recovered_logs = take_logs();

    // Assert
    EXPECT_EQ(POTR_OK, refused_ret); // [確認_正常系] - 拒まれた一括の送信の戻り値が POTR_OK であること。

    // [確認_異常系] - 拒まれたデータグラムの結果が、すべて POTR_ERR_IO であること。
    EXPECT_THAT(refused_results, Each(Eq(POTR_ERR_IO)));

    // [確認_正常系] - 最初の 1 個で出力し、エラーが変わったときに、残りの 2 個を含む 3 件を添えて出力すること。
    EXPECT_EQ(
        (std::vector<LogLine>{refused_line(place, kUnreachable), refused_line(place, kNoPermission, since_last(3))}),
        refused_logs);
    EXPECT_EQ(POTR_OK, sent_ret);                 // [確認_正常系] - 成功した一括の送信の戻り値が POTR_OK であること。
    EXPECT_THAT(sent_results, Each(Eq(POTR_OK))); // [確認_正常系] - データグラムの結果が、すべて POTR_OK であること。

    // [確認_正常系] - 回復を 1 回だけ、合計の 4 件を添えて出力すること。
    EXPECT_EQ((std::vector<LogLine>{recovered_line(place, 4)}), recovered_logs);
}

// 覚えられる宛先の数を超えた場合に、最後の出力が最も古い宛先から、状態を捨てることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-017; uuid=e48f3795-1beb-4a82-884b-b460b1066d2e
TEST_F(potrSocketIoRefusalTest, oldest_state_is_dropped_beyond_limit)
{
    // Arrange
    // [サブ手順参照 名前=potrSocketIoRefusalTest.SetUp]
    // [状態] - 上限と同じ数の宛先で拒ませ、最後の出力の時刻を、3 番目の宛先だけ古くする。
    for (uint32_t i = 0U; i < POTR_UDP_SEND_REFUSAL_MAX; i++)
    {
        now_ = cplat_monotonic_time{(i == 2U) ? 999 : 1000, 500};
        (void)send(kUnreachable, 0, 5000U + i);
    }

    now_ = cplat_monotonic_time{1000, 500};

    // [状態確認] - 上限までは、すべての宛先を 1 回ずつ出力すること。
    ASSERT_EQ(static_cast<size_t>(POTR_UDP_SEND_REFUSAL_MAX), take_logs().size());

    // Pre-Assert

    // Act
    (void)send(kUnreachable, 0, 20000U); // [手順] - 新しい宛先で拒ませ、古い宛先と、新しい宛先で成功させる。
    (void)send(0UL, 0, 5002U);
    (void)send(0UL, 0, 5000U);
    (void)send(0UL, 0, 20000U);
    const std::vector<LogLine> logs = take_logs();

    // Assert
    // [確認_正常系] - 最も古い 5002 だけが状態を失い、回復を出力しないこと。
    EXPECT_EQ((std::vector<LogLine>{refused_line("path=0]: 127.0.0.1:20000", kUnreachable),
                                    recovered_line("path=0]: 127.0.0.1:5000", 1),
                                    recovered_line("path=0]: 127.0.0.1:20000", 1)}),
              logs);
}

// メモリを確保できない間も、送出の結果を変えず、拒まれた送出を 1 回ずつ出力することの確認
// potr-req: id=POTR-TRANSPORT-FUNC-017; uuid=e48f3795-1beb-4a82-884b-b460b1066d2e
TEST_F(potrSocketIoRefusalTest, every_refusal_is_reported_without_memory)
{
    // Arrange
    // [サブ手順参照 名前=potrSocketIoRefusalTest.SetUp]
    const std::string place = "path=0]: 127.0.0.1:5000";

    // [状態] - cplat_realloc() から nullptr を返すように既定動作を設定する。
    ON_CALL(mock_cplat_, cplat_realloc(_, _, _)).WillByDefault(Return(nullptr));

    // Pre-Assert

    // Act
    const int first_ret = send(kUnreachable); // [手順] - 2 回拒ませてから、成功させる。
    const int second_ret = send(kUnreachable);
    const int sent_ret = send(0UL);
    const std::vector<LogLine> logs = take_logs();

    // Assert
    EXPECT_EQ(POTR_ERR_IO, first_ret);  // [確認_異常系] - 1 回目の送出が POTR_ERR_IO を返すこと。
    EXPECT_EQ(POTR_ERR_IO, second_ret); // [確認_異常系] - 2 回目の送出が POTR_ERR_IO を返すこと。
    EXPECT_EQ(POTR_OK, sent_ret);       // [確認_正常系] - 成功した送出が POTR_OK を返すこと。

    // [確認_正常系] - 拒まれた 2 回を、件数を添えずに出力すること。
    EXPECT_EQ((std::vector<LogLine>{refused_line(place, kUnreachable), refused_line(place, kUnreachable)}), logs);
}
