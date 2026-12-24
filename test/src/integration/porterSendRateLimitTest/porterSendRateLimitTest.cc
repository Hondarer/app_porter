/**
 *******************************************************************************
 *  @file           porterSendRateLimitTest.cc
 *  @brief          送信の速さの上限を、OS へ渡した時刻と長さで確かめる結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/25
 *  @version        1.0.0
 *
 *  1 つのプロセスで送信側と受信側の局を開き、実ソケットと実時間で送ります。\n
 *  送信側が OS へ渡すたびに、呼び出しの前後の時刻と、渡せた長さを記録し、すべての区間を上限の式と比べます。
 *  区間の長さは「区間の最初の呼び出しの前」から「最後の呼び出しの後」までとします。
 *  実際に送った時刻は必ずこの間にあるため、機械の負荷による遅れで判定が変わることはありません。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter/protocol/packet.h>
#include <cplat/crt/string.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>
#include <algorithm>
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
#include <utility>
#include <vector>

using namespace testing;

namespace
{

using Clock = std::chrono::steady_clock;

/* 1 件で 1 個のパケットを満たす大きさ。1 個のペイロードには、要素のヘッダー 6 バイトも入る。 */
constexpr uint16_t kMaxPayload = 1000U;
constexpr size_t kMessageSize = 994U;
constexpr uint32_t kBurstSize = 20000U;
/*
 * 失わせない場合の速度とメッセージの数。毎秒 200 Mbit は、1 マイクロ秒に 25 バイトである。
 * 1 個分がたまる 44 マイクロ秒は OS の待ちの粗さより短く、待つたびに複数個がたまるため、一括の送信が続く。
 */
constexpr uint64_t kFastRate = 200000000U;
constexpr uint32_t kFastMessages = 2000U;
/*
 * 失わせる場合の速度とメッセージの数。求められた DATA が、再送の前に送信ウィンドウから外れない速さとする。
 * 毎秒 8 Mbit は、1 マイクロ秒に 1 バイトである。
 */
constexpr uint64_t kSlowRate = 8000000U;
constexpr uint32_t kSlowMessages = 300U;

/* 局の番号。 */
constexpr int kSender = 0;
constexpr int kReceiver = 1;

/** 送信側が OS へ 1 回渡した DATA です。 */
struct DataWrite
{
    Clock::time_point before; /* 呼び出す前の時刻 */
    Clock::time_point after;  /* 戻った後の時刻 */
    uint64_t size;            /* 渡せた長さの合計 */
    uint64_t packets;         /* 渡せたデータグラムの数 */
};

std::mutex s_mutex;
std::condition_variable s_changed;
std::vector<uint32_t> s_received;                    /* 受信側に届いたメッセージの番号 */
std::vector<DataWrite> s_writes;                     /* 送信側が渡した DATA */
std::map<cplat_socket, int> s_sockets;               /* ソケットを持つ局 */
std::map<const cplat_socket_watch *, int> s_watches; /* 登録を持つ局 */
std::set<uint32_t> s_lost;                           /* 失わせた DATA の通番 */
potr_peer_id s_peer = POTR_PEER_NA;
int64_t s_sender_connected = 0;   /* 送信側が受け取った、接続の通知の数 */
int64_t s_receiver_connected = 0; /* 受信側が受け取った、接続の通知の数 */
int64_t s_disconnected = 0;       /* 両方の局が受け取った、切断の通知の数 */
int64_t s_resent = 0;             /* 再送として渡した DATA の数 */
int64_t s_split = 0;              /* 一部だけを渡して戻した呼び出しの数 */
int64_t s_calls = 0;              /* 一括の送信の呼び出しの数 */
int64_t s_newest = -1;            /* 渡した DATA の、最も新しい通番 */
int s_opening = kSender;          /* いま開いている局 */
int s_is_lossy = 0;               /* 新しい DATA を 10 個に 1 個失わせるか */

void sender_callback(int64_t, potr_peer_id peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_peer = peer_id;
    s_sender_connected += (event == POTR_EVENT_CONNECTED) ? 1 : 0;
    s_disconnected += (event == POTR_EVENT_DISCONNECTED) ? 1 : 0;
    s_changed.notify_all();
}

void receiver_callback(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_receiver_connected += (event == POTR_EVENT_CONNECTED) ? 1 : 0;
    s_disconnected += (event == POTR_EVENT_DISCONNECTED) ? 1 : 0;
    if (event == POTR_EVENT_DATA && size == kMessageSize)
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

    return s_changed.wait_for(lock, std::chrono::seconds(15), condition);
}

bool is_tcp(potr_type type)
{
    return type == POTR_TYPE_TCP || type == POTR_TYPE_TCP_BIDIR;
}

bool is_oneway(potr_type type)
{
    return type == POTR_TYPE_UNICAST || type == POTR_TYPE_MULTICAST || type == POTR_TYPE_BROADCAST ||
           type == POTR_TYPE_TCP;
}

/* 送信側の登録であるかを返す。 */
bool is_sender_watch(const cplat_socket_watch *watch)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    const auto found = s_watches.find(watch);

    return found != s_watches.end() && found->second == kSender;
}

/* wire が DATA で始まるかを返し、通番を *seq に格納する。 */
bool is_data(const void *wire, size_t size, uint32_t *seq)
{
    potr_packet header = {};

    if (size < POTR_PACKET_HEADER_SIZE)
    {
        return false;
    }
    std::memcpy(&header, wire, POTR_PACKET_HEADER_SIZE);
    *seq = cplat_ntoh32(header.seq_num);
    return (cplat_ntoh16(header.flags) & POTR_FLAG_DATA) != 0U;
}

/* 送信側が渡そうとする DATA を失わせるかを決め、再送を数える。経路ごとに呼ばれるため、新しい通番だけを判定する。 */
bool should_lose(uint32_t seq)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (static_cast<int64_t>(seq) > s_newest)
    {
        s_newest = seq;
        if (s_is_lossy != 0 && seq % 10U == 5U)
        {
            s_lost.insert(seq);
            return true;
        }
        return false;
    }
    s_resent += (s_lost.count(seq) != 0U) ? 1 : 0;
    return false;
}

void note_write(Clock::time_point before, uint64_t size, uint64_t packets)
{
    const Clock::time_point after = Clock::now();
    std::lock_guard<std::mutex> lock(s_mutex);

    s_writes.push_back(DataWrite{before, after, size, packets});
}

int send_datagram(cplat_socket_watch *watch, const void *wire, size_t size, const cplat_ipv4_endpoint *endpoint,
                  size_t *sent, cplat_error *detail)
{
    uint32_t seq = 0U;
    const bool counts = is_sender_watch(watch) && is_data(wire, size, &seq);

    if (!counts)
    {
        return delegate_real_cplat_socket_watch_sendto(watch, wire, size, endpoint, sent, detail);
    }

    const Clock::time_point before = Clock::now();
    int result = CPLAT_OK;
    if (should_lose(seq))
    {
        *sent = size;
    }
    else
    {
        result = delegate_real_cplat_socket_watch_sendto(watch, wire, size, endpoint, sent, detail);
    }
    if (result == CPLAT_OK)
    {
        note_write(before, size, 1U);
    }
    return result;
}

/* 一括の送信を、データグラムごとの送信に置き換える。2 回に 1 回は、途中までを渡して戻る。 */
int send_datagrams(cplat_socket_watch *watch, const cplat_socket_datagram *datagrams, size_t count, size_t *sent_count,
                   cplat_error *detail)
{
    size_t limit = count;
    int result = CPLAT_OK;

    if (!is_sender_watch(watch))
    {
        return delegate_real_cplat_socket_watch_sendto_multi(watch, datagrams, count, sent_count, detail);
    }
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (count > 1U && s_calls++ % 2 == 0)
        {
            limit = (count + 1U) / 2U;
            s_split++;
        }
    }
    for (*sent_count = 0U; *sent_count < limit; (*sent_count)++)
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

/** 通信種別、経路の数、DATA を失わせるかの組です。 */
struct RateLimitParam
{
    const char *name;
    potr_type type;
    int n_path;
    int is_lossy; /* 新しい DATA を 10 個に 1 個失わせ、再送させるか */
    int _pad;
};

void PrintTo(const RateLimitParam &, std::ostream *);
void PrintTo(const RateLimitParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", n_path: " << p.n_path
        << ", is_lossy: " << p.is_lossy;
}

/* 送信側と受信側の構成を作る。上限は、送信側だけに設定する。 */
void make_services(const RateLimitParam &param, const std::vector<uint16_t> &ports, potr_service_def &sender,
                   potr_service_def &receiver)
{
    porter_test_init_service_time_settings(sender);
    sender.service_id = 7406;
    sender.type = param.type;
    sender.dst_port = ports[1];
    for (int i = 0; i < param.n_path; i++)
    {
        const std::string address = "127.0.0." + std::to_string(i + 1);
        cplat_strcpy(sender.src_addr[i], sizeof(sender.src_addr[i]), address.c_str());
        cplat_strcpy(sender.dst_addr[i], sizeof(sender.dst_addr[i]), address.c_str());
    }
    if (param.type == POTR_TYPE_MULTICAST)
    {
        cplat_strcpy(sender.multicast_group, sizeof(sender.multicast_group), "239.255.86.81");
    }
    if (param.type == POTR_TYPE_BROADCAST)
    {
        cplat_strcpy(sender.broadcast_addr, sizeof(sender.broadcast_addr), "127.255.255.255");
        sender.dst_addr[0][0] = '\0';
    }
    if (param.type == POTR_TYPE_UNICAST || param.type == POTR_TYPE_UNICAST_BIDIR)
    {
        sender.src_port = ports[0];
    }
    if (is_tcp(param.type))
    {
        sender.src_addr[0][0] = '\0';
        sender.src_addr[1][0] = '\0';
        sender.reconnect_interval = porter_test_time_setting_ms(100U);
    }
    receiver = sender;
    if (param.type == POTR_TYPE_UNICAST_BIDIR_N1)
    {
        sender.src_addr[0][0] = '\0';
        sender.max_peers = 4;
        receiver.type = POTR_TYPE_UNICAST_BIDIR;
    }
    sender.send_rate_limit = (param.is_lossy != 0) ? kSlowRate : kFastRate;
    sender.send_burst_size = kBurstSize;
}

/* すべての区間について、渡した DATA の量を上限の式と比べ、超えた区間の数を返す。 */
size_t count_violations(const std::vector<DataWrite> &writes, uint64_t rate)
{
    size_t violations = 0U;

    for (size_t i = 0U; i < writes.size(); i++)
    {
        uint64_t total = 0U;
        for (size_t j = i; j < writes.size(); j++)
        {
            const auto elapsed_us = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(writes[j].after - writes[i].before).count());
            total += writes[j].size;
            /* 1 マイクロ秒未満を切り捨てた分として、1 バイトを加える。 */
            violations += (total > kBurstSize + rate / 8U * elapsed_us / 1000000U + 1U) ? 1U : 0U;
        }
    }
    return violations;
}

} // namespace

class porterSendRateLimitTest : public TestWithParam<RateLimitParam>
{
  protected:
    // [サブ手順 名前=porterSendRateLimitTest.SetUp]
    void SetUp() override
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_received.clear();
        s_writes.clear();
        s_sockets.clear();
        s_watches.clear();
        s_lost.clear();
        s_peer = POTR_PEER_NA;
        s_sender_connected = 0;
        s_receiver_connected = 0;
        s_disconnected = 0;
        s_resent = 0;
        s_split = 0;
        s_calls = 0;
        s_newest = -1;
        s_is_lossy = GetParam().is_lossy;
        // [状態] - cplat_socket_open() から、開いた局を記録して実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
            .WillByDefault(
                [main_id = std::this_thread::get_id()](cplat_socket_kind kind, cplat_socket *out, cplat_error *detail)
                {
                    const int ret = delegate_real_cplat_socket_open(kind, out, detail);
                    std::lock_guard<std::mutex> guard(s_mutex);
                    if (ret == CPLAT_OK)
                    {
                        /* TCP で、サービスを開いた後に別のスレッドが開くのは、接続する側だけである。 */
                        s_sockets[*out] = (std::this_thread::get_id() == main_id) ? s_opening : kSender;
                    }
                    return ret;
                });
        // [状態] - cplat_socket_accept() から、受け付けた接続を受信側の局のものと記録して実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_accept(_, _, _, _))
            .WillByDefault(
                [](cplat_socket sock, cplat_ipv4_endpoint *peer, cplat_socket *out, cplat_error *detail)
                {
                    const int ret = delegate_real_cplat_socket_accept(sock, peer, out, detail);
                    std::lock_guard<std::mutex> guard(s_mutex);
                    if (ret == CPLAT_OK)
                    {
                        s_sockets[*out] = kReceiver;
                    }
                    return ret;
                });
        // [状態] - cplat_socket_watch_attach() から、登録を持つ局を記録して実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_attach(_, _, _))
            .WillByDefault(
                [](cplat_socket sock, cplat_socket_watch **watch, cplat_error *detail)
                {
                    const int ret = delegate_real_cplat_socket_watch_attach(sock, watch, detail);
                    std::lock_guard<std::mutex> guard(s_mutex);
                    if (ret == CPLAT_OK)
                    {
                        s_watches[*watch] = s_sockets[sock];
                    }
                    return ret;
                });
        // [状態] - cplat_socket_watch_sendto() から、送信側の DATA の時刻と長さを記録し、指定に従って失わせて実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto(_, _, _, _, _, _)).WillByDefault(send_datagram);
        // [状態] - cplat_socket_watch_sendto_multi() から、送信側では 2 回に 1 回を途中までで戻すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto_multi(_, _, _, _, _)).WillByDefault(send_datagrams);
    }
    // [サブ手順終了]

    NiceMock<Mock_cplat> mock_cplat;
};

// どの区間でも、OS へ渡した DATA の量が上限の式に収まり、すべてのメッセージが順に届くことの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_P(porterSendRateLimitTest, sent_data_stays_within_limit)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRateLimitTest.SetUp 回数=PARAM]
    const RateLimitParam &param = GetParam();
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def services[2] = {};
    potr_context *handles[2] = {nullptr, nullptr};
    std::vector<uint16_t> ports;
    std::vector<uint32_t> expected;
    const uint32_t messages = (param.is_lossy != 0) ? kSlowMessages : kFastMessages;
    // [状態] - 2 局が使うポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));
    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    global.window_size = 64;
    global.max_payload = kMaxPayload;
    global.max_message_size = kMaxPayload;
    global.send_queue_depth = 4096;
    global.udp_health_interval = porter_test_time_setting_ms(100U);
    global.udp_health_timeout = porter_test_time_setting_ms(5000U);
    global.tcp_health_interval = porter_test_time_setting_ms(100U);
    global.tcp_health_timeout = porter_test_time_setting_ms(5000U);
    global.tcp_close_timeout = porter_test_time_setting_ms(2000U);
    // [状態] - 送信側だけに、毎秒 200 Mbit (失わせる場合は 8 Mbit)、集中許容量 20,000 バイトの上限を設定する。
    make_services(param, ports, services[kSender], services[kReceiver]);
    const bool is_server = (param.type == POTR_TYPE_UNICAST_BIDIR_N1);
    const potr_role roles[2] = {is_server ? POTR_ROLE_RECEIVER : POTR_ROLE_SENDER,
                                is_server ? POTR_ROLE_SENDER : POTR_ROLE_RECEIVER};
    potr_recv_fn const callbacks[2] = {is_oneway(param.type) ? nullptr : sender_callback, receiver_callback};
    /* 多対一ではサーバーである送信側を、ほかでは受信側を先に開く。 */
    for (const int station : {is_server ? kSender : kReceiver, is_server ? kReceiver : kSender})
    {
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_opening = station;
        }
        // [状態確認] - 2 局の potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&global, &services[station], roles[station], 0U, nullptr, 0U,
                                             callbacks[station], &handles[station], nullptr));
    }
    // [状態確認] - 受信側と、双方向の通信種別では送信側も、接続の通知を受けること。
    ASSERT_TRUE(
        wait_for([&param] { return s_receiver_connected > 0 && (is_oneway(param.type) || s_sender_connected > 0); }));
    const potr_peer_id peer = is_server ? s_peer : POTR_PEER_NA;

    // Pre-Assert

    // Act
    for (uint32_t i = 0U; i < messages; i++)
    {
        std::vector<uint8_t> message(kMessageSize);

        std::memcpy(message.data(), &i, sizeof(i));
        expected.push_back(i);
        // [手順] - 1 件で 1 個のパケットを満たすメッセージを 2,000 件 (失わせる場合は 300 件) 送る。相手が送出を止めている間は、1 ミリ秒ごとに送り直す。
        int result = potr_service_send(handles[kSender], peer, message.data(), message.size(), 0, nullptr);
        for (int n = 0; result == POTR_ERR_FULL && n < 5000; n++)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            result = potr_service_send(handles[kSender], peer, message.data(), message.size(), 0, nullptr);
        }
        ASSERT_EQ(POTR_OK, result); // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
    }
    (void)wait_for([messages] { return s_received.size() >= messages; }); // [手順] - すべて届くまで待つ。

    // Assert
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        uint64_t total = 0U;
        for (const DataWrite &each : s_writes)
        {
            total += each.size;
        }
        ASSERT_FALSE(s_writes.empty()); // [状態確認] - s_writes.empty() の戻り値が false であること。
        const auto elapsed_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(s_writes.back().after - s_writes.front().before)
                .count();
        std::cout << "rate " << services[kSender].send_rate_limit << ": wrote " << total << " bytes in " << elapsed_ms
                  << " ms, " << s_writes.size() << " writes, " << s_split << " split, " << s_lost.size() << " lost, "
                  << s_resent << " resent" << std::endl;
        EXPECT_EQ(expected, s_received); // [確認_正常系] - messages 件が、送った順にすべて届くこと。
        EXPECT_EQ(0, s_disconnected);    // [確認_正常系] - 切断を通知しないこと。
        // [確認_正常系] - 渡した量が、messages 件を全経路へ送る量以上であること。(数え漏れがないことの確認)
        EXPECT_LE(static_cast<uint64_t>(messages) * static_cast<uint64_t>(param.n_path) *
                      (POTR_PACKET_HEADER_SIZE + kMaxPayload),
                  total);
        EXPECT_EQ(0U,
                  count_violations(
                      s_writes,
                      services[kSender].send_rate_limit)); // [確認_正常系] - 上限の式を超えた区間の数が 0 であること。
        if (param.is_lossy == 0)
        {
            EXPECT_LT(0, s_split); // [確認_正常系] - 失わせない場合は、一部だけを渡して戻した呼び出しがあること。
        }
        // [確認_正常系] - 失わせた場合は、失わせた DATA を再送したこと。
        EXPECT_LE(static_cast<int64_t>(s_lost.size()), s_resent);
        EXPECT_EQ(param.is_lossy != 0, !s_lost.empty()); // [確認_正常系] - param.is_lossy の指定どおりに失わせたこと。
    }

    // Cleanup
    (void)potr_service_close(handles[kSender]);
    (void)potr_service_close(handles[kReceiver]);
}

INSTANTIATE_TEST_SUITE_P(Types, porterSendRateLimitTest,
                         Values(RateLimitParam{"unicast", POTR_TYPE_UNICAST, 1, 0, 0},
                                RateLimitParam{"unicast_two_paths", POTR_TYPE_UNICAST, 2, 0, 0},
                                RateLimitParam{"unicast_with_loss", POTR_TYPE_UNICAST, 1, 1, 0},
                                RateLimitParam{"multicast", POTR_TYPE_MULTICAST, 1, 0, 0},
                                RateLimitParam{"multicast_with_loss", POTR_TYPE_MULTICAST, 1, 1, 0},
                                RateLimitParam{"broadcast", POTR_TYPE_BROADCAST, 1, 0, 0},
                                RateLimitParam{"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 1, 0, 0},
                                RateLimitParam{"unicast_bidir_with_loss", POTR_TYPE_UNICAST_BIDIR, 1, 1, 0},
                                RateLimitParam{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1, 0, 0},
                                RateLimitParam{"unicast_bidir_n1_with_loss", POTR_TYPE_UNICAST_BIDIR_N1, 1, 1, 0}),
                         [](const TestParamInfo<RateLimitParam> &param_info)
                         { return std::string(param_info.param.name); });
