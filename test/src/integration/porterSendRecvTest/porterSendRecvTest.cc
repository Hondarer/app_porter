#include <cplat/base/platform.h>
#include <cplat/crt/path.h>
#include <cplat/crt/stdio.h>
#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/porter_type.h>
#include <porter_child_process_test.h>
#include <porter_test_helper.h>
#include <testfw.h>

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(PLATFORM_LINUX)
    #include <arpa/inet.h>
    #include <netinet/in.h>
    #include <sys/socket.h>
    #include <unistd.h>
#elif defined(PLATFORM_WINDOWS)
    #include <cplat/base/windows_sdk.h>
#endif /* PLATFORM_ */

/**
 * テスト用の一時バイナリ ファイルを作成するヘルパー。
 * デストラクターでファイルを削除する。
 */
class TempBinaryFile
{
  public:
    TempBinaryFile() = default;

    string create(const vector<uint8_t> &content)
    {
        std::vector<char> path(PLATFORM_LONG_PATH_UTF8_SIZE, '\0');
        FILE *fp = cplat_fopen_temp("ptb", "wb", path.data(), path.size(), nullptr);
        if (fp == nullptr)
        {
            return "";
        }

        path_ = path.data();
        const size_t written = cplat_fwrite(content.data(), 1U, content.size(), fp, nullptr);
        const int closed = cplat_fclose(fp, nullptr);
        if (written != content.size() || closed != 0)
        {
            return "";
        }

        return path_;
    }

    ~TempBinaryFile()
    {
        if (!path_.empty())
        {
            (void)cplat_remove(path_.c_str(), nullptr); // 後始末のため、戻り値は明示的に破棄する。
        }
    }

    TempBinaryFile(const TempBinaryFile &) = delete;
    TempBinaryFile &operator=(const TempBinaryFile &) = delete;

  private:
    string path_;
};

static constexpr size_t kPacketHeaderSize = offsetof(potr_packet, payload);

static uint64_t hton64_test(uint64_t v)
{
    uint32_t hi = htonl((uint32_t)(v >> 32));
    uint32_t lo = htonl((uint32_t)(v & 0xFFFFFFFFUL));

    return ((uint64_t)lo << 32) | (uint64_t)hi;
}

static void write_u16_be(vector<uint8_t> &buf, size_t offset, uint16_t value)
{
    uint16_t nbo = htons(value);
    memcpy(buf.data() + offset, &nbo, sizeof(nbo));
}

static void write_u32_be(vector<uint8_t> &buf, size_t offset, uint32_t value)
{
    uint32_t nbo = htonl(value);
    memcpy(buf.data() + offset, &nbo, sizeof(nbo));
}

static void write_i64_be(vector<uint8_t> &buf, size_t offset, int64_t value)
{
    uint64_t nbo = hton64_test((uint64_t)value);
    memcpy(buf.data() + offset, &nbo, sizeof(nbo));
}

/* 固定ヘッダー (96 バイト) を書く。max_receive_payload (未通知)、key_number、time_state は 0 とし、送出 UTC と経過時間の欄は欠測として 0 にする。 */
static void write_packet_header(vector<uint8_t> &buf, int64_t service_id, uint32_t session_id, int64_t session_tv_sec,
                                int32_t session_tv_nsec, uint32_t seq_num, uint32_t ack_num, uint16_t flags,
                                uint16_t payload_size)
{
    write_i64_be(buf, 0, service_id);
    write_i64_be(buf, 8, session_tv_sec);
    write_u32_be(buf, 16, session_id);
    write_u32_be(buf, 20, seq_num);
    write_u32_be(buf, 24, ack_num);
    write_u16_be(buf, 28, flags);
    write_u16_be(buf, 30, payload_size);
    write_u32_be(buf, 32, 0U);
    write_u32_be(buf, 36, POTR_PROTOCOL_VERSION);
    write_i64_be(buf, 40, (int64_t)session_tv_nsec);
    memset(buf.data() + 48, 0, kPacketHeaderSize - 48U); /* tx_counter、送出 UTC、経過時間の欄 */
}

/* DATA と PING の ack_num に載せる、送信役の window_size。1 対 1 の再送を行う種別の受信役は、範囲の外の値を破棄する。 */
static const uint32_t kPeerWindowSize = 16U;

static vector<uint8_t> make_plain_data_packet(int64_t service_id, uint32_t session_id, int64_t session_tv_sec,
                                              int32_t session_tv_nsec, uint32_t seq_num, const string &payload)
{
    size_t packed_size = POTR_PAYLOAD_ELEM_HDR_SIZE + payload.size();
    vector<uint8_t> packet(kPacketHeaderSize + packed_size, 0);

    write_packet_header(packet, service_id, session_id, session_tv_sec, session_tv_nsec, seq_num, kPeerWindowSize,
                        POTR_FLAG_DATA, (uint16_t)packed_size);
    write_u16_be(packet, kPacketHeaderSize, 0U);
    write_u32_be(packet, kPacketHeaderSize + 2U, (uint32_t)payload.size());
    memcpy(packet.data() + kPacketHeaderSize + POTR_PAYLOAD_ELEM_HDR_SIZE, payload.data(), payload.size());

    return packet;
}

static vector<uint8_t> make_plain_ping_packet(int64_t service_id, uint32_t session_id, int64_t session_tv_sec,
                                              int32_t session_tv_nsec, uint32_t seq_num, uint8_t ping_state)
{
    vector<uint8_t> packet(kPacketHeaderSize + POTR_MAX_PATH, ping_state);

    write_packet_header(packet, service_id, session_id, session_tv_sec, session_tv_nsec, seq_num, kPeerWindowSize,
                        POTR_FLAG_PING, POTR_MAX_PATH);

    return packet;
}

static vector<uint8_t> make_plain_fin_packet(int64_t service_id, uint32_t session_id, int64_t session_tv_sec,
                                             int32_t session_tv_nsec, uint32_t ack_num, bool fin_target_valid)
{
    vector<uint8_t> packet(kPacketHeaderSize, 0);
    uint16_t flags = POTR_FLAG_FIN;

    if (fin_target_valid)
    {
        flags = (uint16_t)(flags | POTR_FLAG_FIN_TARGET_VALID);
    }

    write_packet_header(packet, service_id, session_id, session_tv_sec, session_tv_nsec, 0U, ack_num, flags, 0U);

    return packet;
}

static vector<uint8_t> make_invalid_encrypted_ping_packet(int64_t service_id, uint32_t session_id,
                                                          int64_t session_tv_sec, int32_t session_tv_nsec,
                                                          uint32_t seq_num)
{
    vector<uint8_t> packet(kPacketHeaderSize + POTR_CRYPTO_TAG_SIZE, 0xA5);

    write_packet_header(packet, service_id, session_id, session_tv_sec, session_tv_nsec, seq_num, kPeerWindowSize,
                        (uint16_t)(POTR_FLAG_PING | POTR_FLAG_ENCRYPTED), POTR_CRYPTO_TAG_SIZE);

    return packet;
}

static int send_udp_packet(const vector<uint8_t> &packet, int port)
{
#if defined(PLATFORM_LINUX)
    int sockfd;
    struct sockaddr_in addr = {};
    ssize_t sent;

    sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (sockfd < 0)
    {
        return -1;
    }

    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    sent = sendto(sockfd, packet.data(), packet.size(), 0, (const struct sockaddr *)&addr, sizeof(addr));
    close(sockfd);

    if (sent == (ssize_t)packet.size())
    {
        return 0;
    }

    return -1;
#elif defined(PLATFORM_WINDOWS)
    WSADATA wsa;
    SOCKET sockfd;
    struct sockaddr_in addr = {};
    int sent;

    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
    {
        return -1;
    }

    sockfd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sockfd == INVALID_SOCKET)
    {
        WSACleanup();
        return -1;
    }

    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    InetPtonA(AF_INET, "127.0.0.1", &addr.sin_addr);

    sent = sendto(sockfd, (const char *)packet.data(), (int)packet.size(), 0, (const struct sockaddr *)&addr,
                  sizeof(addr));
    closesocket(sockfd);
    WSACleanup();

    if (sent == (int)packet.size())
    {
        return 0;
    }

    return -1;
#endif /* PLATFORM_ */
}

static void sleep_ms(unsigned int ms)
{
#if defined(PLATFORM_LINUX)
    usleep(ms * 1000U);
#elif defined(PLATFORM_WINDOWS)
    Sleep(ms);
#endif /* PLATFORM_ */
}

static bool wait_for_stderr(AsyncProcessHandle &handle, const string &needle, unsigned int timeout_ms)
{
    const unsigned int poll_interval_ms = 10U;
    unsigned int elapsed_ms = 0U;

    while (elapsed_ms < timeout_ms)
    {
        if (getStderr(handle).find(needle) != string::npos)
        {
            return true;
        }

        sleep_ms(poll_interval_ms);
        elapsed_ms += poll_interval_ms;
    }

    return getStderr(handle).find(needle) != string::npos;
}

static size_t count_occurrences(const string &text, const string &needle)
{
    size_t count = 0;
    size_t pos = 0;

    while ((pos = text.find(needle, pos)) != string::npos)
    {
        count++;
        pos += needle.size();
    }

    return count;
}

class porterSendRecvTest : public Test
{
  protected:
    string recv_path, send_path, lib_path;

    // TearDown でのクリーンアップ用。テスト失敗時もプロセス リークを防ぐ。
    AsyncProcessHandle recv_h_, send_h_;

    // 払い出したポート (要素は 1 個)。uint16_t のメンバーは構造体の詰め物の警告になるため、配列で持つ。
    std::vector<uint16_t> test_ports;

    // [サブ手順 名前=porterSendRecvTest.SetUp]
    void SetUp() override
    {
        string ws = findWorkspaceRoot();
        ASSERT_FALSE(ws.empty()); // [状態確認] - ws.empty() の戻り値が false であること。

        // [状態] - サービスが送受信に使うポートを allocateTestPorts() で 1 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(1U, test_ports));
#if defined(PLATFORM_LINUX)
        recv_path = ws + "/app/porter/prod/cbin/porter-test";
        send_path = ws + "/app/porter/prod/cbin/porter-test";
        lib_path = ws + "/app/porter/prod/lib" + ":" + ws + "/app/cplat/prod/lib" + ":" + ws + "/app/cjson/prod/lib" +
                   ":" + ws + "/app/zlib/prod/lib" + ":" + ws + "/app/openssl/prod/lib";
#elif defined(PLATFORM_WINDOWS)
        recv_path = ws + "\\app\\porter\\prod\\cbin\\porter-test.exe";
        send_path = ws + "\\app\\porter\\prod\\cbin\\porter-test.exe";
        lib_path = ws + "\\app\\porter\\prod\\lib" + ";" + ws + "\\app\\cplat\\prod\\lib" + ";" + ws +
                   "\\app\\cjson\\prod\\lib" + ";" + ws + "\\app\\zlib\\prod\\lib" + ";" + ws +
                   "\\app\\openssl\\prod\\lib";
#endif /* PLATFORM_ */
        resetTraceLevel();
        setTraceLevel("processController", TRACE_DETAIL);
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterSendRecvTest.TearDown]
    void TearDown() override
    {
        // 以降の killProcess, waitForExit 呼び出しでトレースが出力されることを防ぐため、
        // processController のトレースを停止する
        setTraceLevel("processController", TRACE_NONE);

        // ASSERT マクロ等でテストが中断された場合でも確実に終了させる。
        if (send_h_ != nullptr)
        {
            killProcess(send_h_);
            waitForExit(send_h_, 20000);
        }

        if (recv_h_ != nullptr)
        {
            killProcess(recv_h_);
            waitForExit(recv_h_, 20000);
        }
    }
    // [サブ手順終了]

    ProcessOptions makeOpts()
    {
        ProcessOptions opts;
#if defined(PLATFORM_LINUX)
        opts.env_set["LD_LIBRARY_PATH"] = lib_path;
#elif defined(PLATFORM_WINDOWS)
        char cur[32768] = {0};
        GetEnvironmentVariableA("PATH", cur, sizeof(cur));
        opts.env_set["PATH"] = lib_path + ";" + string(cur);
#endif /* PLATFORM_ */
        return opts;
    }
};

// 単一メッセージの送信に対して受信側へ正しく配送されることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, send_single_message)
{
    // Arrange
    // 設定ファイルを動的生成 (払い出したポートを使用)
    PorterConfigBuilder cfg;

    // [状態] - 127.0.0.1 の払い出したポートを送受信に利用する unicast サービスを定義する。
    string config_path = cfg.addUnicastService(10, test_ports[0]).build();

    // RECIEVER を先に起動してリスナー確立を待つ
    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "10"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // SENDER を起動して最初のプロンプトを待つ
    send_h_ = startProcessAsync(send_path, {"sender", config_path, "10"}, makeOpts()); // [状態] - SENDER を起動する。
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - SENDER がプロンプトを出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "porter-test[sender:", 10000));

    // Pre-Assert

    // Act
    // [手順] - SENDER のハンドルと "send Hello Porter" を指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_hello = writeLineStdin(send_h_, "send Hello Porter");
    ASSERT_TRUE(actual_ret_write_hello); // [状態確認] - writeLineStdin() の戻り値が true であること。

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_3 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_3);

    // [手順] - RECIEVER が "Hello Porter" を出力するまで待機する。
    bool actual_ret_wait_4 = tryWaitForOutput(recv_h_, "Hello Porter", 10000);

    // [確認_正常系] - "Hello Porter" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_4);

    // [手順] - RECIEVER が受信バイト数を出力するまで待機する。
    bool actual_ret_wait_5 = tryWaitForOutput(recv_h_, "受信 (12 バイト)", 10000);

    writeLineStdin(send_h_, "exit");

    int send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // RECIEVER を停止して出力を回収する
    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "受信 (12 バイト)" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_5);

    // [確認_正常系] - waitForExit() の戻り値が 0 であること。(SENDER の終了コードが 0 であることの確認)
    EXPECT_EQ(0, send_exit);

    // [確認_正常系] - "Hello Porter" を探した getStdout(recv_h_).find() の戻り値が string::npos 以外であること。
    EXPECT_NE(string::npos, getStdout(recv_h_).find("Hello Porter"));

    // [確認_正常系] - "受信 (12 バイト)" を探した getStdout(recv_h_).find() の戻り値が string::npos 以外であること。
    EXPECT_NE(string::npos, getStdout(recv_h_).find("受信 (12 バイト)"));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// 複数メッセージを連続送信した場合に順序を維持してすべて配送されることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, send_multiple_messages)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - 127.0.0.1 の払い出したポートを送受信に利用する unicast サービスを定義する。
    string config_path = cfg.addUnicastService(10, test_ports[0]).build();

    // RECIEVER を先に起動してリスナー確立を待つ
    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "10"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // SENDER を起動して最初のプロンプトを待つ
    send_h_ = startProcessAsync(send_path, {"sender", config_path, "10"}, makeOpts()); // [状態] - SENDER を起動する。
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // Pre-Assert

    // Act
    // msg1 / msg2 / msg3 を順次送り込む
    const vector<string> messages = {"msg1", "msg2", "msg3"};

    // [手順] - プロンプト待機、送信、受信待機を msg1、msg2、msg3 の 3 回繰り返す。
    // msg1、msg2、msg3 のそれぞれが送信のたびに RECIEVER で受信されること。
    for (size_t i = 0; i < messages.size(); i++)
    {
        // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
        bool actual_ret_wait_7 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

        // [確認_正常系 回数=3] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
        ASSERT_TRUE(actual_ret_wait_7);
        bool actual_ret_write_msg = writeLineStdin(send_h_, string("send ") + messages[i]);
        ASSERT_TRUE(actual_ret_write_msg); // [状態確認] - writeLineStdin() の戻り値が true であること。

        // [手順] - RECIEVER が messages[i] を出力するまで待機する。
        bool actual_ret_wait_8 = tryWaitForOutput(recv_h_, messages[i], 10000);

        // [確認_正常系 回数=3] - messages[i] を待つ tryWaitForOutput() の戻り値が true であること。
        ASSERT_TRUE(actual_ret_wait_8);
    }

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_9 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);
    bool actual_ret_write_exit = writeLineStdin(send_h_, "exit");
    ASSERT_TRUE(actual_ret_write_exit); // [状態確認] - writeLineStdin() の戻り値が true であること。

    int send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // RECIEVER を停止して出力を回収する
    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_9);
    string recv_out = getStdout(recv_h_);

    // [確認_正常系] - waitForExit() の戻り値が 0 であること。(SENDER の終了コードが 0 であることの確認)
    EXPECT_EQ(0, send_exit);

    // [確認_正常系] - "msg1" を探した recv_out.find() の戻り値が string::npos 以外であること。
    EXPECT_NE(string::npos, recv_out.find("msg1"));

    // [確認_正常系] - "msg2" を探した recv_out.find() の戻り値が string::npos 以外であること。
    EXPECT_NE(string::npos, recv_out.find("msg2"));

    // [確認_正常系] - "msg3" を探した recv_out.find() の戻り値が string::npos 以外であること。
    EXPECT_NE(string::npos, recv_out.find("msg3"));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// SIGINT 受信時に受信プロセスがリソースを解放して正常終了することの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, recv_exits_cleanly_on_sigint)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - 127.0.0.1 の払い出したポートを送受信に利用する unicast サービスを定義する。
    string config_path = cfg.addUnicastService(10, test_ports[0]).build();

    // RECIEVER を先に起動してリスナー確立を待つ
    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "10"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    int recv_exit = waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - waitForExit() の戻り値が 0 であること。(RECIEVER の終了コードが 0 であることの確認)
    EXPECT_EQ(0, recv_exit);

    // [確認_正常系] - "終了しました" を探した getStdout(recv_h_).find() の戻り値が string::npos 以外であること。
    EXPECT_NE(string::npos, getStdout(recv_h_).find("終了しました"));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// 片方向 unicast で PING 無効時も初回 DATA 受信により CONNECTED 遷移と DATA 配信が成立することの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, unicast_initial_data_establishes_connected_without_ping)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - PING 無効 (interval 0) の unicast サービスを払い出したポート で定義する。
    string config_path =
        cfg.setUdpHealthInterval("disabled").setUdpHealthTimeout("10s").addUnicastService(11, test_ports[0]).build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "11"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    // [手順] - 初回 DATA パケット "data-connect-ok" を UDP で直接送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_data =
        send_udp_packet(make_plain_data_packet(11, 0x4101U, 1200, 3400, 0U, "data-connect-ok"), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_data); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - RECIEVER が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_12 = tryWaitForOutput(recv_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_12);

    // [手順] - RECIEVER が "data-connect-ok" を出力するまで待機する。
    bool actual_ret_wait_13 = tryWaitForOutput(recv_h_, "data-connect-ok", 10000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "data-connect-ok" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_13);

    {
        string recv_out = getStdout(recv_h_);

        // [確認_正常系] - "接続確立" を探した recv_out.find() の戻り値が string::npos 以外であること。(PING なしでも初回 DATA で接続確立することの確認)
        EXPECT_NE(string::npos, recv_out.find("接続確立"));

        // [確認_正常系] - "data-connect-ok" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, recv_out.find("data-connect-ok"));
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// 片方向 unicast 送信者 open 直後は immediate PING を送信せず、receiver が即時 CONNECTED にならないことの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, unicast_sender_open_does_not_trigger_immediate_ping)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - PING 周期 60 秒の unicast サービスを払い出したポート で定義する。
    string config_path =
        cfg.setUdpHealthInterval("60s").setUdpHealthTimeout("90s").addUnicastService(13, test_ports[0]).build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "13"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    // [手順] - open() 直後の SENDER の状態を作るため、起動引数を指定して startProcessAsync() を呼び出す。
    send_h_ = startProcessAsync(send_path, {"sender", config_path, "13"}, makeOpts());
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [手順] - SENDER がプロンプトを出力するまで待機する。
    bool actual_ret_wait_15 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [状態確認] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_15);

    sleep_ms(250); // [手順] - PING 周期 (60 秒) より短い 250 ms を指定して sleep_ms() を呼び出す。
    size_t actual_ret_find_conn_early = getStdout(recv_h_).find("接続確立");

    // [手順] - SENDER に SIGINT (Ctrl + C) を入力するため、SENDER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(send_h_);
    int actual_ret_send_exit = waitForExit(send_h_, 20000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "接続確立" を探した getStdout().find() の戻り値が string::npos であること。(open 直後に接続確立しないことの確認)
    EXPECT_EQ(string::npos, actual_ret_find_conn_early);

    // [確認_正常系] - waitForExit() の戻り値が 0 であること。(SENDER の終了コードが 0 であることの確認)
    EXPECT_EQ(0, actual_ret_send_exit);

    // [確認_正常系] - "接続確立" を探した getStdout(recv_h_).find() の戻り値が string::npos であること。(immediate PING による接続確立が発生しないことの確認)
    EXPECT_EQ(string::npos, getStdout(recv_h_).find("接続確立"));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// 片方向 unicast で PING 無効時も有効な DATA の継続受信により health timeout が延長されることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, unicast_data_resets_health_timeout_without_ping)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - PING 無効・health timeout 10 秒 の unicast サービスを払い出したポート で定義する。
    string config_path =
        cfg.setUdpHealthInterval("disabled").setUdpHealthTimeout("10s").addUnicastService(12, test_ports[0]).build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "12"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    // [手順] - 1 通目の DATA "timeout-reset-1" を UDP で直接送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_data1 =
        send_udp_packet(make_plain_data_packet(12, 0x4102U, 2200, 4500, 0U, "timeout-reset-1"), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_data1); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - RECIEVER が 1 通目の受信を出力するまで待機する。
    bool actual_ret_wait_17 = tryWaitForOutput(recv_h_, "timeout-reset-1", 10000);

    // [確認_正常系] - "timeout-reset-1" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_17);

    sleep_ms(2000); // [手順] - 1 通目と 2 通目の間隔を空けるため、2000 ms を指定して sleep_ms() を呼び出す。
    const auto second_data_at = std::chrono::steady_clock::now();

    // [手順] - 2 通目の DATA "timeout-reset-2" を送信して timeout を延長させるため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_data2 =
        send_udp_packet(make_plain_data_packet(12, 0x4102U, 2200, 4500, 1U, "timeout-reset-2"), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_data2); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - RECIEVER が 2 通目の受信を出力するまで待機する。
    bool actual_ret_wait_18 = tryWaitForOutput(recv_h_, "timeout-reset-2", 10000);

    // [確認_正常系] - "timeout-reset-2" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_18);

    // [手順] - 最終 DATA 基準の timeout で RECIEVER が "切断検知" を出力するまで待機する。
    bool actual_ret_wait_19 = tryWaitForOutput(recv_h_, "切断検知", 30000);
    const auto disconnected_at = std::chrono::steady_clock::now();

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "切断検知" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_19);

    // [確認_正常系] - 2 通目を送る直前から "切断検知" までの時間が 10 秒以上であること。(2 通目の DATA で timeout が延長されていることの確認)
    EXPECT_LE(std::chrono::seconds(10), disconnected_at - second_data_at);

    {
        string recv_out = getStdout(recv_h_);

        // [確認_正常系] - "接続確立" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, recv_out.find("接続確立"));

        // [確認_正常系] - "timeout-reset-1" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, recv_out.find("timeout-reset-1"));

        // [確認_正常系] - "timeout-reset-2" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, recv_out.find("timeout-reset-2"));

        // [確認_正常系] - "切断検知" を探した recv_out.find() の戻り値が string::npos 以外であること。(最終 DATA 基準の timeout で切断検知することの確認)
        EXPECT_NE(string::npos, recv_out.find("切断検知"));
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// 単発送信の直後に close しても、最終 DATA が切断前に配信されることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, unicast_close_after_single_send_delivers_before_disconnect)
{
    // Arrange
    const string payload = "fin-pending-ok"; // [状態] - 送信メッセージを "fin-pending-ok" とする。
    PorterConfigBuilder cfg;

    // [状態] - unicast サービスを払い出したポート で定義する。
    string config_path = cfg.addUnicastService(53, test_ports[0]).build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "53"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    send_h_ = startProcessAsync(send_path, {"sender", config_path, "53"}, makeOpts()); // [状態] - SENDER を起動する。
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - SENDER がプロンプトを出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "porter-test[sender:", 10000));

    // Pre-Assert

    // Act
    // [手順] - 単発メッセージの送信コマンドと SENDER のハンドルを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_payload = writeLineStdin(send_h_, string("send ") + payload);
    ASSERT_TRUE(actual_ret_write_payload); // [状態確認] - writeLineStdin() の戻り値が true であること。

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_22 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_22);

    /* sender 側は追加送信せず即 close する。 */
    // [手順] - 送信直後に SENDER のサービスを閉じるため、SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_exit = writeLineStdin(send_h_, "exit");
    ASSERT_TRUE(actual_ret_write_exit); // [状態確認] - writeLineStdin() の戻り値が true であること。
    int actual_ret_send_exit = waitForExit(send_h_, 20000);

    // [手順] - RECIEVER が最終 DATA を出力するまで待機する。
    bool actual_ret_wait_23 = tryWaitForOutput(recv_h_, payload, 10000);
    ASSERT_TRUE(actual_ret_wait_23); // [確認_正常系] - payload を待つ tryWaitForOutput() の戻り値が true であること。

    // [手順] - RECIEVER が "切断検知" を出力するまで待機する。
    bool actual_ret_wait_24 = tryWaitForOutput(recv_h_, "切断検知", 10000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "切断検知" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_24);

    // [確認_正常系] - waitForExit() の戻り値が 0 であること。(SENDER の終了コードが 0 であることの確認)
    EXPECT_EQ(0, actual_ret_send_exit);

    {
        string recv_out = getStdout(recv_h_);
        size_t data_pos = recv_out.find(payload);
        size_t disc_pos = recv_out.find("切断検知");

        // [確認_正常系] - "fin-pending-ok" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, data_pos);

        // [確認_正常系] - "切断検知" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, disc_pos);

        // [確認_正常系] - "fin-pending-ok" を探した recv_out.find() の戻り値が "切断検知" を探した recv_out.find() の戻り値より小さいこと。(最終 DATA の配信が切断検知より先であることの確認)
        EXPECT_LT(data_pos, disc_pos);
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// no-data FIN は FIN target フラグなしで即時切断されることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, fin_without_target_flag_disconnects_immediately)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - unicast サービスを払い出したポート で定義する。
    string config_path = cfg.addUnicastService(56, test_ports[0]).build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "56"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    // [手順] - PING パケットを送信して接続を確立させるため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_ping =
        send_udp_packet(make_plain_ping_packet(56, 0x5601U, 4234, 8678, 0U, POTR_PING_STATE_UNDEFINED), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_ping); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - RECIEVER が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_26 = tryWaitForOutput(recv_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_26);

    // [手順] - target フラグなしの FIN パケットを送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_fin = send_udp_packet(make_plain_fin_packet(56, 0x5601U, 4234, 8678, 0U, false), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_fin); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - RECIEVER が "切断検知" を出力するまで待機する。
    bool actual_ret_wait_27 = tryWaitForOutput(recv_h_, "切断検知", 10000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "切断検知" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_27);

    {
        string recv_out = getStdout(recv_h_);

        // [確認_正常系] - "接続確立" を数えた count_occurrences() の戻り値が 1 であること。(接続確立が 1 回だけ出力されることの確認)
        EXPECT_EQ((size_t)1, count_occurrences(recv_out, "接続確立"));

        // [確認_正常系] - "切断検知" を数えた count_occurrences() の戻り値が 1 であること。(FIN により切断検知が即時に 1 回出力されることの確認)
        EXPECT_EQ((size_t)1, count_occurrences(recv_out, "切断検知"));
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// FIN target が 0 に wrap する場合でも、flag により pending FIN が正しく解消されることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, fin_target_zero_wrap_is_handled_by_flag)
{
    // Arrange
    PorterConfigBuilder cfg;
    const string payload = "wrap-fin-target-zero"; // [状態] - 最終 DATA のメッセージを "wrap-fin-target-zero" とする。

    // [状態] - unicast サービスを払い出したポート で定義する。
    string config_path = cfg.addUnicastService(57, test_ports[0]).build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "57"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    // [手順] - 通番 UINT32_MAX の PING を送信して接続を確立させるため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_ping = send_udp_packet(
        make_plain_ping_packet(57, 0x5701U, 5234, 9678, UINT32_MAX, POTR_PING_STATE_UNDEFINED), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_ping); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - RECIEVER が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_29 = tryWaitForOutput(recv_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_29);

    // [手順] - target が 0 に wrap した FIN (target フラグ付き) を送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_fin = send_udp_packet(make_plain_fin_packet(57, 0x5701U, 5234, 9678, 0U, true), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_fin); // [状態確認] - send_udp_packet() の戻り値が 0 であること。
    sleep_ms(150);                     // [手順] - 150 ms を指定して sleep_ms() を呼び出す。
    size_t actual_ret_find_disc_early = getStdout(recv_h_).find("切断検知");

    // [手順] - 通番 UINT32_MAX の最終 DATA を送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_data =
        send_udp_packet(make_plain_data_packet(57, 0x5701U, 5234, 9678, UINT32_MAX, payload), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_data); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - RECIEVER が最終 DATA を出力するまで待機する。
    bool actual_ret_wait_30 = tryWaitForOutput(recv_h_, payload, 10000);
    ASSERT_TRUE(actual_ret_wait_30); // [確認_正常系] - payload を待つ tryWaitForOutput() の戻り値が true であること。

    // [手順] - RECIEVER が "切断検知" を出力するまで待機する。
    bool actual_ret_wait_31 = tryWaitForOutput(recv_h_, "切断検知", 10000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "切断検知" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_31);

    // [確認_正常系] - "切断検知" を探した getStdout().find() の戻り値が string::npos であること。(最終 DATA 到着前は pending FIN のまま切断されないことの確認)
    EXPECT_EQ(string::npos, actual_ret_find_disc_early);

    {
        string recv_out = getStdout(recv_h_);
        size_t data_pos = recv_out.find(payload);
        size_t disc_pos = recv_out.find("切断検知");

        // [確認_正常系] - "wrap-fin-target-zero" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, data_pos);

        // [確認_正常系] - "切断検知" を探した recv_out.find() の戻り値が string::npos 以外であること。(pending FIN が解消され切断検知が出力されることの確認)
        EXPECT_NE(string::npos, disc_pos);

        // [確認_正常系] - "wrap-fin-target-zero" を探した recv_out.find() の戻り値が "切断検知" を探した recv_out.find() の戻り値より小さいこと。(最終 DATA の配信が切断検知より先であることの確認)
        EXPECT_LT(data_pos, disc_pos);
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// N:1 で単発送信の直後に close しても、最終 DATA が peer 解放前に配信されることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, n1_close_after_single_send_delivers_before_disconnect)
{
    // Arrange
    const string payload = "n1-fin-pending-ok"; // [状態] - 送信メッセージを "n1-fin-pending-ok" とする。
    PorterConfigBuilder server_cfg;
    PorterConfigBuilder client_cfg;

    // [状態] - N:1 サーバー側サービスを払い出したポート で定義する。
    string server_config_path = server_cfg.addUnicastBidirN1Service(54, test_ports[0], 1).build();

    // [状態] - クライアント側の unicast_bidir サービスを定義する。
    string client_config_path = client_cfg.addUnicastBidirService(54, test_ports[0]).build();

    // [状態] - RECIEVER (N:1 サーバー) を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", server_config_path, "54"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // [状態] - SENDER (クライアント) を起動する。
    send_h_ = startProcessAsync(send_path, {"sender", client_config_path, "54"}, makeOpts());
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - SENDER が "双方向モード" を出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "双方向モード", 10000));

    // [状態] - SENDER がプロンプトを出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "porter-test[sender:", 10000));

    // [状態] - 双方が "接続確立" を出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(recv_h_, "接続確立", 10000));

    // [状態] - SENDER が "接続確立" を出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "接続確立", 10000));

    // Pre-Assert

    // Act
    // [手順] - 単発メッセージの送信コマンドと SENDER のハンドルを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_payload = writeLineStdin(send_h_, string("send ") + payload);
    ASSERT_TRUE(actual_ret_write_payload); // [状態確認] - writeLineStdin() の戻り値が true であること。

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_37 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_37);

    // [手順] - 送信直後に SENDER のサービスを閉じるため、SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_exit = writeLineStdin(send_h_, "exit");
    ASSERT_TRUE(actual_ret_write_exit); // [状態確認] - writeLineStdin() の戻り値が true であること。
    int actual_ret_send_exit = waitForExit(send_h_, 20000);

    // [手順] - RECIEVER が最終 DATA を出力するまで待機する。
    bool actual_ret_wait_38 = tryWaitForOutput(recv_h_, payload, 10000);
    ASSERT_TRUE(actual_ret_wait_38); // [確認_正常系] - payload を待つ tryWaitForOutput() の戻り値が true であること。

    // [手順] - RECIEVER が "切断検知" を出力するまで待機する。
    bool actual_ret_wait_39 = tryWaitForOutput(recv_h_, "切断検知", 10000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "切断検知" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_39);

    // [確認_正常系] - waitForExit() の戻り値が 0 であること。(SENDER の終了コードが 0 であることの確認)
    EXPECT_EQ(0, actual_ret_send_exit);

    {
        string recv_out = getStdout(recv_h_);
        size_t data_pos = recv_out.find(payload);
        size_t disc_pos = recv_out.find("切断検知");

        // [確認_正常系] - "n1-fin-pending-ok" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, data_pos);

        // [確認_正常系] - "切断検知" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, disc_pos);

        // [確認_正常系] - "n1-fin-pending-ok" を探した recv_out.find() の戻り値が "切断検知" を探した recv_out.find() の戻り値より小さいこと。(最終 DATA の配信が peer 解放より先であることの確認)
        EXPECT_LT(data_pos, disc_pos);
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// N:1 の pending FIN 完了後に解放済み peer を再参照せず、受信処理を継続できることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, n1_pending_fin_completion_keeps_receiver_running)
{
    // Arrange
    PorterConfigBuilder cfg;
    const string payload = "n1-pending-fin-complete"; // [状態] - FIN の目標通番に到達させるメッセージを用意する。
    const string recovery_payload = "n1-after-fin";   // [状態] - peer 解放後の受信継続を確認するメッセージを用意する。

    // [状態] - N:1 サーバー側サービスを払い出したポート で定義する。
    string config_path = cfg.addUnicastBidirN1Service(58, test_ports[0], 1).build();

    // [状態] - INFO トレース付きで RECEIVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "INFO", config_path, "58"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECEIVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    // [手順] - PING を送信して N:1 peer を作成するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_ping1 =
        send_udp_packet(make_plain_ping_packet(58, 0x5801U, 6234, 10678, 0U, POTR_PING_STATE_NORMAL), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_ping1); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - RECIEVER が peer の "接続確立" を出力するまで待機する。
    bool actual_ret_wait_41 = tryWaitForOutput(recv_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_41);

    // [手順] - 未到達の通番 1 を目標とする FIN を送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_fin = send_udp_packet(make_plain_fin_packet(58, 0x5801U, 6234, 10678, 1U, true), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_fin); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - RECIEVER が FIN の pending 状態への登録を示す "FIN pending" を出力するまで待機する。
    bool actual_ret_wait_fin_pending = wait_for_stderr(recv_h_, "FIN pending", 10000U);

    // [確認_正常系] - "FIN pending" を探した wait_for_stderr() の戻り値が true であること。(FIN が pending 状態に登録されたことの確認)
    ASSERT_TRUE(actual_ret_wait_fin_pending);

    // [手順] - 通番 0 の DATA で pending FIN の目標に到達させるため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_data =
        send_udp_packet(make_plain_data_packet(58, 0x5801U, 6234, 10678, 0U, payload), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_data); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - FIN 完了前に RECIEVER が payload を出力するまで待機する。
    bool actual_ret_wait_42 = tryWaitForOutput(recv_h_, payload, 10000);
    ASSERT_TRUE(actual_ret_wait_42); // [確認_正常系] - payload を待つ tryWaitForOutput() の戻り値が true であること。

    // [手順] - RECIEVER が pending FIN による peer の "切断検知" を出力するまで待機する。
    bool actual_ret_wait_43 = tryWaitForOutput(recv_h_, "切断検知", 10000);

    // [確認_正常系] - "切断検知" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_43);

    // [手順] - 切断後に別セッションの PING を送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_ping2 =
        send_udp_packet(make_plain_ping_packet(58, 0x5802U, 6235, 10679, 0U, POTR_PING_STATE_NORMAL), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_ping2); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - 新しい peer から DATA を送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_recovery =
        send_udp_packet(make_plain_data_packet(58, 0x5802U, 6235, 10679, 0U, recovery_payload), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_recovery); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - RECIEVER が新しい peer の recovery_payload を出力するまで待機する。
    bool actual_ret_wait_44 = tryWaitForOutput(recv_h_, recovery_payload, 10000);

    // [手順] - RECEIVER に SIGINT (Ctrl + C) を入力するため、RECEIVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    int receiver_exit = waitForExit(recv_h_, 20000); // [手順] - RECEIVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - recovery_payload を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_44);
    string recv_out = getStdout(recv_h_);

    // [確認_正常系] - waitForExit() の戻り値が 0 であること。(FIN 完了後も RECEIVER が正常終了できることの確認)
    EXPECT_EQ(0, receiver_exit);

    // [確認_正常系] - "n1-pending-fin-complete" を探した recv_out.find() の戻り値が string::npos 以外であること。(pending FIN 完了前に最終 DATA が配信されることの確認)
    EXPECT_NE(string::npos, recv_out.find(payload));

    // [確認_正常系] - "n1-after-fin" を探した recv_out.find() の戻り値が string::npos 以外であること。(peer 解放後に新しいセッションの DATA を受信できることの確認)
    EXPECT_NE(string::npos, recv_out.find(recovery_payload));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// pending FIN のまま health timeout した後、新セッション受理で stale 状態が再発しないことの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, health_timeout_clears_pending_fin_before_new_session)
{
    // Arrange
    PorterConfigBuilder cfg;
    const string payload = "after-timeout-ok";
    const string first_payload = "before-timeout-pending"; // [状態] - timeout 前後のメッセージを 2 種類用意する。

    // [状態] - health timeout 10 秒の unicast サービスを払い出したポート で定義する。
    string config_path = cfg.setUdpHealthTimeout("10s").addUnicastService(55, test_ports[0]).build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "55"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    const auto first_data_at = std::chrono::steady_clock::now();

    // [手順] - 1 つ目のセッションで DATA を送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_first =
        send_udp_packet(make_plain_data_packet(55, 0x5501U, 3234, 7678, 0U, first_payload), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_first); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - RECIEVER が受信を出力するまで待機する。
    bool actual_ret_wait_46 = tryWaitForOutput(recv_h_, first_payload, 10000);

    // [確認_正常系] - first_payload を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_46);

    // [手順] - 未到達の target (通番 2) を指す FIN を送信し pending FIN 状態にするため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_fin = send_udp_packet(make_plain_fin_packet(55, 0x5501U, 3234, 7678, 2U, true), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_fin); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - health timeout により RECIEVER が "切断検知" を出力するまで待機する。
    bool actual_ret_wait_47 = tryWaitForOutput(recv_h_, "切断検知", 30000);
    const auto disconnected_at = std::chrono::steady_clock::now();

    // [確認_正常系] - "切断検知" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_47);

    // [手順] - 新しいセッション ID で DATA を送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_payload =
        send_udp_packet(make_plain_data_packet(55, 0x5502U, 3235, 7679, 0U, payload), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_payload); // [状態確認] - send_udp_packet() の戻り値が 0 であること。

    // [手順] - RECIEVER が新セッションの受信を出力するまで待機する。
    bool actual_ret_wait_48 = tryWaitForOutput(recv_h_, payload, 10000);

    // [手順] - stale な pending FIN による誤切断がないか観察するため、150 ms を指定して sleep_ms() を呼び出す。
    sleep_ms(150);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    ASSERT_TRUE(actual_ret_wait_48); // [確認_正常系] - payload を待つ tryWaitForOutput() の戻り値が true であること。

    // [確認_正常系] - 1 通目を送る直前から "切断検知" までの時間が 10 秒以上であること。(pending FIN の時点では切断されないことの確認)
    EXPECT_LE(std::chrono::seconds(10), disconnected_at - first_data_at);

    {
        string recv_out = getStdout(recv_h_);

        // [確認_正常系] - "before-timeout-pending" を探した recv_out.find() の戻り値が string::npos 以外であること。(timeout 前の DATA が配信されていることの確認)
        EXPECT_NE(string::npos, recv_out.find(first_payload));

        // [確認_正常系] - "after-timeout-ok" を探した recv_out.find() の戻り値が string::npos 以外であること。(新セッションの DATA が配信されていることの確認)
        EXPECT_NE(string::npos, recv_out.find(payload));

        // [確認_正常系] - "切断検知" を数えた count_occurrences() の戻り値が 1 であること。(切断検知が timeout の 1 回だけで stale FIN が再発しないことの確認)
        EXPECT_EQ((size_t)1, count_occurrences(recv_out, "切断検知"));
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// 片方向の unicast で、DATA の送信が続く間も、health_interval ごとに PING を送ることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, unicast_sends_ping_while_data_continues)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - PING 周期 1000 ms の unicast サービスを、払い出したポートで定義する。
    string config_path =
        cfg.setUdpHealthInterval("1s").setUdpHealthTimeout("10s").addUnicastService(14, test_ports[0]).build();
    const string ping_trace = "health[service_id=14]: PING seq=";
    int sent = 0;

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "14"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // [状態] - SENDER を VERBOSE トレース付きで起動する。
    send_h_ = startProcessAsync(send_path, {"sender", "-l", "VERBOSE", config_path, "14"}, makeOpts());
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - SENDER がプロンプトを出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "porter-test[sender:", 10000));

    // Pre-Assert

    // Act
    // [手順] - PING を 2 回送るまで、PING 周期より短い 100 [ms] ごとに DATA を送る (最大 100 回)。
    while (sent < 100 && count_occurrences(getStderr(send_h_), ping_trace) < 2U)
    {
        // [状態確認] - writeLineStdin() の戻り値が true であること。
        ASSERT_TRUE(writeLineStdin(send_h_, "send ping-while-data"));
        sent++;
        sleep_ms(100);
    }

    size_t pings = count_occurrences(getStderr(send_h_), ping_trace);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    ASSERT_TRUE(writeLineStdin(send_h_, "exit")); // [状態確認] - writeLineStdin() の戻り値が true であること。
    int actual_ret_send_exit = waitForExit(send_h_, 20000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - DATA の送信が続く間に、PING を 2 回以上送ること。
    EXPECT_GE(pings, 2U);

    // [確認_正常系] - "suppress PING due to recent DATA" を探した getStderr(send_h_).find() の戻り値が string::npos であること。(PING を抑えないことの確認)
    EXPECT_EQ(string::npos, getStderr(send_h_).find("suppress PING due to recent DATA"));

    // [確認_正常系] - waitForExit() の戻り値が 0 であること。(SENDER の終了コードが 0 であることの確認)
    EXPECT_EQ(0, actual_ret_send_exit);

    // [確認_正常系] - "ping-while-data" を探した getStdout(recv_h_).find() の戻り値が string::npos 以外であること。(DATA が配信されていることの確認)
    EXPECT_NE(string::npos, getStdout(recv_h_).find("ping-while-data"));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

namespace
{

/** 欠落の通知を確かめる、監視の設定です。 */
struct RawGapParam
{
    const char *name;
    const char *health_timeout; /**< udp_health_timeout の指定。 */
};

void PrintTo(const RawGapParam &, ostream *);
void PrintTo(const RawGapParam &p, ostream *os)
{
    *os << "name: \"" << p.name << "\", health_timeout: \"" << p.health_timeout << "\"";
}

} // namespace

class porterSendRecvRawGapTest : public porterSendRecvTest, public WithParamInterface<RawGapParam>
{
};

// unicast_raw で、reorder_timeout を省略した受信者が、監視の有無によらず、届かない通番だけを飛ばして、
// 途中と末尾の欠落の位置で切断と接続を表示し、最後に相手の終了の切断を表示することの確認 (AC-10)
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_P(porterSendRecvRawGapTest, unicast_raw_skips_only_missing_data)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - 監視の設定を param.health_timeout とした unicast_raw サービスを、払い出したポートで定義する。reorder_timeout は省略する。
    string config_path =
        cfg.setUdpHealthTimeout(GetParam().health_timeout).addUnicastRawService(15, test_ports[0]).build();
    const uint32_t seqs[] = {0U, 2U, 3U, 5U};
    const char *payloads[] = {"raw-data-0", "raw-data-2", "raw-data-3", "raw-data-5"};
    const vector<string> expected = {"接続確立", "raw-data-0", "切断検知",   "接続確立", "raw-data-2", "raw-data-3",
                                     "切断検知", "接続確立",   "raw-data-5", "切断検知", "接続確立",   "切断検知"};

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "15"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    for (size_t i = 0U; i < 4U; i++)
    {
        // [手順] - 通番 1 と 4 を失わせて、通番 0、2、3、5 の DATA を送信する。
        // [状態確認] - send_udp_packet() の戻り値が 0 であること。
        ASSERT_EQ(0,
                  send_udp_packet(make_plain_data_packet(15, 0x1501U, 5000, 0, seqs[i], payloads[i]), test_ports[0]));
    }

    // [手順] - 通番 6 の DATA も失わせて、通番 6 まで送ったことを示す FIN (目標は 7) を送信する。
    // [状態確認] - send_udp_packet() の戻り値が 0 であること。
    ASSERT_EQ(0, send_udp_packet(make_plain_fin_packet(15, 0x1501U, 5000, 0, 7U, true), test_ports[0]));

    // [手順] - RECIEVER が "切断検知" を 4 回出力するまで、最長 10 秒待機する。
    for (int i = 0; i < 200 && count_occurrences(getStdout(recv_h_), "切断検知") < 4U; i++)
    {
        sleep_ms(50);
    }

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    string recv_out = getStdout(recv_h_);
    size_t pos = 0U;

    for (const string &token : expected)
    {
        pos = recv_out.find(token, pos);

        // [確認_正常系 回数=12] - 接続、切断、DATA の表示が、expected の順に並ぶこと。(欠落の位置で通知し、届いた DATA を失わないことの確認)
        ASSERT_NE(string::npos, pos) << token;
        pos += token.size();
    }

    // [確認_正常系] - "切断検知" を数えた count_occurrences() の戻り値が 4 であること。(離れた 3 か所の欠落と、相手の終了で 1 回ずつ通知することの確認)
    EXPECT_EQ((size_t)4, count_occurrences(recv_out, "切断検知"));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Monitoring, porterSendRecvRawGapTest,
                         Values(RawGapParam{"monitored", "30s"}, RawGapParam{"unmonitored", "disabled"}),
                         [](const TestParamInfo<RawGapParam> &param_info) { return string(param_info.param.name); });

// 片方向の unicast_raw で recent DATA により periodic PING が抑止され、最後の DATA 基準で再開することの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, unicast_raw_recent_data_defers_ping_until_last_data_interval)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - PING 周期 10 秒の unicast_raw サービスを、払い出したポートで定義する。
    string config_path =
        cfg.setUdpHealthInterval("10s").setUdpHealthTimeout("30s").addUnicastRawService(14, test_ports[0]).build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "14"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // [状態] - SENDER を VERBOSE トレース付きで起動する。
    send_h_ = startProcessAsync(send_path, {"sender", "-l", "VERBOSE", config_path, "14"}, makeOpts());
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - SENDER がプロンプトを出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "porter-test[sender:", 10000));

    // Pre-Assert

    // Act
    // [手順] - 1 通目の送信コマンド "send ping-delay-1" と SENDER のハンドルを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_delay1 = writeLineStdin(send_h_, "send ping-delay-1");
    ASSERT_TRUE(actual_ret_write_delay1); // [状態確認] - writeLineStdin() の戻り値が true であること。

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_51 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_51);

    // [手順] - RECIEVER が "ping-delay-1" を出力するまで待機する。
    bool actual_ret_wait_52 = tryWaitForOutput(recv_h_, "ping-delay-1", 10000);

    // [確認_正常系] - "ping-delay-1" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_52);

    sleep_ms(250); // [手順] - PING 周期 (10 秒) より短い 250 [ms] を指定して sleep_ms() を呼び出す。

    // [手順] - recent DATA を更新する 2 通目の送信コマンド "send ping-delay-2" と SENDER のハンドルを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_delay2 = writeLineStdin(send_h_, "send ping-delay-2");
    ASSERT_TRUE(actual_ret_write_delay2); // [状態確認] - writeLineStdin() の戻り値が true であること。

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_53 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_53);

    // [手順] - RECIEVER が "ping-delay-2" を出力するまで待機する。
    bool actual_ret_wait_54 = tryWaitForOutput(recv_h_, "ping-delay-2", 10000);

    // [手順] - SENDER が "suppress PING due to recent DATA" を出力するまで待機する。
    bool actual_ret_wait_suppress = wait_for_stderr(send_h_, "suppress PING due to recent DATA", 30000U);

    // [手順] - SENDER が "health[service_id=14]: PING seq=" を出力するまで待機する。
    bool actual_ret_wait_ping = wait_for_stderr(send_h_, "health[service_id=14]: PING seq=", 30000U);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_exit = writeLineStdin(send_h_, "exit");
    ASSERT_TRUE(actual_ret_write_exit); // [状態確認] - writeLineStdin() の戻り値が true であること。
    int actual_ret_send_exit = waitForExit(send_h_, 20000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "ping-delay-2" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_54);

    // [確認_正常系] - "suppress PING due to recent DATA" を待つ wait_for_stderr() の戻り値が true であること。(recent DATA による PING 抑止トレースが出力されることの確認)
    ASSERT_TRUE(actual_ret_wait_suppress);

    // [確認_正常系] - "health[service_id=14]: PING seq=" を待つ wait_for_stderr() の戻り値が true であること。(最後の DATA 基準で periodic PING が再開されることの確認)
    ASSERT_TRUE(actual_ret_wait_ping);

    {
        string send_err = getStderr(send_h_);
        size_t actual_ret_find_suppress = send_err.find("suppress PING due to recent DATA");
        size_t actual_ret_find_ping = send_err.find("health[service_id=14]: PING seq=");

        // [確認_正常系] - "suppress PING due to recent DATA" を探した send_err.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, actual_ret_find_suppress);

        // [確認_正常系] - "health[service_id=14]: PING seq=" を探した send_err.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, actual_ret_find_ping);

        // [確認_正常系] - "suppress PING due to recent DATA" を探した send_err.find() の戻り値が "health[service_id=14]: PING seq=" を探した send_err.find() の戻り値より小さいこと。(抑止のトレースより前に periodic PING が送信されないことの確認)
        EXPECT_LT(actual_ret_find_suppress, actual_ret_find_ping);
    }

    // [確認_正常系] - waitForExit() の戻り値が 0 であること。(SENDER の終了コードが 0 であることの確認)
    EXPECT_EQ(0, actual_ret_send_exit);

    {
        string recv_out = getStdout(recv_h_);

        // [確認_正常系] - "接続確立" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, recv_out.find("接続確立"));

        // [確認_正常系] - "ping-delay-1" を探した recv_out.find() の戻り値が string::npos 以外であること。(1 通目が配信されていることの確認)
        EXPECT_NE(string::npos, recv_out.find("ping-delay-1"));

        // [確認_正常系] - "ping-delay-2" を探した recv_out.find() の戻り値が string::npos 以外であること。(2 通目が配信されていることの確認)
        EXPECT_NE(string::npos, recv_out.find("ping-delay-2"));
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// unicast_bidir 双方向通信でメッセージを正常に送受信できることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, bidir_echo)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - 127.0.0.1 の払い出したポートを送受信に利用する unicast_bidir サービスを定義する。
    string config_path = cfg.addUnicastBidirService(20, test_ports[0]).build();

    // RECIEVER を先に起動してリスナー確立を待つ
    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "20"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // SENDER を起動して最初のプロンプトを待つ
    send_h_ = startProcessAsync(send_path, {"sender", config_path, "20"}, makeOpts()); // [状態] - SENDER を起動する。
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - SENDER が "双方向モード" を出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "双方向モード", 10000));

    // [状態] - SENDER が送信方法選択プロンプトを出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "porter-test[sender:", 10000));

    /* UDP 双方向通信は各プロセスが PING を受信した時点で個別に接続確立となるため、
       RECIEVER と SENDER の両方の接続確立を待つ。 */
    // [状態] - RECIEVER が "接続確立" を出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(recv_h_, "接続確立", 10000));

    // [状態] - SENDER が "接続確立" を出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "接続確立", 10000));

    // Pre-Assert

    // Act
    // [手順] - SENDER のハンドルと "bidir-test" の送信コマンドを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_message = writeLineStdin(send_h_, "send bidir-test");

    // [状態確認] - "send bidir-test" を入力する writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_write_message);

    // [手順] - SENDER が "送信完了。" を出力するまで待機する。
    bool actual_ret_wait_60 = tryWaitForOutput(send_h_, "送信完了。", 10000);

    // [確認_正常系] - "送信完了。" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_60);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_exit = writeLineStdin(send_h_, "exit");
    ASSERT_TRUE(actual_ret_write_exit); // [状態確認] - "exit" を入力する writeLineStdin() の戻り値が true であること。

    int send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // [手順] - RECIEVER が "bidir-test" を出力するまで待機する。
    bool actual_ret_wait_61 = tryWaitForOutput(recv_h_, "bidir-test", 10000);

    // RECIEVER を停止して出力を回収する
    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "bidir-test" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_61);
    EXPECT_EQ(0, send_exit); // [確認_正常系] - SENDER の waitForExit() の戻り値が 0 であること。

    // [確認_正常系] - "未接続のため送信できません" を探した getStderr().find() の戻り値が string::npos であること。
    EXPECT_EQ(string::npos, getStderr(send_h_).find("未接続のため送信できません"));

    // [確認_正常系] - "bidir-test" を探した getStdout().find() の戻り値が string::npos 以外であること。
    EXPECT_NE(string::npos, getStdout(recv_h_).find("bidir-test"));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

namespace
{

/** unicast_bidir の相手が終わる方法です。 */
struct BidirRestartParam
{
    const char *name;
    int sends_fin; /**< FIN を送って閉じるなら 1、送らずに強制終了するなら 0。 */
    int _pad;      /**< 8 [byte] アラインメント用の明示パディングです。 */
};

void PrintTo(const BidirRestartParam &, ostream *);
void PrintTo(const BidirRestartParam &p, ostream *os)
{
    *os << "name: \"" << p.name << "\", sends_fin: " << p.sends_fin;
}

} // namespace

class porterSendRecvBidirRestartTest : public porterSendRecvTest, public WithParamInterface<BidirRestartParam>
{
};

// unicast_bidir の相手が、別のポートで起動し直したら、監視の期限を待たずに切断と接続を 1 回ずつ通知し、両方向の送信が再開することの確認 (AC-32)
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_P(porterSendRecvBidirRestartTest, notifies_restart_and_resumes_both_directions)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - PING の間隔が 1 秒、監視の期限が 60 秒の unicast_bidir サービスを、払い出したポートで定義する。
    string config_path =
        cfg.setUdpHealthInterval("1s").setUdpHealthTimeout("60s").addUnicastBidirService(21, test_ports[0]).build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "21"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));
    send_h_ = startProcessAsync(send_path, {"sender", config_path, "21"}, makeOpts()); // [状態] - SENDER を起動する。
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "接続確立" を出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(recv_h_, "接続確立", 10000));

    // [状態] - SENDER が "接続確立" を出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "接続確立", 10000));

    // Pre-Assert

    // Act
    if (GetParam().sends_fin != 0)
    {
        // [手順] - SENDER に "exit" を入力し、FIN を送って閉じさせる。
        // [状態確認] - writeLineStdin() の戻り値が true であること。
        ASSERT_TRUE(writeLineStdin(send_h_, "exit"));
    }
    else
    {
        killProcess(send_h_); // [手順] - FIN を送らせずに SENDER を強制終了する。
    }

    waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。
    send_h_ = startProcessAsync(send_path, {"sender", config_path, "21"}, makeOpts()); // [手順] - SENDER を起動し直す。
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [手順] - 起動し直した SENDER が "接続確立" を出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "接続確立", 10000));

    // [手順] - RECIEVER が 2 回目の "接続確立" を出力するまで、最長 10 秒待機する。
    for (int i = 0; i < 200 && count_occurrences(getStdout(recv_h_), "接続確立") < 2U; i++)
    {
        sleep_ms(50);
    }

    // [手順] - 起動し直した SENDER から "to-receiver" を、RECIEVER から "to-sender" を送信する。
    // [状態確認] - writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(writeLineStdin(send_h_, "send to-receiver"));

    // [状態確認] - writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(writeLineStdin(recv_h_, "send to-sender"));

    // [手順] - それぞれの相手が受信を出力するまで待機する。
    bool actual_ret_to_receiver = tryWaitForOutput(recv_h_, "to-receiver", 10000);
    bool actual_ret_to_sender = tryWaitForOutput(send_h_, "to-sender", 10000);
    interruptProcess(recv_h_);   // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力する。
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    EXPECT_TRUE(actual_ret_to_receiver); // [確認_正常系] - RECIEVER が "to-receiver" を受信すること。
    EXPECT_TRUE(actual_ret_to_sender);   // [確認_正常系] - SENDER が "to-sender" を受信すること。
    string recv_out = getStdout(recv_h_);

    // [確認_正常系] - RECIEVER の "切断検知" を数えた count_occurrences() の戻り値が 1 であること。(監視の期限より前に、1 回だけ通知することの確認)
    EXPECT_EQ((size_t)1, count_occurrences(recv_out, "切断検知"));

    // [確認_正常系] - RECIEVER の "接続確立" を数えた count_occurrences() の戻り値が 2 であること。
    EXPECT_EQ((size_t)2, count_occurrences(recv_out, "接続確立"));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Endings, porterSendRecvBidirRestartTest,
                         Values(BidirRestartParam{"killed", 0, 0}, BidirRestartParam{"closed", 1, 0}),
                         [](const TestParamInfo<BidirRestartParam> &param_info)
                         { return string(param_info.param.name); });

// 暗号化有効時、平文の UDP DATA パケットが破棄され暗号化メッセージのみ配信されることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, encrypted_unicast_drops_plain_udp_packet)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - パスフレーズ "mysecretphrase" で暗号化した unicast サービスを払い出したポート で定義する。
    string config_path = cfg.addUnicastService(30, test_ports[0], "127.0.0.1", "mysecretphrase").build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "30"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    // [手順] - 平文の DATA パケット "plain-should-drop" を UDP で直接送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_packet =
        send_udp_packet(make_plain_data_packet(30, 0x1001U, 1234, 5678, 0U, "plain-should-drop"), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_packet); // [状態確認] - send_udp_packet() の戻り値が 0 であること。
    sleep_ms(300);                        // [手順] - 破棄処理を待つため、300 ms を指定して sleep_ms() を呼び出す。

    // [手順] - 暗号化設定の SENDER を起動するため、起動引数を指定して startProcessAsync() を呼び出す。
    send_h_ = startProcessAsync(send_path, {"sender", config_path, "30"}, makeOpts());
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_63 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [状態確認] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_63);

    // [手順] - 暗号化経路で "encrypted-ok" を送信するため、SENDER のハンドルとコマンドを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_message = writeLineStdin(send_h_, "send encrypted-ok");

    // [状態確認] - "send encrypted-ok" を入力する writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_write_message);

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_64 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_64);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_exit = writeLineStdin(send_h_, "exit");
    ASSERT_TRUE(actual_ret_write_exit); // [状態確認] - "exit" を入力する writeLineStdin() の戻り値が true であること。

    int actual_ret_send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // [手順] - RECIEVER が暗号化経路の受信を出力するまで待機する。
    bool actual_ret_wait_65 = tryWaitForOutput(recv_h_, "encrypted-ok", 10000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "encrypted-ok" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_65);
    EXPECT_EQ(0, actual_ret_send_exit); // [確認_正常系] - SENDER の waitForExit() の戻り値が 0 であること。

    {
        string recv_out = getStdout(recv_h_);

        // [確認_異常系] - "plain-should-drop" を探した recv_out.find() の戻り値が string::npos であること。
        EXPECT_EQ(string::npos, recv_out.find("plain-should-drop"));

        // [確認_正常系] - "encrypted-ok" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, recv_out.find("encrypted-ok"));
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// 暗号化有効 N:1 でタグ不正の初回パケットが peer slot を消費せず破棄されることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, encrypted_n1_bad_tag_does_not_consume_peer_slot)
{
    // Arrange
    PorterConfigBuilder server_cfg;
    PorterConfigBuilder client_cfg;

    /*
     * 実運用では、関連ノードに同一の定義ファイルを配布し、同じ service_id の定義を用いて
     * unicast_bidir_n1 サーバーと unicast_bidir クライアントが通信する。
     * 本テストでは PorterConfigBuilder が 1 ファイル内に同じ service_id の複数定義を持てないため、
     * server/client 用に別ファイルを生成して同一 service_id の構成を模擬する。
     */
    // [状態] - 暗号化 N:1 サーバー (peer 上限 1) を払い出したポート で定義する。
    string server_config_path =
        server_cfg.addUnicastBidirN1Service(50, test_ports[0], 1, "127.0.0.1", "mysecretphrase").build();

    // [状態] - 同じパスフレーズのクライアント側サービスを定義する。
    string client_config_path =
        client_cfg.addUnicastBidirService(50, test_ports[0], "127.0.0.1", "mysecretphrase").build();

    // [状態] - RECIEVER (N:1 サーバー) を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", server_config_path, "50"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    // [手順] - 認証タグ不正の暗号化 PING パケットを UDP で直接送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_packet =
        send_udp_packet(make_invalid_encrypted_ping_packet(50, 0x2001U, 2234, 6678, 0U), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_packet); // [状態確認] - send_udp_packet() の戻り値が 0 であること。
    sleep_ms(300);                        // [手順] - 破棄処理を待つため、300 ms を指定して sleep_ms() を呼び出す。

    size_t actual_ret_find_connection = getStdout(recv_h_).find("接続確立");

    // [手順] - 正規のクライアントを起動するため、起動引数を指定して startProcessAsync() を呼び出す。
    send_h_ = startProcessAsync(send_path, {"sender", client_config_path, "50"}, makeOpts());
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [手順] - SENDER が "双方向モード" を出力するまで待機する。
    bool actual_ret_wait_67 = tryWaitForOutput(send_h_, "双方向モード", 10000);

    // [状態確認] - "双方向モード" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_67);

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_68 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [状態確認] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_68);

    /* 状態変化時の割り込み PING により、双方向 CONNECTED が 2 周期未満で成立することを確認する。 */
    /* TCP は接続確立の完了後に最初の PING 周期へ入るため、UDP より少し余裕を持たせる。 */
    // [手順] - 双方が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_69 = tryWaitForOutput(recv_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_69);

    // [手順] - SENDER が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_70 = tryWaitForOutput(send_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_70);

    // [手順] - 正規クライアントから "n1-secure-ok" を送信するため、SENDER のハンドルとコマンドを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_message = writeLineStdin(send_h_, "send n1-secure-ok");

    // [状態確認] - "send n1-secure-ok" を入力する writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_write_message);

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_71 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_71);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_exit = writeLineStdin(send_h_, "exit");
    ASSERT_TRUE(actual_ret_write_exit); // [状態確認] - "exit" を入力する writeLineStdin() の戻り値が true であること。

    int actual_ret_send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // [手順] - RECIEVER が受信を出力するまで待機する。
    bool actual_ret_wait_72 = tryWaitForOutput(recv_h_, "n1-secure-ok", 10000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "n1-secure-ok" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_72);

    // [確認_異常系] - タグ不正パケットの送信後に "接続確立" を探した getStdout().find() の戻り値が string::npos であること。
    EXPECT_EQ(string::npos, actual_ret_find_connection);
    EXPECT_EQ(0, actual_ret_send_exit); // [確認_正常系] - SENDER の waitForExit() の戻り値が 0 であること。

    {
        string recv_out = getStdout(recv_h_);

        // [確認_正常系] - "接続確立" を探した recv_out.find() の戻り値が string::npos 以外であること。(peer slot が消費されず正規クライアントが接続できることの確認)
        EXPECT_NE(string::npos, recv_out.find("接続確立"));

        // [確認_正常系] - "n1-secure-ok" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, recv_out.find("n1-secure-ok"));
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// N:1 で未知 peer の初回 DATA が peer slot を消費せず破棄されることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, n1_initial_plain_data_does_not_consume_peer_slot)
{
    // Arrange
    PorterConfigBuilder server_cfg;
    PorterConfigBuilder client_cfg;

    // [状態] - N:1 サーバー (peer 上限 1) を払い出したポート で定義する。
    string server_config_path = server_cfg.addUnicastBidirN1Service(52, test_ports[0], 1).build();

    // [状態] - クライアント側の unicast_bidir サービスを定義する。
    string client_config_path = client_cfg.addUnicastBidirService(52, test_ports[0]).build();

    // [状態] - RECIEVER (N:1 サーバー) を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", server_config_path, "52"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    // [手順] - 未知 peer からの初回 DATA "plain-n1-drop" を UDP で直接送信するため、対象パケットと宛先ポートを指定して send_udp_packet() を呼び出す。
    int actual_ret_send_packet =
        send_udp_packet(make_plain_data_packet(52, 0x3001U, 3234, 7678, 0U, "plain-n1-drop"), test_ports[0]);
    ASSERT_EQ(0, actual_ret_send_packet); // [状態確認] - send_udp_packet() の戻り値が 0 であること。
    sleep_ms(300);                        // [手順] - 破棄処理を待つため、300 ms を指定して sleep_ms() を呼び出す。

    size_t actual_ret_find_connection = getStdout(recv_h_).find("接続確立");
    size_t actual_ret_find_plain = getStdout(recv_h_).find("plain-n1-drop");

    // [手順] - 正規のクライアントを起動するため、起動引数を指定して startProcessAsync() を呼び出す。
    send_h_ = startProcessAsync(send_path, {"sender", client_config_path, "52"}, makeOpts());
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [手順] - SENDER が "双方向モード" を出力するまで待機する。
    bool actual_ret_wait_74 = tryWaitForOutput(send_h_, "双方向モード", 10000);

    // [状態確認] - "双方向モード" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_74);

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_75 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [状態確認] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_75);

    // [手順] - 双方が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_76 = tryWaitForOutput(recv_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_76);

    // [手順] - SENDER が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_77 = tryWaitForOutput(send_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_77);

    // [手順] - 正規クライアントから "n1-after-ping-ok" を送信するため、SENDER のハンドルとコマンドを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_message = writeLineStdin(send_h_, "send n1-after-ping-ok");

    // [状態確認] - "send n1-after-ping-ok" を入力する writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_write_message);

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_78 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_78);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_exit = writeLineStdin(send_h_, "exit");
    ASSERT_TRUE(actual_ret_write_exit); // [状態確認] - "exit" を入力する writeLineStdin() の戻り値が true であること。

    int actual_ret_send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // [手順] - RECIEVER が受信を出力するまで待機する。
    bool actual_ret_wait_79 = tryWaitForOutput(recv_h_, "n1-after-ping-ok", 10000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "n1-after-ping-ok" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_79);

    // [確認_異常系] - 初回 DATA の送信後に "接続確立" を探した getStdout().find() の戻り値が string::npos であること。
    EXPECT_EQ(string::npos, actual_ret_find_connection);

    // [確認_異常系] - 初回 DATA の送信後に "plain-n1-drop" を探した getStdout().find() の戻り値が string::npos であること。
    EXPECT_EQ(string::npos, actual_ret_find_plain);
    EXPECT_EQ(0, actual_ret_send_exit); // [確認_正常系] - SENDER の waitForExit() の戻り値が 0 であること。

    {
        string recv_out = getStdout(recv_h_);

        // [確認_異常系] - "plain-n1-drop" を探した recv_out.find() の戻り値が string::npos であること。
        EXPECT_EQ(string::npos, recv_out.find("plain-n1-drop"));

        // [確認_正常系] - "n1-after-ping-ok" を探した recv_out.find() の戻り値が string::npos 以外であること。(peer slot が消費されず正規クライアントが通信できることの確認)
        EXPECT_NE(string::npos, recv_out.find("n1-after-ping-ok"));
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// 暗号化有効 N:1 双方向通信でクライアント側も CONNECTED になってから送信できることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, encrypted_n1_client_reaches_connected_before_send)
{
    // Arrange
    PorterConfigBuilder server_cfg;
    PorterConfigBuilder client_cfg;

    // [状態] - 暗号化 N:1 サーバーを払い出したポート で定義する。
    string server_config_path =
        server_cfg.addUnicastBidirN1Service(51, test_ports[0], 1, "127.0.0.1", "mysecretphrase").build();

    // [状態] - 同じパスフレーズのクライアント側サービスを定義する。
    string client_config_path =
        client_cfg.addUnicastBidirService(51, test_ports[0], "127.0.0.1", "mysecretphrase").build();

    // [状態] - RECIEVER (N:1 サーバー) を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", server_config_path, "51"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // [状態] - SENDER (クライアント) を起動する。
    send_h_ = startProcessAsync(send_path, {"sender", client_config_path, "51"}, makeOpts());
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - SENDER が "双方向モード" を出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "双方向モード", 10000));

    // [状態] - SENDER がプロンプトを出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "porter-test[sender:", 10000));

    // Pre-Assert

    // Act
    // [手順] - サーバー側の RECIEVER が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_83 = tryWaitForOutput(recv_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_83);

    // [手順] - クライアント側の SENDER が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_84 = tryWaitForOutput(send_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_84);

    // [手順] - CONNECTED 後に "n1-connected-ok" を送信するため、SENDER のハンドルとコマンドを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_message = writeLineStdin(send_h_, "send n1-connected-ok");

    // [状態確認] - "send n1-connected-ok" を入力する writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_write_message);

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_85 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_85);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_exit = writeLineStdin(send_h_, "exit");
    ASSERT_TRUE(actual_ret_write_exit); // [状態確認] - "exit" を入力する writeLineStdin() の戻り値が true であること。

    int actual_ret_send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // [手順] - RECIEVER が受信を出力するまで待機する。
    bool actual_ret_wait_86 = tryWaitForOutput(recv_h_, "n1-connected-ok", 10000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "n1-connected-ok" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_86);
    EXPECT_EQ(0, actual_ret_send_exit); // [確認_正常系] - SENDER の waitForExit() の戻り値が 0 であること。

    {
        string recv_out = getStdout(recv_h_);

        // [確認_正常系] - "接続確立" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, recv_out.find("接続確立"));

        // [確認_正常系] - "n1-connected-ok" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, recv_out.find("n1-connected-ok"));
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// 暗号化 tcp_bidir でヘルス チェック経過後も接続を維持して送受信できることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, encrypted_tcp_bidir_stays_healthy_and_receives)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - パスフレーズ "mysecretphrase" で暗号化した tcp_bidir サービスを払い出したポート で定義する。
    string config_path = cfg.addTcpBidirService(60, test_ports[0], "127.0.0.1", "mysecretphrase").build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "60"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // [状態] - SENDER を VERBOSE トレース付きで起動する。
    send_h_ = startProcessAsync(send_path, {"sender", "-l", "VERBOSE", config_path, "60"}, makeOpts());
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - SENDER がプロンプトを出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "porter-test[sender:", 10000));

    // Pre-Assert

    // Act
    // [手順] - 双方が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_89 = tryWaitForOutput(recv_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_89);

    // [手順] - SENDER が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_90 = tryWaitForOutput(send_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_90);

    // [手順] - ヘルス チェック経過後に "tcp-encrypted-ok" を送信するため、SENDER のハンドルとコマンドを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_message = writeLineStdin(send_h_, "send tcp-encrypted-ok");

    // [状態確認] - "send tcp-encrypted-ok" を入力する writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_write_message);

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_91 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_91);

    // send 側プロンプト復帰後でも recv 側 stdout への反映には遅延が出るため、
    // exit/interrupt の前に recv 側で受信文字列の出力を確認する。CPU 高負荷下
    // (テスト並列実行下) では recv 側の出力反映よりも interrupt が先行し、
    // recv_out に "tcp-encrypted-ok" が残らないことがある。
    // [手順] - RECIEVER が受信を出力するまで待機する。
    bool actual_ret_wait_92 = tryWaitForOutput(recv_h_, "tcp-encrypted-ok", 10000);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_exit = writeLineStdin(send_h_, "exit");
    ASSERT_TRUE(actual_ret_write_exit); // [状態確認] - "exit" を入力する writeLineStdin() の戻り値が true であること。

    int actual_ret_send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "tcp-encrypted-ok" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_92);
    EXPECT_EQ(0, actual_ret_send_exit); // [確認_正常系] - SENDER の waitForExit() の戻り値が 0 であること。

    {
        string recv_out = getStdout(recv_h_);

        // [確認_正常系] - "接続確立" を探した recv_out.find() の戻り値が string::npos 以外であること。
        EXPECT_NE(string::npos, recv_out.find("接続確立"));

        // [確認_正常系] - "tcp-encrypted-ok" を探した recv_out.find() の戻り値が string::npos 以外であること。(ヘルス チェック経過後も暗号化 TCP で受信できることの確認)
        EXPECT_NE(string::npos, recv_out.find("tcp-encrypted-ok"));
    }
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// tcp_bidir は定周期 health PING 無効でも bootstrap PING だけで接続確立できることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, tcp_bidir_connects_without_periodic_health_ping)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - 定周期 health PING 無効 (interval 0) の tcp_bidir サービスを払い出したポート で定義する。
    string config_path = cfg.setTcpHealthInterval("disabled")
                             .setTcpHealthTimeout("disabled")
                             .addTcpBidirService(61, test_ports[0])
                             .build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "61"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // Pre-Assert

    // Act
    // [手順] - SENDER を VERBOSE トレース付きで起動するため、起動引数を指定して startProcessAsync() を呼び出す。
    send_h_ = startProcessAsync(send_path, {"sender", "-l", "VERBOSE", config_path, "61"}, makeOpts());
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_94 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [状態確認] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_94);

    // [手順] - bootstrap PING だけで RECIEVER が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_95 = tryWaitForOutput(recv_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_95);

    // [手順] - SENDER が "接続確立" を出力するまで待機する。
    bool actual_ret_wait_96 = tryWaitForOutput(send_h_, "接続確立", 10000);

    // [確認_正常系] - "接続確立" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_96);

    // [手順] - "tcp-before-connected" を送信するため、SENDER のハンドルとコマンドを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_message = writeLineStdin(send_h_, "send tcp-before-connected");

    // [状態確認] - "send tcp-before-connected" を入力する writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_write_message);

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_97 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_97);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_exit = writeLineStdin(send_h_, "exit");
    ASSERT_TRUE(actual_ret_write_exit); // [状態確認] - "exit" を入力する writeLineStdin() の戻り値が true であること。

    int actual_ret_send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // [手順] - RECIEVER が受信を出力するまで待機する。
    bool actual_ret_wait_98 = tryWaitForOutput(recv_h_, "tcp-before-connected", 10000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "tcp-before-connected" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_98);
    EXPECT_EQ(0, actual_ret_send_exit); // [確認_正常系] - SENDER の waitForExit() の戻り値が 0 であること。

    // [確認_正常系] - "未接続のため送信できません" を探した getStderr().find() の戻り値が string::npos であること。
    EXPECT_EQ(string::npos, getStderr(send_h_).find("未接続のため送信できません"));

    // [確認_正常系] - "接続確立" を探した getStdout().find() の戻り値が string::npos 以外であること。(bootstrap PING だけで接続確立できることの確認)
    EXPECT_NE(string::npos, getStdout(recv_h_).find("接続確立"));

    // [確認_正常系] - "tcp-before-connected" を探した getStdout().find() の戻り値が string::npos 以外であること。
    EXPECT_NE(string::npos, getStdout(recv_h_).find("tcp-before-connected"));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// tcp_bidir で定周期 health PING 無効時は tcp_health_timeout を無視して接続維持できることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, tcp_bidir_without_periodic_health_ping_ignores_timeout)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - PING 無効かつ timeout 500 ms の tcp_bidir サービスを払い出したポート で定義する。
    string config_path =
        cfg.setTcpHealthInterval("disabled").setTcpHealthTimeout("500ms").addTcpBidirService(62, test_ports[0]).build();

    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "62"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // [状態] - SENDER を VERBOSE トレース付きで起動する。
    send_h_ = startProcessAsync(send_path, {"sender", "-l", "VERBOSE", config_path, "62"}, makeOpts());
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - SENDER がプロンプトを出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "porter-test[sender:", 10000));

    // [状態] - 双方が "接続確立" を出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(recv_h_, "接続確立", 10000));

    // [状態] - SENDER が "接続確立" を出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "接続確立", 10000));

    // Pre-Assert

    // Act
    sleep_ms(1200); // [手順] - tcp_health_timeout (500 ms) を大きく超える 1200 ms を指定して sleep_ms() を呼び出す。

    // [手順] - timeout 経過後に "tcp-timeout-ignored" を送信するため、SENDER のハンドルとコマンドを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_message = writeLineStdin(send_h_, "send tcp-timeout-ignored");

    // [状態確認] - "send tcp-timeout-ignored" を入力する writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_write_message);

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_103 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_103);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_exit = writeLineStdin(send_h_, "exit");
    ASSERT_TRUE(actual_ret_write_exit); // [状態確認] - "exit" を入力する writeLineStdin() の戻り値が true であること。

    int actual_ret_send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // [手順] - RECIEVER が受信を出力するまで待機する。
    bool actual_ret_wait_104 = tryWaitForOutput(recv_h_, "tcp-timeout-ignored", 10000);

    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "tcp-timeout-ignored" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_104);
    EXPECT_EQ(0, actual_ret_send_exit); // [確認_正常系] - SENDER の waitForExit() の戻り値が 0 であること。

    // [確認_正常系] - SENDER の "PING timeout" を探した getStderr().find() の戻り値が string::npos であること。
    EXPECT_EQ(string::npos, getStderr(send_h_).find("PING timeout"));

    // [確認_正常系] - RECIEVER の "PING timeout" を探した getStderr().find() の戻り値が string::npos であること。
    EXPECT_EQ(string::npos, getStderr(recv_h_).find("PING timeout"));

    // [確認_正常系] - "tcp-timeout-ignored" を探した getStdout().find() の戻り値が string::npos 以外であること。(timeout 経過後も接続が維持され配信されることの確認)
    EXPECT_NE(string::npos, getStdout(recv_h_).find("tcp-timeout-ignored"));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// バイナリ ファイル送信時、受信側で一時ファイルに正しく保存されることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, send_binary_file_and_recv_saves)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - 127.0.0.1 の払い出したポートを送受信に利用する unicast サービスを定義する。
    string config_path = cfg.addUnicastService(10, test_ports[0]).build();

    // バイナリ ファイルを作成する (NUL バイトを含むデータ)
    TempBinaryFile bin_file;
    vector<uint8_t> bin_content = {0x00, 0x01, 0x02, 0x03, 0xFF, 0xFE, 0x80, 0x7F,
                                   0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70};

    // [状態] - NUL バイトを含む 16 バイトのバイナリ ファイルを作成する。
    string bin_path = bin_file.create(bin_content);
    ASSERT_FALSE(bin_path.empty()); // [状態確認] - bin_path.empty() の戻り値が false であること。

    // RECIEVER を先に起動してリスナー確立を待つ
    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "10"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // SENDER を起動してプロンプトを待つ
    send_h_ = startProcessAsync(send_path, {"sender", config_path, "10"}, makeOpts()); // [状態] - SENDER を起動する。
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - SENDER が送信方法選択プロンプトを出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "porter-test[sender:", 10000));

    // Pre-Assert

    // Act
    // [手順] - SENDER のハンドルとバイナリ ファイル送信コマンドを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_file = writeLineStdin(send_h_, string("file ") + bin_path);

    // [状態確認] - バイナリ ファイル送信コマンドを入力する writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_write_file);

    // [手順] - SENDER が "ファイル送信完了" を出力するまで待機する。
    bool actual_ret_wait_107 = tryWaitForOutput(send_h_, "ファイル送信完了", 10000);

    // [確認_正常系] - "ファイル送信完了" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_107);

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_108 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_108);

    // [手順] - RECIEVER が保存メッセージを出力するまで待機する。
    bool actual_ret_wait_109 = tryWaitForOutput(recv_h_, "バイナリ データを保存しました", 10000);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    writeLineStdin(send_h_, "exit");

    int send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // RECIEVER を停止して出力を回収する
    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "バイナリ データを保存しました" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_109);
    string recv_out = getStdout(recv_h_);
    EXPECT_EQ(0, send_exit); // [確認_正常系] - SENDER の waitForExit() の戻り値が 0 であること。

    // [確認_正常系] - "バイナリ データを保存しました" を探した recv_out.find() の戻り値が string::npos 以外であること。
    EXPECT_NE(string::npos, recv_out.find("バイナリ データを保存しました"));

    // [確認_正常系] - "受信 (16 バイト)" を探した recv_out.find() の戻り値が string::npos 以外であること。
    EXPECT_NE(string::npos, recv_out.find("受信 (16 バイト)"));

    // Cleanup
    // RECIEVER が保存したファイルを、表示されたパスで削除する。後始末のため、戻り値は明示的に破棄する。
    (void)cplat_remove(restOfLine(recv_out, "バイナリ データを保存しました: ").c_str(), nullptr);
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// テキスト メッセージ送信時、受信側でテキストとして正常に表示されることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, send_text_still_displays_as_text)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - 127.0.0.1 の払い出したポートを送受信に利用する unicast サービスを定義する。
    string config_path = cfg.addUnicastService(10, test_ports[0]).build();

    // RECIEVER を先に起動してリスナー確立を待つ
    // [状態] - RECIEVER を起動する。
    recv_h_ = startProcessAsync(recv_path, {"receiver", "-l", "ERROR", config_path, "10"}, makeOpts());
    ASSERT_NE(nullptr, recv_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - RECIEVER が "受信待機中" を出力するまで待機する。
    // [状態確認] - waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(recv_h_, "受信待機中", 10000));

    // SENDER を起動してプロンプトを待つ
    send_h_ = startProcessAsync(send_path, {"sender", config_path, "10"}, makeOpts()); // [状態] - SENDER を起動する。
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - SENDER が送信方法選択プロンプトを出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "porter-test[sender:", 10000));

    // Pre-Assert

    // Act
    // [手順] - SENDER のハンドルとテキスト メッセージ "Hello Text" の送信コマンドを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_message = writeLineStdin(send_h_, "send Hello Text");

    // [状態確認] - "send Hello Text" を入力する writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_write_message);

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_112 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [確認_正常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_112);

    // [手順] - RECIEVER が "Hello Text" を出力するまで待機する。
    bool actual_ret_wait_113 = tryWaitForOutput(recv_h_, "Hello Text", 10000);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    writeLineStdin(send_h_, "exit");

    int send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // RECIEVER を停止して出力を回収する
    // [手順] - RECIEVER に SIGINT (Ctrl + C) を入力するため、RECIEVER のハンドルを指定して interruptProcess() を呼び出す。
    interruptProcess(recv_h_);
    waitForExit(recv_h_, 20000); // [手順] - RECIEVER が終了するまで待機する。

    // Assert
    // [確認_正常系] - "Hello Text" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_113);
    string recv_out = getStdout(recv_h_);
    EXPECT_EQ(0, send_exit); // [確認_正常系] - SENDER の waitForExit() の戻り値が 0 であること。

    // [確認_正常系] - "Hello Text" を探した recv_out.find() の戻り値が string::npos 以外であること。
    EXPECT_NE(string::npos, recv_out.find("Hello Text"));

    // [確認_正常系] - "バイナリ データを保存しました" を探した recv_out.find() の戻り値が string::npos であること。
    EXPECT_EQ(string::npos, recv_out.find("バイナリ データを保存しました"));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]

// 最大送信サイズ (65535 バイト) を超えるファイル送信が拒否されエラーになることの確認
// [サブ手順参照 名前=porterSendRecvTest.SetUp]
TEST_F(porterSendRecvTest, send_file_too_large_fails)
{
    // Arrange
    PorterConfigBuilder cfg;

    // [状態] - 127.0.0.1 の払い出したポートを送受信に利用する unicast サービスを定義する。
    string config_path = cfg.addUnicastService(10, test_ports[0]).build();

    // 65536 バイトのファイルを作成する (POTR_MAX_MESSAGE_SIZE = 65535 を超過)
    TempBinaryFile large_file;
    vector<uint8_t> large_content(65536, 0xAA);
    string large_path = large_file.create(large_content); // [状態] - 65536 バイトのファイルを作成する。
    ASSERT_FALSE(large_path.empty()); // [状態確認] - large_path.empty() の戻り値が false であること。

    // SENDER を起動してプロンプトを待つ (RECIEVER は不要: 送信されないため)
    send_h_ = startProcessAsync(send_path, {"sender", config_path, "10"}, makeOpts()); // [状態] - SENDER を起動する。
    ASSERT_NE(nullptr, send_h_); // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。

    // [状態] - SENDER が送信方法選択プロンプトを出力するまで待機する。
    // [状態確認] - tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(tryWaitForOutput(send_h_, "porter-test[sender:", 10000));

    // Pre-Assert

    // Act
    // [手順] - SENDER のハンドルとサイズ超過ファイルの送信コマンドを指定して writeLineStdin() を呼び出す。
    bool actual_ret_write_file = writeLineStdin(send_h_, string("file ") + large_path);

    // [状態確認] - サイズ超過ファイルの送信コマンドを入力する writeLineStdin() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_write_file);

    // [手順] - SENDER が "porter-test[sender:" を出力するまで待機する。
    bool actual_ret_wait_115 = tryWaitForOutput(send_h_, "porter-test[sender:", 10000);

    // [手順] - 終了させる SENDER のハンドルと "exit" を指定して writeLineStdin() を呼び出す。
    writeLineStdin(send_h_, "exit");

    int send_exit = waitForExit(send_h_, 20000); // [手順] - SENDER が終了するまで待機する。

    // Assert
    // [確認_異常系] - "porter-test[sender:" を待つ tryWaitForOutput() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_wait_115);
    string send_err = getStderr(send_h_);

    // [確認_正常系] - SENDER の waitForExit() の戻り値が 0 であること。(エラーがループ内で処理されたことの確認)
    EXPECT_EQ(0, send_exit);

    // [確認_異常系] - "最大送信サイズ" を探した send_err.find() の戻り値が string::npos 以外であること。
    EXPECT_NE(string::npos, send_err.find("最大送信サイズ"));
}
// [サブ手順参照 名前=porterSendRecvTest.TearDown]
