/**
 *******************************************************************************
 *  @file           unicast_raw_group_test_support.h
 *  @brief          unicastRawGroupTest/ の各テスト ファイルが共有する、局の設定、通知の記録、パケットの組み立て、fixture です。
 *  @author         Tetsuo Honda
 *  @date           2026/12/24
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef UNICAST_RAW_GROUP_TEST_SUPPORT_H
#define UNICAST_RAW_GROUP_TEST_SUPPORT_H

#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>

#include <cplat/clock/clock.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/crypto/crypto.h>
#include <cplat/crt/string.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <porter/porter_spec.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <mutex>
#include <ostream>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(PLATFORM_LINUX)
    #include <dirent.h>
    #include <unistd.h>
#endif /* PLATFORM_LINUX */

using namespace testing;

namespace unicast_raw_group_test_support
{

constexpr int64_t kServiceId = 4101;

/** 局が共用するポートを払い出します。失敗した場合は 0 を返し、サービスを開く処理が設定の誤りとして失敗します。 */
inline uint16_t allocPort()
{
    return allocateTestPort();
}

inline std::string cidr24(const std::string &ip)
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
inline std::vector<std::string> getStationIps()
{
    return {"127.0.11.1", "127.0.12.1", "127.0.13.1", "127.0.14.1"};
}

/** cplat_net_local_ipv4_addresses() の代わりに、127.0.0.1 と getStationIps() のアドレスを返します。 */
inline int fakeLocalIpv4Addresses(uint32_t *addresses_out, size_t capacity, size_t *count_out)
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

inline std::string certDataPath(const char *name)
{
    std::string root = findWorkspaceRoot();
    return root + "/app/porter/test/src/libporter/potrAuthTest/data/" + name;
}

inline potr_time_setting makeMs(int64_t ms)
{
    potr_time_setting s{};
    s.control = POTR_TIME_CONTROL_VALUE;
    s.value.tv_sec = ms / 1000;
    s.value.tv_nsec = (int32_t)((ms % 1000) * 1000000);
    return s;
}

inline potr_time_setting makeInherit()
{
    potr_time_setting s{};
    s.control = POTR_TIME_CONTROL_INHERIT;
    return s;
}

inline potr_time_setting makeDisabled()
{
    potr_time_setting s{};
    s.control = POTR_TIME_CONTROL_DISABLED;
    return s;
}

inline potr_time_setting makeOsDefault()
{
    potr_time_setting s{};
    s.control = POTR_TIME_CONTROL_OS_DEFAULT;
    return s;
}

inline potr_global_config makeGlobal(int64_t health_interval_ms = 120, int64_t health_timeout_ms = 10000,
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
    g.tcp_close_timeout = makeMs(10000);
    g.flow_control_request_interval = makeMs(200);
    g.flow_control_request_lifetime = makeMs(1000);
    g.flow_control_grace = makeMs(200);
    g.group_key_renew_interval = makeMs(3600000);
    return g;
}

inline potr_service_def makeBaseGroupService(uint16_t port, const potr_member_def *members, size_t member_count,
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
    s.group_key_renew_interval = makeInherit();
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

    bool waitForEvent(potr_event ev, size_t min_count, int timeout_ms = 10000, potr_peer_id pid = POTR_PEER_NA,
                      bool filter_peer = false)
    {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        std::unique_lock<std::mutex> lk(mu);
        return cv.wait_until(lk, deadline,
                             [&]
                             {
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

    bool waitForData(const std::string &expected, int timeout_ms = 10000)
    {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        std::unique_lock<std::mutex> lk(mu);
        return cv.wait_until(lk, deadline,
                             [&]
                             {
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
inline EventLog *g_logs[kMaxLogs] = {};

inline void cbSlot0(int64_t sid, potr_peer_id pid, potr_event ev, const void *d, size_t s)
{
    if (g_logs[0] != nullptr)
    {
        g_logs[0]->push(sid, pid, ev, d, s);
    }
}
inline void cbSlot1(int64_t sid, potr_peer_id pid, potr_event ev, const void *d, size_t s)
{
    if (g_logs[1] != nullptr)
    {
        g_logs[1]->push(sid, pid, ev, d, s);
    }
}
inline void cbSlot2(int64_t sid, potr_peer_id pid, potr_event ev, const void *d, size_t s)
{
    if (g_logs[2] != nullptr)
    {
        g_logs[2]->push(sid, pid, ev, d, s);
    }
}
inline void cbSlot3(int64_t sid, potr_peer_id pid, potr_event ev, const void *d, size_t s)
{
    if (g_logs[3] != nullptr)
    {
        g_logs[3]->push(sid, pid, ev, d, s);
    }
}

inline potr_recv_fn kCallbacks[4] = {cbSlot0, cbSlot1, cbSlot2, cbSlot3};

inline void writeBe16(uint8_t *p, uint16_t v)
{
    uint16_t n = cplat_hton16(v);
    std::memcpy(p, &n, sizeof(n));
}

inline void writeBe32(uint8_t *p, uint32_t v)
{
    uint32_t n = cplat_hton32(v);
    std::memcpy(p, &n, sizeof(n));
}

inline void writeBe64(uint8_t *p, uint64_t v)
{
    uint64_t n = cplat_hton64(v);
    std::memcpy(p, &n, sizeof(n));
}

inline void writeHeader(uint8_t hdr[POTR_PACKET_HEADER_WIRE_SIZE], int64_t service_id, int64_t tv_sec, int64_t tv_nsec,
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

inline std::vector<uint8_t> buildPlainDataPayload(const std::string &msg, uint16_t elem_flags = 0U)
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
inline std::vector<uint8_t> buildPlainPacket(uint32_t member_id, int64_t tv_sec, uint32_t session_id, uint32_t seq_num,
                                             uint32_t ack_num, uint16_t flags, uint64_t tx_counter,
                                             const std::string &msg, uint16_t elem_flags = 0U)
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

/**
 *  事前共有鍵から、完全な送出番号 (上位 64 ビットの tx_hi と下位 64 ビットの tx_lo) の世代の鍵を導出します。\n
 *  最終仕様の info の表だけに基づき、製品の導出の関数を使わずに求めます。
 */
inline void derivePskKey(const uint8_t psk[POTR_CRYPTO_KEY_SIZE], int64_t service_id, int64_t tv_sec, int64_t tv_nsec,
                         uint32_t session_id, uint32_t member_id, uint32_t dest_member_id, uint64_t tx_hi,
                         uint64_t tx_lo, uint8_t key[CPLAT_CRYPTO_KEY_SIZE])
{
    // 78-byte PSK HKDF info
    uint8_t info[78];
    static const char kLabel[] = "porter-psk-session-v7";
    std::memcpy(info, kLabel, 21U);
    writeBe32(info + 21, POTR_PROTOCOL_VERSION);
    writeBe64(info + 25, static_cast<uint64_t>(service_id));
    writeBe32(info + 33, member_id);
    writeBe64(info + 37, static_cast<uint64_t>(tv_sec));
    writeBe64(info + 45, static_cast<uint64_t>(tv_nsec));
    writeBe32(info + 53, session_id);
    info[57] = 1U;
    writeBe32(info + 58, dest_member_id);
    // 128-bit generation = full_counter >> 23 (tx_hi は完全な番号の上位 64 ビット。ヘッダーには下位 32 ビットだけを載せる)
    uint64_t gen_hi = tx_hi >> 23U;
    uint64_t gen_lo = (tx_hi << 41U) | (tx_lo >> 23U);
    writeBe64(info + 62, gen_hi);
    writeBe64(info + 70, gen_lo);

    // [状態確認] - cplat_hkdf_sha256() の戻り値が CPLAT_OK であること。
    EXPECT_EQ(CPLAT_OK, cplat_hkdf_sha256(key, CPLAT_CRYPTO_KEY_SIZE, psk, POTR_CRYPTO_KEY_SIZE, nullptr, 0U, info,
                                          sizeof(info)));
}

inline std::vector<uint8_t> buildPskPacket(const uint8_t psk[POTR_CRYPTO_KEY_SIZE], int64_t service_id, int64_t tv_sec,
                                           int64_t tv_nsec, uint32_t session_id, uint32_t seq_num, uint32_t ack_num,
                                           uint16_t flags, uint32_t member_id, uint32_t dest_member_id, uint64_t tx_hi,
                                           uint64_t tx_lo, const uint8_t *payload, size_t payload_size,
                                           bool corrupt_tag = false)
{
    uint8_t hdr[POTR_PACKET_HEADER_WIRE_SIZE];
    writeHeader(hdr, service_id, tv_sec, tv_nsec, session_id, seq_num, ack_num,
                static_cast<uint16_t>(flags | POTR_FLAG_ENCRYPTED),
                static_cast<uint16_t>(payload_size + CPLAT_CRYPTO_TAG_SIZE), POTR_PROTOCOL_VERSION, member_id,
                static_cast<uint32_t>(tx_hi), tx_lo);

    uint8_t key[CPLAT_CRYPTO_KEY_SIZE];
    derivePskKey(psk, service_id, tv_sec, tv_nsec, session_id, member_id, dest_member_id, tx_hi, tx_lo, key);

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

inline bool makeEndpoint(const char *ip, uint16_t port, cplat_ipv4_endpoint *ep_out)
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

/** 指定した時間の間、条件が成り立つまで待ちます。内部の状態のように、変化が通知されない値を待つために使います。 */
inline bool waitUntil(const std::function<bool()> &condition, int64_t timeout_ms = 10000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);

    while (!condition())
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

inline uint64_t readBe(const uint8_t *p, size_t size)
{
    uint64_t value = 0U;

    for (size_t i = 0U; i < size; i++)
    {
        value = (value << 8U) | p[i];
    }
    return value;
}

/** 局が送出した 1 個のデータグラムと、その宛先のアドレス (ネットワーク バイト オーダー) です。 */
struct SentPacket
{
    std::vector<uint8_t> wire;
    std::thread::id thread;
    uint32_t destination = 0U;
    uint32_t _pad = 0U;

    uint32_t sessionId() const
    {
        return static_cast<uint32_t>(readBe(wire.data() + 16, 4U));
    }
    uint16_t flags() const
    {
        return static_cast<uint16_t>(readBe(wire.data() + 28, 2U));
    }
    uint32_t memberId() const
    {
        return static_cast<uint32_t>(readBe(wire.data() + 40, 4U));
    }
    /** ヘッダーに載った 96 ビットの送出番号の、上位 32 ビットと下位 64 ビットです。 */
    std::pair<uint64_t, uint64_t> counter() const
    {
        return {readBe(wire.data() + 44, 4U), readBe(wire.data() + 48, 8U)};
    }
};

/** すべての局の UDP の送出を記録します。送出そのものは、製品と同じ関数で行います。 */
class SendRecorder
{
  public:
    void install(Mock_cplat &mock)
    {
        ON_CALL(mock, cplat_socket_watch_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [this](cplat_socket_watch *watch, const void *buf, size_t size, const cplat_ipv4_endpoint *to,
                       size_t *sent, cplat_error *detail)
                {
                    add(buf, size, to);
                    return delegate_real_cplat_socket_watch_sendto(watch, buf, size, to, sent, detail);
                });
        ON_CALL(mock, cplat_socket_watch_sendto_multi(_, _, _, _, _))
            .WillByDefault(
                [this](cplat_socket_watch *watch, const cplat_socket_datagram *datagrams, size_t count, size_t *sent,
                       cplat_error *detail)
                {
                    for (size_t i = 0U; i < count; i++)
                    {
                        add(datagrams[i].buf, datagrams[i].size, datagrams[i].endpoint);
                    }
                    return delegate_real_cplat_socket_watch_sendto_multi(watch, datagrams, count, sent, detail);
                });
    }

    /** member_id の局が送出したデータグラムのうち、flags のいずれかのフラグを持つものを、送出の順に返します。 */
    std::vector<SentPacket> from(uint32_t member_id, uint32_t flags = UINT16_MAX)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<SentPacket> out;

        for (const SentPacket &packet : packets_)
        {
            if (packet.memberId() == member_id && (packet.flags() & flags) != 0U)
            {
                out.push_back(packet);
            }
        }
        return out;
    }

    void clear()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        packets_.clear();
    }

  private:
    void add(const void *buf, size_t size, const cplat_ipv4_endpoint *to)
    {
        const uint8_t *bytes = static_cast<const uint8_t *>(buf);
        SentPacket packet;

        if (size < POTR_PACKET_HEADER_WIRE_SIZE || to == nullptr)
        {
            return;
        }
        packet.wire.assign(bytes, bytes + size);
        packet.thread = std::this_thread::get_id();
        packet.destination = to->address;
        std::lock_guard<std::mutex> lock(mutex_);
        packets_.push_back(std::move(packet));
    }

    std::mutex mutex_;
    std::vector<SentPacket> packets_;
};

/**
 *  porter が読む単調時計を進めます。\n
 *  期限切れを確かめる段階だけで時計を進めることで、処理が遅れても、期限の前と後が入れ替わらないようにします。
 */
class MonotonicClock
{
  public:
    void install(Mock_cplat &mock)
    {
        ON_CALL(mock, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    const int ret = delegate_real_cplat_monotonic_time_now(out);
                    const int64_t offset_ms = offset_ms_.load();

                    if (ret == CPLAT_OK)
                    {
                        const int64_t nsec = static_cast<int64_t>(out->tv_nsec) + (offset_ms % 1000) * 1000000;

                        out->tv_sec += offset_ms / 1000 + nsec / 1000000000;
                        out->tv_nsec = nsec % 1000000000;
                    }
                    return ret;
                });
    }

    void advance(int64_t milliseconds)
    {
        offset_ms_.fetch_add(milliseconds);
    }

  private:
    std::atomic<int64_t> offset_ms_{0};
};

/**
 *  受信スレッドが処理し終えたパケットを数えます。\n
 *  受信スレッドは、1 個のパケットを処理し終えるまで、次の受信にも待機にも進みません。次に進んだ時点で、処理し終えたと数えます。
 *  すべての局の受信を合わせて数えるため、受信する局が 1 つだけのテストで使います。
 */
class ReceiveProgress
{
  public:
    void install(Mock_cplat &mock)
    {
        ON_CALL(mock, cplat_socket_recvfrom(_, _, _, _, _, _))
            .WillByDefault(
                [this](cplat_socket sock, void *buf, size_t size, cplat_ipv4_endpoint *from, size_t *received,
                       cplat_error *detail)
                {
                    processed_.store(received_.load());
                    const int ret = delegate_real_cplat_socket_recvfrom(sock, buf, size, from, received, detail);
                    if (ret == CPLAT_OK)
                    {
                        received_.fetch_add(1);
                    }
                    return ret;
                });
        ON_CALL(mock, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
            .WillByDefault(
                [this](cplat_socket_watch *const *watches, size_t count, cplat_socket_wait_cancel *cancel,
                       cplat_timespan timeout, unsigned char *ready, cplat_error *detail)
                {
                    processed_.store(received_.load());
                    return delegate_real_cplat_socket_watch_wait_readable_multi(watches, count, cancel, timeout, ready,
                                                                                detail);
                });
    }

    /** 処理し終えたパケットの合計が count 個以上になるまで、最長 10 秒待ちます。 */
    bool waitProcessed(int64_t count) const
    {
        return waitUntil([this, count] { return processed_.load() >= count; });
    }

  private:
    std::atomic<int64_t> received_{0};
    std::atomic<int64_t> processed_{0};
};

/** 公開ハンドルから、サービスの内部の状態を参照します。サービスを閉じる処理は、参照を終えるまで待ちます。 */
class ContextAccess
{
  public:
    potr_context *ctx = nullptr;

    explicit ContextAccess(potr_context *handle)
    {
        if (potr_internal_handle_acquire(handle, &ctx) != POTR_OK)
        {
            ctx = nullptr;
        }
    }
    ~ContextAccess()
    {
        if (ctx != nullptr)
        {
            potr_internal_handle_release(ctx);
        }
    }
    ContextAccess(const ContextAccess &) = delete;
    ContextAccess &operator=(const ContextAccess &) = delete;
};

/** ある相手について、局が内部に持つ状態の写しです。 */
struct PeerState
{
    potr_peer_id peer_id = POTR_PEER_NA; /**< 相手がいなければ POTR_PEER_NA。 */
    potr_internal_replay_window window = {};
    uint64_t auth_failures = 0U;
    uint32_t next_seq = 0U;
    int recv_allocated = 0;
    int established = 0;
    int _pad = 0;
};

/** member_id の相手 (範囲の端局では最初の 1 局) の状態を、ピアの表のロックを取って写します。 */
inline PeerState readPeerState(potr_context *handle, uint32_t member_id)
{
    ContextAccess access(handle);
    PeerState state;

    if (access.ctx == nullptr)
    {
        return state;
    }
    cplat_local_lock_lock(access.ctx->peers_mutex, cplat_timespan_infinity());
    for (int i = 0; i < access.ctx->max_peers; i++)
    {
        const potr_internal_peer_context &peer = access.ctx->peers[i];

        if (peer.active != 0 && peer.member_id == member_id)
        {
            state.peer_id = peer.peer_id;
            state.window = peer.replay_window;
            state.auth_failures = peer.certificate.auth_failures.count;
            state.next_seq = peer.recv_window.next_seq;
            state.recv_allocated = peer.recv_allocated;
            state.established = peer.certificate.established;
            break;
        }
    }
    cplat_local_lock_unlock(access.ctx->peers_mutex);
    return state;
}

/**
 *  次の送出に使う完全な番号を、(hi, lo) に進めます。\n
 *  2^23 個や 2^96 個のパケットを送らずに境界をまたぐため、番号の確保と同じロックを取って、サービスの状態を直接変えます。
 */
inline void setNextCounter(potr_context *handle, uint64_t hi, uint64_t lo)
{
    ContextAccess access(handle);
    int32_t expected = 0;

    if (access.ctx == nullptr)
    {
        return;
    }
    potr_internal_tx_session &session = access.ctx->tx_session;
    while (cplat_atomic_compare_exchange_i32(&session.counter_lock, &expected, 1, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        expected = 0;
        std::this_thread::yield();
    }
    session.next_counter_hi = hi;
    session.next_counter_lo = lo;
    cplat_atomic_store_i32(&session.counter_lock, 0, CPLAT_MEMORY_ORDER_RELEASE);
}

/** 証明書方式のサービス定義が参照する文字列を保持します。定義より長く生存させます。 */
struct CertificateFiles
{
    std::string ca = certDataPath("ca.pem");
    std::string cert;
    std::string key;
    const char *names[2] = {"urn:porter:peer", "porter.test"};

    explicit CertificateFiles(const std::string &identity)
        : cert(certDataPath((identity + ".pem").c_str())), key(certDataPath((identity + "-key.pem").c_str()))
    {
    }

    void apply(potr_service_def &service)
    {
        service.auth = POTR_AUTH_CERT;
        service.cert_file = cert.c_str();
        service.key_file = key.c_str();
        service.ca_file = ca.c_str();
        service.peer_names = names;
        service.peer_name_count = 2U;
    }
};

/** 事前共有鍵方式で暗号化するようにします。鍵は 0x5A の繰り返しです。 */
inline void applyPsk(potr_service_def &service)
{
    service.auth = POTR_AUTH_PSK;
    service.encrypt_enabled = 1;
    std::memset(service.encrypt_key, 0x5A, sizeof(service.encrypt_key));
}

#if defined(PLATFORM_LINUX)
inline int countDirEntries(const char *path)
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

/**
 *  自プロセスで動いているスレッドの数を返します。
 *
 *  pthread_join() は、カーネルがスレッドを /proc/self/task から外す前に戻ることがあります。
 *  終了処理中のスレッドは、残っていても数えません。\n
 *  see: https://man7.org/linux/man-pages/man5/proc_pid_stat.5.html \n
 *  see: https://github.com/torvalds/linux/blob/master/include/linux/sched.h (PF_EXITING)
 */
inline int countRunningThreads()
{
    constexpr unsigned int kExitingFlag = 0x00000004U; /* PF_EXITING */
    DIR *directory = opendir("/proc/self/task");
    int count = 0;

    if (directory == nullptr)
    {
        return -1;
    }
    for (struct dirent *entry = readdir(directory); entry != nullptr; entry = readdir(directory))
    {
        if (entry->d_name[0] == '.')
        {
            continue;
        }

        std::ifstream stat_file(std::string("/proc/self/task/") + entry->d_name + "/stat");
        std::string line;
        std::getline(stat_file, line);
        const size_t name_end = line.rfind(')');
        if (name_end == std::string::npos)
        {
            continue; /* 一覧を読んだ後に消えたスレッド。 */
        }

        /* スレッドの名前の後に、状態、5 個の数値、フラグの順に並ぶ。 */
        std::istringstream fields(line.substr(name_end + 1U));
        std::string skipped;
        unsigned int flags = 0U;
        for (int i = 0; i < 6; i++)
        {
            fields >> skipped;
        }
        fields >> flags;
        if ((flags & kExitingFlag) == 0U)
        {
            count++;
        }
    }
    closedir(directory);

    return count;
}
#endif /* PLATFORM_LINUX */

} // namespace unicast_raw_group_test_support

using namespace unicast_raw_group_test_support;

/** 1 台で複数の局を開く、unicast_raw_group の結合テストの fixture です。 */
class unicastRawGroupTest : public Test
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    EventLog logs[4];

    // [サブ手順 名前=unicastRawGroupTest.SetUp]
    void SetUp() override
    {
        // [状態] - cplat_net_local_ipv4_addresses() から、127.0.0.1 と getStationIps() のアドレスを返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _)).WillByDefault(fakeLocalIpv4Addresses);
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

#endif /* UNICAST_RAW_GROUP_TEST_SUPPORT_H */
