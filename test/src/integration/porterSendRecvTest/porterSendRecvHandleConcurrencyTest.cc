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
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

using namespace testing;

namespace
{
using bytes = std::vector<uint8_t>;

std::mutex s_mutex;
std::condition_variable s_cv;

/* 受信側の記録 */
std::vector<bytes> s_received;
std::set<potr_peer_id> s_connected_peers;
bool s_client_connected = false;
int s_client_connected_count = 0;

/* コールバック内からの API 呼び出しの記録 */
potr_context *s_server = nullptr;
bool s_reentry_done = false;
int s_reentry_send = POTR_OK;
int s_reentry_disconnect = POTR_OK;
int s_reentry_close = POTR_OK;

constexpr int send_threads = 4;
constexpr int messages_per_thread = 10;
constexpr size_t message_size = 5000U; /* max_payload (1400) を超え、分割して送信される大きさ */

bool wait_for(const std::function<bool()> &condition, int seconds = 10)
{
    std::unique_lock<std::mutex> lock(s_mutex);
    return s_cv.wait_for(lock, std::chrono::seconds(seconds), condition);
}

/* スレッド番号とメッセージ番号から、内容を検証できるメッセージを作る。
 * 先頭 2 バイトにスレッド番号とメッセージ番号を入れ、以降は両者から決まる値で埋める。 */
bytes make_message(int thread_no, int index)
{
    bytes msg(message_size);
    msg[0] = static_cast<uint8_t>(thread_no);
    msg[1] = static_cast<uint8_t>(index);

    for (size_t i = 2; i < msg.size(); ++i)
    {
        msg[i] = static_cast<uint8_t>((thread_no * 31 + index * 7 + static_cast<int>(i / 16)) & 0xFF);
    }

    return msg;
}

void record_callback(int64_t, potr_peer_id peer_id, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_DATA)
    {
        const auto *ptr = static_cast<const uint8_t *>(data);
        s_received.emplace_back(ptr, ptr + size);
    }
    else if (event == POTR_EVENT_CONNECTED)
    {
        s_connected_peers.insert(peer_id);
    }
    else if (event == POTR_EVENT_DISCONNECTED)
    {
        s_connected_peers.erase(peer_id);
    }

    s_cv.notify_all();
}

void client_callback(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_CONNECTED)
    {
        s_client_connected = true;
        ++s_client_connected_count;
    }
    else if (event == POTR_EVENT_DISCONNECTED)
    {
        s_client_connected = false;
        --s_client_connected_count;
    }

    s_cv.notify_all();
}

// 全ピア宛の送信番号ごとに、受信したクライアントを区別して数える。
std::map<size_t, std::set<size_t>> s_recipients;
bool s_invalid_delivery = false;

template <size_t Index>
void numbered_client_callback(int64_t service_id, potr_peer_id peer, potr_event event, const void *data, size_t size)
{
    if (event != POTR_EVENT_DATA)
    {
        client_callback(service_id, peer, event, data, size);
        return;
    }

    std::lock_guard<std::mutex> lock(s_mutex);

    if (size != 3000U)
    {
        s_invalid_delivery = true;
        return;
    }

    size_t number = 0U;
    std::memcpy(&number, data, sizeof(number));

    if (!s_recipients[number].insert(Index).second)
    {
        s_invalid_delivery = true;
    }

    s_cv.notify_all();
}

bool s_gate_entered = false;
bool s_gate_release = false;
int s_gate_send = POTR_OK;
void gated_callback(int64_t service_id, potr_peer_id peer_id, potr_event event, const void *data, size_t size)
{
    if (event != POTR_EVENT_DATA)
    {
        record_callback(service_id, peer_id, event, data, size);
        return;
    }

    {
        std::unique_lock<std::mutex> lock(s_mutex);
        s_gate_entered = true;
        s_cv.notify_all();
        s_cv.wait(lock, [] { return s_gate_release; });
    }

    uint8_t reply = 7;
    s_gate_send = potr_service_send(s_server, peer_id, &reply, sizeof(reply), POTR_SEND_BLOCKING, nullptr);
}

// [サブ手順 名前=porterSendRecvHandleConcurrencyTest.reentry_callback]
void reentry_callback(int64_t, potr_peer_id peer_id, potr_event event, const void *data, size_t size)
{
    if (event == POTR_EVENT_DATA && s_server != nullptr)
    {
        uint8_t reply = 'r';
        int send_ret = potr_service_send(s_server, peer_id, &reply, sizeof(reply), POTR_SEND_BLOCKING, nullptr);

        // [手順] - DATA のコールバック内から、同一サービスへ potr_service_send() を呼び出す。
        int disconnect_ret = potr_peer_disconnect(s_server, peer_id);

        // [手順] - DATA のコールバック内から、同一サービスへ potr_peer_disconnect() を呼び出す。
        int close_ret = potr_service_close(s_server);

        // [手順] - DATA のコールバック内から、同一サービスへ potr_service_close() を呼び出す。
        std::lock_guard<std::mutex> lock(s_mutex);
        s_reentry_send = send_ret;
        s_reentry_disconnect = disconnect_ret;
        s_reentry_close = close_ret;
        s_reentry_done = true;
        s_cv.notify_all();
        return;
    }

    record_callback(0, peer_id, event, data, size);
}
// [サブ手順終了]

potr_global_config make_global()
{
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    global.window_size = 16;
    global.max_payload = 1400;
    global.max_message_size = 65535;
    global.send_queue_depth = 64;
    global.udp_health_interval = porter_test_time_setting_ms(100U);
    global.udp_health_timeout = porter_test_time_setting_ms(10000U);
    global.tcp_health_interval = porter_test_time_setting_ms(100U);
    global.tcp_health_timeout = porter_test_time_setting_ms(10000U);
    global.close_timeout = porter_test_time_setting_ms(30000U);

    return global;
}

potr_service_def make_tcp_service(uint16_t port)
{
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    service.service_id = 8100;
    service.type = POTR_TYPE_TCP_BIDIR;
    service.dst_port = port;
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    return service;
}

potr_service_def make_n1_server(uint16_t port)
{
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    service.service_id = 8200;
    service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    service.dst_port = port;
    service.max_peers = 8;
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    return service;
}

potr_service_def make_n1_client(uint16_t port)
{
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    service.service_id = 8200;
    service.type = POTR_TYPE_UNICAST_BIDIR;
    service.dst_port = port;
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    return service;
}
} // namespace

class porterSendRecvHandleConcurrencyTest : public Test
{
  protected:
    potr_context *server = nullptr;
    std::vector<potr_context *> clients;

    // 払い出したポート (要素は 1 個)。uint16_t のメンバーは構造体の詰め物の警告になるため、配列で持つ。
    std::vector<uint16_t> test_ports;

    // [サブ手順 名前=porterSendRecvHandleConcurrencyTest.SetUp]
    void SetUp() override
    {
        // [状態] - 待ち受けに使うポートを allocateTestPorts() で 1 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(1U, test_ports));

        // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());
        std::lock_guard<std::mutex> lock(s_mutex);
        s_received.clear();
        s_connected_peers.clear();
        s_client_connected = false;
        s_client_connected_count = 0;
        s_server = nullptr;
        s_reentry_done = false;
        s_reentry_send = POTR_OK;
        s_reentry_disconnect = POTR_OK;
        s_reentry_close = POTR_OK;
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterSendRecvHandleConcurrencyTest.TearDown]
    void TearDown() override
    {
        for (potr_context *client : clients)
        {
            (void)potr_service_close(client);
        }

        clients.clear();

        if (server != nullptr)
        {
            (void)potr_service_close(server);
            server = nullptr;
        }

        s_server = nullptr;
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterSendRecvHandleConcurrencyTest.open_tcp_pair]
    void open_tcp_pair(uint16_t port)
    {
        potr_global_config global = make_global();
        potr_service_def service = make_tcp_service(port);
        potr_context *client = nullptr;

        // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                             record_callback, &server, nullptr));

        // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                             client_callback, &client, nullptr));
        clients.push_back(client);

        // [状態確認] - 送信側が CONNECTED になるまで待つ wait_for() の戻り値が true であること。
        ASSERT_TRUE(wait_for([] { return s_client_connected; }));
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterSendRecvHandleConcurrencyTest.open_n1]
    void open_n1(uint16_t port, int n_clients, potr_recv_fn server_callback, const potr_recv_fn *callbacks = nullptr)
    {
        potr_global_config global = make_global();
        potr_service_def server_def = make_n1_server(port);
        potr_service_def client_def = make_n1_client(port);

        // [状態確認] - N:1 サーバーの potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&global, &server_def, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                             server_callback, &server, nullptr));
        s_server = server;

        for (int i = 0; i < n_clients; ++i)
        {
            potr_context *client = nullptr;

            // [状態確認] - クライアントの potr_service_open() の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK,
                      potr_service_open(&global, &client_def, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                        callbacks != nullptr ? callbacks[i] : client_callback, &client, nullptr));
            clients.push_back(client);
        }

        // [状態確認] - サーバーで全クライアントが CONNECTED になるまで待つ wait_for() の戻り値が true であること。
        ASSERT_TRUE(wait_for([n_clients] { return (int)s_connected_peers.size() == n_clients; }));

        // [状態確認] - クライアント側の CONNECTED 数が n_clients に達するまで待つ wait_for() の戻り値が true であること。
        ASSERT_TRUE(wait_for([n_clients] { return s_client_connected_count == n_clients; }));
    }
    // [サブ手順終了]
};

// 同一ハンドルの複数スレッドから、分割と圧縮を伴うメッセージを同時に送っても、内容が壊れずに届くことの確認
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.SetUp]
TEST_F(porterSendRecvHandleConcurrencyTest, concurrent_fragmented_compressed_sends_arrive_intact)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.open_tcp_pair]
    // [状態確認] - open_tcp_pair() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(open_tcp_pair(test_ports[0]));
    potr_context *client = clients[0];
    std::atomic<int> failures(0);

    // Pre-Assert

    // Act
    std::vector<std::thread> threads;

    for (int t = 0; t < send_threads; ++t)
    {
        threads.emplace_back(
            [client, &failures](int thread_index)
            {
                for (int i = 0; i < messages_per_thread; ++i)
                {
                    bytes msg = make_message(thread_index, i);
                    unsigned int flags = POTR_SEND_BLOCKING;
                    if ((i % 2) == 1)
                    {
                        flags |= POTR_SEND_COMPRESS;
                    }
                    if (potr_service_send(client, POTR_PEER_NA, msg.data(), msg.size(), static_cast<int>(flags),
                                          nullptr) != POTR_OK)
                    {
                        failures.fetch_add(1);
                    }
                }
            },
            t); // [手順] - 4 スレッドから同一ハンドルへ、分割されるメッセージを交互に圧縮して 10 件ずつ送信する。
    }

    // [手順] - 全メッセージの到着を待つ。
    for (std::thread &th : threads)
    {
        th.join();
    }

    bool all_arrived = wait_for([] { return s_received.size() == (size_t)(send_threads * messages_per_thread); });

    // Assert
    EXPECT_EQ(0, failures.load()); // [確認_正常系] - すべての potr_service_send() が POTR_OK を返すこと。
    EXPECT_TRUE(all_arrived);      // [確認_正常系] - 送信した 40 件がすべて届くこと。
    std::lock_guard<std::mutex> lock(s_mutex);
    int next_index[send_threads] = {};
    int corrupted = 0;
    int out_of_order = 0;

    for (const bytes &msg : s_received)
    {
        if (msg.size() != message_size || msg[0] >= send_threads)
        {
            ++corrupted;
            continue;
        }

        int t = msg[0];
        int i = msg[1];
        if (msg != make_message(t, i))
        {
            ++corrupted;
        }

        if (i != next_index[t])
        {
            ++out_of_order;
        }

        next_index[t] = i + 1;
    }

    EXPECT_EQ(0, corrupted);    // [確認_正常系] - 届いたメッセージに、他のメッセージと混ざったものがないこと。
    EXPECT_EQ(0, out_of_order); // [確認_正常系] - 各スレッドの送信順序が保たれていること。
}
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.TearDown]

// 非ブロッキング送信を流し続ける間も、別スレッドのブロッキング送信が復帰することの確認
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.SetUp]
TEST_F(porterSendRecvHandleConcurrencyTest, blocking_send_returns_while_others_keep_sending)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.open_tcp_pair]
    // [状態確認] - open_tcp_pair() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(open_tcp_pair(test_ports[0]));
    potr_context *client = clients[0];
    std::atomic<bool> stop(false);
    std::vector<std::thread> flooders;

    for (int t = 0; t < 3; ++t)
    {
        flooders.emplace_back(
            [client, &stop]()
            {
                uint8_t payload[64] = {};
                while (!stop.load())
                {
                    (void)potr_service_send(client, POTR_PEER_NA, payload, sizeof(payload), 0, nullptr);
                }
            }); // [状態] - 3 スレッドから非ブロッキング送信を流し続ける。
    }

    // Pre-Assert

    // Act
    auto blocking = std::async(std::launch::async,
                               [client]()
                               {
                                   uint8_t payload[32] = {};
                                   int result = POTR_OK;
                                   for (int i = 0; i < 20 && result == POTR_OK; ++i)
                                   {
                                       result = potr_service_send(client, POTR_PEER_NA, payload, sizeof(payload),
                                                                  POTR_SEND_BLOCKING, nullptr);
                                   }
                                   return result;
                               }); // [手順] - 別スレッドでブロッキング送信を 20 回行う。
    std::future_status status = blocking.wait_for(std::chrono::seconds(10));

    // [手順] - ブロッキング送信の完了を最大 10 秒待つ。
    stop.store(true);

    for (std::thread &th : flooders)
    {
        th.join();
    }

    int blocking_ret = blocking.get();

    // Assert
    // [確認_正常系] - 非ブロッキング送信が続いている間に、ブロッキング送信が 10 秒以内に復帰すること。
    EXPECT_EQ(std::future_status::ready, status);
    EXPECT_EQ(POTR_OK, blocking_ret); // [確認_正常系] - ブロッキング送信の戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.TearDown]

// N:1 で全ピア宛の送信を続ける間にピアの切断を繰り返しても、異常終了しないことの確認
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.SetUp]
TEST_F(porterSendRecvHandleConcurrencyTest, n1_disconnect_peers_while_sending)
{
    // Arrange
    // [状態] - 4 台のクライアントが受信した番号を個別に記録する。
    const potr_recv_fn callbacks[] = {numbered_client_callback<0>, numbered_client_callback<1>,
                                      numbered_client_callback<2>, numbered_client_callback<3>};
    s_recipients.clear();
    s_invalid_delivery = false;

    // [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.open_n1]
    // [状態確認] - open_n1() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(open_n1(test_ports[0], 4, record_callback, callbacks));
    std::vector<potr_peer_id> peers;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        peers.assign(s_connected_peers.begin(), s_connected_peers.end());
    }

    potr_context *srv = server;
    std::atomic<bool> stop(false);
    std::vector<std::thread> senders;
    bool started = false;
    std::map<size_t, size_t> accepted[2];

    for (size_t t = 0U; t < 2U; ++t)
    {
        senders.emplace_back(
            [srv, &stop, &accepted, &started, t]()
            {
                bytes payload(3000, 'n');
                // スレッドごとに偶数と奇数を使い、失敗した送信の番号も再利用しない。
                for (size_t number = t; !stop.load(); number += 2U)
                {
                    std::memcpy(payload.data(), &number, sizeof(number));
                    potr_send_results results = {};
                    if (potr_service_send(srv, POTR_PEER_ALL, payload.data(), payload.size(), 0, &results) == POTR_OK)
                    {
                        accepted[t].emplace(number, results.total);
                        if (accepted[t].size() == 1U)
                        {
                            std::lock_guard<std::mutex> lock(s_mutex);
                            started = true;
                            s_cv.notify_all();
                        }
                    }
                }
            }); // [状態] - 2 スレッドから全ピア宛の送信を流し続ける。
    }

    // Pre-Assert

    // Act
    // [手順] - 最初の全ピア宛の送信が成功するまで待つ。
    const bool sent_before_disconnect = wait_for([&started] { return started; }, 2);
    std::vector<int> disconnect_rets;

    for (potr_peer_id peer : peers)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        // [手順] - 送信を続けたまま、ピアを 1 つずつ potr_peer_disconnect() で切断する。
        disconnect_rets.push_back(potr_peer_disconnect(srv, peer));
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stop.store(true);

    for (std::thread &th : senders)
    {
        th.join();
    }

    int close_ret = potr_service_close(srv); // [手順] - サーバーを閉じる。
    server = nullptr;
    s_server = nullptr;

    // [手順] - 送信に成功した番号ごとの宛先数と、実際に受信したクライアント数を集計する。
    accepted[0].insert(accepted[1].begin(), accepted[1].end());

    if (close_ret == POTR_OK)
    {
        // [手順] - 確認が済んだデータの通知が、クライアントのコールバックまで終わるのを待つ。
        (void)wait_for(
            [&accepted]
            {
                return std::all_of(accepted[0].begin(), accepted[0].end(),
                                   [](const std::pair<const size_t, size_t> &each)
                                   { return s_recipients[each.first].size() >= each.second; });
            });
    }

    std::map<size_t, size_t> received;
    bool invalid_delivery;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        invalid_delivery = s_invalid_delivery;

        for (const auto &entry : s_recipients)
        {
            received.emplace(entry.first, entry.second.size());
        }
    }

    // Assert
    ASSERT_EQ((size_t)4, disconnect_rets.size()); // [確認_正常系] - 4 ピアを切断したこと。

    for (int ret : disconnect_rets)
    {
        EXPECT_EQ(POTR_OK, ret); // [確認_正常系 回数=4] - potr_peer_disconnect() の戻り値が POTR_OK であること。
    }

    // [確認_正常系] - 切断と送信の後もサーバーを閉じられ、戻り値が POTR_OK または POTR_ERR_DISCONNECTED であること。(切断の時点で未確認のデータがあるかは、時機によって変わるため)
    EXPECT_THAT(close_ret, AnyOf(POTR_OK, POTR_ERR_DISCONNECTED));
    EXPECT_TRUE(sent_before_disconnect); // [確認_正常系] - 切断を始める前に全ピア宛の送信が成功すること。

    if (close_ret == POTR_OK)
    {
        // [確認_正常系] - 長さの誤りと同じクライアントへの重複配送がないこと。
        EXPECT_FALSE(invalid_delivery);

        // [確認_正常系] - 送信に成功した全番号で、送信時の宛先数と受信したクライアント数が一致すること。
        EXPECT_EQ(accepted[0], received);
    }
}
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.TearDown]

// N:1 のコールバック内からブロッキング送信と切断を実行でき、終了だけを拒否することの確認
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.SetUp]
TEST_F(porterSendRecvHandleConcurrencyTest, n1_callback_supports_send_and_disconnect)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.open_n1]
    // [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.reentry_callback]
    // [状態確認] - open_n1() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(open_n1(test_ports[0], 1, reentry_callback));
    potr_context *client = clients[0];

    // [状態確認] - クライアントが CONNECTED になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(wait_for([] { return s_client_connected; }));
    uint8_t payload[8] = {'c', 'a', 'l', 'l', 'b', 'a', 'c', 'k'};

    // Pre-Assert

    // Act
    // [手順] - クライアントからサーバーへ 1 件送信し、サーバーのコールバックを発火させる。
    int send_ret = potr_service_send(client, POTR_PEER_NA, payload, sizeof(payload), POTR_SEND_BLOCKING, nullptr);

    // [手順] - コールバック内の呼び出しが終わるまで待つ。
    bool done = wait_for([] { return s_reentry_done; });

    // Assert
    EXPECT_EQ(POTR_OK, send_ret); // [確認_正常系] - クライアントの送信が成功すること。
    EXPECT_TRUE(done);            // [確認_異常系] - コールバックが停止せずに復帰すること。
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(POTR_OK, s_reentry_send); // [確認_正常系] - コールバック内の potr_service_send() が成功すること。

    // [確認_正常系] - コールバック内の potr_peer_disconnect() が成功すること。
    EXPECT_EQ(POTR_OK, s_reentry_disconnect);

    // [確認_異常系] - コールバック内の potr_service_close() の戻り値が POTR_ERR_UNSUPPORTED であること。
    EXPECT_EQ(POTR_ERR_UNSUPPORTED, s_reentry_close);

    // (サーバーは閉じられずに残り、TearDown で正常に閉じる)
}
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.TearDown]

// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.SetUp]
TEST_F(porterSendRecvHandleConcurrencyTest, concurrent_close_and_send_preserve_handle_lifetime)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.open_tcp_pair]
    // [状態確認] - open_tcp_pair() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(open_tcp_pair(test_ports[0]));
    potr_context *client = clients[0];
    std::atomic<int> ready(0);
    std::atomic<bool> go(false);
    std::atomic<int> unexpected(0);
    std::vector<std::thread> threads;

    // Pre-Assert
    // Act
    for (int i = 0; i < 4; ++i)
    {
        threads.emplace_back(
            [&]
            {
                uint8_t payload[64] = {};
                ready.fetch_add(1);
                while (!go.load())
                {
                    std::this_thread::yield();
                }
                for (int n = 0; n < 100; ++n)
                {
                    int ret =
                        potr_service_send(client, POTR_PEER_NA, payload, sizeof(payload), POTR_SEND_BLOCKING, nullptr);
                    if (ret != POTR_OK && ret != POTR_ERR_CANCELED && ret != POTR_ERR_INVALID_HANDLE)
                    {
                        unexpected.fetch_add(1);
                    }
                }
            }); // [手順] - 同じハンドルで送信を繰り返すスレッドを作成する。(ループ 4 回)
    }
    while (ready.load() != 4)
    {
        std::this_thread::yield();
    }

    go.store(true);
    int closed = potr_service_close(client); // [手順] - 送信開始と競合してハンドルを閉じる。

    // [手順] - close 完了後の同じ値で各公開操作を実行する。
    clients.clear();

    for (auto &thread : threads)
    {
        thread.join();
    }

    uint8_t value = 1;
    int stale_send = potr_service_send(client, POTR_PEER_NA, &value, sizeof(value), 0, nullptr);
    int stale_disconnect = potr_peer_disconnect(client, 1U);
    int stale_close = potr_service_close(client);

    // Assert
    EXPECT_EQ(POTR_OK, closed);      // [確認_正常系] - 競合中の close を完了できること。
    EXPECT_EQ(0, unexpected.load()); // [確認_正常系] - 送信が成功または受付状態に対応するエラーで復帰すること。
    EXPECT_EQ(POTR_ERR_INVALID_HANDLE, stale_send);       // [確認_異常系] - 古いハンドルによる送信を拒否すること。
    EXPECT_EQ(POTR_ERR_INVALID_HANDLE, stale_disconnect); // [確認_異常系] - 古いハンドルによるピア操作を拒否すること。
    EXPECT_EQ(POTR_ERR_INVALID_HANDLE, stale_close);      // [確認_異常系] - close 完了後の再 close を拒否すること。
}
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.TearDown]

// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.SetUp]
TEST_F(porterSendRecvHandleConcurrencyTest, close_waits_for_running_callback_and_rejects_callback_send)
{
    // Arrange
    s_gate_entered = false;
    s_gate_release = false;
    s_gate_send = POTR_OK;

    // [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.open_n1]
    // [状態確認] - open_n1() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(open_n1(test_ports[0], 1, gated_callback));
    uint8_t data = 3;

    // [状態確認] - 先行通知を生成できること。
    ASSERT_EQ(POTR_OK, potr_service_send(clients[0], POTR_PEER_NA, &data, sizeof(data), POTR_SEND_BLOCKING, nullptr));
    bool entered = wait_for([] { return s_gate_entered; });
    std::atomic<bool> finished(false);
    int actual_ret_close = POTR_ERR_UNKNOWN;
    int actual_ret_late = POTR_ERR_UNKNOWN;
    bool waited = false;

    // Pre-Assert
    // Act
    std::thread closer(
        [&]
        {
            actual_ret_close = potr_service_close(server);
            finished.store(true);
        }); // [手順] - 実行中コールバックと並行して close する。
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);

    do
    {
        actual_ret_late = potr_service_send(server, POTR_PEER_NA, &data, sizeof(data), 0, nullptr);
        std::this_thread::yield();
    } while (actual_ret_late != POTR_ERR_CANCELED && std::chrono::steady_clock::now() < deadline);

    waited = !finished.load();

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_gate_release = true;
        s_cv.notify_all();
    }

    closer.join(); // [手順] - コールバックの復帰後に close が終了するまで待つ。
    server = nullptr;
    s_server = nullptr;

    // Assert
    EXPECT_TRUE(entered);                          // [確認_正常系] - 先行通知を実行中にできたこと。
    EXPECT_TRUE(waited);                           // [確認_正常系] - コールバック復帰前に close が完了しないこと。
    EXPECT_EQ(POTR_ERR_CANCELED, actual_ret_late); // [確認_異常系] - 受付停止後の操作を拒否すること。

    // [確認_異常系] - close 中にコールバックから行う新しい送信を拒否すること。
    EXPECT_EQ(POTR_ERR_CANCELED, s_gate_send);
    EXPECT_EQ(POTR_OK, actual_ret_close); // [確認_正常系] - コールバック完了後に資源を回収すること。
}
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.TearDown]

// TCP_BIDIR で送受信後に送信側→受信側の順で待ちなし連続 close してもタイムアウトせず成功することの確認
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.SetUp]
TEST_F(porterSendRecvHandleConcurrencyTest, tcp_bidir_consecutive_close_sender_then_receiver)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.open_tcp_pair]
    // [状態確認] - open_tcp_pair() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(open_tcp_pair(test_ports[0]));
    potr_context *client = clients[0];
    potr_context *srv = server;
    const uint8_t payload[16] = {1U, 2U, 3U, 4U};

    // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(client, POTR_PEER_NA, payload, sizeof(payload), POTR_SEND_BLOCKING, nullptr));

    // [状態確認] - 送信したメッセージを受信側が受け取ったこと。
    ASSERT_TRUE(wait_for([] { return s_received.size() == 1U; }));

    // Pre-Assert

    // Act
    int ret_client = potr_service_close(client); // [手順] - 送信側を先に閉じる。
    int ret_server = potr_service_close(srv);    // [手順] - 待ち時間なしで続けて受信側を閉じる。
    clients.clear();
    server = nullptr;
    s_server = nullptr;

    // Assert
    EXPECT_EQ(POTR_OK, ret_client); // [確認_正常系] - 送信側の potr_service_close() が POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, ret_server); // [確認_正常系] - 受信側の potr_service_close() が POTR_OK を返すこと。
}
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.TearDown]

// TCP_BIDIR で送受信後に受信側→送信側の順で待ちなし連続 close してもタイムアウトせず成功することの確認
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.SetUp]
TEST_F(porterSendRecvHandleConcurrencyTest, tcp_bidir_consecutive_close_receiver_then_sender)
{
    // Arrange
    static std::atomic<int> s_client_data_count(0);
    s_client_data_count.store(0);
    auto bidir_client_cb = +[](int64_t sid, potr_peer_id pid, potr_event ev, const void *data, size_t size)
    {
        if (ev == POTR_EVENT_DATA)
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_client_data_count.fetch_add(1);
            s_cv.notify_all();
        }
        else
        {
            client_callback(sid, pid, ev, data, size);
        }
    };
    potr_global_config global = make_global();
    potr_service_def service = make_tcp_service(test_ports[0]);
    potr_context *client = nullptr;

    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         record_callback, &server, nullptr));

    // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         bidir_client_cb, &client, nullptr));
    clients.push_back(client);

    // [状態確認] - 送受信双方の TCP_BIDIR ハンドルが CONNECTED になったこと。
    ASSERT_TRUE(wait_for([] { return s_client_connected && !s_connected_peers.empty(); }));
    potr_context *srv = server;
    const uint8_t payload[16] = {5U, 6U, 7U, 8U};

    // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(srv, POTR_PEER_NA, payload, sizeof(payload), POTR_SEND_BLOCKING, nullptr));

    // [状態確認] - 受信側 (TCP_BIDIR サーバー) から送ったメッセージを送信側が受け取ったこと。
    ASSERT_TRUE(wait_for([] { return s_client_data_count.load() == 1; }));

    // Pre-Assert

    // Act
    int ret_server = potr_service_close(srv);    // [手順] - 先に TCP_BIDIR サーバー側を閉じる。
    int ret_client = potr_service_close(client); // [手順] - 待ち時間なしで続けてクライアント側を閉じる。
    clients.clear();
    server = nullptr;
    s_server = nullptr;

    // Assert
    EXPECT_EQ(POTR_OK, ret_server); // [確認_正常系] - 先に閉じた側の potr_service_close() が POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, ret_client); // [確認_正常系] - 後から閉じた側の potr_service_close() が POTR_OK を返すこと。
}
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.TearDown]

// TCP_BIDIR で両端がそれぞれ DATA を送受信した後に送信側→受信側の順で待ちなし連続 close しても、先に閉じた側は成功を、確認を受けられない後の側は切断を返し、どちらもタイムアウトしないことの確認
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.SetUp]
TEST_F(porterSendRecvHandleConcurrencyTest, tcp_bidir_both_send_consecutive_close_sender_then_receiver)
{
    // Arrange
    static std::atomic<int> s_client_data_count(0);
    s_client_data_count.store(0);
    auto bidir_client_cb = +[](int64_t sid, potr_peer_id pid, potr_event ev, const void *data, size_t size)
    {
        if (ev == POTR_EVENT_DATA)
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_client_data_count.fetch_add(1);
            s_cv.notify_all();
        }
        else
        {
            client_callback(sid, pid, ev, data, size);
        }
    };
    potr_global_config global = make_global();
    potr_service_def service = make_tcp_service(test_ports[0]);
    potr_context *client = nullptr;

    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         record_callback, &server, nullptr));

    // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         bidir_client_cb, &client, nullptr));
    clients.push_back(client);

    // [状態確認] - 送受信双方の TCP_BIDIR ハンドルが CONNECTED になったこと。
    ASSERT_TRUE(wait_for([] { return s_client_connected && !s_connected_peers.empty(); }));
    potr_context *srv = server;
    const uint8_t payload_c2s[16] = {1U, 2U, 3U, 4U};
    const uint8_t payload_s2c[16] = {5U, 6U, 7U, 8U};

    // [状態確認] - 送信側から送る potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_send(client, POTR_PEER_NA, payload_c2s, sizeof(payload_c2s), POTR_SEND_BLOCKING, nullptr));

    // [状態確認] - 送信したメッセージが届くまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(wait_for([] { return s_received.size() == 1U; }));

    // [状態確認] - 受信側から送る potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_send(srv, POTR_PEER_NA, payload_s2c, sizeof(payload_s2c), POTR_SEND_BLOCKING, nullptr));

    // [状態確認] - 両端がそれぞれ DATA を送受信したこと。
    ASSERT_TRUE(wait_for([] { return s_client_data_count.load() == 1; }));

    // Pre-Assert

    // Act
    int ret_client = potr_service_close(client); // [手順] - 送信側を先に閉じる。
    int ret_server = potr_service_close(srv);    // [手順] - 待ち時間なしで続けて受信側を閉じる。
    clients.clear();
    server = nullptr;
    s_server = nullptr;

    // Assert
    EXPECT_EQ(POTR_OK, ret_client); // [確認_正常系] - 先に閉じた側の potr_service_close() が POTR_OK を返すこと。

    // [確認_異常系] - 後から閉じた側の potr_service_close() が POTR_ERR_DISCONNECTED を返すこと。(相手が先に閉じ、送ったデータが届いたことを確かめられないため)
    EXPECT_EQ(POTR_ERR_DISCONNECTED, ret_server);
}
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.TearDown]

// TCP_BIDIR で両端がそれぞれ DATA を送受信した後に受信側→送信側の順で待ちなし連続 close しても、先に閉じた側は成功を、確認を受けられない後の側は切断を返し、どちらもタイムアウトしないことの確認
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.SetUp]
TEST_F(porterSendRecvHandleConcurrencyTest, tcp_bidir_both_send_consecutive_close_receiver_then_sender)
{
    // Arrange
    static std::atomic<int> s_client_data_count(0);
    s_client_data_count.store(0);
    auto bidir_client_cb = +[](int64_t sid, potr_peer_id pid, potr_event ev, const void *data, size_t size)
    {
        if (ev == POTR_EVENT_DATA)
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_client_data_count.fetch_add(1);
            s_cv.notify_all();
        }
        else
        {
            client_callback(sid, pid, ev, data, size);
        }
    };
    potr_global_config global = make_global();
    potr_service_def service = make_tcp_service(test_ports[0]);
    potr_context *client = nullptr;

    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         record_callback, &server, nullptr));

    // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         bidir_client_cb, &client, nullptr));
    clients.push_back(client);

    // [状態確認] - 送受信双方の TCP_BIDIR ハンドルが CONNECTED になったこと。
    ASSERT_TRUE(wait_for([] { return s_client_connected && !s_connected_peers.empty(); }));
    potr_context *srv = server;
    const uint8_t payload_c2s[16] = {1U, 2U, 3U, 4U};
    const uint8_t payload_s2c[16] = {5U, 6U, 7U, 8U};

    // [状態確認] - 送信側から送る potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_send(client, POTR_PEER_NA, payload_c2s, sizeof(payload_c2s), POTR_SEND_BLOCKING, nullptr));

    // [状態確認] - 送信したメッセージが届くまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(wait_for([] { return s_received.size() == 1U; }));

    // [状態確認] - 受信側から送る potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_send(srv, POTR_PEER_NA, payload_s2c, sizeof(payload_s2c), POTR_SEND_BLOCKING, nullptr));

    // [状態確認] - 両端がそれぞれ DATA を送受信したこと。
    ASSERT_TRUE(wait_for([] { return s_client_data_count.load() == 1; }));

    // Pre-Assert

    // Act
    int ret_server = potr_service_close(srv);    // [手順] - 先に受信側を閉じる。
    int ret_client = potr_service_close(client); // [手順] - 待ち時間なしで続けて送信側を閉じる。
    clients.clear();
    server = nullptr;
    s_server = nullptr;

    // Assert
    EXPECT_EQ(POTR_OK, ret_server); // [確認_正常系] - 先に閉じた側の potr_service_close() が POTR_OK を返すこと。

    // [確認_異常系] - 後から閉じた側の potr_service_close() が POTR_ERR_DISCONNECTED を返すこと。(相手が先に閉じ、送ったデータが届いたことを確かめられないため)
    EXPECT_EQ(POTR_ERR_DISCONNECTED, ret_client);
}
// [サブ手順参照 名前=porterSendRecvHandleConcurrencyTest.TearDown]
