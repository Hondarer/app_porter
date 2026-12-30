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
#include <chrono>
#include <ostream>
#include <string>
#include <thread>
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
    for (potr_service_def *definition : {&sender.definition, &receiver.definition})
    {
        definition->dst_addr[0][0] = '\0';
        cplat_strcpy(definition->src_addr[1], sizeof(definition->src_addr[1]), "127.0.0.2");
        if (type == POTR_TYPE_BROADCAST || type == POTR_TYPE_BROADCAST_RAW)
        {
            definition->multicast_group[0] = '\0';
            cplat_strcpy(definition->broadcast_addr, sizeof(definition->broadcast_addr), "127.255.255.255");
        }
    } // [状態] - 両端を、127.0.0.1 と 127.0.0.2 の 2 経路にする。
    service_handle receiving;
    service_handle sending;
    delivered.store(0U);
    // [状態] - 受信者を開く。
    // [状態確認] - 受信者の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, receive_data, &receiving.value, nullptr));

    // Pre-Assert

    // Act
    // [手順] - src_port を固定した送信者を開く。
    const int open_ret = potr_service_open(&global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                           nullptr, &sending.value, nullptr);
    ASSERT_EQ(POTR_OK, open_ret); // [確認_正常系 回数=PARAM] - open_ret が POTR_OK であること。
    // [手順] - 鍵の確立を待つため、最初の 1 件が届くまで送る。
    const bool is_established = send_until_delivered(sending.value, 1U, std::chrono::seconds(10));
    std::this_thread::sleep_for(std::chrono::milliseconds(500)); // [手順] - 送信済みのデータの配送が終わるまで待つ。
    const unsigned first = delivered.load();
    unsigned sent = 0U;
    // [手順] - 20 件を、1 件ずつ届くまで待ちながら送る。
    for (unsigned i = 0U; i < message_count; i++)
    {
        if (potr_service_send(sending.value, POTR_PEER_NA, "cert", 4U, POTR_SEND_BLOCKING, nullptr) == POTR_OK)
        {
            sent++;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (delivered.load() < first + i + 1U && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    // Assert
    EXPECT_TRUE(is_established);    // [確認_正常系 回数=PARAM] - is_established が true であること。
    EXPECT_EQ(message_count, sent); // [確認_正常系 回数=PARAM] - sent が 20 であること。
    // [確認_正常系 回数=PARAM] - 送った 20 件が 1 回ずつ届くこと。
    EXPECT_EQ(first + message_count, delivered.load());
}

INSTANTIATE_TEST_SUITE_P(types, certificateFixedSourcePortTest,
                         testing::Values(fixed_source_port_case{"multicast", POTR_TYPE_MULTICAST, 0},
                                         fixed_source_port_case{"multicast_raw", POTR_TYPE_MULTICAST_RAW, 0},
                                         fixed_source_port_case{"broadcast", POTR_TYPE_BROADCAST, 0},
                                         fixed_source_port_case{"broadcast_raw", POTR_TYPE_BROADCAST_RAW, 0}),
                         [](const testing::TestParamInfo<fixed_source_port_case> &param_info)
                         { return std::string(param_info.param.name); });
