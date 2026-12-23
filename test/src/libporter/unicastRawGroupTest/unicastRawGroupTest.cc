/**
 *******************************************************************************
 *  @file           unicastRawGroupTest.cc
 *  @brief          unicast_raw_group の送受信、通知、ピア寿命、認証・暗号化の結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/21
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

#include <cplat/clock/clock.h>
#include <cplat/crypto/crypto.h>
#include <cplat/crt/string.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <porter/porter_spec.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

#if defined(PLATFORM_LINUX)
    #include <dirent.h>
    #include <unistd.h>
#endif /* PLATFORM_LINUX */

using namespace testing;

namespace
{

constexpr int64_t kServiceId = 4101;
constexpr uint16_t kBasePort = 39100U;
std::atomic<uint16_t> g_next_port{kBasePort};

uint16_t allocPort()
{
    uint16_t p = g_next_port.fetch_add(1U);
    return p;
}

std::string cidr24(const std::string &ip)
{
    size_t pos = ip.rfind('.');
    if (pos == std::string::npos)
    {
        return ip + "/32";
    }
    return ip.substr(0U, pos) + ".0/24";
}

/**
 *  局に割り当てるアドレスを 4 個返します。\n
 *  127.0.0.0/8 は、ネットワーク インターフェイスの構成によらず、Linux と Windows の両方で bind でき、互いに届きます。\n
 *  cidr24() の範囲に 1 局だけが入るよう、それぞれを別の /24 に置きます。
 */
std::vector<std::string> getStationIps()
{
    return {"127.0.11.1", "127.0.12.1", "127.0.13.1", "127.0.14.1"};
}

/** cplat_net_local_ipv4_addresses() の代わりに、127.0.0.1 と getStationIps() のアドレスを返します。 */
int fakeLocalIpv4Addresses(uint32_t *addresses_out, size_t capacity, size_t *count_out)
{
    std::vector<std::string> texts = getStationIps();
    texts.insert(texts.begin(), "127.0.0.1");
    *count_out = texts.size();
    if (addresses_out == nullptr)
    {
        return CPLAT_OK;
    }

    if (capacity < texts.size())
    {
        return CPLAT_ERR_BUFFER_TOO_SMALL;
    }

    for (size_t i = 0U; i < texts.size(); i++)
    {
        if (cplat_ipv4_parse(texts[i].c_str(), &addresses_out[i]) != CPLAT_OK)
        {
            return CPLAT_ERR_INVALID_ARGUMENT;
        }
    }

    return CPLAT_OK;
}

std::string certDataPath(const char *name)
{
    std::string root = findWorkspaceRoot();
    return root + "/app/porter/test/src/libporter/potrAuthTest/data/" + name;
}

potr_time_setting makeMs(int64_t ms)
{
    potr_time_setting s{};
    s.control = POTR_TIME_CONTROL_VALUE;
    s.value.tv_sec = ms / 1000;
    s.value.tv_nsec = (int32_t)((ms % 1000) * 1000000);
    return s;
}

potr_time_setting makeInherit()
{
    potr_time_setting s{};
    s.control = POTR_TIME_CONTROL_INHERIT;
    return s;
}

potr_time_setting makeDisabled()
{
    potr_time_setting s{};
    s.control = POTR_TIME_CONTROL_DISABLED;
    return s;
}

potr_time_setting makeOsDefault()
{
    potr_time_setting s{};
    s.control = POTR_TIME_CONTROL_OS_DEFAULT;
    return s;
}

potr_global_config makeGlobal(int64_t health_interval_ms = 120, int64_t health_timeout_ms = 600,
                              int64_t reorder_timeout_ms = 80)
{
    potr_global_config g{};
    g.window_size = 16U;
    g.max_payload = 1400U;
    g.reorder_timeout = makeMs(reorder_timeout_ms);
    g.max_message_size = 65535U;
    g.send_queue_depth = 64U;
    g.udp_health_interval = makeMs(health_interval_ms);
    g.udp_health_timeout = makeMs(health_timeout_ms);
    g.tcp_health_interval = makeMs(10000);
    g.tcp_health_timeout = makeMs(31000);
    g.tcp_close_timeout = makeMs(2000);
    g.flow_control_request_interval = makeMs(200);
    g.flow_control_request_lifetime = makeMs(1000);
    g.flow_control_grace = makeMs(200);
    return g;
}

potr_service_def makeBaseGroupService(uint16_t port, const potr_member_def *members, size_t member_count,
                                      uint32_t max_peers = 16U)
{
    potr_service_def s{};
    s.service_id = kServiceId;
    s.type = POTR_TYPE_UNICAST_RAW_GROUP;
    s.port = port;
    s.members = members;
    s.member_count = member_count;
    s.max_peers = max_peers;
    s.pack_wait = makeMs(0);
    s.group_failback = makeInherit();
    s.health_interval = makeInherit();
    s.health_timeout = makeInherit();
    s.reconnect_interval = makeDisabled();
    s.connect_timeout = makeOsDefault();
    s.flow_control_request_interval = makeInherit();
    s.flow_control_request_lifetime = makeInherit();
    s.flow_control_grace = makeInherit();
    s.udp_receive_buffer_size = POTR_FLOW_CONTROL_DISABLED;
    return s;
}

struct RecordedEvent
{
    int64_t service_id = 0;
    potr_peer_id peer_id = POTR_PEER_NA;
    potr_event event = POTR_EVENT_DATA;
    uint32_t _pad = 0U;
    std::string payload;
    size_t path_index = 0U;
};

struct EventLog
{
    std::mutex mu;
    std::condition_variable cv;
    std::vector<RecordedEvent> events;

    void push(int64_t sid, potr_peer_id pid, potr_event ev, const void *data, size_t size)
    {
        RecordedEvent rec;
        rec.service_id = sid;
        rec.peer_id = pid;
        rec.event = ev;
        if (ev == POTR_EVENT_DATA && data != nullptr && size > 0U)
        {
            rec.payload.assign(static_cast<const char *>(data), size);
        }
        else if (ev == POTR_EVENT_PATH_CONNECTED || ev == POTR_EVENT_PATH_DISCONNECTED)
        {
            rec.path_index = size;
        }

        {
            std::lock_guard<std::mutex> lk(mu);
            events.push_back(std::move(rec));
        }
        cv.notify_all();
    }

    void clear()
    {
        std::lock_guard<std::mutex> lk(mu);
        events.clear();
    }

    size_t countEvent(potr_event ev, potr_peer_id pid = POTR_PEER_NA, bool filter_peer = false)
    {
        std::lock_guard<std::mutex> lk(mu);
        size_t n = 0U;
        for (const auto &e : events)
        {
            if (e.event == ev && (!filter_peer || e.peer_id == pid))
            {
                n++;
            }
        }
        return n;
    }

    size_t countDataFrom(potr_peer_id pid)
    {
        return countEvent(POTR_EVENT_DATA, pid, true);
    }

    bool waitForEvent(potr_event ev, size_t min_count, int timeout_ms = 3000, potr_peer_id pid = POTR_PEER_NA,
                      bool filter_peer = false)
    {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        std::unique_lock<std::mutex> lk(mu);
        return cv.wait_until(lk, deadline, [&] {
            size_t n = 0U;
            for (const auto &e : events)
            {
                if (e.event == ev && (!filter_peer || e.peer_id == pid))
                {
                    n++;
                }
            }
            return n >= min_count;
        });
    }

    bool waitForData(const std::string &expected, int timeout_ms = 3000)
    {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        std::unique_lock<std::mutex> lk(mu);
        return cv.wait_until(lk, deadline, [&] {
            for (const auto &e : events)
            {
                if (e.event == POTR_EVENT_DATA && e.payload == expected)
                {
                    return true;
                }
            }
            return false;
        });
    }

    bool findFirstPeer(potr_event ev, potr_peer_id &out)
    {
        std::lock_guard<std::mutex> lk(mu);
        for (const auto &e : events)
        {
            if (e.event == ev)
            {
                out = e.peer_id;
                return true;
            }
        }
        return false;
    }

    bool findLastPeer(potr_event ev, potr_peer_id &out)
    {
        std::lock_guard<std::mutex> lk(mu);
        for (auto it = events.rbegin(); it != events.rend(); ++it)
        {
            if (it->event == ev)
            {
                out = it->peer_id;
                return true;
            }
        }
        return false;
    }

    /**
     *  切断、接続、データの列を、空白で区切って返します。D は切断、C は接続、それ以外はデータの内容です。
     *  filter_peer が真の場合は、pid の通知だけを対象とします。
     */
    std::string sequence(potr_peer_id pid = POTR_PEER_NA, bool filter_peer = false)
    {
        std::lock_guard<std::mutex> lk(mu);
        std::string out;
        for (const auto &e : events)
        {
            std::string token = e.payload;
            if (e.event == POTR_EVENT_DISCONNECTED)
            {
                token = "D";
            }
            else if (e.event == POTR_EVENT_CONNECTED)
            {
                token = "C";
            }
            else if (e.event != POTR_EVENT_DATA)
            {
                continue;
            }
            if (!filter_peer || e.peer_id == pid)
            {
                out += (out.empty() ? "" : " ") + token;
            }
        }
        return out;
    }

    std::vector<std::string> dataPayloads()
    {
        std::lock_guard<std::mutex> lk(mu);
        std::vector<std::string> out;
        for (const auto &e : events)
        {
            if (e.event == POTR_EVENT_DATA)
            {
                out.push_back(e.payload);
            }
        }
        return out;
    }
};

// porter のコールバックには user_data がないため、スロット番号で EventLog へ振り分ける。
constexpr size_t kMaxLogs = 8U;
EventLog *g_logs[kMaxLogs] = {};

void cbSlot0(int64_t sid, potr_peer_id pid, potr_event ev, const void *d, size_t s)
{
    if (g_logs[0] != nullptr)
    {
        g_logs[0]->push(sid, pid, ev, d, s);
    }
}
void cbSlot1(int64_t sid, potr_peer_id pid, potr_event ev, const void *d, size_t s)
{
    if (g_logs[1] != nullptr)
    {
        g_logs[1]->push(sid, pid, ev, d, s);
    }
}
void cbSlot2(int64_t sid, potr_peer_id pid, potr_event ev, const void *d, size_t s)
{
    if (g_logs[2] != nullptr)
    {
        g_logs[2]->push(sid, pid, ev, d, s);
    }
}
void cbSlot3(int64_t sid, potr_peer_id pid, potr_event ev, const void *d, size_t s)
{
    if (g_logs[3] != nullptr)
    {
        g_logs[3]->push(sid, pid, ev, d, s);
    }
}

potr_recv_fn kCallbacks[4] = {cbSlot0, cbSlot1, cbSlot2, cbSlot3};

void writeBe16(uint8_t *p, uint16_t v)
{
    uint16_t n = cplat_hton16(v);
    std::memcpy(p, &n, sizeof(n));
}

void writeBe32(uint8_t *p, uint32_t v)
{
    uint32_t n = cplat_hton32(v);
    std::memcpy(p, &n, sizeof(n));
}

void writeBe64(uint8_t *p, uint64_t v)
{
    uint64_t n = cplat_hton64(v);
    std::memcpy(p, &n, sizeof(n));
}

void writeHeader(uint8_t hdr[POTR_PACKET_HEADER_WIRE_SIZE], int64_t service_id, int64_t tv_sec, int64_t tv_nsec,
                 uint32_t session_id, uint32_t seq_num, uint32_t ack_num, uint16_t flags, uint16_t payload_size,
                 uint32_t protocol_version, uint32_t member_id, uint32_t tx_hi, uint64_t tx_lo)
{
    std::memset(hdr, 0, POTR_PACKET_HEADER_WIRE_SIZE);
    writeBe64(hdr + 0, static_cast<uint64_t>(service_id));
    writeBe64(hdr + 8, static_cast<uint64_t>(tv_sec));
    writeBe32(hdr + 16, session_id);
    writeBe32(hdr + 20, seq_num);
    writeBe32(hdr + 24, ack_num);
    writeBe16(hdr + 28, flags);
    writeBe16(hdr + 30, payload_size);
    writeBe32(hdr + 32, 0U);
    writeBe32(hdr + 36, protocol_version);
    writeBe32(hdr + 40, member_id);
    writeBe32(hdr + 44, tx_hi);
    writeBe64(hdr + 48, tx_lo);
    writeBe64(hdr + 88, static_cast<uint64_t>(tv_nsec));
}

std::vector<uint8_t> buildPlainDataPayload(const std::string &msg, uint16_t elem_flags = 0U)
{
    std::vector<uint8_t> out(POTR_PAYLOAD_ELEM_HDR_SIZE + msg.size());
    writeBe16(out.data(), elem_flags);
    writeBe32(out.data() + 2, static_cast<uint32_t>(msg.size()));
    if (!msg.empty())
    {
        std::memcpy(out.data() + POTR_PAYLOAD_ELEM_HDR_SIZE, msg.data(), msg.size());
    }
    return out;
}

// [サブ手順 名前=unicastRawGroupTest.buildPskPacket]
/** 暗号化しないパケットを 1 個作ります。DATA 以外では msg に空文字列を渡します。 */
std::vector<uint8_t> buildPlainPacket(uint32_t member_id, int64_t tv_sec, uint32_t session_id, uint32_t seq_num,
                                      uint32_t ack_num, uint16_t flags, uint64_t tx_counter, const std::string &msg,
                                      uint16_t elem_flags = 0U)
{
    std::vector<uint8_t> body;
    if (!msg.empty())
    {
        body = buildPlainDataPayload(msg, elem_flags);
    }
    std::vector<uint8_t> pkt(POTR_PACKET_HEADER_WIRE_SIZE + body.size());
    writeHeader(pkt.data(), kServiceId, tv_sec, 0, session_id, seq_num, ack_num, flags,
                static_cast<uint16_t>(body.size()), POTR_PROTOCOL_VERSION, member_id, 0U, tx_counter);
    std::copy(body.begin(), body.end(), pkt.begin() + POTR_PACKET_HEADER_WIRE_SIZE);
    return pkt;
}

std::vector<uint8_t> buildPskPacket(const uint8_t psk[POTR_CRYPTO_KEY_SIZE], int64_t service_id, int64_t tv_sec,
                                    int64_t tv_nsec, uint32_t session_id, uint32_t seq_num, uint32_t ack_num,
                                    uint16_t flags, uint32_t member_id, uint32_t dest_member_id, uint32_t tx_hi,
                                    uint64_t tx_lo, const uint8_t *payload, size_t payload_size,
                                    bool corrupt_tag = false)
{
    uint8_t hdr[POTR_PACKET_HEADER_WIRE_SIZE];
    writeHeader(hdr, service_id, tv_sec, tv_nsec, session_id, seq_num, ack_num,
                static_cast<uint16_t>(flags | POTR_FLAG_ENCRYPTED),
                static_cast<uint16_t>(payload_size + CPLAT_CRYPTO_TAG_SIZE), POTR_PROTOCOL_VERSION, member_id, tx_hi,
                tx_lo);

    // 78-byte PSK HKDF info
    uint8_t info[78];
    static const char kLabel[] = "porter-psk-session-v6";
    std::memcpy(info, kLabel, 21U);
    writeBe32(info + 21, POTR_PROTOCOL_VERSION);
    writeBe64(info + 25, static_cast<uint64_t>(service_id));
    writeBe32(info + 33, member_id);
    writeBe64(info + 37, static_cast<uint64_t>(tv_sec));
    writeBe64(info + 45, static_cast<uint64_t>(tv_nsec));
    writeBe32(info + 53, session_id);
    info[57] = 1U;
    writeBe32(info + 58, dest_member_id);
    // 128-bit generation = full_counter >> 23
    uint64_t gen_hi = static_cast<uint64_t>(tx_hi) >> 23U;
    uint64_t gen_lo = (static_cast<uint64_t>(tx_hi) << 41U) | (tx_lo >> 23U);
    writeBe64(info + 62, gen_hi);
    writeBe64(info + 70, gen_lo);

    uint8_t key[CPLAT_CRYPTO_KEY_SIZE];
    // [状態確認] - cplat_hkdf_sha256() の戻り値が CPLAT_OK であること。
    EXPECT_EQ(CPLAT_OK,
              cplat_hkdf_sha256(key, sizeof(key), psk, POTR_CRYPTO_KEY_SIZE, nullptr, 0U, info, sizeof(info)));

    uint8_t nonce[CPLAT_CRYPTO_NONCE_SIZE];
    writeBe32(nonce, session_id);
    writeBe64(nonce + 4, tx_lo);

    std::vector<uint8_t> pkt(POTR_PACKET_HEADER_WIRE_SIZE + payload_size + CPLAT_CRYPTO_TAG_SIZE);
    std::memcpy(pkt.data(), hdr, POTR_PACKET_HEADER_WIRE_SIZE);
    size_t out_sz = payload_size + CPLAT_CRYPTO_TAG_SIZE;
    // [状態確認] - cplat_crypto_encrypt() の戻り値が CPLAT_OK であること。
    EXPECT_EQ(CPLAT_OK, cplat_crypto_encrypt(pkt.data() + POTR_PACKET_HEADER_WIRE_SIZE, &out_sz, payload, payload_size,
                                             key, nonce, hdr, POTR_PACKET_HEADER_WIRE_SIZE));
    if (corrupt_tag && !pkt.empty())
    {
        pkt.back() ^= 0xFFU;
    }
    return pkt;
}
// [サブ手順終了]

bool makeEndpoint(const char *ip, uint16_t port, cplat_ipv4_endpoint *ep_out)
{
    ep_out->address = 0U;
    ep_out->port = cplat_hton16(port);
    ep_out->pad = 0U;
    return cplat_ipv4_parse(ip, &ep_out->address) == CPLAT_OK;
}

class RawUdpSender
{
  public:
    cplat_socket sock = CPLAT_INVALID_SOCKET;

    bool open(const char *bind_ip, uint16_t bind_port)
    {
        cplat_ipv4_endpoint ep{};
        if (cplat_socket_open(CPLAT_SOCKET_UDP, &sock, nullptr) != CPLAT_OK)
        {
            return false;
        }
        if (!makeEndpoint(bind_ip, bind_port, &ep))
        {
            cplat_socket_close(sock);
            sock = CPLAT_INVALID_SOCKET;
            return false;
        }
        if (cplat_socket_bind(sock, &ep, nullptr) != CPLAT_OK)
        {
            cplat_socket_close(sock);
            sock = CPLAT_INVALID_SOCKET;
            return false;
        }
        return true;
    }

    ~RawUdpSender()
    {
        if (sock != CPLAT_INVALID_SOCKET)
        {
            cplat_socket_close(sock);
        }
    }

    // [サブ手順 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    void sendTo(const char *dst_ip, uint16_t dst_port, const uint8_t *buf, size_t len)
    {
        cplat_ipv4_endpoint dst{};
        ASSERT_TRUE(makeEndpoint(dst_ip, dst_port, &dst)); // [状態確認] - makeEndpoint() の戻り値が true であること。
        size_t sent = 0U;
        // [状態確認] - cplat_socket_sendto() の戻り値が CPLAT_OK であること。
        ASSERT_EQ(CPLAT_OK, cplat_socket_sendto(sock, buf, len, &dst, &sent, nullptr));
        ASSERT_EQ(len, sent); // [状態確認] - sent が len と一致すること。
    }
    // [サブ手順終了]
};

#if defined(PLATFORM_LINUX)
int countDirEntries(const char *path)
{
    DIR *d = opendir(path);
    if (d == nullptr)
    {
        return -1;
    }
    int count = 0;
    while (readdir(d) != nullptr)
    {
        count++;
    }
    closedir(d);
    return count;
}
#endif /* PLATFORM_LINUX */

} // namespace

class unicastRawGroupTest : public Test
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    EventLog logs[4];

    // [サブ手順 名前=unicastRawGroupTest.SetUp]
    void SetUp() override
    {
        // [状態] - cplat_net_local_ipv4_addresses() から、127.0.0.1 と getStationIps() のアドレスを返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _)).WillByDefault(Invoke(fakeLocalIpv4Addresses));
        for (size_t i = 0; i < 4; ++i)
        {
            logs[i].clear();
            // [状態] - コールバックのスロット 0 から 3 へ、空にした同じ番号のイベント ログを割り当てる。
            g_logs[i] = &logs[i];
        }
    }
    // [サブ手順終了]

    // [サブ手順 名前=unicastRawGroupTest.TearDown]
    void TearDown() override
    {
        for (size_t i = 0; i < 4; ++i)
        {
            g_logs[i] = nullptr; // [手順] - コールバックのスロット 0 から 3 のイベント ログの割り当てを外す。
        }
    }
    // [サブ手順終了]
};

// AC-05: 2 固定局が同じ定義で 1 ポートを共有し、双方向に送受信できることの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac05_bidirectionalSharedPortLoopback)
{
    // Arrange
    auto ips = getStationIps(); // [状態] - 局に割り当てる、127.0.0.0/8 の 4 個のアドレスを用意する。
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(100, 800, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = ips[0].c_str();
    members[1].member_id = 2U;
    members[1].addr[0] = ips[1].c_str();
    // [状態] - member_id 1 と 2 の固定局が、1 つのポートを共有する POTR_TYPE_UNICAST_RAW_GROUP のサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;
    potr_context *hb = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    // [状態] - member_id 2 のサービスを開き、hb に保持する。
    // [状態確認] - member_id 2 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 2U, nullptr, 0U, kCallbacks[1], &hb, nullptr));

    // Pre-Assert

    // Act
    // [手順] - ha から全員へ "fromA" を指定して potr_service_send() を呼び出す。
    // [状態確認] - ha を指定した potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(ha, POTR_PEER_ALL, "fromA", 5U, POTR_SEND_BLOCKING, nullptr));
    // [手順] - hb から全員へ "fromB" を指定して potr_service_send() を呼び出す。
    // [状態確認] - hb を指定した potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(hb, POTR_PEER_ALL, "fromB", 5U, POTR_SEND_BLOCKING, nullptr));

    // Assert
    // [確認_正常系] - "fromA" を待つ logs[1].waitForData() の戻り値が true であること。(B が A からのデータを受信したことの確認)
    EXPECT_TRUE(logs[1].waitForData("fromA"));
    // [確認_正常系] - "fromB" を待つ logs[0].waitForData() の戻り値が true であること。(A が B からのデータを受信したことの確認)
    EXPECT_TRUE(logs[0].waitForData("fromB"));

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
    // [確認_正常系] - hb を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hb));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-06: 固定局・範囲端局・重複名簿に対する 3 種検索 API の確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac06_memberAndPeerLookups)
{
    // Arrange
    auto ips = getStationIps(); // [状態] - 局に割り当てる、127.0.0.0/8 の 4 個のアドレスを用意する。
    std::string r_range = cidr24(ips[1]);
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(100, 800, 50);
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = ips[0].c_str();
    members[1].member_id = 2U;
    members[1].addr[0] = ips[2].c_str();
    members[2].member_id = 3U;
    members[2].addr[0] = r_range.c_str();
    // [状態] - member_id 1 を ips[0] の固定局、member_id 2 を開かない ips[2] の固定局、member_id 3 を ips[1] の /24 範囲の範囲端局とするサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 3U);
    potr_context *ha = nullptr;
    potr_context *hr = nullptr;
    const char *r_bind[1] = {ips[1].c_str()};

    // Pre-Assert

    // Act
    // [手順] - member_id 1 を指定して potr_service_open() を呼び出し、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    // Assert
    potr_peer_id b_id_before = POTR_PEER_NA;
    potr_peer_id tmp = POTR_PEER_NA;
    // [確認_正常系] - member_id 2 を指定した potr_peer_find_by_member() の戻り値が POTR_OK であること。(固定局 B を検索できることの確認)
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(ha, 2U, &b_id_before));
    // [確認_正常系] - b_id_before が POTR_PEER_NA 以外であること。(固定局 B に peer_id が割り当て済みであることの確認)
    EXPECT_NE(POTR_PEER_NA, b_id_before);
    // [確認_異常系] - 自局の member_id 1 を指定した potr_peer_find_by_member() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_peer_find_by_member(ha, 1U, &tmp));
    // [確認_異常系] - 範囲端局の member_id 3 を指定した potr_peer_find_by_member() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, potr_peer_find_by_member(ha, 3U, &tmp));
    // [確認_異常系] - 範囲端局がまだ接続していない ips[1] を指定した potr_peer_find_by_address() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_peer_find_by_address(ha, ips[1].c_str(), &tmp));

    // Act_2
    // [手順] - member_id 3 と bind アドレス ips[1] を指定して potr_service_open() を呼び出し、hr に保持する。
    // [状態確認] - member_id 3 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 3U, r_bind, 1U, kCallbacks[1], &hr, nullptr));
    // [手順] - ha に POTR_EVENT_CONNECTED が 1 件通知されるまで待機する。
    // [状態確認] - 2000 ミリ秒以内に POTR_EVENT_CONNECTED を待つ logs[0].waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_CONNECTED, 1U, 2000));

    // Assert_2
    potr_peer_id b_id_after = POTR_PEER_NA;
    potr_peer_id r_id_cb = POTR_PEER_NA;
    potr_peer_id r_id_addr = POTR_PEER_NA;
    potr_peer_info info{};
    // [確認_正常系] - 接続後に member_id 2 を指定した potr_peer_find_by_member() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(ha, 2U, &b_id_after));
    // [確認_正常系] - b_id_after が b_id_before と一致すること。(固定局 B の peer_id が不変であることの確認)
    EXPECT_EQ(b_id_before, b_id_after);
    // [確認_正常系] - POTR_EVENT_CONNECTED の通知先を探した logs[0].findFirstPeer() の戻り値が true であること。
    ASSERT_TRUE(logs[0].findFirstPeer(POTR_EVENT_CONNECTED, r_id_cb));
    // [確認_正常系] - ips[1] を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, ips[1].c_str(), &r_id_addr));
    // [確認_正常系] - r_id_addr が r_id_cb と一致すること。(通知された peer_id と検索結果が一致することの確認)
    EXPECT_EQ(r_id_cb, r_id_addr);
    // [確認_正常系] - r_id_addr を指定した potr_peer_get_info() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_get_info(ha, r_id_addr, &info));
    EXPECT_EQ(3U, info.member_id); // [確認_正常系] - info.member_id が 3 であること。
    ASSERT_EQ(1U, info.path_count); // [確認_正常系] - info.path_count が 1 であること。
    EXPECT_EQ(0U, info.paths[0].path_index); // [確認_正常系] - info.paths[0].path_index が 0 であること。
    // [確認_正常系] - info.paths[0].address が ips[1] と一致すること。
    EXPECT_STREQ(ips[1].c_str(), info.paths[0].address);

    // [確認_正常系] - hr を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hr));
    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-07: 同一範囲 2 端局の区別、複製排除、不正パケットの拒否の確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac07_rawPacketFilteringAndDedup)
{
    // Arrange
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(150, 1000, 80);
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.2";
    members[2].member_id = 3U;
    members[2].addr[0] = "127.0.0.128/25";
    // [状態] - member_id 1 を 127.0.0.1、member_id 2 を 127.0.0.2 の固定局、member_id 3 を 127.0.0.128/25 の範囲端局とするサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 3U);
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    RawUdpSender attacker;
    // [状態] - 名簿に含まれない 127.0.0.4 を送信元とする UDP 送信側を用意する。
    // [状態確認] - attacker.open() の戻り値が true であること。
    ASSERT_TRUE(attacker.open("127.0.0.4", port));
    std::vector<uint8_t> elem = buildPlainDataPayload("bad");
    uint8_t pkt[POTR_PACKET_HEADER_WIRE_SIZE + 64];

    // Pre-Assert

    // Act
    // 版違い・名簿外・送信元不一致は通知 0 件
    writeHeader(pkt, kServiceId, 100, 0, 111U, 0U, 0U, POTR_FLAG_DATA, static_cast<uint16_t>(elem.size()), 5U, 2U, 0U,
                0U);
    std::memcpy(pkt + POTR_PACKET_HEADER_WIRE_SIZE, elem.data(), elem.size());
    // [手順] - プロトコル バージョン 5 のパケットを attacker から 127.0.0.1 へ送信する。(版違い)
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    attacker.sendTo("127.0.0.1", port, pkt, POTR_PACKET_HEADER_WIRE_SIZE + elem.size());

    writeHeader(pkt, kServiceId, 100, 0, 112U, 0U, 0U, POTR_FLAG_DATA, static_cast<uint16_t>(elem.size()),
                POTR_PROTOCOL_VERSION, 99U, 0U, 1U);
    // [手順] - member_id 99 のパケットを attacker から 127.0.0.1 へ送信する。(名簿外)
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    attacker.sendTo("127.0.0.1", port, pkt, POTR_PACKET_HEADER_WIRE_SIZE + elem.size());

    writeHeader(pkt, kServiceId, 100, 0, 113U, 0U, 0U, POTR_FLAG_DATA, static_cast<uint16_t>(elem.size()),
                POTR_PROTOCOL_VERSION, 2U, 0U, 2U);
    // [手順] - 127.0.0.4 から member_id 2 を名乗るパケットを 127.0.0.1 へ送信する。(送信元不一致)
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    attacker.sendTo("127.0.0.1", port, pkt, POTR_PACKET_HEADER_WIRE_SIZE + elem.size());

    std::this_thread::sleep_for(std::chrono::milliseconds(100)); // [手順] - 100 ミリ秒待機する。

    // Assert
    // [確認_異常系] - logs[0].countEvent() の POTR_EVENT_DATA の件数が 0 であること。(不正な 3 パケットが通知されないことの確認)
    EXPECT_EQ(0U, logs[0].countEvent(POTR_EVENT_DATA));
    // [確認_異常系] - logs[0].countEvent() の POTR_EVENT_CONNECTED の件数が 0 であること。(不正な 3 パケットで接続が成立しないことの確認)
    EXPECT_EQ(0U, logs[0].countEvent(POTR_EVENT_CONNECTED));

    // Arrange_2
    // 同一範囲メンバー 3 の 2 端局がそれぞれ送信
    RawUdpSender r1;
    RawUdpSender r2;
    // [状態] - 範囲 127.0.0.128/25 内の 127.0.0.129 を送信元とする UDP 送信側 r1 を用意する。
    // [状態確認] - r1.open() の戻り値が true であること。
    ASSERT_TRUE(r1.open("127.0.0.129", port));
    // [状態] - 範囲 127.0.0.128/25 内の 127.0.0.130 を送信元とする UDP 送信側 r2 を用意する。
    // [状態確認] - r2.open() の戻り値が true であること。
    ASSERT_TRUE(r2.open("127.0.0.130", port));
    std::vector<uint8_t> e1 = buildPlainDataPayload("r1");
    std::vector<uint8_t> e2 = buildPlainDataPayload("r2");

    // Act_2
    writeHeader(pkt, kServiceId, 200, 0, 201U, 0U, 0U, POTR_FLAG_DATA, static_cast<uint16_t>(e1.size()),
                POTR_PROTOCOL_VERSION, 3U, 0U, 1U);
    std::memcpy(pkt + POTR_PACKET_HEADER_WIRE_SIZE, e1.data(), e1.size());
    // [手順] - セッション 201 のデータ "r1" を r1 から 127.0.0.1 へ送信する。
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    r1.sendTo("127.0.0.1", port, pkt, POTR_PACKET_HEADER_WIRE_SIZE + e1.size());

    writeHeader(pkt, kServiceId, 200, 0, 202U, 0U, 0U, POTR_FLAG_DATA, static_cast<uint16_t>(e2.size()),
                POTR_PROTOCOL_VERSION, 3U, 0U, 1U);
    std::memcpy(pkt + POTR_PACKET_HEADER_WIRE_SIZE, e2.data(), e2.size());
    // [手順] - セッション 202 のデータ "r2" を r2 から 127.0.0.1 へ送信する。
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    r2.sendTo("127.0.0.1", port, pkt, POTR_PACKET_HEADER_WIRE_SIZE + e2.size());

    // Assert_2
    // [確認_正常系] - "r1" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("r1"));
    // [確認_正常系] - "r2" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("r2"));
    potr_peer_id p1 = POTR_PEER_NA;
    potr_peer_id p2 = POTR_PEER_NA;
    // [確認_正常系] - 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, "127.0.0.129", &p1));
    // [確認_正常系] - 127.0.0.130 を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, "127.0.0.130", &p2));
    EXPECT_NE(p1, p2); // [確認_正常系] - p2 が p1 以外であること。(同一範囲 ID でも別端局として区別されることの確認)

    // Act_3
    // 配信済みの "r1" と同じ通番の複製を、別の送出として届ける
    writeHeader(pkt, kServiceId, 200, 0, 201U, 0U, 0U, POTR_FLAG_DATA, static_cast<uint16_t>(e1.size()),
                POTR_PROTOCOL_VERSION, 3U, 0U, 2U);
    std::memcpy(pkt + POTR_PACKET_HEADER_WIRE_SIZE, e1.data(), e1.size());
    // [手順] - セッション 201 の "r1" と同じ通番 0 で、送出番号だけを変えた複製を r1 から 127.0.0.1 へ送信する。
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    r1.sendTo("127.0.0.1", port, pkt, POTR_PACKET_HEADER_WIRE_SIZE + e1.size());
    std::vector<uint8_t> e3 = buildPlainDataPayload("r1_next");
    writeHeader(pkt, kServiceId, 200, 0, 201U, 1U, 0U, POTR_FLAG_DATA, static_cast<uint16_t>(e3.size()),
                POTR_PROTOCOL_VERSION, 3U, 0U, 3U);
    std::memcpy(pkt + POTR_PACKET_HEADER_WIRE_SIZE, e3.data(), e3.size());
    // [手順] - セッション 201 の続きの通番 1 のデータ "r1_next" を r1 から 127.0.0.1 へ送信する。
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    r1.sendTo("127.0.0.1", port, pkt, POTR_PACKET_HEADER_WIRE_SIZE + e3.size());

    // Assert_3
    // [確認_正常系] - "r1_next" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("r1_next"));
    // [確認_正常系] - p1 からのデータの件数が 2 であること。(複製を通知しないことの確認)
    EXPECT_EQ(2U, logs[0].countDataFrom(p1));
    // [確認_正常系] - POTR_EVENT_DISCONNECTED の件数が 0 であること。(複製で切断しないことの確認)
    EXPECT_EQ(0U, logs[0].countEvent(POTR_EVENT_DISCONNECTED));

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-08, AC-09, AC-13: 全員送信対象・宛先別採番・potr_send_results の確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac08_ac09_ac13_allSendTargetsSequencingAndResults)
{
    // Arrange
    auto ips = getStationIps(); // [状態] - 局に割り当てる、127.0.0.0/8 の 4 個のアドレスを用意する。
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(150, 1000, 80);
    potr_member_def members[4] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = ips[0].c_str();
    members[1].member_id = 2U;
    members[1].addr[0] = ips[1].c_str();
    members[2].member_id = 3U;
    members[2].addr[0] = ips[2].c_str();
    members[3].member_id = 4U;
    members[3].addr[0] = "127.0.0.128/25";
    // [状態] - member_id 1 から 3 を ips[0] から ips[2] の固定局、member_id 4 を 127.0.0.128/25 の範囲端局とするサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 4U);
    potr_context *ha = nullptr;
    potr_context *hb = nullptr;
    potr_context *hc = nullptr;

    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    potr_peer_id b_id = POTR_PEER_NA;
    potr_peer_id c_id = POTR_PEER_NA;
    // [状態] - member_id 2 の peer_id を b_id に取得する。
    // [状態確認] - member_id 2 を指定した potr_peer_find_by_member() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(ha, 2U, &b_id));
    // [状態] - member_id 3 の peer_id を c_id に取得する。
    // [状態確認] - member_id 3 を指定した potr_peer_find_by_member() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(ha, 3U, &c_id));

    potr_send_result short_items[1] = {}; // [状態] - 結果の配列が 1 要素の potr_send_results を用意する。
    potr_send_results short_res{short_items, 1U, 0U};

    // Pre-Assert

    // Act
    // B, C 未起動・範囲未認識でも固定相手 2 名へ送信成功 (AC-08, AC-13)
    // [手順] - B, C が未起動の状態で、全員へ "init" と 1 要素の結果配列を指定して potr_service_send() を呼び出す。
    // [確認_正常系] - 全員送信の potr_service_send() の戻り値が POTR_OK であること。(未起動の固定相手 2 名にも送信が成功扱いになることの確認)
    ASSERT_EQ(POTR_OK, potr_service_send(ha, POTR_PEER_ALL, "init", 4U, POTR_SEND_BLOCKING, &short_res));

    // Assert
    // [確認_正常系] - short_res.total が 2 であること。(結果配列が足りなくても、固定相手 2 名分が total に計上されることの確認)
    EXPECT_EQ(2U, short_res.total);
    EXPECT_EQ(POTR_OK, short_items[0].result); // [確認_正常系] - short_items[0].result が POTR_OK であること。

    // Act_2
    // B と C を起動し、B, C, B, ALL の順で送信 (AC-09)
    // [手順] - member_id 2 を指定して potr_service_open() を呼び出し、hb に保持する。
    // [状態確認] - member_id 2 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 2U, nullptr, 0U, kCallbacks[1], &hb, nullptr));
    // [手順] - member_id 3 を指定して potr_service_open() を呼び出し、hc に保持する。
    // [状態確認] - member_id 3 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 3U, nullptr, 0U, kCallbacks[2], &hc, nullptr));
    std::this_thread::sleep_for(std::chrono::milliseconds(50)); // [手順] - 50 ミリ秒待機する。

    // [手順] - b_id へ "b1" を指定して potr_service_send() を呼び出す。
    // [状態確認] - b_id を指定した potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(ha, b_id, "b1", 2U, POTR_SEND_BLOCKING, nullptr));
    // [手順] - c_id へ "c1" を指定して potr_service_send() を呼び出す。
    // [状態確認] - c_id を指定した potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(ha, c_id, "c1", 2U, POTR_SEND_BLOCKING, nullptr));
    // [手順] - b_id へ "b2" を指定して potr_service_send() を呼び出す。
    // [状態確認] - b_id を指定した potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(ha, b_id, "b2", 2U, POTR_SEND_BLOCKING, nullptr));
    potr_send_result all_items[4] = {};
    potr_send_results all_res{all_items, 4U, 0U};
    // [手順] - 全員へ "all" と 4 要素の結果配列を指定して potr_service_send() を呼び出す。
    // [確認_正常系] - 全員送信の potr_service_send() の戻り値が POTR_OK であること。(B, C が起動した後の全員送信が成功することの確認)
    ASSERT_EQ(POTR_OK, potr_service_send(ha, POTR_PEER_ALL, "all", 3U, POTR_SEND_BLOCKING, &all_res));

    // Assert_2
    // [確認_正常系] - all_res.total が 2 であること。(全員送信の対象が固定相手 2 名であることの確認)
    EXPECT_EQ(2U, all_res.total);
    // B は 3 件、C は 2 件、A は 0 件
    // [確認_正常系] - POTR_EVENT_DATA を 3 件待つ logs[1].waitForEvent() の戻り値が true であること。(B が "b1"、"b2"、"all" を受信したことの確認)
    EXPECT_TRUE(logs[1].waitForEvent(POTR_EVENT_DATA, 3U, 2000));
    // [確認_正常系] - POTR_EVENT_DATA を 2 件待つ logs[2].waitForEvent() の戻り値が true であること。(C が "c1"、"all" を受信したことの確認)
    EXPECT_TRUE(logs[2].waitForEvent(POTR_EVENT_DATA, 2U, 2000));
    // [確認_正常系] - logs[1].countEvent() の POTR_EVENT_DATA の件数が 3 であること。(B への送信が宛先別に採番され、3 件だけ届いたことの確認)
    EXPECT_EQ(3U, logs[1].countEvent(POTR_EVENT_DATA));
    // [確認_正常系] - logs[2].countEvent() の POTR_EVENT_DATA の件数が 2 であること。(C への送信が宛先別に採番され、2 件だけ届いたことの確認)
    EXPECT_EQ(2U, logs[2].countEvent(POTR_EVENT_DATA));
    // [確認_正常系] - logs[0].countEvent() の POTR_EVENT_DATA の件数が 0 であること。(自局 A がデータを受信しないことの確認)
    EXPECT_EQ(0U, logs[0].countEvent(POTR_EVENT_DATA));

    // Act_3
    // 個別切断は使えず (AC-11)、B の停止を通知した後も B へ送り続ける (AC-08)
    // [手順] - b_id を指定して potr_peer_disconnect() を呼び出す。
    int disconnect_ret = potr_peer_disconnect(ha, b_id);
    // [手順] - hb を指定して potr_service_close() を呼び出し、A に B の切断が通知されるまで待機する。
    // [状態確認] - hb を指定した potr_service_close() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_close(hb));
    // [確認_正常系] - b_id の POTR_EVENT_DISCONNECTED を 1 件待つ logs[0].waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 5000, b_id, true));
    // [手順] - 停止した B へ "b3" を指定して potr_service_send() を呼び出す。
    int stopped_ret = potr_service_send(ha, b_id, "b3", 2U, POTR_SEND_BLOCKING, nullptr);
    // [手順] - 全員へ "all2" を指定して potr_service_send() を呼び出す。
    int stopped_all_ret = potr_service_send(ha, POTR_PEER_ALL, "all2", 4U, POTR_SEND_BLOCKING, &all_res);

    // Assert_3
    // [確認_異常系] - potr_peer_disconnect() の戻り値が POTR_ERR_UNSUPPORTED であること。
    EXPECT_EQ(POTR_ERR_UNSUPPORTED, disconnect_ret);
    // [確認_正常系] - logs[0].countEvent() の b_id の POTR_EVENT_DISCONNECTED の件数が 1 であること。(個別切断の呼び出しで切断を通知しないことの確認)
    EXPECT_EQ(1U, logs[0].countEvent(POTR_EVENT_DISCONNECTED, b_id, true));
    EXPECT_EQ(POTR_OK,
              stopped_ret); // [確認_正常系] - 停止した B を指定した potr_service_send() の戻り値が POTR_OK であること。
    // [確認_正常系] - B の停止の後の全員送信の potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, stopped_all_ret);
    EXPECT_EQ(
        2U,
        all_res.total); // [確認_正常系] - all_res.total が 2 であること。(切断の通知の後も B を対象に含めることの確認)
    // [確認_正常系] - "all2" を待つ logs[2].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[2].waitForData("all2"));

    // Act_4
    // 固定の相手がなく、範囲の端局も未認識なら、対象 0 人で POTR_ERR_DISCONNECTED (AC-08)
    potr_member_def alone_members[2] = {members[0], members[3]};
    potr_service_def alone = makeBaseGroupService(allocPort(), alone_members, 2U);
    potr_context *halone = nullptr;
    // [手順] - 固定局が自局だけの名簿を指定して potr_service_open() を呼び出し、halone に保持する。
    // [状態確認] - 固定局が自局だけの名簿を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &alone, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[3], &halone, nullptr));
    // [手順] - halone から全員を指定して potr_service_send() を呼び出す。
    int alone_ret = potr_service_send(halone, POTR_PEER_ALL, "x", 1U, POTR_SEND_BLOCKING, nullptr);

    // Assert_4
    // [確認_異常系] - 送信対象がない potr_service_send() の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, alone_ret);

    // [確認_正常系] - halone を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(halone));
    // [確認_正常系] - hc を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hc));
    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-10, AC-11: RAW 欠番切断後の peer_id 維持、FIN と期限切れの記録、個別切断の拒否の確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac10_ac11_gapDisconnectFinUnsupportedDisconnectAndExpiredReplay)
{
    // Arrange
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(120, 450, 40);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.128/25";
    // [状態] - member_id 1 を 127.0.0.1 の固定局、member_id 2 を 127.0.0.128/25 の範囲端局とするサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;

    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    RawUdpSender r;
    // [状態] - 範囲 127.0.0.128/25 内の 127.0.0.129 を送信元とする UDP 送信側 r を用意する。
    // [状態確認] - r.open() の戻り値が true であること。
    ASSERT_TRUE(r.open("127.0.0.129", port));

    // [状態] - メンバー 2 の DATA パケットを 127.0.0.1 へ送信するラムダ sendData() を用意する。
    auto sendData = [&](uint32_t sid, int64_t ts, uint32_t seq, uint64_t ctr, const std::string &msg) {
        std::vector<uint8_t> elem = buildPlainDataPayload(msg);
        std::vector<uint8_t> pkt(POTR_PACKET_HEADER_WIRE_SIZE + elem.size());
        writeHeader(pkt.data(), kServiceId, ts, 0, sid, seq, 0U, POTR_FLAG_DATA, static_cast<uint16_t>(elem.size()),
                    POTR_PROTOCOL_VERSION, 2U, 0U, ctr);
        std::memcpy(pkt.data() + POTR_PACKET_HEADER_WIRE_SIZE, elem.data(), elem.size());
        r.sendTo("127.0.0.1", port, pkt.data(), pkt.size());
    };
    // [状態] - メンバー 2 の FIN パケットを 127.0.0.1 へ送信するラムダ sendFin() を用意する。
    auto sendFin = [&](uint32_t sid, int64_t ts, uint64_t ctr) {
        uint8_t pkt[POTR_PACKET_HEADER_WIRE_SIZE];
        writeHeader(pkt, kServiceId, ts, 0, sid, 0U, 0U, POTR_FLAG_FIN, 0U, POTR_PROTOCOL_VERSION, 2U, 0U, ctr);
        r.sendTo("127.0.0.1", port, pkt, sizeof(pkt));
    };

    // Pre-Assert

    // Act
    // 初回 DATA で接続 + 欠番の注入 → 切断と接続の後に "m2" を渡し、peer_id は不変 (AC-10)
    // [手順] - セッション 10、seq 0 のデータ "m0" を r から送信する。
    sendData(10U, 1000, 0U, 1U, "m0"); // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    // [手順] - ha が "m0" を受信するまで待機する。
    // [状態確認] - "m0" を待つ logs[0].waitForData() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForData("m0"));
    potr_peer_id pid1 = POTR_PEER_NA;
    // [手順] - 127.0.0.129 を指定して potr_peer_find_by_address() を呼び出し、pid1 に取得する。
    // [状態確認] - 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, "127.0.0.129", &pid1));
    // [手順] - seq 1 を欠番にして、seq 2 のデータ "m2" を r から送信する。
    sendData(10U, 1000, 2U, 2U, "m2"); // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    // [手順] - pid1 に POTR_EVENT_DISCONNECTED が通知されるまで待機する。
    // [確認_正常系] - pid1 の POTR_EVENT_DISCONNECTED を 1 件待つ logs[0].waitForEvent() の戻り値が true であること。(欠番で切断が通知されることの確認)
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 1000, pid1, true));
    // [手順] - 送信者が続ける次の seq 3 のデータ "m3" を r から送信する。
    sendData(10U, 1000, 3U, 3U, "m3"); // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    // [手順] - ha が "m3" を受信するまで待機する。
    // [確認_正常系] - "m3" を待つ logs[0].waitForData() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForData("m3"));
    const std::string gap_sequence = logs[0].sequence(pid1, true); // [手順] - pid1 の通知の列を取得する。
    potr_peer_id pid1_after = POTR_PEER_NA;
    // [手順] - 127.0.0.129 を指定して potr_peer_find_by_address() を呼び出し、pid1_after に取得する。
    // [確認_正常系] - 再開後に 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, "127.0.0.129", &pid1_after));

    // Assert
    // [確認_正常系] - pid1 の通知の列が、欠落の位置の切断と接続の後に、待たせていた "m2" を渡した形であること。
    EXPECT_EQ("C m0 D C m2 m3", gap_sequence);
    // [確認_正常系] - pid1_after が pid1 と一致すること。(RAW 欠番切断後も範囲端局の peer_id が不変であることの確認)
    EXPECT_EQ(pid1, pid1_after);

    // Act_2
    // FIN で解放 → 同じセッションは戻らず、新セッションは別 peer_id (AC-11)
    // [手順] - セッション 10 の FIN を r から送信する。
    sendFin(10U, 1000, 4U); // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    // [手順] - pid1 に 2 件目の POTR_EVENT_DISCONNECTED が通知されるまで待機する。
    // [確認_正常系] - pid1 の POTR_EVENT_DISCONNECTED を 2 件待つ logs[0].waitForEvent() の戻り値が true であること。(FIN で切断が通知されることの確認)
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 2U, 1000, pid1, true));
    // [手順] - FIN 後に、同じセッション 10 のデータ "stale_fin" を r から送信する。
    sendData(10U, 1000, 0U, 5U, "stale_fin"); // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    std::this_thread::sleep_for(std::chrono::milliseconds(80)); // [手順] - 80 ミリ秒待機する。

    // Assert_2
    // [確認_異常系] - FIN 後に 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_ERR_NOT_FOUND であること。(同じセッションが戻らないことの確認)
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_peer_find_by_address(ha, "127.0.0.129", &pid1_after));

    // Act_3
    // [手順] - 新しいセッション 11 のデータ "new_after_fin" を r から送信する。
    sendData(11U, 1001, 0U, 1U, "new_after_fin"); // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    // [手順] - ha が "new_after_fin" を受信するまで待機する。
    // [確認_正常系] - "new_after_fin" を待つ logs[0].waitForData() の戻り値が true であること。(新セッションのデータが通知されることの確認)
    ASSERT_TRUE(logs[0].waitForData("new_after_fin"));
    potr_peer_id pid2 = POTR_PEER_NA;
    // [手順] - 127.0.0.129 を指定して potr_peer_find_by_address() を呼び出し、pid2 に取得する。
    // [確認_正常系] - 新セッション後に 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, "127.0.0.129", &pid2));

    // Assert_3
    EXPECT_NE(pid1, pid2); // [確認_正常系] - pid2 が pid1 以外であること。(新セッションが別の peer_id になることの確認)

    // Act_4
    // 解放済みの peer_id への個別送信は POTR_ERR_NOT_FOUND、個別切断は使えず状態も変わらない (AC-11)
    // [手順] - 解放済みの pid1 を指定して potr_service_send() を呼び出す。
    int released_ret = potr_service_send(ha, pid1, "x", 1U, POTR_SEND_BLOCKING, nullptr);
    // [手順] - 接続中の pid2 を指定して potr_peer_disconnect() を呼び出す。
    int disconnect_ret = potr_peer_disconnect(ha, pid2);
    // [手順] - 同じセッション 11 のデータ "still_connected" を r から送信する。
    sendData(11U, 1001, 1U, 2U, "still_connected"); // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]

    // Assert_4
    // [確認_異常系] - 解放済みの pid1 を指定した potr_service_send() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, released_ret);
    // [確認_異常系] - potr_peer_disconnect() の戻り値が POTR_ERR_UNSUPPORTED であること。
    EXPECT_EQ(POTR_ERR_UNSUPPORTED, disconnect_ret);
    // [確認_正常系] - "still_connected" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("still_connected"));
    // [確認_正常系] - logs[0].countEvent() の pid2 の POTR_EVENT_DISCONNECTED の件数が 0 であること。
    EXPECT_EQ(0U, logs[0].countEvent(POTR_EVENT_DISCONNECTED, pid2, true));

    // Act_5
    // EXPIRED 記録 (新セッションを放置して期限切れ)
    // [手順] - 新しいセッション 12 のデータ "exp_before" を r から送信する。
    sendData(12U, 1002, 0U, 10U, "exp_before"); // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    // [手順] - ha が "exp_before" を受信するまで待機する。
    // [状態確認] - "exp_before" を待つ logs[0].waitForData() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForData("exp_before"));
    potr_peer_id pid3 = POTR_PEER_NA;
    // [手順] - 127.0.0.129 を指定して potr_peer_find_by_address() を呼び出し、pid3 に取得する。
    // [状態確認] - 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, "127.0.0.129", &pid3));
    // [手順] - セッション 12 を放置して、pid3 に 2 件目の POTR_EVENT_DISCONNECTED が通知されるまで待機する。
    // [確認_正常系] - pid3 の POTR_EVENT_DISCONNECTED を 2 件待つ logs[0].waitForEvent() の戻り値が true であること。(セッション 11 から 12 への更新の 1 件に続いて、放置したセッションが期限切れで切断されることの確認)
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 2U, 1500, pid3, true));
    // 注意: 暗号化無効時は再送攻撃検出窓が働かないため、EXPIRED の厳密な counter<=max 検査は PSK 側で行う。
    // [手順] - 期限切れ後に、同じセッション 12 のデータ "exp_after" を r から送信する。
    sendData(12U, 1002, 0U, 11U, "exp_after"); // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    // [手順] - ha が "exp_after" を受信するまで待機する。
    // [確認_正常系] - "exp_after" を待つ logs[0].waitForData() の戻り値が true であること。(期限切れ後の同じセッションのデータが通知されることの確認)
    ASSERT_TRUE(logs[0].waitForData("exp_after"));
    potr_peer_id pid4 = POTR_PEER_NA;
    // [手順] - 127.0.0.129 を指定して potr_peer_find_by_address() を呼び出し、pid4 に取得する。
    // [確認_正常系] - 期限切れ後に 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, "127.0.0.129", &pid4));

    // Assert_5
    // [確認_正常系] - pid4 が pid3 以外であること。(期限切れ後の同一セッションが新しい peer_id になることの確認)
    EXPECT_NE(pid3, pid4);

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-12: 範囲端局の再起動で別経路から新セッションが届いたとき peer_id を維持することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac12_rangeRestartAltPathKeepsPeerId)
{
    // Arrange
    auto ips = getStationIps(); // [状態] - 局に割り当てる、127.0.0.0/8 の 4 個のアドレスを用意する。
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(150, 1000, 60);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = ips[0].c_str();
    members[0].addr[1] = ips[1].c_str();
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.128/25";
    members[1].addr[1] = "127.0.0.128/25";
    // [状態] - member_id 1 を ips[0] と ips[1] の 2 経路を持つ固定局、member_id 2 を 127.0.0.128/25 の 2 経路を持つ範囲端局とするサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;

    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    RawUdpSender r;
    // [状態] - 範囲 127.0.0.128/25 内の 127.0.0.129 を送信元とする UDP 送信側 r を用意する。
    // [状態確認] - r.open() の戻り値が true であること。
    ASSERT_TRUE(r.open("127.0.0.129", port));

    // [状態] - メンバー 2 の DATA パケットを指定した宛先アドレスへ送信するラムダ sendToPath() を用意する。
    auto sendToPath = [&](const char *dst, uint32_t sid, int64_t ts, uint32_t seq, uint64_t ctr,
                          const std::string &msg, uint16_t elem_flags = 0U) {
        std::vector<uint8_t> elem = buildPlainDataPayload(msg, elem_flags);
        std::vector<uint8_t> pkt(POTR_PACKET_HEADER_WIRE_SIZE + elem.size());
        writeHeader(pkt.data(), kServiceId, ts, 0, sid, seq, 0U, POTR_FLAG_DATA, static_cast<uint16_t>(elem.size()),
                    POTR_PROTOCOL_VERSION, 2U, 0U, ctr);
        std::memcpy(pkt.data() + POTR_PACKET_HEADER_WIRE_SIZE, elem.data(), elem.size());
        r.sendTo(dst, port, pkt.data(), pkt.size());
    };

    // Pre-Assert

    // Act
    // path0 と path1 で旧セッションを受信後、path1 だけに新セッションを送出
    // [手順] - path0 の ips[0] へ、セッション 20、seq 0 のデータ "old0" を r から送信する。
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    sendToPath(ips[0].c_str(), 20U, 2000, 0U, 1U, "old0");
    // [手順] - path1 の ips[1] へ、セッション 20、seq 1 のデータ "old1" を r から送信する。
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    sendToPath(ips[1].c_str(), 20U, 2000, 1U, 2U, "old1");
    // [手順] - ha が "old1" を受信するまで待機する。
    // [状態確認] - "old1" を待つ logs[0].waitForData() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForData("old1"));
    potr_peer_id pid_before = POTR_PEER_NA;
    // [手順] - 127.0.0.129 を指定して potr_peer_find_by_address() を呼び出し、pid_before に取得する。
    // [状態確認] - 再起動前に 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, "127.0.0.129", &pid_before));

    // [手順] - path1 の ips[1] へ、セッション 20、seq 2 の、続きのある断片 "old_frag" を r から送信する。(未完の断片を残す)
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    sendToPath(ips[1].c_str(), 20U, 2000, 2U, 3U, "old_frag", POTR_FLAG_MORE_FRAG);

    // [手順] - path1 の ips[1] へ、新しいセッション 21 のデータ "new_alt" を r から送信する。
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    sendToPath(ips[1].c_str(), 21U, 2001, 0U, 1U, "new_alt");
    // [手順] - ha が "new_alt" を受信するまで待機する。
    // [確認_正常系] - "new_alt" を待つ logs[0].waitForData() の戻り値が true であること。(別経路の新セッションのデータが、旧セッションの断片とつながらずに通知されることの確認)
    ASSERT_TRUE(logs[0].waitForData("new_alt"));
    // 遅延到着した旧セッション DATA は通知されない
    // [手順] - path0 の ips[0] へ、旧セッション 20 のデータ "old_late" を r から送信する。(遅延到着)
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    sendToPath(ips[0].c_str(), 20U, 2000, 3U, 4U, "old_late");
    std::this_thread::sleep_for(std::chrono::milliseconds(80)); // [手順] - 80 ミリ秒待機する。

    // Assert
    potr_peer_id pid_after = POTR_PEER_NA;
    // [確認_正常系] - 再起動後に 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, "127.0.0.129", &pid_after));
    // [確認_正常系] - pid_after が pid_before と一致すること。(範囲端局の再起動後も peer_id を維持することの確認)
    EXPECT_EQ(pid_before, pid_after);
    // [確認_正常系] - pid_before の POTR_EVENT_DISCONNECTED を数えた logs[0].countEvent() の戻り値が 1 以上であること。(旧セッションの切断が通知されたことの確認)
    EXPECT_GE(logs[0].countEvent(POTR_EVENT_DISCONNECTED, pid_before, true), 1U);
    auto payloads = logs[0].dataPayloads();
    // [確認_異常系] - "old_late" を探した std::find() の戻り値が payloads.end() と一致すること。(遅延到着した旧セッションのデータが通知されないことの確認)
    EXPECT_EQ(payloads.end(), std::find(payloads.begin(), payloads.end(), "old_late"));

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-16: 固定の相手だけで max_peers を超える設定は拒否し、範囲上限超過は破棄して既存を維持することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac16_maxPeersSaturationAndFixedExceedsMax)
{
    // Arrange
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(150, 1000, 50);
    potr_member_def bad_members[3] = {};
    bad_members[0].member_id = 1U;
    bad_members[0].addr[0] = "127.0.0.1";
    bad_members[1].member_id = 2U;
    bad_members[1].addr[0] = "127.0.0.2";
    bad_members[2].member_id = 3U;
    bad_members[2].addr[0] = "127.0.0.3";
    // [状態] - 固定局 3 件 (相手は 2 局) に対して max_peers を 1 とした、設定が不正なサービス定義を用意する。
    potr_service_def bad_s = makeBaseGroupService(port, bad_members, 3U, 1U);
    // [状態] - 固定局 3 件 (相手は 2 局) に対して max_peers を 2 とした、上限ちょうどのサービス定義を用意する。
    potr_service_def full_s = makeBaseGroupService(port, bad_members, 3U, 2U);
    potr_context *ha = nullptr;
    potr_context *hfull = nullptr;

    // Pre-Assert

    // Act
    // [手順] - 相手の数が max_peers を超える定義を指定して potr_service_open() を呼び出す。
    int bad_ret = potr_service_open(&g, &bad_s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr);
    // [手順] - 相手の数が max_peers と等しい定義を指定して potr_service_open() を呼び出す。
    int full_ret = potr_service_open(&g, &full_s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &hfull, nullptr);
    if (hfull != nullptr)
    {
        (void)potr_service_close(hfull); // [手順] - 開いたサービスを閉じる。
    }

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, bad_ret); // [確認_異常系] - bad_ret が POTR_ERR_INVALID_CONFIG であること。
    // [確認_正常系] - full_ret が POTR_OK であること。(max_peers と比べる相手の数に、自局を含めないことの確認)
    EXPECT_EQ(POTR_OK, full_ret);

    // Arrange_2
    // 固定 2 + 範囲 1、max_peers = 2 (範囲枠 = 1)
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.2";
    members[2].member_id = 3U;
    members[2].addr[0] = "127.0.0.128/25";
    // [状態] - 固定局 2 件と範囲端局 1 件に対して max_peers を 2 (範囲の枠は 1) としたサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 3U, 2U);
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    RawUdpSender r1;
    RawUdpSender r2;
    // [状態] - 範囲 127.0.0.128/25 内の 127.0.0.129 を送信元とする UDP 送信側 r1 を用意する。
    // [状態確認] - r1.open() の戻り値が true であること。
    ASSERT_TRUE(r1.open("127.0.0.129", port));
    // [状態] - 範囲 127.0.0.128/25 内の 127.0.0.130 を送信元とする UDP 送信側 r2 を用意する。
    // [状態確認] - r2.open() の戻り値が true であること。
    ASSERT_TRUE(r2.open("127.0.0.130", port));

    // [状態] - メンバー 3 の DATA パケットを指定した送信側から 127.0.0.1 へ送信するラムダ sendData() を用意する。
    auto sendData = [&](RawUdpSender &sender, uint32_t sid, const std::string &msg) {
        std::vector<uint8_t> elem = buildPlainDataPayload(msg);
        std::vector<uint8_t> pkt(POTR_PACKET_HEADER_WIRE_SIZE + elem.size());
        writeHeader(pkt.data(), kServiceId, 3000, 0, sid, 0U, 0U, POTR_FLAG_DATA, static_cast<uint16_t>(elem.size()),
                    POTR_PROTOCOL_VERSION, 3U, 0U, 1U);
        std::memcpy(pkt.data() + POTR_PACKET_HEADER_WIRE_SIZE, elem.data(), elem.size());
        sender.sendTo("127.0.0.1", port, pkt.data(), pkt.size());
    };

    // Act_2
    // [手順] - セッション 31 のデータ "r1_ok" を r1 から送信する。
    sendData(r1, 31U, "r1_ok"); // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    // [手順] - ha が "r1_ok" を受信するまで待機する。
    // [確認_正常系] - "r1_ok" を待つ logs[0].waitForData() の戻り値が true であること。(範囲の枠内の端局が受け付けられることの確認)
    ASSERT_TRUE(logs[0].waitForData("r1_ok"));
    // [手順] - 範囲の枠が埋まった状態で、セッション 32 のデータ "r2_drop" を r2 から送信する。
    sendData(r2, 32U, "r2_drop"); // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    std::this_thread::sleep_for(std::chrono::milliseconds(100)); // [手順] - 100 ミリ秒待機する。

    // Assert_2
    potr_peer_id tmp = POTR_PEER_NA;
    // [確認_正常系] - 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。(既存の端局が維持されることの確認)
    EXPECT_EQ(POTR_OK, potr_peer_find_by_address(ha, "127.0.0.129", &tmp));
    // [確認_異常系] - 127.0.0.130 を指定した potr_peer_find_by_address() の戻り値が POTR_ERR_NOT_FOUND であること。(範囲の上限を超えた端局が破棄されることの確認)
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_peer_find_by_address(ha, "127.0.0.130", &tmp));

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-17: PSK 暗号化、認証失敗での未確保、リプレイ窓 (4095 受理 / 4096 破棄)、EXPIRED 再送防止の確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac17_pskAuthReplayWindowAndExpiredReplay)
{
    // Arrange
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(120, 450, 40);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.128/25";
    // [状態] - member_id 1 を 127.0.0.1 の固定局、member_id 2 を 127.0.0.128/25 の範囲端局とするサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U, 2U);
    s.auth = POTR_AUTH_PSK; // [状態] - 認証を POTR_AUTH_PSK、暗号化を有効にし、暗号鍵を 0x5A の繰り返しにする。
    s.encrypt_enabled = 1;
    std::memset(s.encrypt_key, 0x5A, sizeof(s.encrypt_key));
    potr_context *ha = nullptr;

    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    RawUdpSender r;
    // [状態] - 範囲 127.0.0.128/25 内の 127.0.0.129 を送信元とする UDP 送信側 r を用意する。
    // [状態確認] - r.open() の戻り値が true であること。
    ASSERT_TRUE(r.open("127.0.0.129", port));

    // Pre-Assert

    // Act
    // 認証失敗パケットでピア枠を消費しない
    std::vector<uint8_t> elem_bad = buildPlainDataPayload("bad_tag");
    // [手順] - 認証タグを壊した PSK パケットを、counter 1 で組み立てる。
    std::vector<uint8_t> bad_pkt =
        buildPskPacket(s.encrypt_key, kServiceId, 4000, 0, 41U, 0U, 0U, POTR_FLAG_DATA, 2U, 1U, 0U, 1U, elem_bad.data(),
                       elem_bad.size(), true); // [サブ手順参照 名前=unicastRawGroupTest.buildPskPacket]
    // [手順] - 認証タグを壊したパケットを r から 127.0.0.1 へ送信する。
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    r.sendTo("127.0.0.1", port, bad_pkt.data(), bad_pkt.size());
    std::this_thread::sleep_for(std::chrono::milliseconds(80)); // [手順] - 80 ミリ秒待機する。

    // Assert
    potr_peer_id tmp = POTR_PEER_NA;
    // [確認_異常系] - 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_ERR_NOT_FOUND であること。(認証失敗のパケットでピア枠を消費しないことの確認)
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_peer_find_by_address(ha, "127.0.0.129", &tmp));

    // Act_2
    // 正常パケット (counter=5000) を受信後、4095 差 (904) は受理、4096 差 (903) は破棄
    std::vector<uint8_t> e1 = buildPlainDataPayload("c5000");
    // [手順] - counter 5000 のデータ "c5000" の PSK パケットを組み立てる。
    auto p1 = buildPskPacket(s.encrypt_key, kServiceId, 4000, 0, 41U, 0U, 0U, POTR_FLAG_DATA, 2U, 1U, 0U, 5000U,
                             e1.data(), e1.size()); // [サブ手順参照 名前=unicastRawGroupTest.buildPskPacket]
    // [手順] - counter 5000 のパケットを r から 127.0.0.1 へ送信する。
    r.sendTo("127.0.0.1", port, p1.data(), p1.size()); // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    // [手順] - ha が "c5000" を受信するまで待機する。
    // [確認_正常系] - "c5000" を待つ logs[0].waitForData() の戻り値が true であること。(認証に成功した PSK パケットが通知されることの確認)
    ASSERT_TRUE(logs[0].waitForData("c5000"));

    std::vector<uint8_t> e_old = buildPlainDataPayload("c903");
    // [手順] - counter 903 のデータ "c903" の PSK パケットを組み立てる。
    auto p_old = buildPskPacket(s.encrypt_key, kServiceId, 4000, 0, 41U, 1U, 0U, POTR_FLAG_DATA, 2U, 1U, 0U, 903U,
                                e_old.data(), e_old.size()); // [サブ手順参照 名前=unicastRawGroupTest.buildPskPacket]
    // [手順] - counter 903 のパケットを r から 127.0.0.1 へ送信する。(5000 との差 4097 でリプレイ窓の外)
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    r.sendTo("127.0.0.1", port, p_old.data(), p_old.size());

    std::vector<uint8_t> e_edge = buildPlainDataPayload("c905");
    // [手順] - counter 905 のデータ "c905" の PSK パケットを組み立てる。
    // [サブ手順参照 名前=unicastRawGroupTest.buildPskPacket]
    auto p_edge = buildPskPacket(s.encrypt_key, kServiceId, 4000, 0, 41U, 1U, 0U, POTR_FLAG_DATA, 2U, 1U, 0U, 905U,
                                 e_edge.data(), e_edge.size());
    // [手順] - counter 905 のパケットを r から 127.0.0.1 へ送信する。(5000 との差 4095 でリプレイ窓の内)
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    r.sendTo("127.0.0.1", port, p_edge.data(), p_edge.size());

    // [手順] - ha が "c905" を受信するまで待機する。
    // [確認_正常系] - "c905" を待つ logs[0].waitForData() の戻り値が true であること。(リプレイ窓の内側のパケットが受理されることの確認)
    ASSERT_TRUE(logs[0].waitForData("c905"));

    // Assert_2
    auto payloads = logs[0].dataPayloads();
    // [確認_異常系] - "c903" を探した std::find() の戻り値が payloads.end() と一致すること。(リプレイ窓の外側のパケットが破棄されることの確認)
    EXPECT_EQ(payloads.end(), std::find(payloads.begin(), payloads.end(), "c903"));

    // Act_3
    // EXPIRED 記録 (max_counter=5000) の後、5000 以下は拒否し、5001 は新 peer_id で受理
    potr_peer_id pid1 = POTR_PEER_NA;
    // [手順] - 127.0.0.129 を指定して potr_peer_find_by_address() を呼び出し、pid1 に取得する。
    // [状態確認] - 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, "127.0.0.129", &pid1));
    // [手順] - セッション 41 を放置して、pid1 に POTR_EVENT_DISCONNECTED が通知されるまで待機する。
    // [確認_正常系] - pid1 の POTR_EVENT_DISCONNECTED を 1 件待つ logs[0].waitForEvent() の戻り値が true であること。(放置したセッションが期限切れで切断されることの確認)
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 1500, pid1, true));

    std::vector<uint8_t> e_replay = buildPlainDataPayload("exp_replay");
    // [手順] - 期限切れの記録と同じ counter 5000 のデータ "exp_replay" の PSK パケットを組み立てる。
    // [サブ手順参照 名前=unicastRawGroupTest.buildPskPacket]
    auto p_replay = buildPskPacket(s.encrypt_key, kServiceId, 4000, 0, 41U, 0U, 0U, POTR_FLAG_DATA, 2U, 1U, 0U, 5000U,
                                   e_replay.data(), e_replay.size());
    // [手順] - counter 5000 のパケットを r から 127.0.0.1 へ送信する。
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    r.sendTo("127.0.0.1", port, p_replay.data(), p_replay.size());
    std::this_thread::sleep_for(std::chrono::milliseconds(80)); // [手順] - 80 ミリ秒待機する。

    // Assert_3
    // [確認_異常系] - 期限切れ後に 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_ERR_NOT_FOUND であること。(記録済みの counter 以下のパケットが拒否されることの確認)
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_peer_find_by_address(ha, "127.0.0.129", &tmp));

    // Act_4
    std::vector<uint8_t> e_ok = buildPlainDataPayload("exp_ok");
    // [手順] - counter 5001 のデータ "exp_ok" の PSK パケットを組み立てる。
    auto p_ok = buildPskPacket(s.encrypt_key, kServiceId, 4000, 0, 41U, 0U, 0U, POTR_FLAG_DATA, 2U, 1U, 0U, 5001U,
                               e_ok.data(), e_ok.size()); // [サブ手順参照 名前=unicastRawGroupTest.buildPskPacket]
    // [手順] - counter 5001 のパケットを r から 127.0.0.1 へ送信する。
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo]
    r.sendTo("127.0.0.1", port, p_ok.data(), p_ok.size());
    // [手順] - ha が "exp_ok" を受信するまで待機する。
    // [確認_正常系] - "exp_ok" を待つ logs[0].waitForData() の戻り値が true であること。(記録済みの counter を超えるパケットが受理されることの確認)
    ASSERT_TRUE(logs[0].waitForData("exp_ok"));
    potr_peer_id pid2 = POTR_PEER_NA;
    // [手順] - 127.0.0.129 を指定して potr_peer_find_by_address() を呼び出し、pid2 に取得する。
    // [確認_正常系] - 期限切れ後に 127.0.0.129 を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, "127.0.0.129", &pid2));

    // Assert_4
    // [確認_正常系] - pid2 が pid1 以外であること。(期限切れ後の受理で新しい peer_id になることの確認)
    EXPECT_NE(pid1, pid2);

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-18, AC-19: 証明書方式の開始側・cert_name・peer_names・全員送信の一部失敗/全失敗の確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac18_ac19_certModeInitiatorNamesAndPartialSend)
{
    // Arrange
    auto ips = getStationIps(); // [状態] - 局に割り当てる、127.0.0.0/8 の 4 個のアドレスを用意する。
    uint16_t port = allocPort();
    std::string ca = certDataPath("ca.pem");
    std::string srv_cert = certDataPath("server.pem");
    std::string srv_key = certDataPath("server-key.pem");
    std::string cli_cert = certDataPath("client.pem");
    std::string cli_key = certDataPath("client-key.pem");
    const char *peer_names[2] = {"urn:porter:peer", "porter.test"};

    potr_global_config g = makeGlobal(120, 800, 60);
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = ips[0].c_str();
    members[0].cert_name = "urn:porter:peer"; // server.pem SAN URI と一致
    members[1].member_id = 2U;
    members[1].addr[0] = ips[1].c_str();
    members[1].cert_name = nullptr; // peer_names にフォールバック
    members[2].member_id = 3U;
    members[2].addr[0] = ips[2].c_str();
    members[2].cert_name = "porter.test"; // 未起動の固定相手 (AC-19)

    // [状態] - 証明書認証で member_id 1 から 3 の固定局を定義し、peer_names に "urn:porter:peer" と "porter.test" を指定したサービス定義 s1 を用意する。
    potr_service_def s1 = makeBaseGroupService(port, members, 3U, 4U);
    s1.auth = POTR_AUTH_CERT;
    s1.cert_file = srv_cert.c_str();
    s1.key_file = srv_key.c_str();
    s1.ca_file = ca.c_str();
    s1.peer_names = peer_names;
    s1.peer_name_count = 2U;

    // [状態] - s1 のうち、証明書とその鍵だけをクライアント用へ差し替えたサービス定義 s2 を用意する。
    potr_service_def s2 = s1;
    s2.cert_file = cli_cert.c_str();
    s2.key_file = cli_key.c_str();

    potr_context *ha = nullptr;
    potr_context *hb = nullptr;
    // [状態] - member_id 1 のサービスを s1 で開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s1, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    potr_send_result items[3] = {}; // [状態] - 結果の配列が 3 要素の potr_send_results を用意する。
    potr_send_results res{items, 3U, 0U};

    // Pre-Assert

    // Act

    // Assert
    // AC-19: B と C が両方とも未確立 → 全員失敗 (POTR_ERR_DISCONNECTED)
    // [確認_異常系] - 全員を指定した potr_service_send() の戻り値が POTR_ERR_DISCONNECTED であること。(B と C が未確立のとき全員失敗になることの確認)
    EXPECT_EQ(POTR_ERR_DISCONNECTED, potr_service_send(ha, POTR_PEER_ALL, "none", 4U, POTR_SEND_BLOCKING, &res));
    EXPECT_EQ(2U, res.total); // [確認_正常系] - res.total が 2 であること。(送信対象が固定相手 2 名であることの確認)
    // [確認_異常系] - items[0].result が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, items[0].result);
    // [確認_異常系] - items[1].result が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, items[1].result);

    // Act_2
    // B を起動 (A の ID=1 < B の ID=2 なので A が開始側)。確立後に送受信 & 一部失敗 (AC-18, AC-19)
    // [手順] - s2 と member_id 2 を指定して potr_service_open() を呼び出し、hb に保持する。
    // [状態確認] - member_id 2 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s2, POTR_ROLE_MEMBER, 2U, nullptr, 0U, kCallbacks[1], &hb, nullptr));
    // [手順] - ha に POTR_EVENT_CONNECTED が 1 件通知されるまで待機する。
    // [確認_正常系] - 4000 ミリ秒以内に POTR_EVENT_CONNECTED を待つ logs[0].waitForEvent() の戻り値が true であること。(A が開始側として証明書認証で接続を確立することの確認)
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_CONNECTED, 1U, 4000));
    // [手順] - hb に POTR_EVENT_CONNECTED が 1 件通知されるまで待機する。
    // [確認_正常系] - 4000 ミリ秒以内に POTR_EVENT_CONNECTED を待つ logs[1].waitForEvent() の戻り値が true であること。(B 側にも接続の確立が通知されることの確認)
    ASSERT_TRUE(logs[1].waitForEvent(POTR_EVENT_CONNECTED, 1U, 4000));

    // Arrange_3
    std::memset(items, 0, sizeof(items)); // [状態] - 結果の配列を 0 で埋め、全体の件数を 0 に戻す。
    res = {items, 3U, 0U};

    // Assert_3
    // AC-19: B は確立、C は未確立 → POTR_ERR_PARTIAL
    // [確認_異常系] - 全員を指定した potr_service_send() の戻り値が POTR_ERR_PARTIAL であること。(B は確立、C は未確立のとき一部失敗になることの確認)
    EXPECT_EQ(POTR_ERR_PARTIAL, potr_service_send(ha, POTR_PEER_ALL, "half", 4U, POTR_SEND_BLOCKING, &res));
    EXPECT_EQ(2U, res.total); // [確認_正常系] - res.total が 2 であること。(送信対象が固定相手 2 名であることの確認)
    // [確認_正常系] - "half" を待つ logs[1].waitForData() の戻り値が true であること。(確立済みの B にはデータが届くことの確認)
    EXPECT_TRUE(logs[1].waitForData("half"));

    // [確認_正常系] - hb を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hb));
    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-04: bind_addrs 検証、範囲外拒否、重複ローカル アドレスの明示指定、未割当経路での縮退 open
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac04_bindAddrsValidationAndFallback)
{
    // Arrange
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(100, 800, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "0.0.0.0/0"; // 複数ローカル アドレスに一致する範囲
    members[0].addr[1] = "192.0.2.0/24";
    members[1].member_id = 2U;
    members[1].addr[0] = "192.0.2.2";
    members[1].addr[1] = "198.51.100.2";
    // [状態] - member_id 1 の 1 経路目を 0.0.0.0/0 とし、複数のローカル アドレスに一致するサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U, 4U);
    potr_context *h = nullptr;

    // Pre-Assert

    // Act

    // Assert
    // 範囲に 2 つ以上のローカル IP が一致し bind_addrs が NULL → POTR_ERR_INVALID_CONFIG
    // [確認_異常系] - bind_addrs に nullptr を指定した potr_service_open() の戻り値が POTR_ERR_INVALID_CONFIG であること。(範囲に 2 つ以上のローカル アドレスが一致するとき、bind_addrs の省略を拒否することの確認)
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &h, nullptr));

    // Arrange_2
    // 範囲外の bind_addrs → POTR_ERR_INVALID_ARGUMENT
    const char *bad_bind[1] = {"198.51.100.99"};
    // [状態] - member_id 1 の 1 経路目を 127.0.0.0/24 に変更し、範囲外の bind アドレス 198.51.100.99 を用意する。
    members[0].addr[0] = "127.0.0.0/24";

    // Assert_2
    // [確認_異常系] - 範囲外の bind アドレスを指定した potr_service_open() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, bad_bind, 1U, kCallbacks[0], &h, nullptr));

    // 名簿にない member_id → 失敗
    // [確認_異常系] - 名簿にない member_id 99 を指定した potr_service_open() の戻り値が POTR_OK 以外であること。
    EXPECT_NE(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 99U, nullptr, 0U, kCallbacks[0], &h, nullptr));

    // Arrange_3
    // path0 は実在の 127.0.0.1、path1 は未割当の 192.0.2.10
    // [状態] - 経路 0 を実在の 127.0.0.1、経路 1 を未割当の 192.0.2.10 とする bind アドレスを用意する。
    const char *partial_bind[2] = {"127.0.0.1", "192.0.2.10"};

    // Act_3
    // path0 だけで縮退 open 成功
    // [手順] - 経路 1 が未割当の bind アドレスを指定して potr_service_open() を呼び出す。
    // [確認_正常系] - 未割当の経路を含む bind アドレスを指定した potr_service_open() の戻り値が POTR_OK であること。(実在する経路 0 だけで縮退して開けることの確認)
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, partial_bind, 2U, kCallbacks[0], &h, nullptr));

    // Assert_3
    // [確認_正常系] - h を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(h));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-18 (追加): 範囲端局が member_id 大小にかかわらず開始側になることと、cert_name 不一致で枠を使わないこと
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac18_certRangeInitiatorAndNameMismatch)
{
    // Arrange
    auto ips = getStationIps(); // [状態] - 局に割り当てる、127.0.0.0/8 の 4 個のアドレスを用意する。
    std::string r_range = cidr24(ips[1]);
    uint16_t port = allocPort();
    std::string ca = certDataPath("ca.pem");
    std::string srv_cert = certDataPath("server.pem");
    std::string srv_key = certDataPath("server-key.pem");
    std::string cli_cert = certDataPath("client.pem");
    std::string cli_key = certDataPath("client-key.pem");
    const char *peer_names[2] = {"urn:porter:peer", "porter.test"};

    potr_global_config g = makeGlobal(120, 800, 60);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = ips[0].c_str();
    members[0].cert_name = "urn:porter:peer";
    members[1].member_id = 10U; // 固定局 1 より大きい ID の範囲メンバー
    members[1].addr[0] = r_range.c_str();
    members[1].cert_name = "porter.test"; // client.pem SAN DNS と一致

    // [状態] - member_id 1 を固定局、member_id 10 を ips[1] の /24 範囲の範囲端局とする証明書認証のサービス定義 s_fixed を用意する。
    potr_service_def s_fixed = makeBaseGroupService(port, members, 2U, 2U);
    s_fixed.auth = POTR_AUTH_CERT;
    s_fixed.cert_file = srv_cert.c_str();
    s_fixed.key_file = srv_key.c_str();
    s_fixed.ca_file = ca.c_str();
    s_fixed.peer_names = peer_names;
    s_fixed.peer_name_count = 2U;

    // [状態] - s_fixed のうち、証明書とその鍵だけをクライアント用へ差し替えたサービス定義 s_range を用意する。
    potr_service_def s_range = s_fixed;
    s_range.cert_file = cli_cert.c_str();
    s_range.key_file = cli_key.c_str();

    const char *r_bind[1] = {ips[1].c_str()};
    potr_context *ha = nullptr;
    potr_context *hr = nullptr;

    // Pre-Assert

    // Act
    // 範囲端局 (10) が固定局 (1) へ自分から開始して接続確立
    // [手順] - member_id 1 を s_fixed で指定して potr_service_open() を呼び出し、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s_fixed, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    // [手順] - member_id 10 を s_range と bind アドレス ips[1] で指定して potr_service_open() を呼び出し、hr に保持する。
    // [状態確認] - member_id 10 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s_range, POTR_ROLE_MEMBER, 10U, r_bind, 1U, kCallbacks[1], &hr, nullptr));
    // [手順] - ha に POTR_EVENT_CONNECTED が 1 件通知されるまで待機する。
    // [確認_正常系] - 4000 ミリ秒以内に POTR_EVENT_CONNECTED を待つ logs[0].waitForEvent() の戻り値が true であること。(範囲端局が開始側として接続を確立し、固定局へ通知されることの確認)
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_CONNECTED, 1U, 4000));
    // [手順] - hr に POTR_EVENT_CONNECTED が 1 件通知されるまで待機する。
    // [確認_正常系] - 4000 ミリ秒以内に POTR_EVENT_CONNECTED を待つ logs[1].waitForEvent() の戻り値が true であること。(範囲端局側にも接続の確立が通知されることの確認)
    ASSERT_TRUE(logs[1].waitForEvent(POTR_EVENT_CONNECTED, 1U, 4000));

    // Assert
    // 接続通知後にアドレス検索でき、全員送信で送受信できる
    potr_peer_id r_pid = POTR_PEER_NA;
    // [確認_正常系] - ips[1] を指定した potr_peer_find_by_address() の戻り値が POTR_OK であること。(接続通知後に範囲端局をアドレスで検索できることの確認)
    ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, ips[1].c_str(), &r_pid));
    // [確認_正常系] - hr から全員へ "range_tls" を指定した potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(hr, POTR_PEER_ALL, "range_tls", 9U, POTR_SEND_BLOCKING, nullptr));
    // [確認_正常系] - "range_tls" を待つ logs[0].waitForData() の戻り値が true であること。(範囲端局からのデータを固定局が受信することの確認)
    EXPECT_TRUE(logs[0].waitForData("range_tls"));
    // [確認_正常系] - hr を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hr));
    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));

    // Arrange_2
    // cert_name 不一致なら認証失敗し、ピア枠を消費しない
    logs[0].clear();
    logs[1].clear();
    port = allocPort();
    s_fixed.port = port;
    s_range.port = port;
    // [状態] - 新しいポートを割り当て、member_id 10 の cert_name を証明書と一致しない "wrong.example.org" に変更する。
    members[1].cert_name = "wrong.example.org"; // 不一致

    // Act_2
    // [手順] - member_id 1 を s_fixed で指定して potr_service_open() を呼び出し、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s_fixed, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    // [手順] - member_id 10 を s_range と bind アドレス ips[1] で指定して potr_service_open() を呼び出し、hr に保持する。
    // [状態確認] - member_id 10 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s_range, POTR_ROLE_MEMBER, 10U, r_bind, 1U, kCallbacks[1], &hr, nullptr));
    std::this_thread::sleep_for(std::chrono::milliseconds(400)); // [手順] - 400 ミリ秒待機する。

    // Assert_2
    // [確認_異常系] - logs[0].countEvent() の POTR_EVENT_CONNECTED の件数が 0 であること。(cert_name の不一致で接続が確立しないことの確認)
    EXPECT_EQ(0U, logs[0].countEvent(POTR_EVENT_CONNECTED));
    potr_peer_id tmp = POTR_PEER_NA;
    // [確認_異常系] - ips[1] を指定した potr_peer_find_by_address() の戻り値が POTR_ERR_NOT_FOUND であること。(認証失敗の端局がピア枠を消費しないことの確認)
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_peer_find_by_address(ha, ips[1].c_str(), &tmp));
    // [確認_正常系] - hr を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hr));
    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-20: 1 経路の資源数 (1 ハンドル、1 ポート、1 ソケット、4 スレッド) の確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac20_fourStationOnePathResourceCounts)
{
    // Arrange
    auto ips = getStationIps(); // [状態] - 局に割り当てる、127.0.0.0/8 の 4 個のアドレスを用意する。
    const size_t open_count = 4U;
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(150, 1000, 60);
    potr_member_def members[4] = {};
    for (size_t i = 0; i < 4U; ++i)
    {
        members[i].member_id = static_cast<uint32_t>(i + 1U);
        members[i].addr[0] = ips[i].c_str(); // [状態] - member_id 1 から 4 の固定局に、アドレスを順に割り当てる。
    }
    // [状態] - 固定局 4 件が 1 経路ずつ持つサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 4U, 4U);
    potr_context *h[4] = {};

    // 共通トレーサー スレッド等の初回起動分を計測基準に含めないよう、1 回開閉する。
    potr_context *warm = nullptr;
    // [状態] - 初回起動分を計測基準に含めないため、member_id 1 のサービスを開き、warm に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &warm, nullptr));
    // [状態] - 初回起動分を計測基準に含めないため、warm を閉じる。
    // [状態確認] - warm を指定した potr_service_close() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_close(warm));
    logs[0].clear();

#if defined(PLATFORM_LINUX)
    // [状態] - 開く前の /proc/self/task のエントリ数を threads_before に取得する。
    int threads_before = countDirEntries("/proc/self/task");
    // [状態] - 開く前の /proc/self/fd のエントリ数を fds_before に取得する。
    int fds_before = countDirEntries("/proc/self/fd");
#endif /* PLATFORM_LINUX */

    // Pre-Assert

    // Act
    for (size_t i = 0; i < open_count; ++i)
    {
        // [手順] - member_id を 1 から順に指定して、open_count 局分の potr_service_open() を呼び出す。
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, static_cast<uint32_t>(i + 1U), nullptr, 0U,
                                             kCallbacks[i], &h[i], nullptr));
    }

#if defined(PLATFORM_LINUX)
    // [手順] - 開いた後の /proc/self/task のエントリ数を threads_during に取得する。
    int threads_during = countDirEntries("/proc/self/task");
    // [手順] - 開いた後の /proc/self/fd のエントリ数を fds_during に取得する。
    int fds_during = countDirEntries("/proc/self/fd");
#endif /* PLATFORM_LINUX */

    // Assert
#if defined(PLATFORM_LINUX)
    // 1 局あたり 4 スレッド (recv, send, health, notify; 記録スレッドを除く)
    // [確認_正常系] - threads_during - threads_before が open_count × 4 と一致すること。(1 局あたり recv、send、health、notify の 4 スレッドが増えることの確認)
    EXPECT_EQ(static_cast<int>(open_count * 4U), threads_during - threads_before);
    // [確認_正常系] - fds_during が fds_before より大きいこと。(局を開くとソケットなどのファイル記述子が増えることの確認)
    EXPECT_GT(fds_during, fds_before);
#endif /* PLATFORM_LINUX */

    // Act_2
    // [手順] - h[0] から全員へ "mesh" を指定して potr_service_send() を呼び出す。
    // [状態確認] - h[0] を指定した potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(h[0], POTR_PEER_ALL, "mesh", 4U, POTR_SEND_BLOCKING, nullptr));

    // Assert_2
    for (size_t i = 1U; i < open_count; ++i)
    {
        // [確認_正常系 回数=3] - "mesh" を待つ logs[i].waitForData() の戻り値が true であること。(h[0] 以外の 3 局が "mesh" を受信したことの確認)
        EXPECT_TRUE(logs[i].waitForData("mesh"));
    }

    for (size_t i = 0; i < open_count; ++i)
    {
        // [確認_正常系 回数=4] - h[i] を指定した potr_service_close() の戻り値が POTR_OK であること。(4 局すべてを閉じられることの確認)
        EXPECT_EQ(POTR_OK, potr_service_close(h[i]));
    }

#if defined(PLATFORM_LINUX)
    int threads_after = countDirEntries("/proc/self/task");
    int fds_after = countDirEntries("/proc/self/fd");
    // 終了後にスレッドと FD が残らないこと
    // [確認_正常系] - threads_after が threads_before と一致すること。(終了後にスレッドが残らないことの確認)
    EXPECT_EQ(threads_before, threads_after);
    // [確認_正常系] - fds_after が fds_before と一致すること。(終了後にファイル記述子が残らないことの確認)
    EXPECT_EQ(fds_before, fds_after);
#endif /* PLATFORM_LINUX */
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-07: 2 つの経路から届いた同じデータを 1 回だけ通知し、複製で切断しないことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac07_sameDataOverTwoPathsIsNotifiedOnce)
{
    // Arrange
    auto ips = getStationIps(); // [状態] - 局に割り当てる、127.0.0.0/8 の 4 個のアドレスを用意する。
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(1000, 10000, 200);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = ips[0].c_str();
    members[0].addr[1] = ips[1].c_str();
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.128/25";
    members[1].addr[1] = "127.0.0.128/25";
    // [状態] - member_id 1 を 2 経路の固定局、member_id 2 を 2 経路の範囲端局とするサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender r;
    // [状態] - 127.0.0.129 を送信元とする UDP 送信側 r を用意する。
    // [状態確認] - r.open() の戻り値が true であること。
    ASSERT_TRUE(r.open("127.0.0.129", port));
    // [状態] - 通番と送出番号を指定した DATA を、指定した経路の宛先へ送信するラムダ sendData() を用意する。
    auto sendData = [&](const char *dst, uint32_t seq, uint64_t ctr, const std::string &msg) {
        std::vector<uint8_t> pkt = buildPlainPacket(2U, 1000, 10U, seq, 0U, POTR_FLAG_DATA, ctr, msg);
        r.sendTo(dst, port, pkt.data(), pkt.size());
    };

    // Pre-Assert

    // Act
    // [手順] - 通番 0 から 2 の 3 件のデータを、それぞれ経路 0 と経路 1 の両方へ、送出番号を変えて送信する。
    // [サブ手順参照 名前=unicastRawGroupTest.RawUdpSender.sendTo 回数=6]
    for (uint32_t seq = 0U; seq < 3U; seq++)
    {
        std::string msg = "both" + std::to_string(seq);
        sendData(ips[0].c_str(), seq, static_cast<uint64_t>(seq) * 2U + 1U, msg);
        sendData(ips[1].c_str(), seq, static_cast<uint64_t>(seq) * 2U + 2U, msg);
    }
    // 複製の処理が終わったことを、両方の経路の最後に送る DATA の到着で確かめる
    sendData(ips[1].c_str(), 3U, 7U, "end1"); // [手順] - 通番 3 の "end1" を経路 1 へ送信する。
    bool arrived_end1 = logs[0].waitForData("end1");
    sendData(ips[0].c_str(), 4U, 8U, "end0"); // [手順] - 通番 4 の "end0" を経路 0 へ送信する。
    bool arrived_end0 = logs[0].waitForData("end0");

    // Assert
    EXPECT_TRUE(arrived_end1); // [確認_正常系] - "end1" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(arrived_end0); // [確認_正常系] - "end0" を待つ logs[0].waitForData() の戻り値が true であること。
    // [確認_正常系] - 通知されたデータの列が、複製を含まない 5 件であること。
    EXPECT_EQ(std::vector<std::string>({"both0", "both1", "both2", "end1", "end0"}), logs[0].dataPayloads());
    // [確認_正常系] - POTR_EVENT_DISCONNECTED の件数が 0 であること。
    EXPECT_EQ(0U, logs[0].countEvent(POTR_EVENT_DISCONNECTED));

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-07: 自局が範囲の端局のとき、範囲の端局からのパケットを相手として扱わず、固定の相手とだけ通信することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac07_rangeStationIgnoresOtherRangeStations)
{
    // Arrange
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(1000, 10000, 200);
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.1.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.0/24";
    members[2].member_id = 3U;
    members[2].addr[0] = "127.0.2.0/24";
    // [状態] - 固定局 1 と、範囲のメンバー 2 と 3 を持ち、範囲の端局に使える枠が 1 つ残るサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 3U, 2U);
    const char *bind_self[1] = {"127.0.0.1"};
    potr_context *ha = nullptr;
    // [状態] - 範囲の member_id 2 のサービスを、127.0.0.1 を指定して開き、ha に保持する。
    // [状態確認] - member_id 2 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 2U, bind_self, 1U, kCallbacks[0], &ha, nullptr));
    RawUdpSender same_id;
    RawUdpSender other_id;
    RawUdpSender fixed;
    // [状態] - 自局と同じ ID 2 の範囲にある 127.0.0.130 の送信側 same_id を用意する。
    // [状態確認] - same_id.open() の戻り値が true であること。
    ASSERT_TRUE(same_id.open("127.0.0.130", port));
    // [状態] - 別の ID 3 の範囲にある 127.0.2.5 の送信側 other_id を用意する。
    // [状態確認] - other_id.open() の戻り値が true であること。
    ASSERT_TRUE(other_id.open("127.0.2.5", port));
    // [状態] - 固定局 1 の 127.0.1.1 の送信側 fixed を用意する。
    // [状態確認] - fixed.open() の戻り値が true であること。
    ASSERT_TRUE(fixed.open("127.0.1.1", port));

    // Pre-Assert

    // Act
    std::vector<uint8_t> from_same = buildPlainPacket(2U, 1000, 21U, 0U, 0U, POTR_FLAG_DATA, 1U, "same");
    std::vector<uint8_t> from_other = buildPlainPacket(3U, 1000, 22U, 0U, 0U, POTR_FLAG_DATA, 1U, "other");
    std::vector<uint8_t> from_fixed = buildPlainPacket(1U, 1000, 23U, 0U, 0U, POTR_FLAG_DATA, 1U, "fixed");
    // [手順] - 同じ ID の範囲の端局から DATA を送信する。
    same_id.sendTo("127.0.0.1", port, from_same.data(), from_same.size());
    // [手順] - 別の ID の範囲の端局から DATA を送信する。
    other_id.sendTo("127.0.0.1", port, from_other.data(), from_other.size());
    // [手順] - 固定局から DATA を送信する。
    fixed.sendTo("127.0.0.1", port, from_fixed.data(), from_fixed.size());
    bool arrived_fixed = logs[0].waitForData("fixed");

    // Assert
    EXPECT_TRUE(arrived_fixed); // [確認_正常系] - "fixed" を待つ logs[0].waitForData() の戻り値が true であること。
    // [確認_正常系] - 通知されたデータの列が "fixed" の 1 件であること。(範囲の端局のデータを通知しないことの確認)
    EXPECT_EQ(std::vector<std::string>({"fixed"}), logs[0].dataPayloads());
    // [確認_正常系] - POTR_EVENT_CONNECTED の件数が 1 であること。
    EXPECT_EQ(1U, logs[0].countEvent(POTR_EVENT_CONNECTED));
    potr_peer_id found = POTR_PEER_NA;
    // [確認_正常系] - 127.0.0.130 を指定した potr_peer_find_by_address() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_peer_find_by_address(ha, "127.0.0.130", &found));
    // [確認_正常系] - 127.0.2.5 を指定した potr_peer_find_by_address() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_peer_find_by_address(ha, "127.0.2.5", &found));

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-10: 別の相手からの受信が続く間も、欠番の待機期限を守り、その相手だけに欠落を通知することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac10_gapTimeoutIsKeptWhileOtherPeerSends)
{
    // Arrange
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(1000, 20000, 200);
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.2";
    members[2].member_id = 3U;
    members[2].addr[0] = "127.0.0.3";
    // [状態] - 固定局 3 件で、欠番の待機期限を 200 ミリ秒とするサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 3U);
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender b;
    RawUdpSender c;
    // [状態] - member_id 2 の送信側 b を用意する。
    // [状態確認] - b.open() の戻り値が true であること。
    ASSERT_TRUE(b.open("127.0.0.2", port));
    // [状態] - member_id 3 の送信側 c を用意する。
    // [状態確認] - c.open() の戻り値が true であること。
    ASSERT_TRUE(c.open("127.0.0.3", port));
    potr_peer_id b_id = POTR_PEER_NA;
    potr_peer_id c_id = POTR_PEER_NA;
    // [状態] - member_id 2 と 3 の peer_id を取得する。
    // [状態確認] - member_id 2 を指定した potr_peer_find_by_member() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(ha, 2U, &b_id));
    // [状態確認] - member_id 3 を指定した potr_peer_find_by_member() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(ha, 3U, &c_id));

    // Pre-Assert

    // Act
    std::vector<uint8_t> b0 = buildPlainPacket(2U, 1000, 10U, 0U, 0U, POTR_FLAG_DATA, 1U, "b0");
    std::vector<uint8_t> b2 = buildPlainPacket(2U, 1000, 10U, 2U, 0U, POTR_FLAG_DATA, 2U, "b2");
    b.sendTo("127.0.0.1", port, b0.data(), b0.size()); // [手順] - b から通番 0 のデータを送信する。
    b.sendTo("127.0.0.1", port, b2.data(), b2.size()); // [手順] - b から、通番 1 を飛ばした通番 2 のデータを送信する。
    // [手順] - b の切断が通知されるまで (最長 10 秒)、c から間隔を空けずにデータを送信し続ける。
    bool b_disconnected = false;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (uint32_t seq = 0U; !b_disconnected && std::chrono::steady_clock::now() < deadline; seq++)
    {
        std::vector<uint8_t> pkt =
            buildPlainPacket(3U, 1000, 11U, seq, 0U, POTR_FLAG_DATA, static_cast<uint64_t>(seq) + 1U, "c");
        c.sendTo("127.0.0.1", port, pkt.data(), pkt.size());
        b_disconnected = logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 5, b_id, true);
    }

    // Assert
    // [確認_正常系] - c の送信が続く間に b の切断が通知されたことを示す b_disconnected が true であること。
    EXPECT_TRUE(b_disconnected);
    // [確認_正常系] - c の POTR_EVENT_DISCONNECTED の件数が 0 であること。(該当する送信者だけに通知することの確認)
    EXPECT_EQ(0U, logs[0].countEvent(POTR_EVENT_DISCONNECTED, c_id, true));
    // [確認_正常系] - "b2" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("b2"));
    // [確認_正常系] - b の通知の列が、欠落の位置の切断と接続の後に、待たせていた "b2" を渡した形であること。
    EXPECT_EQ("C b0 D C b2", logs[0].sequence(b_id, true));

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

namespace
{

/** reorder_timeout の指定の組です。 */
struct GapWaitParam
{
    const char *name;
    int64_t reorder_timeout_ms; /**< 待つ時間 [ms]。負の値は省略を表す。 */
};

void PrintTo(const GapWaitParam &, std::ostream *);
void PrintTo(const GapWaitParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", reorder_timeout_ms: " << p.reorder_timeout_ms;
}

} // namespace

class unicastRawGroupGapWaitTest : public unicastRawGroupTest, public WithParamInterface<GapWaitParam>
{
};

// AC-10: 離れた 2 か所の欠番、続けて 2 個の欠番、受信ウィンドウの満杯で、欠落の位置だけを通知し、届いたデータをすべて渡すことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_P(unicastRawGroupGapWaitTest, notifiesEachLossAndDeliversReceivedData)
{
    // Arrange
    const GapWaitParam &param = GetParam();
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(1000, 20000, 0);
    if (param.reorder_timeout_ms < 0)
    {
        g.reorder_timeout = makeInherit();
    }
    else
    {
        g.reorder_timeout = makeMs(param.reorder_timeout_ms);
    } // [状態] - reorder_timeout を、param の指定 (省略、0、明示) にする。
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.128/25";
    // [状態] - 相手を範囲の端局とする、受信ウィンドウが 16 個のサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender b;
    // [状態] - 範囲の端局の送信側 b を用意する。
    // [状態確認] - b.open() の戻り値が true であること。
    ASSERT_TRUE(b.open("127.0.0.129", port));

    // Pre-Assert

    // Act
    // [手順] - 通番 1、4、7、8 と、10 から 39 を失わせ、残りの通番 0 から 41 のデータを、番号を内容として順に送信する。
    for (uint32_t seq : {0U, 2U, 3U, 5U, 6U, 9U, 40U, 41U})
    {
        const std::string text = std::to_string(seq);
        std::vector<uint8_t> pkt =
            buildPlainPacket(2U, 1000, 10U, seq, 0U, POTR_FLAG_DATA, 1U + static_cast<uint64_t>(seq), text);
        b.sendTo("127.0.0.1", port, pkt.data(), pkt.size());
    }

    // Assert
    // [確認_正常系] - 最後の "41" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("41", 10000));
    potr_peer_id connected_first = POTR_PEER_NA;
    potr_peer_id connected_last = POTR_PEER_NA;
    // [確認_正常系] - POTR_EVENT_CONNECTED を探した logs[0].findFirstPeer() の戻り値が true であること。
    EXPECT_TRUE(logs[0].findFirstPeer(POTR_EVENT_CONNECTED, connected_first));
    // [確認_正常系] - POTR_EVENT_CONNECTED を探した logs[0].findLastPeer() の戻り値が true であること。
    EXPECT_TRUE(logs[0].findLastPeer(POTR_EVENT_CONNECTED, connected_last));
    // [確認_正常系] - 通知の列が、4 か所の欠落の位置で 1 回ずつ切断と接続を通知し、届いたデータをすべて渡した形であること。
    EXPECT_EQ("C 0 D C 2 3 D C 5 6 D C 9 D C 40 41", logs[0].sequence());
    EXPECT_EQ(connected_first, connected_last); // [確認_正常系] - 範囲の端局の peer_id が、最後まで変わらないこと。

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Settings, unicastRawGroupGapWaitTest,
                         Values(GapWaitParam{"omitted", -1}, GapWaitParam{"zero", 0}, GapWaitParam{"explicit", 100}),
                         [](const TestParamInfo<GapWaitParam> &param_info)
                         { return std::string(param_info.param.name); });

// AC-10: 2 経路の片方だけで失ったデータを、もう片方の経路の複製で補い、切断を通知しないことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac10_lossOnOnePathIsFilledByOtherPath)
{
    // Arrange
    auto ips = getStationIps(); // [状態] - 局に割り当てる、127.0.0.0/8 の 4 個のアドレスを用意する。
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(1000, 20000, 2000);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = ips[0].c_str();
    members[0].addr[1] = ips[1].c_str();
    members[1].member_id = 2U;
    members[1].addr[0] = ips[2].c_str();
    members[1].addr[1] = ips[3].c_str();
    // [状態] - 2 経路の固定局 2 件で、欠番を待つ時間が 2 秒のサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender paths[2];
    // [状態] - member_id 2 の、経路 0 と経路 1 の送信側を用意する。
    // [状態確認] - 経路 0 の送信側の open() の戻り値が true であること。
    ASSERT_TRUE(paths[0].open(ips[2].c_str(), port));
    // [状態確認] - 経路 1 の送信側の open() の戻り値が true であること。
    ASSERT_TRUE(paths[1].open(ips[3].c_str(), port));
    uint64_t counter = 0U;
    // [状態] - 経路と通番を指定してデータを送るラムダ sendData() を用意する。送出番号は経路ごとの複製でも変える。
    auto sendData = [&](size_t path, uint32_t seq)
    {
        counter++;
        std::vector<uint8_t> pkt =
            buildPlainPacket(2U, 1000, 10U, seq, 0U, POTR_FLAG_DATA, counter, std::to_string(seq));
        paths[path].sendTo(ips[path].c_str(), port, pkt.data(), pkt.size());
    };

    // Pre-Assert

    // Act
    // [手順] - 経路 0 では通番 2 を、経路 1 では通番 4 を失わせて、経路 0、経路 1 の順に通番 0 から 5 を送信する。
    for (size_t path = 0U; path < 2U; path++)
    {
        for (uint32_t seq = 0U; seq < 6U; seq++)
        {
            if (seq != ((path == 0U) ? 2U : 4U))
            {
                sendData(path, seq);
            }
        }
    }

    // Assert
    // [確認_正常系] - 最後の "5" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("5"));
    // [確認_正常系] - 通知の列が、切断を含まず、データを失わず、順序どおりであること。
    EXPECT_EQ("C 0 1 2 3 4 5", logs[0].sequence());

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

namespace
{

/** 欠番を待つ間に、受信の状態を作り直す契機の組です。 */
struct HeldDataParam
{
    const char *name;
    int is_range;         /**< 相手が範囲の端局なら 1。 */
    int uses_new_session; /**< より新しいセッションで作り直すなら 1、監視の期限切れなら 0。 */
    const char *expected; /**< 期待する通知の列。 */
};

void PrintTo(const HeldDataParam &, std::ostream *);
void PrintTo(const HeldDataParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", expected: \"" << p.expected << "\"";
}

} // namespace

class unicastRawGroupHeldDataTest : public unicastRawGroupTest, public WithParamInterface<HeldDataParam>
{
};

// AC-10: 欠番を待つ間に、監視の期限切れか新しいセッションの受信で受信の状態を作り直しても、受け取ったデータを失わないことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_P(unicastRawGroupHeldDataTest, heldDataIsDeliveredBeforeStateIsRebuilt)
{
    // Arrange
    const HeldDataParam &param = GetParam();
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(200, 1000, 20000);
    const char *peer_ip = (param.is_range != 0) ? "127.0.0.129" : "127.0.0.2";
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = (param.is_range != 0) ? "127.0.0.128/25" : "127.0.0.2";
    // [状態] - 監視の期限が 1 秒、欠番を待つ時間が 20 秒の、param の相手を持つサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender b;
    // [状態] - member_id 2 の送信側 b を用意する。
    // [状態確認] - b.open() の戻り値が true であること。
    ASSERT_TRUE(b.open(peer_ip, port));

    // Pre-Assert

    // Act
    for (uint32_t seq : {0U, 2U, 4U})
    {
        std::vector<uint8_t> pkt = buildPlainPacket(2U, 1000, 10U, seq, 0U, POTR_FLAG_DATA,
                                                    1U + static_cast<uint64_t>(seq), "m" + std::to_string(seq));
        b.sendTo("127.0.0.1", port, pkt.data(), pkt.size());
    } // [手順] - 通番 1 と 3 を失わせて、"m0"、"m2"、"m4" を送信する。
    if (param.uses_new_session != 0)
    {
        std::vector<uint8_t> pkt = buildPlainPacket(2U, 2000, 11U, 0U, 0U, POTR_FLAG_DATA, 1U, "n0");
        b.sendTo("127.0.0.1", port, pkt.data(), pkt.size()); // [手順] - より新しいセッションの "n0" を送信する。
        // [確認_正常系] - "n0" を待つ logs[0].waitForData() の戻り値が true であること。
        ASSERT_TRUE(logs[0].waitForData("n0"));
    }
    else
    {
        // [手順] - 監視の期限切れの切断まで (欠落の 2 件に続く 3 件目の切断を) 待つ。
        // [確認_正常系] - POTR_EVENT_DISCONNECTED を 3 件待つ logs[0].waitForEvent() の戻り値が true であること。
        ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 3U, 10000));
    }

    // Assert
    // [確認_正常系] - 通知の列が param.expected と一致すること。
    EXPECT_EQ(param.expected, logs[0].sequence());
    potr_peer_id first = POTR_PEER_NA;
    // [確認_正常系] - POTR_EVENT_CONNECTED を探した logs[0].findFirstPeer() の戻り値が true であること。
    EXPECT_TRUE(logs[0].findFirstPeer(POTR_EVENT_CONNECTED, first));
    // [確認_正常系] - すべての通知が、同じ peer_id であること。
    EXPECT_EQ(param.expected, logs[0].sequence(first, true));

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Triggers, unicastRawGroupHeldDataTest,
                         Values(HeldDataParam{"fixed_expired", 0, 0, "C m0 D C m2 D C m4 D"},
                                HeldDataParam{"range_expired", 1, 0, "C m0 D C m2 D C m4 D"},
                                HeldDataParam{"fixed_new_session", 0, 1, "C m0 D C m2 D C m4 D C n0"},
                                HeldDataParam{"range_new_session", 1, 1, "C m0 D C m2 D C m4 D C n0"}),
                         [](const TestParamInfo<HeldDataParam> &param_info)
                         { return std::string(param_info.param.name); });

// AC-10、AC-17: 飛ばした欠番や待たせているデータの再送と、飛ばした後に遅れて届いた本物を、どれも通知しないことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac10_ac17_replayedAndLatePacketsAreDroppedAroundGap)
{
    // Arrange
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(1000, 20000, 200);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.2";
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    s.auth = POTR_AUTH_PSK;
    s.encrypt_enabled = 1;
    std::memset(s.encrypt_key, 0x5A, sizeof(s.encrypt_key));
    // [状態] - 固定局 2 件で、欠番を待つ時間が 200 ミリ秒の、事前共有鍵方式のサービス定義を用意する。
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender b;
    // [状態] - member_id 2 の送信側 b を用意する。
    // [状態確認] - b.open() の戻り値が true であること。
    ASSERT_TRUE(b.open("127.0.0.2", port));
    std::vector<std::vector<uint8_t>> packets;
    for (uint32_t seq = 0U; seq < 4U; seq++)
    {
        std::vector<uint8_t> elem = buildPlainDataPayload("m" + std::to_string(seq));
        packets.push_back(buildPskPacket(s.encrypt_key, kServiceId, 4000, 0, 41U, seq, 0U, POTR_FLAG_DATA, 2U, 1U, 0U,
                                         1U + static_cast<uint64_t>(seq), elem.data(), elem.size()));
    } // [状態] - 通番 0 から 3 の、封緘済みのデータ "m0" から "m3" を用意する。
    auto send = [&](size_t index) { b.sendTo("127.0.0.1", port, packets[index].data(), packets[index].size()); };

    // Pre-Assert

    // Act
    send(0U);
    send(2U); // [手順] - "m1" を失わせて、"m0" と "m2" を送信する。
    send(2U); // [手順] - 待たせている "m2" のパケットを、そのまま再送する。
    // [手順] - 待たせていた "m2" が通知されるまで待機する。
    // [確認_正常系] - "m2" を待つ logs[0].waitForData() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForData("m2"));
    send(1U); // [手順] - 飛ばした後に、届かなかった "m1" の本物を送信する。
    send(1U); // [手順] - 同じ "m1" を、そのまま再送する。
    send(3U); // [手順] - 続きの "m3" を送信する。

    // Assert
    // [確認_正常系] - "m3" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("m3"));
    // [確認_正常系] - 通知の列が、欠落の位置の切断と接続を 1 回だけ含み、再送と遅れたデータを含まないこと。
    EXPECT_EQ("C m0 D C m2 m3", logs[0].sequence());

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-11: 欠番を飛ばした後に受信がない範囲の端局を監視の期限で解放し、別の端局が枠を使えることの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac11_silentRangePeerAfterGapIsReleased)
{
    // Arrange
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(200, 1000, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.128/25";
    // [状態] - 範囲の端局の枠が 1 つ (max_peers が 1) で、監視の期限が 1 秒のサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U, 1U);
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender r1;
    RawUdpSender r2;
    // [状態] - 127.0.0.129 を送信元とする UDP 送信側 r1 を用意する。
    // [状態確認] - r1.open() の戻り値が true であること。
    ASSERT_TRUE(r1.open("127.0.0.129", port));
    // [状態] - 127.0.0.130 を送信元とする UDP 送信側 r2 を用意する。
    // [状態確認] - r2.open() の戻り値が true であること。
    ASSERT_TRUE(r2.open("127.0.0.130", port));

    // Pre-Assert

    // Act
    std::vector<uint8_t> m0 = buildPlainPacket(2U, 1000, 10U, 0U, 0U, POTR_FLAG_DATA, 1U, "m0");
    std::vector<uint8_t> m2 = buildPlainPacket(2U, 1000, 10U, 2U, 0U, POTR_FLAG_DATA, 2U, "m2");
    r1.sendTo("127.0.0.1", port, m0.data(), m0.size()); // [手順] - r1 から通番 0 のデータを送信する。
    // [手順] - r1 から、通番 1 を飛ばした通番 2 のデータを送信し、その後は送信しない。
    r1.sendTo("127.0.0.1", port, m2.data(), m2.size());
    // [手順] - r1 の切断が通知されるまで待機する。
    // [確認_正常系] - POTR_EVENT_DISCONNECTED を 1 件待つ logs[0].waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000));
    // [手順] - r1 のアドレスの検索が POTR_ERR_NOT_FOUND になるまで (最長 10 秒) 繰り返す。
    potr_peer_id found = POTR_PEER_NA;
    int find_ret = POTR_OK;
    for (int i = 0; i < 200 && find_ret == POTR_OK; i++)
    {
        find_ret = potr_peer_find_by_address(ha, "127.0.0.129", &found);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    std::vector<uint8_t> other = buildPlainPacket(2U, 1000, 11U, 0U, 0U, POTR_FLAG_DATA, 1U, "from r2");
    r2.sendTo("127.0.0.1", port, other.data(), other.size()); // [手順] - r2 からデータを送信する。

    // Assert
    EXPECT_EQ(POTR_ERR_NOT_FOUND, find_ret); // [確認_正常系] - find_ret が POTR_ERR_NOT_FOUND であること。
    // [確認_正常系] - "from r2" を待つ logs[0].waitForData() の戻り値が true であること。(空いた枠を別の端局が使えることの確認)
    EXPECT_TRUE(logs[0].waitForData("from r2"));
    // [確認_正常系] - 通知の列が、欠落の位置の切断と接続、待たせていた "m2"、期限切れの切断、r2 の接続の順であること。
    EXPECT_EQ("C m0 D C m2 D C from r2", logs[0].sequence());

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-11: 最後のデータより先に FIN が届いても、残りのデータを通知してから切断を通知することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac11_finWaitsForReorderedLastData)
{
    // Arrange
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(1000, 10000, 200);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.2";
    // [状態] - 固定局 2 件のサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender b;
    // [状態] - member_id 2 の送信側 b を用意する。
    // [状態確認] - b.open() の戻り値が true であること。
    ASSERT_TRUE(b.open("127.0.0.2", port));

    // Pre-Assert

    // Act
    std::vector<uint8_t> first = buildPlainPacket(2U, 1000, 10U, 0U, 0U, POTR_FLAG_DATA, 1U, "first");
    std::vector<uint8_t> fin =
        buildPlainPacket(2U, 1000, 10U, 0U, 2U, POTR_FLAG_FIN | POTR_FLAG_FIN_TARGET_VALID, 3U, "");
    std::vector<uint8_t> last = buildPlainPacket(2U, 1000, 10U, 1U, 0U, POTR_FLAG_DATA, 2U, "last");
    b.sendTo("127.0.0.1", port, first.data(), first.size()); // [手順] - 通番 0 のデータ "first" を送信する。
    // [手順] - 目標通番 2 の FIN を、最後のデータより先に送信する。
    b.sendTo("127.0.0.1", port, fin.data(), fin.size());
    b.sendTo("127.0.0.1", port, last.data(), last.size());   // [手順] - 通番 1 の最後のデータ "last" を送信する。

    // Assert
    // [確認_正常系] - POTR_EVENT_DISCONNECTED を 1 件待つ logs[0].waitForEvent() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 5000));
    // [確認_正常系] - 切断の通知の時点で通知済みのデータが "first"、"last" の 2 件であること。
    EXPECT_EQ(std::vector<std::string>({"first", "last"}), logs[0].dataPayloads());

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-10: 最後のデータが届かないまま FIN が届いたら、監視の期限を待たず、末尾の欠落を通知してから切断することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac10_finAfterLostLastDataNotifiesLossThenDisconnect)
{
    // Arrange
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(1000, 60000, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.128/25";
    // [状態] - 監視の期限が 60 秒、欠番を待つ時間が 50 ミリ秒の、範囲の端局を持つサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender r;
    // [状態] - member_id 2 の端局 r を用意する。
    // [状態確認] - r.open() の戻り値が true であること。
    ASSERT_TRUE(r.open("127.0.0.129", port));

    // Pre-Assert

    // Act
    for (uint32_t seq : {0U, 2U})
    {
        std::vector<uint8_t> pkt = buildPlainPacket(2U, 1000, 10U, seq, 0U, POTR_FLAG_DATA,
                                                    1U + static_cast<uint64_t>(seq), "m" + std::to_string(seq));
        r.sendTo("127.0.0.1", port, pkt.data(), pkt.size());
    } // [手順] - 通番 1 を失わせて、"m0" と "m2" を送信する。
    std::vector<uint8_t> fin =
        buildPlainPacket(2U, 1000, 10U, 0U, 4U, POTR_FLAG_FIN | POTR_FLAG_FIN_TARGET_VALID, 5U, "");
    // [手順] - 最後の通番 3 も失わせて、目標通番 4 の FIN を送信する。
    r.sendTo("127.0.0.1", port, fin.data(), fin.size());

    // Assert
    // [確認_正常系] - POTR_EVENT_DISCONNECTED を 3 件待つ logs[0].waitForEvent() の戻り値が true であること。(監視の期限より前に終えることの確認)
    EXPECT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 3U, 10000));
    // [確認_正常系] - 通知の列が、2 か所の欠落の切断と接続の後に、相手の終了の切断を通知した形であること。
    EXPECT_EQ("C m0 D C m2 D C D", logs[0].sequence());

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-17: 期限切れの後に再送された古いパケットを破棄し、その通番を受信の再開の基点にしないことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac17_replayAfterTimeoutDoesNotMoveReceiveBase)
{
    // Arrange
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(200, 1000, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.2";
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    s.auth = POTR_AUTH_PSK;
    s.encrypt_enabled = 1;
    std::memset(s.encrypt_key, 0x5A, sizeof(s.encrypt_key));
    // [状態] - 固定局 2 件で、監視の期限が 1 秒の、事前共有鍵方式のサービス定義を用意する。
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender b;
    // [状態] - member_id 2 の送信側 b を用意する。
    // [状態確認] - b.open() の戻り値が true であること。
    ASSERT_TRUE(b.open("127.0.0.2", port));
    // [状態] - 通番と送出番号を指定した、封緘済みの DATA を作るラムダ makeData() を用意する。
    auto makeData = [&](uint32_t seq, uint64_t ctr, const std::string &msg) {
        std::vector<uint8_t> elem = buildPlainDataPayload(msg);
        return buildPskPacket(s.encrypt_key, kServiceId, 4000, 0, 41U, seq, 0U, POTR_FLAG_DATA, 2U, 1U, 0U, ctr,
                              elem.data(), elem.size());
    };
    std::vector<uint8_t> captured = makeData(0U, 1U, "before");
    b.sendTo("127.0.0.1", port, captured.data(), captured.size()); // [状態] - 通番 0 のデータを送信し、接続済みにする。
    // [状態確認] - "before" を待つ logs[0].waitForData() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForData("before"));
    // [状態確認] - 監視の期限切れによる POTR_EVENT_DISCONNECTED を待つ logs[0].waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000));

    // Pre-Assert

    // Act
    // [手順] - 採取済みの通番 0 のパケットを、そのまま再送する。
    b.sendTo("127.0.0.1", port, captured.data(), captured.size());
    std::vector<uint8_t> resumed = makeData(5U, 6U, "after");
    b.sendTo("127.0.0.1", port, resumed.data(), resumed.size()); // [手順] - 続きの通番 5 のデータ "after" を送信する。

    // Assert
    // [確認_正常系] - "after" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("after"));
    // [確認_正常系] - 通知されたデータの列が "before"、"after" の 2 件であること。(再送を通知しないことの確認)
    EXPECT_EQ(std::vector<std::string>({"before", "after"}), logs[0].dataPayloads());

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

namespace
{

/** 3 個に分割したメッセージのうち、失わせる断片です。 */
struct LostFragmentParam
{
    const char *name;
    uint32_t lost_index; /**< 失わせる断片の番号 (0 から 2)。 */
    int _pad;
};

void PrintTo(const LostFragmentParam &, std::ostream *);
void PrintTo(const LostFragmentParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", lost_index: " << p.lost_index;
}

} // namespace

class unicastRawGroupLostFragmentTest : public unicastRawGroupTest, public WithParamInterface<LostFragmentParam>
{
};

// AC-31: 分割したメッセージの 1 個の断片を失っても、断片だけを通知せず、後続のメッセージをすべて通知することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_P(unicastRawGroupLostFragmentTest, notifiesOnlyCompleteMessages)
{
    // Arrange
    const LostFragmentParam &param = GetParam();
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(1000, 10000, 40);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.2";
    // [状態] - 固定局 2 件のサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender b;
    // [状態] - member_id 2 の送信側 b を用意する。
    // [状態確認] - b.open() の戻り値が true であること。
    ASSERT_TRUE(b.open("127.0.0.2", port));
    const uint16_t message_flags[4] = {POTR_FLAG_MORE_FRAG, POTR_FLAG_MORE_FRAG | POTR_FLAG_CONTINUATION,
                                       POTR_FLAG_CONTINUATION, 0U};
    // [状態] - 通番とエレメント フラグを指定して DATA を送るラムダ sendData() を用意する。
    auto sendData = [&](uint32_t seq, const std::string &msg, uint16_t elem_flags)
    {
        std::vector<uint8_t> pkt =
            buildPlainPacket(2U, 1000, 10U, seq, 0U, POTR_FLAG_DATA, 1U + static_cast<uint64_t>(seq), msg, elem_flags);
        b.sendTo("127.0.0.1", port, pkt.data(), pkt.size());
    };

    // Pre-Assert

    // Act
    const std::string messages[4] = {"frag0", "frag1", "frag2", "next"};
    sendData(0U, "first", 0U); // [手順] - 分割しないメッセージ "first" (通番 0) を送信する。
    for (uint32_t i = 0U; i < 4U; i++)
    {
        if (i == param.lost_index)
        {
            continue;
        }

        // [手順] - 3 個の断片 (通番 1 から 3) のうち param.lost_index の断片を除いたものと、分割しないメッセージ "next" (通番 4) を送信する。
        sendData(1U + i, messages[i], message_flags[i]);
        if (i == param.lost_index + 1U)
        {
            // [手順] - 失わせた断片の次を送信した後、欠番による切断が通知されるまで待機する。
            // [確認_正常系] - POTR_EVENT_DISCONNECTED を 1 件待つ logs[0].waitForEvent() の戻り値が true であること。
            ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 5000));
        }
    }
    sendData(5U, "whole", 0U); // [手順] - 分割しないメッセージ "whole" (通番 5) を送信する。
    // [手順] - 2 個に分割したメッセージ "ABCD" (通番 6 と 7) を送信する。
    sendData(6U, "AB", POTR_FLAG_MORE_FRAG);
    sendData(7U, "CD", POTR_FLAG_CONTINUATION);

    // Assert
    // [確認_正常系] - "ABCD" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("ABCD"));
    // [確認_正常系] - 通知の列が、欠落の位置の切断と接続の後に、後続のメッセージをすべて渡した形であること。(断片だけの通知がないことの確認)
    EXPECT_EQ("C first D C next whole ABCD", logs[0].sequence());

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Fragments, unicastRawGroupLostFragmentTest,
                         Values(LostFragmentParam{"first", 0U, 0}, LostFragmentParam{"middle", 1U, 0},
                                LostFragmentParam{"last", 2U, 0}),
                         [](const TestParamInfo<LostFragmentParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 切断した相手が、同じセッションのまま戻る条件です。 */
struct ReturnAfterReleaseParam
{
    const char *name;
    int uses_encryption; /**< 事前共有鍵方式で暗号化するなら 1。 */
    int is_range;        /**< 相手が範囲の端局なら 1。 */
    int uses_fin;        /**< FIN で切断するなら 1、監視の期限切れで切断するなら 0。 */
    int _pad;
};

void PrintTo(const ReturnAfterReleaseParam &, std::ostream *);
void PrintTo(const ReturnAfterReleaseParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", uses_encryption: " << p.uses_encryption << ", is_range: " << p.is_range
        << ", uses_fin: " << p.uses_fin;
}

} // namespace

class unicastRawGroupReturnAfterReleaseTest : public unicastRawGroupTest,
                                              public WithParamInterface<ReturnAfterReleaseParam>
{
};

// AC-11: 切断した相手を、受け取った最大の番号より大きいパケットだけで、FIN では監視の期限の後に、同じセッションのまま受け入れることの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_P(unicastRawGroupReturnAfterReleaseTest, returnsOnlyWithLargerCounter)
{
    // Arrange
    const ReturnAfterReleaseParam &param = GetParam();
    const int64_t timeout_ms = 1000;
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(300, timeout_ms, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.129";
    if (param.is_range != 0)
    {
        members[1].addr[0] = "127.0.0.128/25";
    }
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    if (param.uses_encryption != 0)
    {
        s.auth = POTR_AUTH_PSK;
        s.encrypt_enabled = 1;
        std::memset(s.encrypt_key, 0x5A, sizeof(s.encrypt_key));
    }
    // [状態] - param の暗号化の有無で、固定局 1 と、固定局または範囲の端局の 2 を持ち、監視の期限が 1 秒のサービス定義を用意する。
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender r;
    // [状態] - member_id 2 の送信側 r を用意する。
    // [状態確認] - r.open() の戻り値が true であること。
    ASSERT_TRUE(r.open("127.0.0.129", port));
    // [状態] - セッション 41 の、番号とフラグを指定したパケットを作るラムダ makePacket() を用意する。
    auto makePacket = [&](uint16_t flags, uint64_t counter, const std::string &msg)
    {
        std::vector<uint8_t> elem;
        if (param.uses_encryption == 0)
        {
            return buildPlainPacket(2U, 4000, 41U, 0U, 0U, flags, counter, msg);
        }
        if (!msg.empty())
        {
            elem = buildPlainDataPayload(msg);
        }
        return buildPskPacket(s.encrypt_key, kServiceId, 4000, 0, 41U, 0U, 0U, flags, 2U, 1U, 0U, counter, elem.data(),
                              elem.size());
    };
    // [状態] - 採取済みの番号 5 のデータ "captured" と、未達の番号 4 のデータ "unreceived" を用意する。
    std::vector<uint8_t> captured = makePacket(POTR_FLAG_DATA, 5U, "captured");
    std::vector<uint8_t> unreceived = makePacket(POTR_FLAG_DATA, 4U, "unreceived");
    std::vector<uint8_t> fin = makePacket(POTR_FLAG_FIN, 6U, "");
    std::vector<uint8_t> early = makePacket(POTR_FLAG_DATA, 7U, "early");
    std::vector<uint8_t> resumed = makePacket(POTR_FLAG_DATA, 8U, "resumed");
    std::vector<std::string> expected = {"captured", "resumed"};
    potr_peer_id peer_before = POTR_PEER_NA;
    potr_peer_id peer_after = POTR_PEER_NA;

    // Pre-Assert

    // Act
    r.sendTo("127.0.0.1", port, captured.data(), captured.size()); // [手順] - "captured" を送信し、接続させる。
    // [手順] - 接続と、切断が通知されるまで待機する。param.uses_fin が 1 なら、その前に FIN を送信する。
    // [状態確認] - "captured" を待つ logs[0].waitForData() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForData("captured"));
    // [状態確認] - POTR_EVENT_CONNECTED を探した logs[0].findLastPeer() の戻り値が true であること。
    ASSERT_TRUE(logs[0].findLastPeer(POTR_EVENT_CONNECTED, peer_before));
    if (param.uses_fin != 0)
    {
        r.sendTo("127.0.0.1", port, fin.data(), fin.size());
    }
    // [確認_正常系] - POTR_EVENT_DISCONNECTED を 1 件待つ logs[0].waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000));
    auto released_at = std::chrono::steady_clock::now();
    if (param.uses_fin != 0)
    {
        // [手順] - param.uses_fin が 1 なら、監視の期限の間に、番号がより大きい "early" を送信する。
        r.sendTo("127.0.0.1", port, early.data(), early.size());
    }
    if (param.uses_encryption != 0)
    {
        for (int i = 0; i < 3; i++)
        {
            // [手順] - 監視の期限の間、期限の後、期限の 3 倍が過ぎた後に、最大の番号以下の 2 個を再送する。
            r.sendTo("127.0.0.1", port, captured.data(), captured.size());
            r.sendTo("127.0.0.1", port, unreceived.data(), unreceived.size());
            std::this_thread::sleep_until(released_at + std::chrono::milliseconds(timeout_ms * (1 + 2 * i) + 200));
        }
        r.sendTo("127.0.0.1", port, captured.data(), captured.size());
        r.sendTo("127.0.0.1", port, unreceived.data(), unreceived.size());
    }
    else
    {
        std::this_thread::sleep_until(released_at + std::chrono::milliseconds(timeout_ms + 200));
        // 暗号化を無効にした構成では番号を認証できないため、期限の後は番号によらず受け入れる。
        resumed = makePacket(POTR_FLAG_DATA, 3U, "resumed");
    }
    // [手順] - 期限の後に "resumed" を送信する。番号は、暗号化する場合は最大の番号より大きい 8、しない場合は小さい 3 とする。
    r.sendTo("127.0.0.1", port, resumed.data(), resumed.size());

    // Assert
    // [確認_正常系] - "resumed" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("resumed"));
    // [確認_正常系] - 通知されたデータの列が expected と一致すること。(期限の間のパケットと、最大の番号以下の再送を受け入れないことの確認)
    EXPECT_EQ(expected, logs[0].dataPayloads());
    // [確認_正常系] - POTR_EVENT_CONNECTED を探した logs[0].findLastPeer() の戻り値が true であること。
    ASSERT_TRUE(logs[0].findLastPeer(POTR_EVENT_CONNECTED, peer_after));
    // [確認_正常系] - peer_id が、範囲の端局では変わり、固定の相手では変わらないこと。
    EXPECT_EQ(param.is_range != 0, peer_before != peer_after);

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

INSTANTIATE_TEST_SUITE_P(AuthAndSides, unicastRawGroupReturnAfterReleaseTest,
                         Values(ReturnAfterReleaseParam{"psk_fixed_fin", 1, 0, 1, 0},
                                ReturnAfterReleaseParam{"psk_range_fin", 1, 1, 1, 0},
                                ReturnAfterReleaseParam{"psk_fixed_expired", 1, 0, 0, 0},
                                ReturnAfterReleaseParam{"psk_range_expired", 1, 1, 0, 0},
                                ReturnAfterReleaseParam{"plain_fixed_fin", 0, 0, 1, 0},
                                ReturnAfterReleaseParam{"plain_range_fin", 0, 1, 1, 0}),
                         [](const TestParamInfo<ReturnAfterReleaseParam> &param_info)
                         { return std::string(param_info.param.name); });

// AC-11: 固定の相手の開始時刻の小さい新しいセッションを、切断から監視の期限が過ぎた後だけ受け入れることの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupTest, ac11_olderSessionIsAcceptedOnlyAfterTimeout)
{
    // Arrange
    const int64_t timeout_ms = 1000;
    uint16_t port = allocPort();
    potr_global_config g = makeGlobal(300, timeout_ms, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.2";
    // [状態] - 固定局 2 件で、監視の期限が 1 秒のサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;
    // [状態] - member_id 1 のサービスを開き、ha に保持する。
    // [状態確認] - member_id 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender b;
    // [状態] - member_id 2 の送信側 b を用意する。
    // [状態確認] - b.open() の戻り値が true であること。
    ASSERT_TRUE(b.open("127.0.0.2", port));
    std::vector<uint8_t> newer = buildPlainPacket(2U, 4000, 41U, 0U, 0U, POTR_FLAG_DATA, 1U, "newer");
    std::vector<uint8_t> too_early = buildPlainPacket(2U, 3000, 40U, 0U, 0U, POTR_FLAG_DATA, 1U, "too_early");
    std::vector<uint8_t> older = buildPlainPacket(2U, 3000, 40U, 1U, 0U, POTR_FLAG_DATA, 2U, "older");
    potr_peer_id peer_before = POTR_PEER_NA;
    potr_peer_id peer_after = POTR_PEER_NA;

    // Pre-Assert

    // Act
    b.sendTo("127.0.0.1", port, newer.data(),
             newer.size()); // [手順] - 開始時刻 4000 秒のセッションのデータを送信する。
    // [手順] - 監視の期限切れによる切断が通知されるまで待機する。
    // [確認_正常系] - POTR_EVENT_DISCONNECTED を 1 件待つ logs[0].waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000));
    auto released_at = std::chrono::steady_clock::now();
    // [手順] - 切断の直後に、開始時刻 3000 秒のセッションのデータを送信する。
    b.sendTo("127.0.0.1", port, too_early.data(), too_early.size());
    // [手順] - 切断から監視の期限が過ぎるまで待機する。
    std::this_thread::sleep_until(released_at + std::chrono::milliseconds(timeout_ms + 200));
    b.sendTo("127.0.0.1", port, older.data(),
             older.size()); // [手順] - 開始時刻 3000 秒のセッションのデータを送信する。

    // Assert
    // [確認_正常系] - "older" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("older"));
    // [確認_正常系] - 通知されたデータの列が "newer"、"older" の 2 件であること。(期限の間は受け入れないことの確認)
    EXPECT_EQ(std::vector<std::string>({"newer", "older"}), logs[0].dataPayloads());
    // [確認_正常系] - POTR_EVENT_DISCONNECTED を探した logs[0].findFirstPeer() の戻り値が true であること。
    ASSERT_TRUE(logs[0].findFirstPeer(POTR_EVENT_DISCONNECTED, peer_before));
    // [確認_正常系] - POTR_EVENT_CONNECTED を探した logs[0].findLastPeer() の戻り値が true であること。
    ASSERT_TRUE(logs[0].findLastPeer(POTR_EVENT_CONNECTED, peer_after));
    EXPECT_EQ(peer_before, peer_after); // [確認_正常系] - peer_after が peer_before と一致すること。

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

namespace
{

/** 証明書方式で、片方の向きだけの経路が切れる条件です。 */
struct OneWayLossParam
{
    const char *name;
    size_t silent; /**< 送ったパケットが届かなくなる局 (0: ID 1、1: ID 2)。 */
    int restarts;  /**< 経路が切れている間に、その局を開き直すなら 1。 */
    int _pad;
};

void PrintTo(const OneWayLossParam &, std::ostream *);
void PrintTo(const OneWayLossParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", silent: " << p.silent << ", restarts: " << p.restarts;
}

} // namespace

class unicastRawGroupCertOneWayLossTest : public unicastRawGroupTest, public WithParamInterface<OneWayLossParam>
{
};

// AC-12、AC-18: 証明書方式で、相手からの受信が途絶えても、いまの鍵で送り続け、受信が戻った後に双方向で通信できることの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_P(unicastRawGroupCertOneWayLossTest, keepsSendingAndRecovers)
{
    // Arrange
    const OneWayLossParam &param = GetParam();
    const size_t listener = 1U - param.silent; /* 受信が途絶える局 */
    auto ips = getStationIps();                // [状態] - 局に割り当てる、127.0.0.0/8 の 4 個のアドレスを用意する。
    const char *peer_names[2] = {"urn:porter:peer", "porter.test"};
    std::string ca = certDataPath("ca.pem");
    std::string low_cert = certDataPath("server.pem");
    std::string low_key = certDataPath("server-key.pem");
    std::string high_cert = certDataPath("client.pem");
    std::string high_key = certDataPath("client-key.pem");
    potr_global_config g = makeGlobal(200, 1000, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = ips[0].c_str();
    members[1].member_id = 2U;
    members[1].addr[0] = ips[1].c_str();
    potr_service_def defs[2] = {};
    defs[0] = makeBaseGroupService(allocPort(), members, 2U);
    defs[0].auth = POTR_AUTH_CERT;
    defs[0].cert_file = low_cert.c_str();
    defs[0].key_file = low_key.c_str();
    defs[0].ca_file = ca.c_str();
    defs[0].peer_names = peer_names;
    defs[0].peer_name_count = 2U;
    defs[1] = defs[0];
    defs[1].cert_file = high_cert.c_str();
    defs[1].key_file = high_key.c_str();
    // [状態] - 固定局 1 と 2 を持ち、監視の期限が 1 秒の、証明書方式のサービス定義を用意する。
    cplat_ipv4_endpoint listener_endpoint = {};
    // [状態確認] - makeEndpoint() の戻り値が true であること。
    ASSERT_TRUE(makeEndpoint(ips[listener].c_str(), defs[0].port, &listener_endpoint));
    std::atomic<bool> is_cut{false};
    // [状態] - is_cut が true の間、受信が途絶える局へのパケットを、送信の成功を返したまま捨てるようにする。
    ON_CALL(mock_cplat, cplat_socket_watch_sendto(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *watch, const void *buf, size_t size, const cplat_ipv4_endpoint *to, size_t *sent,
                cplat_error *detail)
            {
                if (is_cut && to != nullptr && to->address == listener_endpoint.address)
                {
                    if (sent != nullptr)
                    {
                        *sent = size;
                    }
                    return CPLAT_OK;
                }
                return delegate_real_cplat_socket_watch_sendto(watch, buf, size, to, sent, detail);
            });
    potr_context *handles[2] = {};
    for (size_t i = 0U; i < 2U; i++)
    {
        // [状態] - ID 1 と 2 のサービスを開き、handles に保持する。
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&g, &defs[i], POTR_ROLE_MEMBER, static_cast<uint32_t>(i + 1U), nullptr, 0U,
                                             kCallbacks[i], &handles[i], nullptr));
    }
    for (size_t i = 0U; i < 2U; i++)
    {
        // [状態確認] - 双方で POTR_EVENT_CONNECTED を 1 件待つ waitForEvent() の戻り値が true であること。
        ASSERT_TRUE(logs[i].waitForEvent(POTR_EVENT_CONNECTED, 1U, 20000));
    }

    // Pre-Assert

    // Act
    is_cut = true; // [手順] - param.silent の局から届くパケットだけが失われるようにする。
    // [手順] - 受信が途絶えた局で、監視の期限切れによる切断が通知されるまで待機する。
    // [確認_正常系] - POTR_EVENT_DISCONNECTED を 1 件待つ waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[listener].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 20000));
    // [手順] - 受信が途絶えた局から、全員へ "during_cut" を指定して potr_service_send() を呼び出す。
    int during_ret =
        potr_service_send(handles[listener], POTR_PEER_ALL, "during_cut", 10U, POTR_SEND_BLOCKING, nullptr);
    bool during_received = logs[param.silent].waitForData("during_cut", 5000);
    if (param.restarts != 0)
    {
        // [手順] - param.restarts が 1 なら、param.silent の局を閉じて開き直す。
        // [状態確認] - param.silent の局の potr_service_close() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_close(handles[param.silent]));
        // [状態確認] - param.silent の局の potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK,
                  potr_service_open(&g, &defs[param.silent], POTR_ROLE_MEMBER, static_cast<uint32_t>(param.silent + 1U),
                                    nullptr, 0U, kCallbacks[param.silent], &handles[param.silent], nullptr));
    }
    is_cut = false; // [手順] - 経路を戻す。
    // [手順] - 受信が途絶えていた局で、2 件目の POTR_EVENT_CONNECTED が通知されるまで待機する。
    // [確認_正常系] - POTR_EVENT_CONNECTED を 2 件待つ waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[listener].waitForEvent(POTR_EVENT_CONNECTED, 2U, 20000));
    // 鍵の替わる途中のデータは失われることがあるため、届くまで送り直す。
    bool recovered[2] = {false, false};
    for (int i = 0; i < 100 && (!recovered[0] || !recovered[1]); i++)
    {
        for (size_t from = 0U; from < 2U; from++)
        {
            // [手順] - 双方から "recovered" を、相手に届くまで (最長 20 秒) 繰り返して送信する。
            (void)potr_service_send(handles[from], POTR_PEER_ALL, "recovered", 9U, POTR_SEND_BLOCKING, nullptr);
        }
        recovered[0] = recovered[0] || logs[0].waitForData("recovered", 100);
        recovered[1] = recovered[1] || logs[1].waitForData("recovered", 100);
    }

    // Assert
    EXPECT_EQ(POTR_OK,
              during_ret); // [確認_正常系] - 受信が途絶えた間の potr_service_send() の戻り値が POTR_OK であること。
    // [確認_正常系] - during_received が true であること。(受信が途絶えた間も、いまの鍵で送ったデータが届くことの確認)
    EXPECT_TRUE(during_received);
    EXPECT_TRUE(recovered[0]); // [確認_正常系] - recovered[0] が true であること。
    EXPECT_TRUE(recovered[1]); // [確認_正常系] - recovered[1] が true であること。

    for (potr_context *handle : handles)
    {
        // [確認_正常系 回数=2] - handle を指定した potr_service_close() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_service_close(handle));
    }
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Sides, unicastRawGroupCertOneWayLossTest,
                         Values(OneWayLossParam{"from_responder", 1U, 0, 0},
                                OneWayLossParam{"from_initiator", 0U, 0, 0},
                                OneWayLossParam{"responder_restarts", 1U, 1, 0}),
                         [](const TestParamInfo<OneWayLossParam> &param_info)
                         { return std::string(param_info.param.name); });
