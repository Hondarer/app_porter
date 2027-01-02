#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter_test_udp_relay.h>
#include <porter/protocol/packet.h>
#include <cplat/crt/string.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{

constexpr int kMessageCount = 10;
constexpr int kLostMessage = 3;

/* 1 局が受けた通知。 */
struct station_events
{
    std::vector<int> received;
    int64_t connected = 0;
    int64_t disconnected = 0;
};

std::mutex s_mutex;
std::condition_variable s_changed;
station_events s_sender_events;
station_events s_receiver_events;

void record_event(station_events &events, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_DATA && size == 1U)
    {
        events.received.push_back(*static_cast<const uint8_t *>(data));
    }
    else if (event == POTR_EVENT_CONNECTED)
    {
        events.connected++;
    }
    else if (event == POTR_EVENT_DISCONNECTED)
    {
        events.disconnected++;
    }

    s_changed.notify_all();
}

void sender_callback(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    record_event(s_sender_events, event, data, size);
}

void receiver_callback(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    record_event(s_receiver_events, event, data, size);
}

bool wait_for(const std::function<bool()> &condition)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::seconds(10), condition);
}

/** DATA を失わせる向きの組です。 */
struct BidirLossParam
{
    const char *name;
    potr_role role;
    int lost_direction;
};

void PrintTo(const BidirLossParam &, std::ostream *);
void PrintTo(const BidirLossParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", role: " << static_cast<int>(p.role) << ", lost_direction: " << p.lost_direction;
}

} // namespace

class porterSendRecvBidirLossTest : public TestWithParam<BidirLossParam>
{
};

// unicast_bidir で、どちらの役割の局が送った DATA が失われても、再送により順序どおりにすべて届くことの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_P(porterSendRecvBidirLossTest, lost_data_is_retransmitted_by_either_role)
{
    // Arrange
    const BidirLossParam &param = GetParam();
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def sender_service = {};
    porter_test_init_service_time_settings(sender_service);
    potr_context *sender = nullptr;
    potr_context *receiver = nullptr;
    std::vector<uint16_t> ports;
    std::vector<int> expected;
    std::atomic<int64_t> data_count{0};
    std::atomic<int64_t> lost_count{0};

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_sender_events = station_events{};
        s_receiver_events = station_events{};
    }

    // [状態] - 2 局と中継役が使うポートを allocateTestPorts() で 4 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(4U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());

    // [状態] - param.lost_direction の向きの、4 個目の DATA だけを 1 回捨てる中継役を用意する。
    porter_test_udp_relay relay(ports);
    const auto pass = [&](porter_test_udp_relay::direction direction, const uint8_t *wire, size_t size)
    {
        const unsigned int flags = (size >= POTR_PACKET_HEADER_SIZE)
                                       ? (static_cast<unsigned int>(wire[POTR_PACKET_FLAGS_OFFSET]) << 8U) |
                                             wire[POTR_PACKET_FLAGS_OFFSET + 1U]
                                       : 0U;

        if (static_cast<int>(direction) != param.lost_direction || (flags & POTR_FLAG_DATA) == 0U)
        {
            return true;
        }

        if (data_count.fetch_add(1) != kLostMessage)
        {
            return true;
        }

        lost_count.fetch_add(1);
        return false;
    };
    ASSERT_TRUE(relay.start(pass)); // [状態確認] - 中継を始められること。
    global.window_size = 16;
    global.max_payload = 1376;
    global.max_message_size = 8192;
    global.send_queue_depth = 64;

    // [状態] - PING を 100 [ms] ごとに送る unicast_bidir の 2 局を、中継役を通して接続する。
    global.udp_health_interval = porter_test_time_setting_ms(100U);
    global.udp_health_timeout = porter_test_time_setting_ms(10000U);
    sender_service.service_id = 7401;
    sender_service.type = POTR_TYPE_UNICAST_BIDIR;
    cplat_strcpy(sender_service.src_addr[0], sizeof(sender_service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(sender_service.dst_addr[0], sizeof(sender_service.dst_addr[0]), "127.0.0.1");
    potr_service_def receiver_service = sender_service;
    sender_service.src_port = ports[0];
    sender_service.dst_port = ports[1];
    receiver_service.src_port = ports[2];
    receiver_service.dst_port = ports[3];

    // [状態確認] - 受信者の役割の局の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver_service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, nullptr));

    // [状態確認] - 送信者の役割の局の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender_service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         sender_callback, &sender, nullptr));

    // [状態確認] - 両方の局が接続の通知を受け取ること。
    ASSERT_TRUE(wait_for([] { return s_sender_events.connected > 0 && s_receiver_events.connected > 0; }));
    const bool sends_from_receiver = (param.role == POTR_ROLE_RECEIVER);
    potr_context *source = sends_from_receiver ? receiver : sender;
    const station_events &destination = sends_from_receiver ? s_sender_events : s_receiver_events;

    // Pre-Assert

    // Act
    for (int i = 0; i < kMessageCount; i++)
    {
        const uint8_t message = static_cast<uint8_t>(i);

        expected.push_back(i);

        // [手順] - param.role の局から、1 バイトのメッセージを 10 件、1 件ずつ送る。
        // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_send(source, POTR_PEER_NA, &message, 1U, POTR_SEND_BLOCKING, nullptr));
    }

    // [手順] - 相手の局が 10 件を受け取るまで待つ。
    const bool delivered = wait_for([&] { return destination.received.size() == static_cast<size_t>(kMessageCount); });

    // Assert
    EXPECT_TRUE(delivered);          // [確認_正常系] - 相手の局が 10 件を受け取ること。
    EXPECT_EQ(1, lost_count.load()); // [確認_正常系] - 中継役が DATA を 1 個だけ捨てたこと。

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        EXPECT_EQ(expected, destination.received); // [確認_正常系] - 受け取った順序が、送った順序と一致すること。
        EXPECT_EQ(0, destination.disconnected);    // [確認_正常系] - 切断を通知しないこと。
    }

    // Cleanup
    (void)potr_service_close(sender);
    (void)potr_service_close(receiver);
    relay.stop();
}

INSTANTIATE_TEST_SUITE_P(Roles, porterSendRecvBidirLossTest,
                         Values(BidirLossParam{"sender_role", POTR_ROLE_SENDER, porter_test_udp_relay::a_to_b},
                                BidirLossParam{"receiver_role", POTR_ROLE_RECEIVER, porter_test_udp_relay::b_to_a}),
                         [](const TestParamInfo<BidirLossParam> &param_info)
                         { return std::string(param_info.param.name); });
