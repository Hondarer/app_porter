#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_stations.h>
#include <porter/protocol/packet.h>
#include <cplat/crt/string.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>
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

namespace
{
/* 待ちの上限。成功する場合は、この時間を待たない。 */
constexpr std::chrono::seconds limit(20);

/* 両端がそれぞれ送るメッセージの数。 */
constexpr uint32_t message_count = 20U;

/** つなぐ経路の数です。 */
struct simultaneous_close_case
{
    const char *name;
    int64_t paths; /* 構造体の詰め物の警告を避けるため、8 バイトで持つ。 */
};

void PrintTo(const simultaneous_close_case &, std::ostream *);
void PrintTo(const simultaneous_close_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", paths: " << p.paths;
}

/** 片方の局の記録です。 */
struct station_state
{
    std::vector<uint32_t> numbers;                  /* 届いたメッセージの番号 */
    cplat_socket fin_socket = CPLAT_INVALID_SOCKET; /* 相手の FIN を先に読んだ経路のソケット */
    int64_t connected_paths = 0;                    /* 接続した経路の数 */
    int64_t is_acked = 0;                           /* fin_socket の経路で FIN_ACK を読んだか */
};

std::mutex s_mutex;
std::condition_variable s_changed;
station_state s_states[2];
station_tracker s_stations;

template <int Station> void record_event(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_PATH_CONNECTED)
    {
        s_states[Station].connected_paths++;
    }

    if (event == POTR_EVENT_DATA && size == sizeof(uint32_t))
    {
        uint32_t number = 0U;

        std::memcpy(&number, data, sizeof(number));
        s_states[Station].numbers.push_back(number);
    }

    s_changed.notify_all();
}

/*
 * TCP の受信を、必ず同時に閉じる順序になるように止める。
 * FIN を読んだ局を、もう片方の局も FIN を読むまで止める。どちらの局も、FIN を送って FIN_ACK を待つ状態で、相手の FIN を処理する。
 * FIN を先に読んだ経路が FIN_ACK を読むまで、同じ局のもう 1 つの経路の終了の手順を止める。
 */
int receive_stream(cplat_socket sock, void *buf, size_t size, size_t *received, cplat_error *detail)
{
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

    if ((flags & (POTR_FLAG_FIN | POTR_FLAG_FIN_ACK)) == 0U)
    {
        return result;
    }

    std::unique_lock<std::mutex> lock(s_mutex);
    station_state &state = s_states[station];

    if (state.fin_socket == CPLAT_INVALID_SOCKET && (flags & POTR_FLAG_FIN) != 0U)
    {
        state.fin_socket = sock;
        s_changed.notify_all();
        (void)s_changed.wait_for(lock, limit,
                                 []
                                 {
                                     return s_states[kSender].fin_socket != CPLAT_INVALID_SOCKET &&
                                            s_states[kReceiver].fin_socket != CPLAT_INVALID_SOCKET;
                                 });
    }
    else if (state.fin_socket != sock)
    {
        (void)s_changed.wait_for(lock, limit, [&state] { return state.is_acked != 0; });
    }
    else if ((flags & POTR_FLAG_FIN_ACK) != 0U)
    {
        state.is_acked = 1;
        s_changed.notify_all();
    }

    return result;
}
} // namespace

/** tcp_bidir の両端を開き、全経路をつなぐ土台です。 */
class porterSendRecvFaultTestTcpSimultaneousCloseTest : public TestWithParam<simultaneous_close_case>
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    station_handles handles; /* mock_cplat より先に破棄し、閉じる処理の間も mock を使えるようにする。 */

    // [サブ手順 名前=porterSendRecvFaultTestTcpSimultaneousCloseTest.SetUp]
    void SetUp() override
    {
        std::vector<uint16_t> ports;

        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_states[kSender] = station_state{};
            s_states[kReceiver] = station_state{};
        }

        // [状態] - ソケットを開いた局を記録するように、mock_cplat の既定動作を設定する。
        s_stations.install(mock_cplat);

        // [状態] - cplat_socket_recv() から、FIN と FIN_ACK を読んだ時点で止めた後に、実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_recv(_, _, _, _, _)).WillByDefault(receive_stream);

        // [状態] - 待ち受けに使うポートを allocateTestPorts() で 1 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(1U, ports));

        // [状態] - 待ち受ける局を tcp_bidir で開く。
        // [状態確認] - open_station() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, open_station(kReceiver, POTR_ROLE_RECEIVER, ports[0], record_event<kReceiver>));

        // [状態] - 接続する局を tcp_bidir で開く。
        // [状態確認] - open_station() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, open_station(kSender, POTR_ROLE_SENDER, ports[0], record_event<kSender>));

        std::unique_lock<std::mutex> lock(s_mutex);
        const bool is_connected = s_changed.wait_for(lock, limit,
                                                     []
                                                     {
                                                         return s_states[kSender].connected_paths == GetParam().paths &&
                                                                s_states[kReceiver].connected_paths == GetParam().paths;
                                                     });

        // [状態確認] - 両端で、全経路の接続が通知されること。
        ASSERT_TRUE(is_connected);
    }
    // [サブ手順終了]

    int open_station(int station, potr_role role, uint16_t port, potr_recv_fn callback)
    {
        const char *const addresses[] = {"127.0.0.1", "127.0.0.2"};
        potr_global_config global = {};
        potr_service_def service = {};

        porter_test_init_global_time_settings(global);
        global.window_size = 16U;
        global.max_payload = 1000U;
        global.max_message_size = 1000U;
        global.send_queue_depth = 64U;
        global.tcp_health_interval = porter_test_time_setting_ms(100U);
        global.tcp_health_timeout = porter_test_time_setting_ms(60000U);
        global.tcp_close_timeout = porter_test_time_setting_ms(60000U);
        porter_test_init_service_time_settings(service);
        service.service_id = 7341;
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

    /* station から、番号 0 から message_count 個のメッセージを、待ち合わせありで送る。すべて成功した場合に true を返す。 */
    bool send_all(int station)
    {
        for (uint32_t number = 0U; number < message_count; ++number)
        {
            if (potr_service_send(handles.values[station], POTR_PEER_NA, &number, sizeof(number),
                                  static_cast<int>(POTR_SEND_BLOCKING), nullptr) != POTR_OK)
            {
                return false;
            }
        }

        return true;
    }
};

// 両端が送ったデータがすべて届いた後に、両端を同時に閉じると、両端の閉じる関数が、互いに相手が閉じるのを待たずに成功を返すことの確認
// [サブ手順参照 名前=porterSendRecvFaultTestTcpSimultaneousCloseTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvFaultTestTcpSimultaneousCloseTest, both_ends_confirm_delivery)
{
    // Arrange
    std::vector<uint32_t> expected;

    for (uint32_t number = 0U; number < message_count; ++number)
    {
        expected.push_back(number);
    }

    // [状態] - 両端から 20 件ずつ送る。
    ASSERT_TRUE(send_all(kSender));   // [状態確認] - 接続する局の send_all() の戻り値が true であること。
    ASSERT_TRUE(send_all(kReceiver)); // [状態確認] - 待ち受ける局の send_all() の戻り値が true であること。

    {
        std::unique_lock<std::mutex> lock(s_mutex);
        (void)s_changed.wait_for(
            lock, limit,
            [&expected] { return s_states[kSender].numbers == expected && s_states[kReceiver].numbers == expected; });
        ASSERT_EQ(expected, s_states[kSender].numbers);   // [状態確認] - 接続する局に 20 件が順に届いていること。
        ASSERT_EQ(expected, s_states[kReceiver].numbers); // [状態確認] - 待ち受ける局に 20 件が順に届いていること。
    }

    // Pre-Assert

    // Act
    // [手順] - 両端を、別のスレッドから同時に閉じる。
    std::future<int> receiver_close = std::async(std::launch::async, [this] { return handles.close(kReceiver); });
    std::future<int> sender_close = std::async(std::launch::async, [this] { return handles.close(kSender); });
    const std::future_status sender_status = sender_close.wait_for(limit);
    const std::future_status receiver_status = receiver_close.wait_for(limit);
    const int sender_ret = sender_close.get();
    const int receiver_ret = receiver_close.get();

    // Assert
    std::lock_guard<std::mutex> lock(s_mutex);

    // [確認_正常系 回数=PARAM] - 接続する局が、相手の FIN を読んだこと。(同時に閉じたことの確認)
    EXPECT_NE(CPLAT_INVALID_SOCKET, s_states[kSender].fin_socket);

    // [確認_正常系 回数=PARAM] - 待ち受ける局が、相手の FIN を読んだこと。(同時に閉じたことの確認)
    EXPECT_NE(CPLAT_INVALID_SOCKET, s_states[kReceiver].fin_socket);

    // [確認_正常系 回数=PARAM] - 接続する局が、FIN を処理した経路で FIN_ACK も読んだこと。
    EXPECT_EQ(1, s_states[kSender].is_acked);

    // [確認_正常系 回数=PARAM] - 待ち受ける局が、FIN を処理した経路で FIN_ACK も読んだこと。
    EXPECT_EQ(1, s_states[kReceiver].is_acked);

    // [確認_正常系 回数=PARAM] - 接続する局が、tcp_close_timeout の 60 秒より前に閉じ終えること。(互いに相手が閉じるのを待たないことの確認)
    EXPECT_EQ(std::future_status::ready, sender_status);

    // [確認_正常系 回数=PARAM] - 待ち受ける局が、tcp_close_timeout の 60 秒より前に閉じ終えること。(互いに相手が閉じるのを待たないことの確認)
    EXPECT_EQ(std::future_status::ready, receiver_status);

    EXPECT_EQ(POTR_OK, sender_ret);   // [確認_正常系 回数=PARAM] - 接続する局の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, receiver_ret); // [確認_正常系 回数=PARAM] - 待ち受ける局の戻り値が POTR_OK であること。
}

INSTANTIATE_TEST_SUITE_P(, porterSendRecvFaultTestTcpSimultaneousCloseTest,
                         Values(simultaneous_close_case{"tcp_bidir_1path", 1},
                                simultaneous_close_case{"tcp_bidir_2path", 2}),
                         [](const TestParamInfo<simultaneous_close_case> &param_info)
                         { return std::string(param_info.param.name); });
