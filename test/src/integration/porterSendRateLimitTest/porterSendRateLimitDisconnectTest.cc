#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <cplat/crt/string.h>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

namespace
{

std::mutex s_mutex;
std::condition_variable s_changed;
potr_peer_id s_peer = POTR_PEER_NA;
int64_t s_sender_connected = 0;   /* 送信側が受け取った、接続の通知の数 */
int64_t s_receiver_connected = 0; /* 受信側が受け取った、接続の通知の数 */

void sender_callback(int64_t, potr_peer_id peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_peer = peer_id;
    s_sender_connected += (event == POTR_EVENT_CONNECTED) ? 1 : 0;
    s_changed.notify_all();
}

void receiver_callback(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_receiver_connected += (event == POTR_EVENT_CONNECTED) ? 1 : 0;
    s_changed.notify_all();
}

bool wait_for(const std::function<bool()> &condition)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::seconds(10), condition);
}

struct DisconnectParam
{
    const char *name;
    potr_type type;
    int _pad;
};

void PrintTo(const DisconnectParam &, std::ostream *);
void PrintTo(const DisconnectParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type);
}

} // namespace

class porterSendRateLimitDisconnectTest : public TestWithParam<DisconnectParam>
{
};

// 上限のために長く待っている間に相手が切断すると、残量がたまるのを待たずに送信を失敗とすることの確認
// potr-req: id=POTR-DELIVERY-FUNC-010; uuid=9c2e3912-5eb9-4657-989f-b3d5717f0f7d
TEST_P(porterSendRateLimitDisconnectTest, peer_disconnect_ends_wait)
{
    // Arrange
    const DisconnectParam &param = GetParam();
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def sender_service = {};
    porter_test_init_service_time_settings(sender_service);
    potr_context *sender = nullptr;
    potr_context *receiver = nullptr;
    std::vector<uint16_t> ports;
    const std::vector<uint8_t> message(400U, 0x5AU);

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_peer = POTR_PEER_NA;
        s_sender_connected = 0;
        s_receiver_connected = 0;
    }

    // [状態] - 2 局が使うポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    global.max_payload = 512;
    global.max_message_size = 512;
    global.window_size = 64;
    global.send_queue_depth = 64;
    global.udp_health_interval = porter_test_time_setting_ms(100U);
    global.udp_health_timeout = porter_test_time_setting_ms(10000U);
    global.tcp_health_interval = porter_test_time_setting_ms(100U);
    global.tcp_health_timeout = porter_test_time_setting_ms(10000U);
    global.close_timeout = porter_test_time_setting_ms(10000U);
    sender_service.service_id = 7407;
    sender_service.type = param.type;
    sender_service.dst_port = ports[1];
    cplat_strcpy(sender_service.dst_addr[0], sizeof(sender_service.dst_addr[0]), "127.0.0.1");
    potr_service_def receiver_service = sender_service;
    receiver_service.type = (param.type == POTR_TYPE_TCP_BIDIR) ? POTR_TYPE_TCP_BIDIR : POTR_TYPE_UNICAST_BIDIR;

    if (param.type == POTR_TYPE_UNICAST_BIDIR_N1)
    {
        cplat_strcpy(receiver_service.src_addr[0], sizeof(receiver_service.src_addr[0]), "127.0.0.1");
        sender_service.max_peers = 2;
    }

    if (param.type == POTR_TYPE_UNICAST_BIDIR)
    {
        cplat_strcpy(sender_service.src_addr[0], sizeof(sender_service.src_addr[0]), "127.0.0.1");
        sender_service.src_port = ports[0];
        receiver_service = sender_service;
    }

    // [状態] - 送信側の局に、毎秒 80 ビット、集中許容量 1,000 バイトの上限を設定する。400 バイトのメッセージ 1 件の分がたまるまでに、50 秒かかる。
    sender_service.send_rate_limit = 80U;
    sender_service.send_burst_size = 1000U;

    // [状態確認] - 送信側の局の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender_service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         sender_callback, &sender, nullptr));

    // [状態確認] - 受信側の局の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver_service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, nullptr));

    // [状態確認] - 両方の局が接続の通知を受け取ること。
    ASSERT_TRUE(wait_for([] { return s_sender_connected > 0 && s_receiver_connected > 0; }));
    const potr_peer_id peer = (param.type == POTR_TYPE_UNICAST_BIDIR_N1) ? s_peer : POTR_PEER_NA;

    // Pre-Assert

    // Act
    int waited_ret = POTR_OK;
    int attempts = 0; /* 呼び出しを始めた送信の数。s_mutex で守る。 */
    std::chrono::steady_clock::time_point finished;
    std::thread blocked(
        [&]()
        {
            for (int i = 0; i < 4 && waited_ret == POTR_OK; i++)
            {
                {
                    std::lock_guard<std::mutex> lock(s_mutex);
                    attempts++;
                    s_changed.notify_all();
                }

                waited_ret =
                    potr_service_send(sender, peer, message.data(), message.size(), POTR_SEND_BLOCKING, nullptr);
            }
            finished = std::chrono::steady_clock::now();
        }); // [手順] - 別のスレッドから、送り終えるまで待つ指定で、上限を超えるまで続けて送る。
    const bool started = wait_for([&] { return attempts > 0; }); // [手順] - 送信を始めるまで待つ。

    // [手順] - 続く送信が上限で待つまで、2 秒待つ。上限で待っていることは、外から読めないため、状態では待てない。
    std::this_thread::sleep_for(std::chrono::seconds(2));
    const auto closing = std::chrono::steady_clock::now();
    const int close_ret = potr_service_close(receiver); // [手順] - 受信側の局を閉じる。
    blocked.join();                                     // [手順] - 待っている送信が戻るまで待つ。

    // Assert
    EXPECT_TRUE(started);          // [確認_正常系] - started が true であること。
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系] - close_ret が POTR_OK であること。

    // [確認_異常系] - waited_ret が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, waited_ret);

    // [確認_異常系] - 待っている送信が、受信側を閉じてから 10 秒以内に戻ること。
    EXPECT_GT(10, std::chrono::duration_cast<std::chrono::seconds>(finished - closing).count());

    // Cleanup
    (void)potr_service_close(sender);
}

INSTANTIATE_TEST_SUITE_P(Types, porterSendRateLimitDisconnectTest,
                         Values(DisconnectParam{"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 0},
                                DisconnectParam{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 0},
                                DisconnectParam{"tcp_bidir", POTR_TYPE_TCP_BIDIR, 0}),
                         [](const TestParamInfo<DisconnectParam> &param_info)
                         { return std::string(param_info.param.name); });
