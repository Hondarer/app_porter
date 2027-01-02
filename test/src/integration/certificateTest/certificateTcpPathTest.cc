#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
    #include <cplat/base/windows_sdk.h>
#endif
#include <testfw.h>
#include <mock_openssl.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_tcp_relay.h>
#include <porter_test_trace.h>
#include <cplat/crt/string.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>
#include "certificate_test_support.h"

class certificateTcpPathTest : public testing::TestWithParam<certificate_case>
{
};

static std::atomic<unsigned> delivered_to_sender{0U};

static void receive_at_sender(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    if (event == POTR_EVENT_DATA)
    {
        delivered_to_sender.fetch_add(1U);
    }
}

/* 受信側から、送信側のコールバックに届くまで DATA を送る。 */
static bool return_until_delivered(potr_context *handle)
{
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);

    while (delivered_to_sender.load() == 0U && std::chrono::steady_clock::now() < limit)
    {
        (void)potr_service_send(handle, POTR_PEER_NA, "cert", 4U, 0, nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    return delivered_to_sender.load() != 0U;
}

/* 2 経路の宛先を設定する。送信元のポートは、2 経路で重ならないように OS に選ばせる。 */
static void set_two_paths(potr_service_def &definition, std::string (*address)(int))
{
    definition.src_port = 0U;

    for (int i = 0; i < 2; ++i)
    {
        cplat_strcpy(definition.src_addr[i], sizeof(definition.src_addr[i]), "127.0.0.1");
        cplat_strcpy(definition.dst_addr[i], sizeof(definition.dst_addr[i]), address(i).c_str());
    }
}

// 証明書方式の 2 経路の TCP で、経路 0 がつながらなくても、経路 1 だけで DATA を配送し、close が成功することの確認
TEST_P(certificateTcpPathTest, second_path_alone_delivers_data)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    const auto type = GetParam().type;
    const auto mode = GetParam().trust;
    auto global = global_configuration();
    global.close_timeout = porter_test_time_setting_ms(10000U);
    std::vector<uint16_t> ports;

    // [状態] - 中継役と受信側の待ち受けに使うポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(testing::allocateTestPorts(2U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    porter_test_tcp_relay relay(ports[0], ports[1]);
    certificate_configuration sender(type, mode, "server", "client", ports[0], 0U);
    certificate_configuration receiver(type, mode, "client", "server", ports[1], 0U);
    set_two_paths(sender.definition, porter_test_tcp_relay::front_address);
    set_two_paths(receiver.definition, porter_test_tcp_relay::back_address);
    service_handle receiving;
    service_handle sending;
    potr_recv_fn sender_callback = nullptr;

    if (type == POTR_TYPE_TCP_BIDIR)
    {
        sender_callback = receive_at_sender;
    }

    delivered.store(0U);
    delivered_to_sender.store(0U);

    // [状態] - 受信側のサービスを 2 経路で開く。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, receive_data, &receiving.value, nullptr));

    // [状態] - 送信側のサービスを 2 経路で開く。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         sender_callback, &sending.value, nullptr));
    ASSERT_TRUE(relay.start(1)); // [状態確認] - 経路 1 だけをつなぐ relay.start() の戻り値が true であること。
    bool returned = true;

    // Pre-Assert

    // Act
    // [手順] - 認証と経路の確立を待ちながら、送信側から DATA を送る。
    const bool forwarded = send_until_delivered(sending.value, 1U, std::chrono::seconds(10));
    if (forwarded && type == POTR_TYPE_TCP_BIDIR)
    {
        returned = return_until_delivered(receiving.value); // [手順] - tcp_bidir の場合は、受信側からも DATA を送る。
    }

    const int sender_close_ret = potr_service_close(sending.value); // [手順] - 送信側のサービスを閉じる。
    sending.value = nullptr;

    // Assert
    // [確認_正常系 回数=PARAM] - 送信側から送った DATA が、受信側のコールバックに届いていること。
    EXPECT_TRUE(forwarded);

    // [確認_正常系 回数=PARAM] - tcp_bidir で受信側から送った DATA が、送信側のコールバックに届いていること。
    EXPECT_TRUE(returned);

    // [確認_正常系 回数=PARAM] - 送信側の potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, sender_close_ret);
}

INSTANTIATE_TEST_SUITE_P(, certificateTcpPathTest,
                         testing::Values(certificate_case{POTR_TYPE_TCP, 0}, certificate_case{POTR_TYPE_TCP_BIDIR, 0}),
                         [](const testing::TestParamInfo<certificate_case> &param_info)
                         { return std::string(param_info.param.type == POTR_TYPE_TCP ? "tcp" : "tcp_bidir"); });
