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
#include <atomic>
#include <chrono>
#include <cstring>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

namespace
{
using bytes = std::vector<uint8_t>;

constexpr int64_t close_service_id = 7311;
constexpr size_t close_message_size = 1000U;

/* close が戻らないと判断するまでの時間 [s]。成功の判定では、この時間を待たない。 */
constexpr int close_hang_seconds = 20;

struct close_case
{
    const char *name;
    potr_type type;
    int paths;
};

void PrintTo(const close_case &, std::ostream *);
void PrintTo(const close_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", paths: " << p.paths;
}

/*
 * close とその前後の送信のスレッドが使う値。close が戻らない場合はスレッドを切り離すため、共有して寿命を保つ。
 * 準備の失敗などで試験が close を始めなかったサービスは、破棄の時点で閉じる。
 */
struct close_state
{
    potr_context *handle = nullptr;
    std::promise<int> closed;
    std::atomic<int> accepted{0};
    std::atomic<int> close_started{0};

    close_state() = default;
    close_state(const close_state &) = delete;
    close_state &operator=(const close_state &) = delete;

    ~close_state()
    {
        if (handle != nullptr && close_started.load() == 0)
        {
            (void)potr_service_close(handle);
        }
    }
};

/*
 * 受信役 (TCP の待ち受け側) を演じる相手。porter の受信側と異なり、読むかどうかと、PING を送る時点を試験が決める。
 * 経路 i は 127.0.0.(i+1) で待ち受ける。
 */
class close_peer
{
  public:
    explicit close_peer(uint16_t port) : port_{port} {}

    close_peer(const close_peer &) = delete;
    close_peer &operator=(const close_peer &) = delete;

    ~close_peer()
    {
        stop();
    }

    /* 経路 path で待ち受けを始める。 */
    bool start_listening(int path)
    {
        cplat_ipv4_endpoint endpoint = {};
        const std::string address = "127.0.0." + std::to_string(path + 1);

        endpoint.port = cplat_hton16(port_[0]);
        return cplat_ipv4_parse(address.c_str(), &endpoint.address) == CPLAT_OK &&
               cplat_socket_open(CPLAT_SOCKET_TCP, &listener_[path], nullptr) == CPLAT_OK &&
               cplat_socket_set_reuse_address(listener_[path], 1, nullptr) == CPLAT_OK &&
               cplat_socket_bind(listener_[path], &endpoint, nullptr) == CPLAT_OK &&
               cplat_socket_listen(listener_[path], 1, nullptr) == CPLAT_OK;
    }

    /* 経路 path の接続を受け付け、送信側が最初に書く PING が届くまで待つ。 */
    bool accept_connection(int path)
    {
        return cplat_socket_wait_readable(listener_[path], cplat_timespan{10, 0}, nullptr) == CPLAT_OK &&
               cplat_socket_accept(listener_[path], nullptr, &conn_[path], nullptr) == CPLAT_OK &&
               cplat_socket_wait_readable(conn_[path], cplat_timespan{10, 0}, nullptr) == CPLAT_OK;
    }

    /* 全経路が正常であることを載せた PING を、経路 path へ書く。 */
    bool send_ping(int path)
    {
        return send_frame(path, POTR_FLAG_PING, nullptr, bytes(POTR_MAX_PATH, POTR_PING_STATE_NORMAL));
    }

    /* 送出上限を使わない受信側として、「上限なし」の通知を経路 path へ書く。通知がない間、送信側は初期の幅で送信を止める。 */
    bool send_unlimited(int path)
    {
        bytes payload(POTR_FLOW_CONTROL_PAYLOAD_SIZE, 0);
        payload[POTR_FLOW_CTRL_OFF_STATE] = POTR_FLOW_CONTROL_STATE_UNLIMITED;
        return send_frame(path, POTR_FLAG_FLOW_CONTROL, nullptr, payload);
    }

    /* 経路 path を読み続け、読むたびに PING を書き、FIN へ FIN_ACK を返すスレッドを始める。 */
    void start_reading(int path)
    {
        readers_.emplace_back(&close_peer::read_loop, this, path);
    }

    /* 読むスレッドを終え、接続と待ち受けを閉じる。相手の書き込みの待機も解ける。 */
    void stop()
    {
        stopping_.store(1);
        for (cplat_socket conn : conn_)
        {
            if (conn != CPLAT_INVALID_SOCKET)
            {
                cplat_socket_shutdown(conn);
            }
        }
        for (std::thread &reader : readers_)
        {
            reader.join();
        }
        readers_.clear();
        for (cplat_socket *sock : {&conn_[0], &conn_[1], &listener_[0], &listener_[1]})
        {
            if (*sock != CPLAT_INVALID_SOCKET)
            {
                cplat_socket_close(*sock);
                *sock = CPLAT_INVALID_SOCKET;
            }
        }
    }

  private:
    bool send_frame(int path, uint16_t flags, const uint8_t *ack_num, const bytes &payload)
    {
        bytes frame(POTR_PACKET_HEADER_SIZE, 0);
        const uint32_t version = cplat_hton32(POTR_PROTOCOL_VERSION);
        const uint32_t session = cplat_hton32(77U);
        const uint16_t wire_flags = cplat_hton16(flags);
        const uint16_t wire_size = cplat_hton16(static_cast<uint16_t>(payload.size()));

        frame[POTR_PKT_OFF_SERVICE_ID + 6U] = static_cast<uint8_t>(close_service_id >> 8);
        frame[POTR_PKT_OFF_SERVICE_ID + 7U] = static_cast<uint8_t>(close_service_id & 0xFF);
        memcpy(&frame[POTR_PKT_OFF_SESSION_ID], &session, sizeof(session));
        memcpy(&frame[POTR_PKT_OFF_FLAGS], &wire_flags, sizeof(wire_flags));
        memcpy(&frame[POTR_PKT_OFF_PAYLOAD_SIZE], &wire_size, sizeof(wire_size));
        memcpy(&frame[POTR_PKT_OFF_PROTOCOL_VERSION], &version, sizeof(version));
        if (ack_num != nullptr)
        {
            memcpy(&frame[POTR_PKT_OFF_ACK_NUM], ack_num, POTR_PKT_SIZE_ACK_NUM);
        }
        frame.insert(frame.end(), payload.begin(), payload.end());
        return cplat_socket_send_all(conn_[path], frame.data(), frame.size(), nullptr) == CPLAT_OK;
    }

    void read_loop(int path)
    {
        bytes chunk(65536);
        bytes pending;

        while (stopping_.load() == 0)
        {
            size_t received = 0U;
            size_t offset = 0U;

            if (cplat_socket_wait_readable(conn_[path], cplat_timespan{0, 1000000}, nullptr) == CPLAT_OK)
            {
                if (cplat_socket_recv(conn_[path], chunk.data(), chunk.size(), &received, nullptr) != CPLAT_OK ||
                    received == 0U)
                {
                    return;
                }
                pending.insert(pending.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(received));
            }

            while (pending.size() - offset >= POTR_PACKET_HEADER_SIZE)
            {
                const uint8_t *frame = pending.data() + offset;
                uint16_t flags;
                uint16_t payload_size;

                memcpy(&flags, frame + POTR_PKT_OFF_FLAGS, sizeof(flags));
                memcpy(&payload_size, frame + POTR_PKT_OFF_PAYLOAD_SIZE, sizeof(payload_size));
                const size_t frame_size = POTR_PACKET_HEADER_SIZE + cplat_ntoh16(payload_size);
                if (pending.size() - offset < frame_size)
                {
                    break;
                }
                if ((cplat_ntoh16(flags) & POTR_FLAG_FIN) != 0U &&
                    !send_frame(path, POTR_FLAG_FIN_ACK, frame + POTR_PKT_OFF_ACK_NUM, bytes()))
                {
                    return;
                }
                offset += frame_size;
            }
            pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(offset));

            if (!send_ping(path))
            {
                return;
            }
        }
    }

    /* uint16_t のメンバーは構造体の詰め物の警告になるため、配列で持つ (要素は 1 個)。 */
    std::vector<uint16_t> port_;
    cplat_socket listener_[2] = {CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET};
    cplat_socket conn_[2] = {CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET};
    std::vector<std::thread> readers_;
    std::atomic<int64_t> stopping_{0}; /* 構造体の詰め物の警告を避けるため、8 バイトで持つ (1: 終了の要求あり)。 */
};

void ignore_event(int64_t, potr_peer_id, potr_event, const void *, size_t) {}

/* 条件が成り立つまで、間を置いて確かめる。成り立たないまま 10 秒たった場合は false を返す。 */
bool poll_until(const std::function<bool()> &condition)
{
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);

    while (!condition())
    {
        if (std::chrono::steady_clock::now() >= limit)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

int send_message(potr_context *handle, int flags)
{
    static const bytes message(close_message_size, 's');
    return potr_service_send(handle, POTR_PEER_NA, message.data(), message.size(), flags, nullptr);
}

/* 受け付けられなくなるまで送信を続ける。キューの満杯の間は、送り直す。 */
void send_until_closed(const std::shared_ptr<close_state> &state, int flags)
{
    int send_ret = POTR_OK;

    while (send_ret == POTR_OK || send_ret == POTR_ERR_FULL)
    {
        send_ret = send_message(state->handle, flags);
        if (send_ret == POTR_OK)
        {
            state->accepted.fetch_add(1);
        }
    }
}

/* 送信役を開き、相手と全経路をつないで、送信できる状態にする。 */
bool open_connected_sender(const close_case &param, uint16_t port, uint32_t close_timeout_ms, close_peer &peer,
                           potr_context **handle)
{
    potr_global_config global = {};
    potr_service_def service = {};
    potr_recv_fn callback = nullptr;

    porter_test_init_global_time_settings(global);
    global.window_size = 16U;
    global.max_payload = 1400U;
    global.max_message_size = 65535U;
    global.send_queue_depth = 64U;
    global.tcp_close_timeout = porter_test_time_setting_ms(close_timeout_ms);
    porter_test_init_service_time_settings(service);
    service.service_id = close_service_id;
    service.type = param.type;
    service.dst_port = port;
    /* 経路 1 の待ち受けは経路 0 の接続の後に始めるため、それまでの接続の失敗を短い間隔でやり直す。 */
    service.connect_timeout = porter_test_time_setting_ms(200U);
    service.reconnect_interval = porter_test_time_setting_ms(10U);
    for (int i = 0; i < param.paths; ++i)
    {
        const std::string address = "127.0.0." + std::to_string(i + 1);
        cplat_strcpy(service.src_addr[i], sizeof(service.src_addr[i]), "127.0.0.1");
        cplat_strcpy(service.dst_addr[i], sizeof(service.dst_addr[i]), address.c_str());
    }
    if (param.type == POTR_TYPE_TCP_BIDIR)
    {
        callback = ignore_event;
    }

    if (!peer.start_listening(0) ||
        potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, callback, handle, nullptr) != POTR_OK ||
        !peer.accept_connection(0))
    {
        return false;
    }
    for (int i = 1; i < param.paths; ++i)
    {
        if (!peer.start_listening(i) || !peer.accept_connection(i))
        {
            return false;
        }
    }
    if (!peer.send_unlimited(0))
    {
        return false;
    }
    for (int i = 0; i < param.paths; ++i)
    {
        if (!peer.send_ping(i))
        {
            return false;
        }
    }
    return poll_until([handle] { return send_message(*handle, 0) == POTR_OK; });
}

/*
 * 別のスレッドで閉じ、戻り値を *ret に格納して true を返す。
 * 時間内に戻らない場合は、相手の接続を切って待機を解き、それでも戻らなければスレッドを切り離して false を返す。
 */
bool close_or_give_up(const std::shared_ptr<close_state> &state, close_peer &peer, int *ret)
{
    std::future<int> closed = state->closed.get_future();
    state->close_started.store(1);
    std::thread closer([state] { state->closed.set_value(potr_service_close(state->handle)); });
    const bool in_time = closed.wait_for(std::chrono::seconds(close_hang_seconds)) == std::future_status::ready;

    if (!in_time)
    {
        peer.stop();
        if (closed.wait_for(std::chrono::seconds(5)) != std::future_status::ready)
        {
            closer.detach();
            return false;
        }
    }
    closer.join();
    *ret = closed.get();
    return in_time;
}
} // namespace

class porterSendRecvTcpCloseTest : public TestWithParam<close_case>
{
  protected:
    // 払い出したポート (要素は 1 個)。uint16_t のメンバーは構造体の詰め物の警告になるため、配列で持つ。
    std::vector<uint16_t> test_ports;

    // [サブ手順 名前=porterSendRecvTcpCloseTest.SetUp]
    void SetUp() override
    {
        // [状態] - 待ち受けに使うポートを allocateTestPorts() で 1 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(1U, test_ports));
    }
    // [サブ手順終了]
};

// 相手が読まずに PING だけを送る接続を閉じると、期限で戻り、期限の超過を返すことの確認
// [サブ手順参照 名前=porterSendRecvTcpCloseTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvTcpCloseTest, close_returns_timeout_when_peer_does_not_read)
{
    // Arrange
    const close_case param = GetParam();
    auto state = std::make_shared<close_state>();
    close_peer peer(test_ports[0]);
    // [状態] - close の期限を 500 [ms] にした送信役を開き、読まない相手と全経路をつなぐ。
    // [状態確認] - open_connected_sender() の戻り値が true であること。
    ASSERT_TRUE(open_connected_sender(param, test_ports[0], 500U, peer, &state->handle));
    auto full_since = std::chrono::steady_clock::now();
    // [状態] - 相手の受信バッファーが埋まり、送信スレッドが書き込みの待機に入るまで送信する。
    // [状態確認] - 送信キューの満杯が 100 [ms] 続くまで待つ poll_until() の戻り値が true であること。
    ASSERT_TRUE(poll_until(
        [&]
        {
            int send_ret = send_message(state->handle, 0);
            while (send_ret == POTR_OK)
            {
                full_since = std::chrono::steady_clock::now();
                send_ret = send_message(state->handle, 0);
            }
            return send_ret == POTR_ERR_FULL &&
                   std::chrono::steady_clock::now() - full_since > std::chrono::milliseconds(100);
        }));
    for (int i = 0; i < param.paths; ++i)
    {
        // [状態] - 書き込みの待機中の送信役へ、全経路から PING を送る。
        // [状態確認] - peer.send_ping() の戻り値が true であること。
        ASSERT_TRUE(peer.send_ping(i));
    }
    /* 受信スレッドが PING を処理する時間を置く。処理の前に閉じ始めた場合も、期待する結果は変わらない。 */
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    int actual_ret = POTR_ERR_UNKNOWN;

    // Pre-Assert

    // Act
    const bool actual_in_time =
        close_or_give_up(state, peer, &actual_ret); // [手順] - 書き込みの待機中の送信役を閉じる。

    // Assert
    // [確認_異常系 回数=PARAM] - close_or_give_up() の戻り値が true であること。(potr_service_close() が時間内に戻ったことの確認)
    EXPECT_TRUE(actual_in_time);
    // [確認_異常系 回数=PARAM] - potr_service_close() の戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, actual_ret);
}

// 相手が PING を送り続ける接続で、送信しながら閉じることを繰り返しても、毎回、成功して戻ることの確認
// [サブ手順参照 名前=porterSendRecvTcpCloseTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvTcpCloseTest, close_while_sending_returns_every_time)
{
    // Arrange
    const close_case param = GetParam();
    constexpr int repeat = 10;      // [状態] - 閉じる回数を 10 回とする。
    constexpr int sender_count = 4; // [状態] - 送信するスレッドを 4 個 (待ち合わせありとなしの半分ずつ) とする。
    int returned = 0;
    int succeeded = 0;

    // Pre-Assert

    // Act
    for (int n = 0; n < repeat; ++n)
    {
        auto state = std::make_shared<close_state>();
        close_peer peer(test_ports[0]);
        std::vector<std::thread> senders;
        int ret = POTR_ERR_UNKNOWN;

        // [手順] - 送信役を開き、読みながら PING を送り続ける相手とつなぐ。
        const bool connected = open_connected_sender(param, test_ports[0], 10000U, peer, &state->handle);
        ASSERT_TRUE(connected); // [状態確認] - open_connected_sender() の戻り値が true であること。
        for (int i = 0; i < param.paths; ++i)
        {
            peer.start_reading(i);
        }
        for (int i = 0; i < sender_count; ++i)
        {
            const int flags = (i % 2 == 0) ? static_cast<int>(POTR_SEND_BLOCKING) : 0;
            senders.emplace_back(send_until_closed, state, flags);
        }
        const bool sending = poll_until([&state] { return state->accepted.load() >= 200; });

        // [手順] - 送信を続けている間に、送信役を閉じる。
        const bool in_time = close_or_give_up(state, peer, &ret);
        for (std::thread &sender : senders)
        {
            if (in_time)
            {
                sender.join();
            }
            else
            {
                sender.detach();
            }
        }
        ASSERT_TRUE(sending); // [状態確認] - 200 件の送信を受け付けるまで待つ poll_until() の戻り値が true であること。
        if (!in_time)
        {
            break;
        }
        returned++;
        if (ret == POTR_OK)
        {
            succeeded++;
        }
    }

    // Assert
    // [確認_正常系 回数=PARAM] - returned が repeat と一致すること。(potr_service_close() が毎回、時間内に戻ったことの確認)
    EXPECT_EQ(repeat, returned);
    // [確認_正常系 回数=PARAM] - succeeded が repeat と一致すること。(potr_service_close() の戻り値が毎回 POTR_OK であったことの確認)
    EXPECT_EQ(repeat, succeeded);
}

INSTANTIATE_TEST_SUITE_P(, porterSendRecvTcpCloseTest,
                         Values(close_case{"tcp_1path", POTR_TYPE_TCP, 1}, close_case{"tcp_2path", POTR_TYPE_TCP, 2},
                                close_case{"tcp_bidir_1path", POTR_TYPE_TCP_BIDIR, 1},
                                close_case{"tcp_bidir_2path", POTR_TYPE_TCP_BIDIR, 2}),
                         [](const TestParamInfo<close_case> &param_info)
                         { return std::string(param_info.param.name); });
