#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
    #include <cplat/base/windows_sdk.h>
#elif defined(PLATFORM_LINUX)
    #include <netinet/in.h>
    #include <sys/socket.h>
#endif
#include <testfw.h>
#include <mock_openssl.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <cplat/crt/string.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <ostream>
#include <string>
#include <vector>
#include "certificate_test_support.h"

/** 証明書方式で、2 経路の送信者を開く通信種別です。 */
struct fixed_source_port_case
{
    const char *name;
    potr_type type;
    int _pad;
};

void PrintTo(const fixed_source_port_case &value, std::ostream *output);
void PrintTo(const fixed_source_port_case &value, std::ostream *output)
{
    *output << "name: " << value.name;
}

namespace
{

std::mutex s_mutex;
std::condition_variable s_changed;
std::vector<std::string> s_numbered; /* 届いた番号付きのメッセージ */

/* receive_data() と同じ記録に加えて、番号付きのメッセージを記録する。 */
void record_numbered(int64_t service_id, potr_peer_id peer, potr_event event, const void *data, size_t size)
{
    receive_data(service_id, peer, event, data, size);

    if (event == POTR_EVENT_DATA && size > 0U && *static_cast<const char *>(data) == 'n')
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_numbered.emplace_back(static_cast<const char *>(data), size);
        s_changed.notify_all();
    }
}

} // namespace

class certificateFixedSourcePortTest : public testing::TestWithParam<fixed_source_port_case>
{
};

// 証明書方式で、2 経路が同じ src_port を使う片方向の送信者を開け、全件が届くことの確認
TEST_P(certificateFixedSourcePortTest, two_path_sender_delivers_every_message)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    const potr_type type = GetParam().type;
    const potr_global_config global = global_configuration();
    constexpr unsigned message_count = 20U;
    std::vector<uint16_t> ports;

    // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    certificate_configuration sender(type, 0, "server", "client", ports[0], ports[1]);
    certificate_configuration receiver(type, 0, "client", "server", ports[0], ports[1]);

    // [状態] - 両端を、127.0.0.1 と 127.0.0.2 の 2 経路にする。
    for (potr_service_def *definition : {&sender.definition, &receiver.definition})
    {
        definition->dst_addr[0][0] = '\0';
        cplat_strcpy(definition->src_addr[1], sizeof(definition->src_addr[1]), "127.0.0.2");

        if (type == POTR_TYPE_BROADCAST || type == POTR_TYPE_BROADCAST_RAW)
        {
            definition->multicast_group[0] = '\0';
            cplat_strcpy(definition->broadcast_addr, sizeof(definition->broadcast_addr), "127.255.255.255");
        }
    }

    service_handle receiving;
    service_handle sending;
    delivered.store(0U);

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_numbered.clear();
    }

    // [状態] - 受信者を開く。
    // [状態確認] - 受信者の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, record_numbered, &receiving.value, nullptr));

    // Pre-Assert

    // Act
    // [手順] - src_port を固定した送信者を開く。
    const int open_ret = potr_service_open(&global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                           nullptr, &sending.value, nullptr);
    ASSERT_EQ(POTR_OK, open_ret); // [確認_正常系 回数=PARAM] - open_ret が POTR_OK であること。

    // [手順] - 鍵の確立を待つため、最初の 1 件が届くまで送る。
    const bool is_established = send_until_delivered(sending.value, 1U, std::chrono::seconds(10));
    unsigned sent = 0U;
    std::vector<std::string> expected;

    // [手順] - 番号を付けた 20 件を、1 件ずつ届くまで待ちながら送る。鍵の確立を待つ間に送ったデータは、番号の有無で区別する。
    for (unsigned i = 0U; i < message_count; i++)
    {
        expected.push_back("n" + std::to_string(i));
        const std::string &text = expected.back();
        if (potr_service_send(sending.value, POTR_PEER_NA, text.data(), text.size(), POTR_SEND_BLOCKING, nullptr) ==
            POTR_OK)
        {
            sent++;
        }

        std::unique_lock<std::mutex> lock(s_mutex);
        (void)s_changed.wait_for(lock, std::chrono::seconds(10), [&text]
                                 { return std::find(s_numbered.begin(), s_numbered.end(), text) != s_numbered.end(); });
    }

    // Assert
    EXPECT_TRUE(is_established);    // [確認_正常系 回数=PARAM] - is_established が true であること。
    EXPECT_EQ(message_count, sent); // [確認_正常系 回数=PARAM] - sent が 20 であること。
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(expected, s_numbered); // [確認_正常系 回数=PARAM] - 送った 20 件が、送った順に 1 回ずつ届くこと。
}

INSTANTIATE_TEST_SUITE_P(types, certificateFixedSourcePortTest,
                         testing::Values(fixed_source_port_case{"multicast", POTR_TYPE_MULTICAST, 0},
                                         fixed_source_port_case{"multicast_raw", POTR_TYPE_MULTICAST_RAW, 0},
                                         fixed_source_port_case{"broadcast", POTR_TYPE_BROADCAST, 0},
                                         fixed_source_port_case{"broadcast_raw", POTR_TYPE_BROADCAST_RAW, 0}),
                         [](const testing::TestParamInfo<fixed_source_port_case> &param_info)
                         { return std::string(param_info.param.name); });
