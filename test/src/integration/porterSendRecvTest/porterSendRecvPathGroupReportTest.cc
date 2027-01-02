/**
 *******************************************************************************
 *  @file           porterSendRecvPathGroupReportTest.cc
 *  @brief          実ソケットによる受信報告と優先グループの切り替えを検証します。
 *
 *******************************************************************************
 */
#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <cplat/crt/string.h>
#include <cplat/clock/timespan.h>
#include <cplat/net/socket.h>
#include <cplat/net/byteorder.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <vector>
#include <thread>

namespace
{
std::mutex report_test_mutex;
std::condition_variable report_test_condition;
std::vector<uint8_t> report_test_messages;

void report_test_receive(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    if (event == POTR_EVENT_DATA && size == 1U)
    {
        std::lock_guard<std::mutex> lock(report_test_mutex);
        report_test_messages.push_back(*static_cast<const uint8_t *>(data));
        report_test_condition.notify_all();
    }
}

class porterSendRecvPathGroupReportTest : public testing::Test
{
  protected:
    potr_context *sender = nullptr;
    potr_context *receiver = nullptr;
    cplat_socket observer = CPLAT_INVALID_SOCKET;
    std::vector<uint16_t> ports;
    std::vector<uint8_t> sent;

    // [サブ手順 名前=porterSendRecvPathGroupReportTest.SetUp]
    void SetUp() override
    {
        // [状態] - 送信元と宛先のポートを allocateTestPorts() で 2 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(2U, ports));

        // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterSendRecvPathGroupReportTest.TearDown]
    void TearDown() override
    {
        int close_ret = POTR_ERR_DISCONNECTED;

        if (sender != nullptr)
        {
            close_ret = potr_service_close(sender); // [手順] - 送信者を閉じる。

            // [状態確認] - 送信者を終了でき、戻り値が POTR_OK または POTR_ERR_DISCONNECTED であること。(届かない経路へ送った DATA を、受信者が受け取らないことがあるため)
            EXPECT_THAT(close_ret, testing::AnyOf(POTR_OK, POTR_ERR_DISCONNECTED));
        }

        if (receiver != nullptr)
        {
            EXPECT_EQ(POTR_OK, potr_service_close(receiver)); // [状態確認] - 受信者を終了できること。
        }

        if (close_ret == POTR_OK)
        {
            // [確認_正常系] - 経路の切り替え前後に送信に成功したマーカーが、全件順に届くこと。
            EXPECT_EQ(sent, report_test_messages);
        }

        if (observer != CPLAT_INVALID_SOCKET)
        {
            cplat_socket_close(observer);
        }
    }
    // [サブ手順終了]
};
} // namespace

// 受信者の報告により DATA が到達できる下位グループへ切り替わることの確認
// [サブ手順参照 名前=porterSendRecvPathGroupReportTest.SetUp]
TEST_F(porterSendRecvPathGroupReportTest, receiver_reports_select_reachable_group)
{
    // Arrange
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def source = {};
    porter_test_init_service_time_settings(source);
    potr_service_def destination = {};
    porter_test_init_service_time_settings(destination);
    cplat_ipv4_endpoint observer_address = {};
    global.window_size = 16;
    global.max_payload = 512;
    global.max_message_size = 8192;
    global.send_queue_depth = 16;
    global.udp_health_interval = porter_test_time_setting_ms(20U);
    global.udp_health_timeout = porter_test_time_setting_ms(10000U);
    source.service_id = 7134;
    source.type = POTR_TYPE_UNICAST;
    source.src_port = ports[0];
    source.dst_port = ports[1];
    source.max_peers = 4;
    source.path_group[0] = 1;
    source.path_group[1] = 3;
    cplat_strcpy(source.src_addr[0], sizeof(source.src_addr[0]), "127.0.0.1");
    cplat_strcpy(source.src_addr[1], sizeof(source.src_addr[1]), "127.0.0.2");
    cplat_strcpy(source.dst_addr[0], sizeof(source.dst_addr[0]), "127.0.0.1");
    cplat_strcpy(source.dst_addr[1], sizeof(source.dst_addr[1]), "127.0.0.2");
    destination = source;
    cplat_strcpy(destination.dst_addr[0], sizeof(destination.dst_addr[0]), "127.0.0.3");

    {
        std::lock_guard<std::mutex> lock(report_test_mutex);
        report_test_messages.clear();
    }

    // [状態] - 最優先経路は観測ソケットだけに届き、porter 受信者は下位経路だけで受信する。
    // [状態確認] - 観測アドレスを解決できること。
    ASSERT_EQ(CPLAT_OK, cplat_ipv4_parse("127.0.0.1", &observer_address.address));
    observer_address.port = cplat_hton16(source.dst_port);

    // [状態確認] - 最優先経路の観測ソケットを作成できること。
    ASSERT_EQ(CPLAT_OK, cplat_socket_open(CPLAT_SOCKET_UDP, &observer, nullptr));

    // [状態確認] - 最優先経路の宛先を観測できること。
    ASSERT_EQ(CPLAT_OK, cplat_socket_bind(observer, &observer_address, nullptr));

    // [状態確認] - 2 経路の受信者を起動できること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &destination, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         report_test_receive, &receiver, nullptr));

    // [状態確認] - 2 グループの送信者を起動できること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &source, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, nullptr,
                                         &sender, nullptr));
    bool delivered = false;
    bool switched = false;
    bool primary_received_data = false;
    int actual_ret = POTR_OK;

    /* 最優先経路の観測ソケットに届いているパケットを、届かなくなるまで、少なくとも 100 ミリ秒の間読み、
     * marker の DATA があったかを返す。 */
    const auto observe_primary = [this](uint8_t marker)
    {
        bool found = false;
        const auto observe_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
        while (std::chrono::steady_clock::now() < observe_until)
        {
            if (cplat_socket_wait_readable(observer, cplat_timespan{0, 10000000}, nullptr) == CPLAT_OK)
            {
                uint8_t wire[2048] = {};
                size_t received = 0;
                cplat_ipv4_endpoint from = {};

                if (cplat_socket_recvfrom(observer, wire, sizeof(wire), &from, &received, nullptr) == CPLAT_OK &&
                    received >= POTR_PACKET_HEADER_WIRE_SIZE + POTR_PAYLOAD_ELEM_HDR_SIZE + 1U)
                {
                    uint16_t flags;
                    std::memcpy(&flags, wire + 32, sizeof(flags));

                    if ((cplat_ntoh16(flags) & POTR_FLAG_DATA) != 0U &&
                        wire[POTR_PACKET_HEADER_WIRE_SIZE + POTR_PAYLOAD_ELEM_HDR_SIZE] == marker)
                    {
                        found = true;
                    }
                }
            }
        }

        return found;
    };

    /* 受信者に marker の DATA が届くまで、timeout まで待つ。 */
    const auto wait_delivered = [](uint8_t marker, std::chrono::milliseconds timeout)
    {
        std::unique_lock<std::mutex> lock(report_test_mutex);
        return report_test_condition.wait_for(lock, timeout,
                                              [marker]
                                              {
                                                  return std::find(report_test_messages.begin(),
                                                                   report_test_messages.end(),
                                                                   marker) != report_test_messages.end();
                                              });
    };
    const auto send_marker = [this](uint8_t marker)
    {
        const int result = potr_service_send(sender, POTR_PEER_NA, &marker, 1, POTR_SEND_BLOCKING, nullptr);
        if (result == POTR_OK)
        {
            sent.push_back(marker);
        }

        return result;
    };

    // Pre-Assert
    // Act
    for (int attempt = 0; attempt < 500 && !delivered; attempt++)
    {
        const uint8_t marker = 1;
        actual_ret = send_marker(marker);
        std::unique_lock<std::mutex> lock(report_test_mutex);
        delivered = report_test_condition.wait_for(lock, std::chrono::milliseconds(20),
                                                   [] { return !report_test_messages.empty(); });
    }

    // [手順] - 待機経路の PING と受信報告の往復後、下位経路で DATA が配信されるまで送る。
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (uint8_t marker = 2U; !switched && std::chrono::steady_clock::now() < deadline; marker++)
    {
        actual_ret = send_marker(marker);
        const bool lower_received = wait_delivered(marker, std::chrono::milliseconds(20));
        switched = !observe_primary(marker) && lower_received;
    }

    // [手順] - 番号を変えた DATA を、下位経路だけに届くまで送る。
    /* 上の繰り返しは 1 回に 100 ミリ秒以上かかるため、番号は 200 に達しない。 */
    const uint8_t confirmed_marker = 200U;

    // [手順] - 切り替え後の別 DATA が最優先経路へ複製されていないか観測する。
    actual_ret = send_marker(confirmed_marker);
    const bool confirmation_delivered = wait_delivered(confirmed_marker, std::chrono::seconds(10));
    primary_received_data = observe_primary(confirmed_marker);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);      // [確認_正常系] - 片方向の送信 API が成功すること。
    EXPECT_TRUE(delivered);              // [確認_正常系] - REPORT で到達可能とされた下位経路で DATA を配信すること。
    EXPECT_TRUE(switched);               // [確認_正常系] - DATA が下位経路だけに届く状態になること。
    EXPECT_TRUE(confirmation_delivered); // [確認_正常系] - 切り替え後の DATA を受信すること。
    EXPECT_FALSE(primary_received_data); // [確認_正常系] - 切り替え後は最優先グループへ DATA を送らないこと。
}
// [サブ手順参照 名前=porterSendRecvPathGroupReportTest.TearDown]
