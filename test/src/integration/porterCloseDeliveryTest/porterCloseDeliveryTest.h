/**
 *******************************************************************************
 *  @file           porterCloseDeliveryTest.h
 *  @brief          再送を行う UDP の送信と、閉じるときの確認を、実ソケットで確かめる結合テストの土台です。
 *  @author         Tetsuo Honda
 *  @date           2026/12/31
 *  @version        1.0.0
 *
 *  1 つのプロセスで、データを送る局 (kSender) と、受け取る局 (1 から kMaxReceivers) を開きます。\n
 *  受け取る局へ届くパケットは、その局が読むときに、受け取る局が送るパケットは、OS へ渡すときに、指定に従って捨てます。\n
 *  そのため、同じ宛先を使う multicast と broadcast でも、受け取る局ごとに失わせられます。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef PORTER_CLOSE_DELIVERY_TEST_H
#define PORTER_CLOSE_DELIVERY_TEST_H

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
#include <cplat/net/socket.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <numeric>
#include <ostream>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using Clock = std::chrono::steady_clock;

constexpr int kMaxReceivers = 5;
constexpr int kStations = kMaxReceivers + 1;
constexpr size_t kMessageSize = 1000U;    /* 1 個の DATA に 1 件だけを載せる、メッセージの大きさ */
constexpr size_t kFragmentedSize = 3000U; /* 3 個の DATA に分かれる、メッセージの大きさ */
constexpr int64_t kWaitMs = 15000;        /* 通知を待つ上限 */
constexpr int64_t kSilenceMinMs = 900;    /* 相手から何も届かない場合に待つ 1 秒の、測定の下限 */
constexpr int64_t kSilenceMaxMs = 3000;   /* 同じく、処理の遅れを見込んだ上限 */
constexpr int64_t kSilenceOnceMs = 1800;  /* 1 秒の待機を 2 回は行っていないと判断できる上限 */
constexpr int64_t kShortTimeoutMs = 1000; /* 監視の期限を切らす場合の health_timeout */
constexpr int64_t kConfirmedMs = 1200;    /* 送るのを止めてから、送信側が、届いたことを確かめ終えるまで待つ時間 */
constexpr int64_t kReportedMs = 500;      /* 受信者の、周期の通知が届くまで待つ時間 */

/** 再送を行う UDP の通信種別です。 */
struct Route
{
    const char *name;
    potr_type type;
    int receiver_count;       /* 受け取る局の数 */
    int64_t is_to_server = 0; /* N 対 1 で、相手がデータを送り、サーバーが受け取るか。0 の場合は、サーバーが送る */
};

inline void PrintTo(const Route &route, std::ostream *os)
{
    *os << route.name;
}

inline std::string route_name(const testing::TestParamInfo<Route> &param_info)
{
    return param_info.param.name;
}

constexpr Route kUnicast = {"unicast", POTR_TYPE_UNICAST, 1};
constexpr Route kMulticast = {"multicast", POTR_TYPE_MULTICAST, 3};
constexpr Route kBroadcast = {"broadcast", POTR_TYPE_BROADCAST, 3};
constexpr Route kBidir = {"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 1};
constexpr Route kServer = {"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 3};
constexpr Route kToServer = {"unicast_bidir_n1_to_server", POTR_TYPE_UNICAST_BIDIR_N1, 1, 1};

inline bool is_bidirectional(potr_type type)
{
    return type == POTR_TYPE_UNICAST_BIDIR || type == POTR_TYPE_UNICAST_BIDIR_N1;
}

/* N 対 1 のサーバーが送る経路か。 */
inline bool is_from_server(const Route &route)
{
    return route.type == POTR_TYPE_UNICAST_BIDIR_N1 && route.is_to_server == 0;
}

/** 証明書認証に使うファイルです。送る局と受け取る局は、別の証明書を使います。 */
struct CertificateFiles
{
    std::string certificate;
    std::string key;
    std::string authority;
    std::array<const char *, 2> names{"porter.test", "urn:porter:peer"};

    explicit CertificateFiles(const std::string &identity)
    {
        std::filesystem::path source = std::filesystem::path(__FILE__).parent_path();

        if (source.empty())
        {
            source = std::filesystem::current_path();
        }

        const std::filesystem::path directory =
            source.parent_path().parent_path() / "libporter" / "potrAuthTest" / "data";

        certificate = (directory / (identity + ".pem")).string();
        key = (directory / (identity + "-key.pem")).string();
        authority = (directory / "ca.pem").string();
    }
};

/** 受け取る局との間で渡す 1 個のパケットです。 */
struct Wire
{
    int station;        /* 受け取る局の番号 */
    int is_to_receiver; /* 受け取る局へ向かうパケットか */
    uint32_t flags;
    uint32_t seq;
    int64_t number;         /* 載っているメッセージの番号。メッセージの先頭を載せた DATA でなければ -1 */
    uint32_t element_flags; /* 先頭のペイロード エレメントのフラグ。DATA でなければ 0 */
    int _pad;               /**< 8 [byte] アラインメント用の明示パディング。 */
    uint8_t *payload;       /* 書き換えると、受け取る局が、書き換えた内容を読む */
    size_t payload_size;
    const uint8_t *data; /* パケットの全体 */
    size_t size;
};

/** パケットを渡す場合に true、捨てる場合に false を返します。s_mutex を保持して呼びます。 */
using Filter = std::function<bool(const Wire &)>;

/** 1 つの局が受けた通知と、届いたパケットの記録です。 */
struct StationLog
{
    std::vector<uint32_t> numbers; /* 通知されたメッセージの番号 */
    potr_peer_id peer = POTR_PEER_NA;
    int64_t connected = 0;
    int64_t disconnected = 0;
    int64_t newest = -1; /* 捨てたものも含め、この局へ届いた最も新しい番号 */
    int64_t packets = 0; /* 捨てたものも含め、この局へ届いた DATA の数 */
};

/** 送る局を閉じた結果です。 */
struct CloseResult
{
    int ret;
    int _pad; /**< 8 [byte] アラインメント用の明示パディング。 */
    int64_t elapsed_ms;
    std::string trace; /* 確かめられないデータがあったことを知らせる警告。出ていなければ空 */
};

inline std::mutex s_mutex;
inline std::condition_variable s_changed;
inline station_tracker s_stations;
inline StationLog s_logs[kStations];
inline Filter s_filter;
using DataObserver = std::function<void(uint32_t, const cplat_ipv4_endpoint *)>;
inline DataObserver s_on_data;                   /* 単発と一括に共通の、送る局が DATA を OS へ渡す直前の観測 */
inline std::vector<std::vector<uint8_t>> s_held; /* 後で送り直すために残した、受け取る局 1 のパケット */
inline std::vector<std::string> s_close_traces;
inline std::vector<size_t> s_replayed_sizes; /* 再投入で OS が受け付けた長さ。送出失敗時は 0 */
inline int s_is_replaying = 0;               /* 残したパケットを、受け取る局 1 が次に送るときに送り直すか */
inline int s_is_continuation_held = 0;       /* 送る局が、メッセージの続きを載せた DATA を渡すのを止めるか */

inline bool wait_for(const std::function<bool()> &condition, int64_t timeout_ms = kWaitMs)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::milliseconds(timeout_ms), condition);
}

inline void sleep_ms(int64_t milliseconds)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

inline int64_t elapsed_since(Clock::time_point from)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from).count();
}

inline void set_filter(Filter filter)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_filter = std::move(filter);
}

template <int Station> void record_event(int64_t, potr_peer_id peer, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    StationLog &log = s_logs[Station];

    if (event == POTR_EVENT_CONNECTED)
    {
        log.connected++;
        log.peer = peer;
    }

    log.disconnected += (event == POTR_EVENT_DISCONNECTED) ? 1 : 0;

    if (event == POTR_EVENT_DATA)
    {
        uint32_t number = UINT32_MAX;

        if (size >= sizeof(number))
        {
            std::memcpy(&number, data, sizeof(number));
        }

        log.numbers.push_back(number);
    }

    s_changed.notify_all();
}

const potr_recv_fn kCallbacks[kStations] = {record_event<0>, record_event<1>, record_event<2>,
                                            record_event<3>, record_event<4>, record_event<5>};

/* 1 個のパケットの内容を読み取る。 */
inline Wire read_wire(int station, int is_to_receiver, uint8_t *data, size_t size)
{
    Wire wire = {station, is_to_receiver, 0U, 0U, -1, 0U, 0, nullptr, 0U, data, size};

    wire.flags = packet_flags(data, size, &wire.seq);

    if (size >= POTR_PACKET_HEADER_SIZE)
    {
        wire.payload = data + POTR_PACKET_HEADER_SIZE;
        wire.payload_size = size - POTR_PACKET_HEADER_SIZE;
    }

    if ((wire.flags & POTR_FLAG_DATA) != 0U && wire.payload_size >= POTR_PAYLOAD_ELEM_HDR_SIZE + sizeof(uint32_t))
    {
        wire.element_flags = (static_cast<uint32_t>(wire.payload[0]) << 8U) | wire.payload[1];

        if ((wire.element_flags & (POTR_FLAG_CONTINUATION | POTR_FLAG_COMPRESSED)) == 0U)
        {
            uint32_t number = 0U;

            std::memcpy(&number, wire.payload + POTR_PAYLOAD_ELEM_HDR_SIZE, sizeof(number));
            wire.number = number;
        }
    }

    return wire;
}

/* 問い合わせのパケットか。 */
inline bool is_query(const Wire &wire)
{
    return (wire.flags & POTR_FLAG_FLOW_CONTROL) != 0U && wire.payload_size > 0U &&
           wire.payload[0] == POTR_FLOW_CONTROL_STATE_QUERY;
}

/* 受け取る局の状態を知らせるパケットか。範囲の通知と、受信報告が当てはまる。 */
inline bool is_notice(const Wire &wire)
{
    return wire.is_to_receiver == 0 && (wire.flags & (POTR_FLAG_FLOW_CONTROL | POTR_FLAG_REPORT)) != 0U;
}

/* パケットを渡すかを決め、届いた番号を記録する。 */
inline bool pass(int station, int is_to_receiver, uint8_t *data, size_t size)
{
    const Wire wire = read_wire(station, is_to_receiver, data, size);
    std::lock_guard<std::mutex> lock(s_mutex);

    if (is_to_receiver != 0 && (wire.flags & POTR_FLAG_DATA) != 0U)
    {
        s_logs[station].newest = (std::max)(s_logs[station].newest, wire.number);
        s_logs[station].packets++;
        s_changed.notify_all();
    }

    return !s_filter || s_filter(wire);
}

/* 送る局が、メッセージの続きを載せた DATA を渡すのを、指定に従って止める。 */
inline void hold_continuation(const void *data, size_t size)
{
    std::vector<uint8_t> copy(static_cast<const uint8_t *>(data), static_cast<const uint8_t *>(data) + size);
    const Wire wire = read_wire(kSender, 0, copy.data(), copy.size());
    std::unique_lock<std::mutex> lock(s_mutex);

    if ((wire.element_flags & POTR_FLAG_CONTINUATION) != 0U)
    {
        (void)s_changed.wait_for(lock, std::chrono::milliseconds(kWaitMs), [] { return s_is_continuation_held == 0; });
    }
}

inline int send_datagram(cplat_socket_watch *watch, const void *data, size_t size, const cplat_ipv4_endpoint *endpoint,
                         size_t *sent, cplat_error *detail)
{
    const int station = s_stations.station_of(watch);

    if (station == kSender)
    {
        hold_continuation(data, size);
        uint32_t seq = 0U;
        if ((packet_flags(data, size, &seq) & POTR_FLAG_DATA) != 0U)
        {
            DataObserver observe;

            {
                std::lock_guard<std::mutex> lock(s_mutex);
                observe = s_on_data;
            }

            if (observe)
            {
                observe(seq, endpoint);
            }
        }
    }

    if (station > kSender)
    {
        std::vector<uint8_t> copy(static_cast<const uint8_t *>(data), static_cast<const uint8_t *>(data) + size);
        std::vector<std::vector<uint8_t>> held;

        if (station == 1)
        {
            std::lock_guard<std::mutex> lock(s_mutex);

            if (s_is_replaying != 0)
            {
                held.swap(s_held);
                s_changed.notify_all();
            }
        }

        for (const std::vector<uint8_t> &each : held)
        {
            size_t held_sent = 0U;

            const int result =
                delegate_real_cplat_socket_watch_sendto(watch, each.data(), each.size(), endpoint, &held_sent, nullptr);
            std::lock_guard<std::mutex> lock(s_mutex);
            s_replayed_sizes.push_back(result == CPLAT_OK ? held_sent : 0U);
            s_changed.notify_all();
        }

        if (!pass(station, 0, copy.data(), copy.size()))
        {
            *sent = size;

            return CPLAT_OK;
        }
    }

    return delegate_real_cplat_socket_watch_sendto(watch, data, size, endpoint, sent, detail);
}

/* 一括の送信を、データグラムごとの送信に置き換える。 */
inline int send_datagrams(cplat_socket_watch *watch, const cplat_socket_datagram *datagrams, size_t count,
                          size_t *sent_count, cplat_error *detail)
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

/* 受け取る局が読むパケットを、指定に従って捨てる。捨てた場合は、続けて次のパケットを読む。 */
inline int receive_datagram(cplat_socket sock, void *buf, size_t size, cplat_ipv4_endpoint *endpoint, size_t *received,
                            cplat_error *detail)
{
    const int station = s_stations.station_of_socket(sock);

    for (;;)
    {
        const int result = delegate_real_cplat_socket_recvfrom(sock, buf, size, endpoint, received, detail);

        if (result != CPLAT_OK || station <= kSender || pass(station, 1, static_cast<uint8_t *>(buf), *received))
        {
            return result;
        }
    }
}

/* 診断の出力のうち、閉じるときの警告を記録する。 */
inline int record_trace(cplat_tracer *tracer, cplat_trace_level level, const cplat_utc_time *timestamp,
                        const char *text)
{
    if (text != nullptr && std::strstr(text, "UDP close with unconfirmed data") != nullptr)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_close_traces.emplace_back(text);
    }

    return delegate_real_cplat_tracer_writef_at(tracer, level, timestamp, text);
}

/** 開いた局です。テストが途中で終わった場合も、mock を破棄する前に閉じます。 */
struct Handles
{
    potr_context *values[kStations] = {};

    Handles() = default;
    Handles(const Handles &) = delete;
    Handles &operator=(const Handles &) = delete;

    ~Handles()
    {
        for (int station = 0; station < kStations; station++)
        {
            (void)close(station); /* 後始末のため、戻り値は明示的に破棄する。 */
        }
    }

    int close(int station)
    {
        potr_context *const handle = values[station];

        values[station] = nullptr;

        return (handle != nullptr) ? potr_service_close(handle) : POTR_OK;
    }
};

/** データを送る局と、受け取る局を開き、パケットを選んで失わせる土台です。 */
class porterCloseDeliveryFixture : public testing::Test
{
  protected:
    // [サブ手順 名前=porterCloseDeliveryFixture.SetUp]
    void SetUp() override
    {
        {
            std::lock_guard<std::mutex> lock(s_mutex);

            for (StationLog &log : s_logs)
            {
                log = StationLog{};
            }

            s_filter = nullptr;
            s_on_data = nullptr;
            s_held.clear();
            s_replayed_sizes.clear();
            s_close_traces.clear();
            s_is_replaying = 0;
            s_is_continuation_held = 0;
        }

        // [状態] - ソケットを開いた局を記録するように、mock_cplat の既定動作を設定する。
        s_stations.install(mock_cplat);

        // [状態] - cplat_socket_watch_sendto() から、受け取る局のパケットを指定に従って失わせ、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat,
                cplat_socket_watch_sendto(testing::_, testing::_, testing::_, testing::_, testing::_, testing::_))
            .WillByDefault(send_datagram);

        // [状態] - cplat_socket_watch_sendto_multi() から、同じ規則で 1 個ずつ渡した結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto_multi(testing::_, testing::_, testing::_, testing::_, testing::_))
            .WillByDefault(send_datagrams);

        // [状態] - cplat_socket_recvfrom() から、受け取る局へ届いたパケットを指定に従って失わせ、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat,
                cplat_socket_recvfrom(testing::_, testing::_, testing::_, testing::_, testing::_, testing::_))
            .WillByDefault(receive_datagram);

        // [状態] - cplat_tracer_writef_at() から、閉じるときの警告を記録し、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_tracer_writef_at(testing::_, testing::_, testing::_, testing::_))
            .WillByDefault(record_trace);
        porter_test_init_global_time_settings(global);
        global.window_size = 64U;
        global.max_payload = 1376U;
        global.max_message_size = 65535U;
        global.send_queue_depth = 1024U;
        global.udp_health_interval = porter_test_time_setting_ms(100U);
        global.udp_health_timeout = porter_test_time_setting_ms(10000U);
        receiver_global = global;

        // [状態] - 局が使うポートを allocateTestPorts() で 6 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(static_cast<size_t>(kStations), ports));

        // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());
    }
    // [サブ手順終了]

    void TearDown() override
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        s_filter = nullptr;
        s_is_continuation_held = 0;
        s_changed.notify_all();
    }

    /* 両方の局の、監視の期限を変える。 */
    void setHealth(int64_t interval_ms, int64_t timeout_ms)
    {
        for (potr_global_config *each : {&global, &receiver_global})
        {
            each->udp_health_interval = porter_test_time_setting_ms(static_cast<uint64_t>(interval_ms));
            each->udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(timeout_ms));
        }
    }

    /* 遅い受信者を待つのをやめることと、遅い相手を切断することを止める。 */
    void disableExclusion()
    {
        global.flow_control_excluded_receiver_count = POTR_FLOW_CONTROL_DISABLED;
        global.flow_control_excluded_receiver_percent = POTR_FLOW_CONTROL_DISABLED;
    }

    // [サブ手順 名前=porterCloseDeliveryFixture.openStation]
    // route の通信種別で、station の局を開く。
    void openStation(const Route &route, int station)
    {
        const bool is_sending = station == kSender;
        potr_service_def service = {};
        potr_role role = is_sending ? POTR_ROLE_SENDER : POTR_ROLE_RECEIVER;

        porter_test_init_service_time_settings(service);
        service.service_id = 7602;
        service.type = route.type;
        service.dst_port = ports[0];
        service.ttl = 1U;
        service.max_peers = static_cast<uint16_t>(kMaxReceivers + 1);
        service.send_rate_limit = is_sending ? send_rate_limit : 0U;
        service.send_burst_size = (is_sending && send_rate_limit != 0U) ? 2000U : 0U;
        cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
        cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

        if (route.type == POTR_TYPE_UNICAST || route.type == POTR_TYPE_UNICAST_BIDIR)
        {
            service.src_port = ports[1];
        }

        if (uses_certificate != 0 && route.type == POTR_TYPE_MULTICAST)
        {
            /* 証明書認証では、受信役が、送信役の送信元ポートへ認証を始めるため、両方の役に同じ値を指定する。 */
            service.src_port = ports[1];
        }

        if (route.type == POTR_TYPE_MULTICAST)
        {
            cplat_strcpy(service.multicast_group, sizeof(service.multicast_group), "239.255.76.2");
        }

        if (route.type == POTR_TYPE_BROADCAST)
        {
            cplat_strcpy(service.broadcast_addr, sizeof(service.broadcast_addr), "127.255.255.255");
            service.dst_addr[0][0] = '\0';
        }

        if (route.is_to_server != 0 && is_sending)
        {
            /* 送る局は、unicast_bidir の送信役として、サーバーへ接続する。 */
            service.type = POTR_TYPE_UNICAST_BIDIR;
            service.src_port = ports[1];
        }

        if (is_from_server(route))
        {
            /* サーバーが送る局である。受け取る局は、unicast_bidir の送信役として、サーバーへ接続する。 */
            role = is_sending ? POTR_ROLE_RECEIVER : POTR_ROLE_SENDER;

            if (!is_sending)
            {
                service.type = POTR_TYPE_UNICAST_BIDIR;
                service.src_port = ports[static_cast<size_t>(station)];
            }
        }

        if (uses_certificate != 0)
        {
            CertificateFiles &files = is_sending ? sender_files : receiver_files;

            service.auth = POTR_AUTH_CERT;
            service.cert_file = files.certificate.c_str();
            service.key_file = files.key.c_str();
            service.ca_file = files.authority.c_str();
            service.peer_names = files.names.data();
            service.peer_name_count = files.names.size();
        }

        const bool has_callback = !is_sending || is_bidirectional(route.type);

        s_stations.set_opening(station);

        // [状態] - route の通信種別で、station の局を開く。
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(is_sending ? &global : &receiver_global, &service, role, 0U, nullptr, 0U,
                                             nullptr, 0U, has_callback ? kCallbacks[station] : nullptr,
                                             &handles.values[station], nullptr));
        is_server = is_from_server(route) ? 1 : 0;
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterCloseDeliveryFixture.openAll]
    // 受け取る局をすべて開いてから送る局を開き、つながるまで待つ。N 対 1 では、サーバーを先に開き、相手を 1 つずつつなげる。
    void openAll(const Route &route)
    {
        if (is_from_server(route))
        {
            // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation]
            // [状態確認] - openStation() で致命的な失敗が発生しないこと。
            ASSERT_NO_FATAL_FAILURE(openStation(route, kSender));
        }

        for (int station = 1; station <= route.receiver_count; station++)
        {
            // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation]
            // [状態確認] - openStation() で致命的な失敗が発生しないこと。
            ASSERT_NO_FATAL_FAILURE(openStation(route, station));

            if (is_from_server(route))
            {
                // [状態確認] - サーバーが、station の局の接続の通知を受けること。
                ASSERT_TRUE(wait_for([station] { return s_logs[kSender].connected == station; }));
                std::lock_guard<std::mutex> lock(s_mutex);
                peers[station] = s_logs[kSender].peer;
            }
        }

        if (!is_from_server(route))
        {
            // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation]
            // [状態確認] - openStation() で致命的な失敗が発生しないこと。
            ASSERT_NO_FATAL_FAILURE(openStation(route, kSender));
        }

        if (route.type == POTR_TYPE_UNICAST_BIDIR || route.is_to_server != 0)
        {
            // [状態確認] - 送る局が、接続の通知を受けること。
            ASSERT_TRUE(wait_for([] { return s_logs[kSender].connected == 1; }));
        }
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterCloseDeliveryFixture.connect]
    // すべての局を開き、最初のメッセージ (番号 0) が、受け取る局のすべてに届くまで待つ。
    void connect(const Route &route)
    {
        // [サブ手順参照 名前=porterCloseDeliveryFixture.openAll]
        // [状態確認] - openAll() で致命的な失敗が発生しないこと。
        ASSERT_NO_FATAL_FAILURE(openAll(route));

        // [状態] - つながった直後に、番号 0 のメッセージを 1 回だけ送る。
        // [状態確認] - 送信の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, sendNumber());

        // [状態確認] - 受け取る局のすべてに、番号 0 が届くこと。(つながった直後のデータが失われないことの確認)
        ASSERT_TRUE(waitReceived(1, route.receiver_count));
    }
    // [サブ手順終了]

    /*
     * 次の番号のメッセージを 1 件送る。flags を省略すると、待ち合わせを指定しない。受け付けた場合だけ番号を進める。
     * N 対 1 の全員宛は、範囲を使い切った相手が 1 つでもあると、送信キューの空きによらず POTR_ERR_FULL になる。
     * 送り直すのは利用側の役目のため、N 対 1 では、受け付けられるまで 1 ミリ秒ごとに送り直す。
     */
    int sendNumber(size_t size = kMessageSize, int flags = 0)
    {
        std::vector<uint8_t> message(size, 0U);
        const potr_peer_id peer = (is_server != 0) ? POTR_PEER_ALL : POTR_PEER_NA;
        const Clock::time_point started = Clock::now();

        std::memcpy(message.data(), &next_number, sizeof(next_number));

        int ret = potr_service_send(handles.values[kSender], peer, message.data(), message.size(), flags, nullptr);

        while (is_server != 0 && ret == POTR_ERR_FULL && elapsed_since(started) < kWaitMs)
        {
            sleep_ms(1);
            ret = potr_service_send(handles.values[kSender], peer, message.data(), message.size(), flags, nullptr);
        }

        next_number += (ret == POTR_OK) ? 1U : 0U;

        return ret;
    }

    /* 続く番号のメッセージを count 件送り、最後まで受け付けられなかった数を返す。 */
    int sendNumbers(int count, size_t size = kMessageSize)
    {
        int failures = 0;

        for (int i = 0; i < count; i++)
        {
            failures += (sendNumber(size) == POTR_OK) ? 0 : 1;
        }

        return failures;
    }

    /* first から last の局のすべてに、最後に送った番号が届くまで待つ。 */
    bool waitReceived(int first, int last) const
    {
        const uint32_t newest = next_number - 1U;

        return wait_for(
            [first, last, newest]
            {
                return std::all_of(s_logs + first, s_logs + last + 1, [newest](const StationLog &log)
                                   { return !log.numbers.empty() && log.numbers.back() == newest; });
            });
    }

    /* 新しい番号のメッセージが station の局に届くまで、20 ミリ秒ごとに送る。 */
    bool sendUntilReceived(int station)
    {
        const Clock::time_point started = Clock::now();

        while (elapsed_since(started) < kWaitMs)
        {
            const int ret = sendNumber();
            const uint32_t newest = next_number - 1U;

            if (ret == POTR_OK &&
                wait_for([station, newest]
                         { return !s_logs[station].numbers.empty() && s_logs[station].numbers.back() == newest; }, 20))
            {
                return true;
            }

            if (ret != POTR_OK)
            {
                sleep_ms(20);
            }
        }

        return false;
    }

    /* 番号 first から、最後に送った番号までの列を返す。 */
    std::vector<uint32_t> numbersFrom(uint32_t first) const
    {
        std::vector<uint32_t> numbers(next_number - first);

        std::iota(numbers.begin(), numbers.end(), first);

        return numbers;
    }

    /* first から last の局に届いた番号の列を、局ごとに返す。 */
    static std::vector<std::vector<uint32_t>> receivedBy(int first, int last)
    {
        std::vector<std::vector<uint32_t>> received;
        std::lock_guard<std::mutex> lock(s_mutex);

        for (int station = first; station <= last; station++)
        {
            received.push_back(s_logs[station].numbers);
        }

        return received;
    }

    /* 番号 0 から最後に送った番号までを、count 個の局がすべて受け取った場合の、receivedBy() の結果を返す。 */
    std::vector<std::vector<uint32_t>> allReceived(int count) const
    {
        return std::vector<std::vector<uint32_t>>(static_cast<size_t>(count), numbersFrom(0U));
    }

    static int64_t disconnectedCount(int station)
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        return s_logs[station].disconnected;
    }

    /* 送る局を閉じ、戻り値、かかった時間、閉じるときの警告を返す。 */
    CloseResult closeSender()
    {
        CloseResult result = {POTR_ERR_UNKNOWN, 0, 0, ""};
        const Clock::time_point started = Clock::now();

        result.ret = handles.close(kSender);
        result.elapsed_ms = elapsed_since(started);
        std::lock_guard<std::mutex> lock(s_mutex);
        result.trace = s_close_traces.empty() ? "" : s_close_traces.back();

        return result;
    }

    /* mock_cplat より先に局を閉じるため、handles を後に宣言する。 */
    testing::NiceMock<Mock_cplat> mock_cplat;
    potr_global_config global = {};          /* 送る局の設定 */
    potr_global_config receiver_global = {}; /* 受け取る局の設定 */
    std::vector<uint16_t> ports;
    uint64_t send_rate_limit = 0U; /* 送る局の、送信の速さの上限 */
    potr_peer_id peers[kStations] = {};
    uint32_t next_number = 0U;    /* 次に送るメッセージの番号 */
    int is_server = 0;            /* 送る局が、N 対 1 のサーバーか */
    int64_t uses_certificate = 0; /* 相手を証明書で認証するか */
    CertificateFiles sender_files{"server"};
    CertificateFiles receiver_files{"client"};
    Handles handles;
};

/* すべての向きで、パケットを捨てる。 */
inline Filter drop_everything()
{
    return [](const Wire &) { return false; };
}

/* 受け取る局が送るパケットを、すべて捨てる。 */
inline Filter drop_from_receivers()
{
    return [](const Wire &wire) { return wire.is_to_receiver != 0; };
}

/* 受け取る局へ届くパケットを、すべて捨てる。 */
inline Filter drop_to_receivers()
{
    return [](const Wire &wire) { return wire.is_to_receiver == 0; };
}

/* 番号が first 以上 last 以下の DATA を、局ごと、番号ごとに、1 回だけ捨てる。捨てた数を *count に加える。 */
inline Filter drop_first_time(uint32_t first, uint32_t last, const std::shared_ptr<int64_t> &count)
{
    const auto seen = std::make_shared<std::set<std::pair<int, int64_t>>>();

    return [first, last, count, seen](const Wire &wire)
    {
        if (wire.is_to_receiver == 0 || wire.number < static_cast<int64_t>(first) ||
            wire.number > static_cast<int64_t>(last) || !seen->insert({wire.station, wire.number}).second)
        {
            return true;
        }

        (*count)++;

        return false;
    };
}

#endif /* PORTER_CLOSE_DELIVERY_TEST_H */
