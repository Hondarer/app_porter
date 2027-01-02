#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
    #include <cplat/base/windows_sdk.h>
#endif
#include <testfw.h>
#include <mock_openssl.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter_test_trace_file.h>
#include <cplat/crt/string.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/trace/trace_point.h>
#include <porter/trace/trace_record.h>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <ostream>
#include <string>
#include <vector>
#include "certificate_test_support.h"

namespace
{

constexpr int64_t kServiceId = 9362;
constexpr const char *kMulticastGroup = "239.255.86.73";
constexpr uint8_t kKeyByte = 0x5AU;
constexpr uint32_t kLoopbackAddress = 0x7F000001U;
constexpr size_t kPayloadSize = POTR_PAYLOAD_ELEM_HDR_SIZE + 2U; /* 2 文字の本文を載せた DATA のペイロード */

/** 送信者のセッションの識別子です。 */
struct session_identity
{
    int64_t tv_sec;
    int64_t tv_nsec;
    uint32_t id;
    uint32_t _pad;
};

/** 後から採用した送信者 B のセッションです。 */
constexpr session_identity kSessionB = {2000, 500, 200U, 0U};

/** 保護の有無、古い送信者 A のセッション、期待する破棄の理由の組です。 */
struct stale_session_case
{
    const char *name;
    int is_encrypted;
    int expected_result;
    session_identity session_a;
};

void PrintTo(const stale_session_case &, std::ostream *);
void PrintTo(const stale_session_case &value, std::ostream *output)
{
    *output << "name: \"" << value.name << "\", is_encrypted: " << value.is_encrypted
            << ", expected_result: " << value.expected_result << ", session_a.tv_sec: " << value.session_a.tv_sec
            << ", session_a.tv_nsec: " << value.session_a.tv_nsec << ", session_a.id: " << value.session_a.id;
}

std::mutex s_mutex;
std::condition_variable s_changed;
std::vector<std::string> s_received;

void record_data(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    if (event != POTR_EVENT_DATA)
    {
        return;
    }

    std::lock_guard<std::mutex> lock(s_mutex);
    s_received.emplace_back(static_cast<const char *>(data), size);
    s_changed.notify_all();
}

/** text の通知が届くまで待ちます。 */
bool wait_for_data(const std::string &text)
{
    std::unique_lock<std::mutex> lock(s_mutex);

    return s_changed.wait_for(lock, std::chrono::seconds(10),
                              [&] { return !s_received.empty() && s_received.back() == text; });
}

/** 送信者のセッションを試験が決めて、マルチキャストの DATA を 1 個ずつ送ります。 */
class packet_sender
{
  public:
    packet_sender(uint16_t port, int is_encrypted) : is_encrypted_(is_encrypted)
    {
        destination_.port = cplat_hton16(port);
    }
    packet_sender(const packet_sender &) = delete;
    packet_sender &operator=(const packet_sender &) = delete;
    ~packet_sender()
    {
        if (socket_ != CPLAT_INVALID_SOCKET)
        {
            cplat_socket_close(socket_);
        }
    }

    bool open()
    {
        cplat_ipv4_endpoint local = {};

        local.address = cplat_hton32(kLoopbackAddress);

        return cplat_ipv4_parse(kMulticastGroup, &destination_.address) == CPLAT_OK &&
               cplat_socket_open(CPLAT_SOCKET_UDP, &socket_, nullptr) == CPLAT_OK &&
               cplat_socket_bind(socket_, &local, nullptr) == CPLAT_OK &&
               cplat_socket_set_multicast_interface(socket_, local.address, nullptr) == CPLAT_OK;
    }

    /** session の送信者から、2 文字の text を本文とする DATA を送ります。送出番号には seq_num と同じ値を使います。 */
    bool send(const session_identity &session, uint32_t seq_num, const char *text)
    {
        const uint32_t text_size = cplat_hton32(2U);
        uint8_t payload[kPayloadSize] = {};
        uint8_t wire[POTR_PACKET_HEADER_SIZE + kPayloadSize + POTR_CRYPTO_TAG_SIZE] = {};
        size_t wire_size = sizeof(wire);
        size_t sent = 0U;
        potr_packet packet = {};
        potr_internal_packet_session_hdr header = {};
        potr_internal_tx_session transmission = {};
        potr_internal_seal_key_spec key = {};

        std::memcpy(payload + POTR_ELEM_HDR_PLEN_OFF, &text_size, sizeof(text_size));
        std::memcpy(payload + POTR_PAYLOAD_ELEM_HDR_SIZE, text, 2U);
        header.service_id = kServiceId;
        header.session_tv_sec = session.tv_sec;
        header.session_tv_nsec = session.tv_nsec;
        header.session_id = session.id;

        if (is_encrypted_ != 0)
        {
            key.kind = POTR_INTERNAL_SEAL_KEY_PSK;
            key.dest_kind = potr_internal_psk_packet_dest(POTR_TYPE_MULTICAST, POTR_ROLE_SENDER, 1);
            std::memset(key.secret, kKeyByte, sizeof(key.secret));
            key.service_id = kServiceId;
            key.session_tv_sec = session.tv_sec;
            key.session_tv_nsec = session.tv_nsec;
            key.session_id = session.id;
        }

        potr_internal_tx_session_init(&transmission);
        transmission.next_counter_lo = seq_num;

        return potr_internal_packet_build_packed(&packet, &header, seq_num, payload, sizeof(payload), 256U) ==
                   POTR_OK &&
               potr_internal_packet_seal_derived(&transmission, &packet, &key, wire, &wire_size) == POTR_OK &&
               cplat_socket_sendto(socket_, wire, wire_size, &destination_, &sent, nullptr) == CPLAT_OK &&
               sent == wire_size;
    }

  private:
    cplat_ipv4_endpoint destination_ = {};
    cplat_socket socket_ = CPLAT_INVALID_SOCKET;
    int64_t is_encrypted_;
};

/** 受信の記録から、開始時刻と ID が session と一致する DATA を順に返します。 */
std::vector<porter_test_trace_packet> select_received(const std::vector<porter_test_trace_packet> &entries,
                                                      const session_identity &session)
{
    std::vector<porter_test_trace_packet> selected;

    for (const porter_test_trace_packet &entry : entries)
    {
        if (entry.direction == static_cast<uint8_t>(POTR_TRACE_DIRECTION_RECV) &&
            (entry.packet_flags & POTR_FLAG_DATA) != 0U && entry.session_tv_sec == session.tv_sec &&
            entry.session_tv_nsec == session.tv_nsec && entry.session_id == session.id)
        {
            selected.push_back(entry);
        }
    }

    return selected;
}

} // namespace

class certificateStaleSessionTraceTest : public testing::TestWithParam<stale_session_case>
{
  protected:
    std::filesystem::path root;

    // [サブ手順 名前=certificateStaleSessionTraceTest.SetUp]
    void SetUp() override
    {
        // [状態] - 受信側の専用ファイルと記録ファイルの出力先を、テストごとの作業ディレクトリに用意する。
        root = std::filesystem::absolute(std::string("tmp_stale_session_") + GetParam().name);
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root / "receiver");

        std::lock_guard<std::mutex> lock(s_mutex);
        s_received.clear();
    }
    // [サブ手順終了]

    // [サブ手順 名前=certificateStaleSessionTraceTest.TearDown]
    void TearDown() override
    {
        std::filesystem::remove_all(root); // [手順] - テストごとの作業ディレクトリを削除する。
    }
    // [サブ手順終了]
};

// マルチキャストの受信側が、送信者 B のセッションを採用した後に届いた、より古い送信者 A の DATA を通知せず、破棄の理由を記録ファイルに 1 件だけ残すことの確認
//
// 破棄の理由は、暗号化の有無で異なる。
// - 暗号化なし: 再送攻撃の検査は平文を対象としないため、セッションの採用判定まで進み、POTR_TRACE_DISCARD_SESSION になる。
// - 事前共有鍵: 認証の後、採用判定より前に行う再送攻撃の検査が、記録済みのセッションより古い入力を破棄するため、
//   POTR_TRACE_DISCARD_REPLAY になる。認証を通らない場合は POTR_TRACE_DISCARD_AUTHENTICATION になるため、
//   この理由は、認証を通ったことも表す。
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
// potr-req: id=POTR-SESSION-FUNC-003; uuid=c8987458-bd12-499d-a649-f7ce89b64f17
TEST_P(certificateStaleSessionTraceTest, older_session_data_is_recorded_with_reason_and_not_delivered)
{
    // Arrange
    // [サブ手順参照 名前=certificateStaleSessionTraceTest.SetUp 回数=PARAM]
    testing::NiceMock<Mock_openssl> mock_openssl;
    const stale_session_case &param = GetParam();
    const std::string config_path = (root / "receiver.trace.jsonc").string();
    const std::string output_dir = (root / "receiver").generic_string();
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    global.window_size = 16U;
    global.max_payload = 512U;
    global.max_message_size = 8192U;
    global.send_queue_depth = 16U;
    std::vector<uint16_t> ports;

    // [状態] - 受信側が使うポートを allocateTestPorts() で 1 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(1U, ports));

    // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
    // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
    ASSERT_TRUE(porter_test_start_error_trace());
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    service.service_id = kServiceId;
    service.type = POTR_TYPE_MULTICAST;
    service.dst_port = ports[0];
    service.ttl = 1U;
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.multicast_group, sizeof(service.multicast_group), kMulticastGroup);

    if (param.is_encrypted != 0)
    {
        // [状態] - param.is_encrypted が 1 の場合は、事前共有鍵で暗号化する設定にする。
        service.auth = POTR_AUTH_PSK;
        service.encrypt_enabled = 1;
        std::memset(service.encrypt_key, kKeyByte, sizeof(service.encrypt_key));
    }

    // [状態] - 本文を含む全文の記録を有効にした専用ファイルを用意する。
    porter_test_write_trace_config(config_path, kServiceId, output_dir);
    service_handle receiver;

    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         record_data, &receiver.value, config_path.c_str()));
    packet_sender sender(ports[0], param.is_encrypted);

    // [状態] - セッションを試験が決めて DATA を送るソケットを用意する。
    // [状態確認] - sender.open() の戻り値が true であること。
    ASSERT_TRUE(sender.open());

    // Pre-Assert

    // Act
    const bool sent_b1 = sender.send(kSessionB, 10U, "B1"); // [手順] - 送信者 B から通番 10 の DATA "B1" を送る。
    const bool arrived_b1 = wait_for_data("B1");            // [手順] - "B1" の通知を待つ。

    // [手順] - 送信者 A の、B より古いセッションから、通番 11 の DATA "A2" を送る。
    const bool sent_a2 = sender.send(param.session_a, 11U, "A2");

    // 受信側は届いた順に処理するため、後から送った "B3" の通知は、"A2" の処理が済んだことを表す。
    const bool sent_b3 = sender.send(kSessionB, 11U, "B3"); // [手順] - 送信者 B から通番 11 の DATA "B3" を送る。
    const bool arrived_b3 = wait_for_data("B3");            // [手順] - "B3" の通知を待つ。

    // [手順] - 受信側の potr_service_close() を呼び出し、記録ファイルを書き終える。
    const int close_result = potr_service_close(receiver.value);
    receiver.value = nullptr;

    // Assert
    EXPECT_TRUE(sent_b1);             // [確認_正常系 回数=PARAM] - sent_b1 が true であること。
    EXPECT_TRUE(arrived_b1);          // [確認_正常系 回数=PARAM] - arrived_b1 が true であること。
    EXPECT_TRUE(sent_a2);             // [確認_正常系 回数=PARAM] - sent_a2 が true であること。
    EXPECT_TRUE(sent_b3);             // [確認_正常系 回数=PARAM] - sent_b3 が true であること。
    EXPECT_TRUE(arrived_b3);          // [確認_正常系 回数=PARAM] - arrived_b3 が true であること。
    EXPECT_EQ(POTR_OK, close_result); // [確認_正常系 回数=PARAM] - potr_service_close() の戻り値が POTR_OK であること。

    // [確認_異常系 回数=PARAM] - s_received が "B1"、"B3" の順の 2 件であること。("B1" の通知が 1 回、"A2" の通知が 0 回であることの確認)
    EXPECT_EQ((std::vector<std::string>{"B1", "B3"}), s_received);
    const std::vector<porter_test_trace_packet> entries = porter_test_read_trace_packets(output_dir);
    const std::vector<porter_test_trace_packet> from_b = select_received(entries, kSessionB);
    const std::vector<porter_test_trace_packet> from_a = select_received(entries, param.session_a);

    // [状態確認] - B の開始時刻と ID を持つ DATA の受信の記録が 2 件 ("B1" と "B3") であること。
    ASSERT_EQ(2U, from_b.size());

    // [状態確認] - A の開始時刻と ID を持つ DATA の受信の記録が 1 件 ("A2") であること。
    ASSERT_EQ(1U, from_a.size());

    // [確認_正常系 回数=PARAM] - from_b[0].seq_num が 10 であること。("B1" の記録であることの確認)
    EXPECT_EQ(10U, from_b[0].seq_num);

    // [確認_正常系 回数=PARAM] - from_b[0].result が POTR_TRACE_RESULT_OK であること。
    EXPECT_EQ(static_cast<int>(POTR_TRACE_RESULT_OK), from_b[0].result);

    // [確認_正常系 回数=PARAM] - from_b[0].saved が、ヘッダーを除いた通信時の長さと一致すること。(受理した入力では本文を残す設定であることの確認)
    EXPECT_EQ(from_b[0].wire_size - POTR_PACKET_HEADER_SIZE, from_b[0].saved);

    // [確認_正常系 回数=PARAM] - from_b[1].seq_num が 11 であること。("B3" の記録であり、"B1" の記録が 1 件だけであることの確認)
    EXPECT_EQ(11U, from_b[1].seq_num);

    // [確認_異常系 回数=PARAM] - from_a[0].result が param.expected_result であること。(記録が 1 件だけのため、OK の記録が 0 件であることの確認)
    EXPECT_EQ(param.expected_result, from_a[0].result);

    // [確認_異常系 回数=PARAM] - from_a[0].saved が 0 であること。(破棄した入力の本文を残さないことの確認)
    EXPECT_EQ(0U, from_a[0].saved);
}
// [サブ手順参照 名前=certificateStaleSessionTraceTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(
    sessions, certificateStaleSessionTraceTest,
    testing::Values(
        stale_session_case{"plain_earlier_start", 0, POTR_TRACE_DISCARD_SESSION, {1000, 500, 300U, 0U}},
        stale_session_case{"plain_same_start_smaller_id", 0, POTR_TRACE_DISCARD_SESSION, {2000, 500, 100U, 0U}},
        stale_session_case{"psk_earlier_start", 1, POTR_TRACE_DISCARD_REPLAY, {1000, 500, 300U, 0U}},
        stale_session_case{"psk_same_start_smaller_id", 1, POTR_TRACE_DISCARD_REPLAY, {2000, 500, 100U, 0U}}),
    [](const testing::TestParamInfo<stale_session_case> &param_info) { return std::string(param_info.param.name); });
