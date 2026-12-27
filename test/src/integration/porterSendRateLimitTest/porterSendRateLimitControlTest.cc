#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_stations.h>
#include <porter_test_trace.h>
#include <porter/protocol/packet.h>
#include <cplat/crt/string.h>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <mutex>
#include <ostream>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

namespace
{

using Clock = std::chrono::steady_clock;

constexpr uint16_t kMaxPayload = 512U;
constexpr size_t kMessageSize = 400U;
constexpr uint32_t kMessageCount = 40U;
/* 毎秒 80 ビットは、毎秒 10 バイトである。制御パケットを数個送るだけで、残量が負になり、そのまま戻らない。 */
constexpr uint64_t kRate = 80U;
constexpr uint32_t kBurstSize = 96U + 512U;
/* PING の長さ。ヘッダー 96 バイトと、8 経路分の受信状態である。暗号化では、認証タグの 16 バイトが加わる。 */
constexpr size_t kPlainPingSize = 104U;
constexpr size_t kEncryptedPingSize = 120U;
constexpr uint32_t kPingIntervalMs = 50U;

std::mutex s_mutex;
std::condition_variable s_changed;
station_tracker s_stations;           /* ソケットを持つ局。上限を設定する局は kReceiver とする */
std::map<uint32_t, int64_t> s_counts; /* 残量が負の間に、上限を設定した局が送った、種別ごとの数 */
Clock::time_point s_opened;           /* 上限を設定した局を開く前の時刻 */
uint64_t s_sent_size = 0U;            /* 上限を設定した局が渡した量 */
std::set<size_t> s_ping_sizes;        /* 上限を設定した局が送った PING の長さ */
uint64_t s_received = 0U;             /* 上限を設定した局が受け取ったメッセージの数 */
int64_t s_connected = 0;              /* 両方の局の、接続の通知の数 */
int64_t s_disconnected[2] = {0, 0};   /* 局ごとの、切断の通知の数 */
bool s_is_lost = false;               /* 上限のない局の DATA を 1 個失わせ終えたか */

void on_event(int station, potr_event event)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_connected += (event == POTR_EVENT_CONNECTED) ? 1 : 0;
    s_disconnected[station] += (event == POTR_EVENT_DISCONNECTED) ? 1 : 0;
    s_received += (event == POTR_EVENT_DATA) ? 1U : 0U;
    s_changed.notify_all();
}

void limited_callback(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    on_event(kReceiver, event);
}

void peer_callback(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    on_event(kSender, event);
}

bool wait_for(const std::function<bool()> &condition)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::seconds(5), condition);
}

/* 上限を設定した局が送ったパケットを、残量が負の間に限り、種別ごとに数える。 */
void note_sent(const void *wire, size_t size)
{
    uint32_t seq = 0U;
    const uint32_t flags = packet_flags(wire, size, &seq);
    std::lock_guard<std::mutex> lock(s_mutex);
    const auto elapsed =
        static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - s_opened).count());

    /* 残量は、集中許容量と、開いてから増えた量の和を超えない。渡した量がこれを超えていれば、残量は負である。 */
    if (s_sent_size > kBurstSize + kRate / 8U * (elapsed / 1000U + 1U))
    {
        for (const uint32_t kind :
             {static_cast<uint32_t>(POTR_FLAG_DATA), static_cast<uint32_t>(POTR_FLAG_NACK),
              static_cast<uint32_t>(POTR_FLAG_PING), static_cast<uint32_t>(POTR_FLAG_FIN),
              static_cast<uint32_t>(POTR_FLAG_FIN_ACK), static_cast<uint32_t>(POTR_FLAG_FLOW_CONTROL)})
        {
            s_counts[kind] += ((flags & kind) != 0U) ? 1 : 0;
        }
        s_changed.notify_all();
    }
    if ((flags & POTR_FLAG_PING) != 0U)
    {
        s_ping_sizes.insert(size);
    }
    s_sent_size += size;
}

int send_datagram(cplat_socket_watch *watch, const void *wire, size_t size, const cplat_ipv4_endpoint *endpoint,
                  size_t *sent, cplat_error *detail)
{
    uint32_t seq = 0U;

    if (s_stations.station_of(watch) == kReceiver)
    {
        note_sent(wire, size);
    }
    else if ((packet_flags(wire, size, &seq) & POTR_FLAG_DATA) != 0U)
    {
        /* 上限のない局の通番 5 の DATA を 1 回だけ失わせ、上限を設定した局に再送を求めさせる。 */
        std::lock_guard<std::mutex> lock(s_mutex);
        if (seq == 5U && !s_is_lost)
        {
            s_is_lost = true;
            *sent = size;
            return CPLAT_OK;
        }
    }
    return delegate_real_cplat_socket_watch_sendto(watch, wire, size, endpoint, sent, detail);
}

int send_datagrams(cplat_socket_watch *watch, const cplat_socket_datagram *datagrams, size_t count, size_t *sent_count,
                   cplat_error *detail)
{
    int result = CPLAT_OK;

    for (*sent_count = 0U; *sent_count < count; (*sent_count)++)
    {
        const cplat_socket_datagram &each = datagrams[*sent_count];
        size_t sent = 0U;
        result = send_datagram(watch, each.buf, each.size, each.endpoint, &sent, detail);
        if (result != CPLAT_OK)
        {
            break;
        }
    }
    return (*sent_count > 0U) ? CPLAT_OK : result;
}

int send_stream(cplat_socket_watch *watch, const void *data, size_t size, size_t *sent, cplat_error *detail)
{
    if (s_stations.station_of(watch) == kReceiver)
    {
        note_sent(data, size);
    }
    return delegate_real_cplat_socket_watch_send(watch, data, size, sent, detail);
}

/** 通信種別と、先に閉じる局、残量が負の間に送るはずの制御パケットの組です。 */
struct ControlParam
{
    const char *name;
    potr_type type;
    int closing_station;
    size_t ping_size; /* PING の長さ。docs/config.md の、PING の量を求める式に使う値 */
    std::vector<uint32_t> expected_kinds;
};

void PrintTo(const ControlParam &, std::ostream *);
void PrintTo(const ControlParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", closing_station: " << p.closing_station
        << ", ping_size: " << p.ping_size;
}

} // namespace

class porterSendRateLimitControlTest : public TestWithParam<ControlParam>
{
};

// 残量が負の間も、制御パケットを待たせずに送り、接続の維持、受信、終了が進むことの確認
// potr-req: id=POTR-TRANSPORT-FUNC-015; uuid=d0eba4a7-a32a-4079-83f3-9530649b3ca3
TEST_P(porterSendRateLimitControlTest, control_packets_are_sent_while_budget_is_negative)
{
    // Arrange
    const ControlParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def services[2] = {};
    station_handles handles;
    std::vector<uint16_t> ports;
    const std::vector<uint8_t> message(kMessageSize, 0x5AU);
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_counts.clear();
        s_ping_sizes.clear();
        s_sent_size = 0U;
        s_received = 0U;
        s_connected = 0;
        s_disconnected[0] = 0;
        s_disconnected[1] = 0;
        s_is_lost = false;
        s_opened = Clock::now();
    }
    // [状態] - ソケットを開いた局を記録するように、mock_cplat の既定動作を設定する。
    s_stations.install(mock_cplat);
    // [状態] - cplat_socket_watch_sendto() から、送ったパケットを数えて実関数の結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_sendto(_, _, _, _, _, _)).WillByDefault(send_datagram);
    // [状態] - cplat_socket_watch_sendto_multi() から、データグラムごとに送る結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_sendto_multi(_, _, _, _, _)).WillByDefault(send_datagrams);
    // [状態] - cplat_socket_watch_send() から、送ったパケットを数えて実関数の結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_send(_, _, _, _, _)).WillByDefault(send_stream);
    // [状態] - 2 局が使うポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));
    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    global.window_size = 64;
    global.max_payload = kMaxPayload;
    global.max_message_size = kMaxPayload;
    global.send_queue_depth = 64;
    global.flow_control_capacity = 20000;
    // [状態] - PING を 50 [ms] ごとに送り、500 [ms] の間届かなければ切断と判定するものとする。
    global.udp_health_interval = porter_test_time_setting_ms(kPingIntervalMs);
    global.udp_health_timeout = porter_test_time_setting_ms(500U);
    global.tcp_health_interval = porter_test_time_setting_ms(kPingIntervalMs);
    global.tcp_health_timeout = porter_test_time_setting_ms(500U);
    global.tcp_close_timeout = porter_test_time_setting_ms(2000U);
    for (potr_service_def &service : services)
    {
        porter_test_init_service_time_settings(service);
        service.service_id = 7408;
        service.type = (param.type == POTR_TYPE_TCP_BIDIR) ? POTR_TYPE_TCP_BIDIR : POTR_TYPE_UNICAST_BIDIR;
        service.dst_port = ports[1];
        cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");
        // [状態] - param.ping_size が、認証タグを含む 120 の場合は、事前共有鍵で暗号化する。
        service.encrypt_enabled = (param.ping_size == kEncryptedPingSize) ? 1 : 0;
        std::memset(service.encrypt_key, 0x5A, sizeof(service.encrypt_key));
        if (param.type == POTR_TYPE_UNICAST_BIDIR)
        {
            service.src_port = ports[0];
            cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
        }
    }
    if (param.type == POTR_TYPE_UNICAST_BIDIR_N1)
    {
        services[kReceiver].type = param.type;
        services[kReceiver].max_peers = 2;
        cplat_strcpy(services[kSender].src_addr[0], sizeof(services[kSender].src_addr[0]), "127.0.0.1");
    }
    // [状態] - 受け付ける側の局だけに、毎秒 80 ビット、集中許容量 608 バイトの上限を設定する。
    services[kReceiver].send_rate_limit = kRate;
    services[kReceiver].send_burst_size = kBurstSize;
    s_stations.set_opening(kReceiver);
    // [状態確認] - 上限を設定した局の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &services[kReceiver], POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, limited_callback, &handles.values[kReceiver], nullptr));
    s_stations.set_opening(kSender);
    // [状態確認] - 相手の局の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &services[kSender], POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         peer_callback, &handles.values[kSender], nullptr));
    // [状態確認] - 両方の局が接続の通知を受け取り、残量が負になった後の PING を送ること。
    ASSERT_TRUE(wait_for([] { return s_connected >= 2 && s_counts[static_cast<uint32_t>(POTR_FLAG_PING)] > 0; }));

    // Pre-Assert

    // Act
    for (uint32_t i = 0U; i < kMessageCount; i++)
    {
        // [手順] - 相手の局から、上限を設定した局へ、400 バイトのメッセージを 40 件送る。
        // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_send(handles.values[kSender], POTR_PEER_NA, message.data(), message.size(),
                                             POTR_SEND_BLOCKING, nullptr));
    }
    const bool received = wait_for([] { return s_received == kMessageCount; });
    const Clock::time_point idle_started = Clock::now();
    int64_t pings = 0;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        pings = -s_counts[static_cast<uint32_t>(POTR_FLAG_PING)];
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1500)); // [手順] - 切断の判定の 3 倍の時間、接続を保つ。
    int64_t disconnected_before_close = 0;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        pings += s_counts[static_cast<uint32_t>(POTR_FLAG_PING)];
        disconnected_before_close = s_disconnected[0] + s_disconnected[1];
    }
    const auto idle_ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - idle_started).count();
    const int other = kSender + kReceiver - param.closing_station;
    const Clock::time_point closing = Clock::now();
    const int close_ret = handles.close(param.closing_station); // [手順] - 片方の局を閉じる。
    const bool notified = wait_for([other] { return s_disconnected[other] > 0; });
    const auto close_ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - closing).count();

    // Assert
    EXPECT_TRUE(received);                   // [確認_正常系] - 失われた 1 件も再送され、40 件がすべて届くこと。
    // [確認_正常系] - 接続を保つ間の PING の数が、経過時間を PING の間隔で割った数と、端数の 2 個の和以下であること。
    EXPECT_GE(idle_ms / static_cast<int64_t>(kPingIntervalMs) + 2, pings);
    EXPECT_EQ(0, disconnected_before_close); // [確認_正常系] - 閉じるまで、どちらの局も切断を通知しないこと。
    EXPECT_EQ(POTR_OK, close_ret);           // [確認_正常系] - close_ret が POTR_OK であること。
    EXPECT_TRUE(notified);                   // [確認_正常系] - もう一方の局が、切断の通知を受け取ること。
    EXPECT_GT(500, close_ms);                // [確認_正常系] - 疎通確認の期限より早く、終了の通知で切断が伝わること。
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        for (const uint32_t kind : param.expected_kinds)
        {
            EXPECT_LT(0, s_counts[kind]) << "flag " << kind; // [確認_正常系] - 残量が負の間に、その種別を送ること。
        }
        // [確認_正常系] - PING の長さが、param.ping_size だけであること。
        EXPECT_EQ((std::set<size_t>{param.ping_size}), s_ping_sizes);
        EXPECT_EQ(0, s_counts[static_cast<uint32_t>(POTR_FLAG_DATA)]); // [確認_正常系] - DATA は送っていないこと。
        std::cout << "sent while negative: PING " << s_counts[static_cast<uint32_t>(POTR_FLAG_PING)] << ", NACK "
                  << s_counts[static_cast<uint32_t>(POTR_FLAG_NACK)] << ", FLOW_CONTROL "
                  << s_counts[static_cast<uint32_t>(POTR_FLAG_FLOW_CONTROL)] << ", FIN "
                  << s_counts[static_cast<uint32_t>(POTR_FLAG_FIN)] << ", FIN_ACK "
                  << s_counts[static_cast<uint32_t>(POTR_FLAG_FIN_ACK)] << ", closed in " << close_ms << " ms"
                  << std::endl;
    }

    // Cleanup
    (void)handles.close(other);
}

INSTANTIATE_TEST_SUITE_P(Closers, porterSendRateLimitControlTest,
                         Values(ControlParam{"unicast_bidir_closed_by_limited",
                                             POTR_TYPE_UNICAST_BIDIR,
                                             kReceiver,
                                             kPlainPingSize,
                                             {POTR_FLAG_PING, POTR_FLAG_NACK, POTR_FLAG_FLOW_CONTROL, POTR_FLAG_FIN}},
                                ControlParam{"unicast_bidir_encrypted",
                                             POTR_TYPE_UNICAST_BIDIR,
                                             kReceiver,
                                             kEncryptedPingSize,
                                             {POTR_FLAG_PING, POTR_FLAG_NACK, POTR_FLAG_FLOW_CONTROL, POTR_FLAG_FIN}},
                                ControlParam{"unicast_bidir_n1_closed_by_limited",
                                             POTR_TYPE_UNICAST_BIDIR_N1,
                                             kReceiver,
                                             kPlainPingSize,
                                             {POTR_FLAG_PING, POTR_FLAG_NACK, POTR_FLAG_FLOW_CONTROL, POTR_FLAG_FIN}},
                                ControlParam{"tcp_bidir_closed_by_limited",
                                             POTR_TYPE_TCP_BIDIR,
                                             kReceiver,
                                             kPlainPingSize,
                                             {POTR_FLAG_PING, POTR_FLAG_FLOW_CONTROL, POTR_FLAG_FIN}},
                                ControlParam{"tcp_bidir_closed_by_peer",
                                             POTR_TYPE_TCP_BIDIR,
                                             kSender,
                                             kPlainPingSize,
                                             {POTR_FLAG_PING, POTR_FLAG_FLOW_CONTROL, POTR_FLAG_FIN_ACK}}),
                         [](const TestParamInfo<ControlParam> &param_info)
                         { return std::string(param_info.param.name); });
