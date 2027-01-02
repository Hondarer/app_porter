#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter/protocol/packet.h>
#include <cplat/crt/string.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

using namespace testing;

namespace
{

constexpr int64_t kServiceId = 7403;
constexpr uint32_t kPeerWindowSize = 16U; /* 相手を演じる送信側が、DATA と PING に載せる window_size */

std::mutex s_mutex;
std::condition_variable s_changed;
std::vector<std::string> s_received;

void record_event(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_DATA)
    {
        s_received.emplace_back(static_cast<const char *>(data), size);
        s_changed.notify_all();
    }
}

void put_be(std::vector<uint8_t> &out, size_t offset, uint64_t value, size_t size)
{
    for (size_t i = 0U; i < size; i++)
    {
        out[offset + size - 1U - i] = static_cast<uint8_t>(value >> (8U * i));
    }
}

/** 相手を演じる送信側と、porter の受信側の間の通信種別です。 */
struct FragmentJoinParam
{
    const char *name;
    potr_type type;
    uint32_t first_seq; /**< 最初に送る DATA の通番。TCP の送信側は 0 から番号を付けるため、TCP では 0 とする。 */
};

void PrintTo(const FragmentJoinParam &, std::ostream *);
void PrintTo(const FragmentJoinParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", first_seq: " << p.first_seq;
}

/** 分割したメッセージの送信の途中で受信側が起動した状況を作るため、任意の通番から送る相手です。 */
class raw_sender
{
  public:
    raw_sender() = default;
    raw_sender(const raw_sender &) = delete;
    raw_sender &operator=(const raw_sender &) = delete;
    ~raw_sender()
    {
        if (socket_ != CPLAT_INVALID_SOCKET)
        {
            cplat_socket_close(socket_);
        }
    }

    /** src_port から dst_port へ送るソケットを用意します。TCP では接続を終えてから戻ります。 */
    bool open(bool is_tcp, uint16_t src_port, uint16_t dst_port)
    {
        cplat_ipv4_endpoint source = {};

        is_tcp_ = is_tcp ? 1 : 0;
        source.address = cplat_hton32(0x7F000001U);
        source.port = cplat_hton16(src_port);
        destination_.address = cplat_hton32(0x7F000001U);
        destination_.port = cplat_hton16(dst_port);

        if (is_tcp)
        {
            return cplat_socket_open(CPLAT_SOCKET_TCP, &socket_, nullptr) == CPLAT_OK &&
                   cplat_socket_connect(socket_, &destination_, nullptr) == CPLAT_OK;
        }

        return cplat_socket_open(CPLAT_SOCKET_UDP, &socket_, nullptr) == CPLAT_OK &&
               cplat_socket_bind(socket_, &source, nullptr) == CPLAT_OK;
    }

    bool send(uint16_t flags, uint32_t seq, const std::vector<uint8_t> &payload)
    {
        std::vector<uint8_t> packet(POTR_PACKET_HEADER_SIZE, 0U);
        size_t sent = 0U;

        put_be(packet, POTR_PKT_OFF_SERVICE_ID, static_cast<uint64_t>(kServiceId), POTR_PKT_SIZE_SERVICE_ID);
        put_be(packet, POTR_PKT_OFF_SESSION_UTC_SEC, 1000U, POTR_PKT_SIZE_SESSION_UTC_SEC);
        put_be(packet, POTR_PKT_OFF_SESSION_ID, 77U, POTR_PKT_SIZE_SESSION_ID);
        put_be(packet, POTR_PKT_OFF_SEQ_NUM, seq, POTR_PKT_SIZE_SEQ_NUM);
        put_be(packet, POTR_PKT_OFF_ACK_NUM, (is_tcp_ != 0) ? 0U : kPeerWindowSize, POTR_PKT_SIZE_ACK_NUM);
        put_be(packet, POTR_PKT_OFF_FLAGS, flags, POTR_PKT_SIZE_FLAGS);
        put_be(packet, POTR_PKT_OFF_PAYLOAD_SIZE, payload.size(), POTR_PKT_SIZE_PAYLOAD_SIZE);
        put_be(packet, POTR_PKT_OFF_PROTOCOL_VERSION, POTR_PROTOCOL_VERSION, POTR_PKT_SIZE_PROTOCOL_VERSION);
        put_be(packet, POTR_PKT_OFF_TX_COUNTER, next_counter_++, POTR_PKT_SIZE_TX_COUNTER);
        packet.insert(packet.end(), payload.begin(), payload.end());

        if (is_tcp_ != 0)
        {
            return cplat_socket_send_all(socket_, packet.data(), packet.size(), nullptr) == CPLAT_OK;
        }

        return cplat_socket_sendto(socket_, packet.data(), packet.size(), &destination_, &sent, nullptr) == CPLAT_OK;
    }

  private:
    cplat_socket socket_ = CPLAT_INVALID_SOCKET;
    cplat_ipv4_endpoint destination_ = {};
    uint64_t next_counter_ = 0U;
    int is_tcp_ = 0;
    int _pad = 0;
};

} // namespace

class porterSendRecvFragmentJoinTest : public TestWithParam<FragmentJoinParam>
{
};

// 分割したメッセージの途中の断片から受信を始めた受信側が、残りの断片を通知せず、後続のメッセージをすべて通知することの確認 (AC-31)
TEST_P(porterSendRecvFragmentJoinTest, notifies_only_messages_received_from_their_first_fragment)
{
    // Arrange
    const FragmentJoinParam &param = GetParam();
    const bool is_tcp = param.type == POTR_TYPE_TCP || param.type == POTR_TYPE_TCP_BIDIR;
    potr_global_config global = {};
    potr_service_def service = {};
    potr_context *receiver = nullptr;
    raw_sender sender;
    std::vector<uint16_t> ports;
    const std::vector<std::pair<uint16_t, std::string>> elements = {{POTR_FLAG_MORE_FRAG | POTR_FLAG_CONTINUATION, "b"},
                                                                    {POTR_FLAG_CONTINUATION, "c"},
                                                                    {0U, "X"},
                                                                    {POTR_FLAG_MORE_FRAG, "Y"},
                                                                    {POTR_FLAG_CONTINUATION, "Z"}};
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_received.clear();
    }

    // [状態] - 宛先と送信元のポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    porter_test_init_global_time_settings(global);

    // [状態] - 相手が FIN に応答しないため、閉じる期限を 0 秒とする。
    global.close_timeout = porter_test_time_setting_ms(0U);
    porter_test_init_service_time_settings(service);
    global.window_size = 16U;
    global.max_payload = 1376U;
    global.max_message_size = 8192U;
    global.send_queue_depth = 64U;
    service.service_id = kServiceId;
    service.type = param.type;
    service.max_peers = 4U;
    service.dst_port = ports[0];
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    if (param.type != POTR_TYPE_UNICAST_BIDIR_N1)
    {
        service.src_port = is_tcp ? static_cast<uint16_t>(0U) : ports[1];
        cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    }

    // [状態] - param の種別の受信側を開く。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         record_event, &receiver, nullptr));

    // [状態] - 相手を演じる送信側を用意する。
    // [状態確認] - sender.open() の戻り値が true であること。
    ASSERT_TRUE(sender.open(is_tcp, ports[1], ports[0]));

    // Pre-Assert

    // Act
    // [手順] - 全経路の受信が正常で、次の通番が param.first_seq であることを示す PING を送信する。
    // [状態確認] - PING の sender.send() の戻り値が true であること。
    ASSERT_TRUE(
        sender.send(POTR_FLAG_PING, param.first_seq, std::vector<uint8_t>(POTR_MAX_PATH, POTR_PING_STATE_NORMAL)));

    for (uint32_t i = 0U; i < elements.size(); i++)
    {
        std::vector<uint8_t> payload(POTR_PAYLOAD_ELEM_HDR_SIZE, 0U);
        put_be(payload, 0U, elements[i].first, 2U);
        put_be(payload, POTR_ELEM_HDR_PLEN_OFF, elements[i].second.size(), 4U);
        payload.insert(payload.end(), elements[i].second.begin(), elements[i].second.end());

        // [手順] - 途中の断片 (通番 param.first_seq)、最後の断片、分割しない "X"、2 個に分割した "YZ" を順に送信する。
        // [状態確認] - DATA の sender.send() の戻り値が true であること。
        ASSERT_TRUE(sender.send(POTR_FLAG_DATA, param.first_seq + i, payload));
    }

    std::vector<std::string> received;

    {
        std::unique_lock<std::mutex> lock(s_mutex);

        // [手順] - "YZ" が通知されるまで待機する。
        s_changed.wait_for(lock, std::chrono::seconds(10),
                           [] { return !s_received.empty() && s_received.back() == "YZ"; });
        received = s_received;
    }

    // Assert
    // [確認_正常系 回数=PARAM] - received が、"X" と "YZ" だけであること。
    EXPECT_EQ(std::vector<std::string>({"X", "YZ"}), received);

    // Cleanup
    // 相手を演じる側が FIN に応答しないため、tcp_bidir では期限切れを返す。
    (void)potr_service_close(receiver);
}

INSTANTIATE_TEST_SUITE_P(Types, porterSendRecvFragmentJoinTest,
                         Values(FragmentJoinParam{"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 12U},
                                FragmentJoinParam{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 12U},
                                FragmentJoinParam{"tcp", POTR_TYPE_TCP, 0U},
                                FragmentJoinParam{"tcp_bidir", POTR_TYPE_TCP_BIDIR, 0U}),
                         [](const TestParamInfo<FragmentJoinParam> &param_info)
                         { return std::string(param_info.param.name); });
