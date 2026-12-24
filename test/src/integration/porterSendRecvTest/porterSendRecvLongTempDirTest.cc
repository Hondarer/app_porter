/**
 *******************************************************************************
 *  @file           porterSendRecvLongTempDirTest.cc
 *  @brief          一時ディレクトリを変えた porter-test が、受信したバイナリ データを保存することを検証します。
 *
 *******************************************************************************
 */
#include <testfw.h>
#include <cplat/base/platform.h>
#include <cplat/crt/path.h>
#include <cplat/crt/stdio.h>
#include <porter_child_process_test.h>
#include <porter_test_helper.h>
#include <porter_test_long_temp_dir.h>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#if defined(PLATFORM_WINDOWS)
    #include <cplat/base/windows_sdk.h>
#endif /* PLATFORM_WINDOWS */

using namespace testing;

namespace
{
const char *const kSavedText = "バイナリ データを保存しました: ";
const char *const kSaveFailedText = "バイナリ データの保存に失敗しました: ";

/* ファイルの内容をすべて読む。開けない場合は空を返す。 */
std::vector<uint8_t> read_file(const std::string &path)
{
    std::vector<uint8_t> content;
    FILE *fp = cplat_fopen(path.c_str(), "rb", nullptr);

    if (fp == nullptr)
    {
        return content;
    }

    uint8_t buffer[256];
    size_t read_count = 0U;
    while ((read_count = cplat_fread(buffer, 1U, sizeof(buffer), fp, nullptr)) > 0U)
    {
        content.insert(content.end(), buffer, buffer + read_count);
    }
    (void)cplat_fclose(fp, nullptr); // 読み取り専用で開いたため、戻り値は明示的に破棄する。
    return content;
}

/* text の中で、最初の marker の後から行末までを返す。marker がない場合は空を返す。 */
std::string rest_of_line(const std::string &text, const std::string &marker)
{
    const size_t found = text.find(marker);

    if (found == std::string::npos)
    {
        return "";
    }

    const size_t begin = found + marker.size();
    const size_t end = text.find_first_of("\r\n", begin);

    if (end == std::string::npos)
    {
        return text.substr(begin);
    }
    return text.substr(begin, end - begin);
}

class porterSendRecvLongTempDirTest : public Test
{
  protected:
    const std::vector<uint8_t> content = {0x00, 0x01, 0x02, 0x03, 0xFF, 0xFE, 0x80, 0x7F,
                                          0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70};
    PorterConfigBuilder config;
    std::string config_path;
    std::string source_path;
    std::string porter_test_path;
    std::string lib_path;
    std::vector<uint16_t> ports;
    AsyncProcessHandle receiver;
    AsyncProcessHandle sender;

    // [サブ手順 名前=porterSendRecvLongTempDirTest.SetUp]
    void SetUp() override
    {
        std::string ws = findWorkspaceRoot();
        ASSERT_FALSE(ws.empty()); // [状態確認] - ws.empty() の戻り値が false であること。
        // [状態] - サービスが送受信に使うポートを allocateTestPorts() で 1 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(1U, ports));
        // [状態] - 127.0.0.1 の払い出したポートを送受信に利用する unicast サービスを定義する。
        config_path = config.addUnicastService(10, ports[0]).build();
        ASSERT_FALSE(config_path.empty()); // [状態確認] - config_path.empty() の戻り値が false であること。

        // [状態] - 送信する 16 バイトのバイナリ ファイルを、テスト プロセスの一時ディレクトリに作成する。
        std::vector<char> path(PLATFORM_LONG_PATH_UTF8_SIZE, '\0');
        FILE *fp = cplat_fopen_temp("pts", "wb", path.data(), path.size(), nullptr);
        ASSERT_NE(nullptr, fp); // [状態確認] - cplat_fopen_temp() の戻り値が nullptr 以外であること。
        source_path = path.data();
        const size_t written = cplat_fwrite(content.data(), 1U, content.size(), fp, nullptr);
        const int closed = cplat_fclose(fp, nullptr);
        ASSERT_EQ(content.size(), written); // [状態確認] - cplat_fwrite() の戻り値が 16 であること。
        ASSERT_EQ(0, closed);               // [状態確認] - cplat_fclose() の戻り値が 0 であること。

#if defined(PLATFORM_LINUX)
        porter_test_path = ws + "/app/porter/prod/cbin/porter-test";
        lib_path = ws + "/app/porter/prod/lib" + ":" + ws + "/app/cplat/prod/lib" + ":" + ws + "/app/cjson/prod/lib" +
                   ":" + ws + "/app/zlib/prod/lib" + ":" + ws + "/app/openssl/prod/lib";
#elif defined(PLATFORM_WINDOWS)
        porter_test_path = ws + "\\app\\porter\\prod\\cbin\\porter-test.exe";
        lib_path = ws + "\\app\\porter\\prod\\lib" + ";" + ws + "\\app\\cplat\\prod\\lib" + ";" + ws +
                   "\\app\\cjson\\prod\\lib" + ";" + ws + "\\app\\zlib\\prod\\lib" + ";" + ws +
                   "\\app\\openssl\\prod\\lib";
#endif /* PLATFORM_ */
        resetTraceLevel();
        setTraceLevel("processController", TRACE_DETAIL);
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterSendRecvLongTempDirTest.TearDown]
    void TearDown() override
    {
        // 以降の killProcess, waitForExit の呼び出しでトレースが出力されることを防ぐため、
        // processController のトレースを停止する
        setTraceLevel("processController", TRACE_NONE);

        // ASSERT マクロなどでテストが中断された場合でも確実に終了させる。
        if (sender != nullptr)
        {
            killProcess(sender);
            waitForExit(sender, 1000);
        }
        if (receiver != nullptr)
        {
            killProcess(receiver);
            waitForExit(receiver, 1000);
        }
        if (!source_path.empty())
        {
            (void)cplat_remove(source_path.c_str(), nullptr); // 後始末のため、戻り値は明示的に破棄する。
        }
    }
    // [サブ手順終了]

    ProcessOptions make_options() const
    {
        ProcessOptions options;
#if defined(PLATFORM_LINUX)
        options.env_set["LD_LIBRARY_PATH"] = lib_path;
#elif defined(PLATFORM_WINDOWS)
        std::vector<char> current(32768U, '\0');
        GetEnvironmentVariableA("PATH", current.data(), static_cast<DWORD>(current.size()));
        options.env_set["PATH"] = lib_path + ";" + current.data();
#endif /* PLATFORM_ */
        return options;
    }

    /* 一時ディレクトリの環境変数を temp_dir へ向けたオプションを返す。 */
    ProcessOptions make_options_with_temp_dir(const std::string &temp_dir) const
    {
        ProcessOptions options = make_options();
#if defined(PLATFORM_LINUX)
        options.env_set["TMPDIR"] = temp_dir;
#elif defined(PLATFORM_WINDOWS)
        options.env_set["TMP"] = temp_dir;
#endif /* PLATFORM_ */
        return options;
    }

    // [サブ手順 名前=porterSendRecvLongTempDirTest.StartProcesses]
    void start_processes(const std::string &receiver_temp_dir)
    {
        // [状態] - 一時ディレクトリの環境変数 (Linux は TMPDIR、Windows は TMP) を指定して、RECEIVER を起動する。
        receiver = startProcessAsync(porter_test_path, {"receiver", "-l", "ERROR", config_path, "10"},
                                     make_options_with_temp_dir(receiver_temp_dir));
        // [状態確認] - RECEIVER を起動する startProcessAsync() の戻り値が nullptr 以外であること。
        ASSERT_NE(nullptr, receiver);
        // [状態] - RECEIVER が "受信待機中" を出力するまで待機する。
        // [状態確認] - waitForChildOutput() の戻り値が成功であること。
        ASSERT_TRUE(waitForChildOutput(receiver, "受信待機中", 5000));

        // [状態] - 一時ディレクトリの環境変数を変えずに、SENDER を起動する。
        sender = startProcessAsync(porter_test_path, {"sender", "-l", "ERROR", config_path, "10"}, make_options());
        // [状態確認] - SENDER を起動する startProcessAsync() の戻り値が nullptr 以外であること。
        ASSERT_NE(nullptr, sender);
        // [状態] - SENDER がプロンプトを出力するまで待機する。
        // [状態確認] - waitForChildOutput() の戻り値が成功であること。
        ASSERT_TRUE(waitForChildOutput(sender, "porter-test[sender:", 5000));
    }
    // [サブ手順終了]
};
} // namespace

// 一時ディレクトリのパスが長い環境で、porter-test が受信したバイナリ データを保存し、保存先を表示することの確認
// [サブ手順参照 名前=porterSendRecvLongTempDirTest.SetUp]
TEST_F(porterSendRecvLongTempDirTest, receiver_saves_binary_under_long_temp_dir)
{
    // Arrange
    PorterLongTempDir work; // [状態] - 一時ディレクトリの配下に、パスが 300 文字を超えるディレクトリを作成する。
    ASSERT_FALSE(work.dir().empty()); // [状態確認] - work.dir().empty() の戻り値が false であること。
    // [サブ手順参照 名前=porterSendRecvLongTempDirTest.StartProcesses]
    // [状態確認] - start_processes() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(start_processes(work.dir()));

    // Pre-Assert

    // Act
    // [手順] - SENDER にバイナリ ファイルの送信コマンドを入力する。
    bool actual_command = writeLineStdin(sender, "file " + source_path);
    // [手順] - RECEIVER が保存の結果を標準出力へ出すまで待機する。
    bool actual_saved = tryWaitForOutput(receiver, kSavedText, 5000);
    writeLineStdin(sender, "exit");              // [手順] - SENDER に "exit" を入力する。
    int actual_exit = waitForExit(sender, 5000); // [手順] - SENDER が終了するまで待機する。
    interruptProcess(receiver);                  // [手順] - RECEIVER を中断する。
    waitForExit(receiver, 5000);                 // [手順] - RECEIVER が終了するまで待機する。
    std::string saved_path = rest_of_line(getStdout(receiver), kSavedText);
    std::vector<uint8_t> saved_content = read_file(saved_path); // [手順] - 表示されたパスのファイルを読む。
    int removed = cplat_remove(saved_path.c_str(), nullptr);    // [手順] - 表示されたパスのファイルを削除する。

    // Assert
    EXPECT_TRUE(actual_command); // [確認_正常系] - 送信コマンドの writeLineStdin() の戻り値が true であること。
    EXPECT_TRUE(actual_saved);   // [確認_正常系] - 保存の表示を待つ tryWaitForOutput() の戻り値が true であること。
    EXPECT_EQ(0, actual_exit);   // [確認_正常系] - SENDER の終了コードが 0 であること。
    // [確認_正常系] - 表示された保存先が、長い一時ディレクトリの直下の "ptr" で始まるファイルであること。
    EXPECT_THAT(saved_path, StartsWith(work.dir() + PLATFORM_PATH_SEP + "ptr"));
    EXPECT_EQ(content, saved_content); // [確認_正常系] - 保存されたファイルの内容が、送信した 16 バイトと一致すること。
    EXPECT_EQ(0, removed); // [確認_正常系] - 表示されたパスを渡した cplat_remove() の戻り値が 0 であること。
    // [確認_正常系] - 標準エラー出力に保存の失敗の表示がないこと。
    EXPECT_THAT(getStderr(receiver), Not(HasSubstr(kSaveFailedText)));
}
// [サブ手順参照 名前=porterSendRecvLongTempDirTest.TearDown]

// 一時ファイルを作成できない環境で、porter-test が保存の失敗の原因を標準エラー出力へ出し、受信を続けることの確認
// [サブ手順参照 名前=porterSendRecvLongTempDirTest.SetUp]
TEST_F(porterSendRecvLongTempDirTest, receiver_reports_cause_when_temp_dir_is_missing)
{
    // Arrange
    PorterLongTempDir work; // [状態] - 一時ディレクトリの配下に、パスが 300 文字を超えるディレクトリを作成する。
    ASSERT_FALSE(work.dir().empty()); // [状態確認] - work.dir().empty() の戻り値が false であること。
    // [状態] - RECEIVER の一時ディレクトリに、長いディレクトリの配下の存在しないディレクトリを指定する。
    const std::string missing_dir = work.dir() + PLATFORM_PATH_SEP + "missing";
    // [サブ手順参照 名前=porterSendRecvLongTempDirTest.StartProcesses]
    // [状態確認] - start_processes() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(start_processes(missing_dir));

    // Pre-Assert

    // Act
    // [手順] - SENDER にバイナリ ファイルの送信コマンドを入力する。
    bool actual_command = writeLineStdin(sender, "file " + source_path);
    // [手順] - SENDER が "ファイル送信完了" を出力するまで待機する。
    bool actual_sent = tryWaitForOutput(sender, "ファイル送信完了", 5000);
    // [手順] - SENDER に、続けてテキストの送信コマンドを入力する。
    bool actual_text_command = writeLineStdin(sender, "send after-save-failure");
    // [手順] - RECEIVER が後続のテキストを標準出力へ出すまで待機する。
    bool actual_received = tryWaitForOutput(receiver, "after-save-failure", 5000);
    writeLineStdin(sender, "exit"); // [手順] - SENDER に "exit" を入力する。
    waitForExit(sender, 5000);      // [手順] - SENDER が終了するまで待機する。
    interruptProcess(receiver);     // [手順] - RECEIVER を中断する。
    waitForExit(receiver, 5000);    // [手順] - RECEIVER が終了するまで待機する。
    std::string cause = rest_of_line(getStderr(receiver), kSaveFailedText);

    // Assert
    EXPECT_TRUE(actual_command); // [確認_正常系] - 送信コマンドの writeLineStdin() の戻り値が true であること。
    EXPECT_TRUE(
        actual_sent); // [確認_正常系] - "ファイル送信完了" を待つ tryWaitForOutput() の戻り値が true であること。
    EXPECT_TRUE(actual_text_command); // [確認_正常系] - テキストの writeLineStdin() の戻り値が true であること。
    EXPECT_TRUE(actual_received);     // [確認_異常系] - 保存に失敗した後も、RECEIVER が後続のテキストを受信すること。
    EXPECT_NE("", cause);             // [確認_異常系] - 保存の失敗の表示に、原因の文字列が続くこと。
    EXPECT_NE("no error", cause);     // [確認_異常系] - 原因の文字列が、エラーなしを表す "no error" でないこと。
    // [確認_異常系] - 標準出力に保存の成功の表示がないこと。
    EXPECT_THAT(getStdout(receiver), Not(HasSubstr(kSavedText)));
}
// [サブ手順参照 名前=porterSendRecvLongTempDirTest.TearDown]
