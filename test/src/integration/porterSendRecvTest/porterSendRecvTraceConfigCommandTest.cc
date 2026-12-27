/**
 *******************************************************************************
 *  @file           porterSendRecvTraceConfigCommandTest.cc
 *  @brief          porter-trace-config で変更したトレース設定が、実行中のサービスと検査に反映されることを検証します。
 *
 *  Windows の従来の上限 (260 文字) を超える場所に、サービス設定、トレース設定ファイル、記録ファイルを置きます。
 *******************************************************************************
 */
#include <testfw.h>
#include <cplat/base/platform.h>
#include <cplat/crt/path.h>
#include <cplat/crt/stdio.h>
#include <cplat/crt/sys/stat.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_long_temp_dir.h>
#include <porter_test_trace.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(PLATFORM_WINDOWS)
    #include <cplat/base/windows_sdk.h>
#endif /* PLATFORM_WINDOWS */

using namespace testing;

namespace
{
constexpr int64_t kServiceId = 10;

std::mutex s_mutex;
std::condition_variable s_changed;
int s_received = 0;

void receiver_callback(int64_t, potr_peer_id, potr_event event, const void *, size_t)
{
    std::lock_guard<std::mutex> lock(s_mutex);

    if (event == POTR_EVENT_DATA)
    {
        s_received++;
    }
    s_changed.notify_all();
}

/* ファイルの内容をすべて読む。開けない場合は空を返す。 */
std::string read_file(const std::string &path)
{
    std::string content;
    FILE *fp = cplat_fopen(path.c_str(), "rb", nullptr);

    if (fp == nullptr)
    {
        return content;
    }

    char buffer[4096];
    size_t read_count = 0U;
    while ((read_count = cplat_fread(buffer, 1U, sizeof(buffer), fp, nullptr)) > 0U)
    {
        content.append(buffer, read_count);
    }
    (void)cplat_fclose(fp, nullptr); // 読み取り専用で開いたため、戻り値は明示的に破棄する。
    return content;
}

bool write_file(const std::string &path, const std::string &content)
{
    FILE *fp = cplat_fopen(path.c_str(), "wb", nullptr);

    if (fp == nullptr)
    {
        return false;
    }

    const size_t written = cplat_fwrite(content.data(), 1U, content.size(), fp, nullptr);
    return cplat_fclose(fp, nullptr) == 0 && written == content.size();
}

/* ディレクトリの直下にあるファイルの名前を、名前の順で返す。長いパスを扱うため、Windows では拡張パスの接頭辞を付ける。 */
std::vector<std::string> files_in(const std::string &dir)
{
    std::vector<std::string> names;
#if defined(PLATFORM_WINDOWS)
    std::string native = dir;
    std::replace(native.begin(), native.end(), '/', '\\');
    const std::filesystem::path target = std::filesystem::u8path("\\\\?\\" + native);
#else
    const std::filesystem::path target = dir;
#endif /* PLATFORM_WINDOWS */

    for (const auto &item : std::filesystem::directory_iterator(target))
    {
        names.push_back(item.path().filename().u8string());
    }
    std::sort(names.begin(), names.end());
    return names;
}

class porterSendRecvTraceConfigCommandTest : public Test
{
  protected:
    PorterLongTempDir work;
    PorterConfigBuilder config;
    std::vector<uint16_t> ports;
    std::string config_path;
    std::string trace_path;
    std::string output_dir;
    std::string command_path;
    std::string lib_path;
    potr_context *sender = nullptr;
    potr_context *receiver = nullptr;

    // [サブ手順 名前=porterSendRecvTraceConfigCommandTest.SetUp]
    void SetUp() override
    {
        const std::string ws = findWorkspaceRoot();
        // [状態] - 一時ディレクトリの配下に、パスが 300 文字を超えるディレクトリを作成する。
        ASSERT_FALSE(work.dir().empty()); // [状態確認] - work.dir().empty() の戻り値が false であること。
        // [状態] - 通信に使うポートを allocateTestPorts() で 1 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(1U, ports));
        // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());
        config_path = work.dir() + PLATFORM_PATH_SEP + "service.jsonc";
        trace_path = work.dir() + PLATFORM_PATH_SEP + "service.trace.jsonc";
        output_dir = work.dir() + PLATFORM_PATH_SEP + "out";
        // [状態] - 127.0.0.1 の払い出したポートを使う unicast のサービス設定を、長いパスのディレクトリに置く。
        // [状態確認] - サービス設定を書けること。
        ASSERT_TRUE(write_file(config_path, read_file(config.addUnicastService(kServiceId, ports[0]).build())));
        // [状態] - 記録ファイルの出力先を、長いパスのディレクトリに作成する。
        // [状態確認] - cplat_mkdir() の戻り値が 0 であること。
        ASSERT_EQ(0, cplat_mkdir(output_dir.c_str(), nullptr));
#if defined(PLATFORM_LINUX)
        command_path = ws + "/app/porter/prod/cbin/porter-trace-config";
        lib_path = ws + "/app/porter/prod/lib" + ":" + ws + "/app/cplat/prod/lib" + ":" + ws + "/app/cjson/prod/lib" +
                   ":" + ws + "/app/zlib/prod/lib" + ":" + ws + "/app/openssl/prod/lib";
#elif defined(PLATFORM_WINDOWS)
        command_path = ws + "\\app\\porter\\prod\\cbin\\porter-trace-config.exe";
        lib_path = ws + "\\app\\porter\\prod\\lib" + ";" + ws + "\\app\\cplat\\prod\\lib" + ";" + ws +
                   "\\app\\cjson\\prod\\lib" + ";" + ws + "\\app\\zlib\\prod\\lib" + ";" + ws +
                   "\\app\\openssl\\prod\\lib";
#endif /* PLATFORM_ */
        std::lock_guard<std::mutex> lock(s_mutex);
        s_received = 0;
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterSendRecvTraceConfigCommandTest.TearDown]
    void TearDown() override
    {
        close_services();
        // 後始末のため、戻り値は明示的に破棄する。
        if (!output_dir.empty())
        {
            for (const std::string &name : files_in(output_dir))
            {
                (void)cplat_remove((output_dir + PLATFORM_PATH_SEP + name).c_str(), nullptr);
            }
            (void)cplat_rmdir(output_dir.c_str(), nullptr);
        }
        (void)cplat_remove(trace_path.c_str(), nullptr);
        (void)cplat_remove(config_path.c_str(), nullptr);
    }
    // [サブ手順終了]

    void close_services()
    {
        for (potr_context **handle : {&sender, &receiver})
        {
            if (*handle != nullptr)
            {
                (void)potr_service_close(*handle);
                *handle = nullptr;
            }
        }
    }

    /* porter-trace-config を、サービス設定のパスを指定して実行する。 */
    ProcessResult run_command(const std::string &operation, const std::vector<std::string> &values) const
    {
        std::vector<std::string> args = {operation, "--config", config_path, "--service", std::to_string(kServiceId)};
        ProcessOptions options;

        args.insert(args.end(), values.begin(), values.end());
#if defined(PLATFORM_LINUX)
        options.env_set["LD_LIBRARY_PATH"] = lib_path;
#elif defined(PLATFORM_WINDOWS)
        std::vector<char> current(32768U, '\0');
        GetEnvironmentVariableA("PATH", current.data(), static_cast<DWORD>(current.size()));
        options.env_set["PATH"] = lib_path + ";" + current.data();
#endif /* PLATFORM_ */
        return startProcess(command_path, args, options);
    }
};
} // namespace

// 260 文字を超える場所のサービス設定から、porter-trace-config がトレース設定ファイルを作り、サービスが同じ場所へ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-001; uuid=563a3dad-2b38-4acf-923a-4b2dabb19a33
// potr-req: id=POTR-TRACE-FUNC-020; uuid=877dea4d-b405-4f3c-a48a-f028f87bea91
TEST_F(porterSendRecvTraceConfigCommandTest, long_path_config_is_created_and_used_for_recording)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTraceConfigCommandTest.SetUp]
    const std::string message = "PORTER-LONG-PATH-MARKER"; // [状態] - 目印を含むメッセージを用意する。

    // Pre-Assert

    // Act
    // [手順] - トレース設定ファイルがない状態で、porter-trace-config set を実行する。
    const ProcessResult command = run_command("set", {"verbosity=full", "output_dir=" + output_dir});
    const std::string trace_text = read_file(trace_path);
    // [手順] - サービス設定のパスを指定して、受信側と送信側のサービスを開く。
    const int receiver_ret = potr_service_open_from_config(config_path.c_str(), kServiceId, POTR_ROLE_RECEIVER, 0U,
                                                           nullptr, 0U, nullptr, 0U, receiver_callback, &receiver);
    const int sender_ret = potr_service_open_from_config(config_path.c_str(), kServiceId, POTR_ROLE_SENDER, 0U, nullptr,
                                                         0U, nullptr, 0U, nullptr, &sender);
    // [手順] - 目印を含むメッセージを、送出の完了を待つ指定で送り、受信側に届くまで待つ。
    const int send_ret =
        potr_service_send(sender, POTR_PEER_NA, message.data(), message.size(), POTR_SEND_BLOCKING, nullptr);
    bool received;
    {
        std::unique_lock<std::mutex> lock(s_mutex);
        received = s_changed.wait_for(lock, std::chrono::seconds(10), [] { return s_received > 0; });
    }
    close_services(); // [手順] - 2 つのサービスを閉じる。
    const std::vector<std::string> names = files_in(output_dir);
    size_t files_with_message = 0U;
    for (const std::string &name : names)
    {
        const std::string content = read_file(output_dir + PLATFORM_PATH_SEP + name);
        files_with_message += static_cast<size_t>(content.find(message) != std::string::npos);
    } // [手順] - 記録ファイルを読み、目印を含むファイルを数える。

    // Assert
    EXPECT_GT(trace_path.size(), 260U); // [確認_正常系] - トレース設定ファイルのパスが 260 文字を超えること。
    // [確認_正常系] - porter-trace-config の終了コードが 0 であること。
    EXPECT_EQ(0, command.exit_code) << command.stderr_out;
    // [確認_正常系] - トレース設定ファイルが、サービス設定と同じディレクトリに作られること。
    EXPECT_THAT(trace_text, HasSubstr("\"verbosity\": \"full\""));
    EXPECT_EQ(POTR_OK, receiver_ret);  // [確認_正常系] - 受信側のサービスを開けること。
    EXPECT_EQ(POTR_OK, sender_ret);    // [確認_正常系] - 送信側のサービスを開けること。
    EXPECT_EQ(POTR_OK, send_ret);      // [確認_正常系] - 送信に成功すること。
    EXPECT_TRUE(received);             // [確認_正常系] - 受信側にメッセージが届くこと。
    EXPECT_EQ(2U, names.size());       // [確認_正常系] - 送信側と受信側の記録ファイルが、1 個ずつあること。
    EXPECT_EQ(2U, files_with_message); // [確認_正常系] - 両方の記録ファイルに、送ったメッセージがあること。
}
// [サブ手順参照 名前=porterSendRecvTraceConfigCommandTest.TearDown]

// トレース設定ファイルの検査が続いている間も、porter-trace-config が置き換えに成功することの確認
TEST_F(porterSendRecvTraceConfigCommandTest, config_is_replaced_while_being_validated)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTraceConfigCommandTest.SetUp]
    const int replace_count = 10;
    std::atomic<int> stop{0};
    std::atomic<int> validated{0};
    std::atomic<int> validation_errors{0};
    int failed_commands = 0;
    int retried_commands = 0;
    std::string errors;
    // [状態確認] - トレース設定ファイルを作成できること。
    ASSERT_EQ(0, run_command("set", {"verbosity=full", "output_dir=" + output_dir}).exit_code);
    // [状態] - 別のスレッドで、トレース設定ファイルの検査を休みなく繰り返す。
    std::thread validator(
        [&]
        {
            while (stop.load() == 0)
            {
                size_t error_count = 0U;
                validation_errors += static_cast<int>(
                    potr_trace_config_validate_file(trace_path.c_str(), nullptr, &error_count) != POTR_OK);
                validated++;
            }
        });

    // Pre-Assert

    // Act
    for (int i = 0; i < replace_count; i++)
    {
        const auto started = std::chrono::steady_clock::now();
        const ProcessResult command = run_command("set", {"generations=" + std::to_string(i + 2)});
        retried_commands += static_cast<int>(std::chrono::steady_clock::now() - started >= std::chrono::seconds(3));
        failed_commands += static_cast<int>(command.exit_code != 0);
        errors += command.stderr_out;
    } // [手順] - 検査を続けたまま、porter-trace-config set で、保存世代数を 2 から 11 まで順に変える。(ループ 10 回)
    stop = 1;
    validator.join();
    const std::string trace_text = read_file(trace_path); // [手順] - 検査を終え、トレース設定ファイルを読む。

    // Assert
    EXPECT_GT(validated.load(), replace_count); // [確認_正常系] - 置き換えの間に、検査を繰り返していること。
    // [確認_正常系] - すべての置き換えが、終了コード 0 で成功すること。
    EXPECT_EQ(0, failed_commands) << errors;
    // [確認_正常系] - どの実行も、再試行の間隔 (3 秒) より短い時間で終わり、1 回目の置き換えで成功していること。
    EXPECT_EQ(0, retried_commands);
    // [確認_正常系] - 検査が、書きかけの内容や、ファイルの不在を検出しないこと。
    EXPECT_EQ(0, validation_errors.load());
    EXPECT_THAT(trace_text, HasSubstr("\"generations\": 11")); // [確認_正常系] - 最後の値が残っていること。
}
// [サブ手順参照 名前=porterSendRecvTraceConfigCommandTest.TearDown]
