/**
 *******************************************************************************
 *  @file           payloadLimitTest.cc
 *  @brief          1 パケットの大きさを MTU と相手の値に合わせることの結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/23
 *  @version        1.0.0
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

#if defined(PLATFORM_LINUX)

    #include <cplat/base/macro.h>
    #include <cplat/crt/string.h>
    #include <cplat/net/endpoint.h>
    #include <cplat/net/socket.h>
    #include <algorithm>
    #include <atomic>
    #include <chrono>
    #include <condition_variable>
    #include <cstdint>
    #include <functional>
    #include <iterator>
    #include <map>
    #include <mutex>
    #include <ostream>
    #include <string>
    #include <thread>
    #include <utility>
    #include <vector>

using namespace testing;

namespace
{

constexpr uint32_t kIpUdpHeader = 28U;
constexpr uint32_t kHeaderTotal = kIpUdpHeader + POTR_PACKET_HEADER_SIZE;
constexpr size_t kStations = 3U;
const char *const kGroupAddresses[kStations] = {"127.0.21.1", "127.0.22.1", "127.0.23.1"};

/* 局に届いた 1 個のデータグラム。 */
struct Arrival
{
    uint32_t flags;
    uint32_t payload_size;
};

/* 1 局の構成と、届いたパケットと通知の記録。s_mutex で保護する。 */
struct Station
{
    uint32_t mtu = 1500U;
    int drop_all = 0; /* 届いたパケットをすべて捨てる (相手の値が届く時期を遅らせる)。 */
    int drop_fin = 0; /* FIN だけを捨てる (相手の電源断を模す)。 */
    int connected = 0;
    int disconnected = 0;
    int reports = 0;
    potr_peer_id last_peer = POTR_PEER_NA;
    std::map<potr_peer_id, int> peers;
    std::vector<std::vector<uint8_t>> received;
    std::vector<Arrival> data_arrivals;
};

std::mutex s_mutex;
std::condition_variable s_changed;
Station s_stations[kStations];
std::map<cplat_socket, size_t> s_owner; /* ソケットを開いた局。 */
size_t s_opening = 0U;                  /* いま開いている局。 */

template <size_t Index> void on_event(int64_t, potr_peer_id peer_id, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    Station &station = s_stations[Index];

    if (event == POTR_EVENT_DATA)
    {
        const uint8_t *bytes = static_cast<const uint8_t *>(data);
        station.received.emplace_back(bytes, bytes + size);
    }
    else if (event == POTR_EVENT_CONNECTED)
    {
        station.connected++;
        station.last_peer = peer_id;
        station.peers[peer_id]++;
    }
    else if (event == POTR_EVENT_DISCONNECTED)
    {
        station.disconnected++;
    }
    s_changed.notify_all();
}

const potr_recv_fn kCallbacks[kStations] = {on_event<0U>, on_event<1U>, on_event<2U>};

bool wait_for(const std::function<bool()> &condition, int64_t timeout_ms = 10000)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::milliseconds(timeout_ms), condition);
}

std::vector<uint8_t> make_message(size_t size, uint32_t number)
{
    std::vector<uint8_t> message(size);

    for (size_t i = 0U; i < size; i++)
    {
        message[i] = static_cast<uint8_t>(number * 31U + i * 7U + (i >> 8U));
    }
    return message;
}

bool is_oneway(potr_type type)
{
    return type == POTR_TYPE_UNICAST || type == POTR_TYPE_MULTICAST || type == POTR_TYPE_BROADCAST;
}

bool is_oneway_raw(potr_type type)
{
    return type == POTR_TYPE_UNICAST_RAW || type == POTR_TYPE_MULTICAST_RAW || type == POTR_TYPE_BROADCAST_RAW;
}

bool is_tcp(potr_type type)
{
    return type == POTR_TYPE_TCP || type == POTR_TYPE_TCP_BIDIR;
}

bool is_bidirectional(potr_type type)
{
    return type == POTR_TYPE_UNICAST_BIDIR || type == POTR_TYPE_UNICAST_BIDIR_N1 ||
           type == POTR_TYPE_UNICAST_RAW_GROUP || type == POTR_TYPE_TCP_BIDIR;
}

/* 認証タグを含む、自局の上限。 */
uint32_t own_limit(potr_type type, uint32_t mtu, uint32_t max_payload)
{
    return is_tcp(type) ? max_payload : (std::min)(max_payload, mtu - kHeaderTotal);
}

/** 両端の MTU と max_payload の組み合わせです。 */
struct LimitCase
{
    const char *name;
    potr_type type;
    uint32_t mtu[2];
    uint32_t max_payload[2];
    int encrypt;
};

void PrintTo(const LimitCase &, std::ostream *);
void PrintTo(const LimitCase &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", mtu: " << p.mtu[0] << "/" << p.mtu[1]
        << ", max_payload: " << p.max_payload[0] << "/" << p.max_payload[1] << ", encrypt: " << p.encrypt;
}

/*
 * MTU (1,500、9,000、1,400) と max_payload (省略、512、8,876) を両端で組み合わせる。
 * 4 個の因子のどの 2 つを選んでも、すべての組が 1 回ずつ現れる 9 通りとする。
 */
std::vector<LimitCase> limit_cases()
{
    static const uint32_t kMtu[] = {1500U, 9000U, 1400U};
    static const uint32_t kPayload[] = {POTR_DEFAULT_MAX_PAYLOAD, 512U, 8876U};
    static const size_t kRows[9][4] = {{0U, 0U, 0U, 0U}, {0U, 1U, 1U, 1U}, {0U, 2U, 2U, 2U},
                                       {1U, 0U, 1U, 2U}, {1U, 1U, 2U, 0U}, {1U, 2U, 0U, 1U},
                                       {2U, 0U, 2U, 1U}, {2U, 1U, 0U, 2U}, {2U, 2U, 1U, 0U}};
    static const std::pair<const char *, potr_type> kTypes[] = {{"unicast", POTR_TYPE_UNICAST},
                                                                {"unicast_raw", POTR_TYPE_UNICAST_RAW},
                                                                {"multicast", POTR_TYPE_MULTICAST},
                                                                {"multicast_raw", POTR_TYPE_MULTICAST_RAW},
                                                                {"broadcast", POTR_TYPE_BROADCAST},
                                                                {"broadcast_raw", POTR_TYPE_BROADCAST_RAW},
                                                                {"unicast_bidir", POTR_TYPE_UNICAST_BIDIR},
                                                                {"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1},
                                                                {"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP},
                                                                {"tcp", POTR_TYPE_TCP},
                                                                {"tcp_bidir", POTR_TYPE_TCP_BIDIR}};
    std::vector<LimitCase> cases;

    for (const auto &type : kTypes)
    {
        for (size_t row = 0U; row < 9U; row++)
        {
            cases.push_back(LimitCase{type.first,
                                      type.second,
                                      {kMtu[kRows[row][0]], kMtu[kRows[row][1]]},
                                      {kPayload[kRows[row][2]], kPayload[kRows[row][3]]},
                                      static_cast<int>(row % 2U)});
        }
    }
    return cases;
}

} // namespace

// 1 つのプロセスで複数の局を開き、NIC の MTU と、MTU を超えるデータグラムの消失を模擬する fixture。
class payloadLimitFixture : public Test
{
  protected:
    // [サブ手順 名前=payloadLimitFixture.SetUp]
    void SetUp() override
    {
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            for (Station &station : s_stations)
            {
                station = Station{};
            }
            s_owner.clear();
        }
        // [状態] - cplat_net_local_ipv4_mtu() から、いま開いている局の MTU を設定して CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_net_local_ipv4_mtu(_, _))
            .WillByDefault(
                [](uint32_t, uint32_t *mtu_out)
                {
                    std::lock_guard<std::mutex> lock(s_mutex);
                    *mtu_out = s_stations[s_opening].mtu;
                    return CPLAT_OK;
                });
        // [状態] - cplat_net_local_ipv4_addresses() から、unicast_raw_group の局のアドレスを返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _))
            .WillByDefault(
                [](uint32_t *addresses, size_t capacity, size_t *count)
                {
                    *count = kStations;
                    for (size_t i = 0U; addresses != nullptr && i < (std::min)(capacity, kStations); i++)
                    {
                        (void)cplat_ipv4_parse(kGroupAddresses[i], &addresses[i]);
                    }
                    return CPLAT_OK;
                });
        // [状態] - cplat_socket_open() から、開いた局を記録して実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
            .WillByDefault(
                [](cplat_socket_kind kind, cplat_socket *out, cplat_error *detail)
                {
                    const int ret = delegate_real_cplat_socket_open(kind, out, detail);
                    std::lock_guard<std::mutex> lock(s_mutex);
                    if (ret == CPLAT_OK && kind == CPLAT_SOCKET_UDP)
                    {
                        s_owner[*out] = s_opening;
                    }
                    return ret;
                });
        // [状態] - cplat_socket_recvfrom() から、届いたデータグラムを記録し、局の MTU を超えるものを捨てて返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_recvfrom(_, _, _, _, _, _)).WillByDefault(receive_datagram);
    }
    // [サブ手順終了]

    // [サブ手順 名前=payloadLimitFixture.TearDown]
    void TearDown() override
    {
        for (potr_context *handle : handles)
        {
            if (handle != nullptr)
            {
                (void)potr_service_close(handle);
            }
        }
    }
    // [サブ手順終了]

    static int receive_datagram(cplat_socket sock, void *buf, size_t size, cplat_ipv4_endpoint *peer, size_t *received,
                                cplat_error *detail)
    {
        for (;;)
        {
            const int ret = delegate_real_cplat_socket_recvfrom(sock, buf, size, peer, received, detail);
            const uint8_t *bytes = static_cast<const uint8_t *>(buf);

            if (ret != CPLAT_OK || *received < POTR_PACKET_HEADER_SIZE)
            {
                return ret;
            }

            std::lock_guard<std::mutex> lock(s_mutex);
            const auto owner = s_owner.find(sock);
            if (owner == s_owner.end())
            {
                return ret;
            }
            Station &station = s_stations[owner->second];
            const uint32_t flags =
                (static_cast<uint32_t>(bytes[POTR_PACKET_FLAGS_OFFSET]) << 8U) | bytes[POTR_PACKET_FLAGS_OFFSET + 1U];
            if ((flags & POTR_FLAG_DATA) != 0U)
            {
                station.data_arrivals.push_back(
                    Arrival{flags, static_cast<uint32_t>(*received - POTR_PACKET_HEADER_SIZE)});
            }
            s_changed.notify_all();
            if (station.drop_all != 0 || (station.drop_fin != 0 && (flags & POTR_FLAG_FIN) != 0U) ||
                *received + kIpUdpHeader > station.mtu)
            {
                continue;
            }
            if ((flags & POTR_FLAG_REPORT) != 0U)
            {
                station.reports++;
            }
            return ret;
        }
    }

    // [サブ手順 名前=payloadLimitFixture.openStation]
    // index の局を、mtu と max_payload を指定して開く。局 0 は送信者、サーバー、または 1 人目のメンバーとする。
    void openStation(size_t index, potr_type type, uint32_t mtu, uint32_t max_payload, int encrypt = 0)
    {
        potr_global_config global = {};
        potr_service_def service = {};
        potr_member_def members[kStations] = {};
        potr_role role = (index == 0U) ? POTR_ROLE_SENDER : POTR_ROLE_RECEIVER;
        uint32_t member_id = 0U;

        porter_test_init_global_time_settings(global);
        porter_test_init_service_time_settings(service);
        global.window_size = 64U;
        global.max_payload = static_cast<uint16_t>(max_payload);
        global.max_message_size = 65535U;
        global.send_queue_depth = 256U;
        global.udp_health_interval = porter_test_time_setting_ms(100U);
        global.udp_health_timeout = porter_test_time_setting_ms(health_timeout_ms);
        global.tcp_health_interval = porter_test_time_setting_ms(100U);
        global.tcp_health_timeout = porter_test_time_setting_ms(10000U);
        global.tcp_close_timeout = porter_test_time_setting_ms(10000U);
        service.service_id = 7501;
        service.max_peers = 16U;
        service.type = type;
        service.encrypt_enabled = encrypt;
        for (size_t i = 0U; i < sizeof(service.encrypt_key); i++)
        {
            service.encrypt_key[i] = static_cast<uint8_t>(i + 1U);
        }
        cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
        cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");
        service.dst_port = ports[0];
        if (type == POTR_TYPE_MULTICAST || type == POTR_TYPE_MULTICAST_RAW)
        {
            cplat_strcpy(service.multicast_group, sizeof(service.multicast_group), "239.255.75.1");
        }
        if (type == POTR_TYPE_BROADCAST || type == POTR_TYPE_BROADCAST_RAW)
        {
            cplat_strcpy(service.broadcast_addr, sizeof(service.broadcast_addr), "127.255.255.255");
            service.dst_addr[0][0] = '\0';
        }
        if (type == POTR_TYPE_UNICAST_BIDIR_N1)
        {
            // 局 0 をサーバー、ほかの局をクライアントとする。クライアントは unicast_bidir の送信者として開く。
            role = (index == 0U) ? POTR_ROLE_RECEIVER : POTR_ROLE_SENDER;
            service.type = (index == 0U) ? POTR_TYPE_UNICAST_BIDIR_N1 : POTR_TYPE_UNICAST_BIDIR;
            service.src_port = (index == 0U) ? static_cast<uint16_t>(0U) : ports[index];
        }
        // 証明書方式の一対多では、受信者が鍵の確立を始める先を、送信者のポートで決める。
        if (type == POTR_TYPE_UNICAST_BIDIR || type == POTR_TYPE_UNICAST || (use_certificate != 0 && is_oneway(type)))
        {
            service.src_port = ports[1];
        }
        if (type == POTR_TYPE_UNICAST_RAW_GROUP)
        {
            for (size_t i = 0U; i < kStations; i++)
            {
                members[i].member_id = static_cast<uint32_t>(i + 1U);
                members[i].addr[0] = kGroupAddresses[i];
            }
            service.src_addr[0][0] = '\0';
            service.dst_addr[0][0] = '\0';
            service.dst_port = 0U;
            service.port = ports[0];
            service.members = members;
            service.member_count = member_count;
            role = POTR_ROLE_MEMBER;
            member_id = static_cast<uint32_t>(index + 1U);
        }
        if (is_tcp(type))
        {
            service.src_addr[0][0] = '\0';
            if (index == 0U)
            {
                service.reconnect_interval = porter_test_time_setting_ms(100U);
            }
        }
        // potr_service_open() の中だけで参照されるため、文字列の実体はこの関数の中に置く。
        const std::string identity = (index == 0U) ? "server" : "client";
        const std::string directory = findWorkspaceRoot() + "/app/porter/test/src/libporter/potrAuthTest/data/";
        const std::string cert_file = directory + identity + ".pem";
        const std::string key_file = directory + identity + "-key.pem";
        const std::string ca_file = directory + "ca.pem";
        const char *const peer_names[] = {"porter.test", "urn:porter:peer"};
        if (use_certificate != 0)
        {
            service.auth = POTR_AUTH_CERT;
            service.encrypt_enabled = 1;
            std::fill(std::begin(service.encrypt_key), std::end(service.encrypt_key), static_cast<uint8_t>(0U));
            service.cert_file = cert_file.c_str();
            service.key_file = key_file.c_str();
            service.ca_file = ca_file.c_str();
            service.peer_names = peer_names;
            service.peer_name_count = CPLAT_COUNTOF(peer_names);
        }
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_opening = index;
            s_stations[index].mtu = mtu;
        }
        const bool sends_only = (role == POTR_ROLE_SENDER) && !is_bidirectional(service.type);
        // [状態] - 局の MTU を mtu、設定を max_payload として、サービスを開く。
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, role, member_id, nullptr, 0U, nullptr, 0U,
                                             sends_only ? nullptr : kCallbacks[index], &handles[index], nullptr));
    }
    // [サブ手順終了]

    // [サブ手順 名前=payloadLimitFixture.closeStation]
    void closeStation(size_t index)
    {
        // [手順] - 局を閉じる。
        // [状態確認] - potr_service_close() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_service_close(handles[index]));
        handles[index] = nullptr;
    }
    // [サブ手順終了]

    // [サブ手順 名前=payloadLimitFixture.preparePorts]
    void preparePorts()
    {
        // [状態] - 局が使うポートを allocateTestPorts() で 3 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(3U, ports));
        // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());
    }
    // [サブ手順終了]

    // 局 0 と局 index の間で、互いの値を知った状態になるまで待つ。
    static bool wait_until_known(potr_type type, size_t index)
    {
        if (is_oneway_raw(type))
        {
            return wait_for([=] { return s_stations[index].connected > 0; });
        }
        if (is_oneway(type))
        {
            // 受信報告は届いた順に処理されるため、2 個目が届いた時点で、1 個目の値は反映されている。
            return wait_for([=] { return s_stations[index].connected > 0 && s_stations[0].reports >= 2; });
        }
        if (type == POTR_TYPE_TCP)
        {
            return wait_for([=] { return s_stations[index].connected > 0; });
        }
        return wait_for([=] { return s_stations[index].connected > 0 && s_stations[0].connected > 0; });
    }

    // [サブ手順 名前=payloadLimitFixture.sendMessage]
    // 局 index から 1 件を送る。TCP の接続の途中と、接続を待つ間の切断は、送り直して待つ。
    int sendMessage(size_t index, potr_peer_id peer_id, const std::vector<uint8_t> &message)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        int ret;

        do
        {
            // [手順] - 完了を待つ指定で、1 件のメッセージを送る。
            ret =
                potr_service_send(handles[index], peer_id, message.data(), message.size(), POTR_SEND_BLOCKING, nullptr);
            if (ret == POTR_ERR_DISCONNECTED)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        } while (ret == POTR_ERR_DISCONNECTED && std::chrono::steady_clock::now() < deadline);
        return ret;
    }
    // [サブ手順終了]

    static uint32_t largest_arrival(size_t index)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        uint32_t largest = 0U;

        for (const Arrival &arrival : s_stations[index].data_arrivals)
        {
            largest = (std::max)(largest, arrival.payload_size);
        }
        return largest;
    }

    static void clear_arrivals()
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        for (Station &station : s_stations)
        {
            station.data_arrivals.clear();
        }
    }

    static Station snapshot(size_t index)
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        return s_stations[index];
    }

    static potr_peer_id peer_of(potr_type type, size_t index)
    {
        if (type == POTR_TYPE_UNICAST_RAW_GROUP)
        {
            return POTR_PEER_ALL;
        }
        if (type == POTR_TYPE_UNICAST_BIDIR_N1 && index == 0U)
        {
            return snapshot(0U).last_peer;
        }
        return POTR_PEER_NA;
    }

    NiceMock<Mock_cplat> mock_cplat;
    std::vector<uint16_t> ports;
    potr_context *handles[kStations] = {nullptr, nullptr, nullptr};
    uint64_t health_timeout_ms = 10000U;
    size_t member_count = 2U; /* unicast_raw_group のメンバーの数。 */
    int use_certificate = 0;  /* 証明書方式で開くか (1: 証明書方式)。 */
    int _pad = 0;
};

class payloadLimitCombinationTest : public payloadLimitFixture, public WithParamInterface<LimitCase>
{
};

// MTU と max_payload が違う両端で、送る大きさが両端の上限の小さいほうになり、切断せずにすべてのメッセージが届くことの確認
// potr-req: id=POTR-MESSAGE-FUNC-012; uuid=5d6763fb-df42-4e43-8ff3-bba3095805a1
// potr-req: id=POTR-MESSAGE-FUNC-013; uuid=06c0cc90-7a7f-479a-91cf-0f1b0b52d71a
TEST_P(payloadLimitCombinationTest, delivers_within_limits_of_both_ends)
{
    // Arrange
    // [サブ手順参照 名前=payloadLimitFixture.SetUp]
    const LimitCase &param = GetParam();
    const uint32_t own[2] = {own_limit(param.type, param.mtu[0], param.max_payload[0]),
                             own_limit(param.type, param.mtu[1], param.max_payload[1])};
    // 片方向の RAW の 3 種は、受信側の値を知る手段がないため、自局の上限で送る。
    const uint32_t expected_size = is_oneway_raw(param.type) ? own[0] : (std::min)(own[0], own[1]);
    const bool deliverable =
        !is_oneway_raw(param.type) ||
        (expected_size + kHeaderTotal <= param.mtu[1] &&
         expected_size <= (std::max)(param.max_payload[1], static_cast<uint32_t>(POTR_DEFAULT_MAX_PAYLOAD)));
    // 受信用の領域に入りきらないデータグラムは切り詰めて受信するため、届いた長さは、領域の長さより 1 バイト大きい値になる。
    const uint32_t expected_arrival =
        (std::min)(expected_size,
                   (std::max)(param.max_payload[1], static_cast<uint32_t>(POTR_DEFAULT_MAX_PAYLOAD)) + 1U);
    std::vector<std::vector<uint8_t>> messages;
    preparePorts(); // [サブ手順参照 名前=payloadLimitFixture.preparePorts]
    // [サブ手順参照 名前=payloadLimitFixture.openStation 回数=2]
    openStation(1U, param.type, param.mtu[1], param.max_payload[1], param.encrypt);
    openStation(0U, param.type, param.mtu[0], param.max_payload[0], param.encrypt);
    // [状態] - param の MTU と max_payload の 2 局を開く。
    // [状態確認] - 両端が、互いの値を知った状態になること。
    ASSERT_TRUE(wait_until_known(param.type, 1U));
    clear_arrivals();
    for (const size_t size : {static_cast<size_t>(20000U), static_cast<size_t>(10U), static_cast<size_t>(3000U)})
    {
        messages.push_back(make_message(size, static_cast<uint32_t>(messages.size() + 1U)));
    }

    // Pre-Assert

    // Act
    for (const std::vector<uint8_t> &message : messages)
    {
        // [サブ手順参照 名前=payloadLimitFixture.sendMessage]
        // [状態確認] - sendMessage() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, sendMessage(0U, peer_of(param.type, 0U), message));
        if (is_bidirectional(param.type))
        {
            // [サブ手順参照 名前=payloadLimitFixture.sendMessage]
            // [状態確認] - sendMessage() の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK, sendMessage(1U, peer_of(param.type, 1U), message));
        }
    }
    // [手順] - 届くはずのメッセージが、すべて届くまで待つ。
    // 受信側が捨てる組み合わせでは通知がないため、代わりに、最大のパケットの到着を待つ。
    const bool delivered =
        wait_for(
            [&]
            {
                const Station &station = s_stations[1];
                return deliverable ? station.received.size() >= messages.size()
                                   : std::any_of(station.data_arrivals.begin(), station.data_arrivals.end(),
                                                 [&](const Arrival &arrival)
                                                 { return arrival.payload_size >= expected_arrival; });
            }) &&
        wait_for([&] { return !is_bidirectional(param.type) || s_stations[0].received.size() >= messages.size(); });
    const Station first = snapshot(0U);
    const Station second = snapshot(1U);

    // Assert
    EXPECT_TRUE(delivered); // [確認_正常系] - 届くはずのメッセージが、すべて届くこと。
    if (deliverable)
    {
        // [確認_正常系] - 局 1 が、送った順に、元のメッセージを受け取ること。
        EXPECT_EQ(messages, second.received);
        EXPECT_EQ(0, second.disconnected); // [確認_正常系] - 局 1 が切断を通知しないこと。
    }
    if (is_bidirectional(param.type))
    {
        // [確認_正常系] - 双方向の種別では、局 0 も元のメッセージを受け取ること。
        EXPECT_EQ(messages, first.received);
        EXPECT_EQ(0, first.disconnected); // [確認_正常系] - 局 0 が切断を通知しないこと。
    }
    if (!is_tcp(param.type))
    {
        // [確認_正常系] - 局 1 に向けて送った最大のパケットが、両端の上限の小さいほうと一致すること。
        // (片方向の RAW の 3 種では、送信者の上限と一致すること)
        EXPECT_EQ(expected_arrival, largest_arrival(1U));
        if (is_bidirectional(param.type))
        {
            // [確認_正常系] - 双方向の種別では、局 0 に向けて送った最大のパケットも、同じ大きさであること。
            EXPECT_EQ(expected_size, largest_arrival(0U));
        }
    }
}
// [サブ手順参照 名前=payloadLimitFixture.TearDown]

INSTANTIATE_TEST_SUITE_P(Combinations, payloadLimitCombinationTest, ValuesIn(limit_cases()),
                         [](const TestParamInfo<LimitCase> &param_info)
                         {
                             return std::string(param_info.param.name) + "_" + std::to_string(param_info.param.mtu[0]) +
                                    "_" + std::to_string(param_info.param.max_payload[0]) + "_to_" +
                                    std::to_string(param_info.param.mtu[1]) + "_" +
                                    std::to_string(param_info.param.max_payload[1]);
                         });

namespace
{

/** 相手の機器が、別の MTU の機器に交代する組です。 */
struct ReplacementCase
{
    const char *name;
    potr_type type;
    uint32_t first_mtu;
    uint32_t second_mtu;
    int _pad = 0;
};

void PrintTo(const ReplacementCase &, std::ostream *);
void PrintTo(const ReplacementCase &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", first_mtu: " << p.first_mtu
        << ", second_mtu: " << p.second_mtu;
}

} // namespace

class payloadLimitReplacementTest : public payloadLimitFixture, public WithParamInterface<ReplacementCase>
{
};

// 相手が終了を知らせずに止まり、MTU の違う機器に交代した場合に、新しい相手の大きさに合わせることの確認
// potr-req: id=POTR-MESSAGE-FUNC-013; uuid=06c0cc90-7a7f-479a-91cf-0f1b0b52d71a
TEST_P(payloadLimitReplacementTest, follows_replaced_peer)
{
    // Arrange
    // [サブ手順参照 名前=payloadLimitFixture.SetUp]
    const ReplacementCase &param = GetParam();
    // TCP の大きさは MTU によらず設定だけで決まるため、同じ大きさになる max_payload を設定する。
    const auto payload_of = [&](uint32_t mtu)
    { return is_tcp(param.type) ? mtu - kHeaderTotal : static_cast<uint32_t>(POTR_DEFAULT_MAX_PAYLOAD); };
    const uint32_t expected_size = param.second_mtu - kHeaderTotal;
    const std::vector<uint8_t> message = make_message(5000U, 1U);
    const std::vector<uint8_t> last_message = make_message(5000U, 2U);
    health_timeout_ms = 1000U;
    preparePorts(); // [サブ手順参照 名前=payloadLimitFixture.preparePorts]
    // [サブ手順参照 名前=payloadLimitFixture.openStation 回数=2]
    openStation(1U, param.type, param.first_mtu, payload_of(param.first_mtu));
    openStation(0U, param.type, 1500U, POTR_DEFAULT_MAX_PAYLOAD);
    // [状態] - MTU が 1,500 の局 0 と、param.first_mtu の局 1 を開く。
    ASSERT_TRUE(wait_until_known(param.type, 1U)); // [状態確認] - 両端が、互いの値を知った状態になること。
    // [サブ手順参照 名前=payloadLimitFixture.sendMessage]
    // [状態確認] - sendMessage() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, sendMessage(0U, peer_of(param.type, 0U), message));
    // [状態確認] - 交代の前に、局 1 へメッセージが届くこと。
    ASSERT_TRUE(wait_for([] { return !s_stations[1].received.empty(); }));
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_stations[0].drop_fin = 1; // [状態] - 局 0 では、局 1 が閉じたことを知らせるパケットを捨てる。
    }
    closeStation(1U); // [サブ手順参照 名前=payloadLimitFixture.closeStation]
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_stations[1] = Station{};
    }

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=payloadLimitFixture.openStation]
    openStation(1U, param.type, param.second_mtu,
                payload_of(param.second_mtu)); // [手順] - 同じアドレスとポートで、MTU が param.second_mtu の局を開く。
    // [状態確認] - 交代した局が、接続の通知を受け取ること。
    ASSERT_TRUE(wait_for([] { return s_stations[1].connected > 0; }));
    bool converged = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!converged && std::chrono::steady_clock::now() < deadline)
    {
        // [手順] - 送る大きさが新しい相手に合うまで、メッセージを繰り返し送る。
        clear_arrivals();
        const size_t before = snapshot(1U).received.size();
        const int ret =
            sendMessage(0U, peer_of(param.type, 0U), message); // [サブ手順参照 名前=payloadLimitFixture.sendMessage]
        const bool arrived = wait_for([&] { return s_stations[1].received.size() > before; }, 300);
        converged = (ret == POTR_OK) && arrived && (is_tcp(param.type) || largest_arrival(1U) == expected_size);
    }
    clear_arrivals();
    // [サブ手順参照 名前=payloadLimitFixture.sendMessage]
    // [手順] - 大きさが合った後に、もう 1 件を送る。
    const int last_ret = sendMessage(0U, peer_of(param.type, 0U), last_message);
    const bool last_arrived =
        wait_for([&] { return !s_stations[1].received.empty() && s_stations[1].received.back() == last_message; });

    // Assert
    EXPECT_TRUE(converged);       // [確認_正常系] - 送る大きさが、新しい相手の値に合うこと。
    EXPECT_EQ(POTR_OK, last_ret); // [確認_正常系] - 合った後の送信が成功すること。
    EXPECT_TRUE(last_arrived);    // [確認_正常系] - 合った後のメッセージが届くこと。
    if (!is_tcp(param.type))
    {
        // [確認_正常系] - 合った後は、新しい相手の値の大きさで送ること。
        EXPECT_EQ(expected_size, largest_arrival(1U));
    }
}
// [サブ手順参照 名前=payloadLimitFixture.TearDown]

INSTANTIATE_TEST_SUITE_P(Replacements, payloadLimitReplacementTest,
                         Values(ReplacementCase{"unicast_bidir_smaller", POTR_TYPE_UNICAST_BIDIR, 1500U, 700U},
                                ReplacementCase{"unicast_bidir_larger", POTR_TYPE_UNICAST_BIDIR, 700U, 1500U},
                                ReplacementCase{"unicast_smaller", POTR_TYPE_UNICAST, 1500U, 700U},
                                ReplacementCase{"unicast_larger", POTR_TYPE_UNICAST, 700U, 1500U},
                                ReplacementCase{"multicast_larger", POTR_TYPE_MULTICAST, 700U, 1500U},
                                ReplacementCase{"unicast_raw_group_smaller", POTR_TYPE_UNICAST_RAW_GROUP, 1500U, 700U},
                                ReplacementCase{"unicast_raw_group_larger", POTR_TYPE_UNICAST_RAW_GROUP, 700U, 1500U},
                                ReplacementCase{"tcp_smaller", POTR_TYPE_TCP, 1500U, 700U},
                                ReplacementCase{"tcp_bidir_larger", POTR_TYPE_TCP_BIDIR, 700U, 1500U}),
                         [](const TestParamInfo<ReplacementCase> &param_info)
                         { return std::string(param_info.param.name); });

class payloadLimitTypeTest : public payloadLimitFixture, public WithParamInterface<std::pair<const char *, potr_type>>
{
};

// 送信中に MTU の小さい受信者が加わった場合に、小さい大きさへ合わせ、先の受信者の受信を乱さないことの確認
// potr-req: id=POTR-MESSAGE-FUNC-013; uuid=06c0cc90-7a7f-479a-91cf-0f1b0b52d71a
TEST_P(payloadLimitTypeTest, smaller_receiver_joins_while_streaming)
{
    // Arrange
    // [サブ手順参照 名前=payloadLimitFixture.SetUp]
    const potr_type type = GetParam().second;
    std::vector<std::vector<uint8_t>> sent;
    std::atomic<int> stop{0};
    std::atomic<int> failed{0};
    preparePorts(); // [サブ手順参照 名前=payloadLimitFixture.preparePorts]
    // [サブ手順参照 名前=payloadLimitFixture.openStation 回数=2]
    openStation(1U, type, 1500U, POTR_DEFAULT_MAX_PAYLOAD);
    openStation(0U, type, 1500U, POTR_DEFAULT_MAX_PAYLOAD); // [状態] - MTU が 1,500 の送信者と受信者を開く。
    ASSERT_TRUE(wait_until_known(type, 1U));                // [状態確認] - 送信者が、受信者の値を知った状態になること。
    // [状態] - 5,000 バイトのメッセージを、1 ミリ秒ごとに送り続けるスレッドを動かす。
    std::thread streamer(
        [&]
        {
            while (stop.load() == 0)
            {
                const std::vector<uint8_t> message = make_message(5000U, static_cast<uint32_t>(sent.size() + 1U));
                if (potr_service_send(handles[0], POTR_PEER_NA, message.data(), message.size(), POTR_SEND_BLOCKING,
                                      nullptr) != POTR_OK)
                {
                    failed.store(1);
                    return;
                }
                sent.push_back(message);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
    const bool streaming = wait_for([] { return s_stations[1].received.size() >= 20U; });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=payloadLimitFixture.openStation]
    openStation(2U, type, 700U, POTR_DEFAULT_MAX_PAYLOAD); // [手順] - 送信中に、MTU が 700 の受信者を加える。
    // [手順] - 加わった受信者が 20 件を受け取るまで待つ。
    const bool joined = wait_for([] { return s_stations[2].received.size() >= 20U; });
    stop.store(1);
    streamer.join(); // [手順] - 送信を止める。
    // [手順] - 両方の受信者が、最後のメッセージを受け取るまで待つ。
    const bool finished = wait_for(
        [&]
        {
            return s_stations[1].received.size() == sent.size() && s_stations[2].received.size() >= 20U &&
                   s_stations[2].received.back() == sent.back();
        });
    const Station existing = snapshot(1U);
    const Station joiner = snapshot(2U);

    // Assert
    EXPECT_TRUE(streaming);              // [確認_正常系] - 加わる前に、先の受信者へ届いていること。
    EXPECT_TRUE(joined);                 // [確認_正常系] - 加わった受信者にも、メッセージが届くこと。
    EXPECT_TRUE(finished);               // [確認_正常系] - 両方の受信者に、最後のメッセージが届くこと。
    EXPECT_EQ(0, failed.load());         // [確認_正常系] - 送信が失敗しないこと。
    EXPECT_EQ(sent, existing.received);  // [確認_正常系] - 先の受信者には、すべてのメッセージが順に届くこと。
    EXPECT_EQ(0, existing.disconnected); // [確認_正常系] - 先の受信者が、切断を通知しないこと。
    ASSERT_GE(sent.size(),
              joiner.received.size());      // [確認_正常系] - 加わった受信者の件数が、送った件数を超えないこと。
    ASSERT_LE(20U, joiner.received.size()); // [確認_正常系] - 加わった受信者が、20 件以上を受け取ること。
    // [確認_正常系] - 加わった受信者が最後に受け取った 20 件が、送った最後の 20 件と一致すること。
    EXPECT_EQ(std::vector<std::vector<uint8_t>>(sent.end() - 20, sent.end()),
              std::vector<std::vector<uint8_t>>(joiner.received.end() - 20, joiner.received.end()));
    EXPECT_GE(3, joiner.disconnected); // [確認_正常系] - 加わった受信者の切断の通知が、繰り返されないこと。
    // [確認_正常系] - 最後に送った大きさが、加わった受信者の値を超えないこと。
    EXPECT_GE(700U - kHeaderTotal, existing.data_arrivals.back().payload_size);
}
// [サブ手順参照 名前=payloadLimitFixture.TearDown]

INSTANTIATE_TEST_SUITE_P(Types, payloadLimitTypeTest,
                         Values(std::make_pair("multicast", POTR_TYPE_MULTICAST),
                                std::make_pair("broadcast", POTR_TYPE_BROADCAST)),
                         [](const TestParamInfo<std::pair<const char *, potr_type>> &param_info)
                         { return std::string(param_info.param.first); });

class payloadLimitRejectTest : public payloadLimitFixture, public WithParamInterface<std::pair<const char *, potr_type>>
{
};

// 相手の値を知る前に送った大きい DATA が届かない場合に、同じ再送を繰り返さず、次のメッセージから届くことの確認
// potr-req: id=POTR-DELIVERY-FUNC-046; uuid=e9ce8dde-3e09-4c04-b7a6-ed51d19f7539
TEST_P(payloadLimitRejectTest, oversized_data_is_rejected_and_receiver_resumes)
{
    // Arrange
    // [サブ手順参照 名前=payloadLimitFixture.SetUp]
    const potr_type type = GetParam().second;
    const std::vector<uint8_t> lost_message = make_message(5000U, 1U);
    const std::vector<uint8_t> next_message = make_message(5000U, 2U);
    preparePorts(); // [サブ手順参照 名前=payloadLimitFixture.preparePorts]
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_stations[0].drop_all = 1; // [状態] - 送信者には、受信者からのパケットが届かないものとする。
    }
    // [サブ手順参照 名前=payloadLimitFixture.openStation 回数=2]
    openStation(1U, type, 700U, POTR_DEFAULT_MAX_PAYLOAD);
    openStation(0U, type, 1500U, POTR_DEFAULT_MAX_PAYLOAD); // [状態] - MTU が 700 の受信者と、1,500 の送信者を開く。
    // [状態確認] - 受信者が、送信者の PING から接続を通知すること。
    ASSERT_TRUE(wait_for([] { return s_stations[1].connected == 1; }));
    // [サブ手順参照 名前=payloadLimitFixture.sendMessage]
    // [状態確認] - 値を知る前の sendMessage() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, sendMessage(0U, POTR_PEER_NA, lost_message));
    // [状態確認] - 受信者の MTU を超える 4 個の DATA が、受信者の手前まで届いて失われること。
    ASSERT_TRUE(wait_for([] { return s_stations[1].data_arrivals.size() >= 4U; }));
    clear_arrivals();

    // Pre-Assert

    // Act
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_stations[0].drop_all = 0; // [手順] - 受信者からのパケットが、送信者に届くようにする。
    }
    // [手順] - 受信者が、切断と 2 回目の接続を通知するまで待つ。
    const bool resumed = wait_for([] { return s_stations[1].connected >= 2; });
    // [サブ手順参照 名前=payloadLimitFixture.sendMessage]
    const int next_ret = sendMessage(0U, POTR_PEER_NA, next_message); // [手順] - 次のメッセージを送る。
    const bool arrived = wait_for([] { return !s_stations[1].received.empty(); });
    const Station receiver = snapshot(1U);

    // Assert
    EXPECT_TRUE(resumed);         // [確認_異常系] - 受信者が、切断の後に受信を再開すること。
    EXPECT_EQ(POTR_OK, next_ret); // [確認_正常系] - 次の送信が成功すること。
    EXPECT_TRUE(arrived);         // [確認_正常系] - 次のメッセージが届くこと。
    // [確認_異常系] - 失われたメッセージは一部も引き渡さず、次のメッセージだけを引き渡すこと。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{next_message}), receiver.received);
    EXPECT_EQ(1, receiver.disconnected); // [確認_異常系] - 切断の通知が 1 回だけであること。
    // [確認_正常系] - 値を知った後は、大きすぎる DATA を再送せず、受信者の値を超える大きさで送らないこと。
    EXPECT_GE(700U - kHeaderTotal, largest_arrival(1U));
}
// [サブ手順参照 名前=payloadLimitFixture.TearDown]

INSTANTIATE_TEST_SUITE_P(Types, payloadLimitRejectTest,
                         Values(std::make_pair("unicast", POTR_TYPE_UNICAST),
                                std::make_pair("multicast", POTR_TYPE_MULTICAST),
                                std::make_pair("broadcast", POTR_TYPE_BROADCAST)),
                         [](const TestParamInfo<std::pair<const char *, potr_type>> &param_info)
                         { return std::string(param_info.param.first); });

class payloadLimitPeerTest : public payloadLimitFixture, public WithParamInterface<std::pair<const char *, potr_type>>
{
};

// 大きさの違う 2 台の相手に、それぞれの大きさで送り、小さい相手がほかの相手への大きさを変えないことの確認
// potr-req: id=POTR-MESSAGE-FUNC-013; uuid=06c0cc90-7a7f-479a-91cf-0f1b0b52d71a
TEST_P(payloadLimitPeerTest, each_peer_receives_its_own_size)
{
    // Arrange
    // [サブ手順参照 名前=payloadLimitFixture.SetUp]
    const potr_type type = GetParam().second;
    const std::vector<uint8_t> message = make_message(20000U, 1U);
    member_count = kStations;
    preparePorts(); // [サブ手順参照 名前=payloadLimitFixture.preparePorts]
    // [サブ手順参照 名前=payloadLimitFixture.openStation 回数=3]
    openStation(0U, type, 9000U, 8876U);
    openStation(1U, type, 1400U, POTR_DEFAULT_MAX_PAYLOAD);
    openStation(2U, type, 9000U, 8876U); // [状態] - 上限が 8,876、1,276、8,876 の 3 局を開く。
    // [状態確認] - 局 0 が 2 台の相手と接続し、相手も接続の通知を受け取ること。
    ASSERT_TRUE(wait_for(
        [] { return s_stations[0].peers.size() >= 2U && s_stations[1].connected > 0 && s_stations[2].connected > 0; }));
    clear_arrivals();

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=payloadLimitFixture.sendMessage]
    const int actual_ret = sendMessage(0U, POTR_PEER_ALL, message); // [手順] - 両方の相手へ、同じメッセージを送る。
    const bool arrived = wait_for([] { return !s_stations[1].received.empty() && !s_stations[2].received.empty(); });

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);        // [確認_正常系] - 送信が成功すること。
    EXPECT_TRUE(arrived);                  // [確認_正常系] - 両方の相手に届くこと。
    EXPECT_EQ(1276U, largest_arrival(1U)); // [確認_正常系] - 小さい相手には、1,276 の大きさで送ること。
    EXPECT_EQ(8876U, largest_arrival(2U)); // [確認_正常系] - 大きい相手には、8,876 の大きさのまま送ること。
    // [確認_正常系] - 小さい相手が、元のメッセージを受け取ること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{message}), snapshot(1U).received);
    // [確認_正常系] - 大きい相手が、元のメッセージを受け取ること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{message}), snapshot(2U).received);
}
// [サブ手順参照 名前=payloadLimitFixture.TearDown]

INSTANTIATE_TEST_SUITE_P(Types, payloadLimitPeerTest,
                         Values(std::make_pair("unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1),
                                std::make_pair("unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP)),
                         [](const TestParamInfo<std::pair<const char *, potr_type>> &param_info)
                         { return std::string(param_info.param.first); });

namespace
{

/** 証明書方式で鍵を確立する 2 局の MTU の組です。 */
struct CertificateCase
{
    const char *name;
    potr_type type;
    uint32_t first_mtu;
    uint32_t second_mtu;
    int _pad = 0;
};

void PrintTo(const CertificateCase &, std::ostream *);
void PrintTo(const CertificateCase &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", first_mtu: " << p.first_mtu
        << ", second_mtu: " << p.second_mtu;
}

} // namespace

class payloadLimitCertificateTest : public payloadLimitFixture, public WithParamInterface<CertificateCase>
{
};

// 証明書方式で、MTU の違う 2 局が鍵を確立し、両端の上限の小さいほうの大きさで DATA を届けることの確認
// potr-req: id=POTR-SECURITY-FUNC-015; uuid=1fc75308-2448-42f8-b615-4c3e1e7ce748
TEST_P(payloadLimitCertificateTest, different_mtu_establishes_keys)
{
    // Arrange
    // [サブ手順参照 名前=payloadLimitFixture.SetUp]
    const CertificateCase &param = GetParam();
    const uint32_t expected_size = (std::min)(static_cast<uint32_t>(POTR_DEFAULT_MAX_PAYLOAD),
                                              (std::min)(param.first_mtu, param.second_mtu) - kHeaderTotal);
    const std::vector<uint8_t> message = make_message(5000U, 1U);
    use_certificate = 1;
    preparePorts(); // [サブ手順参照 名前=payloadLimitFixture.preparePorts]

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=payloadLimitFixture.openStation 回数=2]
    openStation(1U, param.type, param.second_mtu, POTR_DEFAULT_MAX_PAYLOAD);
    openStation(0U, param.type, param.first_mtu, POTR_DEFAULT_MAX_PAYLOAD); // [手順] - 証明書方式の 2 局を開く。
    // [手順] - 鍵を確立し、両端が、互いの値を知った状態になるまで待つ。
    const bool established = wait_until_known(param.type, 1U);
    clear_arrivals();
    const int actual_ret =
        sendMessage(0U, peer_of(param.type, 0U), message); // [サブ手順参照 名前=payloadLimitFixture.sendMessage]
    const bool arrived = wait_for([] { return !s_stations[1].received.empty(); });

    // Assert
    EXPECT_TRUE(established);       // [確認_正常系] - 鍵を確立し、接続を通知すること。
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 送信が成功すること。
    EXPECT_TRUE(arrived);           // [確認_正常系] - メッセージが届くこと。
    // [確認_正常系] - 元のメッセージを受け取ること。
    EXPECT_EQ((std::vector<std::vector<uint8_t>>{message}), snapshot(1U).received);
    // [確認_正常系] - 最大の DATA が、両端の上限の小さいほうと一致すること。
    EXPECT_EQ(expected_size, largest_arrival(1U));
}
// [サブ手順参照 名前=payloadLimitFixture.TearDown]

INSTANTIATE_TEST_SUITE_P(Stations, payloadLimitCertificateTest,
                         Values(CertificateCase{"unicast_bidir_1500_1400", POTR_TYPE_UNICAST_BIDIR, 1500U, 1400U},
                                CertificateCase{"unicast_bidir_1400_9000", POTR_TYPE_UNICAST_BIDIR, 1400U, 9000U},
                                CertificateCase{"unicast_bidir_minimum", POTR_TYPE_UNICAST_BIDIR, 380U, 380U},
                                CertificateCase{"unicast_1500_1400", POTR_TYPE_UNICAST, 1500U, 1400U},
                                CertificateCase{"unicast_bidir_n1_1500_1400", POTR_TYPE_UNICAST_BIDIR_N1, 1500U,
                                                1400U},
                                CertificateCase{"unicast_raw_group_1500_1400", POTR_TYPE_UNICAST_RAW_GROUP, 1500U,
                                                1400U},
                                CertificateCase{"unicast_raw_group_1400_9000", POTR_TYPE_UNICAST_RAW_GROUP, 1400U,
                                                9000U},
                                CertificateCase{"multicast_1500_1400", POTR_TYPE_MULTICAST, 1500U, 1400U},
                                CertificateCase{"multicast_1400_9000", POTR_TYPE_MULTICAST, 1400U, 9000U},
                                CertificateCase{"broadcast_1500_1400", POTR_TYPE_BROADCAST, 1500U, 1400U}),
                         [](const TestParamInfo<CertificateCase> &param_info)
                         { return std::string(param_info.param.name); });

#endif /* PLATFORM_LINUX */
