#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <cplat/crt/string.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iostream>
#include <mutex>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{

constexpr uint32_t kMessageCount = 600U;
constexpr size_t kMessageSize = 400U;

std::mutex s_mutex;
std::condition_variable s_changed;
std::vector<uint32_t> s_received; /* 受信側が、切断の通知より前に受け取ったメッセージの番号 */
potr_peer_id s_peer = POTR_PEER_NA;
int64_t s_sender_connected = 0;      /* 送信側が受け取った、接続の通知の数 */
int64_t s_sender_disconnected = 0;   /* 送信側が受け取った、切断の通知の数 */
int64_t s_receiver_connected = 0;    /* 受信側が受け取った、接続の通知の数 */
int64_t s_receiver_disconnected = 0; /* 受信側が受け取った、切断の通知の数 */

void sender_callback(int64_t, potr_peer_id peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_peer = peer_id;
    s_sender_connected += (event == POTR_EVENT_CONNECTED) ? 1 : 0;
    s_sender_disconnected += (event == POTR_EVENT_DISCONNECTED) ? 1 : 0;
    s_changed.notify_all();
}

void receiver_callback(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_receiver_connected += (event == POTR_EVENT_CONNECTED) ? 1 : 0;
    s_receiver_disconnected += (event == POTR_EVENT_DISCONNECTED) ? 1 : 0;
    if (event == POTR_EVENT_DATA && size == kMessageSize && s_receiver_disconnected == 0)
    {
        uint32_t number = 0U;
        std::memcpy(&number, data, sizeof(number));
        s_received.push_back(number);
    }

    s_changed.notify_all();
}

bool wait_for(const std::function<bool()> &condition)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::seconds(10), condition);
}

/** 閉じる側の通信種別です。 */
struct RateCloseParam
{
    const char *name;
    potr_type type;
    int _pad;
};

void PrintTo(const RateCloseParam &, std::ostream *);
void PrintTo(const RateCloseParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type);
}

} // namespace

class porterSendRateLimitCloseTest : public TestWithParam<RateCloseParam>
{
};

// 送り終えるまでに疎通確認の期限より長くかかる場合も、閉じる前に受け付けたメッセージが、切断の前にすべて届くことの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_P(porterSendRateLimitCloseTest, close_delivers_queued_messages_beyond_health_timeout)
{
    // Arrange
    const RateCloseParam &param = GetParam();
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def sender_service = {};
    porter_test_init_service_time_settings(sender_service);
    potr_context *sender = nullptr;
    potr_context *receiver = nullptr;
    std::vector<uint16_t> ports;
    std::vector<uint32_t> expected;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_received.clear();
        s_peer = POTR_PEER_NA;
        s_sender_connected = 0;
        s_sender_disconnected = 0;
        s_receiver_connected = 0;
        s_receiver_disconnected = 0;
    }

    // [状態] - 2 局が使うポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    global.window_size = 64;
    global.max_payload = 512;
    global.max_message_size = 512;
    global.send_queue_depth = 1024;

    // [状態] - PING を 50 [ms] ごとに送り、3 秒の間届かなければ切断と判定するものとする。
    global.udp_health_interval = porter_test_time_setting_ms(50U);
    global.udp_health_timeout = porter_test_time_setting_ms(3000U);

    // [状態] - 閉じる期限を、送り終えるまでの約 6 秒より長い 30 秒とする。
    global.close_timeout = porter_test_time_setting_ms(30000U);
    sender_service.service_id = 7405;
    sender_service.type = POTR_TYPE_UNICAST_BIDIR;
    sender_service.dst_port = ports[1];
    cplat_strcpy(sender_service.dst_addr[0], sizeof(sender_service.dst_addr[0]), "127.0.0.1");
    potr_service_def receiver_service = sender_service;
    cplat_strcpy(receiver_service.src_addr[0], sizeof(receiver_service.src_addr[0]), "127.0.0.1");

    if (param.type == POTR_TYPE_UNICAST_BIDIR_N1)
    {
        sender_service.type = param.type;
        sender_service.max_peers = 2;
    }
    else
    {
        receiver_service.src_port = ports[0];
        sender_service = receiver_service;
    }

    // [状態] - 閉じる側の送信の速さを、毎秒 400 kbit (メッセージで毎秒約 100 件)、集中許容量を 2,000 バイトとする。
    sender_service.send_rate_limit = 400000U;
    sender_service.send_burst_size = 2000U;

    // [状態確認] - 閉じる側の局の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender_service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         sender_callback, &sender, nullptr));

    // [状態確認] - 受信側の局の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver_service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, nullptr));

    // [状態確認] - 両方の局が接続の通知を受け取ること。
    ASSERT_TRUE(wait_for([] { return s_sender_connected > 0 && s_receiver_connected > 0; }));
    const potr_peer_id peer = (param.type == POTR_TYPE_UNICAST_BIDIR_N1) ? s_peer : POTR_PEER_NA;

    for (uint32_t i = 0U; i < kMessageCount; i++)
    {
        std::vector<uint8_t> message(kMessageSize);

        std::memcpy(message.data(), &i, sizeof(i));
        expected.push_back(i);

        // [状態] - 番号を入れた 400 バイトのメッセージを 600 件登録する。送り終えるまでに約 6 秒かかる。
        // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_send(sender, peer, message.data(), message.size(), 0, nullptr));
    }

    // Pre-Assert

    // Act
    const auto closing = std::chrono::steady_clock::now();
    const int actual_ret = potr_service_close(sender); // [手順] - 登録した直後に、送信側の局を閉じる。
    const auto close_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - closing).count();
    const bool closed = wait_for([] { return s_receiver_disconnected > 0; }); // [手順] - 受信側への通知を待つ。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - actual_ret が POTR_OK であること。
    EXPECT_TRUE(closed);            // [確認_正常系] - 受信側が切断の通知を受け取ること。

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        std::cout << "received " << s_received.size() << " of " << kMessageCount << " before disconnect, closed in "
                  << close_ms << " ms" << std::endl;

        // [確認_正常系] - 切断の通知より前に、600 件が、送った順にすべて届くこと。
        EXPECT_EQ(expected, s_received);
        EXPECT_EQ(1, s_receiver_disconnected); // [確認_正常系] - 切断の通知が 1 回だけであること。
    }

    // Cleanup
    (void)potr_service_close(receiver);
}

INSTANTIATE_TEST_SUITE_P(Types, porterSendRateLimitCloseTest,
                         Values(RateCloseParam{"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 0},
                                RateCloseParam{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 0}),
                         [](const TestParamInfo<RateCloseParam> &param_info)
                         { return std::string(param_info.param.name); });

/** TCP を閉じる期限、送信の速さ、期待する結果の組です。 */
struct TcpCloseParam
{
    const char *name;
    uint64_t send_rate_limit; /* 閉じる側の送信の速さ (ビット毎秒) */
    uint32_t close_timeout_ms;
    int expected_ret;
};

void PrintTo(const TcpCloseParam &, std::ostream *);
void PrintTo(const TcpCloseParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", send_rate_limit: " << p.send_rate_limit
        << ", close_timeout_ms: " << p.close_timeout_ms << ", expected_ret: " << p.expected_ret;
}

class porterSendRateLimitTcpCloseTest : public TestWithParam<TcpCloseParam>
{
};

// TCP では、上限で待つ時間も閉じる期限に含め、期限までに送り終えれば全件を届け、過ぎれば残りを破棄して戻ることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_P(porterSendRateLimitTcpCloseTest, waiting_time_is_included_in_close_timeout)
{
    // Arrange
    const TcpCloseParam &param = GetParam();
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    potr_context *sender = nullptr;
    potr_context *receiver = nullptr;
    std::vector<uint16_t> ports;
    std::vector<uint32_t> sent;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_received.clear();
        s_sender_connected = 0;
        s_receiver_connected = 0;
        s_receiver_disconnected = 0;
    }

    // [状態] - 待ち受けに使うポートを allocateTestPorts() で 1 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(1U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    global.window_size = 64;
    global.max_payload = 512;
    global.max_message_size = 512;
    global.send_queue_depth = 1024;

    // [状態] - PING を 50 [ms] ごとに送り、10 秒の間届かなければ切断と判定するものとする。
    global.tcp_health_interval = porter_test_time_setting_ms(50U);
    global.tcp_health_timeout = porter_test_time_setting_ms(10000U);

    // [状態] - 閉じる期限を param.close_timeout_ms とする。
    global.close_timeout = porter_test_time_setting_ms(param.close_timeout_ms);
    service.service_id = 7409;
    service.type = POTR_TYPE_TCP_BIDIR;
    service.dst_port = ports[0];
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    // [状態確認] - 待ち受ける局の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, nullptr));

    // [状態] - 閉じる側の送信の速さを param.send_rate_limit、集中許容量を 2,000 バイトとする。
    service.send_rate_limit = param.send_rate_limit;
    service.send_burst_size = 2000U;

    // [状態確認] - 閉じる局の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         sender_callback, &sender, nullptr));

    // [状態確認] - 両方の局が接続の通知を受け取ること。
    ASSERT_TRUE(wait_for([] { return s_sender_connected > 0 && s_receiver_connected > 0; }));

    for (uint32_t i = 0U; i < kMessageCount; i++)
    {
        std::vector<uint8_t> message(kMessageSize);

        std::memcpy(message.data(), &i, sizeof(i));
        sent.push_back(i);

        // [状態] - 番号を入れた 400 バイトのメッセージを 600 件登録する。送り終えるまでに、毎秒 1.6 Mbit では約 1.5 秒、毎秒 80 kbit では約 30 秒かかる。
        // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_send(sender, POTR_PEER_NA, message.data(), message.size(), 0, nullptr));
    }

    // Pre-Assert

    // Act
    const auto closing = std::chrono::steady_clock::now();
    const int actual_ret = potr_service_close(sender); // [手順] - 登録した直後に、送信側の局を閉じる。
    const auto close_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - closing).count();
    const bool closed = wait_for([] { return s_receiver_disconnected > 0; }); // [手順] - 受信側への通知を待つ。

    // Assert
    EXPECT_EQ(param.expected_ret, actual_ret); // [確認_正常系] - actual_ret が param.expected_ret と一致すること。
    EXPECT_TRUE(closed);                       // [確認_正常系] - 受信側が切断の通知を受け取ること。

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        std::cout << "received " << s_received.size() << " of " << kMessageCount << ", closed in " << close_ms << " ms"
                  << std::endl;

        if (param.expected_ret == POTR_OK)
        {
            EXPECT_EQ(sent, s_received); // [確認_正常系] - 期限までに送り終える場合は、全件が順に届くこと。
        }
        else
        {
            // [確認_異常系] - 期限を過ぎる場合は、期限より前には戻らないこと。
            EXPECT_LE(static_cast<int64_t>(param.close_timeout_ms), close_ms);

            // [確認_異常系] - 期限を過ぎる場合は、送り終える時間 (約 30 秒) を待たずに戻ること。
            EXPECT_GT(10000, close_ms);
            sent.resize((std::min)(sent.size(), s_received.size()));
            EXPECT_EQ(sent, s_received);                 // [確認_異常系] - 期限までに送った分だけが、順に届くこと。
            EXPECT_GT(kMessageCount, s_received.size()); // [確認_異常系] - 残りを破棄すること。
        }
    }

    // Cleanup
    (void)potr_service_close(receiver);
}

INSTANTIATE_TEST_SUITE_P(Deadlines, porterSendRateLimitTcpCloseTest,
                         Values(TcpCloseParam{"sent_before_deadline", 1600000U, 30000U, POTR_OK},
                                TcpCloseParam{"deadline_exceeded", 80000U, 500U, POTR_ERR_TIMEOUT}),
                         [](const TestParamInfo<TcpCloseParam> &param_info)
                         { return std::string(param_info.param.name); });
