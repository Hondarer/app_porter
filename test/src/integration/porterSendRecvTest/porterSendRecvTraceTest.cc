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
#include <cplat/crt/string.h>
#include <porter/trace/trace_format.h>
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
#include <string>
#include <vector>

using namespace testing;

namespace
{
std::mutex s_mutex;
std::condition_variable s_cv;
int s_receiver_data_count = 0;
bool s_receiver_connected = false;
bool s_receiver_disconnected = false;
bool s_sender_connected = false;

void receiver_callback(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_DATA)
    {
        s_receiver_data_count++;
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

uint16_t le16(const uint8_t *p)
{
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t le32(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

/* 記録ファイルから読み取った、パケットの記録 1 件です。 */
struct packet_entry
{
    uint32_t seq_num;      /* パケット通番 */
    uint32_t saved;        /* 保存した本文の長さ */
    uint16_t record_flags; /* 記録の印 */
    uint16_t packet_flags; /* パケット種別 */
    uint16_t peer_port;    /* 相手のポート */
    uint8_t direction;     /* 送受信の方向 */
    uint8_t result;        /* 結果 */
};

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
        root = std::filesystem::absolute(std::string("tmp_trace_") + info->name());
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root / "sender");
        std::filesystem::create_directories(root / "receiver");
        sender_out = (root / "sender").generic_string();
        receiver_out = (root / "receiver").generic_string();
        sender_trace_path = (root / "sender.trace.jsonc").string();
        receiver_trace_path = (root / "receiver.trace.jsonc").string();

        std::lock_guard<std::mutex> lock(s_mutex);
        s_receiver_data_count = 0;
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

    /* サービス service_id の記録を、詳細度を全文として有効にする専用ファイルを書く。 */
    static void write_trace_config(const std::string &path, int64_t service_id, const std::string &output_dir)
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << "{ \"" << service_id << "\": { \"enabled\": true, \"output_dir\": \"" << output_dir
            << "\", \"verbosity\": \"full\" } }\n";
    }

    /* dir にある 1 個の記録ファイルを読み、パケットの記録を順に返す。形式が壊れている場合はテストを失敗させる。 */
    static std::vector<packet_entry> read_packets(const std::string &dir)
    {
        std::vector<packet_entry> entries;
        std::vector<std::filesystem::path> files;

        for (const auto &item : std::filesystem::directory_iterator(dir))
        {
            files.push_back(item.path());
        }

        EXPECT_EQ(1U, files.size());
        if (files.size() != 1U)
        {
            return entries;
        }

        std::ifstream in(files[0].string(), std::ios::binary);
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        bool ok = data.size() >= POTR_TRACE_FORMAT_FILE_HEADER_SIZE && le32(data.data()) == 0x0A0D0D0AU;
        size_t position = POTR_TRACE_FORMAT_FILE_HEADER_SIZE;

        while (ok && position < data.size())
        {
            const uint8_t *block = data.data() + position;
            uint32_t length = 0U;

            if (data.size() - position >= 32U)
            {
                length = le32(block + 4);
            }

            if (length < 32U || length > data.size() - position || le32(block) != 6U ||
                le32(block + length - 4U) != length)
            {
                ok = false;
                break;
            }

            const uint8_t *header = block + POTR_TRACE_FORMAT_BLOCK_HEAD_SIZE;

            if (header[1] == POTR_TRACE_FORMAT_KIND_PACKET)
            {
                packet_entry e = {};
                e.direction = header[4];
                e.result = header[7];
                e.record_flags = le16(header + 8);
                e.packet_flags = le16(header + 12);
                e.peer_port = le16(header + 14);
                e.saved = le32(header + 28);
                e.seq_num = le32(header + 92);
                entries.push_back(e);
            }

            position += length;
        }

        EXPECT_TRUE(ok);
        return entries;
    }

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

    static std::vector<uint32_t> seqs_of(const std::vector<packet_entry> &entries)
    {
        std::vector<uint32_t> seqs;

        for (const packet_entry &e : entries)
        {
            seqs.push_back(e.seq_num);
        }

        return seqs;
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
    write_trace_config(sender_trace_path, service.service_id, sender_out);
    write_trace_config(receiver_trace_path, service.service_id, receiver_out);
    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, receiver_callback, &receiver,
                                         receiver_trace_path.c_str()));
    // [状態確認] - 送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, &sender, sender_trace_path.c_str()));

    // Pre-Assert

    // Act
    for (int i = 0; i < 3; i++)
    {
        // [手順] - 8 バイトのメッセージを、送出の完了を待つ指定で 3 回送る。
        // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_send(sender, POTR_PEER_NA, message, sizeof(message), POTR_SEND_BLOCKING, nullptr));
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
    std::vector<packet_entry> sent = read_packets(sender_out);
    std::vector<packet_entry> received = read_packets(receiver_out);
    std::vector<packet_entry> sent_data = select(sent, kSend, POTR_FLAG_DATA);
    std::vector<packet_entry> sent_fin = select(sent, kSend, POTR_FLAG_FIN);
    std::vector<packet_entry> received_data = select(received, kRecv, POTR_FLAG_DATA);
    std::vector<packet_entry> received_fin = select(received, kRecv, POTR_FLAG_FIN);
    EXPECT_EQ(
        3U,
        sent_data.size()); // [確認_正常系] - 送信側の記録に、DATA の送信が 3 件 (データグラムごとに 1 件) あること。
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
    global.tcp_close_timeout = porter_test_time_setting_ms(3000U);
    service.service_id = 7302;
    service.type = POTR_TYPE_TCP_BIDIR;
    service.dst_port = ports[0];
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");
    // [状態] - 送信側と受信側のそれぞれに、記録を有効にした専用ファイルを用意する。
    write_trace_config(sender_trace_path, service.service_id, sender_out);
    write_trace_config(receiver_trace_path, service.service_id, receiver_out);
    // [状態確認] - 受信側 (接続を待ち受ける側) の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, receiver_callback, &receiver,
                                         receiver_trace_path.c_str()));
    // [状態確認] - 送信側 (接続する側) の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, sender_callback, &sender,
                                         sender_trace_path.c_str()));
    // [状態確認] - 送信側と受信側の両方が接続の通知を受け取ること。
    ASSERT_TRUE(wait_for([] { return s_sender_connected && s_receiver_connected; }));

    // Pre-Assert

    // Act
    for (int i = 0; i < 3; i++)
    {
        // [手順] - 8 バイトのメッセージを、送出の完了を待つ指定で 3 回送る。
        // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_send(sender, POTR_PEER_NA, message, sizeof(message), POTR_SEND_BLOCKING, nullptr));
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
    std::vector<packet_entry> connector = read_packets(sender_out);
    std::vector<packet_entry> listener = read_packets(receiver_out);
    std::vector<packet_entry> sent_data = select(connector, kSend, POTR_FLAG_DATA);
    std::vector<packet_entry> received_data = select(listener, kRecv, POTR_FLAG_DATA);
    std::vector<packet_entry> sent_fin = select(connector, kSend, POTR_FLAG_FIN);
    std::vector<packet_entry> received_fin = select(listener, kRecv, POTR_FLAG_FIN);
    std::vector<packet_entry> sent_fin_ack = select(listener, kSend, POTR_FLAG_FIN_ACK);
    std::vector<packet_entry> received_fin_ack = select(connector, kRecv, POTR_FLAG_FIN_ACK);
    EXPECT_EQ(3U,
              sent_data.size()); // [確認_正常系] - 送信側の記録に、DATA の送信が 3 件 (フレームごとに 1 件) あること。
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
    write_trace_config(sender_trace_path, service.service_id, sender_out);
    write_trace_config(receiver_trace_path, service.service_id, receiver_out);
    // [状態確認] - 受信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, receiver_callback, &receiver,
                                         receiver_trace_path.c_str()));
    // [状態確認] - 第 6 引数に nullptr を指定した送信側の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, &sender, nullptr));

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
    EXPECT_EQ(1U, select(read_packets(receiver_out), kRecv, POTR_FLAG_DATA).size());
}
