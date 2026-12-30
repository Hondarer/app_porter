/**
 *******************************************************************************
 *  @file           porterBlockTest.cc
 *  @brief          片方向の通信種別で、通信の閉塞と解除を確かめる結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/26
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
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter/protocol/packet.h>
#include <cplat/crt/string.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <algorithm>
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

/** 受信役へ通知されたイベントの記録です。 */
struct NoticeLog
{
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<std::string> data;
    size_t connected = 0U;
    size_t disconnected = 0U;
    size_t path_connected[2] = {};
    size_t path_disconnected[2] = {};

    void clear()
    {
        std::lock_guard<std::mutex> lock(mutex);
        data.clear();
        connected = 0U;
        disconnected = 0U;

        for (size_t i = 0U; i < 2U; i++)
        {
            path_connected[i] = 0U;
            path_disconnected[i] = 0U;
        }
    }

    /** 条件が成り立つまで、最長で timeout_ms だけ待ちます。 */
    bool wait(const std::function<bool()> &condition, int timeout_ms = 10000)
    {
        std::unique_lock<std::mutex> lock(mutex);
        return changed.wait_for(lock, std::chrono::milliseconds(timeout_ms), condition);
    }

    size_t dataCount()
    {
        std::lock_guard<std::mutex> lock(mutex);
        return data.size();
    }
};

NoticeLog s_log;

void recordEvent(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_log.mutex);

    if (event == POTR_EVENT_DATA)
    {
        s_log.data.emplace_back(static_cast<const char *>(data), size);
    }
    else if (event == POTR_EVENT_CONNECTED)
    {
        s_log.connected++;
    }
    else if (event == POTR_EVENT_DISCONNECTED)
    {
        s_log.disconnected++;
    }
    else if (event == POTR_EVENT_PATH_CONNECTED && size < 2U)
    {
        s_log.path_connected[size]++;
    }
    else if (event == POTR_EVENT_PATH_DISCONNECTED && size < 2U)
    {
        s_log.path_disconnected[size]++;
    }

    s_log.changed.notify_all();
}

/** 通信種別と、閉塞する役割の組です。 */
struct BlockParam
{
    const char *name;
    potr_type type;
    potr_role role;      /**< 閉塞する側の役割。 */
    int path_count;      /**< 経路の本数。 */
    int reconnects;      /**< TCP の自動再接続を有効にするなら 1。 */
    int uses_encryption; /**< 事前共有鍵方式で暗号化するなら 1。 */
    int _pad = 0;        /**< 8 [byte] 境界のパディング。 */
};

void PrintTo(const BlockParam &, std::ostream *);
void PrintTo(const BlockParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << p.type << ", role: " << p.role << ", path_count: " << p.path_count
        << ", reconnects: " << p.reconnects << ", uses_encryption: " << p.uses_encryption;
}

bool isMulticast(potr_type type)
{
    return type == POTR_TYPE_MULTICAST || type == POTR_TYPE_MULTICAST_RAW;
}

bool isBroadcast(potr_type type)
{
    return type == POTR_TYPE_BROADCAST || type == POTR_TYPE_BROADCAST_RAW;
}

/** 送信役から、待ち合わせを指定して 1 件を送ります。 */
int sendText(potr_context *handle, const std::string &text)
{
    return potr_service_send(handle, POTR_PEER_NA, text.data(), text.size(), POTR_SEND_BLOCKING, nullptr);
}

/** ネットワーク バイト オーダーの 2 バイトを読みます。 */
uint16_t readUint16(const uint8_t *source)
{
    uint16_t value;

    memcpy(&value, source, sizeof(value));

    return cplat_ntoh16(value);
}

/** 相手が接続を閉じるまで読み、届いたすべてのフレームのフラグの論理和を返します。 */
uint16_t readFrameFlags(cplat_socket connection)
{
    std::vector<uint8_t> stream;
    std::vector<uint8_t> chunk(4096U);
    size_t received = 0U;
    uint32_t flags = 0U;

    while (cplat_socket_wait_readable(connection, cplat_timespan{10, 0}, nullptr) == CPLAT_OK &&
           cplat_socket_recv(connection, chunk.data(), chunk.size(), &received, nullptr) == CPLAT_OK && received > 0U)
    {
        stream.insert(stream.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(received));
    }

    for (size_t offset = 0U; offset + POTR_PACKET_HEADER_SIZE <= stream.size();)
    {
        flags |= readUint16(&stream[offset + POTR_PKT_OFF_FLAGS]);
        offset += POTR_PACKET_HEADER_SIZE + readUint16(&stream[offset + POTR_PKT_OFF_PAYLOAD_SIZE]);
    }

    return static_cast<uint16_t>(flags);
}

/** 受信役の代わりに、UDP のデータグラムをそのまま受けるソケットです。 */
struct DatagramPeer
{
    cplat_socket socket = CPLAT_INVALID_SOCKET;
    cplat_ipv4_endpoint sender = {}; /**< 最後に受けたデータグラムの送信元。 */

    ~DatagramPeer()
    {
        if (socket != CPLAT_INVALID_SOCKET)
        {
            cplat_socket_close(socket);
        }
    }

    bool open(uint16_t port)
    {
        cplat_ipv4_endpoint endpoint = {};
        endpoint.port = cplat_hton16(port);

        return cplat_ipv4_parse("127.0.0.1", &endpoint.address) == CPLAT_OK &&
               cplat_socket_open(CPLAT_SOCKET_UDP, &socket, nullptr) == CPLAT_OK &&
               cplat_socket_bind(socket, &endpoint, nullptr) == CPLAT_OK;
    }

    /** timeout_ms の間に最初に届いた DATA を返します。届かなければ空を返します。ほかの種別は読み捨てます。 */
    std::vector<uint8_t> receiveData(int timeout_ms)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (std::chrono::steady_clock::now() < deadline)
        {
            std::vector<uint8_t> datagram(2048U);
            size_t received = 0U;
            if (cplat_socket_wait_readable(socket, cplat_timespan{0, 10000000}, nullptr) == CPLAT_OK &&
                cplat_socket_recvfrom(socket, datagram.data(), datagram.size(), &sender, &received, nullptr) ==
                    CPLAT_OK &&
                received >= POTR_PACKET_HEADER_SIZE &&
                (readUint16(&datagram[POTR_PKT_OFF_FLAGS]) & POTR_FLAG_DATA) != 0U)
            {
                datagram.resize(received);
                return datagram;
            }
        }

        return {};
    }

    /** timeout_ms の間に届いたデータグラムのフラグを、届いた順に返します。until のフラグが届いたら、そこで終えます。 */
    std::vector<unsigned> receiveFlags(int timeout_ms, unsigned until = 0U)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        std::vector<unsigned> flags;

        while (std::chrono::steady_clock::now() < deadline && (flags.empty() || (flags.back() & until) == 0U))
        {
            uint8_t datagram[2048];
            size_t received = 0U;
            if (cplat_socket_wait_readable(socket, cplat_timespan{0, 10000000}, nullptr) == CPLAT_OK &&
                cplat_socket_recvfrom(socket, datagram, sizeof(datagram), &sender, &received, nullptr) == CPLAT_OK &&
                received >= POTR_PACKET_HEADER_SIZE)
            {
                flags.push_back(readUint16(&datagram[POTR_PKT_OFF_FLAGS]));
            }
        }

        return flags;
    }

    /** 受けた DATA の再送を求める NACK を、送信元へ送ります。最大の送出番号には、その DATA の番号を載せます。 */
    bool sendNack(const std::vector<uint8_t> &data)
    {
        std::vector<uint8_t> nack(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(POTR_PACKET_HEADER_SIZE));
        const uint16_t flags = cplat_hton16(POTR_FLAG_NACK);
        const uint16_t payload_size = cplat_hton16(static_cast<uint16_t>(POTR_NACK_PAYLOAD_SIZE));
        size_t sent = 0U;

        memcpy(&nack[POTR_PKT_OFF_ACK_NUM], &data[POTR_PKT_OFF_SEQ_NUM], POTR_PKT_SIZE_ACK_NUM);
        memset(&nack[POTR_PKT_OFF_SEQ_NUM], 0, POTR_PKT_SIZE_SEQ_NUM);
        memcpy(&nack[POTR_PKT_OFF_FLAGS], &flags, sizeof(flags));
        memcpy(&nack[POTR_PKT_OFF_PAYLOAD_SIZE], &payload_size, sizeof(payload_size));
        nack.insert(nack.end(), data.begin() + POTR_PKT_OFF_TX_COUNTER_HIGH,
                    data.begin() + POTR_PKT_OFF_TX_COUNTER_HIGH + POTR_NACK_PAYLOAD_SIZE);

        return cplat_socket_sendto(socket, nack.data(), nack.size(), &sender, &sent, nullptr) == CPLAT_OK;
    }
};

} // namespace

class porterBlockTest : public TestWithParam<BlockParam>
{
  protected:
    potr_context *sender = nullptr;
    potr_context *receiver = nullptr;
    potr_global_config global = {};
    potr_service_def service = {};
    int sender_close_ret = POTR_OK; /**< 期待する、送信役の potr_service_close() の戻り値です。 */
    int _pad = 0;

    // [サブ手順 名前=porterBlockTest.SetUp]
    void SetUp() override
    {
        std::vector<uint16_t> ports;
        s_log.clear(); // [状態] - 受信役の通知の記録を空にする。

        // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(2U, ports));

        // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());
        porter_test_init_global_time_settings(global);
        porter_test_init_service_time_settings(service);
        global.window_size = 16U;
        global.max_payload = 1376U;
        global.max_message_size = 8192U;
        global.send_queue_depth = 64U;

        // [状態] - 100 ミリ秒の間隔と 30 秒の期限で監視する設定にする。通知を待つ上限の 10 秒より長くし、期限による切断と区別する。
        global.udp_health_interval = porter_test_time_setting_ms(100U);
        global.udp_health_timeout = porter_test_time_setting_ms(30000U);
        global.tcp_health_interval = porter_test_time_setting_ms(100U);
        global.tcp_health_timeout = porter_test_time_setting_ms(30000U);
        global.tcp_close_timeout = porter_test_time_setting_ms(10000U);
        service.service_id = 7501;
        service.type = GetParam().type;
        service.dst_port = ports[0];
        service.src_port = ports[1];

        if (GetParam().uses_encryption != 0)
        {
            service.auth = POTR_AUTH_PSK;
            service.encrypt_enabled = 1;
            memset(service.encrypt_key, 0x5A, sizeof(service.encrypt_key));
        }

        if (isMulticast(service.type))
        {
            service.ttl = 1U;
            cplat_strcpy(service.multicast_group, sizeof(service.multicast_group), "239.255.75.2");
        }

        if (isBroadcast(service.type))
        {
            cplat_strcpy(service.broadcast_addr, sizeof(service.broadcast_addr), "127.255.255.255");
        }
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterBlockTest.TearDown]
    void TearDown() override
    {
        // [手順] - 開いている送信役と受信役を閉じる。
        // [確認_正常系] - 送信役の potr_service_close() の戻り値が sender_close_ret であること。
        EXPECT_EQ(sender_close_ret, (sender != nullptr) ? potr_service_close(sender) : sender_close_ret);

        // [確認_正常系] - 受信役の potr_service_close() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, (receiver != nullptr) ? potr_service_close(receiver) : POTR_OK);
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterBlockTest.openPair]
    /** 受信役と送信役を開き、すべての経路の接続と、1 件の配送を確かめます。 */
    void openPair()
    {
        const BlockParam &param = GetParam();
        const char *const addresses[2] = {"127.0.0.1", "127.0.0.2"};
        potr_service_def receiver_service;

        for (int i = 0; i < param.path_count; i++)
        {
            cplat_strcpy(service.src_addr[i], sizeof(service.src_addr[i]), addresses[i]);

            if (!isMulticast(service.type) && !isBroadcast(service.type))
            {
                cplat_strcpy(service.dst_addr[i], sizeof(service.dst_addr[i]), addresses[i]);
            }
        }

        if (service.type == POTR_TYPE_TCP)
        {
            service.src_port = 0U;
        }

        receiver_service = service;

        // [状態] - 受信役を開く。
        // [状態確認] - 受信役の potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver_service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                             0U, recordEvent, &receiver, nullptr));

        if (param.reconnects != 0)
        {
            service.reconnect_interval = porter_test_time_setting_ms(50U);
        }

        // [状態] - 送信役を開く。
        // [状態確認] - 送信役の potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, nullptr,
                                             &sender, nullptr));

        // [状態確認] - すべての経路の接続を待つ s_log.wait() の戻り値が true であること。
        ASSERT_TRUE(s_log.wait(
            [&]
            {
                return s_log.connected == 1U && s_log.path_connected[0] == 1U &&
                       (param.path_count == 1 || s_log.path_connected[1] == 1U);
            }));
        int first_ret = sendText(sender, "first");

        // TCP の送信役は、受信役の通知より少し遅れて送信できるようになるため、送信できるまで繰り返す。
        for (int i = 0; i < 1000 && first_ret == POTR_ERR_DISCONNECTED; i++)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            first_ret = sendText(sender, "first");
        }

        ASSERT_EQ(POTR_OK, first_ret); // [状態確認] - "first" を送る sendText() の戻り値が POTR_OK であること。

        // [状態確認] - "first" の通知を待つ s_log.wait() の戻り値が true であること。
        ASSERT_TRUE(s_log.wait([&] { return s_log.data == std::vector<std::string>({"first"}); }));
    }
    // [サブ手順終了]

    /** 閉塞する側のハンドルです。 */
    potr_context *blocked()
    {
        return (GetParam().role == POTR_ROLE_SENDER) ? sender : receiver;
    }

    /** 届くまで、100 ミリ秒ごとに text を送ります。接続の前に送ったデータを失う種別でも、再開を確かめられます。 */
    bool sendUntilDelivered(const std::string &text)
    {
        for (int i = 0; i < 100; i++)
        {
            (void)sendText(sender, text); // 接続の前の送信は失敗するため、戻り値は明示的に破棄する。

            if (s_log.wait([&] { return !s_log.data.empty() && s_log.data.back() == text; }, 100))
            {
                return true;
            }
        }

        return false;
    }
};

// AC-15: サービス全体を閉塞すると通信が止まり、解除すると同じハンドルで通信が再開することの確認
// potr-req: id=POTR-SESSION-FUNC-020; uuid=87986e22-1b50-40a7-8c12-591aaafbab2c
TEST_P(porterBlockTest, communication_stops_and_resumes_on_the_same_handles)
{
    // Arrange
    // [サブ手順参照 名前=porterBlockTest.SetUp 回数=PARAM]
    const BlockParam &param = GetParam();

    // [状態] - 送信役と受信役を接続した状態にする。
    // [サブ手順参照 名前=porterBlockTest.openPair 回数=PARAM]
    // [状態確認] - openPair() で致命的な失敗がないこと。
    ASSERT_NO_FATAL_FAILURE(openPair());

    // [状態] - TCP の送信役の close の期待値を POTR_ERR_DISCONNECTED とする。(閉塞で切れた接続のデータは、届いたことを確かめられないため)
    sender_close_ret = (param.type == POTR_TYPE_TCP) ? POTR_ERR_DISCONNECTED : POTR_OK;

    const bool is_sender = param.role == POTR_ROLE_SENDER;

    // Pre-Assert

    // Act
    // [手順] - 閉塞する側で、サービス全体を閉塞し、受信役の切断の通知を待つ。
    const int block_ret = potr_service_block(blocked(), POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const bool disconnected = s_log.wait([&] { return s_log.disconnected == 1U; });

    // [手順] - 閉塞中に 3 件を送り、2 秒の間、接続もデータも通知されないことを確かめる。
    // 受信役の閉塞では、届いた 3 件を捨て終えるのも待つ。捨てたことは通知されないため、状態では待てない。
    std::vector<int> send_rets;

    for (int i = 0; i < 3 && is_sender; i++)
    {
        send_rets.push_back(sendText(sender, "blocked"));
    }

    for (int i = 0; i < 3 && !is_sender; i++)
    {
        const std::string text = "blocked";

        // 相手の閉塞を知らない送信役では、種別と時機によって結果が変わるため、戻り値は明示的に破棄する。
        (void)potr_service_send(sender, POTR_PEER_NA, text.data(), text.size(), 0, nullptr);
    }

    std::this_thread::sleep_for(std::chrono::seconds(2));
    size_t connected_count = 0U;
    size_t data_count = 0U;

    {
        std::lock_guard<std::mutex> lock(s_log.mutex);
        connected_count = s_log.connected;
        data_count = s_log.data.size();
    }

    // [手順] - 解除し、送信役から "after" を、届くまで繰り返し送る。
    const int unblock_ret = potr_service_unblock(blocked(), POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const bool resumed = sendUntilDelivered("after");
    size_t late_count = 0U;

    {
        std::lock_guard<std::mutex> lock(s_log.mutex);
        late_count = static_cast<size_t>(std::count(s_log.data.begin(), s_log.data.end(), "blocked"));
    }

    // Assert
    EXPECT_EQ(POTR_OK, block_ret); // [確認_正常系 回数=PARAM] - block_ret が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 監視の期限 (30 秒) を待たず、10 秒以内に切断を通知していること。
    EXPECT_TRUE(disconnected);

    // [確認_異常系 回数=PARAM] - 送信役を閉塞した場合の 3 回の送信が、すべて POTR_ERR_BLOCKED であること。
    EXPECT_EQ(std::vector<int>(is_sender ? 3U : 0U, POTR_ERR_BLOCKED), send_rets);
    EXPECT_EQ(1U, connected_count);  // [確認_正常系 回数=PARAM] - 閉塞中に接続を通知していないこと。
    EXPECT_EQ(1U, data_count);       // [確認_正常系 回数=PARAM] - 閉塞中に届いたデータが 0 件であること。
    EXPECT_EQ(POTR_OK, unblock_ret); // [確認_正常系 回数=PARAM] - unblock_ret が POTR_OK であること。
    EXPECT_TRUE(resumed);            // [確認_正常系 回数=PARAM] - resumed が true であること。

    // [確認_正常系 回数=PARAM] - 閉塞中に送ったデータが、解除した後にも届かないこと。
    EXPECT_EQ(0U, late_count);
}
// [サブ手順参照 名前=porterBlockTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(
    types, porterBlockTest,
    Values(BlockParam{"unicast_sender", POTR_TYPE_UNICAST, POTR_ROLE_SENDER, 1, 0, 0},
           BlockParam{"unicast_receiver", POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER, 1, 0, 0},
           BlockParam{"unicast_sender_psk", POTR_TYPE_UNICAST, POTR_ROLE_SENDER, 1, 0, 1},
           BlockParam{"unicast_receiver_psk", POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER, 1, 0, 1},
           BlockParam{"multicast_sender", POTR_TYPE_MULTICAST, POTR_ROLE_SENDER, 1, 0, 0},
           BlockParam{"multicast_receiver", POTR_TYPE_MULTICAST, POTR_ROLE_RECEIVER, 1, 0, 0},
           BlockParam{"broadcast_sender", POTR_TYPE_BROADCAST, POTR_ROLE_SENDER, 1, 0, 0},
           BlockParam{"broadcast_receiver", POTR_TYPE_BROADCAST, POTR_ROLE_RECEIVER, 1, 0, 0},
           BlockParam{"unicast_raw_sender", POTR_TYPE_UNICAST_RAW, POTR_ROLE_SENDER, 1, 0, 0},
           BlockParam{"unicast_raw_receiver", POTR_TYPE_UNICAST_RAW, POTR_ROLE_RECEIVER, 1, 0, 0},
           BlockParam{"multicast_raw_sender", POTR_TYPE_MULTICAST_RAW, POTR_ROLE_SENDER, 1, 0, 0},
           BlockParam{"multicast_raw_receiver", POTR_TYPE_MULTICAST_RAW, POTR_ROLE_RECEIVER, 1, 0, 0},
           BlockParam{"broadcast_raw_sender", POTR_TYPE_BROADCAST_RAW, POTR_ROLE_SENDER, 1, 0, 0},
           BlockParam{"broadcast_raw_receiver", POTR_TYPE_BROADCAST_RAW, POTR_ROLE_RECEIVER, 1, 0, 0},
           BlockParam{"tcp_sender", POTR_TYPE_TCP, POTR_ROLE_SENDER, 1, 1, 0},
           BlockParam{"tcp_receiver", POTR_TYPE_TCP, POTR_ROLE_RECEIVER, 1, 1, 0},
           BlockParam{"tcp_sender_without_reconnect", POTR_TYPE_TCP, POTR_ROLE_SENDER, 1, 0, 0},
           BlockParam{"tcp_sender_two_paths", POTR_TYPE_TCP, POTR_ROLE_SENDER, 2, 0, 0}),
    [](const TestParamInfo<BlockParam> &param_info) { return std::string(param_info.param.name); });

class porterBlockPathTest : public porterBlockTest
{
};

// AC-15: 1 つの経路の閉塞では残りの経路で通信が続き、残りの経路も閉塞すると止まり、1 つの経路を解除すると再開することの確認
// potr-req: id=POTR-MULTIPATH-FUNC-017; uuid=483833f0-bd7e-49b3-b779-c650f8d57dc9
TEST_P(porterBlockPathTest, remaining_path_continues_until_all_paths_are_blocked)
{
    // Arrange
    // [サブ手順参照 名前=porterBlockTest.SetUp 回数=PARAM]
    const BlockParam &param = GetParam();

    // [状態] - UDP の監視の期限を 10 秒とする。UDP の送信役が閉塞した経路は、期限を過ぎた時点で、受信役に切断が通知される。
    global.udp_health_timeout = porter_test_time_setting_ms(10000U);

    // [状態] - 送信役と受信役を 2 経路で接続した状態にする。
    // [サブ手順参照 名前=porterBlockTest.openPair 回数=PARAM]
    // [状態確認] - openPair() で致命的な失敗がないこと。
    ASSERT_NO_FATAL_FAILURE(openPair());

    // [状態] - TCP の送信役の close の期待値を POTR_ERR_DISCONNECTED とする。(閉塞で切れた接続のデータは、届いたことを確かめられないため)
    sender_close_ret = (param.type == POTR_TYPE_TCP) ? POTR_ERR_DISCONNECTED : POTR_OK;

    std::vector<int> rets;
    std::vector<int> send_rets;

    // Pre-Assert

    // Act
    rets.push_back(potr_service_block(blocked(), POTR_BLOCK_ALL_PEERS, 0U)); // [手順] - 経路 0 を閉塞する。

    // [手順] - 受信役の経路 0 の切断の通知を、監視の期限と 10 秒の合計まで待ってから、5 件を送り、届くまで待つ。
    const bool path_disconnected = s_log.wait([&] { return s_log.path_disconnected[0] == 1U; }, 20000);

    for (int i = 0; i < 5; i++)
    {
        send_rets.push_back(sendText(sender, "path1-" + std::to_string(i)));
    }

    const bool continued = s_log.wait([&] { return s_log.data.size() == 6U; });
    size_t disconnected_count = 0U;
    size_t other_path_count = 0U;

    {
        std::lock_guard<std::mutex> lock(s_log.mutex);
        disconnected_count = s_log.disconnected;
        other_path_count = s_log.path_disconnected[1];
    }

    rets.push_back(potr_service_block(blocked(), POTR_BLOCK_ALL_PEERS, 1U)); // [手順] - 残りの経路 1 も閉塞する。
    const bool disconnected = s_log.wait([&] { return s_log.disconnected == 1U; });
    const int blocked_ret = (param.role == POTR_ROLE_SENDER) ? sendText(sender, "blocked") : POTR_ERR_BLOCKED;

    // [手順] - 経路 0 を解除し、送信役から "after" を、届くまで繰り返し送る。
    rets.push_back(potr_service_unblock(blocked(), POTR_BLOCK_ALL_PEERS, 0U));
    const bool resumed = sendUntilDelivered("after");
    size_t blocked_path_count = 0U;

    {
        std::lock_guard<std::mutex> lock(s_log.mutex);
        blocked_path_count = s_log.path_connected[1];
    }

    // Assert
    // [確認_正常系 回数=PARAM] - 閉塞と解除の 3 回の戻り値が、すべて POTR_OK であること。
    EXPECT_EQ(std::vector<int>(3U, POTR_OK), rets);
    EXPECT_TRUE(path_disconnected); // [確認_正常系 回数=PARAM] - path_disconnected が true であること。

    // [確認_正常系 回数=PARAM] - 1 つの経路の閉塞中の 5 回の送信が、すべて POTR_OK であること。
    EXPECT_EQ(std::vector<int>(5U, POTR_OK), send_rets);
    EXPECT_TRUE(continued);                   // [確認_正常系 回数=PARAM] - continued が true であること。
    EXPECT_EQ(0U, disconnected_count);        // [確認_正常系 回数=PARAM] - 1 つの経路の閉塞では切断を通知しないこと。
    EXPECT_EQ(0U, other_path_count);          // [確認_正常系 回数=PARAM] - 残りの経路の切断を通知しないこと。
    EXPECT_TRUE(disconnected);                // [確認_正常系 回数=PARAM] - disconnected が true であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, blocked_ret); // [確認_異常系 回数=PARAM] - blocked_ret が POTR_ERR_BLOCKED であること。
    EXPECT_TRUE(resumed);                     // [確認_正常系 回数=PARAM] - resumed が true であること。

    // [確認_正常系 回数=PARAM] - 閉塞が残る経路 1 の接続を、改めて通知していないこと。
    EXPECT_EQ(1U, blocked_path_count);
}
// [サブ手順参照 名前=porterBlockTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(types, porterBlockPathTest,
                         Values(BlockParam{"unicast_sender", POTR_TYPE_UNICAST, POTR_ROLE_SENDER, 2, 0, 0},
                                BlockParam{"unicast_receiver", POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER, 2, 0, 0},
                                BlockParam{"unicast_raw_sender", POTR_TYPE_UNICAST_RAW, POTR_ROLE_SENDER, 2, 0, 0},
                                BlockParam{"unicast_raw_receiver", POTR_TYPE_UNICAST_RAW, POTR_ROLE_RECEIVER, 2, 0, 0},
                                BlockParam{"tcp_sender", POTR_TYPE_TCP, POTR_ROLE_SENDER, 2, 1, 0},
                                BlockParam{"tcp_sender_without_reconnect", POTR_TYPE_TCP, POTR_ROLE_SENDER, 2, 0, 0},
                                BlockParam{"tcp_receiver", POTR_TYPE_TCP, POTR_ROLE_RECEIVER, 2, 1, 0}),
                         [](const TestParamInfo<BlockParam> &param_info)
                         { return std::string(param_info.param.name); });

// AC-15: 閉塞中の TCP の送信役は、受信役へ接続せず、解除した後に接続することの確認
// potr-req: id=POTR-SESSION-FUNC-020; uuid=87986e22-1b50-40a7-8c12-591aaafbab2c
TEST(porterBlockConnectTest, blocked_tcp_sender_does_not_connect_until_unblocked)
{
    // Arrange
    std::vector<uint16_t> ports;
    ASSERT_TRUE(allocateTestPorts(1U, ports)); // [状態確認] - allocateTestPorts() の戻り値が true であること。

    // [状態] - 受信役の代わりに、接続を受け付けるだけのソケットを 127.0.0.1 で待ち受けさせる。
    cplat_socket listener = CPLAT_INVALID_SOCKET;
    cplat_socket connections[2] = {CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET};
    cplat_ipv4_endpoint endpoint = {};
    endpoint.port = cplat_hton16(ports[0]);

    // [状態確認] - cplat_ipv4_parse() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_ipv4_parse("127.0.0.1", &endpoint.address));

    // [状態確認] - cplat_socket_open() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_socket_open(CPLAT_SOCKET_TCP, &listener, nullptr));

    // [状態確認] - cplat_socket_bind() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_socket_bind(listener, &endpoint, nullptr));

    // [状態確認] - cplat_socket_listen() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_socket_listen(listener, 4, nullptr));

    // [状態] - サービス全体を閉塞する一覧を渡して、50 ミリ秒ごとに再接続する送信役を開く。
    potr_global_config global = {};
    potr_service_def service = {};
    porter_test_init_global_time_settings(global);
    porter_test_init_service_time_settings(service);
    global.window_size = 16U;
    global.max_payload = 1376U;
    global.max_message_size = 8192U;
    global.send_queue_depth = 64U;
    global.tcp_health_interval = porter_test_time_setting_ms(100U);
    global.tcp_health_timeout = porter_test_time_setting_ms(60000U);
    service.service_id = 7502;
    service.type = POTR_TYPE_TCP;
    service.dst_port = ports[0];
    service.reconnect_interval = porter_test_time_setting_ms(50U);
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");
    const potr_block_entry whole = {POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS};
    potr_context *sender = nullptr;

    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, &whole, 1U, nullptr,
                                         &sender, nullptr));

    // Pre-Assert

    // Act
    // [手順] - 再接続の間隔の 10 倍だけ、接続を待つ。
    const int initial_ret = cplat_socket_wait_readable(listener, cplat_timespan{0, 500000000}, nullptr);

    // [手順] - 解除し、接続を受け付ける。
    const int unblock_ret = potr_service_unblock(sender, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const int connect_ret = cplat_socket_wait_readable(listener, cplat_timespan{10, 0}, nullptr);
    const int accept_ret =
        (connect_ret == CPLAT_OK) ? cplat_socket_accept(listener, nullptr, &connections[0], nullptr) : connect_ret;

    // [手順] - 送信役が接続を使い始め、最初のフレームが届くまで待つ。
    const int started_ret = cplat_socket_wait_readable(connections[0], cplat_timespan{10, 0}, nullptr);

    // [手順] - 接続した後に再び閉塞し、再接続の間隔の 10 倍だけ、接続を待つ。
    const int block_ret = potr_service_block(sender, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const int blocked_ret = cplat_socket_wait_readable(listener, cplat_timespan{0, 500000000}, nullptr);

    // [手順] - 閉じられた接続に届いていたフレームを、終わりまで読む。
    const uint16_t block_flags = readFrameFlags(connections[0]);

    // [手順] - 再び解除し、接続を受け付ける。
    const int second_unblock_ret = potr_service_unblock(sender, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const int second_connect_ret = cplat_socket_wait_readable(listener, cplat_timespan{10, 0}, nullptr);
    const int second_accept_ret = (second_connect_ret == CPLAT_OK)
                                      ? cplat_socket_accept(listener, nullptr, &connections[1], nullptr)
                                      : second_connect_ret;

    // [手順] - 受信役の代わりのソケットは切断へ応答しないため、三たび閉塞して接続を終わらせる。
    const int last_block_ret = potr_service_block(sender, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);

    // Assert
    // [確認_正常系] - 最初の閉塞の間に接続が届かず、initial_ret が CPLAT_ERR_TIMEOUT であること。
    EXPECT_EQ(CPLAT_ERR_TIMEOUT, initial_ret);
    EXPECT_EQ(POTR_OK, unblock_ret);  // [確認_正常系] - unblock_ret が POTR_OK であること。
    EXPECT_EQ(CPLAT_OK, accept_ret);  // [確認_正常系] - accept_ret が CPLAT_OK であること。
    EXPECT_EQ(CPLAT_OK, started_ret); // [確認_正常系] - started_ret が CPLAT_OK であること。
    EXPECT_EQ(POTR_OK, block_ret);    // [確認_正常系] - block_ret が POTR_OK であること。

    // [確認_正常系] - 再び閉塞した間に接続が届かず、blocked_ret が CPLAT_ERR_TIMEOUT であること。
    EXPECT_EQ(CPLAT_ERR_TIMEOUT, blocked_ret);

    // [確認_正常系] - 接続を閉じる前に、FIN のフレームを送っていること。
    EXPECT_NE(0, block_flags & POTR_FLAG_FIN);
    EXPECT_EQ(POTR_OK, second_unblock_ret);         // [確認_正常系] - second_unblock_ret が POTR_OK であること。
    EXPECT_EQ(CPLAT_OK, second_accept_ret);         // [確認_正常系] - second_accept_ret が CPLAT_OK であること。
    EXPECT_EQ(POTR_OK, last_block_ret);             // [確認_正常系] - last_block_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(sender)); // [確認_正常系] - sender を閉じる戻り値が POTR_OK であること。

    for (cplat_socket socket : {connections[0], connections[1], listener})
    {
        if (socket != CPLAT_INVALID_SOCKET)
        {
            cplat_socket_close(socket);
        }
    }
}

// AC-15: 閉塞中の TCP の受信役は、届いた接続を、通信に使わずに閉じることの確認
// potr-req: id=POTR-SESSION-FUNC-020; uuid=87986e22-1b50-40a7-8c12-591aaafbab2c
TEST(porterBlockConnectTest, blocked_tcp_receiver_closes_incoming_connections)
{
    // Arrange
    std::vector<uint16_t> ports;
    ASSERT_TRUE(allocateTestPorts(1U, ports)); // [状態確認] - allocateTestPorts() の戻り値が true であること。
    potr_global_config global = {};
    potr_service_def service = {};
    porter_test_init_global_time_settings(global);
    porter_test_init_service_time_settings(service);
    global.window_size = 16U;
    global.max_payload = 1376U;
    global.max_message_size = 8192U;
    global.send_queue_depth = 64U;
    service.service_id = 7503;
    service.type = POTR_TYPE_TCP;
    service.dst_port = ports[0];
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");
    const potr_block_entry whole = {POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS};
    potr_context *receiver = nullptr;

    // [状態] - サービス全体を閉塞する一覧を渡して、期限による切断をしない受信役を開く。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, &whole, 1U,
                                         recordEvent, &receiver, nullptr));
    cplat_socket connection = CPLAT_INVALID_SOCKET;
    cplat_ipv4_endpoint endpoint = {};
    endpoint.port = cplat_hton16(ports[0]);

    // [状態確認] - cplat_ipv4_parse() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_ipv4_parse("127.0.0.1", &endpoint.address));

    // [状態確認] - cplat_socket_open() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_socket_open(CPLAT_SOCKET_TCP, &connection, nullptr));

    // Pre-Assert

    // Act
    // [手順] - 受信役へ接続し、受信役が接続を閉じるまで、最長で 10 秒待つ。
    const int connect_ret = cplat_socket_connect(connection, &endpoint, nullptr);
    const int readable_ret = cplat_socket_wait_readable(connection, cplat_timespan{10, 0}, nullptr);

    // Assert
    EXPECT_EQ(CPLAT_OK, connect_ret);  // [確認_正常系] - connect_ret が CPLAT_OK であること。
    EXPECT_EQ(CPLAT_OK, readable_ret); // [確認_正常系] - 接続の終わりが届き、readable_ret が CPLAT_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(receiver)); // [確認_正常系] - receiver を閉じる戻り値が POTR_OK であること。
    cplat_socket_close(connection);
}

// AC-15: 送信役を閉塞すると、未送信のメッセージと再送の控えを捨て、すぐに解除した後も送らないことの確認
// potr-req: id=POTR-SESSION-FUNC-020; uuid=87986e22-1b50-40a7-8c12-591aaafbab2c
TEST(porterBlockDiscardTest, blocked_sender_discards_unsent_and_retained_messages)
{
    // Arrange
    std::vector<uint16_t> ports;
    ASSERT_TRUE(allocateTestPorts(2U, ports)); // [状態確認] - allocateTestPorts() の戻り値が true であること。
    DatagramPeer peer;
    ASSERT_TRUE(peer.open(ports[0])); // [状態確認] - 受信役の代わりのソケットを開く戻り値が true であること。
    potr_global_config global = {};
    potr_service_def service = {};
    porter_test_init_global_time_settings(global);
    porter_test_init_service_time_settings(service);
    global.window_size = 16U;
    global.max_payload = 1376U;
    global.max_message_size = 8192U;
    global.send_queue_depth = 64U;
    service.service_id = 7504;
    service.type = POTR_TYPE_UNICAST;
    service.dst_port = ports[0];
    service.src_port = ports[1];
    service.pack_wait = porter_test_time_setting_ms(300U);
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");
    potr_context *sender = nullptr;

    // [状態] - メッセージをまとめるために 300 ミリ秒待つ、unicast の送信役を開く。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, nullptr,
                                         &sender, nullptr));

    // Pre-Assert

    // Act
    // [手順] - "first" を送り、届いた DATA の再送を求める。
    const int first_ret = sendText(sender, "first");
    const std::vector<uint8_t> first = peer.receiveData(10000);
    ASSERT_FALSE(first.empty()); // [状態確認] - "first" の DATA が届くこと。
    const bool first_nack = peer.sendNack(first);
    const std::vector<uint8_t> resent = peer.receiveData(10000);
    ASSERT_FALSE(resent.empty()); // [状態確認] - 閉塞の前の再送の要求では、DATA が届くこと。

    // [手順] - "queued" を登録し、送信を待っている間にサービス全体を閉塞して、すぐに解除する。
    const int queued_ret = potr_service_send(sender, POTR_PEER_NA, "queued", 6U, 0, nullptr);
    const int block_ret = potr_service_block(sender, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const int unblock_ret = potr_service_unblock(sender, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const std::vector<uint8_t> unsent = peer.receiveData(700); // [手順] - "queued" の DATA を 700 ミリ秒待つ。

    // [手順] - "first" の再送を改めて求め、DATA を 500 ミリ秒待つ。
    const bool second_nack = peer.sendNack(resent);
    const std::vector<uint8_t> retained = peer.receiveData(500);
    const int after_ret = sendText(sender, "after"); // [手順] - "after" を送る。
    const std::vector<uint8_t> after = peer.receiveData(10000);

    // Assert
    EXPECT_EQ(POTR_OK, first_ret);                  // [確認_正常系] - first_ret が POTR_OK であること。
    EXPECT_TRUE(first_nack);                        // [確認_正常系] - first_nack が true であること。
    EXPECT_EQ(POTR_OK, queued_ret);                 // [確認_正常系] - queued_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, block_ret);                  // [確認_正常系] - block_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, unblock_ret);                // [確認_正常系] - unblock_ret が POTR_OK であること。
    EXPECT_EQ(0U, unsent.size());                   // [確認_正常系] - "queued" の DATA が届かないこと。
    EXPECT_TRUE(second_nack);                       // [確認_正常系] - second_nack が true であること。
    EXPECT_EQ(0U, retained.size());                 // [確認_正常系] - "first" の DATA を再送しないこと。
    EXPECT_EQ(POTR_OK, after_ret);                  // [確認_正常系] - after_ret が POTR_OK であること。
    EXPECT_NE(0U, after.size());                    // [確認_正常系] - "after" の DATA が届くこと。
    EXPECT_EQ(POTR_OK, potr_service_close(sender)); // [確認_正常系] - sender を閉じる戻り値が POTR_OK であること。
}

// AC-15: 閉塞した UDP の送信役は、FIN を送った後は何も送らず、解除した後に PING を再開することの確認
// potr-req: id=POTR-SESSION-FUNC-020; uuid=87986e22-1b50-40a7-8c12-591aaafbab2c
TEST(porterBlockSilenceTest, blocked_udp_sender_sends_nothing_after_fin)
{
    // Arrange
    std::vector<uint16_t> ports;
    ASSERT_TRUE(allocateTestPorts(2U, ports)); // [状態確認] - allocateTestPorts() の戻り値が true であること。
    DatagramPeer peer;
    ASSERT_TRUE(peer.open(ports[0])); // [状態確認] - 受信役の代わりのソケットを開く戻り値が true であること。
    potr_global_config global = {};
    potr_service_def service = {};
    porter_test_init_global_time_settings(global);
    porter_test_init_service_time_settings(service);
    global.window_size = 16U;
    global.max_payload = 1376U;
    global.max_message_size = 8192U;
    global.send_queue_depth = 64U;
    global.udp_health_interval = porter_test_time_setting_ms(50U);
    global.udp_health_timeout = porter_test_time_setting_ms(10000U);
    service.service_id = 7505;
    service.type = POTR_TYPE_UNICAST;
    service.dst_port = ports[0];
    service.src_port = ports[1];
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");
    potr_context *sender = nullptr;

    // [状態] - 50 ミリ秒ごとに PING を送る、unicast の送信役を開く。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, nullptr,
                                         &sender, nullptr));

    // Pre-Assert

    // Act
    // [手順] - PING が届くまで待ってから、サービス全体を閉塞する。
    const std::vector<unsigned> before = peer.receiveFlags(10000, POTR_FLAG_PING);
    const int block_ret = potr_service_block(sender, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);

    // [手順] - FIN が届くまで読み、その後の PING の間隔の 10 回分だけ待つ。
    const std::vector<unsigned> closing = peer.receiveFlags(10000, POTR_FLAG_FIN);
    const std::vector<unsigned> blocked = peer.receiveFlags(500);

    // [手順] - 解除し、PING が届くまで待つ。
    const int unblock_ret = potr_service_unblock(sender, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const std::vector<unsigned> after = peer.receiveFlags(10000, POTR_FLAG_PING);

    // Assert
    ASSERT_FALSE(before.empty());                   // [確認_正常系] - 閉塞の前の受信が 0 件でないこと。
    EXPECT_NE(0U, before.back() & POTR_FLAG_PING);  // [確認_正常系] - 閉塞の前に PING が届くこと。
    EXPECT_EQ(POTR_OK, block_ret);                  // [確認_正常系] - block_ret が POTR_OK であること。
    ASSERT_FALSE(closing.empty());                  // [確認_正常系] - 閉塞した後の受信が 0 件でないこと。
    EXPECT_NE(0U, closing.back() & POTR_FLAG_FIN);  // [確認_正常系] - 閉塞したときに FIN が届くこと。
    EXPECT_EQ(0U, blocked.size());                  // [確認_正常系] - FIN の後に、1 個も届かないこと。
    EXPECT_EQ(POTR_OK, unblock_ret);                // [確認_正常系] - unblock_ret が POTR_OK であること。
    ASSERT_FALSE(after.empty());                    // [確認_正常系] - 解除した後の受信が 0 件でないこと。
    EXPECT_NE(0U, after.back() & POTR_FLAG_PING);   // [確認_正常系] - 解除した後に PING が届くこと。
    EXPECT_EQ(POTR_OK, potr_service_close(sender)); // [確認_正常系] - sender を閉じる戻り値が POTR_OK であること。
}

// AC-15: 監視を無効にした UDP の受信役でも、閉塞すると切断を通知し、解除した後に通信を再開することの確認
// potr-req: id=POTR-SESSION-FUNC-020; uuid=87986e22-1b50-40a7-8c12-591aaafbab2c
TEST(porterBlockSilenceTest, unmonitored_udp_receiver_reports_disconnection)
{
    // Arrange
    std::vector<uint16_t> ports;
    s_log.clear();                             // [状態] - 受信役の通知の記録を空にする。
    ASSERT_TRUE(allocateTestPorts(2U, ports)); // [状態確認] - allocateTestPorts() の戻り値が true であること。
    potr_global_config global = {};
    potr_service_def service = {};
    porter_test_init_global_time_settings(global);
    porter_test_init_service_time_settings(service);
    global.window_size = 16U;
    global.max_payload = 1376U;
    global.max_message_size = 8192U;
    global.send_queue_depth = 64U;
    service.service_id = 7506;
    service.type = POTR_TYPE_UNICAST;
    service.dst_port = ports[0];
    service.src_port = ports[1];
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");
    potr_context *receiver = nullptr;
    potr_context *sender = nullptr;

    // [状態] - 監視を無効にした受信役と送信役を開く。
    // [状態確認] - 受信役の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         recordEvent, &receiver, nullptr));

    // [状態確認] - 送信役の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, nullptr,
                                         &sender, nullptr));
    ASSERT_EQ(POTR_OK, sendText(sender, "first")); // [状態確認] - "first" を送る戻り値が POTR_OK であること。

    // [状態確認] - "first" の通知を待つ s_log.wait() の戻り値が true であること。
    ASSERT_TRUE(s_log.wait([] { return s_log.data.size() == 1U && s_log.connected == 1U; }));

    // Pre-Assert

    // Act
    // [手順] - 受信役でサービス全体を閉塞し、切断の通知を待つ。
    const int block_ret = potr_service_block(receiver, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const bool disconnected = s_log.wait([] { return s_log.disconnected == 1U; });

    // [手順] - 閉塞中に、送信役から "lost" を送り、受信役が捨て終えるまで 2 秒待つ。捨てたことは通知されないため、状態では待てない。
    const int lost_ret = sendText(sender, "lost");
    std::this_thread::sleep_for(std::chrono::seconds(2));

    // [手順] - 解除し、送信役から "after" を送る。
    const int unblock_ret = potr_service_unblock(receiver, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const int after_ret = sendText(sender, "after");
    const bool resumed = s_log.wait([] { return !s_log.data.empty() && s_log.data.back() == "after"; });
    std::vector<std::string> received;

    {
        std::lock_guard<std::mutex> lock(s_log.mutex);
        received = s_log.data;
    }

    // Assert
    EXPECT_EQ(POTR_OK, block_ret);   // [確認_正常系] - block_ret が POTR_OK であること。
    EXPECT_TRUE(disconnected);       // [確認_正常系] - disconnected が true であること。
    EXPECT_EQ(POTR_OK, unblock_ret); // [確認_正常系] - unblock_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, after_ret);   // [確認_正常系] - after_ret が POTR_OK であること。
    EXPECT_TRUE(resumed);            // [確認_正常系] - resumed が true であること。
    EXPECT_EQ(POTR_OK, lost_ret);    // [確認_正常系] - lost_ret が POTR_OK であること。

    // [確認_正常系] - 閉塞中に送った "lost" が、解除した後にも届かないこと。
    EXPECT_EQ(std::vector<std::string>({"first", "after"}), received);
    EXPECT_EQ(POTR_OK, potr_service_close(sender));   // [確認_正常系] - sender を閉じる戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(receiver)); // [確認_正常系] - receiver を閉じる戻り値が POTR_OK であること。
}

class porterBlockUnsupportedTest : public porterBlockTest
{
};

// AC-15: 使えない単位と種別では、閉塞、解除、一覧、接続の関数が POTR_ERR_UNSUPPORTED を返すことの確認
// potr-req: id=POTR-SERVICE-FUNC-023; uuid=8726a806-82d4-4825-b5f8-5e7a848988d0
TEST_P(porterBlockUnsupportedTest, unsupported_units_are_rejected)
{
    // Arrange
    // [サブ手順参照 名前=porterBlockTest.SetUp 回数=PARAM]
    const BlockParam &param = GetParam();

    // [状態] - param の種別と役割のサービスを開く。path_count が 1 なら、サービス全体と経路の単位に対応する種別である。
    const potr_block_peer peer = {2U, 0U, nullptr};
    const int expected = (param.path_count == 1) ? POTR_OK : POTR_ERR_UNSUPPORTED;
    size_t total = 9U;
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    if (param.type == POTR_TYPE_UNICAST_BIDIR_N1)
    {
        service.src_port = 0U;
        service.max_peers = 4;
        service.src_addr[0][0] = '\0';
    }

    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, param.role, 0U, nullptr, 0U, nullptr, 0U, recordEvent,
                                         &receiver, nullptr));

    // Pre-Assert

    // Act
    // [手順] - サービス全体と相手を指定した閉塞、サービス全体の一覧と解除、相手を指定した接続の関数を呼び出す。
    const int block_ret = potr_service_block(receiver, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    const int block_peer_ret = potr_service_block(receiver, &peer, POTR_BLOCK_ALL_PATHS);
    const int list_ret = potr_service_get_blocks(receiver, nullptr, 0U, &total);
    const int connect_ret = potr_peer_connect(receiver, &peer);
    const int unblock_ret = potr_service_unblock(receiver, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);

    // Assert
    EXPECT_EQ(expected, block_ret); // [確認_正常系 回数=PARAM] - block_ret が expected であること。

    // [確認_異常系 回数=PARAM] - block_peer_ret が POTR_ERR_UNSUPPORTED であること。
    EXPECT_EQ(POTR_ERR_UNSUPPORTED, block_peer_ret);
    EXPECT_EQ(expected, list_ret); // [確認_正常系 回数=PARAM] - list_ret が expected であること。

    // [確認_正常系 回数=PARAM] - 閉塞できる種別だけで、total が 1 であること。
    EXPECT_EQ((param.path_count == 1) ? 1U : 0U, total);

    // [確認_異常系 回数=PARAM] - connect_ret が POTR_ERR_UNSUPPORTED であること。
    EXPECT_EQ(POTR_ERR_UNSUPPORTED, connect_ret);
    EXPECT_EQ(expected, unblock_ret); // [確認_正常系 回数=PARAM] - unblock_ret が expected であること。
}
// [サブ手順参照 名前=porterBlockTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(types, porterBlockUnsupportedTest,
                         Values(BlockParam{"unicast", POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER, 1, 0, 0},
                                BlockParam{"unicast_raw", POTR_TYPE_UNICAST_RAW, POTR_ROLE_RECEIVER, 1, 0, 0},
                                BlockParam{"tcp", POTR_TYPE_TCP, POTR_ROLE_RECEIVER, 1, 0, 0},
                                BlockParam{"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_RECEIVER, 0, 0, 0},
                                BlockParam{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, POTR_ROLE_RECEIVER, 0, 0, 0},
                                BlockParam{"tcp_bidir", POTR_TYPE_TCP_BIDIR, POTR_ROLE_RECEIVER, 0, 0, 0}),
                         [](const TestParamInfo<BlockParam> &param_info)
                         { return std::string(param_info.param.name); });
