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
#include <porter/potr_context.h>
#include <porter/potr_flow_control.h>
#include <porter/potr_handle.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <cplat/crt/string.h>
#include <cplat/runtime/memory_lock.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#include <ostream>
#include "certificate_test_support.h"

class certificateTest : public testing::TestWithParam<certificate_case>
{
};

// 通信種別と信頼設定の各組み合わせで相互認証後に DATA を配送することの確認
TEST_P(certificateTest, sends_data_after_mutual_authentication)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    const auto type = GetParam().type;
    const auto mode = GetParam().trust;
    auto global = global_configuration();
    std::vector<uint16_t> ports;

    // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    certificate_configuration sender(type, mode, "server", "client", ports[0], ports[1]);
    certificate_configuration receiver(type, mode, "client", "server", ports[0], ports[1]);

    if (type == POTR_TYPE_UNICAST_BIDIR_N1)
    {
        sender.definition.type = POTR_TYPE_UNICAST_BIDIR;
    }

    service_handle receiving;
    service_handle sending;
    delivered.store(0U);
    connected_peer.store(POTR_PEER_NA);

    // [状態確認] - 受信側のサービスが開くこと。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr,
                                         0U, receive_data, &receiving.value, nullptr));
    potr_recv_fn sender_callback = nullptr;

    if (sender.definition.type == POTR_TYPE_UNICAST_BIDIR || sender.definition.type == POTR_TYPE_TCP_BIDIR)
    {
        sender_callback = receive_data;
    }

    // [状態確認] - 送信側のサービスが開くこと。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         sender_callback, &sending.value, nullptr));

    // Pre-Assert
    // Act
    // [手順] - 認証と経路の確立を待ちながら DATA を送る。
    bool actual_delivered = send_until_delivered(sending.value, 1U, std::chrono::seconds(10));

    // Assert
    EXPECT_TRUE(actual_delivered); // [確認_正常系] - 証明書方式の DATA が受信コールバックに届くこと。
}

INSTANTIATE_TEST_SUITE_P(transports_and_trust, certificateTest, testing::ValuesIn(certificate_cases()));

/** 両端の max_payload が異なる、証明書方式の構成の組です。 */
struct certificate_payload_case
{
    const char *name;
    potr_type type;
    uint16_t sender_payload;
    uint16_t receiver_payload;
};

void PrintTo(const certificate_payload_case &value, std::ostream *output);
void PrintTo(const certificate_payload_case &value, std::ostream *output)
{
    *output << "name: " << value.name << ", type: " << static_cast<int>(value.type)
            << ", sender_payload: " << value.sender_payload << ", receiver_payload: " << value.receiver_payload;
}

/** 3 枚の証明書を連結したファイルを作り、作業ディレクトリでの名前を返します。 */
static std::string write_certificate_chain(const std::string &file_name, const certificate_configuration &own,
                                           const certificate_configuration &other)
{
    std::ofstream output(file_name, std::ios::binary | std::ios::trunc);

    for (const std::string &path : {own.certificate, own.authority, other.certificate})
    {
        std::ifstream input(path, std::ios::binary);

        output << input.rdbuf() << "\n";
    }

    return file_name;
}

class certificatePayloadTest : public testing::TestWithParam<certificate_payload_case>
{
};

// 両端の max_payload が異なっていても、3 枚の証明書の鎖で鍵を確立して DATA を配送することの確認
// potr-req: id=POTR-SECURITY-FUNC-015; uuid=1fc75308-2448-42f8-b615-4c3e1e7ce748
TEST_P(certificatePayloadTest, different_payload_limits_establish_keys)
{
    // Arrange
    testing::NiceMock<Mock_openssl> mock_openssl;
    const certificate_payload_case &param = GetParam();
    auto sender_global = global_configuration();
    auto receiver_global = global_configuration();
    std::vector<uint16_t> ports;

    // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    certificate_configuration sender(param.type, 0, "server", "client", ports[0], ports[1]);
    certificate_configuration receiver(param.type, 0, "client", "server", ports[0], ports[1]);

    // [状態] - 両端の証明書のファイルを、3 枚の証明書を連結したファイルにする。
    const std::string sender_chain =
        write_certificate_chain(std::string("tmp_") + param.name + "_sender.pem", sender, receiver);
    const std::string receiver_chain =
        write_certificate_chain(std::string("tmp_") + param.name + "_receiver.pem", receiver, sender);
    sender.definition.cert_file = sender_chain.c_str();
    receiver.definition.cert_file = receiver_chain.c_str();

    // [状態] - 送信側と受信側の max_payload を、param の値にする。
    sender_global.max_payload = param.sender_payload;
    receiver_global.max_payload = param.receiver_payload;
    service_handle receiving;
    service_handle sending;
    delivered.store(0U);
    connected_peer.store(POTR_PEER_NA);

    // [状態確認] - 受信側のサービスが開くこと。
    ASSERT_EQ(POTR_OK, potr_service_open(&receiver_global, &receiver.definition, POTR_ROLE_RECEIVER, 0U, nullptr, 0U,
                                         nullptr, 0U, receive_data, &receiving.value, nullptr));
    potr_recv_fn sender_callback = (param.type == POTR_TYPE_UNICAST) ? nullptr : receive_data;

    // [状態確認] - 送信側のサービスが開くこと。
    ASSERT_EQ(POTR_OK, potr_service_open(&sender_global, &sender.definition, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr,
                                         0U, sender_callback, &sending.value, nullptr));

    // Pre-Assert

    // Act
    // [手順] - 認証と経路の確立を待ちながら DATA を送る。
    bool actual_delivered = send_until_delivered(sending.value, 1U, std::chrono::seconds(10));

    // Assert
    EXPECT_TRUE(actual_delivered); // [確認_正常系] - 証明書方式の DATA が受信コールバックに届くこと。

    // Cleanup
    std::filesystem::remove(sender_chain);
    std::filesystem::remove(receiver_chain);
}

INSTANTIATE_TEST_SUITE_P(
    limits, certificatePayloadTest,
    testing::Values(certificate_payload_case{"bidir_256_1376", POTR_TYPE_UNICAST_BIDIR, 256U, 1376U},
                    certificate_payload_case{"bidir_1376_256", POTR_TYPE_UNICAST_BIDIR, 1376U, 256U},
                    certificate_payload_case{"bidir_256_256", POTR_TYPE_UNICAST_BIDIR, 256U, 256U},
                    certificate_payload_case{"bidir_9000_1376", POTR_TYPE_UNICAST_BIDIR, 9000U, 1376U},
                    certificate_payload_case{"bidir_1376_9000", POTR_TYPE_UNICAST_BIDIR, 1376U, 9000U},
                    certificate_payload_case{"bidir_9000_256", POTR_TYPE_UNICAST_BIDIR, 9000U, 256U},
                    certificate_payload_case{"oneway_256_9000", POTR_TYPE_UNICAST, 256U, 9000U},
                    certificate_payload_case{"oneway_9000_256", POTR_TYPE_UNICAST, 9000U, 256U},
                    certificate_payload_case{"tcp_256_9000", POTR_TYPE_TCP_BIDIR, 256U, 9000U},
                    certificate_payload_case{"tcp_9000_256", POTR_TYPE_TCP_BIDIR, 9000U, 256U}),
    [](const testing::TestParamInfo<certificate_payload_case> &param_info)
    { return std::string(param_info.param.name); });
