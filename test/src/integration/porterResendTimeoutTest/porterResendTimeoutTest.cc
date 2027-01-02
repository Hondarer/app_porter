/**
 *******************************************************************************
 *  @file           porterResendTimeoutTest.cc
 *  @brief          再送が届かないまま期限を過ぎた場合の切断を、実ソケットで確かめる結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/27
 *  @version        1.0.0
 *
 *  1 つのプロセスで、DATA を送る局 (kSender) と受け取る局 (kReceiver) を開きます。\n
 *  kSender が OS へ渡す DATA のうち、指定した通番だけを捨てます。PING と、ほかの DATA は届きます。\n
 *  受信ウィンドウより多くの DATA を失わせる確認では、kSender が渡すパケットを、短い間だけすべて捨てます。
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
#include <cplat/crt/string.h>
#include <cplat/net/socket.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

namespace
{

using Clock = std::chrono::steady_clock;

constexpr int64_t kTimeoutMs = 1000;            /* 監視を有効にする場合の health_timeout */
constexpr int64_t kDefaultTimeoutMs = 10000;    /* 監視を無効にした場合の、再送を待つ期限 */
constexpr int64_t kWaitMs = 10000;              /* 通知を待つ上限。期限で切断する場合は、期限を過ぎてから数える。 */
constexpr int64_t kRateLimitedTimeoutMs = 3000; /* 送信の速さを抑える場合の health_timeout */
constexpr int64_t kPeerTimeoutMs = 3000;        /* 自局だけが監視を無効にする場合の、相手の health_timeout */
constexpr int64_t kSteppedTimeoutMs = 30000;    /* テストが時計を進めて切らす場合の health_timeout */
constexpr int64_t kBeforeDeadlineMs = 20000;    /* 期限の前まで時計を進める幅 */
constexpr int64_t kPastDeadlineMs = 15000;      /* 続けて期限の後まで時計を進める幅 */

/** 通信の保護の方法です。 */
enum class Protection
{
    kNone,       /**< 暗号化なし。 */
    kSharedKey,  /**< 事前共有鍵。 */
    kCertificate /**< 証明書方式。 */
};

/** 1 つの局が受けた通知です。 */
struct StationLog
{
    std::vector<std::string> data; /* 通知されたデータ */
    potr_peer_id peer;             /* 最後の通知の相手 */
    int64_t connected;             /* 接続の通知の数 */
    int64_t disconnected;          /* 切断の通知の数 */
};

std::mutex s_mutex;
std::condition_variable s_changed;
station_tracker s_stations;                     /* ソケットを持つ局 */
StationLog s_logs[2];                           /* 局ごとの通知 */
std::map<uint32_t, Clock::time_point> s_losing; /* 失わせている通番と、再送も失わせる期限 */
int64_t s_newest = -1;                          /* kSender が渡した DATA の、最も新しい通番 */
int s_is_lose_next = 0;                         /* 次に渡す新しい DATA を失わせるか */
int64_t s_lose_next_ms = 0;                     /* 次に失わせる DATA の、再送も失わせる時間 */
int64_t s_lost = 0;                             /* 失わせた DATA の数 */
int s_is_cut = 0;                               /* kSender が渡すパケットを、すべて失わせるか */
int s_is_both_cut = 0;                          /* s_is_cut のとき、kReceiver が渡すパケットも失わせるか */
int s_is_reject_lost = 0;                       /* kSender が渡す REJECT を失わせるか */
int64_t s_cut_data = 0;                         /* s_is_cut によって失わせた DATA の数 */
int64_t s_requests = 0;                         /* kReceiver が送った、再送の要求の数 */
Clock::time_point s_first_request;              /* 最初の再送の要求の時刻 */
int64_t s_rejects = 0;                          /* kSender が渡し、失わせなかった REJECT の数 */
int64_t s_fins = 0;                             /* kSender が渡した FIN の数 */
int64_t s_pings_sent = 0;                       /* kSender が渡し、失わせなかった PING の数 */
int64_t s_pings_read[2] = {};                   /* 局ごとの、読んだ PING の数 */
int64_t s_fins_read = 0;                        /* kReceiver が読んだ FIN の数 */
Clock::time_point s_disconnected_at;            /* kReceiver への、最初の切断の通知の時刻 */
int64_t s_resends = 0;                          /* 失わせずに渡した再送の数 */
int s_is_held = 0;                              /* kReceiver の読み出しを止めるか */
int s_is_held_on_request = 0;                   /* 再送を求めた後に、kReceiver の読み出しを止めるか */
int s_is_holding = 0;                           /* 読み出しを止めているか */
int64_t s_read_step_ms = 0;           /* 再送を求めた後に、kReceiver が 1 個のデータグラムを読むたびに時計を進める幅 */
int64_t s_stepped_ms = 0;             /* s_read_step_ms によって時計を進めた幅の合計 */
porter_test_clock *s_clock = nullptr; /* s_read_step_ms で進める時計 */

constexpr int64_t kAlways = 3600000; /* テストが終わるまで失わせる時間 */

template <int Station> void record_event(int64_t, potr_peer_id peer, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    StationLog &log = s_logs[Station];

    log.peer = peer;
    log.connected += (event == POTR_EVENT_CONNECTED) ? 1 : 0;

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

    if (event == POTR_EVENT_DATA)
    {
        log.data.emplace_back(static_cast<const char *>(data), size);

        if constexpr (Station == kReceiver)
        {
            s_read_step_ms = 0; /* 最初のデータを通知した時点で、時計を進めるのをやめる。 */
        }
    }

    s_changed.notify_all();
}

const potr_recv_fn kCallbacks[2] = {record_event<kSender>, record_event<kReceiver>};

bool wait_for(const std::function<bool()> &condition, int64_t timeout_ms = 10000)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::milliseconds(timeout_ms), condition);
}

/* kSender が渡す DATA を失わせるかを決める。失わせる DATA は、最初の送信を必ず失わせ、再送を期限まで失わせる。 */
bool should_lose(uint32_t seq)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (static_cast<int64_t>(seq) > s_newest)
    {
        s_newest = seq;

        if (s_is_lose_next == 0)
        {
            return false;
        }

        s_losing[seq] = Clock::now() + std::chrono::milliseconds(s_lose_next_ms);
        s_is_lose_next = 0;
    }
    else
    {
        const auto found = s_losing.find(seq);
        if (found == s_losing.end() || Clock::now() >= found->second)
        {
            s_resends++;
            s_changed.notify_all();

            return false;
        }
    }

    s_lost++;
    s_changed.notify_all();

    return true;
}

/* 経路の途切れと、REJECT の消失によって、kSender が渡すパケットを失わせるかを決める。 */
bool should_cut(uint32_t flags)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (s_is_cut == 0)
    {
        return s_is_reject_lost != 0 && (flags & POTR_FLAG_REJECT) != 0U;
    }

    if ((flags & POTR_FLAG_DATA) != 0U)
    {
        s_cut_data++;
        s_changed.notify_all();
    }

    return true;
}

int send_datagram(cplat_socket_watch *watch, const void *wire, size_t size, const cplat_ipv4_endpoint *endpoint,
                  size_t *sent, cplat_error *detail)
{
    uint32_t seq = 0U;
    const uint32_t flags = packet_flags(wire, size, &seq);
    const int station = s_stations.station_of(watch);

    if (station == kReceiver)
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        if (s_is_cut != 0 && s_is_both_cut != 0)
        {
            *sent = size;

            return CPLAT_OK;
        }
    }

    if (station == kReceiver && (flags & POTR_FLAG_NACK) != 0U)
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        if (s_requests++ == 0)
        {
            s_first_request = Clock::now();
        }

        s_changed.notify_all();
    }

    if (station == kSender && (should_cut(flags) || ((flags & POTR_FLAG_DATA) != 0U && should_lose(seq))))
    {
        *sent = size;
        return CPLAT_OK;
    }

    if (station == kSender && (flags & (POTR_FLAG_REJECT | POTR_FLAG_FIN | POTR_FLAG_PING)) != 0U)
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        s_pings_sent += ((flags & POTR_FLAG_PING) != 0U) ? 1 : 0;
        s_rejects += ((flags & POTR_FLAG_REJECT) != 0U) ? 1 : 0;
        s_fins += ((flags & POTR_FLAG_FIN) != 0U) ? 1 : 0;
        s_changed.notify_all();
    }

    return delegate_real_cplat_socket_watch_sendto(watch, wire, size, endpoint, sent, detail);
}

/* 一括の送信を、データグラムごとの送信に置き換える。 */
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

/* kReceiver の読み出しを、指定に従って止める。読むたびに時計を進める指定では、再送が届いてから進める。 */
void hold_receiver()
{
    std::unique_lock<std::mutex> lock(s_mutex);

    if (s_is_held != 0 || (s_is_held_on_request != 0 && s_requests > 0))
    {
        s_is_holding = 1;
        s_changed.notify_all();
        (void)s_changed.wait_for(lock, std::chrono::seconds(60),
                                 [] { return s_is_held == 0 && s_is_held_on_request == 0; });
    }

    if (s_read_step_ms > 0 && s_requests > 0)
    {
        (void)s_changed.wait_for(lock, std::chrono::milliseconds(kWaitMs), [] { return s_resends > 0; });
        s_clock->advance(s_read_step_ms);
        s_stepped_ms += s_read_step_ms;
    }
    else if (s_read_step_ms > 0)
    {
        /* 一対多の再送の要求は、最大 5 ミリ秒遅れて出る。その間にすべて読み終えないように、1 個ずつ間を空ける。 */
        (void)s_changed.wait_for(lock, std::chrono::milliseconds(1), [] { return s_requests > 0; });
    }
}

/* kReceiver の読み出しを、指定に従って遅らせる。読んだ PING と FIN を数える。 */
int receive_datagram(cplat_socket sock, void *buf, size_t size, cplat_ipv4_endpoint *endpoint, size_t *received,
                     cplat_error *detail)
{
    const int station = s_stations.station_of_socket(sock);

    if (station == kReceiver)
    {
        hold_receiver();
    }

    const int result = delegate_real_cplat_socket_recvfrom(sock, buf, size, endpoint, received, detail);

    if (result == CPLAT_OK && (station == kSender || station == kReceiver))
    {
        uint32_t seq = 0U;
        const uint32_t flags = packet_flags(buf, *received, &seq);
        std::lock_guard<std::mutex> lock(s_mutex);

        s_pings_read[station] += ((flags & POTR_FLAG_PING) != 0U) ? 1 : 0;
        s_fins_read += (station == kReceiver && (flags & POTR_FLAG_FIN) != 0U) ? 1 : 0;
        s_changed.notify_all();
    }

    return result;
}

/** DATA を流す向きまで含めた、通信種別です。 */
struct Route
{
    const char *name;
    potr_type types[2]; /* kSender と kReceiver の通信種別 */
    potr_role roles[2]; /* kSender と kReceiver の役割 */
};

const Route kRoutes[] = {
    {"unicast", {POTR_TYPE_UNICAST, POTR_TYPE_UNICAST}, {POTR_ROLE_SENDER, POTR_ROLE_RECEIVER}},
    {"multicast", {POTR_TYPE_MULTICAST, POTR_TYPE_MULTICAST}, {POTR_ROLE_SENDER, POTR_ROLE_RECEIVER}},
    {"broadcast", {POTR_TYPE_BROADCAST, POTR_TYPE_BROADCAST}, {POTR_ROLE_SENDER, POTR_ROLE_RECEIVER}},
    {"bidir_to_receiver", {POTR_TYPE_UNICAST_BIDIR, POTR_TYPE_UNICAST_BIDIR}, {POTR_ROLE_SENDER, POTR_ROLE_RECEIVER}},
    {"bidir_to_sender", {POTR_TYPE_UNICAST_BIDIR, POTR_TYPE_UNICAST_BIDIR}, {POTR_ROLE_RECEIVER, POTR_ROLE_SENDER}},
    {"n1_to_server", {POTR_TYPE_UNICAST_BIDIR, POTR_TYPE_UNICAST_BIDIR_N1}, {POTR_ROLE_SENDER, POTR_ROLE_RECEIVER}},
    {"n1_to_client", {POTR_TYPE_UNICAST_BIDIR_N1, POTR_TYPE_UNICAST_BIDIR}, {POTR_ROLE_RECEIVER, POTR_ROLE_SENDER}},
};

constexpr size_t kUnicast = 0U;
constexpr size_t kMulticast = 1U;
constexpr size_t kBidirToReceiver = 3U;
constexpr size_t kBidirToSender = 4U;
constexpr size_t kServer = 5U;
constexpr size_t kClient = 6U;

const char *protection_name(Protection protection)
{
    switch (protection)
    {
    case Protection::kSharedKey:
        return "shared_key";
    case Protection::kCertificate:
        return "certificate";
    case Protection::kNone:
    default:
        return "plain";
    }
}

/** 通信種別と保護の方法の組です。 */
struct RouteParam
{
    size_t route;
    Protection protection;
    int _pad;
};

void PrintTo(const RouteParam &, std::ostream *);
void PrintTo(const RouteParam &param, std::ostream *os)
{
    *os << kRoutes[param.route].name << ", " << protection_name(param.protection);
}

std::vector<RouteParam> every_route_and_protection()
{
    std::vector<RouteParam> params;

    for (size_t route = 0U; route < CPLAT_COUNTOF(kRoutes); route++)
    {
        for (const Protection protection : {Protection::kNone, Protection::kSharedKey, Protection::kCertificate})
        {
            params.push_back(RouteParam{route, protection, 0});
        }
    }

    return params;
}

std::string route_name(const TestParamInfo<RouteParam> &param_info)
{
    return std::string(kRoutes[param_info.param.route].name) + "_" + protection_name(param_info.param.protection);
}

} // namespace

/** DATA を送る局と受け取る局を開き、DATA を選んで失わせる土台です。 */
class porterResendTimeoutTest : public TestWithParam<RouteParam>
{
  protected:
    // [サブ手順 名前=porterResendTimeoutTest.SetUp]
    void SetUp() override
    {
        {
            std::lock_guard<std::mutex> lock(s_mutex);

            for (StationLog &log : s_logs)
            {
                log = StationLog{};
            }

            s_losing.clear();
            s_newest = -1;
            s_is_lose_next = 0;
            s_lost = 0;
            s_is_cut = 0;
            s_is_both_cut = 0;
            s_is_reject_lost = 0;
            s_cut_data = 0;
            s_requests = 0;
            s_rejects = 0;
            s_fins = 0;
            s_pings_read[kSender] = 0;
            s_pings_read[kReceiver] = 0;
            s_fins_read = 0;
            s_resends = 0;
            s_is_held = 0;
            s_is_held_on_request = 0;
            s_is_holding = 0;
            s_read_step_ms = 0;
            s_stepped_ms = 0;
            s_clock = &clock;
            s_pings_sent = 0;
        }

        // [状態] - ソケットを開いた局を記録するように、mock_cplat の既定動作を設定する。
        s_stations.install(mock_cplat);

        // [状態] - cplat_socket_watch_sendto() と cplat_socket_watch_sendto_multi() から、kSender の DATA を指定に従って失わせ、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto(_, _, _, _, _, _)).WillByDefault(send_datagram);

        // [状態] - cplat_socket_watch_sendto_multi() から、同じ規則で DATA を失わせ、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto_multi(_, _, _, _, _)).WillByDefault(send_datagrams);

        // [状態] - cplat_socket_recvfrom() から、kReceiver の読み出しを指定に従って遅らせ、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_recvfrom(_, _, _, _, _, _)).WillByDefault(receive_datagram);
        porter_test_init_global_time_settings(global);
        global.window_size = 128U;
        global.max_payload = 1000U;
        global.max_message_size = 1000U;
        global.send_queue_depth = 1024U;
        global.udp_health_interval = porter_test_time_setting_ms(100U);
        global.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kTimeoutMs));

        // [状態] - 2 局が使うポートを allocateTestPorts() で 2 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(2U, ports));

        // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterResendTimeoutTest.openStation]
    // param の通信種別と保護の方法で、station の局を開く。
    void openStation(const RouteParam &param, int station)
    {
        const Route &route = kRoutes[param.route];
        const potr_type type = route.types[station];
        const potr_role role = route.roles[station];
        potr_service_def service = {};

        porter_test_init_service_time_settings(service);
        service.service_id = 7601;
        service.type = type;
        service.dst_port = ports[0];
        service.ttl = 1U;
        cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
        cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

        if (type == POTR_TYPE_UNICAST_BIDIR_N1)
        {
            service.max_peers = 4U;
        }
        else
        {
            /* 証明書方式の一対多では、受信者が鍵の確立を始める先を、送信者のポートで決める。 */
            service.src_port = ports[1];
        }

        if (type == POTR_TYPE_MULTICAST)
        {
            cplat_strcpy(service.multicast_group, sizeof(service.multicast_group), "239.255.86.83");
        }

        if (type == POTR_TYPE_BROADCAST)
        {
            cplat_strcpy(service.broadcast_addr, sizeof(service.broadcast_addr), "127.255.255.255");
            service.dst_addr[0][0] = '\0';
        }

        service.send_rate_limit = (station == kSender) ? send_rate_limit : 0U;
        service.send_burst_size = (send_rate_limit != 0U && station == kSender) ? 2000U : 0U;

        /* potr_service_open() の中だけで参照されるため、文字列の実体はこの関数の中に置く。 */
        const std::string identity = (role == POTR_ROLE_SENDER) ? "client" : "server";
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

        // [状態] - param の通信種別と保護の方法で、局を開く。
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, role, 0U, nullptr, 0U, nullptr, 0U,
                                             is_sending_only(route, station) ? nullptr : kCallbacks[station],
                                             &handles.values[station], nullptr));
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterResendTimeoutTest.connect]
    // param の通信種別と保護の方法で 2 局を開き、kReceiver に最初のメッセージが届くまで待つ。
    void connect(const RouteParam &param)
    {
        // [サブ手順参照 名前=porterResendTimeoutTest.openStation 回数=2]
        // [状態確認] - openStation() で致命的な失敗が発生しないこと。
        ASSERT_NO_FATAL_FAILURE(openStation(param, kReceiver));

        // [状態確認] - openStation() で致命的な失敗が発生しないこと。
        ASSERT_NO_FATAL_FAILURE(openStation(param, kSender));

        // [状態] - "ready" が届くまで、20 ミリ秒ごとに送る。
        // [状態確認] - kReceiver に "ready" が届くこと。
        ASSERT_TRUE(sendUntilReceived("ready"));

        // [状態] - "connected" を 1 個送る。送った順に届くため、これが届いた時点で、先に送った "ready" はすべて届いている。
        // [状態確認] - 送信の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, send("connected"));

        // [状態確認] - kReceiver に "connected" が届くこと。
        ASSERT_TRUE(wait_for([] { return s_logs[kReceiver].data.back() == "connected"; }));
        std::lock_guard<std::mutex> lock(s_mutex);
        s_logs[kReceiver].data.clear(); // [状態] - ここまでに届いたデータの記録を消す。
    }
    // [サブ手順終了]

    static bool is_sending_only(const Route &route, int station)
    {
        return station == kSender && route.types[station] != POTR_TYPE_UNICAST_BIDIR &&
               route.types[station] != POTR_TYPE_UNICAST_BIDIR_N1;
    }

    int send(const std::string &text)
    {
        potr_peer_id peer = POTR_PEER_NA;

        if (kRoutes[GetParam().route].types[kSender] == POTR_TYPE_UNICAST_BIDIR_N1)
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            peer = s_logs[kSender].peer;
        }

        return potr_service_send(handles.values[kSender], peer, text.data(), text.size(), 0, nullptr);
    }

    /* 次に送るメッセージを失わせて送る。再送は、duration_ms の間だけ失わせる。 */
    int sendLost(const std::string &text, int64_t duration_ms)
    {
        int64_t lost_before = 0;

        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_is_lose_next = 1;
            s_lose_next_ms = duration_ms;
            lost_before = s_lost;
        }

        const int result = send(text);
        (void)wait_for([lost_before] { return s_lost > lost_before; });

        return result;
    }

    bool sendUntilReceived(const std::string &text, int64_t timeout_ms = 15000)
    {
        const Clock::time_point limit = Clock::now() + std::chrono::milliseconds(timeout_ms);

        while (Clock::now() < limit)
        {
            (void)send(text);

            if (wait_for([&text] { return !s_logs[kReceiver].data.empty() && s_logs[kReceiver].data.back() == text; },
                         20))
            {
                return true;
            }
        }

        return false;
    }

    // [サブ手順 名前=porterResendTimeoutTest.useClock]
    // 2 局の監視の期限を 30 秒とし、porter が読む単調時計を、テストから進められるようにする。
    void useClock()
    {
        clock.install(mock_cplat); // [状態] - porter が読む単調時計を、テストの時計に置き換える。

        // [状態] - 2 局の監視の期限を 30 秒とする。
        global.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kSteppedTimeoutMs));
    }
    // [サブ手順終了]

    /*
     * 時計を進め、PING を受ける局が、進めた後の PING を読んで処理するまで待つ。
     * 監視の期限は、PING を処理するたびに延びるため、進める幅の合計が監視の期限を超えても切れない。
     * 2 個目を読んだ時点で、1 個目の処理は終わっている。kReceiver の読み出しを止めている間は、kSender が PING を渡すまで待つ。
     */
    bool advanceWithPings(int64_t milliseconds)
    {
        const Route &route = kRoutes[GetParam().route];
        const bool is_both = !is_sending_only(route, kSender);
        int64_t before[2] = {};

        clock.advance(milliseconds);

        {
            std::lock_guard<std::mutex> lock(s_mutex);
            before[kSender] = s_pings_read[kSender];
            before[kReceiver] = (s_is_holding != 0) ? s_pings_sent : s_pings_read[kReceiver];
        }

        return wait_for(
            [&before, &is_both]
            {
                return ((s_is_holding != 0) ? s_pings_sent : s_pings_read[kReceiver]) >= before[kReceiver] + 2 &&
                       (!is_both || s_pings_read[kSender] >= before[kSender] + 2);
            },
            kWaitMs);
    }

    /* 止めている kReceiver の読み出しを動かす。 */
    static void releaseReceiver()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_held = 0;
        s_is_held_on_request = 0;
        s_is_holding = 0;
        s_changed.notify_all();
    }

    /* porter が読む時計の時刻を、ミリ秒で返す。 */
    static int64_t clock_ms()
    {
        cplat_monotonic_time now = {};
        (void)cplat_monotonic_time_now(&now);

        return now.tv_sec * 1000 + now.tv_nsec / 1000000;
    }

    static int64_t elapsed_ms(Clock::time_point from, Clock::time_point to)
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(to - from).count();
    }

    /* mock_cplat より先に局を閉じるため、handles を後に宣言する。 */
    porter_test_clock clock;
    NiceMock<Mock_cplat> mock_cplat;
    potr_global_config global = {};
    std::vector<uint16_t> ports;
    uint64_t send_rate_limit = 0U; /* kSender の送信の速さの上限 */
    station_handles handles;
};

// 再送だけが届かないまま期限を過ぎると、切断を 1 回通知し、その後に送ったデータを受け取れることの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(porterResendTimeoutTest, lost_resend_disconnects_and_recovers)
{
    // Arrange
    // [サブ手順参照 名前=porterResendTimeoutTest.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterResendTimeoutTest.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    const int lost_ret = sendLost("lost", kAlways); // [手順] - "lost" を、再送も含めてすべて失わせて送る。
    const int held_ret = send("held");              // [手順] - 続けて "held" を送る。

    // [手順] - 切断の通知を待つ。
    const bool disconnected = wait_for([] { return s_logs[kReceiver].disconnected > 0; }, kTimeoutMs + kWaitMs);
    int64_t waited_ms = 0;
    int64_t requests = 0;
    int64_t endings = 0;
    std::vector<std::string> received_before;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        waited_ms = elapsed_ms(s_first_request, s_disconnected_at);
        requests = s_requests;
        endings = s_rejects + s_fins;
        received_before = s_logs[kReceiver].data;
    }

    const bool recovered = sendUntilReceived("after"); // [手順] - "after" が届くまで、20 ミリ秒ごとに送る。

    // Assert
    EXPECT_EQ(POTR_OK, lost_ret); // [確認_正常系 回数=PARAM] - "lost" の送信の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, held_ret); // [確認_正常系 回数=PARAM] - "held" の送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(disconnected);    // [確認_異常系 回数=PARAM] - 切断の通知があること。

    // [確認_異常系 回数=PARAM] - 最初の再送の要求から切断の通知までが、実効の health_timeout 以上であること。
    EXPECT_LE(kTimeoutMs, waited_ms);

    // [確認_異常系 回数=PARAM] - 切断までに、kSender が REJECT も FIN も渡していないこと。(期限による切断であることの確認)
    EXPECT_EQ(0, endings);
    EXPECT_LE(2, requests); // [確認_異常系 回数=PARAM] - 切断までに、再送を 2 回以上求めたこと。

    // [確認_異常系 回数=PARAM] - 切断の前に、失われたデータより後のデータが届かないこと。
    EXPECT_TRUE(received_before.empty());
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - 切断の後に "after" が届くこと。
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(1, s_logs[kReceiver].disconnected); // [確認_異常系 回数=PARAM] - 切断の通知が 1 回であること。
    EXPECT_EQ(2, s_logs[kReceiver].connected);    // [確認_正常系 回数=PARAM] - 接続の通知が 2 回であること。

    // [確認_正常系 回数=PARAM] - 届いたデータがすべて "after" であること。(切断の前のデータが重ねて届かないことの確認)
    EXPECT_EQ(std::vector<std::string>(s_logs[kReceiver].data.size(), "after"), s_logs[kReceiver].data);
}

INSTANTIATE_TEST_SUITE_P(Routes, porterResendTimeoutTest, ValuesIn(every_route_and_protection()), route_name);

/** 監視を無効にした 2 局で確かめる土台です。 */
class porterResendTimeoutUnmonitoredTest : public porterResendTimeoutTest
{
};

// 監視を無効にした場合も、再送だけが届かないまま既定の期限を過ぎると、切断を通知し、その後のデータを受け取れることの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(porterResendTimeoutUnmonitoredTest, lost_resend_disconnects_after_default_timeout)
{
    // Arrange
    // [サブ手順参照 名前=porterResendTimeoutTest.SetUp 回数=PARAM]
    // [状態] - 2 局の監視の期限を無効にする。
    global.udp_health_timeout = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_DISABLED);

    // [サブ手順参照 名前=porterResendTimeoutTest.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    const int lost_ret = sendLost("lost", kAlways); // [手順] - "lost" を、再送も含めてすべて失わせて送る。
    const int held_ret = send("held");              // [手順] - 続けて "held" を送る。

    // [手順] - 切断の通知を待つ。
    const bool disconnected = wait_for([] { return s_logs[kReceiver].disconnected > 0; }, kDefaultTimeoutMs + kWaitMs);
    int64_t waited_ms = 0;
    int64_t endings = 0;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        waited_ms = elapsed_ms(s_first_request, s_disconnected_at);
        endings = s_rejects + s_fins;
    }

    const bool recovered = sendUntilReceived("after"); // [手順] - "after" が届くまで、20 ミリ秒ごとに送る。

    // Assert
    EXPECT_EQ(POTR_OK, lost_ret); // [確認_正常系 回数=PARAM] - "lost" の送信の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, held_ret); // [確認_正常系 回数=PARAM] - "held" の送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(disconnected);    // [確認_異常系 回数=PARAM] - 切断の通知があること。

    // [確認_異常系 回数=PARAM] - 最初の再送の要求から切断の通知までが、10 秒以上であること。
    EXPECT_LE(kDefaultTimeoutMs, waited_ms);

    // [確認_異常系 回数=PARAM] - 切断までに、kSender が REJECT も FIN も渡していないこと。(期限による切断であることの確認)
    EXPECT_EQ(0, endings);
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - 切断の後に "after" が届くこと。
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(1, s_logs[kReceiver].disconnected); // [確認_異常系 回数=PARAM] - 切断の通知が 1 回であること。
}

INSTANTIATE_TEST_SUITE_P(Routes, porterResendTimeoutUnmonitoredTest,
                         Values(RouteParam{kUnicast, Protection::kNone, 0},
                                RouteParam{kMulticast, Protection::kCertificate, 0},
                                RouteParam{kServer, Protection::kCertificate, 0}),
                         route_name);

/** 監視を有効にしたまま、受信側の処理を止めて確かめる土台です。 */
class porterResendTimeoutStallTest : public porterResendTimeoutTest
{
};

// 受信側の処理が期限より長く止まり、その間に再送が届いていた場合に、切断せず、すべて届くことの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(porterResendTimeoutStallTest, stalled_receiver_reads_arrived_resend)
{
    // Arrange
    // [サブ手順参照 名前=porterResendTimeoutTest.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterResendTimeoutTest.useClock 回数=PARAM]
    useClock();

    // [サブ手順参照 名前=porterResendTimeoutTest.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_held_on_request = 1; // [状態] - 再送を求めた kReceiver を、次に読む前に止める。
    }

    // Pre-Assert

    // Act
    const int lost_ret = sendLost("lost", 0); // [手順] - "lost" を失わせて送る。再送は失わせない。
    const int held_ret = send("held");        // [手順] - 続けて "held" を送る。
    (void)wait_for([] { return s_requests > 0; });
    const int late_ret = send("late"); // [手順] - 再送を求められた後に "late" を送る。

    // [手順] - kReceiver の読み出しが止まり、再送が渡されるまで待つ。
    const bool is_held = wait_for([] { return s_is_holding != 0 && s_resends > 0; });
    const int64_t held_at = clock_ms();

    // [手順] - 期限の 30 秒より長い 35 秒を、2 回に分けて進めてから、kReceiver の読み出しを動かす。
    const bool is_alive_first = advanceWithPings(kBeforeDeadlineMs);
    const bool is_alive_second = advanceWithPings(kPastDeadlineMs);
    const int64_t held_ms = clock_ms() - held_at;
    releaseReceiver();
    (void)wait_for([] { return s_logs[kReceiver].data.size() >= 3U; });

    // Assert
    EXPECT_EQ(POTR_OK, lost_ret); // [確認_正常系 回数=PARAM] - "lost" の送信の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, held_ret); // [確認_正常系 回数=PARAM] - "held" の送信の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, late_ret); // [確認_正常系 回数=PARAM] - "late" の送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(is_held);         // [確認_正常系 回数=PARAM] - 再送が渡された時点で、読み出しが止まっていること。
    EXPECT_TRUE(is_alive_first);  // [確認_正常系 回数=PARAM] - 1 回目に時計を進めた後も、PING が続くこと。
    EXPECT_TRUE(is_alive_second); // [確認_正常系 回数=PARAM] - 2 回目に時計を進めた後も、PING が続くこと。

    // [確認_正常系 回数=PARAM] - 再送が渡されてから読み出しを動かすまでが、時計の上で期限より長いこと。
    EXPECT_LT(kSteppedTimeoutMs, held_ms);
    std::lock_guard<std::mutex> lock(s_mutex);

    // [確認_正常系 回数=PARAM] - "lost"、"held"、"late" が、送った順に届くこと。
    EXPECT_EQ((std::vector<std::string>{"lost", "held", "late"}), s_logs[kReceiver].data);
    EXPECT_EQ(0, s_logs[kReceiver].disconnected); // [確認_正常系 回数=PARAM] - 切断の通知がないこと。
}

INSTANTIATE_TEST_SUITE_P(Routes, porterResendTimeoutStallTest,
                         Values(RouteParam{kBidirToReceiver, Protection::kSharedKey, 0},
                                RouteParam{kServer, Protection::kNone, 0}),
                         route_name);

/** FIN を保留した受信側で確かめる土台です。 */
class porterResendTimeoutFinTest : public porterResendTimeoutTest
{
};

// 再送が届かないまま相手が終了した場合に、FIN による切断を 1 回だけ通知し、開き直した相手のデータを受け取れることの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(porterResendTimeoutFinTest, pending_fin_ends_at_deadline)
{
    // Arrange
    // [サブ手順参照 名前=porterResendTimeoutTest.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterResendTimeoutTest.useClock 回数=PARAM]
    useClock();
    global.close_timeout = porter_test_time_setting_ms(500U); // [状態] - 閉じる期限を 500 ミリ秒とする。

    // [サブ手順参照 名前=porterResendTimeoutTest.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    const int lost_ret = sendLost("lost", kAlways); // [手順] - "lost" を、再送も含めてすべて失わせて送る。
    const int held_ret = send("held");              // [手順] - 続けて "held" を送る。

    const bool is_requested = wait_for([] { return s_requests > 0; });

    // [手順] - 再送を待つ期限の前まで時計を 20 秒進め、進めた後の PING を kReceiver が処理するまで待つ。(監視の期限を、再送を待つ期限より 20 秒後にするため)
    const bool is_ping_read = advanceWithPings(kBeforeDeadlineMs);
    const int close_ret = handles.close(kSender); // [手順] - kSender を閉じ、kReceiver が FIN を読むまで待つ。
    const bool is_fin_read = wait_for([] { return s_fins_read > 0; });

    // [手順] - 300 ミリ秒の間、切断を通知しないことを確かめる。
    const bool is_early = wait_for([] { return s_logs[kReceiver].disconnected > 0; }, 300);

    // [手順] - 再送を待つ期限だけが過ぎるように、時計をさらに 15 秒進め、切断の通知を待つ。
    clock.advance(kPastDeadlineMs);
    const bool disconnected = wait_for([] { return s_logs[kReceiver].disconnected > 0; }, kWaitMs);

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_newest = -1; /* 開き直した局の通番は 0 から始まる。 */
        s_losing.clear();
    }

    // [手順] - kSender を開き直す。
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(GetParam(), kSender));
    const bool recovered = sendUntilReceived("after"); // [手順] - "after" が届くまで、20 ミリ秒ごとに送る。

    // Assert
    EXPECT_EQ(POTR_OK, lost_ret); // [確認_正常系 回数=PARAM] - "lost" の送信の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, held_ret); // [確認_正常系 回数=PARAM] - "held" の送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(is_requested);    // [確認_正常系 回数=PARAM] - kReceiver が再送を求めたこと。
    EXPECT_TRUE(is_ping_read);    // [確認_正常系 回数=PARAM] - 時計を進めた後の PING を kReceiver が読んだこと。

    // [確認_異常系 回数=PARAM] - "lost" が届かないため、kSender を閉じる処理の戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, close_ret);
    EXPECT_TRUE(is_fin_read); // [確認_正常系 回数=PARAM] - kReceiver が FIN を読んだこと。
    EXPECT_FALSE(is_early);   // [確認_異常系 回数=PARAM] - 再送を待つ期限の前に、切断の通知がないこと。

    // [確認_異常系 回数=PARAM] - 再送を待つ期限を過ぎると、監視の期限の前に、切断の通知があること。
    EXPECT_TRUE(disconnected);
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - 開き直した後に "after" が届くこと。
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(1, s_logs[kReceiver].disconnected); // [確認_異常系 回数=PARAM] - 切断の通知が 1 回であること。
}

INSTANTIATE_TEST_SUITE_P(
    Routes, porterResendTimeoutFinTest,
    Values(RouteParam{kUnicast, Protection::kNone, 0}, RouteParam{kUnicast, Protection::kCertificate, 0},
           RouteParam{kMulticast, Protection::kSharedKey, 0}, RouteParam{kBidirToReceiver, Protection::kNone, 0},
           RouteParam{kServer, Protection::kNone, 0}, RouteParam{kServer, Protection::kCertificate, 0}),
    route_name);

/** 切断してはならない条件を確かめる土台です。 */
class porterResendTimeoutKeepTest : public porterResendTimeoutTest
{
  protected:
    static int64_t newestSequence()
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        return s_newest;
    }

    /* 以後の再送を届ける。 */
    static void stopLosing(int64_t seq)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_losing.erase(static_cast<uint32_t>(seq));
    }

    // すべてのメッセージが送った順に届き、切断の通知がないことを確かめる。
    // [サブ手順 名前=porterResendTimeoutKeepTest.expectAllDelivered]
    static void expectAllDelivered(const std::vector<std::string> &sent)
    {
        (void)wait_for([&sent] { return s_logs[kReceiver].data.size() >= sent.size(); }, 15000);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        std::lock_guard<std::mutex> lock(s_mutex);
        EXPECT_EQ(sent, s_logs[kReceiver].data);      // [確認_正常系] - 送った順にすべて届くこと。
        EXPECT_EQ(0, s_logs[kReceiver].disconnected); // [確認_正常系] - 切断の通知がないこと。
        EXPECT_LT(0, s_lost);                         // [確認_正常系] - 失わせた DATA があること。
    }
    // [サブ手順終了]
};

// 期限の前に再送が届いた場合に切断せず、次の欠番の期限を、先の欠番が埋まってから数えることの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(porterResendTimeoutKeepTest, resend_before_deadline_keeps_connection)
{
    // Arrange
    // [サブ手順参照 名前=porterResendTimeoutTest.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterResendTimeoutTest.useClock 回数=PARAM]
    useClock();

    // [サブ手順参照 名前=porterResendTimeoutTest.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    const int first_ret = sendLost("first", kAlways); // [手順] - "first" を、再送も失わせて送る。
    const int64_t first_seq = newestSequence();
    const int second_ret = sendLost("second", kAlways); // [手順] - "second" を、再送も失わせて送る。
    const int64_t second_seq = newestSequence();
    const int third_ret = send("third"); // [手順] - 続けて "third" を送る。
    const bool is_requested = wait_for([] { return s_requests > 0; });

    // [手順] - 期限の 30 秒より前の 20 秒だけ時計を進めてから、"first" の再送を届ける。
    const bool is_alive_first = advanceWithPings(kBeforeDeadlineMs);
    stopLosing(first_seq);
    const bool is_first_arrived = wait_for([] { return !s_logs[kReceiver].data.empty(); });

    // [手順] - 時計をさらに 20 秒進めてから、"second" の再送を届ける。"second" が欠けてからは 40 秒、"first" が埋まってからは 20 秒が過ぎている。
    const bool is_alive_second = advanceWithPings(kBeforeDeadlineMs);
    stopLosing(second_seq);

    // Assert
    EXPECT_EQ(POTR_OK, first_ret);  // [確認_正常系 回数=PARAM] - "first" の送信の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, second_ret); // [確認_正常系 回数=PARAM] - "second" の送信の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, third_ret);  // [確認_正常系 回数=PARAM] - "third" の送信の戻り値が POTR_OK であること。

    EXPECT_TRUE(is_requested);     // [確認_正常系 回数=PARAM] - kReceiver が再送を求めたこと。
    EXPECT_TRUE(is_alive_first);   // [確認_正常系 回数=PARAM] - 1 回目に時計を進めた後も、PING が届くこと。
    EXPECT_TRUE(is_first_arrived); // [確認_正常系 回数=PARAM] - 1 回目に時計を進めた後に、"first" が届くこと。
    EXPECT_TRUE(is_alive_second);  // [確認_正常系 回数=PARAM] - 2 回目に時計を進めた後も、PING が届くこと。

    // [サブ手順参照 名前=porterResendTimeoutKeepTest.expectAllDelivered 回数=PARAM]
    expectAllDelivered({"first", "second", "third"});
}

// 送信の速さの上限で送出が遅れている間に欠番が生じても、切断せず、すべて届くことの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(porterResendTimeoutKeepTest, rate_limited_resend_keeps_connection)
{
    // Arrange
    // [サブ手順参照 名前=porterResendTimeoutTest.SetUp 回数=PARAM]
    send_rate_limit = 800000U; // [状態] - kSender の送信の速さの上限を、毎秒 800 kbit とする。

    // [状態] - 2 局の監視の期限を 3 秒とする。
    global.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kRateLimitedTimeoutMs));

    // [サブ手順参照 名前=porterResendTimeoutTest.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));
    std::vector<std::string> sent;

    // Pre-Assert

    // Act
    const Clock::time_point started = Clock::now();

    for (int i = 0; i < 400; i++)
    {
        sent.push_back(std::to_string(i) + std::string(900U, '.'));

        // [手順] - 900 バイトを超えるメッセージを 400 個送る。40 個ごとに 1 個を失わせる。
        // [状態確認] - 送信の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, (i % 40 == 20) ? sendLost(sent.back(), 0) : send(sent.back()));
    }

    (void)wait_for([&sent] { return s_logs[kReceiver].data.size() >= sent.size(); }, 15000);
    const int64_t total_ms = elapsed_ms(started, Clock::now());

    // Assert
    EXPECT_LT(kRateLimitedTimeoutMs, total_ms); // [確認_正常系 回数=PARAM] - 送り終えるまでの時間が、期限より長いこと。

    // [サブ手順参照 名前=porterResendTimeoutKeepTest.expectAllDelivered 回数=PARAM]
    expectAllDelivered(sent);
}

INSTANTIATE_TEST_SUITE_P(Routes, porterResendTimeoutKeepTest,
                         Values(RouteParam{kUnicast, Protection::kNone, 0},
                                RouteParam{kMulticast, Protection::kCertificate, 0},
                                RouteParam{kBidirToReceiver, Protection::kSharedKey, 0},
                                RouteParam{kServer, Protection::kNone, 0}),
                         route_name);

/** 片方向の種別で、受信側の処理を遅らせて確かめる土台です。 */
class porterResendTimeoutSlowTest : public porterResendTimeoutKeepTest
{
};

// 受信側の処理が遅れ、期限を過ぎてから、届いていた再送を読む場合に切断しないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(porterResendTimeoutSlowTest, slow_receiver_reads_arrived_resend)
{
    // Arrange
    static constexpr size_t kWarmUpCount = 16U; /* 送出上限を受け取るまでに送るメッセージの数 */
    static constexpr int64_t kSentCount = 60;   /* "lost" に続けて送るメッセージの数 */

    // [サブ手順参照 名前=porterResendTimeoutTest.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterResendTimeoutTest.useClock 回数=PARAM]
    useClock();

    // [サブ手順参照 名前=porterResendTimeoutTest.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    for (size_t i = 0U; i < kWarmUpCount; i++)
    {
        // [状態] - kReceiver が送出上限を知らせるまでに送れる数より多い、900 バイトのメッセージを 16 個送る。
        // [状態確認] - 送信の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, send(std::string(900U, 'w')));
    }

    // [状態確認] - 16 個のメッセージがすべて届くこと。
    ASSERT_TRUE(wait_for([] { return s_logs[kReceiver].data.size() >= kWarmUpCount; }));

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_logs[kReceiver].data.clear();
        s_is_held = 1; // [状態] - kReceiver の読み出しを止める。
    }

    std::vector<std::string> sent = {"lost"};

    // Pre-Assert

    // Act
    const int lost_ret = sendLost("lost", 0); // [手順] - "lost" を失わせて送る。再送は失わせない。
    const int64_t lost_seq = newestSequence();

    for (int64_t i = 0; i < kSentCount; i++)
    {
        sent.push_back(std::to_string(i) + std::string(900U, '.')); /* 1 個のデータグラムに 1 個だけ入る大きさ */

        // [手順] - 続けて、900 バイトを超えるメッセージを 60 個送る。
        // [状態確認] - 送信の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, send(sent.back()));
    }

    // [手順] - 60 個がすべて OS へ渡されるまで待つ。
    const bool is_all_sent = wait_for([lost_seq] { return s_newest >= lost_seq + kSentCount; });

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_read_step_ms = 1000; // [手順] - 再送を求めた後、データグラムを 1 個読むたびに時計を 1 秒進めるようにする。
    }

    releaseReceiver(); // [手順] - kReceiver の読み出しを動かす。再送は、残りのデータグラムの後に読まれる。
    const bool arrived = wait_for([] { return !s_logs[kReceiver].data.empty(); });
    int64_t stepped_ms = 0;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        stepped_ms = s_stepped_ms;
    }

    // Assert
    EXPECT_EQ(POTR_OK, lost_ret); // [確認_正常系 回数=PARAM] - "lost" の送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(is_all_sent);     // [確認_正常系 回数=PARAM] - 読み出しを止めている間に、60 個がすべて渡されること。
    EXPECT_TRUE(arrived);         // [確認_正常系 回数=PARAM] - 再送された "lost" が届くこと。

    // [確認_正常系 回数=PARAM] - 最初の再送の要求から "lost" を渡すまでに、時計が期限より長く進んだこと。(処理が遅れたことの確認)
    EXPECT_LT(kSteppedTimeoutMs, stepped_ms);

    // [サブ手順参照 名前=porterResendTimeoutKeepTest.expectAllDelivered 回数=PARAM]
    expectAllDelivered(sent);
}

INSTANTIATE_TEST_SUITE_P(Routes, porterResendTimeoutSlowTest,
                         Values(RouteParam{kUnicast, Protection::kNone, 0},
                                RouteParam{kMulticast, Protection::kCertificate, 0}),
                         route_name);

/** DATA を送る局だけ、監視を無効にして確かめる土台です。 */
class porterResendTimeoutPeerUnmonitoredTest : public porterResendTimeoutTest
{
};

// 相手だけが監視を無効にしている証明書方式で、切断の後も、相手のデータを受け取れることの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(porterResendTimeoutPeerUnmonitoredTest, connection_recovers_without_peer_monitoring)
{
    // Arrange
    // [サブ手順参照 名前=porterResendTimeoutTest.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterResendTimeoutTest.openStation 回数=PARAM]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(GetParam(), kReceiver));

    // [状態] - 後から開く kSender だけ、監視の期限を無効にする。
    global.udp_health_timeout = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_DISABLED);

    // [サブ手順参照 名前=porterResendTimeoutTest.openStation 回数=PARAM]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(GetParam(), kSender));

    // [状態] - "ready" が届くまで、20 ミリ秒ごとに送る。
    // [状態確認] - kReceiver に "ready" が届くこと。
    ASSERT_TRUE(sendUntilReceived("ready"));

    // Pre-Assert

    // Act
    const int lost_ret = sendLost("lost", kAlways); // [手順] - "lost" を、再送も含めてすべて失わせて送る。
    const int held_ret = send("held");              // [手順] - 続けて "held" を送る。

    // [手順] - 切断の通知を待つ。
    const bool disconnected = wait_for([] { return s_logs[kReceiver].disconnected > 0; }, kTimeoutMs + kWaitMs);
    const bool recovered = sendUntilReceived("after"); // [手順] - "after" が届くまで、20 ミリ秒ごとに送る。

    // Assert
    EXPECT_EQ(POTR_OK, lost_ret); // [確認_正常系 回数=PARAM] - "lost" の送信の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, held_ret); // [確認_正常系 回数=PARAM] - "held" の送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(disconnected);    // [確認_異常系 回数=PARAM] - 切断の通知があること。
    EXPECT_TRUE(recovered);       // [確認_正常系 回数=PARAM] - 切断の後に "after" が届くこと。
}

INSTANTIATE_TEST_SUITE_P(Routes, porterResendTimeoutPeerUnmonitoredTest,
                         Values(RouteParam{kBidirToReceiver, Protection::kCertificate, 0},
                                RouteParam{kServer, Protection::kCertificate, 0}),
                         route_name);

/** DATA を受け取る局だけ、監視を無効にして確かめる土台です。 */
class porterResendTimeoutSelfUnmonitoredTest : public porterResendTimeoutTest
{
};

// 自局だけが監視を無効にしている場合に、相手の監視の期限では切断せず、既定の期限で切断を 1 回通知し、その後のデータを受け取れることの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(porterResendTimeoutSelfUnmonitoredTest, default_timeout_applies_without_own_monitoring)
{
    // Arrange
    // [サブ手順参照 名前=porterResendTimeoutTest.SetUp 回数=PARAM]
    // [状態] - 先に開く kReceiver だけ、監視の期限を無効にする。
    global.udp_health_timeout = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_DISABLED);

    // [サブ手順参照 名前=porterResendTimeoutTest.openStation 回数=PARAM]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(GetParam(), kReceiver));

    // [状態] - 後から開く kSender は、監視の期限を 3 秒とする。
    global.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kPeerTimeoutMs));

    // [サブ手順参照 名前=porterResendTimeoutTest.openStation 回数=PARAM]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(GetParam(), kSender));

    // [状態] - "ready" が届くまで、20 ミリ秒ごとに送る。
    // [状態確認] - kReceiver に "ready" が届くこと。
    ASSERT_TRUE(sendUntilReceived("ready"));

    // Pre-Assert

    // Act
    const int lost_ret = sendLost("lost", kAlways); // [手順] - "lost" を、再送も含めてすべて失わせて送る。
    const int held_ret = send("held");              // [手順] - 続けて "held" を送る。

    // [手順] - 切断の通知を待つ。
    const bool disconnected = wait_for([] { return s_logs[kReceiver].disconnected > 0; }, kDefaultTimeoutMs + kWaitMs);
    int64_t waited_ms = 0;
    int64_t requests = 0;
    std::string last_before;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        waited_ms = elapsed_ms(s_first_request, s_disconnected_at);
        requests = s_requests;
        last_before = s_logs[kReceiver].data.back();
    }

    const bool recovered = sendUntilReceived("after"); // [手順] - "after" が届くまで、20 ミリ秒ごとに送る。

    // Assert
    EXPECT_EQ(POTR_OK, lost_ret); // [確認_正常系 回数=PARAM] - "lost" の送信の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, held_ret); // [確認_正常系 回数=PARAM] - "held" の送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(disconnected);    // [確認_異常系 回数=PARAM] - 切断の通知があること。
    EXPECT_LE(2, requests);       // [確認_異常系 回数=PARAM] - 切断までに、再送を 2 回以上求めたこと。

    // [確認_異常系 回数=PARAM] - 最初の再送の要求から切断の通知までが、10 秒以上であること。(相手の期限の 3 秒を使わないことの確認)
    EXPECT_LE(kDefaultTimeoutMs, waited_ms);

    // [確認_異常系 回数=PARAM] - 切断の前に最後に届いたデータが "ready" であること。("held" を渡していないことの確認)
    EXPECT_EQ("ready", last_before);
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - 切断の後に "after" が届くこと。
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(1, s_logs[kReceiver].disconnected); // [確認_異常系 回数=PARAM] - 切断の通知が 1 回であること。

    // [確認_正常系 回数=PARAM] - 監視を続ける kSender に、切断の通知がないこと。
    EXPECT_EQ(0, s_logs[kSender].disconnected);
}

INSTANTIATE_TEST_SUITE_P(Routes, porterResendTimeoutSelfUnmonitoredTest,
                         Values(RouteParam{kBidirToReceiver, Protection::kCertificate, 0}), route_name);

/** 受信ウィンドウより多くの DATA を続けて失わせ、その後に新しい DATA を送らずに確かめる土台です。 */
class porterResendTimeoutTailTest : public porterResendTimeoutTest
{
  protected:
    static constexpr size_t kWarmUpCount = 16U; /* 失わせる前に送るメッセージの数。 */
    static constexpr int64_t kTailCount = 20;   /* 失わせる DATA の数。受信ウィンドウの 8 個より多い。 */
    static constexpr int64_t kStepMs = 100;     /* 送り直すたびに時計を進める幅 */

    static void setCut(int is_cut, int is_both = 0)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_cut = is_cut;
        s_is_both_cut = is_both;
    }

    /* 相手が範囲を使い切っている間は送り直し、受け付けられた結果を返す。送り直すたびに時計を step_ms だけ進める。 */
    int sendAccepted(const std::string &text, int64_t step_ms)
    {
        const Clock::time_point limit = Clock::now() + std::chrono::milliseconds(kWaitMs);
        int result = send(text);

        while (result == POTR_ERR_FULL && Clock::now() < limit)
        {
            clock.advance(step_ms);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            result = send(text);
        }

        return result;
    }

    /* kTailCount 個の DATA を失わせるまで、時計を進めながら待つ。何も届かない時間が 1 秒を過ぎると、kSender は範囲を破棄する。 */
    bool waitTailLost()
    {
        const Clock::time_point limit = Clock::now() + std::chrono::milliseconds(kWaitMs);

        while (!wait_for([] { return s_cut_data >= kTailCount; }, 20) && Clock::now() < limit)
        {
            clock.advance(kStepMs);
        }

        return wait_for([] { return s_cut_data >= kTailCount; }, 0);
    }

    // [サブ手順 名前=porterResendTimeoutTailTest.receiveLimit]
    // kReceiver が知らせる送出上限を、kSender が受け取るまで待つ。受け取るまでは、4 個までしか続けて送れない。
    void receiveLimit()
    {
        for (size_t i = 0U; i < kWarmUpCount; i++)
        {
            // [状態] - kReceiver が送出上限を知らせるまでに送れる数より多い、900 バイトのメッセージを 16 個送る。
            // [状態確認] - 送信の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK, sendAccepted(std::string(900U, 'w'), 0));
        }

        // [状態確認] - 16 個のメッセージがすべて届くこと。
        ASSERT_TRUE(wait_for([] { return s_logs[kReceiver].data.size() >= kWarmUpCount; }));
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterResendTimeoutTailTest.loseTail]
    // 受信ウィンドウを 8 個として接続し、続けて送る 20 個の DATA を、経路の途切れによってすべて失わせる。
    void loseTail()
    {
        global.window_size = 8U; // [状態] - 2 局の受信ウィンドウと送信ウィンドウを 8 個とする。

        // [サブ手順参照 名前=porterResendTimeoutTest.connect]
        // [状態確認] - connect() で致命的な失敗が発生しないこと。
        ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

        // [サブ手順参照 名前=porterResendTimeoutTailTest.receiveLimit]
        // [状態確認] - receiveLimit() で致命的な失敗が発生しないこと。
        ASSERT_NO_FATAL_FAILURE(receiveLimit());

        // [状態] - 両方の局が渡すパケットを、すべて失わせる。(何も届かない kSender が、範囲を破棄して送り続けるようにするため)
        setCut(1, 1);

        for (int64_t i = 0; i < kTailCount; i++)
        {
            // [状態] - 1 個のデータグラムに 1 個だけ入る、900 バイトのメッセージを 20 個送る。
            // [状態確認] - 送信の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK, sendAccepted(std::string(900U, 't'), kStepMs));
        }

        // [状態確認] - 20 個の DATA を失わせたこと。
        ASSERT_TRUE(waitTailLost());
    }
    // [サブ手順終了]
};

// 受信ウィンドウより多くの DATA が失われ、新しい DATA が続かない場合も、切断を 1 回通知し、その後のデータを受け取れることの確認
// potr-req: id=POTR-DELIVERY-FUNC-002; uuid=837f3cf2-1ca1-4243-8fef-5119c879c390
TEST_P(porterResendTimeoutTailTest, lost_tail_beyond_window_disconnects_and_recovers)
{
    // Arrange
    // [サブ手順参照 名前=porterResendTimeoutTest.SetUp 回数=PARAM]
    // [状態] - 2 局の監視の期限を、切断の通知を待つ上限の 10 秒より長い 30 秒とする。
    global.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kSteppedTimeoutMs));

    // [サブ手順参照 名前=porterResendTimeoutTailTest.loseTail 回数=PARAM]
    // [状態確認] - loseTail() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(loseTail());

    // Pre-Assert

    // Act
    setCut(0); // [手順] - 新しい DATA を送らずに、経路を戻す。

    // [手順] - 切断の通知を待つ。
    const bool disconnected = wait_for([] { return s_logs[kReceiver].disconnected > 0; }, kWaitMs);
    int64_t requests = 0;
    int64_t rejects = 0;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        requests = s_requests;
        rejects = s_rejects;
    }

    const bool recovered = sendUntilReceived("after"); // [手順] - "after" が届くまで、20 ミリ秒ごとに送る。

    // Assert
    EXPECT_LT(0, requests); // [確認_正常系 回数=PARAM] - kReceiver が再送を求めたこと。
    EXPECT_LT(0, rejects);  // [確認_異常系 回数=PARAM] - kSender が、再送できない旨を知らせたこと。

    // [確認_異常系 回数=PARAM] - 期限の 30 秒を待たずに、切断の通知があること。
    EXPECT_TRUE(disconnected);
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - 切断の後に "after" が届くこと。
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(1, s_logs[kReceiver].disconnected); // [確認_異常系 回数=PARAM] - 切断の通知が 1 回であること。
    EXPECT_EQ(2, s_logs[kReceiver].connected);    // [確認_正常系 回数=PARAM] - 接続の通知が 2 回であること。
}

// 受信ウィンドウより多くの DATA と、再送できない旨の通知が失われた場合も、期限で切断を 1 回通知し、その後のデータを受け取れることの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(porterResendTimeoutTailTest, lost_tail_without_reject_disconnects_at_deadline)
{
    // Arrange
    // [サブ手順参照 名前=porterResendTimeoutTest.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterResendTimeoutTest.useClock 回数=PARAM]
    useClock();

    // [サブ手順参照 名前=porterResendTimeoutTailTest.loseTail 回数=PARAM]
    // [状態確認] - loseTail() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(loseTail());

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_reject_lost = 1; // [状態] - kSender が渡す REJECT を失わせる。
    }

    // Pre-Assert

    // Act
    setCut(0); // [手順] - 新しい DATA を送らずに、経路を戻す。

    const bool is_requested = wait_for([] { return s_requests > 0; });

    // [手順] - 期限の 30 秒より前の 20 秒だけ時計を進め、300 ミリ秒の間、切断を通知しないことを確かめる。
    const bool is_alive = advanceWithPings(kBeforeDeadlineMs);
    const bool is_early = wait_for([] { return s_logs[kReceiver].disconnected > 0; }, 300);

    // [手順] - 再送を待つ期限だけが過ぎるように、時計をさらに 15 秒進め、切断の通知を待つ。
    clock.advance(kPastDeadlineMs);
    const bool disconnected = wait_for([] { return s_logs[kReceiver].disconnected > 0; }, kWaitMs);
    int64_t endings = 0;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        endings = s_rejects + s_fins;
        s_is_reject_lost = 0;
    }

    const bool recovered = sendUntilReceived("after"); // [手順] - "after" が届くまで、20 ミリ秒ごとに送る。

    // Assert
    EXPECT_TRUE(is_requested); // [確認_正常系 回数=PARAM] - kReceiver が再送を求めたこと。
    EXPECT_TRUE(is_alive);     // [確認_正常系 回数=PARAM] - 時計を進めた後も、PING が届くこと。
    EXPECT_FALSE(is_early);    // [確認_異常系 回数=PARAM] - 期限の前に、切断の通知がないこと。
    EXPECT_TRUE(disconnected); // [確認_異常系 回数=PARAM] - 期限を過ぎると、切断の通知があること。

    // [確認_異常系 回数=PARAM] - 切断までに、REJECT も FIN も届いていないこと。(期限による切断であることの確認)
    EXPECT_EQ(0, endings);
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - 切断の後に "after" が届くこと。
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(1, s_logs[kReceiver].disconnected); // [確認_異常系 回数=PARAM] - 切断の通知が 1 回であること。
}

INSTANTIATE_TEST_SUITE_P(
    Routes, porterResendTimeoutTailTest,
    Values(RouteParam{kUnicast, Protection::kNone, 0}, RouteParam{kMulticast, Protection::kSharedKey, 0},
           RouteParam{kBidirToReceiver, Protection::kNone, 0}, RouteParam{kServer, Protection::kNone, 0},
           RouteParam{kServer, Protection::kSharedKey, 0}, RouteParam{kServer, Protection::kCertificate, 0},
           RouteParam{kClient, Protection::kNone, 0}),
    route_name);

/** 送ってよい範囲の DATA をすべて失わせ、空きを待つ送信が戻ることを確かめる土台です。 */
class porterResendTimeoutBlockedSendTest : public porterResendTimeoutTailTest
{
  protected:
    static constexpr int64_t kReturnMs = 30000; /* 経路を戻してから、送信が戻るまでに許す時間 */
    static constexpr int64_t kRangeCount = 7;   /* 送ってよい範囲。両端の window_size の 8 から 1 を引いた数。 */

    /* 失わせた DATA の数が増えなくなるまで待つ。送ってよい範囲のすべてを失わせて止まった場合に true を返す。 */
    static bool waitUntilBlocked()
    {
        const Clock::time_point limit = Clock::now() + std::chrono::seconds(10);
        int64_t lost = 0;
        bool is_blocked = false;

        while (!is_blocked && Clock::now() < limit)
        {
            is_blocked = !wait_for([lost] { return s_cut_data > lost; }, 2000) && lost == kRangeCount;
            std::lock_guard<std::mutex> lock(s_mutex);
            lost = s_cut_data;
        }

        return is_blocked;
    }
};

// 送ってよい範囲の DATA がすべて失われた場合も、経路が戻ると再送ですべて届き、空きを待つブロッキング送信が戻ることの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(porterResendTimeoutBlockedSendTest, blocked_send_returns_after_lost_window)
{
    // Arrange
    // [サブ手順参照 名前=porterResendTimeoutTest.SetUp 回数=PARAM]
    global.window_size = 8U;       // [状態] - 2 局の受信ウィンドウと送信ウィンドウを 8 個とする。
    global.send_queue_depth = 16U; // [状態] - 送信キューを 16 個とする。

    // [状態] - 経路を途切れさせている間に監視の期限を過ぎないように、監視の期限を 20 秒とする。
    global.udp_health_timeout = porter_test_time_setting_ms(20000U);

    // [サブ手順参照 名前=porterResendTimeoutTest.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // [サブ手順参照 名前=porterResendTimeoutTailTest.receiveLimit 回数=PARAM]
    // [状態確認] - receiveLimit() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(receiveLimit());
    potr_peer_id peer = POTR_PEER_NA;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        peer = s_logs[kReceiver].peer;
        s_logs[kReceiver].data.clear(); // [状態] - 送出上限を受け取るために送ったメッセージの記録を消す。
    }

    // [状態] - 経路が戻った後に送出上限が進まないように、kReceiver から DATA を送り、いまの送出上限を kSender へ知らせる。
    // [状態確認] - 送信の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(handles.values[kReceiver], peer, "limit", 5U, 0, nullptr));

    // [状態確認] - kSender に "limit" が届くこと。
    ASSERT_TRUE(wait_for([] { return !s_logs[kSender].data.empty(); }));
    setCut(1); // [状態] - kSender が渡すパケットを、すべて失わせる。
    std::vector<std::string> accepted;
    std::atomic<int> is_stopping{0};
    int is_returned = 0; /* s_mutex で守る。 */
    potr_context *const handle = handles.values[kSender];

    // [状態] - 別のスレッドから、900 バイトのメッセージをブロッキング送信で送り続ける。
    std::thread sender(
        [&is_stopping, &is_returned, &accepted, handle]
        {
            size_t sequence = 0U;
            while (is_stopping.load() == 0)
            {
                std::string text = "b" + std::to_string(sequence++);
                text.resize(900U, 'b');
                if (potr_service_send(handle, POTR_PEER_NA, text.data(), text.size(), POTR_SEND_BLOCKING, nullptr) ==
                    POTR_OK)
                {
                    accepted.push_back(text);
                }
            }
            std::lock_guard<std::mutex> lock(s_mutex);
            is_returned = 1;
            s_changed.notify_all();
        });

    // [状態] - 失わせた DATA の数が 2 秒の間増えなくなるまで待つ。
    const bool is_blocked = waitUntilBlocked();
    is_stopping.store(1); // [状態] - 待っている送信が戻ったら、送信をやめるようにする。

    // Pre-Assert

    // Act
    setCut(0); // [手順] - 経路を戻す。
    const bool returned =
        wait_for([&is_returned] { return is_returned != 0; }, kReturnMs); // [手順] - 送信が戻るのを待つ。
    if (!returned)
    {
        (void)handles.close(kSender); /* 送信が戻らない場合も、テストを終えられるようにする。 */
    }

    sender.join();
    const bool recovered = returned && sendUntilReceived("after"); // [手順] - "after" が届くまで、20 ミリ秒ごとに送る。

    // Assert
    // [確認_正常系 回数=PARAM] - 経路が途切れている間に、送ってよい範囲の 7 個だけを失わせ、送信が止まったこと。
    EXPECT_TRUE(is_blocked);
    EXPECT_TRUE(returned);  // [確認_異常系 回数=PARAM] - 待っていた送信が 30 秒以内に戻ること。
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - その後に "after" が届くこと。
    std::lock_guard<std::mutex> lock(s_mutex);

    // [確認_正常系 回数=PARAM] - 送信が成功した連番付きのメッセージが、欠落や重複なく順に届くこと。
    EXPECT_FALSE(accepted.empty());
    const std::vector<std::string> &received = s_logs[kReceiver].data;
    ASSERT_GT(received.size(), accepted.size()); // [確認_正常系 回数=PARAM] - 連番の後に "after" が届くこと。
    accepted.resize(received.size(), "after");
    EXPECT_EQ(accepted, received); // [確認_正常系 回数=PARAM] - 連番の後には "after" だけが届くこと。

    // [確認_正常系 回数=PARAM] - 失わせた DATA が再送で届き、切断を通知していないこと。
    EXPECT_EQ(0, s_logs[kReceiver].disconnected);
}

INSTANTIATE_TEST_SUITE_P(Routes, porterResendTimeoutBlockedSendTest,
                         Values(RouteParam{kBidirToReceiver, Protection::kNone, 0},
                                RouteParam{kServer, Protection::kNone, 0},
                                RouteParam{kServer, Protection::kSharedKey, 0}),
                         route_name);
