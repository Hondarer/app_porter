#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
    #include <winsock2.h>
    #pragma comment(lib, "ws2_32.lib")
#elif defined(PLATFORM_LINUX)
    #include <sys/socket.h>
#endif /* PLATFORM_ */
#include <testfw.h>
#include <mock_cplat.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_stations.h>
#include <porter/protocol/packet.h>
#include <cplat/crt/string.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <future>
#include <mutex>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

/*
 * 接続する局 (kSender) が先に閉じ、待ち受ける局 (kReceiver) が FIN_ACK を返す。
 * 待ち受ける局に未読のデータが残った状態を、受信と送信の差し込みで必ず作る。
 */
namespace
{
/* 待ちの上限。成功する場合は、この時間を待たない。 */
constexpr std::chrono::seconds limit(20);

/* 接続する局が、閉じる前に送るメッセージの数。 */
constexpr uint32_t message_count = 20U;

/* 両端を開くサービスの番号。 */
constexpr int64_t service_number = 7342;

/* 待ち受ける局が送り続けるメッセージの大きさ [byte]。 */
constexpr size_t large_message_size = 1000U;

/** つなぐ経路の数と、待ち受ける局が送り続けるかの組です。 */
struct drain_case
{
    const char *name;
    int64_t paths;         /* 構造体の詰め物の警告を避けるため、整数の要素は 8 バイトで持つ。 */
    int64_t is_sending;    /* 閉じる間も、待ち受ける局が送り続けるか (1: 送り続ける)。 */
    int64_t flow_capacity; /* flow_control_capacity に指定する値 [byte]。 */
};

void PrintTo(const drain_case &, std::ostream *);
void PrintTo(const drain_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", paths: " << p.paths << ", is_sending: " << p.is_sending
        << ", flow_capacity: " << p.flow_capacity;
}

/** 片方の局の記録です。 */
struct station_state
{
    std::vector<cplat_socket> sockets; /* 接続のソケット (最初に読んだ順) */
    int64_t connected_paths = 0;       /* 接続した経路の数 */
    int64_t messages = 0;              /* 届いたメッセージの数 */
    int64_t is_disconnected = 0;       /* 切断が通知されたか */
    int64_t closed_sockets = 0;        /* 閉じた接続のソケットの数 */
};

/** 閉じる手順の進み方の記録です。 */
struct close_progress
{
    std::vector<cplat_socket> held_sockets; /* 接続する局の、受信を 1 回止めたソケット */
    int64_t is_closing = 0;                 /* 接続する局が閉じ始めたか */
    int64_t is_fin_sent = 0;                /* 接続する局が FIN を書いたか */
    int64_t frames_after_fin = 0;           /* 接続する局が FIN の後に書いた回数 */
    int64_t is_fin_ack_sent = 0;            /* 待ち受ける局が FIN_ACK を書いたか */
    int64_t leftover_bytes = 0;             /* 待ち受ける局が FIN_ACK の後に読んだ大きさ [byte] */
    int64_t reads_in_progress = 0;          /* 待ち受ける局の、2 本目の経路で進行中の受信の数 */
    int64_t is_sending = 0;                 /* 待ち受ける局が送り続けているか */
    int64_t finished_closes = 0;            /* 待ち受ける局が、実際に閉じ終えたソケットの数 */
    int64_t closed_too_early = 0;           /* 待ち受ける局が、相手より先に閉じたソケットの数 */
    int64_t holds_until_peer = 0;           /* 接続する局が閉じるのを、待ち受ける局が閉じるまで止めるか */
    int64_t is_hold_satisfied = 1;          /* 接続する局が閉じるのを止めた条件が、上限までに成り立ったか */
};

std::mutex s_mutex;
std::condition_variable s_changed;
station_state s_states[2];
close_progress s_progress;
station_tracker s_stations;

template <int Station> void record_event(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_PATH_CONNECTED)
    {
        s_states[Station].connected_paths++;
    }
    else if (event == POTR_EVENT_DATA)
    {
        s_states[Station].messages++;
    }
    else if (event == POTR_EVENT_DISCONNECTED)
    {
        s_states[Station].is_disconnected = 1;
    }

    s_changed.notify_all();
}

/* 接続のソケットを記録し、最初に記録した接続の場合に true を返す。呼び出し元は s_mutex を保持する。 */
bool note_socket_locked(station_state &state, cplat_socket sock)
{
    if (std::find(state.sockets.begin(), state.sockets.end(), sock) == state.sockets.end())
    {
        state.sockets.push_back(sock);
    }

    return state.sockets.front() == sock;
}

/*
 * FIN_ACK を返した待ち受ける局が、残りを読んだか、すべてのソケットを閉じ終えたかを返す。閉じ終えた後に進めるのは、
 * 接続のリセットが届いてから、接続する局に受信させるためである。呼び出し元は s_mutex を保持する。
 */
bool is_answer_settled_locked()
{
    return s_progress.leftover_bytes > 0 || s_progress.finished_closes == s_states[kReceiver].connected_paths;
}

/*
 * 接続する局の受信を止める場合に true を返す。FIN を送った後に、ソケットごとに 1 回だけ止める。
 * 待ち受ける局が送り続ける場合は、接続する局が FIN の後に何かを書くまで止めない。書く契機が、受信したデータの処理のためである。
 * 呼び出し元は s_mutex を保持する。
 */
bool holds_sender_locked(cplat_socket sock)
{
    std::vector<cplat_socket> &held = s_progress.held_sockets;

    if (s_progress.is_fin_sent == 0 || (s_progress.is_sending != 0 && s_progress.frames_after_fin == 0))
    {
        return false;
    }

    if (std::find(held.begin(), held.end(), sock) != held.end())
    {
        return false;
    }

    held.push_back(sock);

    return true;
}

/*
 * 読まずに CPLAT_ERR_WOULD_BLOCK を返す前に、受信の知らせがもう一度届く状態に戻す。
 * Windows では、受信の知らせが届いた後、受信の関数を呼び出すまで、次の知らせが届かない。データを取り出さない受信を
 * 呼び出すと、残っているデータの知らせがもう一度届く。
 * see: https://learn.microsoft.com/en-us/windows/win32/api/winsock2/nf-winsock2-wsaeventselect
 */
void restore_receive_notice(cplat_socket sock)
{
    char peeked = 0;

#if defined(PLATFORM_LINUX)
    (void)::recv(static_cast<int>(sock), &peeked, sizeof(peeked), MSG_PEEK | MSG_DONTWAIT);
#elif defined(PLATFORM_WINDOWS)
    /* WSAEventSelect() がソケットを非ブロッキングにしているため、データがなくても待たない。 */
    (void)::recv(static_cast<SOCKET>(sock), &peeked, static_cast<int>(sizeof(peeked)), MSG_PEEK);
#endif /* PLATFORM_ */
}

/*
 * TCP の受信を、待ち受ける局に未読のデータが必ず残る順序になるように止める。
 * - 送り続ける場合は、待ち受ける局が FIN を読んだ後、接続する局が FIN の後に何かを書くまで止める。
 * - 送り続けない 2 経路の場合は、待ち受ける局の 2 本目の経路を、もう片方の経路の FIN による切断の通知まで読ませない。
 *   FIN はすべての経路へ送られるため、2 本目の経路に FIN が未読のまま残る。
 * 接続する局は、FIN を送った後、FIN_ACK を読む前に、待ち受ける局が残りを読むか、すべてのソケットを閉じ終えるまで止める。
 * その後は、読まずに受信の待機へ戻す。接続がリセットされた場合に FIN_ACK を失うかは OS によって異なり、
 * Linux では受信済みの FIN_ACK を読めるため、待ち受ける局の閉じる順と、残りを読んだことも確かめる。
 */
int receive_stream(cplat_socket sock, void *buf, size_t size, size_t *received, cplat_error *detail)
{
    const int station = s_stations.station_of_socket(sock);
    uint16_t wire_flags = 0U;

    if (station < 0)
    {
        return delegate_real_cplat_socket_recv(sock, buf, size, received, detail);
    }

    bool is_second_path;

    {
        std::unique_lock<std::mutex> lock(s_mutex);

        is_second_path = !note_socket_locked(s_states[station], sock) && station == kReceiver;

        if (is_second_path && s_progress.is_closing != 0 && size == POTR_PACKET_VERSION_PREFIX_SIZE)
        {
            /* 受信スレッドがパケットの先頭を読む呼び出しだけを止める。閉じる前に残りを読む呼び出しは、大きさが異なる。 */
            (void)s_changed.wait_for(lock, limit, [] { return s_states[kReceiver].is_disconnected != 0; });
            restore_receive_notice(sock);
            *received = 0U;
            return CPLAT_ERR_WOULD_BLOCK;
        }

        if (station == kSender && size == POTR_PACKET_VERSION_PREFIX_SIZE && holds_sender_locked(sock))
        {
            (void)s_changed.wait_for(lock, limit, is_answer_settled_locked);
            restore_receive_notice(sock);
            *received = 0U;
            return CPLAT_ERR_WOULD_BLOCK;
        }

        if (is_second_path)
        {
            s_progress.reads_in_progress++;
        }
    }

    const int result = delegate_real_cplat_socket_recv(sock, buf, size, received, detail);

    if (is_second_path)
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        s_progress.reads_in_progress--;
        s_changed.notify_all();
    }

    if (result != CPLAT_OK)
    {
        return result;
    }

    std::unique_lock<std::mutex> lock(s_mutex);

    if (station == kReceiver && s_progress.is_fin_ack_sent != 0)
    {
        s_progress.leftover_bytes += static_cast<int64_t>(*received);
        s_changed.notify_all();
        return result;
    }

    /* パケットの種別は、パケットの先頭を読む呼び出しで分かる。 */
    if (size != POTR_PACKET_VERSION_PREFIX_SIZE || *received != size)
    {
        return result;
    }

    std::memcpy(&wire_flags, static_cast<const uint8_t *>(buf) + POTR_PKT_OFF_FLAGS, sizeof(wire_flags));
    const uint32_t flags = cplat_ntoh16(wire_flags);

    if (station == kReceiver && (flags & POTR_FLAG_FIN) != 0U && s_progress.is_sending != 0)
    {
        (void)s_changed.wait_for(lock, limit, [] { return s_progress.frames_after_fin > 0; });
    }

    return result;
}

/* 送る内容が、パケットの先頭から始まるかを返す。(途中まで書いたパケットの残りを、ヘッダーと取り違えないため) */
bool starts_with_header(const void *buf, size_t size)
{
    int64_t wire_service_id = 0;

    if (size < POTR_PACKET_HEADER_SIZE)
    {
        return false;
    }

    std::memcpy(&wire_service_id, buf, sizeof(wire_service_id));

    return static_cast<int64_t>(cplat_ntoh64(static_cast<uint64_t>(wire_service_id))) == service_number;
}

/* 書き込めた FIN と FIN_ACK、FIN の後の書き込みを記録する。 */
int send_stream(cplat_socket_watch *watch, const void *buf, size_t size, size_t *sent, cplat_error *detail)
{
    const int station = s_stations.station_of(watch);
    uint32_t seq = 0U;
    const uint32_t flags = starts_with_header(buf, size) ? packet_flags(buf, size, &seq) : 0U;
    const int result = delegate_real_cplat_socket_watch_send(watch, buf, size, sent, detail);

    if (result != CPLAT_OK)
    {
        return result;
    }

    std::lock_guard<std::mutex> lock(s_mutex);

    if (station == kSender && (flags & POTR_FLAG_FIN) != 0U)
    {
        s_progress.is_fin_sent = 1;
    }
    else if (station == kSender && s_progress.is_fin_sent != 0)
    {
        s_progress.frames_after_fin++;
    }
    else if (station == kReceiver && (flags & POTR_FLAG_FIN_ACK) != 0U)
    {
        s_progress.is_fin_ack_sent = 1;
    }

    s_changed.notify_all();

    return result;
}

/*
 * 接続のソケットを閉じる順を記録する。
 * 接続する局は、待ち受ける局に切断が通知され、送信が戻り、待ち受ける局が残りを読むまで閉じない。
 * holds_until_peer が 1 の場合は、待ち受ける局がすべてのソケットを閉じるまで閉じない。
 */
void close_socket(cplat_socket sock)
{
    const int station = s_stations.station_of_socket(sock);
    bool is_receiver_connection = false;

    if (station >= 0)
    {
        std::unique_lock<std::mutex> lock(s_mutex);
        station_state &state = s_states[station];
        const bool is_connection = std::find(state.sockets.begin(), state.sockets.end(), sock) != state.sockets.end();

        if (is_connection && station == kSender && s_progress.is_closing != 0)
        {
            const bool is_satisfied = s_changed.wait_for(lock, limit,
                                                         []
                                                         {
                                                             if (s_progress.holds_until_peer != 0)
                                                             {
                                                                 return s_states[kReceiver].closed_sockets ==
                                                                        s_states[kReceiver].connected_paths;
                                                             }

                                                             return s_states[kReceiver].is_disconnected != 0 &&
                                                                    s_progress.is_sending == 0 &&
                                                                    s_progress.leftover_bytes > 0;
                                                         });

            if (!is_satisfied)
            {
                s_progress.is_hold_satisfied = 0;
            }
        }

        if (is_connection)
        {
            /* 1 本の経路ごとに相手が先に閉じるため、閉じたソケットの数は、常に接続する局のほうが多い。 */
            if (station == kReceiver && s_states[kSender].closed_sockets <= state.closed_sockets)
            {
                s_progress.closed_too_early++;
            }

            is_receiver_connection = (station == kReceiver);
            state.closed_sockets++;
            s_changed.notify_all();
        }
    }

    delegate_real_cplat_socket_close(sock);

    if (is_receiver_connection)
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        s_progress.finished_closes++;
        s_changed.notify_all();
    }
}
} // namespace

/** tcp_bidir の両端を開き、全経路をつなぐ土台です。 */
class porterSendRecvFaultTestTcpDrainTest : public TestWithParam<drain_case>
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    station_handles handles; /* mock_cplat より先に破棄し、閉じる処理の間も mock を使えるようにする。 */

    // [サブ手順 名前=porterSendRecvFaultTestTcpDrainTest.SetUp]
    void SetUp() override
    {
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_states[kSender] = station_state{};
            s_states[kReceiver] = station_state{};
            s_progress = close_progress{};
        }

        // [状態] - ソケットを開いた局を記録するように、mock_cplat の既定動作を設定する。
        s_stations.install(mock_cplat);

        // [状態] - cplat_socket_recv() から、待ち受ける局に未読のデータが残る順に止めて、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_recv(_, _, _, _, _)).WillByDefault(receive_stream);

        // [状態] - cplat_socket_watch_send() から、書いたパケットの種別を記録して、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_send(_, _, _, _, _)).WillByDefault(send_stream);

        // [状態] - cplat_socket_close() から、閉じる順を記録し、実関数を呼び出して戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_close(_)).WillByDefault(close_socket);
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterSendRecvFaultTestTcpDrainTest.openAndExchange]
    void openAndExchange(uint32_t receiver_close_timeout_ms)
    {
        std::vector<uint16_t> ports;

        // [状態] - 待ち受けに使うポートを allocateTestPorts() で 1 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(1U, ports));

        // [状態] - 待ち受ける局を、tcp_close_timeout を receiver_close_timeout_ms にして tcp_bidir で開く。
        // [状態確認] - open_station() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, open_station(kReceiver, POTR_ROLE_RECEIVER, ports[0], receiver_close_timeout_ms,
                                        record_event<kReceiver>));

        // [状態] - 接続する局を、tcp_close_timeout を 60 秒にして tcp_bidir で開く。
        // [状態確認] - open_station() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, open_station(kSender, POTR_ROLE_SENDER, ports[0], 60000U, record_event<kSender>));

        {
            std::unique_lock<std::mutex> lock(s_mutex);
            const bool is_connected =
                s_changed.wait_for(lock, limit,
                                   []
                                   {
                                       return s_states[kSender].connected_paths == GetParam().paths &&
                                              s_states[kReceiver].connected_paths == GetParam().paths;
                                   });

            // [状態確認] - 両端で、全経路の接続が通知されること。
            ASSERT_TRUE(is_connected);
        }

        for (uint32_t number = 0U; number < message_count; ++number)
        {
            // [状態] - 接続する局から、待ち合わせありで 20 件送る。
            // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK, potr_service_send(handles.values[kSender], POTR_PEER_NA, &number, sizeof(number),
                                                 static_cast<int>(POTR_SEND_BLOCKING), nullptr));
        }

        std::unique_lock<std::mutex> lock(s_mutex);
        const bool is_received =
            s_changed.wait_for(lock, limit, [] { return s_states[kReceiver].messages == message_count; });

        // [状態確認] - 待ち受ける局に、20 件が届くこと。
        ASSERT_TRUE(is_received);
    }
    // [サブ手順終了]

    int open_station(int station, potr_role role, uint16_t port, uint32_t close_timeout_ms, potr_recv_fn callback)
    {
        const char *const addresses[] = {"127.0.0.1", "127.0.0.2"};
        potr_global_config global = {};
        potr_service_def service = {};

        porter_test_init_global_time_settings(global);
        global.window_size = 128U;
        global.max_payload = 1000U;
        global.max_message_size = 1000U;
        global.send_queue_depth = 256U;
        global.flow_control_capacity = static_cast<uint32_t>(GetParam().flow_capacity);
        global.tcp_health_interval = porter_test_time_setting_ms(100U);
        global.tcp_health_timeout = porter_test_time_setting_ms(60000U);
        global.tcp_close_timeout = porter_test_time_setting_ms(close_timeout_ms);
        porter_test_init_service_time_settings(service);
        service.service_id = service_number;
        service.type = POTR_TYPE_TCP_BIDIR;
        service.dst_port = port;

        for (int64_t path = 0; path < GetParam().paths; ++path)
        {
            cplat_strcpy(service.src_addr[path], sizeof(service.src_addr[path]), addresses[path]);
            cplat_strcpy(service.dst_addr[path], sizeof(service.dst_addr[path]), addresses[path]);
        }

        s_stations.set_opening(station);

        return potr_service_open(&global, &service, role, 0U, nullptr, 0U, nullptr, 0U, callback,
                                 &handles.values[station], nullptr);
    }

    /* GetParam() が送り続ける場合だけ、待ち受ける局から、送信が失敗するまで、待ち合わせありで送り続ける。 */
    std::future<void> start_sending()
    {
        if (GetParam().is_sending == 0)
        {
            return std::async(std::launch::deferred, [] {});
        }

        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_progress.is_sending = 1;
        }

        return std::async(std::launch::async,
                          [handle = handles.values[kReceiver]]
                          {
                              const std::vector<uint8_t> message(large_message_size, 'd');

                              while (potr_service_send(handle, POTR_PEER_NA, message.data(), message.size(),
                                                       static_cast<int>(POTR_SEND_BLOCKING), nullptr) == POTR_OK)
                              {
                              }

                              std::lock_guard<std::mutex> lock(s_mutex);
                              s_progress.is_sending = 0;
                              s_changed.notify_all();
                          });
    }

    /* 接続する局を閉じ、potr_service_close() の戻り値を返す。閉じるまでの記録を *progress に格納する。 */
    int close_sender(close_progress *progress)
    {
        {
            std::unique_lock<std::mutex> lock(s_mutex);
            s_progress.is_closing = 1;

            /* 止める条件を確かめ終えた受信が、後から FIN を読まないように、進行中の受信が終わるのを待つ。 */
            (void)s_changed.wait_for(lock, limit, [] { return s_progress.reads_in_progress == 0; });
        }

        const int result = handles.close(kSender);
        std::unique_lock<std::mutex> lock(s_mutex);

        /* 待ち受ける局は、相手が閉じたことを読んでから閉じるため、閉じ終えるまで待つ。 */
        (void)s_changed.wait_for(lock, limit, []
                                 { return s_states[kReceiver].closed_sockets == s_states[kReceiver].connected_paths; });
        *progress = s_progress;

        return result;
    }
};

// 未読のデータが残っている状態で FIN_ACK を返した局が、残りを読み、相手が閉じるまでソケットを閉じず、先に閉じた局の閉じる関数が成功を返すことの確認
// 切断の通知と、待ち合わせありの送信の結果は、相手が閉じるのを待たずに返ることも確かめる
// [サブ手順参照 名前=porterSendRecvFaultTestTcpDrainTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvFaultTestTcpDrainTest, answering_station_reads_until_peer_closes)
{
    // Arrange
    // [状態] - 待ち受ける局の tcp_close_timeout を 60 秒にして、両端を開き、データを送る。
    openAndExchange(60000U); // [サブ手順参照 名前=porterSendRecvFaultTestTcpDrainTest.openAndExchange 回数=PARAM]

    if (HasFatalFailure())
    {
        return;
    }

    close_progress progress;

    // Pre-Assert

    // Act
    std::future<void> sending = start_sending();    // [手順] - param が指定する場合は、待ち受ける局から送り続ける。
    const int actual_ret = close_sender(&progress); // [手順] - 接続する局を閉じる。
    (void)handles.close(kReceiver);                 // [手順] - 待ち受ける局を閉じ、送り続けるスレッドを終わらせる。
    sending.get();

    // Assert
    // [確認_正常系 回数=PARAM] - 待ち受ける局が、FIN_ACK の後に残りのデータを読んだこと。
    EXPECT_LT(0, progress.leftover_bytes);

    // [確認_正常系 回数=PARAM] - 待ち受ける局が、相手より先に閉じたソケットがないこと。
    EXPECT_EQ(0, progress.closed_too_early);

    // [確認_正常系 回数=PARAM] - 接続する局がソケットを閉じる前に、待ち受ける局の切断の通知と、送信の結果が返ったこと。
    EXPECT_EQ(1, progress.is_hold_satisfied);

    // [確認_正常系 回数=PARAM] - 接続する局の potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
}

// 相手が閉じない場合に、FIN_ACK を返した局が、tcp_close_timeout の経過でソケットを閉じることの確認
// [サブ手順参照 名前=porterSendRecvFaultTestTcpDrainTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvFaultTestTcpDrainTest, answering_station_stops_reading_at_timeout)
{
    // Arrange
    // [状態] - 待ち受ける局の tcp_close_timeout を 200 ミリ秒にして、両端を開き、データを送る。
    openAndExchange(200U); // [サブ手順参照 名前=porterSendRecvFaultTestTcpDrainTest.openAndExchange 回数=PARAM]

    if (HasFatalFailure())
    {
        return;
    }

    close_progress progress;

    {
        // [状態] - 接続する局が、待ち受ける局が先に閉じるまで、ソケットを閉じないようにする。
        std::lock_guard<std::mutex> lock(s_mutex);
        s_progress.holds_until_peer = 1;
    }

    // Pre-Assert

    // Act
    std::future<void> sending = start_sending(); // [手順] - param が指定する場合は、待ち受ける局から送り続ける。
    (void)close_sender(&progress);               // [手順] - 接続する局を閉じる。
    (void)handles.close(kReceiver);              // [手順] - 待ち受ける局を閉じ、送り続けるスレッドを終わらせる。
    sending.get();

    // Assert
    // [確認_異常系 回数=PARAM] - 接続する局がソケットを閉じる前に、待ち受ける局がすべてのソケットを閉じたこと。
    EXPECT_EQ(1, progress.is_hold_satisfied);

    // [確認_異常系 回数=PARAM] - 待ち受ける局が先に閉じたソケットの数が、経路の数と一致すること。
    EXPECT_EQ(GetParam().paths, progress.closed_too_early);
}

INSTANTIATE_TEST_SUITE_P(, porterSendRecvFaultTestTcpDrainTest,
                         Values(drain_case{"tcp_bidir_1path_sending", 1, 1, 65536},
                                drain_case{"tcp_bidir_2path_idle", 2, 0, 0}),
                         [](const TestParamInfo<drain_case> &param_info)
                         { return std::string(param_info.param.name); });
