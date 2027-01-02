/**
 *******************************************************************************
 *  @file           porter-trace-configTest.cc
 *  @brief          トレース専用ファイルを変更する CLI (porter-trace-config) の単体テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/15
 *  @version        1.0.0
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

#include <cplat/crt/stdio.h>
#include <mock_cplat.h>
#include <mock_stdio.h>
#include <wrapmain.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#if defined(PLATFORM_LINUX)
    #include <sys/stat.h>
#endif /* PLATFORM_LINUX */

using namespace testing;

namespace
{
class TempDirGuard
{
  public:
    explicit TempDirGuard(const std::string &tag)
    {
        std::filesystem::path base = std::filesystem::temp_directory_path();
        dir_ = base / ("porter_trace_config_test_" + tag);
        std::error_code ec;
        std::filesystem::remove_all(dir_, ec);
        std::filesystem::create_directories(dir_, ec);
    }

    ~TempDirGuard()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir_, ec);
    }

    std::string path(const std::string &rel) const
    {
        return (dir_ / rel).u8string();
    }

    std::string writeFile(const std::string &rel, const std::string &content) const
    {
        std::ofstream ofs(dir_ / rel, std::ios::binary);
        ofs << content;

        return path(rel);
    }

    std::string readFile(const std::string &rel) const
    {
        std::ifstream ifs(dir_ / rel, std::ios::binary);
        std::ostringstream ss;
        ss << ifs.rdbuf();

        return ss.str();
    }

    bool exists(const std::string &rel) const
    {
        return std::filesystem::exists(dir_ / rel);
    }

    // 一時ファイル (名前に ".tmp" を含むファイル) の数を返す。
    size_t countTempFiles() const
    {
        size_t count = 0U;

        for (const auto &entry : std::filesystem::directory_iterator(dir_))
        {
            if (entry.path().filename().u8string().find(".tmp") != std::string::npos)
            {
                count++;
            }
        }

        return count;
    }

  private:
    std::filesystem::path dir_;
};

int run_cli(std::vector<std::string> args, std::string *stdout_out, std::string *stderr_out)
{
    std::vector<std::vector<char>> bufs;
    std::vector<char *> argv;
    bufs.reserve(args.size() + 1U);
    argv.reserve(args.size() + 1U);
    args.insert(args.begin(), "porter-trace-config");

    for (const std::string &a : args)
    {
        bufs.emplace_back(a.begin(), a.end());
        bufs.back().push_back('\0');
    }

    for (auto &b : bufs)
    {
        argv.push_back(b.data());
    }

    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    int rc = __real_main(static_cast<int>(argv.size()), argv.data());
    *stdout_out = testing::internal::GetCapturedStdout();
    *stderr_out = testing::internal::GetCapturedStderr();

    return rc;
}

// 検査に通る絶対パス (OS ごとに絶対パスの形が異なる)。
#if defined(PLATFORM_WINDOWS)
const char *const kAbsDir = "C:/porter/trace";
#else  /* !PLATFORM_WINDOWS */
const char *const kAbsDir = "/var/log/porter/trace";
#endif /* PLATFORM_WINDOWS */

std::string sample_trace()
{
    return std::string("{\n"
                       "  // サービス 1001\n"
                       "  \"1001\": {\n"
                       "    \"verbosity\": \"head_n\", // 先頭だけ\n"
                       "    \"head_bytes\": 64,\n"
                       "    \"output_dir\": \"") +
           kAbsDir +
           "\"\n"
           "  },\n"
           "  /* サービス 2002 */\n"
           "  \"2002\": {\n"
           "    \"output_dir\": \"" +
           kAbsDir +
           "\"\n"
           "  }\n"
           "}\n";
}
} // namespace

// 使い方の表示と、引数の誤り (操作、ファイルの指定、対象の指定、サービス ID、キーと値) の終了コードの確認
// potr-req: id=POTR-TRACE-FUNC-017; uuid=02dfa448-fd99-4bd1-9674-937c36b60f30
TEST(porter_trace_configTest, verifiesHelpAndArgumentErrors)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("args");
    std::string trace = dir.writeFile("a.trace.jsonc", sample_trace());
    std::string out;
    std::string err;

    // Act & Assert
    EXPECT_EQ(0, run_cli({"-h"}, &out, &err)); // [確認_正常系] - -h で終了コード 0 を返すこと。

    // [確認_正常系] - 使い方に "operation" を含むこと。
    EXPECT_NE(std::string::npos, out.find("operation"));

    const std::vector<std::vector<std::string>> cases = {
        {},
        {"enable", "--trace-file", trace, "--service", "1001"},
        {"clear", "--trace-file", trace, "--config", trace, "--service", "1001"},
        {"clear", "--service", "1001"},
        {"set", "--trace-file", trace, "--all", "enabled=false"},
        {"set", "--trace-file", trace, "enabled=false"},
        {"set", "--trace-file", trace, "--service", "1001"},
        {"clear", "--trace-file", trace, "--service", "1001", "--all"},
        {"disable", "--trace-file", trace},
        {"clear", "--trace-file", trace, "--service", "1001", "enabled=false"},
        {"set", "--trace-file", trace, "--service", "01001", "enabled=false"},
        {"set", "--trace-file", trace, "--service", "+1001", "enabled=false"},
        {"set", "--trace-file", trace, "--service", "x", "enabled=false"},
        {"set", "--trace-file", trace, "--service", "1001", "unknown=1"},
        {"set", "--trace-file", trace, "--service", "1001", "enabled"},
        {"set", "--trace-file", trace, "--service", "1001", "enabled=yes"},
        {"set", "--trace-file", trace, "--service", "1001", "head_bytes=064"},
        {"set", "--trace-file", trace, "--service", "1001", "head_bytes=-1"},
        {"set", "--trace-file", trace, "--service", "1001", "head_bytes="},
        {"set", "--trace-file", trace, "--service", "1001", "head_bytes=1", "head_bytes=2"},
    };

    for (const auto &args : cases)
    {
        // [確認_異常系] - 引数の誤り (20 件) で終了コード 1 を返すこと。
        EXPECT_EQ(1, run_cli(args, &out, &err));
    }

    // [確認_異常系] - 引数の誤りでは専用ファイルが変わらないこと。
    EXPECT_EQ(sample_trace(), dir.readFile("a.trace.jsonc"));
}

// set が値だけを置き換え、コメントとほかのサービスを残すことの確認
// potr-req: id=POTR-TRACE-FUNC-016; uuid=106ec07b-5f69-41c3-a8d7-f67d6dac0336
TEST(porter_trace_configTest, setReplacesValueAndKeepsComments)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("replace");
    std::string trace = dir.writeFile("a.trace.jsonc", sample_trace());
    std::string expected = sample_trace();
    std::string out;
    std::string err;
    expected.replace(expected.find("\"head_bytes\": 64"), 16U, "\"head_bytes\": 128");

    // Act
    int rc = run_cli({"set", "--trace-file", trace, "--service", "1001", "head_bytes=128"}, &out, &err);

    // Assert
    EXPECT_EQ(0, rc);                                   // [確認_正常系] - 終了コード 0 を返すこと。
    EXPECT_EQ(expected, dir.readFile("a.trace.jsonc")); // [確認_正常系] - 値だけが置き換わり、コメントが残ること。
    EXPECT_EQ(0U, dir.countTempFiles());                // [確認_正常系] - 一時ファイルが残らないこと。
}

// set がキー、サービスの項目、専用ファイルを追加し、値の型を変換することの確認
// potr-req: id=POTR-TRACE-FUNC-020; uuid=877dea4d-b405-4f3c-a48a-f028f87bea91
// potr-req: id=POTR-TRACE-FUNC-021; uuid=a04066e3-8531-4613-9dc5-0baf3535b25c
// potr-req: id=POTR-TRACE-FUNC-022; uuid=48fd5828-f68d-41d1-874d-4a179c4d0a10
TEST(porter_trace_configTest, setAddsKeyServiceAndFile)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("add");
    std::string trace = dir.writeFile("a.trace.jsonc", sample_trace());
    std::string config = dir.writeFile("b.jsonc", "{}\n");
    std::string out;
    std::string err;

    // Act
    int rc_key = run_cli({"set", "--trace-file", trace, "--service", "1001", "plaintext=true",
                          "allow_body_types=PING,REPORT", "generations=5"},
                         &out, &err);
    int rc_service = run_cli({"set", "--trace-file", trace, "--service", "3003", "enabled=false"}, &out, &err);
    int rc_new = run_cli({"set", "--config", config, "--service", "1001", "verbosity=metadata",
                          std::string("output_dir=") + kAbsDir, "allow_body_types="},
                         &out, &err);
    int rc_missing =
        run_cli({"set", "--trace-file", dir.path("c.trace.jsonc"), "--service", "1001", "enabled=false"}, &out, &err);

    // Assert
    std::string content = dir.readFile("a.trace.jsonc");
    EXPECT_EQ(0, rc_key); // [確認_正常系] - キーの追加で終了コード 0 を返すこと。

    // [確認_正常系] - 既存の最後のキーの後ろにコンマを補い、キーを同じ字下げで追加すること。
    EXPECT_NE(std::string::npos,
              content.find(std::string("    \"output_dir\": \"") + kAbsDir +
                           "\",\n    \"plaintext\": true,\n    \"allow_body_types\": [\"PING\", \"REPORT\"],\n"
                           "    \"generations\": 5\n  },\n"));
    EXPECT_EQ(0, rc_service); // [確認_正常系] - サービスの追加で終了コード 0 を返すこと。

    // [確認_正常系] - 最上位の末尾にサービスの項目を追加すること。
    EXPECT_NE(std::string::npos, content.find("  },\n  \"3003\": {\n    \"enabled\": false\n  }\n}\n"));

    // [確認_正常系] - コメントが残ること。
    EXPECT_NE(std::string::npos, content.find("// サービス 1001\n"));
    EXPECT_EQ(0, rc_new); // [確認_正常系] - サービス設定のパスの指定で、専用ファイルを新規作成すること。

    // [確認_正常系] - 新規作成した専用ファイルの内容が、指定した値の JSON の字句であること。
    EXPECT_EQ(std::string("{\n  \"1001\": {\n    \"verbosity\": \"metadata\",\n    \"output_dir\": \"") + kAbsDir +
                  "\",\n    \"allow_body_types\": []\n  }\n}\n",
              dir.readFile("b.trace.jsonc"));
    EXPECT_EQ(1, rc_missing); // [確認_異常系] - 専用ファイルのパスの指定で、不在なら終了コード 1 を返すこと。
    EXPECT_FALSE(dir.exists("c.trace.jsonc")); // [確認_異常系] - 不在の専用ファイルを作成しないこと。
}

// set で min_free_space を 10 進の整数として指定でき、整数でない値と範囲外の値で置き換えないことの確認
// potr-req: id=POTR-TRACE-FUNC-021; uuid=a04066e3-8531-4613-9dc5-0baf3535b25c
// potr-req: id=POTR-TRACE-FUNC-084; uuid=0825f7c2-62a2-4a09-b6ab-fc284c73d59f
TEST(porter_trace_configTest, setAcceptsMinFreeSpace)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("space");
    std::string trace = dir.writeFile("a.trace.jsonc", sample_trace()); // [状態] - 専用ファイルを用意する。
    std::string added = "    \"output_dir\": \"" + std::string(kAbsDir) + "\",\n    \"min_free_space\": ";
    std::vector<int> codes;
    std::vector<std::string> contents;
    std::string out;
    std::string err;

    // Pre-Assert

    // Act
    // [手順] - サービス 1001 の min_free_space に、2 GiB、0、uint64 の最大値、最大値より 1 大きい値、負の値を順に指定する。
    for (const char *value : {"2147483648", "0", "18446744073709551615", "18446744073709551616", "-1"})
    {
        codes.push_back(run_cli(
            {"set", "--trace-file", trace, "--service", "1001", std::string("min_free_space=") + value}, &out, &err));
        contents.push_back(dir.readFile("a.trace.jsonc"));
    }

    // Assert
    EXPECT_EQ(0, codes[0]); // [確認_正常系] - 2 GiB の指定で終了コード 0 を返すこと。

    // [確認_正常系] - 引用符のない整数として、サービスの項目に追加すること。
    EXPECT_NE(std::string::npos, contents[0].find(added + "2147483648\n"));
    EXPECT_EQ(0, codes[1]); // [確認_正常系] - 0 の指定で終了コード 0 を返すこと。
    EXPECT_NE(std::string::npos, contents[1].find(added + "0\n")); // [確認_正常系] - 値を 0 に置き換えること。
    EXPECT_EQ(0, codes[2]); // [確認_正常系] - 最大値の指定で終了コード 0 を返すこと。

    // [確認_正常系] - 値を最大値に置き換えること。
    EXPECT_NE(std::string::npos, contents[2].find(added + "18446744073709551615\n"));
    EXPECT_NE(0, codes[3]);              // [確認_異常系] - 最大値を超える値で、0 以外の終了コードを返すこと。
    EXPECT_EQ(contents[2], contents[3]); // [確認_異常系] - 最大値を超える値で、置き換えないこと。
    EXPECT_NE(0, codes[4]);              // [確認_異常系] - 負の値で、0 以外の終了コードを返すこと。
    EXPECT_EQ(contents[2], contents[4]); // [確認_異常系] - 負の値で、置き換えないこと。
}

// 文字列の値のエスケープと、改行 (CRLF) の保持の確認
TEST(porter_trace_configTest, setEscapesStringsAndKeepsCrlf)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("escape");
    std::string trace = dir.writeFile("a.trace.jsonc", "{\r\n  \"1001\": {\r\n    \"enabled\": false\r\n  }\r\n}\r\n");
    std::string out;
    std::string err;
    std::string raw_dir = std::string(kAbsDir) + "/a\"b\\c";

    // Act
    int rc = run_cli({"set", "--trace-file", trace, "--service", "1001", "output_dir=" + raw_dir}, &out, &err);

    // Assert
    EXPECT_EQ(0, rc); // [確認_正常系] - 終了コード 0 を返すこと。

    // [確認_正常系] - 引用符と円記号をエスケープし、CRLF の改行で追加すること。
    EXPECT_EQ(std::string("{\r\n  \"1001\": {\r\n    \"enabled\": false,\r\n    \"output_dir\": \"") + kAbsDir +
                  "/a\\\"b\\\\c\"\r\n  }\r\n}\r\n",
              dir.readFile("a.trace.jsonc"));
}

// set の置き換える前の検査 (対象の誤りで置き換えない、ほかの誤りは警告) の確認
TEST(porter_trace_configTest, setValidatesTargetServiceBeforeReplacing)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("validate");
    std::string original = sample_trace();
    original.replace(original.find("  \"2002\": {\n"), 13U, "  \"2002\": {\n    \"generations\": 1,\n");
    std::string trace = dir.writeFile("a.trace.jsonc", original);
    std::string out;
    std::string err_target;
    std::string err_other;

    // Act
    int rc_target = run_cli({"set", "--trace-file", trace, "--service", "1001", "head_bytes=0"}, &out, &err_target);
    std::string after_target = dir.readFile("a.trace.jsonc");
    size_t temp_after_target = dir.countTempFiles();
    int rc_other = run_cli({"set", "--trace-file", trace, "--service", "1001", "head_bytes=32"}, &out, &err_other);

    // Assert
    EXPECT_EQ(2, rc_target);           // [確認_異常系] - 対象のサービスの誤りで終了コード 2 を返すこと。
    EXPECT_EQ(original, after_target); // [確認_異常系] - 対象のサービスの誤りでは置き換えないこと。
    EXPECT_EQ(0U, temp_after_target);  // [確認_異常系] - 置き換えない場合も一時ファイルが残らないこと。

    // [確認_異常系] - 対象の誤りの項目を標準エラーに出すこと。
    EXPECT_NE(std::string::npos, err_target.find("/1001/head_bytes"));
    EXPECT_EQ(0, rc_other); // [確認_正常系] - ほかのサービスの誤りだけなら終了コード 0 を返すこと。

    // [確認_正常系] - ほかのサービスの誤りを警告として標準エラーに出すこと。
    EXPECT_NE(std::string::npos, err_other.find("警告: /2002/generations"));

    // [確認_正常系] - ほかのサービスの誤りがあっても置き換えること。
    EXPECT_NE(std::string::npos, dir.readFile("a.trace.jsonc").find("\"head_bytes\": 32"));
}

// disable (サービスの指定とすべてのサービス) と、再有効化で設定が残ることの確認
// potr-req: id=POTR-TRACE-FUNC-019; uuid=5e516919-1ec8-4d0b-93fd-c5043cf146cb
TEST(porter_trace_configTest, disableKeepsSettingsAndReenable)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("disable");
    std::string trace = dir.writeFile("a.trace.jsonc", sample_trace());
    std::string out;
    std::string err;

    // Act
    int rc_one = run_cli({"disable", "--trace-file", trace, "--service", "2002"}, &out, &err);
    std::string after_one = dir.readFile("a.trace.jsonc");
    int rc_all = run_cli({"disable", "--trace-file", trace, "--all"}, &out, &err);
    std::string after_all = dir.readFile("a.trace.jsonc");
    int rc_again = run_cli({"disable", "--trace-file", trace, "--all"}, &out, &err);
    std::string out_again = out;
    int rc_enable = run_cli({"set", "--trace-file", trace, "--service", "1001", "enabled=true"}, &out, &err);
    std::string after_enable = dir.readFile("a.trace.jsonc");

    // Assert
    EXPECT_EQ(0, rc_one); // [確認_正常系] - サービスの指定の disable で終了コード 0 を返すこと。

    // [確認_正常系] - 指定したサービスだけ enabled を false にすること。
    EXPECT_NE(std::string::npos, after_one.find(std::string("\"") + kAbsDir + "\",\n    \"enabled\": false\n  }\n}"));

    // [確認_正常系] - ほかのサービスを変えないこと。
    EXPECT_EQ(std::string::npos, after_one.find("\"enabled\": false\n  },"));
    EXPECT_EQ(0, rc_all); // [確認_正常系] - すべてのサービスの disable で終了コード 0 を返すこと。

    // [確認_正常系] - すべてのサービスの enabled が false になること (2 件)。
    EXPECT_NE(after_all.find("\"enabled\": false"), after_all.rfind("\"enabled\": false"));
    EXPECT_EQ(0, rc_again); // [確認_正常系] - すでに無効の場合も終了コード 0 を返すこと。
    EXPECT_NE(std::string::npos, out_again.find("変更はありません")); // [確認_正常系] - 変更がないことを示すこと。
    EXPECT_EQ(0, rc_enable); // [確認_正常系] - 再有効化で終了コード 0 を返すこと。

    // [確認_正常系] - 再有効化の後も、無効化の前の設定が残ること。
    EXPECT_NE(std::string::npos, after_enable.find("\"head_bytes\": 64,"));

    // [確認_正常系] - enabled が true になること。
    EXPECT_NE(std::string::npos, after_enable.find("\"enabled\": true"));
}

// clear (サービスの指定とすべてのサービス) と、対象やファイルがない場合の確認
// potr-req: id=POTR-TRACE-FUNC-018; uuid=650cab40-28c1-4a75-a976-ced6e371d58b
TEST(porter_trace_configTest, clearRemovesItemsAndKeepsComments)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("clear");
    std::string trace = dir.writeFile("a.trace.jsonc", sample_trace());
    std::string out;
    std::string err;

    // Act
    int rc_last = run_cli({"clear", "--trace-file", trace, "--service", "2002"}, &out, &err);
    std::string after_last = dir.readFile("a.trace.jsonc");
    int rc_none = run_cli({"clear", "--trace-file", trace, "--service", "9999"}, &out, &err);
    std::string after_none = dir.readFile("a.trace.jsonc");
    int rc_all = run_cli({"clear", "--trace-file", trace, "--all"}, &out, &err);
    std::string after_all = dir.readFile("a.trace.jsonc");
    int rc_no_file = run_cli({"clear", "--trace-file", dir.path("x.trace.jsonc"), "--all"}, &out, &err);
    int rc_no_file_disable = run_cli({"disable", "--config", dir.path("y.jsonc"), "--all"}, &out, &err);

    // Assert
    EXPECT_EQ(0, rc_last); // [確認_正常系] - 最後のサービスの clear で終了コード 0 を返すこと。

    // [確認_正常系] - 最後の項目を取り除き、前の項目のコンマも取り除くこと。
    EXPECT_NE(std::string::npos, after_last.find(std::string("\"") + kAbsDir + "\"\n  }\n  /* サービス 2002 */\n}\n"));
    EXPECT_EQ(0, rc_none);             // [確認_正常系] - 対象の項目がない場合も終了コード 0 を返すこと。
    EXPECT_EQ(after_last, after_none); // [確認_正常系] - 対象の項目がない場合はファイルを変えないこと。
    EXPECT_EQ(0, rc_all);              // [確認_正常系] - すべてのサービスの clear で終了コード 0 を返すこと。

    // [確認_正常系] - すべての項目を取り除き、項目の外のコメントを残すこと。
    EXPECT_EQ("{\n  // サービス 1001\n  /* サービス 2002 */\n}\n", after_all);
    EXPECT_EQ(0, rc_no_file);         // [確認_正常系] - 専用ファイルがない場合の clear で終了コード 0 を返すこと。
    EXPECT_EQ(0, rc_no_file_disable); // [確認_正常系] - 専用ファイルがない場合の disable で終了コード 0 を返すこと。
    EXPECT_FALSE(dir.exists("x.trace.jsonc")); // [確認_正常系] - 専用ファイルを作成しないこと。
    EXPECT_FALSE(dir.exists("y.trace.jsonc")); // [確認_正常系] - 専用ファイルを作成しないこと。
}

// JSONC として解析できない専用ファイルと、重複したサービスの項目で終了コード 2 を返すことの確認
TEST(porter_trace_configTest, reportsUnparsableFileAndDuplicateService)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("broken");
    std::string broken = dir.writeFile("a.trace.jsonc", "{ \"1001\": { \"enabled\": false }\n");
    std::string dup = dir.writeFile("b.trace.jsonc", "{ \"1001\": {}, \"1001\": {} }\n");
    std::string out;
    std::string err;

    // Act & Assert
    // [確認_異常系] - 解析できない専用ファイルに対する set の終了コードが 2 であること。
    EXPECT_EQ(2, run_cli({"set", "--trace-file", broken, "--service", "1001", "enabled=true"}, &out, &err));

    // [確認_異常系] - 解析できない専用ファイルに対する clear の終了コードが 2 であること。
    EXPECT_EQ(2, run_cli({"clear", "--trace-file", broken, "--all"}, &out, &err));

    // [確認_異常系] - 解析できない専用ファイルに対する disable の終了コードが 2 であること。
    EXPECT_EQ(2, run_cli({"disable", "--trace-file", broken, "--all"}, &out, &err));

    // [確認_異常系] - 対象のサービスの項目が重複している場合に、set の終了コードが 2 であること。
    EXPECT_EQ(2, run_cli({"set", "--trace-file", dup, "--service", "1001", "enabled=true"}, &out, &err));

    // [確認_異常系] - 対象のサービスの項目が重複している場合に、disable の終了コードが 2 であること。
    EXPECT_EQ(2, run_cli({"disable", "--trace-file", dup, "--service", "1001"}, &out, &err));
}

// 置き換えの失敗で、初回の後に 3 秒の間隔で 2 回再試行し、最後まで失敗したら元のファイルを残すことの確認
// potr-req: id=POTR-TRACE-FUNC-024; uuid=0a22b276-ec66-44f2-852b-0e3fa418ba0c
// potr-req: id=POTR-TRACE-QUAL-001; uuid=ac2349bc-e53f-4f42-9b00-22f2a10eb7de
TEST(porter_trace_configTest, retriesRenameTwiceAndKeepsOriginalOnFailure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("retry_fail");
    std::string trace = dir.writeFile("a.trace.jsonc", sample_trace());
    std::string out;
    std::string err;
    cplat_timespan three_seconds{};
    ASSERT_EQ(CPLAT_OK, cplat_timespan_from_seconds(3, &three_seconds)); // [状態確認] - 3 秒の時間幅を作れること。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_rename() が 3 回呼び出され、いずれも失敗すること。
    // [Pre-Assert手順] - cplat_rename() から CPLAT_ERR_BUSY を返す。
    EXPECT_CALL(mock_cplat, cplat_rename(_, StrEq(trace), _)).Times(3).WillRepeatedly(Return(CPLAT_ERR_BUSY));

    // [Pre-Assert確認_異常系] - cplat_sleep() が 3 秒で 2 回呼び出されること。
    // [Pre-Assert手順] - cplat_sleep() から、実際には待たずに CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_sleep(_))
        .Times(2)
        .WillRepeatedly(
            [three_seconds](cplat_timespan span)
            {
                // [Pre-Assert確認_異常系] - 待つ時間が 3 秒であること。
                EXPECT_EQ(0, memcmp(&span, &three_seconds, sizeof(span)));
                return CPLAT_OK;
            });

    // Act
    int rc = run_cli({"disable", "--trace-file", trace, "--all"}, &out, &err);

    // Assert
    EXPECT_EQ(1, rc);                                         // [確認_異常系] - 終了コード 1 を返すこと。
    EXPECT_EQ(sample_trace(), dir.readFile("a.trace.jsonc")); // [確認_異常系] - 元のファイルが残ること。
    EXPECT_EQ(0U, dir.countTempFiles());                      // [確認_異常系] - 一時ファイルを削除すること。
}

// 置き換えが再試行で成功した場合に、終了コード 0 で置き換えることの確認
// potr-req: id=POTR-TRACE-FUNC-024; uuid=0a22b276-ec66-44f2-852b-0e3fa418ba0c
TEST(porter_trace_configTest, succeedsWhenRenameRecovers)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("retry_ok");
    std::string trace = dir.writeFile("a.trace.jsonc", sample_trace());
    std::string out;
    std::string err;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_rename() が 2 回失敗し、3 回目に成功すること。
    // [Pre-Assert手順] - cplat_rename() から、1 回目と 2 回目は CPLAT_ERR_BUSY を返し、3 回目は製品 (prod) の処理へ委譲する。
    EXPECT_CALL(mock_cplat, cplat_rename(_, StrEq(trace), _))
        .Times(3)
        .WillOnce(Return(CPLAT_ERR_BUSY))
        .WillOnce(Return(CPLAT_ERR_BUSY))
        .WillOnce(delegate_real_cplat_rename);

    // [Pre-Assert確認_正常系] - cplat_sleep() が 2 回呼び出されること (実際には待たない)。
    // [Pre-Assert手順] - cplat_sleep() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_sleep(_)).Times(2).WillRepeatedly(Return(CPLAT_OK));

    // Act
    int rc = run_cli({"disable", "--trace-file", trace, "--service", "1001"}, &out, &err);

    // Assert
    EXPECT_EQ(0, rc); // [確認_正常系] - 終了コード 0 を返すこと。

    // [確認_正常系] - 置き換え後の内容になること。
    EXPECT_NE(std::string::npos, dir.readFile("a.trace.jsonc").find("\"enabled\": false"));
    EXPECT_EQ(0U, dir.countTempFiles()); // [確認_正常系] - 一時ファイルが残らないこと。
}

// 所有者、グループ、権限を引き継げない場合に、置き換えずに一時ファイルを削除することの確認
// potr-req: id=POTR-TRACE-FUNC-023; uuid=cf5cbcbf-b8fd-4e91-a4ee-8296b5a221e8
TEST(porter_trace_configTest, failsWhenSecurityCannotBeCopied)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("security");
    std::string trace = dir.writeFile("a.trace.jsonc", sample_trace());
    std::string out;
    std::string err;

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_file_copy_security() が元のファイルを引き継ぎ元として呼ばれ、失敗すること。
    // [Pre-Assert手順] - cplat_file_copy_security() から CPLAT_ERR_PERMISSION_DENIED を返す。
    EXPECT_CALL(mock_cplat, cplat_file_copy_security(StrEq(trace), _, _)).WillOnce(Return(CPLAT_ERR_PERMISSION_DENIED));

    // [Pre-Assert確認_異常系] - cplat_rename() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_rename(_, _, _)).Times(0);

    // Act
    int rc = run_cli({"disable", "--trace-file", trace, "--all"}, &out, &err);

    // Assert
    EXPECT_EQ(1, rc);                                         // [確認_異常系] - 終了コード 1 を返すこと。
    EXPECT_EQ(sample_trace(), dir.readFile("a.trace.jsonc")); // [確認_異常系] - 元のファイルが残ること。
    EXPECT_EQ(0U, dir.countTempFiles());                      // [確認_異常系] - 一時ファイルを削除すること。
}

#if defined(PLATFORM_LINUX)
// 置き換えたファイルと新規作成したファイルが、引き継ぎ元の権限になることの確認 (Linux の実ファイル)
// potr-req: id=POTR-TRACE-FUNC-020; uuid=877dea4d-b405-4f3c-a48a-f028f87bea91
TEST(porter_trace_configTest, keepsPermissionOfOriginalAndConfig)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    TempDirGuard dir("perm");
    std::string trace = dir.writeFile("a.trace.jsonc", sample_trace());
    std::string config = dir.writeFile("b.jsonc", "{}\n");
    std::string out;
    std::string err;
    struct stat st_trace{};
    struct stat st_new{};
    ASSERT_EQ(0, chmod(trace.c_str(), 0640));  // [状態確認] - 元のファイルを 0640 にできること。
    ASSERT_EQ(0, chmod(config.c_str(), 0604)); // [状態確認] - サービス設定を 0604 にできること。

    // Act
    int rc_trace = run_cli({"disable", "--trace-file", trace, "--all"}, &out, &err);
    int rc_new = run_cli({"set", "--config", config, "--service", "1001", "enabled=false"}, &out, &err);

    // Assert
    EXPECT_EQ(0, rc_trace);                                     // [確認_正常系] - 置き換えで終了コード 0 を返すこと。
    ASSERT_EQ(0, stat(trace.c_str(), &st_trace));               // [状態確認] - 置き換えたファイルを stat できること。
    EXPECT_EQ(0640U, (unsigned int)(st_trace.st_mode & 07777)); // [確認_正常系] - 元のファイルの権限を引き継ぐこと。
    EXPECT_EQ(0, rc_new);                                       // [確認_正常系] - 新規作成で終了コード 0 を返すこと。
    ASSERT_EQ(0, stat(dir.path("b.trace.jsonc").c_str(), &st_new)); // [状態確認] - 作成したファイルを stat できること。
    EXPECT_EQ(0604U, (unsigned int)(st_new.st_mode & 07777)); // [確認_正常系] - サービス設定の権限を引き継ぐこと。
}
#endif /* PLATFORM_LINUX */
