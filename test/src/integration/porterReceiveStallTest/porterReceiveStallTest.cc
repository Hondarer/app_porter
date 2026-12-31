/**
 *******************************************************************************
 *  @file           porterReceiveStallTest.cc
 *  @brief          受信スレッドが監視の期限より長く止まっても切断しないことを、実ソケットで確かめる結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/27
 *  @version        1.0.0
 *
 *  1 つのプロセスで、DATA を送る局 (kSender)、受け取る局 (kReceiver)、DATA を送らない局 (kIdle) を開きます。\n
 *  kReceiver の受信スレッドは、読むパケットがない時点で 1 回だけ止め、その間に届いたパケットを残したまま動かします。\n
 *  2 経路の TCP では、片方の経路の受信だけを切断の通知まで止め、終了した後に残ったパケットを処理させます。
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
#include <porter_test_clock.h>
#include <porter_test_helper.h>
#include <porter_test_stations.h>
#include <porter_test_trace.h>
#include <porter/protocol/packet.h>
#include <cplat/base/macro.h>
#include <cplat/clock/timespan.h>
#include <cplat/crt/string.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

namespace
{

using Clock = std::chrono::steady_clock;

constexpr int kIdle = 2; /* DATA を送らない局の番号 */
constexpr int kStationCount = 3;
constexpr int64_t kIntervalMs = 100;         /* 監視の間隔 */
constexpr int64_t kTimeoutMs = 1000;         /* 監視の期限 */
constexpr int64_t kSteppedTimeoutMs = 30000; /* テストが時計を進める場合の監視の期限 */
constexpr int64_t kBeforeDeadlineMs = 20000; /* 期限の前まで時計を進める幅 */
constexpr int64_t kPastDeadlineMs = 15000;   /* 続けて期限の後まで時計を進める幅 */

/* 時計を進める前ごとに送る DATA の数。止めている間の DATA が、受信バッファーに収まる数とする。 */
constexpr size_t kSendCount = 20U;
constexpr int64_t kWaitMs = 10000; /* 通知を待つ上限 */

/* 各局の経路ごとの IPv4 アドレス。GROUP 以外は、すべての局が kSender と同じアドレスを使う。 */
const char *const kAddresses[kStationCount][2] = {
    {"127.0.0.1", "127.0.0.2"}, {"127.0.0.3", "127.0.0.4"}, {"127.0.0.5", "127.0.0.6"}};

/** 1 つの局が受けた通知です。 */
struct StationLog
{
    std::vector<std::string> data; /* 通知されたデータ */
    potr_peer_id peer;             /* 最後に接続した相手 */
    int64_t connected;             /* 接続の通知の数 */
    int64_t disconnected;          /* 切断の通知の数 */
    int64_t path_connected;        /* 経路の接続の通知の数 */
    int64_t path_disconnected;     /* 経路の断の通知の数 */
};

std::mutex s_mutex;
std::condition_variable s_changed;
StationLog s_logs[kStationCount];
station_tracker s_stations;
int s_is_stall_requested = 0;                 /* 次に、読むパケットがない時点で、kReceiver の受信スレッドを止めるか */
int s_is_stalled = 0;                         /* 止めたか */
int s_is_stall_released = 0;                  /* 止めた受信スレッドを動かすか */
int64_t s_pings_sent[kStationCount] = {};     /* 局ごとの、渡した PING の数 */
int s_cut_station = -1;                       /* 渡すパケットをすべて失わせる局。-1 はなし。 */
Clock::time_point s_last_sent[kStationCount]; /* 局ごとの、失わせずに最後に渡したパケットの時刻 */
int64_t s_endings = 0;                        /* kReceiver 以外の局が渡した REJECT と FIN の数 */
Clock::time_point s_disconnected_at;          /* kReceiver への、最初の切断の通知の時刻 */
int s_is_second_path_held = 0;                /* TCP で、同じ DATA を後から読む経路の受信を、切断の通知まで止めるか */
int s_is_holding = 0;                         /* 後から読む経路の受信を止め始めたか */
cplat_socket s_first_path = CPLAT_INVALID_SOCKET; /* 同じ DATA を先に読んだ経路のソケット */
int s_ping_count = 0;              /* 後から読む経路を止めた後に、先に読んだ経路で kReceiver が読んだ PING の数 */
int s_is_second_path_finished = 0; /* 後から読む経路が、残したパケットを処理して FIN を読んだか */
int s_is_fin_matched = 0;          /* TCP で、両方の局が FIN を読むまで、FIN の処理を止めるか */
unsigned s_fin_readers = 0;        /* FIN を読んだ局のビット */

template <int Station> void record_event(int64_t, potr_peer_id peer, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    StationLog &log = s_logs[Station];

    if (event == POTR_EVENT_CONNECTED)
    {
        log.connected++;
        log.peer = peer;
    }

    if (event == POTR_EVENT_DISCONNECTED)
    {
        if constexpr (Station == kReceiver)
        {
            if (log.disconnected == 0)
            {
                s_disconnected_at = Clock::now();
            }
        }

        log.disconnected++;
    }

    log.path_connected += (event == POTR_EVENT_PATH_CONNECTED) ? 1 : 0;
    log.path_disconnected += (event == POTR_EVENT_PATH_DISCONNECTED) ? 1 : 0;

    if (event == POTR_EVENT_DATA)
    {
        log.data.emplace_back(static_cast<const char *>(data), size);
    }

    s_changed.notify_all();
}

const potr_recv_fn kCallbacks[kStationCount] = {record_event<kSender>, record_event<kReceiver>, record_event<kIdle>};

bool wait_for(const std::function<bool()> &condition, int64_t timeout_ms)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::milliseconds(timeout_ms), condition);
}

/* s_cut_station が渡すパケットを失わせるかを決める。失わせない場合は、渡した時刻と種別を記録する。pings は、渡す PING の数である。 */
bool should_cut(const cplat_socket_watch *watch, uint32_t flags, int64_t pings)
{
    const int station = s_stations.station_of(watch);
    std::lock_guard<std::mutex> lock(s_mutex);

    if (s_cut_station >= 0 && station == s_cut_station)
    {
        return true;
    }

    if (station >= 0)
    {
        s_last_sent[station] = Clock::now();
        s_pings_sent[station] += pings;
        s_changed.notify_all();
    }

    if (station == kSender || station == kIdle)
    {
        s_endings += ((flags & (POTR_FLAG_REJECT | POTR_FLAG_FIN)) != 0U) ? 1 : 0;
    }

    return false;
}

int send_datagram(cplat_socket_watch *watch, const void *wire, size_t size, const cplat_ipv4_endpoint *endpoint,
                  size_t *sent, cplat_error *detail)
{
    uint32_t seq = 0U;
    const uint32_t flags = packet_flags(wire, size, &seq);

    if (should_cut(watch, flags, ((flags & POTR_FLAG_PING) != 0U) ? 1 : 0))
    {
        *sent = size;
        return CPLAT_OK;
    }

    return delegate_real_cplat_socket_watch_sendto(watch, wire, size, endpoint, sent, detail);
}

int send_datagrams(cplat_socket_watch *watch, const cplat_socket_datagram *datagrams, size_t count, size_t *sent_count,
                   cplat_error *detail)
{
    uint32_t flags = 0U;
    uint32_t seq = 0U;
    int64_t pings = 0;

    for (size_t i = 0U; i < count; i++)
    {
        const uint32_t each = packet_flags(datagrams[i].buf, datagrams[i].size, &seq);

        flags |= each;
        pings += ((each & POTR_FLAG_PING) != 0U) ? 1 : 0;
    }

    if (should_cut(watch, flags, pings))
    {
        *sent_count = count;
        return CPLAT_OK;
    }

    return delegate_real_cplat_socket_watch_sendto_multi(watch, datagrams, count, sent_count, detail);
}

/* 止める指定がある場合に、読むパケットがなかった kReceiver の受信スレッドを、待ちが時間切れになった直後に、s_is_stall_released まで止める。 */
int wait_readable(cplat_socket_watch *const *watches, size_t count, cplat_socket_wait_cancel *cancel,
                  cplat_timespan timeout, unsigned char *ready, cplat_error *detail)
{
    const bool is_receiver = s_stations.station_of(watches[0]) == kReceiver;
    bool is_requested = false;

    if (is_receiver)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        is_requested = s_is_stall_requested != 0;
    }

    const int result = delegate_real_cplat_socket_watch_wait_readable_multi(
        watches, count, cancel, is_requested ? cplat_timespan_zero() : timeout, ready, detail);
    if (!is_requested || result != CPLAT_ERR_TIMEOUT)
    {
        return result;
    }

    std::unique_lock<std::mutex> lock(s_mutex);
    s_is_stall_requested = 0;
    s_is_stalled = 1;
    s_changed.notify_all();
    (void)s_changed.wait_for(lock, std::chrono::seconds(60), [] { return s_is_stall_released != 0; });

    return result;
}

/*
 * TCP の受信を、指定に従って止める。
 * s_is_second_path_held では、kReceiver が 2 つ目の経路で DATA を読んだ直後に、切断の通知があるまで止める。
 * s_is_fin_matched では、FIN を読んだ局を、もう片方の局も FIN を読むまで止める。どちらの局も FIN_ACK を待つ状態になる。
 * さらに、kReceiver の先に読んだ経路の FIN_ACK と、kSender のすべての経路の FIN_ACK を、kReceiver の 2 つ目の経路が FIN を読むまで止める。
 * どちらの局も閉じ終える前に、2 つ目の経路に残した DATA と PING が処理される。
 * kSender を止めずに先に閉じると、未読のデータが残る経路はリセットされる。Windows では、リセットを受けた側の未読のデータも失われ、
 * kReceiver の 2 つ目の経路が FIN を読めないことがある。
 * see: https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-closesocket
 */
int receive_stream(cplat_socket sock, void *buf, size_t size, size_t *received, cplat_error *detail)
{
    constexpr std::chrono::seconds kLimit(10);
    const int result = delegate_real_cplat_socket_recv(sock, buf, size, received, detail);
    const int station = s_stations.station_of_socket(sock);
    uint16_t wire_flags = 0U;

    /* パケットの種別は、パケットの先頭を読む呼び出しで分かる。 */
    if (result != CPLAT_OK || size != POTR_PACKET_VERSION_PREFIX_SIZE || *received != size || station < 0)
    {
        return result;
    }

    std::memcpy(&wire_flags, static_cast<const uint8_t *>(buf) + POTR_PKT_OFF_FLAGS, sizeof(wire_flags));
    const uint32_t flags = cplat_ntoh16(wire_flags);
    std::unique_lock<std::mutex> lock(s_mutex);

    if (s_is_holding != 0 && station == kReceiver && s_first_path == sock && (flags & POTR_FLAG_PING) != 0U)
    {
        s_ping_count++;
        s_changed.notify_all();
    }

    if (s_is_holding != 0 && station == kReceiver && s_first_path != sock && (flags & POTR_FLAG_FIN) != 0U)
    {
        s_is_second_path_finished = 1;
        s_changed.notify_all();
    }

    if (s_is_second_path_held != 0 && station == kReceiver && (flags & POTR_FLAG_DATA) != 0U)
    {
        if (s_first_path == CPLAT_INVALID_SOCKET)
        {
            s_first_path = sock;
        }

        if (s_first_path != sock)
        {
            s_is_holding = 1;
            s_changed.notify_all();
            (void)s_changed.wait_for(lock, kLimit, [] { return s_logs[kReceiver].disconnected > 0; });
        }
    }

    if (s_is_fin_matched != 0 && (station == kSender || s_first_path == sock) && (flags & POTR_FLAG_FIN_ACK) != 0U)
    {
        (void)s_changed.wait_for(lock, kLimit, [] { return s_is_second_path_finished != 0; });
    }

    if (s_is_fin_matched != 0 && (flags & POTR_FLAG_FIN) != 0U)
    {
        s_fin_readers |= 1U << static_cast<unsigned>(station);
        s_changed.notify_all();
        (void)s_changed.wait_for(lock, kLimit, [] { return s_fin_readers == 3U; });
    }

    return result;
}

/* GROUP の局が、kAddresses のアドレスを自局のものとして使えるようにする。 */
int list_addresses(uint32_t *addresses, size_t capacity, size_t *count)
{
    constexpr size_t kCount = kStationCount * 2U;

    *count = kCount;

    if (addresses == nullptr)
    {
        return CPLAT_OK;
    }

    if (capacity < kCount)
    {
        return CPLAT_ERR_BUFFER_TOO_SMALL;
    }

    for (size_t i = 0U; i < kCount; i++)
    {
        (void)cplat_ipv4_parse(kAddresses[i / 2U][i % 2U], &addresses[i]);
    }

    return CPLAT_OK;
}

/** 通信の保護の方法です。 */
enum class Protection
{
    kNone,       /**< 暗号化なし。 */
    kSharedKey,  /**< 事前共有鍵。 */
    kCertificate /**< 証明書方式。 */
};

/** 局の通信種別と役割です。 */
struct StationType
{
    potr_type type;
    potr_role role;
};

/** 局の構成です。 */
struct StallParam
{
    const char *name;
    StationType stations[2]; /**< kSender と kReceiver の通信種別と役割。 */
    int path_count;
    int has_idle; /**< DATA を送らない局も開くか。 */
    Protection protection;
    int _pad;
};

void PrintTo(const StallParam &, std::ostream *);
void PrintTo(const StallParam &param, std::ostream *os)
{
    *os << param.name << ", path_count: " << param.path_count << ", has_idle: " << param.has_idle;
}

constexpr StationType sender_of(potr_type type)
{
    return StationType{type, POTR_ROLE_SENDER};
}

constexpr StationType receiver_of(potr_type type)
{
    return StationType{type, POTR_ROLE_RECEIVER};
}

constexpr StationType kMember = {POTR_TYPE_UNICAST_RAW_GROUP, POTR_ROLE_MEMBER};

const StallParam kStallParams[] = {
    {"unicast", {sender_of(POTR_TYPE_UNICAST), receiver_of(POTR_TYPE_UNICAST)}, 1, 0, Protection::kNone, 0},
    {"unicast_two_paths", {sender_of(POTR_TYPE_UNICAST), receiver_of(POTR_TYPE_UNICAST)}, 2, 0, Protection::kNone, 0},
    {"unicast_two_paths_shared_key",
     {sender_of(POTR_TYPE_UNICAST), receiver_of(POTR_TYPE_UNICAST)},
     2,
     0,
     Protection::kSharedKey,
     0},
    {"multicast", {sender_of(POTR_TYPE_MULTICAST), receiver_of(POTR_TYPE_MULTICAST)}, 1, 0, Protection::kNone, 0},
    {"broadcast", {sender_of(POTR_TYPE_BROADCAST), receiver_of(POTR_TYPE_BROADCAST)}, 1, 0, Protection::kNone, 0},
    {"unicast_raw_two_paths",
     {sender_of(POTR_TYPE_UNICAST_RAW), receiver_of(POTR_TYPE_UNICAST_RAW)},
     2,
     0,
     Protection::kNone,
     0},
    {"multicast_raw",
     {sender_of(POTR_TYPE_MULTICAST_RAW), receiver_of(POTR_TYPE_MULTICAST_RAW)},
     1,
     0,
     Protection::kNone,
     0},
    {"broadcast_raw",
     {sender_of(POTR_TYPE_BROADCAST_RAW), receiver_of(POTR_TYPE_BROADCAST_RAW)},
     1,
     0,
     Protection::kNone,
     0},
    {"bidir_to_receiver",
     {sender_of(POTR_TYPE_UNICAST_BIDIR), receiver_of(POTR_TYPE_UNICAST_BIDIR)},
     1,
     0,
     Protection::kNone,
     0},
    {"bidir_to_receiver_certificate",
     {sender_of(POTR_TYPE_UNICAST_BIDIR), receiver_of(POTR_TYPE_UNICAST_BIDIR)},
     1,
     0,
     Protection::kCertificate,
     0},
    {"bidir_to_receiver_two_paths",
     {sender_of(POTR_TYPE_UNICAST_BIDIR), receiver_of(POTR_TYPE_UNICAST_BIDIR)},
     2,
     0,
     Protection::kNone,
     0},
    {"bidir_to_sender",
     {receiver_of(POTR_TYPE_UNICAST_BIDIR), sender_of(POTR_TYPE_UNICAST_BIDIR)},
     1,
     0,
     Protection::kSharedKey,
     0},
    {"n1_to_server_with_idle",
     {sender_of(POTR_TYPE_UNICAST_BIDIR), receiver_of(POTR_TYPE_UNICAST_BIDIR_N1)},
     1,
     1,
     Protection::kNone,
     0},
    {"n1_to_server_with_idle_shared_key",
     {sender_of(POTR_TYPE_UNICAST_BIDIR), receiver_of(POTR_TYPE_UNICAST_BIDIR_N1)},
     1,
     1,
     Protection::kSharedKey,
     0},
    {"n1_to_client",
     {receiver_of(POTR_TYPE_UNICAST_BIDIR_N1), sender_of(POTR_TYPE_UNICAST_BIDIR)},
     1,
     0,
     Protection::kNone,
     0},
    {"raw_group_with_idle", {kMember, kMember}, 1, 1, Protection::kNone, 0},
    {"raw_group_with_idle_two_paths_shared_key", {kMember, kMember}, 2, 1, Protection::kSharedKey, 0},
};

std::string stall_name(const TestParamInfo<StallParam> &param_info)
{
    return param_info.param.name;
}

} // namespace

/** 構成に従って局を開き、kReceiver が接続するまで待つ土台です。 */
class porterReceiveStallTest : public TestWithParam<StallParam>
{
  protected:
    // [サブ手順 名前=porterReceiveStallTest.SetUp]
    void SetUp() override
    {
        {
            std::lock_guard<std::mutex> lock(s_mutex);

            for (StationLog &log : s_logs)
            {
                log = StationLog{};
            }

            s_is_stall_requested = 0;
            s_is_stalled = 0;
            s_is_stall_released = 0;
            s_cut_station = -1;
            s_endings = 0;
            s_is_second_path_held = 0;
            s_is_holding = 0;
            s_first_path = CPLAT_INVALID_SOCKET;
            s_ping_count = 0;
            s_is_second_path_finished = 0;
            s_is_fin_matched = 0;
            s_fin_readers = 0U;
        }

        // [状態] - ソケットを開いた局を記録するように、mock_cplat の既定動作を設定する。
        s_stations.install(mock_cplat);

        // [状態] - cplat_socket_watch_sendto() から、指定した局のパケットを失わせ、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto(_, _, _, _, _, _)).WillByDefault(send_datagram);

        // [状態] - cplat_socket_watch_sendto_multi() から、同じ規則でパケットを失わせ、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto_multi(_, _, _, _, _)).WillByDefault(send_datagrams);

        // [状態] - cplat_socket_watch_wait_readable_multi() から、指定に従って kReceiver を止めた後に、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _)).WillByDefault(wait_readable);

        // [状態] - cplat_socket_recv() から、指定に従って TCP の受信を止めた後に、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_recv(_, _, _, _, _)).WillByDefault(receive_stream);

        // [状態] - cplat_net_local_ipv4_addresses() から、3 つの局のアドレスを設定して CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _)).WillByDefault(list_addresses);
        porter_test_init_global_time_settings(global);
        global.window_size = 128U;
        global.max_payload = 1000U;
        global.max_message_size = 1000U;
        global.send_queue_depth = 1024U;
        global.udp_health_interval = porter_test_time_setting_ms(static_cast<uint64_t>(kIntervalMs));
        global.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kTimeoutMs));
        global.tcp_health_interval = porter_test_time_setting_ms(static_cast<uint64_t>(kIntervalMs));
        global.tcp_health_timeout = porter_test_time_setting_ms(10000U);
        global.close_timeout = porter_test_time_setting_ms(30000U);

        // [状態] - 局が使うポートを allocateTestPorts() で 3 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(3U, ports));

        // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterReceiveStallTest.TearDown]
    void TearDown() override
    {
        for (potr_context *&handle : handles)
        {
            if (handle != nullptr)
            {
                (void)potr_service_close(handle);
                handle = nullptr;
            }
        }
    }
    // [サブ手順終了]

    static bool is_group()
    {
        return GetParam().stations[kSender].type == POTR_TYPE_UNICAST_RAW_GROUP;
    }

    static bool is_tcp(potr_type type)
    {
        return type == POTR_TYPE_TCP || type == POTR_TYPE_TCP_BIDIR;
    }

    // [サブ手順 名前=porterReceiveStallTest.openStation]
    // 構成に従って、station の局を開く。
    void openStation(int station)
    {
        const StallParam &param = GetParam();

        /* kIdle は、kSender と同じ通信種別と役割で開く。 */
        const StationType own = param.stations[(station == kReceiver) ? kReceiver : kSender];
        potr_service_def service = {};
        potr_member_def members[kStationCount] = {};

        porter_test_init_service_time_settings(service);
        service.service_id = 7701;
        service.type = own.type;
        service.ttl = 1U;

        if (is_group())
        {
            for (int i = 0; i < kStationCount; i++)
            {
                members[i].member_id = static_cast<uint32_t>(i) + 1U;

                for (int path = 0; path < param.path_count; path++)
                {
                    members[i].addr[path] = kAddresses[i][path];
                }
            }

            service.port = ports[0];
            service.members = members;
            service.member_count = CPLAT_COUNTOF(members);
        }
        else
        {
            service.dst_port = ports[0];

            for (int path = 0; path < param.path_count; path++)
            {
                cplat_strcpy(service.src_addr[path], sizeof(service.src_addr[path]), kAddresses[kSender][path]);
                cplat_strcpy(service.dst_addr[path], sizeof(service.dst_addr[path]), kAddresses[kSender][path]);
            }
        }

        if (own.type == POTR_TYPE_UNICAST_BIDIR_N1)
        {
            service.max_peers = 4U;
        }
        else if (!is_group() && !is_tcp(own.type))
        {
            /* 証明書方式の一対多では、受信者が鍵の確立を始める先を、送信者のポートで決める。 */
            service.src_port = ports[(station == kIdle) ? 2U : 1U];
        }

        if (own.type == POTR_TYPE_MULTICAST || own.type == POTR_TYPE_MULTICAST_RAW)
        {
            cplat_strcpy(service.multicast_group, sizeof(service.multicast_group), "239.255.86.84");
        }

        if (own.type == POTR_TYPE_BROADCAST || own.type == POTR_TYPE_BROADCAST_RAW)
        {
            cplat_strcpy(service.broadcast_addr, sizeof(service.broadcast_addr), "127.255.255.255");
            service.dst_addr[0][0] = '\0';
        }

        /* potr_service_open() の中だけで参照されるため、文字列の実体はこの関数の中に置く。 */
        const std::string identity = (own.role == POTR_ROLE_SENDER) ? "client" : "server";
        const std::string directory = findWorkspaceRoot() + "/app/porter/test/src/libporter/potrAuthTest/data/";
        const std::string cert_file = directory + identity + ".pem";
        const std::string key_file = directory + identity + "-key.pem";
        const std::string ca_file = directory + "ca.pem";
        const char *const peer_names[] = {"porter.test", "urn:porter:peer"};

        if (param.protection != Protection::kNone)
        {
            service.encrypt_enabled = 1;
        }

        if (param.protection == Protection::kSharedKey)
        {
            std::memset(service.encrypt_key, 0x5A, sizeof(service.encrypt_key));
        }

        if (param.protection == Protection::kCertificate)
        {
            service.auth = POTR_AUTH_CERT;
            service.cert_file = cert_file.c_str();
            service.key_file = key_file.c_str();
            service.ca_file = ca_file.c_str();
            service.peer_names = peer_names;
            service.peer_name_count = CPLAT_COUNTOF(peer_names);
        }

        s_stations.set_opening(station);

        // [状態] - 構成の通信種別と保護の方法で、局を開く。
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK,
                  potr_service_open(&global, &service, own.role, is_group() ? static_cast<uint32_t>(station) + 1U : 0U,
                                    nullptr, 0U, nullptr, 0U, isSendingOnly(own) ? nullptr : kCallbacks[station],
                                    &handles[station], nullptr));
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterReceiveStallTest.connect]
    // 構成のすべての局を開き、kReceiver がすべての相手と接続し、最初のデータを受け取るまで待つ。
    void connect()
    {
        // [サブ手順参照 名前=porterReceiveStallTest.openStation]
        // [状態確認] - openStation() で致命的な失敗が発生しないこと。
        ASSERT_NO_FATAL_FAILURE(openStation(kReceiver));

        // [サブ手順参照 名前=porterReceiveStallTest.openStation]
        // [状態確認] - openStation() で致命的な失敗が発生しないこと。
        ASSERT_NO_FATAL_FAILURE(openStation(kSender));

        if (GetParam().has_idle != 0)
        {
            // [サブ手順参照 名前=porterReceiveStallTest.openStation]
            // [状態確認] - openStation() で致命的な失敗が発生しないこと。
            ASSERT_NO_FATAL_FAILURE(openStation(kIdle));
        }

        const int64_t peers = 1 + GetParam().has_idle;
        const Clock::time_point limit = Clock::now() + std::chrono::seconds(15);
        bool is_ready = false;
        while (!is_ready && Clock::now() < limit)
        {
            (void)send("ready");
            is_ready = wait_for(
                [peers] { return !s_logs[kReceiver].data.empty() && s_logs[kReceiver].connected >= peers; }, 20);
        }

        // [状態] - "ready" を 20 ミリ秒ごとに送り、すべての相手との接続を待つ。
        // [状態確認] - 15 秒以内に、すべての相手と接続し、"ready" が届くこと。
        ASSERT_TRUE(is_ready);

        // [状態] - "connected" を 1 個送る。送った順に届くため、これが届いた時点で、先に送った "ready" はすべて届いている。
        // [状態確認] - 送信の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, send("connected"));

        // [状態確認] - kReceiver に "connected" が届き、すべての経路の接続が通知されること。
        ASSERT_TRUE(wait_for(
            []
            {
                return s_logs[kReceiver].data.back() == "connected" &&
                       s_logs[kReceiver].path_connected >= GetParam().path_count * (1 + GetParam().has_idle);
            },
            kWaitMs));
        std::lock_guard<std::mutex> lock(s_mutex);
        s_logs[kReceiver].data.clear(); // [状態] - ここまでに届いたデータの記録を消す。
        s_logs[kReceiver].path_disconnected = 0;
    }
    // [サブ手順終了]

    /*
     * 時計を進め、PING を渡すすべての局が、進めた後の PING を、すべての相手と経路へ 2 回ずつ渡すまで待つ。
     * 監視の期限は、PING を処理するたびに延びるため、進める幅の合計が監視の期限を超えても切れない。
     */
    bool advanceWithPings(int64_t milliseconds)
    {
        const StallParam &param = GetParam();
        const bool is_both = is_group() || !isSendingOnly(param.stations[kSender]);
        const int64_t rounds = 2 * param.path_count * (1 + param.has_idle);
        int64_t before[kStationCount] = {};

        clock.advance(milliseconds);

        {
            std::lock_guard<std::mutex> lock(s_mutex);

            for (int i = 0; i < kStationCount; i++)
            {
                before[i] = s_pings_sent[i];
            }
        }

        return wait_for(
            [&]
            {
                return s_pings_sent[kSender] >= before[kSender] + rounds &&
                       (!is_both || s_pings_sent[kReceiver] >= before[kReceiver] + rounds) &&
                       (param.has_idle == 0 || s_pings_sent[kIdle] >= before[kIdle] + rounds);
            },
            kWaitMs);
    }

    /* porter が読む時計の時刻を、ミリ秒で返す。 */
    static int64_t clock_ms()
    {
        cplat_monotonic_time now = {};
        (void)cplat_monotonic_time_now(&now);

        return now.tv_sec * 1000 + now.tv_nsec / 1000000;
    }

    static bool isSendingOnly(const StationType &station)
    {
        return station.role == POTR_ROLE_SENDER && station.type != POTR_TYPE_UNICAST_BIDIR &&
               station.type != POTR_TYPE_TCP_BIDIR;
    }

    int send(const std::string &text, int flags = 0)
    {
        const bool is_to_all = is_group() || GetParam().stations[kSender].type == POTR_TYPE_UNICAST_BIDIR_N1;

        return potr_service_send(handles[kSender], is_to_all ? POTR_PEER_ALL : POTR_PEER_NA, text.data(), text.size(),
                                 flags, nullptr);
    }

    /* mock_cplat より先に局を閉じるため、TearDown() で閉じる。 */
    porter_test_clock clock;
    NiceMock<Mock_cplat> mock_cplat;
    potr_global_config global = {};
    std::vector<uint16_t> ports;
    potr_context *handles[kStationCount] = {};
};

// 受信スレッドが監視の期限より長く止まっても、相手が動いていれば、切断と経路の断を通知せず、すべてのデータを渡すことの確認
// potr-req: id=POTR-HEALTH-FUNC-018; uuid=0b53c082-2a0f-48f7-94e6-8897ea09e3ef
TEST_P(porterReceiveStallTest, stalled_receive_thread_keeps_connection)
{
    // Arrange
    // [サブ手順参照 名前=porterReceiveStallTest.SetUp 回数=PARAM]
    // [状態] - porter が読む単調時計をテストから進められるようにし、監視の期限を 30 秒とする。
    clock.install(mock_cplat);
    global.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kSteppedTimeoutMs));

    // [サブ手順参照 名前=porterReceiveStallTest.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect());

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_stall_requested = 1; // [状態] - kReceiver の受信スレッドを、次に読むパケットがない時点で止める。
    }

    // [状態確認] - 受信スレッドが止まること。
    ASSERT_TRUE(wait_for([] { return s_is_stalled != 0; }, kWaitMs));

    const int64_t stalled_at = clock_ms();
    std::vector<std::string> sent;
    std::vector<std::string> deferred; /* 送出上限に達したため、受信スレッドを動かした後に送るデータ */
    int send_failures = 0;
    std::vector<bool> is_alive;

    // Pre-Assert

    // Act
    // [手順] - 受信スレッドを止めたまま、20 個のデータを送って時計を進めることを 2 回行い、合わせて監視の期限より長い 35 秒進める。
    // N:1 のサーバーから送る構成では、送出上限に達した相手への送信が POTR_ERR_FULL で断られるため、断られた後のデータは残しておく。
    for (const int64_t step_ms : {kBeforeDeadlineMs, kPastDeadlineMs})
    {
        for (size_t i = 0U; i < kSendCount; i++)
        {
            sent.push_back(std::to_string(sent.size()) + std::string(100U, '.'));
            const int ret = deferred.empty() ? send(sent.back()) : POTR_ERR_FULL;

            if (ret == POTR_ERR_FULL && GetParam().stations[kSender].type == POTR_TYPE_UNICAST_BIDIR_N1)
            {
                deferred.push_back(sent.back());
            }
            else
            {
                send_failures += (ret == POTR_OK) ? 0 : 1;
            }
        }

        is_alive.push_back(advanceWithPings(step_ms));
    }

    const int64_t stalled_ms = clock_ms() - stalled_at;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_stall_released = 1; // [手順] - 受信スレッドを動かす。
        s_changed.notify_all();
    }

    // [手順] - 残しておいたデータを、待ち合わせを指定して送る。
    for (const std::string &text : deferred)
    {
        send_failures += (send(text, POTR_SEND_BLOCKING) == POTR_OK) ? 0 : 1;
    }

    // [手順] - 送ったデータがすべて届くまで待つ。
    (void)wait_for([&sent] { return s_logs[kReceiver].data.size() >= sent.size(); }, kWaitMs);

    // [手順] - 時計をさらに 20 秒進め、300 ミリ秒の間、切断と経路の断を通知しないことを確かめる。
    is_alive.push_back(advanceWithPings(kBeforeDeadlineMs));
    (void)wait_for([] { return s_logs[kReceiver].disconnected + s_logs[kReceiver].path_disconnected > 0; }, 300);

    // Assert
    // [確認_正常系 回数=PARAM] - 時計を進めるたびに、PING が続くこと。
    EXPECT_EQ(std::vector<bool>(3U, true), is_alive);

    // [確認_正常系 回数=PARAM] - 受信スレッドを止めていた時間が、時計の上で監視の期限より長いこと。
    EXPECT_LT(kSteppedTimeoutMs, stalled_ms);

    // [確認_正常系 回数=PARAM] - 残しておいたデータも含めて、送信の戻り値がすべて POTR_OK であること。
    EXPECT_EQ(0, send_failures);
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(sent, s_logs[kReceiver].data);           // [確認_正常系 回数=PARAM] - 送った順にすべて届くこと。
    EXPECT_EQ(0, s_logs[kReceiver].disconnected);      // [確認_正常系 回数=PARAM] - 切断の通知がないこと。
    EXPECT_EQ(0, s_logs[kReceiver].path_disconnected); // [確認_正常系 回数=PARAM] - 経路の断の通知がないこと。
}

// 相手が止まった場合に、ほかの相手のデータが届き続けていても、監視の期限で切断することの確認
// potr-req: id=POTR-HEALTH-FUNC-002; uuid=4683e24c-5dbc-475e-b5ea-e073391f99a1
TEST_P(porterReceiveStallTest, stopped_peer_is_disconnected_at_timeout)
{
    // Arrange
    // [サブ手順参照 名前=porterReceiveStallTest.SetUp 回数=PARAM]
    // [状態] - 失わせたデータが届かないため、閉じる期限を 500 ミリ秒とし、後始末で長く待たないようにする。
    global.close_timeout = porter_test_time_setting_ms(500U);

    // [サブ手順参照 名前=porterReceiveStallTest.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect());
    const Clock::time_point limit = Clock::now() + std::chrono::milliseconds(kTimeoutMs + kWaitMs);
    bool is_disconnected = false;
    int stopped = 0;

    // Pre-Assert

    // Act
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        // [手順] - DATA を送らない局がある構成ではその局、ない構成では kSender が渡すパケットを、すべて失わせる。
        s_cut_station = (GetParam().has_idle != 0) ? kIdle : kSender;
        stopped = s_cut_station;
    }

    // [手順] - 切断の通知があるまで、kSender から 1 ミリ秒ごとにデータを送る。
    while (!is_disconnected && Clock::now() < limit)
    {
        (void)send("data");
        is_disconnected = wait_for([] { return s_logs[kReceiver].disconnected > 0; }, 1);
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(kIntervalMs));

    // Assert
    EXPECT_TRUE(is_disconnected); // [確認_異常系 回数=PARAM] - 切断の通知があること。
    std::lock_guard<std::mutex> lock(s_mutex);
    const int64_t elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(s_disconnected_at - s_last_sent[stopped]).count();

    // [確認_異常系 回数=PARAM] - 相手が最後に渡したパケットから切断の通知までが、期限から監視の間隔 2 回分を引いた時間以上であること。
    EXPECT_LE(kTimeoutMs - kIntervalMs * 2, elapsed_ms);

    // [確認_異常系 回数=PARAM] - 切断までに、相手が REJECT も FIN も渡していないこと。(期限による切断であることの確認)
    EXPECT_EQ(0, s_endings);
    EXPECT_EQ(1, s_logs[kReceiver].disconnected); // [確認_異常系 回数=PARAM] - 切断の通知が 1 回であること。
}

INSTANTIATE_TEST_SUITE_P(Stations, porterReceiveStallTest, ValuesIn(kStallParams), stall_name);

/** 2 経路の TCP で、片方の経路に処理前のパケットを残したまま終了して確かめる土台です。 */
class porterReceiveStallFinishTest : public porterReceiveStallTest
{
  protected:
    // [サブ手順 名前=porterReceiveStallFinishTest.leavePacket]
    // 接続した後に "last" を送り、先に読んだ経路で kReceiver に届け、もう片方の経路には、続く PING とともに処理前のまま残す。
    void leavePacket()
    {
        // [サブ手順参照 名前=porterReceiveStallTest.connect]
        // [状態確認] - connect() で致命的な失敗が発生しないこと。
        ASSERT_NO_FATAL_FAILURE(connect());

        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_is_second_path_held = 1; // [状態] - 次の DATA を後から読む経路の受信を、切断の通知まで止める。
        }

        // [状態] - "last" を送る。
        // [状態確認] - 送信の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, send("last"));

        // [状態確認] - "last" が kReceiver に届き、もう片方の経路の受信が止まっていること。
        ASSERT_TRUE(wait_for([] { return s_is_holding != 0 && !s_logs[kReceiver].data.empty(); }, 10000));

        // [状態確認] - その後に、先に読んだ経路に PING が 2 回届くこと。(もう片方の経路にも PING が残ったことの確認)
        // 接続の通知には、DATA に続く PING も要る。
        ASSERT_TRUE(wait_for([] { return s_ping_count >= 2; }, 10000));
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterReceiveStallFinishTest.expectFinishedOnce]
    // 切断を待ち、残したパケットを処理した後も、接続、切断、データの通知が 1 回ずつであることを確かめる。
    static void expectFinishedOnce()
    {
        // [確認_正常系] - kReceiver に切断の通知があること。
        EXPECT_TRUE(wait_for([] { return s_logs[kReceiver].disconnected > 0; }, 10000));
        std::this_thread::sleep_for(std::chrono::milliseconds(kIntervalMs * 3)); /* 残したパケットの処理を待つ。 */
        std::lock_guard<std::mutex> lock(s_mutex);
        EXPECT_EQ(1, s_logs[kReceiver].connected);    // [確認_正常系] - 接続の通知が 1 回であること。
        EXPECT_EQ(1, s_logs[kReceiver].disconnected); // [確認_正常系] - 切断の通知が 1 回であること。

        // [確認_正常系] - "last" の通知が 1 回であること。
        EXPECT_EQ(std::vector<std::string>({"last"}), s_logs[kReceiver].data);
    }
    // [サブ手順終了]
};

// 相手が終了した後に、片方の経路に残っていたパケットを処理しても、接続、切断、データを重ねて通知しないことの確認
// potr-req: id=POTR-MULTIPATH-FUNC-018; uuid=131e9afe-45fe-4487-ad32-0aebb2841df3
TEST_P(porterReceiveStallFinishTest, closed_peer_is_reported_once)
{
    // Arrange
    // [サブ手順参照 名前=porterReceiveStallTest.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterReceiveStallFinishTest.leavePacket 回数=PARAM]
    // [状態確認] - leavePacket() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(leavePacket());

    // Pre-Assert

    // Act
    const int close_ret = potr_service_close(handles[kSender]); // [手順] - kSender を閉じる。
    handles[kSender] = nullptr;

    // Assert
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系 回数=PARAM] - close_ret が POTR_OK であること。

    // [サブ手順参照 名前=porterReceiveStallFinishTest.expectFinishedOnce 回数=PARAM]
    expectFinishedOnce();
}
// [サブ手順参照 名前=porterReceiveStallTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(
    Stations, porterReceiveStallFinishTest,
    Values(StallParam{"tcp", {sender_of(POTR_TYPE_TCP), receiver_of(POTR_TYPE_TCP)}, 2, 0, Protection::kNone, 0},
           StallParam{"tcp_certificate",
                      {sender_of(POTR_TYPE_TCP), receiver_of(POTR_TYPE_TCP)},
                      2,
                      0,
                      Protection::kCertificate,
                      0},
           StallParam{"tcp_bidir_shared_key",
                      {sender_of(POTR_TYPE_TCP_BIDIR), receiver_of(POTR_TYPE_TCP_BIDIR)},
                      2,
                      0,
                      Protection::kSharedKey,
                      0}),
    stall_name);

/** 送信役を閉塞して確かめる土台です。 */
class porterReceiveStallBlockTest : public porterReceiveStallFinishTest
{
};

// 相手が閉塞した後に、片方の経路に残っていたパケットを処理しても、接続、切断、データを重ねて通知しないことの確認
// potr-req: id=POTR-MULTIPATH-FUNC-018; uuid=131e9afe-45fe-4487-ad32-0aebb2841df3
TEST_P(porterReceiveStallBlockTest, blocked_peer_is_reported_once)
{
    // Arrange
    // [サブ手順参照 名前=porterReceiveStallTest.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterReceiveStallFinishTest.leavePacket 回数=PARAM]
    // [状態確認] - leavePacket() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(leavePacket());

    // Pre-Assert

    // Act
    // [手順] - kSender で、サービス全体を閉塞する。
    const int block_ret = potr_service_block(handles[kSender], POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);

    // Assert
    EXPECT_EQ(POTR_OK, block_ret); // [確認_正常系 回数=PARAM] - block_ret が POTR_OK であること。

    // [サブ手順参照 名前=porterReceiveStallFinishTest.expectFinishedOnce 回数=PARAM]
    expectFinishedOnce();
}
// [サブ手順参照 名前=porterReceiveStallTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(
    Stations, porterReceiveStallBlockTest,
    Values(StallParam{"tcp", {sender_of(POTR_TYPE_TCP), receiver_of(POTR_TYPE_TCP)}, 2, 0, Protection::kSharedKey, 0}),
    stall_name);

/** 両端を同時に閉じて確かめる土台です。 */
class porterReceiveStallBothTest : public porterReceiveStallFinishTest
{
};

// 片方の経路にパケットを残したまま両端を同時に閉じても、相手の返信を待ち切り、接続、切断、データを重ねて通知しないことの確認
// potr-req: id=POTR-MULTIPATH-FUNC-018; uuid=131e9afe-45fe-4487-ad32-0aebb2841df3
TEST_P(porterReceiveStallBothTest, simultaneous_close_is_reported_once)
{
    // Arrange
    // [サブ手順参照 名前=porterReceiveStallTest.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterReceiveStallFinishTest.leavePacket 回数=PARAM]
    // [状態確認] - leavePacket() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(leavePacket());
    int receiver_ret = POTR_ERR_UNKNOWN;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_fin_matched = 1; // [状態] - 両方の局が FIN を読むまで、FIN の処理を止める。
    }

    // Pre-Assert

    // Act
    // [手順] - kReceiver と kSender を、別のスレッドから同時に閉じる。
    const Clock::time_point started = Clock::now();
    std::thread closer([&] { receiver_ret = potr_service_close(handles[kReceiver]); });
    const int sender_ret = potr_service_close(handles[kSender]);
    closer.join();
    const auto elapsed = Clock::now() - started;
    handles[kSender] = nullptr;
    handles[kReceiver] = nullptr;

    // Assert
    EXPECT_EQ(POTR_OK, sender_ret);   // [確認_正常系 回数=PARAM] - sender_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, receiver_ret); // [確認_正常系 回数=PARAM] - receiver_ret が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 終了の待ち時間の上限 (30 秒) を待たず、10 秒より早く閉じること。(相手の返信を処理したことの確認)
    EXPECT_GT(std::chrono::seconds(10), elapsed);
    EXPECT_EQ(3U, s_fin_readers); // [確認_正常系 回数=PARAM] - 両方の局が FIN を読んだこと。(同時に閉じたことの確認)

    // [確認_正常系 回数=PARAM] - 自局を閉じ終える前に、残したパケットを処理して FIN まで読んだこと。
    EXPECT_NE(0, s_is_second_path_finished);

    // [サブ手順参照 名前=porterReceiveStallFinishTest.expectFinishedOnce 回数=PARAM]
    expectFinishedOnce();
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(1, s_logs[kSender].connected);    // [確認_正常系 回数=PARAM] - kSender の接続の通知が 1 回であること。
    EXPECT_EQ(1, s_logs[kSender].disconnected); // [確認_正常系 回数=PARAM] - kSender の切断の通知が 1 回であること。
}
// [サブ手順参照 名前=porterReceiveStallTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(Stations, porterReceiveStallBothTest,
                         Values(StallParam{"tcp_bidir",
                                           {sender_of(POTR_TYPE_TCP_BIDIR), receiver_of(POTR_TYPE_TCP_BIDIR)},
                                           2,
                                           0,
                                           Protection::kNone,
                                           0},
                                StallParam{"tcp_bidir_certificate",
                                           {sender_of(POTR_TYPE_TCP_BIDIR), receiver_of(POTR_TYPE_TCP_BIDIR)},
                                           2,
                                           0,
                                           Protection::kCertificate,
                                           0}),
                         stall_name);
