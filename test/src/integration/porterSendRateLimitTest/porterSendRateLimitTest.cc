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
#include <porter_test_stations.h>
#include <porter_test_tcp_relay.h>
#include <porter_test_trace.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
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
 * 毎秒 4 Mbit は、2 マイクロ秒に 1 バイトである。
 */
constexpr uint64_t kSlowRate = 4000000U;
constexpr uint32_t kSlowMessages = 300U;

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
std::vector<uint32_t> s_received; /* 受信側に届いたメッセージの番号 */
std::vector<DataWrite> s_writes;  /* 送信側が渡した DATA */
station_tracker s_stations;       /* ソケットを持つ局 */
std::set<uint32_t> s_lost;        /* 失わせた DATA の通番 */
potr_peer_id s_peer = POTR_PEER_NA;
int64_t s_sender_connected = 0;   /* 送信側が受け取った、接続の通知の数 */
int64_t s_receiver_connected = 0; /* 受信側が受け取った、接続の通知の数 */
int64_t s_disconnected = 0;       /* 両方の局が受け取った、切断の通知の数 */
int64_t s_path_disconnected = 0;  /* 送信側が受け取った、経路の切断の通知の数 */
int64_t s_resent = 0;             /* 再送として渡した DATA の数 */
int64_t s_split = 0;              /* 一部だけを渡して戻した呼び出しの数 */
int64_t s_calls = 0;              /* 一括の送信の呼び出しの数 */
int64_t s_newest = -1;            /* 渡した DATA の、最も新しい通番 */
int s_is_lossy = 0;               /* 新しい DATA を 10 個に 1 個失わせるか */

void sender_callback(int64_t, potr_peer_id peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_peer = peer_id;
    s_sender_connected += (event == POTR_EVENT_CONNECTED) ? 1 : 0;
    s_disconnected += (event == POTR_EVENT_DISCONNECTED) ? 1 : 0;
    s_path_disconnected += (event == POTR_EVENT_PATH_DISCONNECTED) ? 1 : 0;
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

/* wire が DATA で始まるかを返し、通番を *seq に格納する。 */
bool is_data(const void *wire, size_t size, uint32_t *seq)
{
    return (packet_flags(wire, size, seq) & POTR_FLAG_DATA) != 0U;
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
    s_changed.notify_all();
}

/* 送信側が OS へ渡した DATA の長さの合計を返す。s_mutex を取得してから呼び出す。 */
uint64_t written_bytes()
{
    uint64_t total = 0U;

    for (const DataWrite &each : s_writes)
    {
        total += each.size;
    }

    return total;
}

int send_datagram(cplat_socket_watch *watch, const void *wire, size_t size, const cplat_ipv4_endpoint *endpoint,
                  size_t *sent, cplat_error *detail)
{
    uint32_t seq = 0U;
    const bool counts = (s_stations.station_of(watch) == kSender) && is_data(wire, size, &seq);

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

    if (s_stations.station_of(watch) != kSender)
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

/* TCP の書き込みを、700 バイトまでに区切って渡す。1 個のフレームの途中で切れるため、続きの書き込みが必ず起きる。 */
int send_stream(cplat_socket_watch *watch, const void *data, size_t size, size_t *sent, cplat_error *detail)
{
    static thread_local size_t s_rest = 0U; /* 書き込み中の DATA の、残りの長さ */
    uint32_t seq = 0U;

    if (s_stations.station_of(watch) != kSender || (s_rest == 0U && !is_data(data, size, &seq)))
    {
        return delegate_real_cplat_socket_watch_send(watch, data, size, sent, detail);
    }

    if (s_rest == 0U)
    {
        /* まとめ送りでは、同じ長さのフレームが続く。先頭の通番が新しくなければ、送り直しか、別の経路への複製である。 */
        std::lock_guard<std::mutex> lock(s_mutex);
        const int64_t last =
            static_cast<int64_t>(seq) + static_cast<int64_t>(size / (POTR_PACKET_HEADER_SIZE + kMaxPayload)) - 1;
        s_resent += (static_cast<int64_t>(seq) <= s_newest) ? 1 : 0;
        s_newest = (std::max)(s_newest, last);
    }

    const Clock::time_point before = Clock::now();
    const int result = delegate_real_cplat_socket_watch_send(watch, data, (std::min)(size, size_t{700}), sent, detail);
    if (result == CPLAT_OK)
    {
        s_rest = size - *sent;
        note_write(before, *sent, 0U);
        std::lock_guard<std::mutex> lock(s_mutex);
        s_split += (s_rest != 0U) ? 1 : 0;
    }

    return result;
}

/* 送る大きさに関わる条件。 */
constexpr int kPlain = 0;       /* 暗号化せず、2 局の max_payload をそろえる */
constexpr int kEncrypted = 1;   /* 事前共有鍵で暗号化する。認証タグの分だけ、1 件が 2 個のパケットに分かれる */
constexpr int kSmallerPeer = 2; /* 受信側の max_payload を 600 とする。送信側は、相手に合わせて小さく分ける */

/** 通信種別、経路の数、DATA を失わせるかの組です。 */
struct RateLimitParam
{
    const char *name;
    potr_type type;
    int n_path;
    int is_lossy;       /* 新しい DATA を 10 個に 1 個失わせ、再送させるか */
    int switches_group; /* 途中で経路 0 を切り、優先グループ 2 の経路 1 へ切り替えさせるか。TCP の 2 経路で使う */
    int sizing;         /* 送る大きさに関わる条件 (kPlain、kEncrypted、kSmallerPeer) */
    int _pad;
};

void PrintTo(const RateLimitParam &, std::ostream *);
void PrintTo(const RateLimitParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", n_path: " << p.n_path
        << ", is_lossy: " << p.is_lossy << ", switches_group: " << p.switches_group << ", sizing: " << p.sizing;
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

    if (param.sizing == kEncrypted)
    {
        sender.encrypt_enabled = 1;
        std::memset(sender.encrypt_key, 0x5A, sizeof(sender.encrypt_key));
    }

    receiver = sender;

    for (int i = 0; i < param.n_path && param.switches_group != 0; i++)
    {
        const std::string back = porter_test_tcp_relay::back_address(i);
        sender.path_group[i] = static_cast<uint8_t>(i + 1);
        receiver.path_group[i] = sender.path_group[i];
        receiver.dst_port = ports[0];
        cplat_strcpy(receiver.dst_addr[i], sizeof(receiver.dst_addr[i]), back.c_str());
    }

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

/* 経路 0 と経路 1 が、どちらも使える状態かを返す。 */
bool both_paths_alive(potr_context *handle)
{
    potr_context *ctx = nullptr;
    bool alive = false;

    if (potr_internal_handle_acquire(handle, &ctx) == POTR_OK)
    {
        (void)cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
        alive = (ctx->path_logical_alive[0] != 0 && ctx->path_logical_alive[1] != 0);
        cplat_local_lock_unlock(ctx->callback_mutex);
        potr_internal_handle_release(ctx);
    }

    return alive;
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
        s_lost.clear();
        s_peer = POTR_PEER_NA;
        s_sender_connected = 0;
        s_receiver_connected = 0;
        s_disconnected = 0;
        s_path_disconnected = 0;
        s_resent = 0;
        s_split = 0;
        s_calls = 0;
        s_newest = -1;
        s_is_lossy = GetParam().is_lossy;

        // [状態] - ソケットを開いた局を記録するように、mock_cplat の既定動作を設定する。
        s_stations.install(mock_cplat);

        // [状態] - cplat_socket_watch_sendto() から、送信側の DATA の時刻と長さを記録し、指定に従って失わせて実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto(_, _, _, _, _, _)).WillByDefault(send_datagram);

        // [状態] - cplat_socket_watch_sendto_multi() から、送信側では 2 回に 1 回を途中までで戻すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto_multi(_, _, _, _, _)).WillByDefault(send_datagrams);

        // [状態] - cplat_socket_watch_send() から、送信側の DATA の書き込みを 700 バイトまでに区切り、時刻と長さを記録するように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_send(_, _, _, _, _)).WillByDefault(send_stream);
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
    station_handles handles;
    std::vector<uint16_t> ports;
    std::vector<uint32_t> expected;
    const uint32_t messages = (param.is_lossy != 0) ? kSlowMessages : kFastMessages;

    // [状態] - 2 局が使うポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());

    /*
     * 失わせる場合は、200 ミリ秒の間に送る量 (約 120,000 バイト) を送信ウィンドウに保持できるように、最大の 256 とする。
     * 小さいと、NACK や再送が数十ミリ秒遅れただけで、求められた DATA が外れて切断になる。
     * 失わせない場合は、切り替えで送り直す数に合わせて 64 とする。
     */
    global.window_size = (param.is_lossy != 0) ? POTR_MAX_WINDOW_SIZE : 64;
    global.max_payload = kMaxPayload;
    global.max_message_size = kMaxPayload;
    global.send_queue_depth = 4096;
    global.udp_health_interval = porter_test_time_setting_ms(100U);
    global.udp_health_timeout = porter_test_time_setting_ms(10000U);
    global.tcp_health_interval = porter_test_time_setting_ms(100U);
    global.tcp_health_timeout = porter_test_time_setting_ms(10000U);
    global.close_timeout = porter_test_time_setting_ms(10000U);

    // [状態] - 送信側だけに、毎秒 200 Mbit (失わせる場合は 4 Mbit)、集中許容量 20,000 バイトの上限を設定する。
    make_services(param, ports, services[kSender], services[kReceiver]);

    // [状態] - param.switches_group が 1 の場合は、2 経路を中継役を通してつなぎ、経路 0 を優先グループ 1、経路 1 を 2 とする。
    porter_test_tcp_relay relay(ports[1], ports[0]);

    if (param.switches_group != 0)
    {
        ASSERT_TRUE(relay.start(0)); // [状態確認] - 経路 0 の中継を始められること。
        ASSERT_TRUE(relay.start(1)); // [状態確認] - 経路 1 の中継を始められること。
    }

    const bool is_server = (param.type == POTR_TYPE_UNICAST_BIDIR_N1);
    const potr_role roles[2] = {is_server ? POTR_ROLE_RECEIVER : POTR_ROLE_SENDER,
                                is_server ? POTR_ROLE_SENDER : POTR_ROLE_RECEIVER};
    potr_recv_fn const callbacks[2] = {is_oneway(param.type) ? nullptr : sender_callback, receiver_callback};

    /* 多対一ではサーバーである送信側を、ほかでは受信側を先に開く。 */
    for (const int station : {is_server ? kSender : kReceiver, is_server ? kReceiver : kSender})
    {
        s_stations.set_opening(station);

        // [状態] - param.sizing が kSmallerPeer の場合は、受信側だけ max_payload を 600 とする。
        global.max_payload = (param.sizing == kSmallerPeer && station == kReceiver) ? 600U : kMaxPayload;

        // [状態確認] - 2 局の potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&global, &services[station], roles[station], 0U, nullptr, 0U, nullptr, 0U,
                                             callbacks[station], &handles.values[station], nullptr));
    }

    // [状態確認] - 受信側と、双方向の通信種別では送信側も、接続の通知を受けること。
    ASSERT_TRUE(
        wait_for([&param] { return s_receiver_connected > 0 && (is_oneway(param.type) || s_sender_connected > 0); }));

    if (param.switches_group != 0)
    {
        // [状態] - 送信側の 2 経路が、どちらも使える状態になるまで、最長 10 秒待つ。
        for (int i = 0; i < 1000 && !both_paths_alive(handles.values[kSender]); i++)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        // [状態確認] - both_paths_alive() の戻り値が true であること。
        ASSERT_TRUE(both_paths_alive(handles.values[kSender]));
    }

    const potr_peer_id peer = is_server ? s_peer : POTR_PEER_NA;

    // Pre-Assert

    // Act
    for (uint32_t i = 0U; i < messages; i++)
    {
        std::vector<uint8_t> message(kMessageSize);

        std::memcpy(message.data(), &i, sizeof(i));
        expected.push_back(i);

        if (param.switches_group != 0 && i == messages / 4U)
        {
            /* 途中の機器に残って失われる分をなくすため、それまでの分が届いてから切る。 */
            (void)wait_for([i] { return s_received.size() >= i; });
            relay.cut(0); // [手順] - param.switches_group が 1 の場合は、4 分の 1 が届いた時点で経路 0 を切る。

            /* 切断に気付く前に書き込みが失敗したメッセージは、従来どおり失われる。気付いてから、残りを送る。 */
            (void)wait_for([] { return s_path_disconnected > 0; });
        }

        // [手順] - 1 件で 1 個のパケットを満たすメッセージを 2,000 件 (失わせる場合は 300 件) 送る。相手が送出を止めている間は、1 ミリ秒ごとに送り直す。
        int result = potr_service_send(handles.values[kSender], peer, message.data(), message.size(), 0, nullptr);

        /* 最初の 1 件は、TCP の送信側が接続を処理し終える前に当たることがあるため、切断も送り直す。 */
        for (int n = 0; (result == POTR_ERR_FULL || (i == 0U && result == POTR_ERR_DISCONNECTED)) && n < 10000; n++)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            result = potr_service_send(handles.values[kSender], peer, message.data(), message.size(), 0, nullptr);
        }

        ASSERT_EQ(POTR_OK, result); // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
    }

    const uint64_t used_paths = (param.switches_group != 0) ? 1U : static_cast<uint64_t>(param.n_path);
    const uint64_t expected_bytes =
        static_cast<uint64_t>(messages) * used_paths * (POTR_PACKET_HEADER_SIZE + kMaxPayload);

    /* 書き込みは、戻った後に数える。2 経路では、片方の経路ですべて届いた後に、もう片方の経路の書き込みが残る場合もある。 */
    // [手順] - すべて届き、messages 件を、同時に使う経路の数だけ送る量が渡されるまで待つ。
    (void)wait_for([&messages, &expected_bytes]
                   { return s_received.size() >= messages && written_bytes() >= expected_bytes; });

    // Assert
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        const uint64_t total = written_bytes();
        ASSERT_FALSE(s_writes.empty()); // [状態確認] - s_writes.empty() の戻り値が false であること。
        const auto elapsed_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(s_writes.back().after - s_writes.front().before)
                .count();
        std::cout << "rate " << services[kSender].send_rate_limit << ": wrote " << total << " bytes in " << elapsed_ms
                  << " ms, " << s_writes.size() << " writes, " << s_split << " split, " << s_lost.size() << " lost, "
                  << s_resent << " resent" << std::endl;
        const auto mismatch = std::mismatch(expected.begin(), expected.end(), s_received.begin(), s_received.end());
        if (mismatch.first != expected.end())
        {
            std::cout << "received " << s_received.size() << ", first missing " << *mismatch.first << std::endl;
        }

        EXPECT_EQ(expected, s_received); // [確認_正常系] - messages 件が、送った順にすべて届くこと。
        EXPECT_EQ(0, s_disconnected);    // [確認_正常系] - 切断を通知しないこと。

        // [確認_正常系] - 渡した量が、messages 件を、同時に使う経路の数だけ送る量以上であること。(数え漏れがないことの確認)
        EXPECT_LE(expected_bytes, total);

        // [確認_正常系] - 上限の式を超えた区間の数が 0 であること。
        EXPECT_EQ(0U, count_violations(s_writes, services[kSender].send_rate_limit));

        if (param.is_lossy == 0)
        {
            EXPECT_LT(0, s_split); // [確認_正常系] - 失わせない場合は、一部だけを渡して戻した呼び出しがあること。
        }

        // [確認_正常系] - 失わせた場合は、失わせた DATA を再送したこと。
        EXPECT_LE(static_cast<int64_t>(s_lost.size()), s_resent);

        if (param.switches_group != 0)
        {
            // [確認_正常系] - 切り替えた場合は、保持していた 64 個の DATA を、集中許容量を超えて送り直したこと。
            EXPECT_LT(static_cast<int64_t>(kBurstSize / (POTR_PACKET_HEADER_SIZE + kMaxPayload)), s_resent);
        }

        EXPECT_EQ(param.is_lossy != 0, !s_lost.empty()); // [確認_正常系] - param.is_lossy の指定どおりに失わせたこと。
    }

    // Cleanup
    (void)handles.close(kSender); // [手順] - 中継役を止める前に、2 局を閉じる。
    (void)handles.close(kReceiver);
}

INSTANTIATE_TEST_SUITE_P(
    Types, porterSendRateLimitTest,
    Values(RateLimitParam{"unicast", POTR_TYPE_UNICAST, 1, 0, 0, kPlain, 0},
           RateLimitParam{"unicast_two_paths", POTR_TYPE_UNICAST, 2, 0, 0, kPlain, 0},
           RateLimitParam{"unicast_with_loss", POTR_TYPE_UNICAST, 1, 1, 0, kPlain, 0},
           RateLimitParam{"multicast", POTR_TYPE_MULTICAST, 1, 0, 0, kPlain, 0},
           RateLimitParam{"multicast_with_loss", POTR_TYPE_MULTICAST, 1, 1, 0, kPlain, 0},
           RateLimitParam{"broadcast", POTR_TYPE_BROADCAST, 1, 0, 0, kPlain, 0},
           RateLimitParam{"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 1, 0, 0, kPlain, 0},
           RateLimitParam{"unicast_bidir_with_loss", POTR_TYPE_UNICAST_BIDIR, 1, 1, 0, kPlain, 0},
           RateLimitParam{"unicast_bidir_encrypted", POTR_TYPE_UNICAST_BIDIR, 1, 1, 0, kEncrypted, 0},
           RateLimitParam{"unicast_bidir_smaller_peer", POTR_TYPE_UNICAST_BIDIR, 1, 1, 0, kSmallerPeer, 0},
           RateLimitParam{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1, 0, 0, kPlain, 0},
           RateLimitParam{"unicast_bidir_n1_with_loss", POTR_TYPE_UNICAST_BIDIR_N1, 1, 1, 0, kPlain, 0},
           RateLimitParam{"tcp", POTR_TYPE_TCP, 1, 0, 0, kPlain, 0},
           RateLimitParam{"tcp_two_paths", POTR_TYPE_TCP, 2, 0, 0, kPlain, 0},
           RateLimitParam{"tcp_bidir_group_switch", POTR_TYPE_TCP_BIDIR, 2, 0, 1, kPlain, 0},
           RateLimitParam{"tcp_bidir", POTR_TYPE_TCP_BIDIR, 1, 0, 0, kPlain, 0}),
    [](const TestParamInfo<RateLimitParam> &param_info) { return std::string(param_info.param.name); });
