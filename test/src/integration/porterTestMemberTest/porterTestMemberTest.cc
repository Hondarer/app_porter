/**
 *******************************************************************************
 *  @file           porterTestMemberTest.cc
 *  @brief          porter-test を GROUP の参加者として起動し、相手の指定と表示を確かめる結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/27
 *  @version        1.0.0
 *
 *  参加者は 3 つの別プロセスです。メンバー 1 と 2 は名簿の固定の相手、メンバー 3 は範囲の端局です。\n
 *  GROUP では全局が同じポートを使うため、1 台の機械で 3 局を動かすには、機械に 3 つの IPv4 アドレスが要ります。
 *  試験の環境によらず動かすため、3 局とも 127.0.0.1 の別々のポートで開き、局どうしの間を中継役でつなぎます。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <porter_child_process_test.h>
#include <porter_test_helper.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(PLATFORM_WINDOWS)
    #include <cplat/base/windows_sdk.h>
#endif /* PLATFORM_WINDOWS */

using namespace testing;

namespace
{

constexpr size_t kStationCount = 3U;
constexpr uint32_t kLoopback = 0x7F000001U;

/* ほかの局から見える、局ごとのアドレス。末尾の局は、名簿の範囲 127.0.0.128/25 の中のアドレスを使う。 */
constexpr uint32_t kStationAddresses[kStationCount] = {0x7F00000BU, 0x7F00000CU, 0x7F000082U};
const char *const kStationTexts[kStationCount] = {"127.0.0.11", "127.0.0.12", "127.0.0.130"};
const char *const kRangeText = "127.0.0.128/25";

/* 自局の範囲。127.0.0.1 だけが、この範囲に入る自局のアドレスになる。 */
const char *const kOwnRangeText = "127.0.0.0/31";
constexpr int kWaitMs = 10000;

/*
 * 3 局の間の UDP の中継役。局 i は 127.0.0.1:ports[i] で開き、局 j あてのデータグラムを、局 j のアドレスの
 * 自分のポート ports[i] へ送る。中継役は、そのソケットで受けて、局 i のアドレスの ports[j] から局 j へ渡す。
 * 局 j からは、局 i が自分のアドレスとポート ports[j] で送ったように見える。
 */
class GroupRelay
{
  public:
    explicit GroupRelay(std::vector<uint16_t> ports) : ports_(std::move(ports)) {}

    GroupRelay(const GroupRelay &) = delete;
    GroupRelay &operator=(const GroupRelay &) = delete;

    ~GroupRelay()
    {
        stopping_.store(1);

        if (worker_.joinable())
        {
            worker_.join();
        }

        for (cplat_socket socket : sockets_)
        {
            cplat_socket_close(socket);
        }
    }

    bool start()
    {
        for (size_t from = 0U; from < kStationCount; from++)
        {
            for (size_t to = 0U; to < kStationCount; to++)
            {
                if (from != to && !openSocket(from, to))
                {
                    return false;
                }
            }
        }

        worker_ = std::thread(&GroupRelay::serve, this);

        return true;
    }

  private:
    /* 局 from が局 to へ送るデータグラムを受けるソケットを開く。 */
    bool openSocket(size_t from, size_t to)
    {
        cplat_ipv4_endpoint endpoint = {};
        cplat_socket socket = CPLAT_INVALID_SOCKET;

        endpoint.address = cplat_hton32(kStationAddresses[to]);
        endpoint.port = cplat_hton16(ports_[from]);

        if (cplat_socket_open(CPLAT_SOCKET_UDP, &socket, nullptr) != CPLAT_OK)
        {
            return false;
        }

        sockets_.push_back(socket);
        routes_.emplace_back(from, to);

        return cplat_socket_bind(socket, &endpoint, nullptr) == CPLAT_OK &&
               cplat_socket_set_nonblocking(socket, 1, nullptr) == CPLAT_OK;
    }

    void serve()
    {
        std::vector<uint8_t> buffer(65536U);
        std::vector<unsigned char> ready(sockets_.size());

        while (stopping_.load() == 0)
        {
            if (cplat_socket_wait_readable_multi(sockets_.data(), sockets_.size(), cplat_timespan{0, 10000000},
                                                 ready.data(), nullptr) != CPLAT_OK)
            {
                continue;
            }

            for (size_t i = 0U; i < sockets_.size(); i++)
            {
                size_t received = 0U;
                size_t sent = 0U;

                if (ready[i] == 0U || cplat_socket_recvfrom(sockets_[i], buffer.data(), buffer.size(), nullptr,
                                                            &received, nullptr) != CPLAT_OK)
                {
                    continue;
                }

                cplat_ipv4_endpoint destination = {};
                destination.address = cplat_hton32(kLoopback);
                destination.port = cplat_hton16(ports_[routes_[i].second]);

                /* 渡せなかったデータグラムは、失われたものとして扱う。 */
                (void)cplat_socket_sendto(sockets_[reverseOf(i)], buffer.data(), received, &destination, &sent,
                                          nullptr);
            }
        }
    }

    /* 逆向きの組のソケットの番号を返す。 */
    size_t reverseOf(size_t index) const
    {
        size_t found = index;

        for (size_t i = 0U; i < routes_.size(); i++)
        {
            if (routes_[i].first == routes_[index].second && routes_[i].second == routes_[index].first)
            {
                found = i;
            }
        }

        return found;
    }

    std::vector<uint16_t> ports_;
    std::vector<cplat_socket> sockets_;
    std::vector<std::pair<size_t, size_t>> routes_;
    std::thread worker_;
    std::atomic<int64_t> stopping_{0};
};

/* 文字列が現れる回数を数える。 */
size_t countText(const std::string &text, const std::string &needle)
{
    size_t count = 0U;

    for (size_t found = text.find(needle); found != std::string::npos; found = text.find(needle, found + needle.size()))
    {
        count++;
    }

    return count;
}

class porterTestMemberTest : public Test
{
  protected:
    std::vector<uint16_t> ports;
    std::unique_ptr<GroupRelay> relay;
    PorterConfigBuilder configs[kStationCount];
    std::string config_paths[kStationCount];
    AsyncProcessHandle stations[kStationCount];
    std::string command_path;
    std::string library_path;

    // [サブ手順 名前=porterTestMemberTest.SetUp]
    void SetUp() override
    {
        const std::string workspace = findWorkspaceRoot();
        ASSERT_FALSE(workspace.empty()); // [状態確認] - workspace.empty() の戻り値が false であること。
#if defined(PLATFORM_LINUX)
        command_path = workspace + "/app/porter/prod/cbin/porter-test";

        for (const char *name : {"porter", "cplat", "cjson", "zlib", "openssl"})
        {
            library_path += workspace + "/app/" + name + "/prod/lib:";
        }
#elif defined(PLATFORM_WINDOWS)
        command_path = workspace + "\\app\\porter\\prod\\cbin\\porter-test.exe";

        for (const char *name : {"porter", "cplat", "cjson", "zlib", "openssl"})
        {
            library_path += workspace + "\\app\\" + name + "\\prod\\lib;";
        }
#endif /* PLATFORM_ */
        // [状態] - 3 局が使うポートを allocateTestPorts() で 3 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(kStationCount, ports));
        relay = std::make_unique<GroupRelay>(ports);
        ASSERT_TRUE(relay->start()); // [状態確認] - 中継役の start() の戻り値が true であること。
        resetTraceLevel();
        setTraceLevel("processController", TRACE_DETAIL);
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterTestMemberTest.TearDown]
    void TearDown() override
    {
        // 以降の呼び出しでトレースが出力されることを防ぐため、processController のトレースを停止する。
        setTraceLevel("processController", TRACE_NONE);

        // 判定の失敗でテストが中断された場合でも、確実に終了させる。
        for (AsyncProcessHandle &station : stations)
        {
            if (station != nullptr)
            {
                killProcess(station);
                waitForExit(station, 20000);
            }
        }
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterTestMemberTest.writeConfigs]
    void writeConfigs(const std::string &health_interval, const std::string &health_timeout)
    {
        // [状態] - 局ごとの設定ファイルを作成する。名簿は、メンバー 1 と 2 が固定のアドレス、メンバー 3 が範囲とし、
        //          自局のアドレスだけを 127.0.0.1 (メンバー 3 では 127.0.0.0/31) とする。
        for (size_t own = 0U; own < kStationCount; own++)
        {
            std::vector<std::pair<uint32_t, std::string>> members;

            for (size_t i = 0U; i < kStationCount; i++)
            {
                std::string address = (i == 2U) ? kRangeText : kStationTexts[i];

                if (i == own)
                {
                    address = (i == 2U) ? kOwnRangeText : "127.0.0.1";
                }

                members.emplace_back(static_cast<uint32_t>(i + 1U), address);
            }

            config_paths[own] = configs[own]
                                    .setUdpHealthInterval(health_interval)
                                    .setUdpHealthTimeout(health_timeout)
                                    .addUnicastRawGroupService(4001, ports[own], members)
                                    .build();

            // [状態確認] - config_paths[own].empty() の戻り値が false であること。
            ASSERT_FALSE(config_paths[own].empty());
        }
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterTestMemberTest.startStation]
    void startStation(size_t index, const std::vector<std::string> &arguments, const std::string &expected)
    {
        ProcessOptions options;
#if defined(PLATFORM_LINUX)
        options.env_set["LD_LIBRARY_PATH"] = library_path;
#elif defined(PLATFORM_WINDOWS)
        std::vector<char> current(32768U, '\0');
        GetEnvironmentVariableA("PATH", current.data(), static_cast<DWORD>(current.size()));
        options.env_set["PATH"] = library_path + current.data();
#endif                                                                         /* PLATFORM_ */
        stations[index] = startProcessAsync(command_path, arguments, options); // [状態] - porter-test を起動する。

        // [状態確認] - startProcessAsync() の戻り値が nullptr 以外であること。
        ASSERT_NE(nullptr, stations[index]);

        // [状態確認] - 指定した表示を待つ waitForChildOutput() の戻り値が成功であること。
        ASSERT_TRUE(waitForChildOutput(stations[index], expected, kWaitMs));
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterTestMemberTest.startAll]
    void startAll()
    {
        // [サブ手順参照 名前=porterTestMemberTest.writeConfigs]
        // [状態確認] - writeConfigs() の中で致命的な失敗が起きないこと。
        ASSERT_NO_FATAL_FAILURE(writeConfigs("300ms", "10s"));

        // [状態] - メンバー 1 は --member-id で、メンバー 2 は open member の引数で、自局のメンバー ID を指定する。
        // [状態] - メンバー 3 は、自局のメンバー ID を省略する。
        // [サブ手順参照 名前=porterTestMemberTest.startStation 回数=3]
        // [状態確認] - メンバー 1 の startStation() の中で致命的な失敗が起きないこと。
        ASSERT_NO_FATAL_FAILURE(
            startStation(0U, {"--member-id", "1", "member", config_paths[0], "4001"}, "自局のメンバー ID: 1)"));

        // [状態確認] - メンバー 2 の startStation() の中で致命的な失敗が起きないこと。
        ASSERT_NO_FATAL_FAILURE(startStation(1U, {}, "サービスを開きます"));

        // [状態確認] - open を入力する writeLineStdin() の戻り値が true であること。
        ASSERT_TRUE(writeLineStdin(stations[1], "open member " + config_paths[1] + " 4001 2"));

        // [状態確認] - 開いた表示を待つ waitForChildOutput() の戻り値が成功であること。
        ASSERT_TRUE(waitForChildOutput(stations[1], "自局のメンバー ID: 2)", kWaitMs));

        // [状態確認] - メンバー 3 の startStation() の中で致命的な失敗が起きないこと。
        ASSERT_NO_FATAL_FAILURE(startStation(2U, {"member", config_paths[2], "4001"}, "自局のメンバー ID: 3)"));

        // [状態] - 3 局が互いに接続の表示を出すまで待機する。
        const std::string station3 = std::string("[メンバー 3@") + kStationTexts[2] + " peer_id=";

        // [状態確認] - メンバー 1 で、メンバー 2 の接続を待つ waitForChildOutput() の戻り値が成功であること。
        ASSERT_TRUE(waitForChildOutput(stations[0], "[メンバー 2 peer_id=1] 接続確立", kWaitMs));

        // [状態確認] - メンバー 1 で、メンバー 3 の接続を待つ waitForChildOutput() の戻り値が成功であること。
        ASSERT_TRUE(waitForChildOutput(stations[0], station3 + "2] 接続確立", kWaitMs));

        // [状態確認] - メンバー 2 で、メンバー 1 の接続を待つ waitForChildOutput() の戻り値が成功であること。
        ASSERT_TRUE(waitForChildOutput(stations[1], "[メンバー 1 peer_id=1] 接続確立", kWaitMs));

        // [状態確認] - メンバー 2 で、メンバー 3 の接続を待つ waitForChildOutput() の戻り値が成功であること。
        ASSERT_TRUE(waitForChildOutput(stations[1], station3 + "2] 接続確立", kWaitMs));

        // [状態確認] - メンバー 3 で、メンバー 1 の接続を待つ waitForChildOutput() の戻り値が成功であること。
        ASSERT_TRUE(waitForChildOutput(stations[2], "[メンバー 1 peer_id=1] 接続確立", kWaitMs));

        // [状態確認] - メンバー 3 で、メンバー 2 の接続を待つ waitForChildOutput() の戻り値が成功であること。
        ASSERT_TRUE(waitForChildOutput(stations[2], "[メンバー 2 peer_id=2] 接続確立", kWaitMs));
    }
    // [サブ手順終了]

    /* 局の対話コマンドへ 1 行を入力し、その局の標準出力に指定の表示が現れるまで待つ。 */
    bool runCommand(size_t index, const std::string &command, const std::string &expected)
    {
        return writeLineStdin(stations[index], command) && tryWaitForOutput(stations[index], expected, kWaitMs);
    }

    /* 局の標準出力に、指定の表示が count 回現れるまで待つ。 */
    bool waitForCount(size_t index, const std::string &text, size_t count)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kWaitMs);

        while (countText(getStdout(stations[index]), text) < count)
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        return true;
    }
};

} // namespace

// 3 台の参加者で、相手を選んだ送信、全員への送信、ファイルの送信が、選んだ相手だけに届き、相手の表記が付くことの確認
TEST_F(porterTestMemberTest, sends_to_selected_peer_and_to_all)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberTest.SetUp]
    // [サブ手順参照 名前=porterTestMemberTest.startAll]
    // [状態確認] - startAll() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startAll());

    // Pre-Assert

    // Act
    // [手順] - メンバー 1 から、固定の相手 2 へ送信する。
    const bool actual_fixed = runCommand(0U, "send -t 2 to-fixed", "  メンバー 2 peer_id=1: POTR_OK");

    // [手順] - メンバー 1 から、範囲の端局 3 へ圧縮を指定して送信する。
    const bool actual_station =
        runCommand(0U, "send -c --to 3@127.0.0.130 to-station", "  メンバー 3@127.0.0.130 peer_id=2: POTR_OK");

    // [手順] - メンバー 1 から、範囲の端局 3 へ設定ファイルを送信する。
    const bool actual_file = runCommand(0U, "file -t 3@127.0.0.130 " + config_paths[0], "ファイル送信完了");

    // [手順] - メンバー 3 から、相手を省略して送信し、2 局の結果が表示されるまで待機する。結果の行は "送信完了。" の後に表示される。
    const bool actual_all_first = runCommand(2U, "send to-everyone", "  メンバー 1 peer_id=1: POTR_OK");
    const bool actual_all_second = tryWaitForOutput(stations[2], "  メンバー 2 peer_id=2: POTR_OK", kWaitMs);

    // [手順] - メンバー 1 と 2 が、メンバー 3 の送信を受信するまで待機する。
    const bool actual_first =
        tryWaitForOutput(stations[0], "[メンバー 3@127.0.0.130 peer_id=2] 受信 (11 バイト): to-everyone", kWaitMs);
    const bool actual_second =
        tryWaitForOutput(stations[1], "[メンバー 3@127.0.0.130 peer_id=2] 受信 (11 バイト): to-everyone", kWaitMs);

    // [手順] - メンバー 2 が、メンバー 1 からの固定の相手 2 あての送信を受信するまで待機する。
    const bool actual_to_fixed =
        tryWaitForOutput(stations[1], "[メンバー 1 peer_id=1] 受信 (8 バイト): to-fixed", kWaitMs);

    // [手順] - メンバー 3 が、設定ファイルの内容を受信するまで待機する。
    const bool actual_third = tryWaitForOutput(stations[2], "テスト用の共通設定", kWaitMs);
    const std::string output_second = getStdout(stations[1]);
    const std::string output_third = getStdout(stations[2]);

    // Assert
    // [確認_正常系] - 固定の相手への送信の結果が、メンバー ID と peer_id を付けて表示されること。
    EXPECT_TRUE(actual_fixed);
    EXPECT_TRUE(actual_station); // [確認_正常系] - 範囲の端局への送信の結果が、アドレスを付けて表示されること。
    EXPECT_TRUE(actual_file);    // [確認_正常系] - ファイルの送信が完了すること。
    EXPECT_TRUE(actual_first);   // [確認_正常系] - メンバー 1 の受信の表示に、メンバー ID と peer_id が付くこと。
    EXPECT_TRUE(actual_second);  // [確認_正常系] - メンバー 2 の受信の表示に、メンバー ID と peer_id が付くこと。
    EXPECT_TRUE(actual_third);   // [確認_正常系] - メンバー 3 が、ファイルの内容を受信すること。

    // [確認_正常系] - 固定の相手 2 あての送信を、メンバー 2 が受信すること。
    EXPECT_TRUE(actual_to_fixed);

    // [確認_正常系] - 固定の相手 2 あての送信を、メンバー 3 が受信しないこと。
    EXPECT_THAT(output_third, Not(HasSubstr("to-fixed")));

    // [確認_正常系] - 範囲の端局 3 あての送信を、メンバー 3 が受信すること。
    EXPECT_THAT(output_third, HasSubstr("[メンバー 1 peer_id=1] 受信 (10 バイト): to-station"));

    // [確認_正常系] - 範囲の端局 3 あての送信を、メンバー 2 が受信しないこと。
    EXPECT_THAT(output_second, Not(HasSubstr("to-station")));

    EXPECT_THAT(output_third, HasSubstr("送信完了。")); // [確認_正常系] - 全員への送信が完了すること。
    EXPECT_TRUE(actual_all_first);  // [確認_正常系] - 全員への送信の結果に、メンバー 1 の行があること。
    EXPECT_TRUE(actual_all_second); // [確認_正常系] - 全員への送信の結果に、メンバー 2 の行があること。

    // Cleanup
    // [サブ手順参照 名前=porterTestMemberTest.TearDown]
}

// 3 台の参加者で、2 局が同じ相手へ burst を送ったときに、相手ごとの件数と集計が表示されることの確認
TEST_F(porterTestMemberTest, burst_is_counted_for_each_peer)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberTest.SetUp]
    // [サブ手順参照 名前=porterTestMemberTest.startAll]
    // [状態確認] - startAll() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startAll());

    // Pre-Assert

    // Act
    // [手順] - メンバー 1 から全員へ 40 件、続けてメンバー 3 からメンバー 2 だけへ 30 件の burst を送る。
    const bool actual_all_command = writeLineStdin(stations[0], "burst 40 64");
    const bool actual_one_command = writeLineStdin(stations[2], "burst -t 2 30 64");

    // [手順] - 送信側の 2 局が、相手ごとの件数を表示するまで待機する。
    const bool actual_first =
        tryWaitForOutput(stations[0], "BURST_SENT_PEER member=2 peer_id=1 sent=40 failed=0 last_error=0", kWaitMs);
    const bool actual_first_station =
        tryWaitForOutput(stations[0], "BURST_SENT_PEER member=3 peer_id=2 sent=40 failed=0 last_error=0", kWaitMs);
    const bool actual_third =
        tryWaitForOutput(stations[2], "BURST_SENT_PEER member=2 peer_id=2 sent=30 failed=0 last_error=0", kWaitMs);

    // [手順] - 受信側の 2 局が、相手ごとの集計を表示するまで待機する。
    const bool actual_from_first = tryWaitForOutput(
        stations[1], "BURST_RESULT received=40 expected=40 out_of_order=0 member=1 peer_id=1", kWaitMs);
    const bool actual_from_third = tryWaitForOutput(
        stations[1], "BURST_RESULT received=30 expected=30 out_of_order=0 member=3 peer_id=2", kWaitMs);
    const bool actual_station = tryWaitForOutput(
        stations[2], "BURST_RESULT received=40 expected=40 out_of_order=0 member=1 peer_id=1", kWaitMs);

    // Assert
    EXPECT_TRUE(actual_all_command); // [確認_正常系] - 全員への burst の writeLineStdin() の戻り値が true であること。

    // [確認_正常系] - 相手を選んだ burst の writeLineStdin() の戻り値が true であること。
    EXPECT_TRUE(actual_one_command);
    EXPECT_TRUE(actual_first);         // [確認_正常系] - メンバー 1 が、メンバー 2 への 40 件の成功を表示すること。
    EXPECT_TRUE(actual_first_station); // [確認_正常系] - メンバー 1 が、メンバー 3 への 40 件の成功を表示すること。
    EXPECT_TRUE(actual_third);         // [確認_正常系] - メンバー 3 が、メンバー 2 への 30 件の成功を表示すること。

    // [確認_正常系] - メンバー 2 が、メンバー 1 からの 40 件を欠けと乱れなく集計すること。
    EXPECT_TRUE(actual_from_first);

    // [確認_正常系] - メンバー 2 が、メンバー 3 からの 30 件を欠けと乱れなく集計すること。
    EXPECT_TRUE(actual_from_third);
    EXPECT_TRUE(actual_station); // [確認_正常系] - メンバー 3 が、メンバー 1 からの 40 件を欠けと乱れなく集計すること。

    // [確認_正常系] - メンバー 3 が選ばなかったメンバー 1 に、メンバー 3 からの burst が届かないこと。
    EXPECT_THAT(getStdout(stations[0]), Not(HasSubstr("BURST_RESULT")));

    // Cleanup
    // [サブ手順参照 名前=porterTestMemberTest.TearDown]
}

// 3 台の参加者で、相手を選んだ閉塞と解除が、一覧、送信の結果、相手の一覧に表れることの確認
TEST_F(porterTestMemberTest, blocks_and_unblocks_selected_peer)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberTest.SetUp]
    // [サブ手順参照 名前=porterTestMemberTest.startAll]
    // [状態確認] - startAll() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startAll());

    // Pre-Assert

    // Act
    // [手順] - メンバー 1 で、固定の相手 2 の全経路と、範囲の端局 3 の経路 0 を閉塞する。
    const bool actual_block_fixed = runCommand(0U, "block 2", "閉塞を行いました (相手=2 経路=*)。");
    const bool actual_block_station =
        runCommand(0U, "block 3@127.0.0.130 0", "閉塞を行いました (相手=3@127.0.0.130 経路=0)。");

    // [手順] - メンバー 1 が、2 局の切断を表示するまで待機する。
    const bool actual_disconnect_fixed = tryWaitForOutput(stations[0], "[メンバー 2 peer_id=1] 切断検知", kWaitMs);
    const bool actual_disconnect_station =
        tryWaitForOutput(stations[0], "[メンバー 3@127.0.0.130 peer_id=2] 切断検知", kWaitMs);

    // [手順] - 閉塞の一覧と相手の一覧を表示し、閉塞した相手へ送信する。
    const bool actual_blocks = runCommand(0U, "blocks", "閉塞の一覧 (2 件):");
    const bool actual_blocks_fixed = tryWaitForOutput(stations[0], "  相手=2 経路=*", kWaitMs);
    const bool actual_blocks_station = tryWaitForOutput(stations[0], "  相手=3@127.0.0.130 経路=0", kWaitMs);
    const bool actual_peers = runCommand(0U, "peers", "  メンバー 2 peer_id=1 切断 path[0]=127.0.0.12");
    const bool actual_send = runCommand(0U, "send -t 2 while-blocked", "  メンバー 2 peer_id=1: POTR_ERR_BLOCKED");

    // [手順] - 固定の相手 2 の閉塞だけを解除し、もう一度接続するまで待機してから送信する。
    const bool actual_unblock = runCommand(0U, "unblock 2", "閉塞の解除を行いました (相手=2 経路=*)。");
    const bool actual_connect = runCommand(0U, "connect 2", "接続を求めました。");
    const bool actual_reconnect_first = waitForCount(0U, "[メンバー 2 peer_id=1] 接続確立", 2U);
    const bool actual_reconnect_second = waitForCount(1U, "[メンバー 1 peer_id=1] 接続確立", 2U);
    const bool actual_resume = runCommand(0U, "send after-unblock", "送信完了。");
    const bool actual_received =
        tryWaitForOutput(stations[1], "[メンバー 1 peer_id=1] 受信 (13 バイト): after-unblock", kWaitMs);
    const bool actual_remaining = runCommand(0U, "blocks", "閉塞の一覧 (1 件):");
    const std::string output_second = getStdout(stations[1]);
    const std::string error_first = getStderr(stations[0]);

    // Assert
    EXPECT_TRUE(actual_block_fixed);        // [確認_正常系] - 固定の相手の閉塞の結果が表示されること。
    EXPECT_TRUE(actual_block_station);      // [確認_正常系] - 範囲の端局の経路の閉塞の結果が表示されること。
    EXPECT_TRUE(actual_disconnect_fixed);   // [確認_正常系] - 固定の相手の切断が表示されること。
    EXPECT_TRUE(actual_disconnect_station); // [確認_正常系] - 範囲の端局の切断が表示されること。
    EXPECT_TRUE(actual_blocks);             // [確認_正常系] - 閉塞の一覧が 2 件であること。
    EXPECT_TRUE(actual_blocks_fixed);       // [確認_正常系] - 閉塞の一覧に、固定の相手の全経路の行があること。
    EXPECT_TRUE(actual_blocks_station);     // [確認_正常系] - 閉塞の一覧に、範囲の端局の経路 0 の行があること。
    EXPECT_TRUE(actual_peers);              // [確認_正常系] - 相手の一覧で、固定の相手が切断と表示されること。
    EXPECT_TRUE(actual_send);               // [確認_異常系] - 閉塞した相手への送信の結果が、閉塞であること。
    EXPECT_TRUE(actual_unblock);            // [確認_正常系] - 閉塞の解除の結果が表示されること。
    EXPECT_TRUE(actual_connect);            // [確認_正常系] - 接続を求めた結果が表示されること。
    EXPECT_TRUE(actual_reconnect_first); // [確認_正常系] - メンバー 1 が、解除した相手との 2 回目の接続を表示すること。

    // [確認_正常系] - 解除した相手が、メンバー 1 との 2 回目の接続を表示すること。
    EXPECT_TRUE(actual_reconnect_second);
    EXPECT_TRUE(actual_resume);    // [確認_正常系] - 解除の後の全員への送信が完了すること。
    EXPECT_TRUE(actual_received);  // [確認_正常系] - 解除した相手が、解除の後の送信を受信すること。
    EXPECT_TRUE(actual_remaining); // [確認_正常系] - 解除していない 1 件が、閉塞の一覧に残ること。

    // [確認_異常系] - 閉塞した間の送信が、相手に届かないこと。
    EXPECT_THAT(output_second, Not(HasSubstr("while-blocked")));

    // [確認_正常系] - 閉塞したままの範囲の端局に、解除の後の全員への送信が届かないこと。
    EXPECT_THAT(getStdout(stations[2]), Not(HasSubstr("after-unblock")));

    // [確認_異常系] - 閉塞による送信の失敗が、標準エラー出力へ出力されること。
    EXPECT_THAT(error_first, HasSubstr("エラー: 閉塞しているため送信できません (POTR_ERR_BLOCKED)。"));

    // Cleanup
    // [サブ手順参照 名前=porterTestMemberTest.TearDown]
}

// 閉塞した状態で開いた参加者が、解除だけでは接続せず、connect で相手ごとに接続することの確認
TEST_F(porterTestMemberTest, connects_to_selected_peer_after_opening_blocked)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberTest.SetUp]
    // [状態] - 定期の PING で接続しないように、PING の間隔を 600 秒とする。
    // [サブ手順参照 名前=porterTestMemberTest.writeConfigs]
    // [状態確認] - writeConfigs() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(writeConfigs("600s", "1800s"));

    // [状態] - メンバー 2 を --block-all を付けて起動し、続けてほかの 2 局を起動する。
    // [サブ手順参照 名前=porterTestMemberTest.startStation 回数=3]
    // [状態確認] - メンバー 2 の startStation() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startStation(1U, {"--block-all", "--member-id", "2", "member", config_paths[1], "4001"},
                                         "自局のメンバー ID: 2)"));

    // [状態確認] - メンバー 1 の startStation() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(
        startStation(0U, {"--member-id", "1", "member", config_paths[0], "4001"}, "自局のメンバー ID: 1)"));

    // [状態確認] - メンバー 3 の startStation() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startStation(2U, {"member", config_paths[2], "4001"}, "自局のメンバー ID: 3)"));

    // [状態] - メンバー 1 と 3 が互いに接続するまで待機する。
    // [状態確認] - メンバー 3 で、メンバー 1 の接続を待つ waitForChildOutput() の戻り値が成功であること。
    ASSERT_TRUE(waitForChildOutput(stations[2], "[メンバー 1 peer_id=1] 接続確立", kWaitMs));

    // Pre-Assert

    // Act
    const bool actual_blocked = runCommand(1U, "blocks", "  相手=* 経路=*"); // [手順] - 閉塞の一覧を表示する。

    // [手順] - 閉塞を解除し、相手の一覧を表示する。
    const bool actual_unblock = runCommand(1U, "unblock", "閉塞の解除を行いました (相手=* 経路=*)。");
    const bool actual_before = runCommand(1U, "peers", "  メンバー 1 peer_id=1 切断 path[0]=127.0.0.11");

    // [手順] - 固定の相手 1 に接続を求め、接続するまで待機する。
    const bool actual_request = runCommand(1U, "connect 1", "接続を求めました。");
    const bool actual_first = tryWaitForOutput(stations[1], "[メンバー 1 peer_id=1] 接続確立", kWaitMs);
    const std::string output_after_first = getStdout(stations[1]);

    // [手順] - まだ認識していない範囲の端局 3 に、アドレスを指定して接続を求め、接続するまで待機する。
    const bool actual_station_command = writeLineStdin(stations[1], "connect 3@127.0.0.130");
    const bool actual_station = tryWaitForOutput(stations[1], "[メンバー 3@127.0.0.130 peer_id=2] 接続確立", kWaitMs);
    const bool actual_after = runCommand(1U, "peers", "  メンバー 1 peer_id=1 接続中 path[0]=127.0.0.11");
    const bool actual_after_station =
        tryWaitForOutput(stations[1], "  メンバー 3@127.0.0.130 peer_id=2 接続中 path[0]=127.0.0.130", kWaitMs);

    // Assert
    EXPECT_TRUE(actual_blocked); // [確認_正常系] - サービス全体の閉塞が、閉塞の一覧に表示されること。
    EXPECT_TRUE(actual_unblock); // [確認_正常系] - 閉塞の解除の結果が表示されること。
    EXPECT_TRUE(actual_before);  // [確認_正常系] - 接続を求める前は、固定の相手が切断と表示されること。
    EXPECT_TRUE(actual_request); // [確認_正常系] - 接続を求めた結果が表示されること。
    EXPECT_TRUE(actual_first);   // [確認_正常系] - 接続を求めた相手と接続すること。

    // [確認_正常系] - 接続を求めていない範囲の端局とは、接続しないこと。
    EXPECT_THAT(output_after_first, Not(HasSubstr("[メンバー 3@")));
    EXPECT_TRUE(actual_station_command); // [確認_正常系] - connect の writeLineStdin() の戻り値が true であること。
    EXPECT_TRUE(actual_station);         // [確認_正常系] - アドレスを指定した範囲の端局と接続すること。
    EXPECT_TRUE(actual_after);           // [確認_正常系] - 固定の相手が接続中と表示されること。
    EXPECT_TRUE(actual_after_station);   // [確認_正常系] - 範囲の端局が接続中と表示されること。

    // Cleanup
    // [サブ手順参照 名前=porterTestMemberTest.TearDown]
}

// 範囲の端局が開き直したときに、相手の一覧に古い peer_id が残らず、新しい peer_id で表示されることの確認
TEST_F(porterTestMemberTest, reopened_station_replaces_old_entry)
{
    // Arrange
    // [サブ手順参照 名前=porterTestMemberTest.SetUp]
    // [サブ手順参照 名前=porterTestMemberTest.startAll]
    // [状態確認] - startAll() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startAll());

    // Pre-Assert

    // Act
    // [手順] - メンバー 3 のサービスを閉じ、メンバー 1 が切断を表示するまで待機してから、相手の一覧を表示する。
    const bool actual_close = runCommand(2U, "close", "サービスを閉じました。");
    const bool actual_disconnect =
        tryWaitForOutput(stations[0], "[メンバー 3@127.0.0.130 peer_id=2] 切断検知", kWaitMs);
    const bool actual_released = runCommand(0U, "peers", "  メンバー 3@127.0.0.130 peer_id=2 切断 path[0]=127.0.0.130");

    // [手順] - メンバー 3 を開き直し、メンバー 1 が接続を表示するまで待機してから、相手の一覧を表示する。
    const bool actual_reopen = writeLineStdin(stations[2], "open member " + config_paths[2] + " 4001");
    const bool actual_connect = tryWaitForOutput(stations[0], "[メンバー 3@127.0.0.130 peer_id=3] 接続確立", kWaitMs);
    const bool actual_replaced =
        runCommand(0U, "peers", "  メンバー 3@127.0.0.130 peer_id=3 接続中 path[0]=127.0.0.130");
    const std::string output = getStdout(stations[0]);

    // Assert
    EXPECT_TRUE(actual_close);      // [確認_正常系] - メンバー 3 のサービスを閉じること。
    EXPECT_TRUE(actual_disconnect); // [確認_正常系] - 切断の表示に、解放された端局のメンバー ID とアドレスが付くこと。
    EXPECT_TRUE(actual_released);   // [確認_正常系] - 切断した範囲の端局が、相手の一覧に残ること。
    EXPECT_TRUE(actual_reopen);     // [確認_正常系] - open の writeLineStdin() の戻り値が true であること。
    EXPECT_TRUE(actual_connect);    // [確認_正常系] - 開き直した端局の接続が、新しい peer_id で表示されること。
    EXPECT_TRUE(actual_replaced);   // [確認_正常系] - 相手の一覧に、新しい peer_id の行があること。

    // [確認_正常系] - 2 回の相手の一覧が、どちらも 2 件であること。
    EXPECT_EQ(2U, countText(output, "相手の一覧 (2 件):"));

    // Cleanup
    // [サブ手順参照 名前=porterTestMemberTest.TearDown]
}
