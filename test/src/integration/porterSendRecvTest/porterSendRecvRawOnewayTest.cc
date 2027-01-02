#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <cplat/crt/string.h>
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

std::mutex s_mutex;
std::condition_variable s_changed;
std::string s_notices; /* 受信役の通知の列。C は接続、D は切断、それ以外はデータの内容。 */

void record_event(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_DATA)
    {
        s_notices += std::string(static_cast<const char *>(data), size) + " ";
    }
    else if (event == POTR_EVENT_CONNECTED)
    {
        s_notices += "C ";
    }
    else if (event == POTR_EVENT_DISCONNECTED)
    {
        s_notices += "D ";
    }

    s_changed.notify_all();
}

/* 通知の列が expected になるまで、最長 10 秒待ち、その時点の列を返す。 */
std::string wait_for_notices(const std::string &expected)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    s_changed.wait_for(lock, std::chrono::seconds(10), [&] { return s_notices == expected; });

    return s_notices;
}

/** 監視の有無です。 */
struct RawOnewayParam
{
    const char *name;
    int monitors; /**< 監視を有効にするなら 1。 */
    int _pad;
};

void PrintTo(const RawOnewayParam &, std::ostream *);
void PrintTo(const RawOnewayParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", monitors: " << p.monitors;
}

} // namespace

class porterSendRecvRawOnewayTest : public TestWithParam<RawOnewayParam>
{
};

// unicast_raw の送信役が、監視の有無によらず、受信役の起動の前と停止の後も送信に成功し、起動中に送ったデータだけが届くことの確認 (AC-15)
TEST_P(porterSendRecvRawOnewayTest, sender_does_not_depend_on_receiver_state)
{
    // Arrange
    const RawOnewayParam &param = GetParam();
    potr_global_config global = {};
    potr_service_def service = {};
    potr_context *sender = nullptr;
    potr_context *receiver = nullptr;
    std::vector<uint16_t> ports;
    std::vector<int> send_rets;
    std::vector<std::string> notices;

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

    if (param.monitors != 0)
    {
        global.udp_health_interval = porter_test_time_setting_ms(100U);
        global.udp_health_timeout = porter_test_time_setting_ms(20000U);
    } // [状態] - param.monitors が 1 なら、100 ミリ秒の間隔の監視を有効にする。

    service.service_id = 7402;
    service.type = POTR_TYPE_UNICAST_RAW;
    service.dst_port = ports[0];
    service.src_port = ports[1];
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    // [状態] - unicast_raw の送信役だけを開く。
    // [状態確認] - 送信役の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, nullptr,
                                         &sender, nullptr));

    // [状態] - 送信役から、待ち合わせを指定して 1 件を送るラムダ send() を用意する。
    const auto send = [&](const std::string &text)
    {
        send_rets.push_back(
            potr_service_send(sender, POTR_PEER_NA, text.data(), text.size(), POTR_SEND_BLOCKING, nullptr));
    };

    // Pre-Assert

    // Act
    send("before"); // [手順] - 受信役の起動の前に、potr_service_send() を呼び出す。

    for (const std::string &text : {std::string("first"), std::string("second")})
    {
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_notices.clear();
        }

        // [手順] - 受信役を開き、1 件を送って届くまで待機してから、受信役を閉じる。これを 2 回繰り返す。
        // [状態確認] - 受信役の potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                             record_event, &receiver, nullptr));
        send(text);
        notices.push_back(wait_for_notices("C " + text + " "));

        // [状態確認] - 受信役の potr_service_close() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_close(receiver));
        send("stopped"); // [手順] - 受信役が停止した後に、potr_service_send() を呼び出す。
    }

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_notices.clear();
    }

    // [手順] - 受信役をもう 1 度開き、1 件が届いた後に、送信役を閉じる。
    // [状態確認] - 受信役の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         record_event, &receiver, nullptr));
    send("last");
    notices.push_back(wait_for_notices("C last "));
    const int sender_close_ret = potr_service_close(sender);
    notices.push_back(wait_for_notices("C last D "));

    // Assert
    // [確認_正常系 回数=PARAM] - send_rets の 6 件が、すべて POTR_OK であること。(受信役の状態によらず送れることの確認)
    EXPECT_EQ(std::vector<int>(6U, POTR_OK), send_rets);

    // [確認_正常系 回数=PARAM] - 受信役の通知の列が、開くたびに、接続と、その間に送った 1 件だけであり、送信役を閉じると切断が加わること。
    EXPECT_EQ(std::vector<std::string>({"C first ", "C second ", "C last ", "C last D "}), notices);
    EXPECT_EQ(POTR_OK, sender_close_ret); // [確認_正常系 回数=PARAM] - sender_close_ret が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 受信役の potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(receiver));
}

INSTANTIATE_TEST_SUITE_P(Monitoring, porterSendRecvRawOnewayTest,
                         Values(RawOnewayParam{"enabled", 1, 0}, RawOnewayParam{"disabled", 0, 0}),
                         [](const TestParamInfo<RawOnewayParam> &param_info)
                         { return std::string(param_info.param.name); });
