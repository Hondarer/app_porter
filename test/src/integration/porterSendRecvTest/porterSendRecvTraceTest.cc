/**
 *******************************************************************************
 *  @file           porterSendRecvTraceTest.cc
 *  @brief          実ソケットによる送受信を、通信記録の記録ファイルで検証します。
 *
 *******************************************************************************
 */
#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter_test_trace_file.h>
#include <porter_test_udp_relay.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/utc_time.h>
#include <cplat/crt/string.h>
#include <porter/protocol/packet.h>
#include <porter/trace/trace_point.h>
#include <porter/trace/trace_record.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{
std::mutex s_mutex;
std::condition_variable s_cv;
int s_receiver_data_count = 0;
std::vector<uint8_t> s_receiver_last_data;
bool s_receiver_connected = false;
bool s_receiver_disconnected = false;
bool s_sender_connected = false;

void receiver_callback(int64_t, potr_peer_id, potr_event event, const void *data, size_t len)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_DATA)
    {
        const uint8_t *bytes = static_cast<const uint8_t *>(data);

        s_receiver_data_count++;
        s_receiver_last_data.assign(bytes, bytes + len);
    }
    else if (event == POTR_EVENT_CONNECTED)
    {
        s_receiver_connected = true;
    }
    else if (event == POTR_EVENT_DISCONNECTED)
    {
        s_receiver_disconnected = true;
    }

    s_cv.notify_all();
}

void sender_callback(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_CONNECTED)
    {
        s_sender_connected = true;
    }

    s_cv.notify_all();
}

bool wait_for(const std::function<bool()> &condition, int seconds = 10)
{
    std::unique_lock<std::mutex> lock(s_mutex);
    return s_cv.wait_for(lock, std::chrono::seconds(seconds), condition);
}

using packet_entry = porter_test_trace_packet;

class porterSendRecvTraceTest : public Test
{
  protected:
    potr_context *sender = nullptr;
    potr_context *receiver = nullptr;
    std::vector<uint16_t> ports;
    std::filesystem::path root;
    std::string sender_trace_path;
    std::string receiver_trace_path;
    std::string sender_out;
    std::string receiver_out;

    // [サブ手順 名前=porterSendRecvTraceTest.SetUp]
    void SetUp() override
    {
        const TestInfo *info = UnitTest::GetInstance()->current_test_info();

        // [状態] - 通信に使うポートを allocateTestPorts() で 2 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(2U, ports));

        // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());

        // [状態] - 送信側と受信側の専用ファイルと、記録ファイルの出力先のディレクトリを、テストごとの作業ディレクトリに用意する。
        // 値パラメーター化テストの名前に含まれる区切りで、作業ディレクトリの階層が増えないようにする。
        std::string test_name = info->name();
        std::replace(test_name.begin(), test_name.end(), '/', '_');
        root = std::filesystem::absolute("tmp_trace_" + test_name);
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root / "sender");
        std::filesystem::create_directories(root / "receiver");
        sender_out = (root / "sender").generic_string();
        receiver_out = (root / "receiver").generic_string();
        sender_trace_path = (root / "sender.trace.jsonc").string();
        receiver_trace_path = (root / "receiver.trace.jsonc").string();

        std::lock_guard<std::mutex> lock(s_mutex);
        s_receiver_data_count = 0;
        s_receiver_last_data.clear();
        s_receiver_connected = false;
        s_receiver_disconnected = false;
        s_sender_connected = false;
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterSendRecvTraceTest.TearDown]
    void TearDown() override
    {
        if (sender != nullptr)
        {
            (void)potr_service_close(sender);
        }

        if (receiver != nullptr)
        {
            (void)potr_service_close(receiver);
        }

        std::filesystem::remove_all(root);
    }
    // [サブ手順終了]

    /* 方向と種別のフラグが一致し、再送の印がない記録を、順に返す。 */
    static std::vector<packet_entry> select(const std::vector<packet_entry> &entries, uint8_t direction, uint16_t flag)
    {
        std::vector<packet_entry> selected;

        for (const packet_entry &e : entries)
        {
            if (e.direction == direction && (e.packet_flags & flag) != 0U &&
                (e.record_flags & POTR_TRACE_RECORD_FLAG_RETRANSMIT) == 0U)
            {
                selected.push_back(e);
            }
        }

        return selected;
    }

    /* ディレクトリにあるファイルの内容を、つないで返す。 */
    static std::string read_all_bytes(const std::string &directory)
    {
        std::string bytes;

        for (const auto &item : std::filesystem::directory_iterator(directory))
        {
            std::ifstream stream(item.path(), std::ios::binary);
            bytes.append(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
        }

        return bytes;
    }

    static std::vector<uint32_t> seqs_of(const std::vector<packet_entry> &entries)
    {
        std::vector<uint32_t> seqs;

        for (const packet_entry &e : entries)
        {
            seqs.push_back(e.seq_num);
        }

        return seqs;
    }

    /* UTC の現在時刻を、1970 年からのナノ秒で返す。取得できない場合は、テストを失敗させる。 */
    static int64_t utc_now_ns()
    {
        cplat_utc_time now = {};

        EXPECT_EQ(CPLAT_OK, cplat_utc_time_now(&now));

        return now.tv_sec * INT64_C(1000000000) + now.tv_nsec;
    }

    /* 単調時計の現在時刻をナノ秒で返す。取得できない場合は、テストを失敗させる。 */
    static int64_t monotonic_now_ns()
    {
        cplat_monotonic_time now = {};

        EXPECT_EQ(CPLAT_OK, cplat_monotonic_time_now(&now));

        return now.tv_sec * INT64_C(1000000000) + now.tv_nsec;
    }

    static bool all_ok(const std::vector<packet_entry> &entries)
    {
        return std::all_of(entries.begin(), entries.end(),
                           [](const packet_entry &e) { return e.result == POTR_TRACE_RESULT_OK; });
    }

    /* entries の中で、種別のフラグ flag を持つ最初の記録の位置を返す。ない場合は entries.size() を返す。 */
    static size_t first_index(const std::vector<packet_entry> &entries, uint8_t direction, uint16_t flag)
    {
        for (size_t i = 0U; i < entries.size(); i++)
        {
            if (entries[i].direction == direction && (entries[i].packet_flags & flag) != 0U)
            {
                return i;
            }
        }

        return entries.size();
    }

    static size_t last_index(const std::vector<packet_entry> &entries, uint8_t direction, uint16_t flag)
    {
        size_t found = entries.size();

        for (size_t i = 0U; i < entries.size(); i++)
        {
            if (entries[i].direction == direction && (entries[i].packet_flags & flag) != 0U)
            {
                found = i;
            }
        }

        return found;
    }
};

const uint8_t kSend = static_cast<uint8_t>(POTR_TRACE_DIRECTION_SEND);
const uint8_t kRecv = static_cast<uint8_t>(POTR_TRACE_DIRECTION_RECV);
} // namespace

// UDP の 1:1 通信で、データグラムごとの送受信と、サービスを閉じるときの FIN が記録ファイルに残ることの確認
// potr-req: id=POTR-TRACE-FUNC-071; uuid=6a81c298-d629-457e-b6ee-9e4a85c30132
// potr-req: id=POTR-TRACE-FUNC-025; uuid=16da5c46-7739-45d9-8064-9b3dea60f52c
// potr-req: id=POTR-TRACE-FUNC-002; uuid=6d349dd1-7b2e-4b7f-a1b7-bf3fae7c4883
TEST_F(porterSendRecvTraceTest, udp_data_and_fin_are_recorded_on_both_sides)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTraceTest.SetUp]
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    const uint8_t message[8] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    global.window_size = 16;
    global.max_payload = 512;
    global.max_message_size = 8192;
    global.send_queue_depth = 16;
    service.service_id = 7301;
    service.type = POTR_TYPE_UNICAST;
    service.src_port = ports[0];
    service.dst_port = ports[1];
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    // [状態] - 送信側と受信側のそれぞれに、記録を有効にした専用ファイルを用意する。
    porter_test_write_trace_config(sender_trace_path, service.service_id, sender_out);
    porter_test_write_trace_config(receiver_trace_path, service.service_id, receiver_out);

    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, receiver_trace_path.c_str()));

    // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, nullptr,
                                         &sender, sender_trace_path.c_str()));

    // Pre-Assert

    // Act
    for (int i = 0; i < 3; i++)
    {
        // [手順] - 8 バイトのメッセージを、送出の完了を待つ指定で 3 回送る。
        // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK,
                  potr_service_send(sender, POTR_PEER_NA, message, sizeof(message), POTR_SEND_BLOCKING, nullptr));
    }

    // [状態確認] - 受信側が 3 件のメッセージを受け取ること。
    ASSERT_TRUE(wait_for([] { return s_receiver_data_count == 3; }));
    int sender_close = potr_service_close(sender); // [手順] - 送信側のサービスを閉じる。
    sender = nullptr;

    // [手順] - 受信側が切断の通知 (FIN の受信) を受け取るまで待つ。
    bool disconnected = wait_for([] { return s_receiver_disconnected; });
    int receiver_close = potr_service_close(receiver); // [手順] - 受信側のサービスを閉じる。
    receiver = nullptr;

    // Assert
    EXPECT_EQ(POTR_OK, sender_close);   // [確認_正常系] - 送信側の potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_TRUE(disconnected);          // [確認_正常系] - 受信側が切断の通知を受け取ること。
    EXPECT_EQ(POTR_OK, receiver_close); // [確認_正常系] - 受信側の potr_service_close() の戻り値が POTR_OK であること。
    std::vector<packet_entry> sent = porter_test_read_trace_packets(sender_out);
    std::vector<packet_entry> received = porter_test_read_trace_packets(receiver_out);
    std::vector<packet_entry> sent_data = select(sent, kSend, POTR_FLAG_DATA);
    std::vector<packet_entry> sent_fin = select(sent, kSend, POTR_FLAG_FIN);
    std::vector<packet_entry> received_data = select(received, kRecv, POTR_FLAG_DATA);
    std::vector<packet_entry> received_fin = select(received, kRecv, POTR_FLAG_FIN);

    // [確認_正常系] - 送信側の記録に、DATA の送信が 3 件 (データグラムごとに 1 件) あること。
    EXPECT_EQ(3U, sent_data.size());
    EXPECT_TRUE(all_ok(sent_data)); // [確認_正常系] - DATA の送信の結果が、すべて成功であること。

    // [確認_正常系] - DATA の送信の記録の相手のポートが、宛先のポートであること。
    EXPECT_TRUE(std::all_of(sent_data.begin(), sent_data.end(),
                            [this](const packet_entry &e) { return e.peer_port == ports[1]; }));

    // [確認_正常系] - DATA の送信の記録に、本文が保存されていること。
    EXPECT_TRUE(std::all_of(sent_data.begin(), sent_data.end(), [](const packet_entry &e) { return e.saved > 0U; }));
    EXPECT_EQ(1U, sent_fin.size()); // [確認_正常系] - 送信側の記録に、FIN の送信が 1 件あること。
    EXPECT_TRUE(all_ok(sent_fin));  // [確認_正常系] - FIN の送信の結果が成功であること。

    // [確認_正常系] - FIN の送信の記録が、最後の DATA の送信の記録より後にあること。
    EXPECT_GT(first_index(sent, kSend, POTR_FLAG_FIN), last_index(sent, kSend, POTR_FLAG_DATA));
    EXPECT_EQ(3U, received_data.size()); // [確認_正常系] - 受信側の記録に、DATA の受信が 3 件あること。
    EXPECT_TRUE(all_ok(received_data));  // [確認_正常系] - DATA の受信の結果が、すべて受け入れであること。

    // [確認_正常系] - 受信側の DATA の記録のパケット通番が、送信側の記録と一致すること。
    EXPECT_EQ(seqs_of(sent_data), seqs_of(received_data));
    EXPECT_EQ(1U, received_fin.size()); // [確認_正常系] - 受信側の記録に、FIN の受信が 1 件あること。
    EXPECT_TRUE(all_ok(received_fin));  // [確認_正常系] - FIN の受信の結果が受け入れであること。
}

// TCP の通信で、フレームごとの送受信と、サービスを閉じるときの FIN と FIN_ACK が記録ファイルに残ることの確認
// potr-req: id=POTR-TRACE-FUNC-071; uuid=6a81c298-d629-457e-b6ee-9e4a85c30132
// potr-req: id=POTR-TRACE-FUNC-025; uuid=16da5c46-7739-45d9-8064-9b3dea60f52c
TEST_F(porterSendRecvTraceTest, tcp_frames_fin_and_fin_ack_are_recorded_on_both_sides)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTraceTest.SetUp]
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    const uint8_t message[8] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    global.window_size = 16;
    global.max_payload = 512;
    global.max_message_size = 8192;
    global.send_queue_depth = 16;
    global.close_timeout = porter_test_time_setting_ms(10000U);
    service.service_id = 7302;
    service.type = POTR_TYPE_TCP_BIDIR;
    service.dst_port = ports[0];
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    // [状態] - 送信側と受信側のそれぞれに、記録を有効にした専用ファイルを用意する。
    porter_test_write_trace_config(sender_trace_path, service.service_id, sender_out);
    porter_test_write_trace_config(receiver_trace_path, service.service_id, receiver_out);

    // [状態確認] - 受信側 (接続を待ち受ける側) の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, receiver_trace_path.c_str()));

    // [状態確認] - 送信側 (接続する側) の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         sender_callback, &sender, sender_trace_path.c_str()));

    // [状態確認] - 送信側と受信側の両方が接続の通知を受け取ること。
    ASSERT_TRUE(wait_for([] { return s_sender_connected && s_receiver_connected; }));

    // Pre-Assert

    // Act
    for (int i = 0; i < 3; i++)
    {
        // [手順] - 8 バイトのメッセージを、送出の完了を待つ指定で 3 回送る。
        // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK,
                  potr_service_send(sender, POTR_PEER_NA, message, sizeof(message), POTR_SEND_BLOCKING, nullptr));
    }

    // [状態確認] - 受信側が 3 件のメッセージを受け取ること。
    ASSERT_TRUE(wait_for([] { return s_receiver_data_count == 3; }));
    int sender_close = potr_service_close(sender); // [手順] - 送信側のサービスを閉じる (FIN を送り、FIN_ACK を待つ)。
    sender = nullptr;
    int receiver_close = potr_service_close(receiver); // [手順] - 受信側のサービスを閉じる。
    receiver = nullptr;

    // Assert
    EXPECT_EQ(POTR_OK, sender_close); // [確認_正常系] - 送信側の potr_service_close() の戻り値が POTR_OK であること。

    // [確認_正常系] - 受信側の potr_service_close() が、相手の FIN の受理の後の終了として POTR_OK を返すこと。
    EXPECT_EQ(POTR_OK, receiver_close);
    std::vector<packet_entry> connector = porter_test_read_trace_packets(sender_out);
    std::vector<packet_entry> listener = porter_test_read_trace_packets(receiver_out);
    std::vector<packet_entry> sent_data = select(connector, kSend, POTR_FLAG_DATA);
    std::vector<packet_entry> received_data = select(listener, kRecv, POTR_FLAG_DATA);
    std::vector<packet_entry> sent_fin = select(connector, kSend, POTR_FLAG_FIN);
    std::vector<packet_entry> received_fin = select(listener, kRecv, POTR_FLAG_FIN);
    std::vector<packet_entry> sent_fin_ack = select(listener, kSend, POTR_FLAG_FIN_ACK);
    std::vector<packet_entry> received_fin_ack = select(connector, kRecv, POTR_FLAG_FIN_ACK);

    // [確認_正常系] - 送信側の記録に、DATA の送信が 3 件 (フレームごとに 1 件) あること。
    EXPECT_EQ(3U, sent_data.size());
    EXPECT_TRUE(all_ok(sent_data));      // [確認_正常系] - DATA の送信の結果が、すべて成功であること。
    EXPECT_EQ(3U, received_data.size()); // [確認_正常系] - 受信側の記録に、DATA の受信が重複なく 3 件あること。
    EXPECT_TRUE(all_ok(received_data));  // [確認_正常系] - DATA の受信の結果が、すべて受け入れであること。

    // [確認_正常系] - 受信側の DATA の記録のパケット通番が、送信側の記録と一致すること。
    EXPECT_EQ(seqs_of(sent_data), seqs_of(received_data));

    // [確認_正常系] - 送信側の DATA の記録の相手のポートが、待ち受けのポートであること。
    EXPECT_TRUE(std::all_of(sent_data.begin(), sent_data.end(),
                            [this](const packet_entry &e) { return e.peer_port == ports[0]; }));
    EXPECT_EQ(1U, sent_fin.size());         // [確認_正常系] - 送信側の記録に、FIN の送信が 1 件あること。
    EXPECT_TRUE(all_ok(sent_fin));          // [確認_正常系] - FIN の送信の結果が成功であること。
    EXPECT_EQ(1U, received_fin.size());     // [確認_正常系] - 受信側の記録に、FIN の受信が 1 件あること。
    EXPECT_TRUE(all_ok(received_fin));      // [確認_正常系] - FIN の受信の結果が受け入れであること。
    EXPECT_EQ(1U, sent_fin_ack.size());     // [確認_正常系] - 受信側の記録に、FIN_ACK の送信が 1 件あること。
    EXPECT_TRUE(all_ok(sent_fin_ack));      // [確認_正常系] - FIN_ACK の送信の結果が成功であること。
    EXPECT_EQ(1U, received_fin_ack.size()); // [確認_正常系] - 送信側の記録に、FIN_ACK の受信が 1 件あること。
    EXPECT_TRUE(all_ok(received_fin_ack));  // [確認_正常系] - FIN_ACK の受信の結果が受け入れであること。

    // [確認_正常系] - 受信側の記録で、FIN の受信が FIN_ACK の送信より前にあること。
    EXPECT_LT(first_index(listener, kRecv, POTR_FLAG_FIN), first_index(listener, kSend, POTR_FLAG_FIN_ACK));
}

// 暗号化した通信の全文の記録に、平文の指定がなければ本文の目印も鍵も残らず、平文の指定がある場合だけ本文の目印が残ることの確認
// potr-req: id=POTR-TRACE-FUNC-035; uuid=58c26219-c117-49d7-b7bb-12599798d773
TEST_F(porterSendRecvTraceTest, encrypted_body_is_not_recorded_as_plaintext_unless_requested)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTraceTest.SetUp]
    const std::string marker = "PORTER-TRACE-SECRET-MARKER-0123456789";
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    global.window_size = 16;
    global.max_payload = 512;
    global.max_message_size = 8192;
    global.send_queue_depth = 16;
    service.service_id = 7303;
    service.type = POTR_TYPE_UNICAST;
    service.src_port = ports[0];
    service.dst_port = ports[1];
    service.encrypt_enabled = 1;

    for (size_t i = 0U; i < sizeof(service.encrypt_key); i++)
    {
        service.encrypt_key[i] = static_cast<uint8_t>(0xC3U ^ (i * 13U));
    }

    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    // [状態] - 事前共有鍵で暗号化する unicast とし、送信側は平文の指定なし、受信側は平文の指定ありで、全文を記録する専用ファイルを用意する。
    porter_test_write_trace_config(sender_trace_path, service.service_id, sender_out);

    {
        std::ofstream stream(receiver_trace_path, std::ios::binary | std::ios::trunc);
        stream << R"({ "7303": { "verbosity": "full", "plaintext": true, "output_dir": ")" << receiver_out
               << R"(" } })";
    }

    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, receiver_trace_path.c_str()));

    // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, nullptr,
                                         &sender, sender_trace_path.c_str()));

    // Pre-Assert

    // Act
    // [手順] - 目印を含むメッセージを、送出の完了を待つ指定で送る。
    // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_send(sender, POTR_PEER_NA, marker.data(), marker.size(), POTR_SEND_BLOCKING, nullptr));

    // [状態確認] - 受信側がメッセージを受け取ること。
    ASSERT_TRUE(wait_for([] { return s_receiver_data_count == 1; }));
    (void)potr_service_close(sender);
    sender = nullptr;
    (void)potr_service_close(receiver);
    receiver = nullptr; // [手順] - 送信側と受信側のサービスを閉じる。
    const std::string key(reinterpret_cast<const char *>(service.encrypt_key), sizeof(service.encrypt_key));

    // [手順] - 両方の記録ファイルの内容を読む。
    const std::string sent = read_all_bytes(sender_out);
    const std::string received = read_all_bytes(receiver_out);

    // Assert
    // [確認_正常系] - 送信側の記録に、DATA の送信があること。
    EXPECT_FALSE(select(porter_test_read_trace_packets(sender_out), kSend, POTR_FLAG_DATA).empty());

    // [確認_正常系] - 平文の指定がない送信側の記録に、本文の目印がないこと。
    EXPECT_EQ(std::string::npos, sent.find(marker));

    // [確認_正常系] - 平文の指定がある受信側の記録に、目印があること。
    EXPECT_NE(std::string::npos, received.find(marker));
    EXPECT_EQ(std::string::npos, sent.find(key));     // [確認_正常系] - 送信側の記録に、鍵がないこと。
    EXPECT_EQ(std::string::npos, received.find(key)); // [確認_正常系] - 受信側の記録に、鍵がないこと。
}
// [サブ手順参照 名前=porterSendRecvTraceTest.TearDown]

// 専用ファイルのパスを指定しないサービスでは、相手が記録していても記録ファイルを作らないことの確認
// potr-req: id=POTR-TRACE-FUNC-002; uuid=6d349dd1-7b2e-4b7f-a1b7-bf3fae7c4883
TEST_F(porterSendRecvTraceTest, service_without_trace_path_writes_no_file)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTraceTest.SetUp]
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    const uint8_t message[8] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    global.window_size = 16;
    global.max_payload = 512;
    global.max_message_size = 8192;
    global.send_queue_depth = 16;
    service.service_id = 7303;
    service.type = POTR_TYPE_UNICAST;
    service.src_port = ports[0];
    service.dst_port = ports[1];
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    // [状態] - 送信側と受信側の出力先を指す専用ファイルを用意する (送信側の専用ファイルは、開くときに指定しない)。
    porter_test_write_trace_config(sender_trace_path, service.service_id, sender_out);
    porter_test_write_trace_config(receiver_trace_path, service.service_id, receiver_out);

    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, receiver_trace_path.c_str()));

    // [状態確認] - 最後の引数に nullptr を指定した送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, nullptr,
                                         &sender, nullptr));

    // Pre-Assert

    // Act
    // [手順] - 8 バイトのメッセージを 1 回送る。
    int send_result = potr_service_send(sender, POTR_PEER_NA, message, sizeof(message), POTR_SEND_BLOCKING, nullptr);
    bool delivered = wait_for([] { return s_receiver_data_count == 1; }); // [手順] - 受信側が受け取るまで待つ。
    int sender_close = potr_service_close(sender);                        // [手順] - 送信側のサービスを閉じる。
    sender = nullptr;
    int receiver_close = potr_service_close(receiver); // [手順] - 受信側のサービスを閉じる。
    receiver = nullptr;

    // Assert
    EXPECT_EQ(POTR_OK, send_result);    // [確認_正常系] - potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_TRUE(delivered);             // [確認_正常系] - 受信側がメッセージを受け取ること。
    EXPECT_EQ(POTR_OK, sender_close);   // [確認_正常系] - 送信側の potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, receiver_close); // [確認_正常系] - 受信側の potr_service_close() の戻り値が POTR_OK であること。

    // [確認_正常系] - 送信側の出力先に、記録ファイルが作られないこと。
    EXPECT_TRUE(std::filesystem::is_empty(sender_out));

    // [確認_正常系] - 受信側の記録に、DATA の受信が 1 件あること。
    EXPECT_EQ(1U, select(porter_test_read_trace_packets(receiver_out), kRecv, POTR_FLAG_DATA).size());
}

namespace
{

/** 自局の max_payload が小さい受信者へ、既定の max_payload の送信者から送る組です。 */
struct SmallReceiverParam
{
    const char *name;
    potr_type type;
    int is_bidir;
    size_t expected_long_payload; /* 5,000 バイトのメッセージの、1 件目の DATA のペイロードの長さ [byte]。 */
    size_t expected_long_packets; /* 5,000 バイトのメッセージの DATA の数の下限。 */
    size_t expected_drop_payload; /* 1,000 バイトのメッセージの、1 件目の DATA のペイロードの長さ [byte]。 */
};

void PrintTo(const SmallReceiverParam &, std::ostream *);
void PrintTo(const SmallReceiverParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type)
        << ", expected_long_payload: " << p.expected_long_payload
        << ", expected_long_packets: " << p.expected_long_packets
        << ", expected_drop_payload: " << p.expected_drop_payload;
}

} // namespace

class porterSendRecvSmallReceiverTest : public porterSendRecvTraceTest, public WithParamInterface<SmallReceiverParam>
{
};

// max_payload が 512 の受信者が、値を知る前の送信者の 1,376 バイトのパケットと、値を知った送信者の 512 バイトのパケットをすべて受け取れることの確認
// potr-req: id=POTR-MESSAGE-FUNC-009; uuid=d9ac04ac-1bdb-4f15-8300-81daeeec9f5a
TEST_P(porterSendRecvSmallReceiverTest, receiver_accepts_default_payload_of_peer)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTraceTest.SetUp]
    const SmallReceiverParam &param = GetParam();
    potr_global_config sender_global = {};
    porter_test_init_global_time_settings(sender_global);
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    std::vector<uint8_t> message(5000U);

    for (size_t i = 0U; i < message.size(); i++)
    {
        message[i] = static_cast<uint8_t>((i * 7U) & 0xFFU);
    }

    sender_global.window_size = 16;
    sender_global.max_payload = 1376;
    sender_global.max_message_size = 8192;
    sender_global.send_queue_depth = 16;

    if (param.is_bidir != 0)
    {
        // [状態] - 双方向の種別では、接続の確認のため、PING を 100 [ms] ごとに送る設定にする。
        sender_global.udp_health_interval = porter_test_time_setting_ms(100U);
        sender_global.udp_health_timeout = porter_test_time_setting_ms(10000U);
    } // [状態] - 片方向の種別では PING を送らず、送信者が、受信者の値を知る前に DATA を送るようにする。

    potr_global_config receiver_global = sender_global;

    // [状態] - 送信者の max_payload を 1,376、受信者の max_payload を 512 にする。
    receiver_global.max_payload = 512;
    service.service_id = 7304;
    service.type = param.type;
    service.src_port = (param.type == POTR_TYPE_TCP_BIDIR) ? static_cast<uint16_t>(0U) : ports[0];
    service.dst_port = ports[1];
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    // [状態] - 受信側に、記録を有効にした専用ファイルを用意する。
    porter_test_write_trace_config(receiver_trace_path, service.service_id, receiver_out);

    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&receiver_global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, receiver_trace_path.c_str()));

    // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&sender_global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         (param.is_bidir != 0) ? sender_callback : nullptr, &sender, nullptr));

    if (param.is_bidir != 0)
    {
        // [状態確認] - 双方向の種別では、送信側が接続の通知を受け取ること。
        ASSERT_TRUE(wait_for([] { return s_sender_connected; }));
    }

    // Pre-Assert

    // Act
    // [手順] - 5,000 バイトのメッセージを 1 回送る。
    int send_result =
        potr_service_send(sender, POTR_PEER_NA, message.data(), message.size(), POTR_SEND_BLOCKING, nullptr);
    bool delivered = wait_for([] { return s_receiver_data_count == 1; }); // [手順] - 受信側が受け取るまで待つ。
    (void)potr_service_close(sender);                                     // [手順] - 送信側のサービスを閉じる。
    sender = nullptr;
    (void)potr_service_close(receiver); // [手順] - 受信側のサービスを閉じる。
    receiver = nullptr;

    // Assert
    EXPECT_EQ(POTR_OK, send_result);          // [確認_正常系] - potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_TRUE(delivered);                   // [確認_正常系] - 受信側がメッセージを受け取ること。
    EXPECT_EQ(message, s_receiver_last_data); // [確認_正常系] - 受信したデータが、送ったデータと一致すること。
    std::vector<packet_entry> received = select(porter_test_read_trace_packets(receiver_out), kRecv, POTR_FLAG_DATA);

    // [確認_正常系] - 受信側の記録に、DATA の受信が param.expected_long_packets 件以上あること。
    // (片方向の種別では、送る途中で送信者が受信者の値を知ると、残りが小さく分かれるため、件数が増える)
    EXPECT_LE(param.expected_long_packets, received.size());
    EXPECT_TRUE(all_ok(received)); // [確認_正常系] - DATA の受信の結果が、すべて受け入れであること。

    // [確認_正常系] - 1 件目の DATA のペイロードが param.expected_long_payload であること。
    // (値を知る前は受信者の max_payload を超え、知った後は受信者の max_payload と一致することの確認)
    EXPECT_EQ(POTR_PACKET_HEADER_SIZE + param.expected_long_payload, received.empty() ? 0U : received[0].wire_size);
}
// [サブ手順参照 名前=porterSendRecvTraceTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Types, porterSendRecvSmallReceiverTest,
                         Values(SmallReceiverParam{"unicast", POTR_TYPE_UNICAST, 0, 1376U, 4U, 1006U},
                                SmallReceiverParam{"unicast_raw", POTR_TYPE_UNICAST_RAW, 0, 1376U, 4U, 1006U},
                                SmallReceiverParam{"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 1, 512U, 10U, 512U},
                                SmallReceiverParam{"tcp_bidir", POTR_TYPE_TCP_BIDIR, 1, 512U, 10U, 512U}),
                         [](const TestParamInfo<SmallReceiverParam> &param_info)
                         { return std::string(param_info.param.name); });

// 受信者が受け取れる長さを超えるパケットだけを、大きすぎるパケットとして記録して捨てることの確認
// potr-req: id=POTR-MESSAGE-FUNC-010; uuid=f53b2a25-53f5-4a04-a6aa-efb6f588404d
TEST_F(porterSendRecvTraceTest, raw_packet_over_receive_capacity_is_recorded_as_too_large)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTraceTest.SetUp]
    potr_global_config sender_global = {};
    porter_test_init_global_time_settings(sender_global);
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    const std::vector<uint8_t> large(1376U - POTR_PAYLOAD_ELEM_HDR_SIZE + 1U, 0xA5U);
    const std::vector<uint8_t> small(large.size() - 1U, 0x5AU);
    sender_global.window_size = 16;
    sender_global.max_payload = 3000;
    sender_global.max_message_size = 8192;
    sender_global.send_queue_depth = 16;
    potr_global_config receiver_global = sender_global;

    // [状態] - RAW の送信者の max_payload を 3,000、受信者の max_payload を 512 (受け取れる長さは 1,376) にする。
    receiver_global.max_payload = 512;
    service.service_id = 7305;
    service.type = POTR_TYPE_UNICAST_RAW;
    service.src_port = ports[0];
    service.dst_port = ports[1];
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    // [状態] - 受信側に、記録を有効にした専用ファイルを用意する。
    porter_test_write_trace_config(receiver_trace_path, service.service_id, receiver_out);

    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&receiver_global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, receiver_trace_path.c_str()));

    // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&sender_global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         nullptr, &sender, nullptr));

    // Pre-Assert

    // Act
    // [手順] - ペイロードが 1,377 バイトになるメッセージを送る。
    // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_send(sender, POTR_PEER_NA, large.data(), large.size(), POTR_SEND_BLOCKING, nullptr));

    // [手順] - ペイロードが 1,376 バイトになるメッセージを送る。
    // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_send(sender, POTR_PEER_NA, small.data(), small.size(), POTR_SEND_BLOCKING, nullptr));
    bool delivered = wait_for([] { return s_receiver_data_count > 0; }); // [手順] - 受信側が受け取るまで待つ。
    (void)potr_service_close(sender);                                    // [手順] - 送信側のサービスを閉じる。
    sender = nullptr;
    (void)potr_service_close(receiver); // [手順] - 受信側のサービスを閉じる。
    receiver = nullptr;

    // Assert
    EXPECT_TRUE(delivered);              // [確認_正常系] - 受信側がメッセージを受け取ること。
    EXPECT_EQ(1, s_receiver_data_count); // [確認_異常系] - 受け取ったメッセージが 1 件だけであること。

    // [確認_正常系] - 受け取ったデータが、受け取れる長さちょうどのデータであること。
    EXPECT_EQ(small, s_receiver_last_data);
    std::vector<packet_entry> received = select(porter_test_read_trace_packets(receiver_out), kRecv, POTR_FLAG_DATA);

    // [状態確認] - 受信側の記録に、DATA の受信が 2 件あること。
    ASSERT_EQ(2U, received.size());

    // [確認_異常系] - 1 件目の結果が POTR_TRACE_DISCARD_TOO_LARGE であること。
    EXPECT_EQ(static_cast<int>(POTR_TRACE_DISCARD_TOO_LARGE), received[0].result);

    // [確認_異常系] - 1 件目の長さが、ヘッダーが示す 1,377 バイトのペイロードを含む長さであること。
    EXPECT_EQ(POTR_PACKET_HEADER_SIZE + 1377U, received[0].wire_size);

    // [確認_正常系] - 2 件目の結果が POTR_TRACE_RESULT_OK であること。
    EXPECT_EQ(static_cast<int>(POTR_TRACE_RESULT_OK), received[1].result);
}
// [サブ手順参照 名前=porterSendRecvTraceTest.TearDown]

// max_message_size が 512 の受信者へ、1 パケットで届いた場合も分かれて届いた場合も、1,000 バイトのメッセージを渡さず、ちょうど 512 バイトを渡すことの確認
// potr-req: id=POTR-MESSAGE-FUNC-011; uuid=5ed98dfc-1856-4e98-9d96-fbe3efd90577
TEST_P(porterSendRecvSmallReceiverTest, receiver_drops_single_packet_message_over_own_limit)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTraceTest.SetUp]
    const SmallReceiverParam &param = GetParam();
    potr_global_config sender_global = {};
    porter_test_init_global_time_settings(sender_global);
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    const std::vector<uint8_t> large(1000U, 0xA5U);
    const std::vector<uint8_t> limit(512U, 0x5AU);
    sender_global.window_size = 16;
    sender_global.max_payload = 1376;
    sender_global.max_message_size = 8192;
    sender_global.send_queue_depth = 16;

    if (param.is_bidir != 0)
    {
        // [状態] - 双方向の種別では、接続の確認のため、PING を 100 [ms] ごとに送る設定にする。
        sender_global.udp_health_interval = porter_test_time_setting_ms(100U);
        sender_global.udp_health_timeout = porter_test_time_setting_ms(10000U);
    } // [状態] - 片方向の種別では PING を送らず、送信者が、受信者の値を知る前に DATA を送るようにする。

    potr_global_config receiver_global = sender_global;

    // [状態] - 受信者の max_payload と max_message_size を 512 にする。
    receiver_global.max_payload = 512;
    receiver_global.max_message_size = 512;
    service.service_id = 7306;
    service.type = param.type;
    service.src_port = (param.type == POTR_TYPE_TCP_BIDIR) ? static_cast<uint16_t>(0U) : ports[0];
    service.dst_port = ports[1];
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    // [状態] - 受信側に、記録を有効にした専用ファイルを用意する。
    porter_test_write_trace_config(receiver_trace_path, service.service_id, receiver_out);

    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&receiver_global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, receiver_trace_path.c_str()));

    // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&sender_global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         (param.is_bidir != 0) ? sender_callback : nullptr, &sender, nullptr));

    if (param.is_bidir != 0)
    {
        // [状態確認] - 双方向の種別では、送信側が接続の通知を受け取ること。
        ASSERT_TRUE(wait_for([] { return s_sender_connected; }));
    }

    // Pre-Assert

    // Act
    // [手順] - 受信者の上限を超える 1,000 バイトのメッセージを送る。
    // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_send(sender, POTR_PEER_NA, large.data(), large.size(), POTR_SEND_BLOCKING, nullptr));

    // [手順] - 受信者の上限ちょうどの 512 バイトのメッセージを送る。
    // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_send(sender, POTR_PEER_NA, limit.data(), limit.size(), POTR_SEND_BLOCKING, nullptr));
    bool delivered = wait_for([] { return s_receiver_data_count > 0; }); // [手順] - 受信側が受け取るまで待つ。
    (void)potr_service_close(sender);                                    // [手順] - 送信側のサービスを閉じる。
    sender = nullptr;
    (void)potr_service_close(receiver); // [手順] - 受信側のサービスを閉じる。
    receiver = nullptr;

    // Assert
    EXPECT_TRUE(delivered);                 // [確認_正常系] - 受信側がメッセージを受け取ること。
    EXPECT_EQ(1, s_receiver_data_count);    // [確認_異常系] - 受け取ったメッセージが 1 件だけであること。
    EXPECT_EQ(limit, s_receiver_last_data); // [確認_正常系] - 受け取ったデータが、512 バイトのデータであること。
    std::vector<packet_entry> received = select(porter_test_read_trace_packets(receiver_out), kRecv, POTR_FLAG_DATA);

    // [確認_正常系] - 1 件目の DATA のペイロードが param.expected_drop_payload であること。
    // (片方向の種別では 1,000 バイトが 1 パケットで、双方向の種別では分かれて届いたことの確認)
    EXPECT_EQ(POTR_PACKET_HEADER_SIZE + param.expected_drop_payload, received.empty() ? 0U : received[0].wire_size);
    EXPECT_TRUE(all_ok(received)); // [確認_正常系] - DATA の受信の結果が、すべて受け入れであること。
}
// [サブ手順参照 名前=porterSendRecvTraceTest.TearDown]

// 送信側と受信側のすべての記録の UTC と単調時計の時刻が、サービスを開く前と閉じた後に取得した時刻の範囲に入ることの確認
// 範囲の両端を、記録と同じ時計で測るため、処理に時間がかかっても結果は変わらない。
// potr-req: id=POTR-TRACE-FUNC-026; uuid=7ebf92dc-07a9-42f9-8ce0-4be1b6c0854c
TEST_F(porterSendRecvTraceTest, records_are_stamped_between_open_and_close)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTraceTest.SetUp]
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def service = {};
    porter_test_init_service_time_settings(service);
    const uint8_t message[8] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    global.window_size = 16;
    global.max_payload = 512;
    global.max_message_size = 8192;
    global.send_queue_depth = 16;
    service.service_id = 7306;
    service.type = POTR_TYPE_UNICAST;
    service.src_port = ports[0];
    service.dst_port = ports[1];
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

    // [状態] - 送信側と受信側のそれぞれに、記録を有効にした専用ファイルを用意する。
    porter_test_write_trace_config(sender_trace_path, service.service_id, sender_out);
    porter_test_write_trace_config(receiver_trace_path, service.service_id, receiver_out);

    // Pre-Assert

    // Act
    const int64_t utc_before = utc_now_ns();
    const int64_t monotonic_before = monotonic_now_ns(); // [手順] - UTC と単調時計の時刻を取得する。

    // [手順] - 受信側のサービスを開く。
    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, receiver_trace_path.c_str()));

    // [手順] - 送信側のサービスを開く。
    // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, nullptr,
                                         &sender, sender_trace_path.c_str()));

    // [手順] - 8 バイトのメッセージを、送出の完了を待つ指定で送る。
    // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(sender, POTR_PEER_NA, message, sizeof(message), POTR_SEND_BLOCKING, nullptr));

    // [状態確認] - 受信側がメッセージを受け取ること。
    ASSERT_TRUE(wait_for([] { return s_receiver_data_count == 1; }));
    (void)potr_service_close(sender);
    sender = nullptr;
    (void)potr_service_close(receiver);
    receiver = nullptr; // [手順] - 送信側と受信側のサービスを閉じる。
    const int64_t monotonic_after = monotonic_now_ns();
    const int64_t utc_after = utc_now_ns(); // [手順] - 単調時計と UTC の時刻を取得する。

    // Assert
    for (const std::string &directory : {sender_out, receiver_out})
    {
        SCOPED_TRACE(directory);
        std::vector<int64_t> utc;
        std::vector<int64_t> monotonic;

        for (const packet_entry &e : porter_test_read_trace_packets(directory))
        {
            utc.push_back(e.utc_ns);
            monotonic.push_back(e.monotonic_ns);
        }

        EXPECT_FALSE(utc.empty()); // [確認_正常系 回数=2] - 記録があること。

        // [確認_正常系 回数=2] - すべての記録の UTC が、取得した 2 つの時刻の範囲に入ること。
        EXPECT_THAT(utc, Each(AllOf(Ge(utc_before), Le(utc_after))));

        // [確認_正常系 回数=2] - すべての記録の単調時計の時刻が、取得した 2 つの時刻の範囲に入ること。
        EXPECT_THAT(monotonic, Each(AllOf(Ge(monotonic_before), Le(monotonic_after))));
    }
}
// [サブ手順参照 名前=porterSendRecvTraceTest.TearDown]

// 暗号化した通信で、本文の保存を許可した受信報告とフロー制御パケットの本文が、平文の指定がある記録に平文で残ることの確認
// potr-req: id=POTR-TRACE-FUNC-033; uuid=2a4cb776-019e-4e26-b079-cbedb479715d
// potr-req: id=POTR-TRACE-FUNC-035; uuid=58c26219-c117-49d7-b7bb-12599798d773
TEST_F(porterSendRecvTraceTest, allowed_control_bodies_are_recorded_as_plaintext)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTraceTest.SetUp]
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    potr_service_def sender_service = {};
    porter_test_init_service_time_settings(sender_service);
    std::vector<uint16_t> relay_ports;
    int reports = 0;       /* 中継した受信報告の件数。s_mutex で保護する */
    int flow_controls = 0; /* 中継したフロー制御パケットの件数。s_mutex で保護する */

    // [状態] - 中継役が使うポートを allocateTestPorts() で 4 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(4U, relay_ports));
    global.window_size = 16;
    global.max_payload = 512;
    global.max_message_size = 8192;
    global.send_queue_depth = 16;
    global.udp_health_interval = porter_test_time_setting_ms(100U);
    global.udp_health_timeout = porter_test_time_setting_ms(30000U);
    sender_service.service_id = 7307;
    sender_service.type = POTR_TYPE_UNICAST;
    sender_service.src_port = relay_ports[0];
    sender_service.dst_port = relay_ports[1];
    sender_service.encrypt_enabled = 1;

    for (size_t i = 0U; i < sizeof(sender_service.encrypt_key); i++)
    {
        sender_service.encrypt_key[i] = static_cast<uint8_t>(0x5AU ^ (i * 7U));
    }

    cplat_strcpy(sender_service.src_addr[0], sizeof(sender_service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(sender_service.dst_addr[0], sizeof(sender_service.dst_addr[0]), "127.0.0.1");
    potr_service_def receiver_service = sender_service;
    receiver_service.src_port = relay_ports[2];
    receiver_service.dst_port = relay_ports[3];

    // [状態] - 事前共有鍵で暗号化し、ヘルス チェックの間隔が 100 ミリ秒の unicast を用意する。
    // [状態] - 受信側に、全文、平文の指定あり、受信報告とフロー制御の本文の保存を許可する専用ファイルを用意する。
    {
        std::ofstream stream(receiver_trace_path, std::ios::binary | std::ios::trunc);
        stream
            << R"({ "7307": { "verbosity": "full", "plaintext": true, "allow_body_types": ["REPORT", "FLOW_CONTROL"], )"
            << R"("output_dir": ")" << receiver_out << R"(" } })";
    }

    porter_test_udp_relay relay(relay_ports);

    // [状態] - 2 局の間に、受信側が送った受信報告とフロー制御パケットを数え、すべてのデータグラムを渡す中継役を置く。
    // [状態確認] - 中継を開始できること。
    ASSERT_TRUE(relay.start(
        [&](porter_test_udp_relay::direction direction, const uint8_t *wire, size_t size)
        {
            if (direction == porter_test_udp_relay::b_to_a && size >= POTR_PACKET_HEADER_SIZE)
            {
                /* パケット種別は、ヘッダーの 28 バイト目から 2 バイトに、ネットワーク バイト順で入っている。 */
                const unsigned int flags = (static_cast<unsigned int>(wire[28]) << 8U) | wire[29];
                std::lock_guard<std::mutex> lock(s_mutex);

                reports += static_cast<int>((flags & POTR_FLAG_REPORT) != 0U);
                flow_controls += static_cast<int>((flags & POTR_FLAG_FLOW_CONTROL) != 0U);
                s_cv.notify_all();
            }
            return true;
        }));

    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &receiver_service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                         receiver_callback, &receiver, receiver_trace_path.c_str()));

    // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &sender_service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U,
                                         nullptr, &sender, nullptr));

    // Pre-Assert

    // Act
    // [手順] - 受信側が、受信報告とフロー制御パケットを 1 件以上送るまで待つ。
    // [状態確認] - 30 秒以内に、両方が送られること。
    ASSERT_TRUE(wait_for([&] { return reports > 0 && flow_controls > 0; }, 30));
    (void)potr_service_close(sender);
    sender = nullptr;
    (void)potr_service_close(receiver);
    receiver = nullptr; // [手順] - 送信側と受信側のサービスを閉じる。
    relay.stop();
    const std::vector<packet_entry> entries = porter_test_read_trace_packets(receiver_out);
    const std::vector<packet_entry> sent_reports = select(entries, kSend, POTR_FLAG_REPORT);

    // [手順] - 受信側の記録ファイルを読む。
    const std::vector<packet_entry> sent_flow_controls = select(entries, kSend, POTR_FLAG_FLOW_CONTROL);

    // Assert
    ASSERT_FALSE(sent_reports.empty());       // [確認_正常系] - 受信報告の送信の記録があること。
    ASSERT_FALSE(sent_flow_controls.empty()); // [確認_正常系] - フロー制御パケットの送信の記録があること。

    for (const packet_entry &e : {sent_reports[0], sent_flow_controls[0]})
    {
        SCOPED_TRACE(e.packet_flags);

        // [確認_正常系 回数=2] - 通信時の表現が、暗号化されていること。
        EXPECT_NE(0U, e.packet_flags & POTR_FLAG_ENCRYPTED);

        // [確認_正常系 回数=2] - 本文に、平文の印が付いていること。
        EXPECT_NE(0U, e.record_flags & POTR_TRACE_RECORD_FLAG_BODY_PLAINTEXT);

        // [確認_正常系 回数=2] - 保存した本文の長さが、通信時の長さから、ヘッダーと認証タグを除いた長さであること。
        EXPECT_EQ(e.wire_size - POTR_PACKET_HEADER_SIZE - POTR_CRYPTO_TAG_SIZE, e.body.size());
    }

    // [確認_正常系] - 受信報告の本文が、8 経路分の状態 (未定義、正常、異常のどれか) を並べた平文であること。
    EXPECT_THAT(sent_reports[0].body,
                AllOf(SizeIs(POTR_MAX_PATH),
                      Each(AnyOf(POTR_PING_STATE_UNDEFINED, POTR_PING_STATE_NORMAL, POTR_PING_STATE_ABNORMAL))));

    // [確認_正常系] - フロー制御パケットの本文が、6 バイトの平文であること。
    ASSERT_EQ(POTR_FLOW_CONTROL_PAYLOAD_SIZE, sent_flow_controls[0].body.size());

    // [確認_正常系] - フロー制御パケットの状態が、解除 (最初の送出上限の通知) であること。
    EXPECT_EQ(POTR_FLOW_CONTROL_STATE_RESUME, sent_flow_controls[0].body[POTR_FLOW_CTRL_OFF_STATE]);
}
// [サブ手順参照 名前=porterSendRecvTraceTest.TearDown]
