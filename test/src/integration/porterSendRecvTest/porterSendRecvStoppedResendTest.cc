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
#include <cplat/net/byteorder.h>
#include <atomic>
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

constexpr uint32_t kMessageCount = 60U;

/* 1 件で 1 個のパケットを占める、圧縮できない部分の大きさ。小さいメッセージは、この部分だけである。 */
constexpr size_t kSmallSize = 400U;

/* 圧縮すると 1 個のパケットに収まり、展開すると 3,900 バイトになるメッセージの大きさ。 */
constexpr size_t kLargeSize = 3900U;

std::mutex s_mutex;
std::condition_variable s_changed;
std::vector<uint32_t> s_received; /* 受信側が受け取ったメッセージの番号 */
int64_t s_connected = 0;          /* 接続の通知の数 */
int64_t s_disconnected = 0;       /* 切断の通知の数 */
bool s_blocked = true;            /* 受信側のコールバックを、最初のメッセージで待たせるか */

void sender_callback(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    s_connected += (event == POTR_EVENT_CONNECTED) ? 1 : 0;
    s_disconnected += (event == POTR_EVENT_DISCONNECTED) ? 1 : 0;
    s_changed.notify_all();
}

void receiver_callback(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    s_connected += (event == POTR_EVENT_CONNECTED) ? 1 : 0;
    s_disconnected += (event == POTR_EVENT_DISCONNECTED) ? 1 : 0;

    if (event == POTR_EVENT_DATA && size >= kSmallSize)
    {
        uint32_t number = 0U;
        std::memcpy(&number, data, sizeof(number));
        s_received.push_back(number);
        s_changed.notify_all();
        (void)s_changed.wait_for(lock, std::chrono::seconds(20), [] { return !s_blocked; });
    }

    s_changed.notify_all();
}

bool wait_for(const std::function<bool()> &condition)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::seconds(10), condition);
}

/* 番号と、圧縮できない部分を先頭に置き、残りを 0 とした size バイトのメッセージを作る。 */
std::vector<uint8_t> make_message(uint32_t number, size_t size)
{
    std::vector<uint8_t> message(size, 0U);
    uint32_t state = number + 1U;

    for (size_t i = 0U; i < kSmallSize; i++)
    {
        state = state * 1664525U + 1013904223U;
        message[i] = static_cast<uint8_t>(state >> 24U);
    }

    std::memcpy(message.data(), &number, sizeof(number));

    return message;
}

/**
 *  送信側が止まる理由と、失わせる DATA の組です。
 *
 *  送出上限は、通知キューの残りの容量に入るパケットの数であり、抑制を要求するしきい値に達する前に送出を止めます。\n
 *  抑制の要求で止める場合は、最初の数件に圧縮したメッセージを送ります。通知キューの量は展開した後の大きさで
 *  数えるため、送出上限に達する前にしきい値を超えます。\n
 *  失わせる DATA は、どちらの場合も、最初の通知を受ける前でも送れる 4 個 (初期の幅) の最後とします。最初の送出上限を
 *  送信側が使えるかどうかに、結果が左右されないためです。
 */
struct StoppedResendParam
{
    const char *name;
    uint32_t large_messages; /* 圧縮した大きいメッセージの数。残りは、圧縮しない小さいメッセージである */
    int expects_suppress;    /* 抑制の要求で止まる場合は 1、送出上限だけで止まる場合は 0 */
    int64_t lost_seq;        /* 失わせる DATA の通番 */
};

void PrintTo(const StoppedResendParam &, std::ostream *);
void PrintTo(const StoppedResendParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", large_messages: " << p.large_messages << ", lost_seq: " << p.lost_seq
        << ", expects_suppress: " << p.expects_suppress;
}

} // namespace

class porterSendRecvStoppedResendTest : public TestWithParam<StoppedResendParam>
{
};

// 相手が送出を止めている間も、失われた DATA の再送だけを送り、再開した後に、すべてのメッセージが順に届くことの確認
// potr-req: id=POTR-DELIVERY-FUNC-013; uuid=4a3efcd2-189f-4b57-aae2-82304f5ba845
// potr-req: id=POTR-DELIVERY-FUNC-017; uuid=c668eefb-d7ba-4caf-860f-deae2fc5fa83
TEST_P(porterSendRecvStoppedResendTest, lost_data_is_retransmitted_while_sender_is_stopped)
{
    // Arrange
    const StoppedResendParam &param = GetParam();
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def sender_service = {};
    porter_test_init_service_time_settings(sender_service);
    potr_context *sender = nullptr;
    potr_context *receiver = nullptr;
    std::vector<uint16_t> ports;
    std::vector<uint32_t> expected;
    std::atomic<bool> sending{false};          /* 送り始めたか */
    std::atomic<bool> losing{true};            /* 対象の DATA を捨てるか */
    std::atomic<int64_t> newest_seq{-1};       /* 送信側が送った、最も新しい DATA の通番 */
    std::atomic<int64_t> newest_at_resend{-1}; /* 対象の DATA を渡した時点の newest_seq */
    std::atomic<int> notified{0};              /* 受信側が、最初の送出上限を送ったか */
    std::atomic<int> suppressed{0};            /* 抑制の要求を受けている状態か */
    std::atomic<int> suppressed_at_resend{-1}; /* 対象の DATA を渡した時点の suppressed */

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_received.clear();
        s_connected = 0;
        s_disconnected = 0;
        s_blocked = true;
    }

    // [状態] - 2 局と中継役が使うポートを allocateTestPorts() で 4 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(4U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());

    // [状態] - 通番が param.lost_seq の DATA を、losing の間は、再送も含めて捨てる中継役を用意する。
    // [状態] - 中継役は、送り始めてから対象の DATA を受けるまでの間、受信側のフロー制御パケットも捨てる。
    // 対象の DATA が送られる前に送信側が止まるのを防ぐためである。抑制の要求は、周期ごとに送り直される。
    porter_test_udp_relay relay(ports);
    const auto pass = [&](porter_test_udp_relay::direction direction, const uint8_t *wire, size_t size)
    {
        potr_packet header = {};

        if (size < POTR_PACKET_HEADER_SIZE)
        {
            return true;
        }

        std::memcpy(&header, wire, POTR_PACKET_HEADER_SIZE);
        const unsigned int flags = cplat_ntoh16(header.flags);

        if (direction == porter_test_udp_relay::b_to_a)
        {
            if ((flags & POTR_FLAG_FLOW_CONTROL) != 0U && size > POTR_PACKET_HEADER_SIZE)
            {
                if (sending.load() && newest_seq.load() < param.lost_seq)
                {
                    return false;
                }

                suppressed.store(
                    (wire[POTR_PACKET_HEADER_SIZE] == static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_SUPPRESS)) ? 1 : 0);
                notified.store(1);
            }

            return true;
        }

        if ((flags & POTR_FLAG_DATA) == 0U)
        {
            return true;
        }

        const int64_t seq = cplat_ntoh32(header.seq_num);
        if (seq > newest_seq.load())
        {
            newest_seq.store(seq);
        }

        if (seq != param.lost_seq)
        {
            return true;
        }

        if (losing.load())
        {
            return false;
        }

        if (newest_at_resend.load() < 0)
        {
            suppressed_at_resend.store(suppressed.load());
            newest_at_resend.store(newest_seq.load());
        }

        return true;
    };
    ASSERT_TRUE(relay.start(pass)); // [状態確認] - 中継を始められること。
    global.window_size = 64;
    global.max_payload = 512;
    global.max_message_size = 4000;
    global.send_queue_depth = 128;

    // [状態] - 通知キューの容量を 20,000 バイト、抑制を要求するしきい値を、その 50% の 10,000 バイトとする。
    global.flow_control_capacity = 20000;
    global.flow_control_suppress_percent = 50;
    global.flow_control_resume_percent = 25;

    // [状態] - 抑制の要求を、20 [ms] ごとに送り直すものとする。
    global.flow_control_request_interval = porter_test_time_setting_ms(20U);

    // [状態] - 処理が遅れても、抑制の要求と送出上限が途中で失効しないように、有効期限を 60 秒とする。
    global.flow_control_request_lifetime = porter_test_time_setting_ms(60000U);

    // [状態] - PING を 100 [ms] ごとに送る unicast_bidir の 2 局を、中継役を通して接続する。
    global.udp_health_interval = porter_test_time_setting_ms(100U);
    global.udp_health_timeout = porter_test_time_setting_ms(10000U);
    sender_service.service_id = 7403;
    sender_service.type = POTR_TYPE_UNICAST_BIDIR;
    cplat_strcpy(sender_service.src_addr[0], sizeof(sender_service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(sender_service.dst_addr[0], sizeof(sender_service.dst_addr[0]), "127.0.0.1");
    potr_service_def receiver_service = sender_service;
    sender_service.src_port = ports[0];
    sender_service.dst_port = ports[1];
    receiver_service.src_port = ports[2];
    receiver_service.dst_port = ports[3];

    // [状態確認] - 受信側の局の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver_service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, nullptr));

    // [状態確認] - 送信側の局の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender_service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         sender_callback, &sender, nullptr));

    // [状態確認] - 両方の局が接続の通知を受け取ること。
    ASSERT_TRUE(wait_for([] { return s_connected >= 2; }));

    for (int i = 0; i < 1000 && notified.load() == 0; i++)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    ASSERT_EQ(1, notified.load()); // [状態確認] - 受信側が、最初の送出上限を送っていること。

    /* 中継役が渡した送出上限を、送信側が処理し終えるまで待つ。送信側の内部の状態は、このテストからは読めない。 */
    std::this_thread::sleep_for(std::chrono::seconds(2));

    // Pre-Assert

    // Act
    sending.store(true);

    for (uint32_t i = 0U; i < kMessageCount; i++)
    {
        const bool is_large = (i < param.large_messages);
        const std::vector<uint8_t> message = make_message(i, is_large ? kLargeSize : kSmallSize);

        expected.push_back(i);

        for (int n = 0; static_cast<int64_t>(i) == param.lost_seq + 2 && param.expects_suppress != 0 &&
                        suppressed.load() == 0 && n < 1000;
             n++)
        {
            // [手順] - 抑制の要求で止める場合は、対象の次の 1 件までを送った時点で、要求が送信側へ渡るまで待つ。
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        // [手順] - 番号を入れた 60 件のメッセージを、待ち合わせを指定せずに送る。
        // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_send(sender, POTR_PEER_NA, message.data(), message.size(),
                                             is_large ? POTR_SEND_COMPRESS : 0, nullptr));
    }

    int64_t stopped_seq = -1;
    for (int i = 0; i < 100 && (newest_seq.load() < 0 || stopped_seq != newest_seq.load()); i++)
    {
        stopped_seq = newest_seq.load();
        std::this_thread::sleep_for(std::chrono::seconds(2));
    } // [手順] - 新しい DATA が 2 秒の間送られなくなるまで待つ。

    losing.store(false); // [手順] - 対象の DATA を捨てるのをやめ、再送が中継役を通るまで待つ。

    for (int i = 0; i < 1000 && newest_at_resend.load() < 0; i++)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    const int64_t resend_seq = newest_at_resend.load();

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_blocked = false;
    } // [手順] - 受信側のコールバックを進め、相手に送出を再開させる。

    s_changed.notify_all();
    const bool delivered = wait_for([] { return s_received.size() == kMessageCount; });

    // Assert
    // [確認_正常系] - stopped_seq が、対象の通番以上で、最後のメッセージの通番より小さいこと。(途中で止まったことの確認)
    EXPECT_LE(param.lost_seq, stopped_seq);

    // [確認_正常系] - stopped_seq が 59 より小さいこと。
    EXPECT_GT(static_cast<int64_t>(kMessageCount) - 1, stopped_seq);

    // [確認_正常系] - 再送が通った時点で、新しい DATA が送られていないこと。
    EXPECT_EQ(stopped_seq, resend_seq);

    // [確認_正常系] - 再送が通った時点の抑制の要求の有無が、param.expects_suppress と一致すること。
    EXPECT_EQ(param.expects_suppress, suppressed_at_resend.load());
    EXPECT_TRUE(delivered); // [確認_正常系] - 再開した後に、60 件がすべて届くこと。

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        EXPECT_EQ(expected, s_received); // [確認_正常系] - 受け取った順序が、送った順序と一致すること。
        EXPECT_EQ(0, s_disconnected);    // [確認_正常系] - 切断を通知しないこと。
    }

    // Cleanup
    (void)potr_service_close(sender);
    (void)potr_service_close(receiver);
    relay.stop();
}

INSTANTIATE_TEST_SUITE_P(Reasons, porterSendRecvStoppedResendTest,
                         Values(StoppedResendParam{"send_limit", 0U, 0, 3},
                                StoppedResendParam{"suppress_request", 3U, 1, 3}),
                         [](const TestParamInfo<StoppedResendParam> &param_info)
                         { return std::string(param_info.param.name); });
