#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/potr_peer_table.h>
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

constexpr size_t kMessageSize = 400U;

/* 16 個の断片に分かれる大きさ。受け付けた後は、相手が止まっても、残りの断片が送信キューに入り続ける。 */
constexpr size_t kLargeMessageSize = 8000U;

std::mutex s_mutex;
std::condition_variable s_changed;
std::vector<potr_peer_id> s_connected;    /* サーバーが受け取った、接続の通知のピア */
std::vector<potr_peer_id> s_disconnected; /* サーバーが受け取った、切断の通知のピア */
size_t s_healthy_received = 0U;           /* 止まらないクライアントに届いたメッセージの数 */
bool s_blocked = true;                    /* 止まるクライアントのコールバックを待たせるか */

void server_callback(int64_t, potr_peer_id peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_CONNECTED)
    {
        s_connected.push_back(peer_id);
    }
    else if (event == POTR_EVENT_DISCONNECTED)
    {
        s_disconnected.push_back(peer_id);
    }

    s_changed.notify_all();
}

void slow_callback(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_DATA)
    {
        (void)s_changed.wait_for(lock, std::chrono::seconds(20), [] { return !s_blocked; });
    }
}

void healthy_callback(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_healthy_received += (event == POTR_EVENT_DATA) ? 1U : 0U;
    s_changed.notify_all();
}

bool wait_for(const std::function<bool()> &condition)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::seconds(10), condition);
}

/* 送信スレッドが保留している、peer_id 宛のエントリの数を返す。 */
int deferred_entries(potr_context *handle, potr_peer_id peer_id)
{
    potr_context *ctx = nullptr;
    int count = 0;

    if (potr_internal_handle_acquire(handle, &ctx) == POTR_OK)
    {
        (void)cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
        const potr_internal_peer_context *peer = potr_internal_peer_find_by_id(ctx, peer_id);
        count = (peer != nullptr) ? peer->flow_deferred_entries : 0;
        cplat_local_lock_unlock(ctx->peers_mutex);
        potr_internal_handle_release(ctx);
    }

    return count;
}

/** 送信キューが満杯になる原因と、期待する結果の組です。 */
struct SlowPeerRateParam
{
    const char *name;
    uint32_t slow_messages;    /* 止まるクライアントへ送る、8,000 バイトのメッセージの数 */
    uint32_t healthy_messages; /* 止まらないクライアントへ送るメッセージの数 */
    size_t expected_disconnected;
};

void PrintTo(const SlowPeerRateParam &, std::ostream *);
void PrintTo(const SlowPeerRateParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", slow_messages: " << p.slow_messages << ", healthy_messages: " << p.healthy_messages
        << ", expected_disconnected: " << p.expected_disconnected;
}

} // namespace

class porterSendRateLimitSlowPeerTest : public TestWithParam<SlowPeerRateParam>
{
};

// 送信の速さの制限で送信キューが満杯になっても、止まっているピアを切断せず、そのピアの保留だけで満杯の場合は切断することの確認
// potr-req: id=POTR-DELIVERY-FUNC-029; uuid=1a04327b-6e31-4d63-92d7-1c2b1c73edca
TEST_P(porterSendRateLimitSlowPeerTest, slow_peer_is_disconnected_only_when_it_fills_queue)
{
    // Arrange
    const SlowPeerRateParam &param = GetParam();
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def server_service = {};
    porter_test_init_service_time_settings(server_service);
    potr_context *server = nullptr;
    potr_context *slow = nullptr;
    potr_context *healthy = nullptr;
    std::vector<uint16_t> ports;
    const std::vector<uint8_t> message(kMessageSize, 0x5AU);
    const std::vector<uint8_t> large_message(kLargeMessageSize, 0xA5U);

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_connected.clear();
        s_disconnected.clear();
        s_healthy_received = 0U;
        s_blocked = true;
    }

    // [状態] - サーバーが使うポートを allocateTestPorts() で 1 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(1U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    global.window_size = 64;
    global.max_payload = 512;
    global.max_message_size = (uint32_t)kLargeMessageSize;
    global.send_queue_depth = 64; // [状態] - 送信キューを 64 件分とする。

    // [状態] - 通知キューの容量を 40,000 バイトとする。止まるクライアントは、約 64 個のパケットを受けた時点で送出を止めさせる。
    global.flow_control_capacity = 40000;

    // [状態] - 1 台までは、ほかのピアを 200 ミリ秒妨げた時点で切断するものとする。
    global.flow_control_grace = porter_test_time_setting_ms(200U);
    global.flow_control_excluded_receiver_count = 1U;
    global.flow_control_excluded_receiver_percent = 100U;
    global.udp_health_interval = porter_test_time_setting_ms(100U);
    global.udp_health_timeout = porter_test_time_setting_ms(10000U);
    server_service.service_id = 7404;
    server_service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    server_service.dst_port = ports[0];
    server_service.max_peers = 4;

    // [状態] - サーバーの送信の速さを毎秒 4 Mbit (メッセージで毎秒約 1,000 件)、集中許容量を 2,000 バイトとする。
    server_service.send_rate_limit = 4000000U;
    server_service.send_burst_size = 2000U;
    cplat_strcpy(server_service.dst_addr[0], sizeof(server_service.dst_addr[0]), "127.0.0.1");
    potr_service_def client_service = {};
    porter_test_init_service_time_settings(client_service);
    client_service.service_id = server_service.service_id;
    client_service.type = POTR_TYPE_UNICAST_BIDIR;
    client_service.dst_port = ports[0];
    cplat_strcpy(client_service.src_addr[0], sizeof(client_service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(client_service.dst_addr[0], sizeof(client_service.dst_addr[0]), "127.0.0.1");

    // [状態] - サーバー、最初のメッセージでコールバックが止まるクライアント、止まらないクライアントの順に開く。
    // [状態確認] - サーバーの potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &server_service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         server_callback, &server, nullptr));

    // [状態確認] - 止まるクライアントの potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &client_service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         slow_callback, &slow, nullptr));

    // [状態確認] - サーバーが、止まるクライアントの接続の通知を受け取ること。
    ASSERT_TRUE(wait_for([] { return s_connected.size() == 1U; }));

    // [状態確認] - 止まらないクライアントの potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &client_service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         healthy_callback, &healthy, nullptr));

    // [状態確認] - サーバーが、止まらないクライアントの接続の通知を受け取ること。
    ASSERT_TRUE(wait_for([] { return s_connected.size() == 2U; }));

    // Pre-Assert

    // Act
    const potr_peer_id slow_id = s_connected[0];
    const potr_peer_id healthy_id = s_connected[1];
    std::vector<std::thread> slow_senders;

    for (uint32_t i = 0U; i < param.slow_messages; i++)
    {
        // [手順] - 止まるクライアントへ、8,000 バイトのメッセージを param.slow_messages 件、別々のスレッドから、待ち合わせを指定して送る。
        slow_senders.emplace_back(
            [&]()
            {
                (void)potr_service_send(server, slow_id, large_message.data(), large_message.size(), POTR_SEND_BLOCKING,
                                        nullptr);
            });
    }

    bool was_deferred = false;
    for (int i = 0; i < 1000 && !was_deferred; i++)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const int deferred = deferred_entries(server, slow_id);
        std::lock_guard<std::mutex> lock(s_mutex);

        // 保留で送信キューが満ちると、切断して保留を捨てる。確かめる前に切断していた場合も、保留されたものとする。
        was_deferred = deferred > 0 || !s_disconnected.empty();
    } // [手順] - 止まるクライアント宛の断片が、送信スレッドに 1 個以上保留されるまで、最長 10 秒待つ。

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    size_t failed = 0U;

    for (uint32_t i = 0U; i < param.healthy_messages; i++)
    {
        int result = POTR_ERR_FULL;

        // [手順] - 止まらないクライアントへ、400 バイトのメッセージを param.healthy_messages 件、満杯の間は 1 ミリ秒の間隔で送り直す。
        while (result == POTR_ERR_FULL && std::chrono::steady_clock::now() < deadline)
        {
            result = potr_service_send(server, healthy_id, message.data(), message.size(), 0, nullptr);
            if (result == POTR_ERR_FULL)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }

        failed += (result == POTR_OK) ? 0U : 1U;
    }

    const bool delivered = wait_for([&param] { return s_healthy_received == param.healthy_messages; });
    std::vector<potr_peer_id> expected;
    std::vector<potr_peer_id> disconnected;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        disconnected = s_disconnected;
        expected.assign(param.expected_disconnected, slow_id);
    }

    // Assert
    EXPECT_TRUE(was_deferred); // [確認_正常系] - 止まらないクライアントへ送る前に、保留が 1 個以上になっていたこと。
    EXPECT_EQ(0U, failed);     // [確認_正常系] - 止まらないクライアントへの送信が、すべて成功すること。
    EXPECT_TRUE(delivered);    // [確認_正常系] - 止まらないクライアントに、すべてのメッセージが届くこと。

    // [確認_正常系] - 止まっているクライアントの切断の通知の数が、param.expected_disconnected であること。
    EXPECT_EQ(expected, disconnected);

    // Cleanup
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_blocked = false;
    }

    s_changed.notify_all();

    for (std::thread &sender : slow_senders)
    {
        sender.join();
    }

    (void)potr_service_close(healthy);
    (void)potr_service_close(slow);
    (void)potr_service_close(server);
}

INSTANTIATE_TEST_SUITE_P(Causes, porterSendRateLimitSlowPeerTest,
                         Values(SlowPeerRateParam{"rate_limit_fills_queue", 5U, 1500U, 0U},
                                SlowPeerRateParam{"slow_peer_fills_queue", 12U, 100U, 1U}),
                         [](const TestParamInfo<SlowPeerRateParam> &param_info)
                         { return std::string(param_info.param.name); });
