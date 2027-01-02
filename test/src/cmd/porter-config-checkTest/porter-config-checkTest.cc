/**
 *******************************************************************************
 *  @file           porter-config-checkTest.cc
 *  @brief          設定確認用 CLI (porter-config-check) の単体テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/11/24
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

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace testing;

namespace
{
class TempDirGuard
{
  public:
    explicit TempDirGuard(const std::string &tag)
    {
        std::filesystem::path base = std::filesystem::temp_directory_path();
        dir_ = base / ("porter_cfg_check_test_" + tag);
        std::error_code ec;
        std::filesystem::remove_all(dir_, ec);
        std::filesystem::create_directories(dir_, ec);
    }

    ~TempDirGuard()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir_, ec);
    }

    std::string writeFile(const std::string &rel, const std::string &content) const
    {
        std::filesystem::path p = dir_ / rel;
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
        FILE *fp = cplat_fopen(p.u8string().c_str(), "wb", nullptr);
        if (fp == nullptr)
        {
            return "";
        }

        size_t n = fwrite(content.data(), 1U, content.size(), fp);
        (void)fclose(
            fp); // テスト用一時ファイルの書き込み後クローズであり、書込バイト数で結果を検証するため戻り値は明示的に破棄する。

        return (n == content.size()) ? p.u8string() : "";
    }

    std::string subDir(const std::string &rel) const
    {
        std::filesystem::path p = dir_ / rel;
        std::error_code ec;
        std::filesystem::create_directories(p, ec);

        return p.u8string();
    }

  private:
    std::filesystem::path dir_;
};

std::string replace_backslashes(const std::string &s)
{
    std::string out;

    for (char raw_c : s)
    {
        unsigned char c = static_cast<unsigned char>(raw_c);
        if (c == '\\')
        {
            out += "\\\\";
        }
        else if (c < 0x20U || c == 0x7FU)
        {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\x%02X", (unsigned int)c);
            out += buf;
        }
        else
        {
            out.push_back((char)c);
        }
    }

    return out;
}

int run_cli(std::vector<std::string> args, std::string *stdout_out, std::string *stderr_out)
{
    std::vector<std::vector<char>> bufs;
    std::vector<char *> argv;
    bufs.reserve(args.size());
    argv.reserve(args.size());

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

std::string find_sample_config()
{
    std::filesystem::path p = std::filesystem::current_path();
    while (!p.empty() && !std::filesystem::exists(p / "prod" / "sample-config" / "porter-services.jsonc"))
    {
        if (p == p.parent_path())
        {
            return "";
        }

        p = p.parent_path();
    }

    return p.empty() ? "" : (p / "prod" / "sample-config" / "porter-services.jsonc").u8string();
}
} // namespace

// -h、引数誤り (位置引数なし・未知オプション・--role 不正値)、不在ファイル (1)、sample-config (0) の終了コード確認
TEST(porter_config_checkTest, verifiesHelpArgErrorsIoFailureAndSampleConfig)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    std::string out;
    std::string err;

    // 1) --help -> 0
    int rc_help = run_cli({"porter-config-check", "-h"}, &out, &err);
    EXPECT_EQ(0, rc_help); // [確認_正常系] - -h で終了コード 0 を返すこと。

    // [確認_正常系] - "porter-config-check" を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find("porter-config-check"));

    // 2) 位置引数不足 -> 1
    int rc_no_pos = run_cli({"porter-config-check"}, &out, &err);
    EXPECT_EQ(1, rc_no_pos);   // [確認_異常系] - config_path 欠如で終了コード 1 を返すこと。
    EXPECT_FALSE(err.empty()); // [確認_異常系] - err.empty() の戻り値が false であること。

    // 3) 未知オプション -> 1
    int rc_unk_opt = run_cli({"porter-config-check", "--no-such-opt", "a.jsonc"}, &out, &err);
    EXPECT_EQ(1, rc_unk_opt); // [確認_異常系] - 未知のオプションで終了コード 1 を返すこと。

    // 4) --role 不正値 -> 1
    int rc_bad_role = run_cli({"porter-config-check", "--role", "invalid", "a.jsonc"}, &out, &err);
    EXPECT_EQ(1, rc_bad_role); // [確認_異常系] - --role 不正値で終了コード 1 を返すこと。

    // [確認_異常系] - "--role" を探した err.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, err.find("--role"));

    // 5) 存在しないファイル -> 1 (STDERR に POTR_ERR_IO)
    int rc_missing = run_cli({"porter-config-check", "Z:/no/such/file/porter-missing.jsonc"}, &out, &err);
    EXPECT_EQ(1, rc_missing); // [確認_異常系] - 存在しないファイルで終了コード 1 を返すこと。

    // [確認_異常系] - "エラー: 設定ファイルを読み取れません:" を探した err.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, err.find("エラー: 設定ファイルを読み取れません:"));

    // [確認_異常系] - "POTR_ERR_IO" を探した err.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, err.find("POTR_ERR_IO"));
    EXPECT_TRUE(out.empty()); // [確認_異常系] - out.empty() の戻り値が true であること。

    // 6) リポジトリの sample-config/porter-services.jsonc -> 0
    std::string sample = find_sample_config();
    ASSERT_FALSE(sample.empty()); // [状態確認] - sample.empty() の戻り値が false であること。
    int rc_sample = run_cli({"porter-config-check", sample}, &out, &err);
    EXPECT_EQ(0, rc_sample); // [確認_正常系] - sample-config が終了コード 0 になること。

    // [確認_正常系] - ": OK (" を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": OK ("));
    EXPECT_TRUE(err.empty()); // [確認_正常系] - err.empty() の戻り値が true であること。
}

// 誤り書式・全誤り種別・[expected: ...]・ルート '/'・エスケープ・サービス順行・不正 ID 時の非表示・鍵非漏洩の確認
TEST(porter_config_checkTest, formatsIssuesServicesSummaryEscapingAndSecretMasking)
{
    // Arrange
    TempDirGuard dir("formats");
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    std::string out;
    std::string err;

    // 1) 構文誤り (ファイル:行:桁: error: syntax:)
    std::string syn_path = dir.writeFile("syn.jsonc", "{\n  \"global\":{,}\n}\n");
    int rc_syn = run_cli({"porter-config-check", syn_path}, &out, &err);
    EXPECT_EQ(2, rc_syn); // [確認_異常系] - 構文誤りで終了コード 2。

    // [確認_異常系] - syn_path のエスケープ結果に ":2:" を連結した文字列を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(replace_backslashes(syn_path) + ":2:"));

    // [確認_異常系] - ": error: syntax:" を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: syntax:"));

    // [確認_異常系] - ": 1 error(s)\n" を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": 1 error(s)\n"));

    // [確認_異常系] - ": service " を探した out.find() の戻り値が std::string::npos であること。
    EXPECT_EQ(std::string::npos, out.find(": service "));

    // 2) 構文以外の全種別 + 制御文字/バックスラッシュ エスケープ + encrypt_key 非漏洩
    const std::string secret = "cli-secret-passphrase-abc";
    std::string multi_path = dir.writeFile("multi.jsonc", "{\n"
                                                          "  \"global\": {\n"
                                                          "    \"window_size\": 1,\n"
                                                          "    \"window_size\": 2,\n"
                                                          "    \"unknown_global\": 1,\n"
                                                          "    \"bad\\\\key\\u0001\": 1,\n"
                                                          "    \"max_payload\": true\n"
                                                          "  },\n"
                                                          "  \"services\": {\n"
                                                          "    \"20\": {\n"
                                                          "      \"type\": \"tcp\",\n"
                                                          "      \"dst_addr1\": \"127.0.0.1\",\n"
                                                          "      \"ttl\": 1,\n"
                                                          "      \"encrypt_key\": \"" +
                                                              secret +
                                                              "\"\n"
                                                              "    },\n"
                                                              "    \"10\": {\n"
                                                              "      \"type\": \"unicast_bidir\",\n"
                                                              "      \"dst_port\": \"badnum\"\n"
                                                              "    }\n"
                                                              "  }\n"
                                                              "}\n");
    int rc_multi = run_cli({"porter-config-check", multi_path}, &out, &err);
    EXPECT_EQ(2, rc_multi); // [確認_異常系] - 複数種別誤りで終了コード 2。

    // [確認_異常系] - ": error: range: /global/window_size: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: range: /global/window_size: "));

    // [確認_異常系] - "[expected: 2..256]" を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find("[expected: 2..256]"));

    // [確認_異常系] - ": error: duplicate-key: /global/window_size: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: duplicate-key: /global/window_size: "));

    // [確認_異常系] - ": error: unknown-key: /global/unknown_global: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: unknown-key: /global/unknown_global: "));

    // [確認_異常系] - ": error: unknown-key: /global/bad\\\\key\\x01: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: unknown-key: /global/bad\\\\key\\x01: "));

    // [確認_異常系] - ": error: type: /global/max_payload: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: type: /global/max_payload: "));

    // [確認_異常系] - ": error: not-applicable: /services/20/ttl: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: not-applicable: /services/20/ttl: "));

    // [確認_異常系] - ": error: missing: /services/20/dst_port: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: missing: /services/20/dst_port: "));

    // [確認_異常系] - ": error: value: /services/10/dst_port: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: value: /services/10/dst_port: "));

    // [確認_異常系] - ": error: constraint: /services/10/dst_addr1: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: constraint: /services/10/dst_addr1: "));

    // サービス順行 (20 -> 10) が保持されること
    size_t pos20 = out.find(": service 20: ");
    size_t pos10 = out.find(": service 10: ");
    EXPECT_NE(std::string::npos, pos20); // [確認_異常系] - pos20 が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, pos10); // [確認_異常系] - pos10 が std::string::npos 以外であること。
    EXPECT_LT(pos20, pos10);             // [確認_異常系] - ファイル記載順 (20 -> 10) でサービス行が出力されること。

    // [確認_異常系] - secret を探した out.find() の戻り値が std::string::npos であること。
    EXPECT_EQ(std::string::npos, out.find(secret));

    // [確認_異常系] - secret を探した err.find() の戻り値が std::string::npos であること。(encrypt_key の値が stdout と stderr に出ないことの確認)
    EXPECT_EQ(std::string::npos, err.find(secret));

    // 3) ルート誤り ('/') + service-id 不正 -> サービスごとの行を出さず、合計件数のみ出力
    std::string root_err_path = dir.writeFile("badroot.jsonc", "[]");
    int rc_arr = run_cli({"porter-config-check", root_err_path}, &out, &err);
    EXPECT_EQ(2, rc_arr); // [確認_異常系] - ルート誤りの入力に対する run_cli() の戻り値が 2 であること。

    // [確認_異常系] - ": error: type: /: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: type: /: "));

    // [確認_異常系] - ": service " を探した out.find() の戻り値が std::string::npos であること。
    EXPECT_EQ(std::string::npos, out.find(": service "));

    std::string bad_id_path = dir.writeFile("badid.jsonc", "{\"services\":{\"010\":{\"type\":\"unicast\"}}}");
    int rc_badid = run_cli({"porter-config-check", bad_id_path}, &out, &err);
    EXPECT_EQ(2, rc_badid); // [確認_異常系] - service-id が不正な入力に対する run_cli() の戻り値が 2 であること。

    // [確認_異常系] - ": error: service-id: /services/010: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: service-id: /services/010: "));

    // [確認_異常系] - ": service 010:" を探した out.find() の戻り値が std::string::npos であること。
    EXPECT_EQ(std::string::npos, out.find(": service 010:"));

    // [確認_異常系] - ": 1 error(s)\n" を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": 1 error(s)\n"));
}

// --role、--check-files (通常ファイル/不在/ディレクトリ/fopen 失敗、未指定時非統計)、単一解析差し替え不変の確認
TEST(porter_config_checkTest, checksRolesAuthFilesAndSingleParseGuarantee)
{
    // Arrange
    TempDirGuard dir("files");
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    std::string out;
    std::string err;

    // 1) --role フィルタリング
    std::string role_path =
        dir.writeFile("role.jsonc", "{\"services\":{\"1\":{\"type\":\"unicast_bidir\",\"dst_port\":5001}}}");
    int rc_recv = run_cli({"porter-config-check", "--role", "receiver", role_path}, &out, &err);
    EXPECT_EQ(0, rc_recv); // [確認_正常系] - --role receiver では送信側専用 constraint が出ず 0 になること。

    // [確認_正常系] - ": service 1: OK\n" を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": service 1: OK\n"));

    int rc_send = run_cli({"porter-config-check", "--role", "sender", role_path}, &out, &err);
    EXPECT_EQ(2, rc_send); // [確認_異常系] - --role sender では 2 になること。

    // 2) --check-files 未指定時は cplat_stat を呼ばない
    std::string cert_ok = dir.writeFile("certs/c.pem", "dummy");
    std::string key_ok = dir.writeFile("certs/k.pem", "dummy");
    std::string missing_ca = dir.subDir("certs") + "/missing_ca.pem";
    std::string subdir_crl = dir.subDir("certs/dir_as_crl");
    std::string pin_unreadable = dir.writeFile("certs/pin_locked.pem", "dummy");
    std::string cf_path = dir.writeFile("cf.jsonc", "{\n"
                                                    "  \"services\": {\n"
                                                    "    \"500\": {\n"
                                                    "      \"type\": \"tcp\",\n"
                                                    "      \"dst_addr1\": \"127.0.0.1\",\n"
                                                    "      \"dst_port\": 5001,\n"
                                                    "      \"auth\": \"cert\",\n"
                                                    "      \"cert_file\": \"" +
                                                        replace_backslashes(cert_ok) +
                                                        "\",\n"
                                                        "      \"key_file\": \"" +
                                                        replace_backslashes(key_ok) +
                                                        "\",\n"
                                                        "      \"ca_file\": \"" +
                                                        replace_backslashes(missing_ca) +
                                                        "\",\n"
                                                        "      \"crl_file\": \"" +
                                                        replace_backslashes(subdir_crl) +
                                                        "\",\n"
                                                        "      \"pinned_certs\": [\"" +
                                                        replace_backslashes(pin_unreadable) +
                                                        "\"],\n"
                                                        "      \"peer_names\": [\"peer\"]\n"
                                                        "    }\n"
                                                        "  }\n"
                                                        "}\n");

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_stat() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_stat(_, _, _)).Times(0);

    // Act
    int rc_no_cf = run_cli({"porter-config-check", cf_path}, &out, &err);

    // Assert
    EXPECT_EQ(0, rc_no_cf); // [確認_正常系] - --check-files 未指定時はファイル確認を行わず 0 になること。

    // 3) --check-files 指定時 + 単一解析中のファイル差し替えで元のサービスのみ出力
    // Pre-Assert_2
    Mock::VerifyAndClearExpectations(&mock_cplat);

    // [Pre-Assert確認_正常系] - cplat_fopen() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_fopen(_, _, _)).Times(AnyNumber());

    // [Pre-Assert確認_異常系] - pin_unreadable と等しい文字列、"rb" と等しい文字列、nullptr を指定して cplat_fopen() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_fopen() から nullptr を返す。
    EXPECT_CALL(mock_cplat, cplat_fopen(StrEq(pin_unreadable), StrEq("rb"), nullptr)).WillOnce(Return(nullptr));

    // 単一解析検証のため、cert_file の stat 時にファイル内容を別サービスへ差し替える
    bool swapped = false;

    // [状態] - cplat_stat() から、cert_file の確認時に cf.jsonc を別サービスの内容へ差し替えた後、製品 (prod) の処理へ委譲するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_stat(_, _, _))
        .WillByDefault(
            [&](cplat_file_stat_t *st, cplat_error *detail, const char *p) -> int
            {
                if (!swapped && p != nullptr && std::string(p) == cert_ok)
                {
                    swapped = true;
                    dir.writeFile(
                        "cf.jsonc",
                        "{\"services\":{\"999\":{\"type\":\"unicast\",\"src_addr1\":\"127.0.0.1\",\"dst_addr1\":"
                        "\"127.0.0.1\",\"dst_port\":5001}}}");
                }
                return delegate_real_cplat_stat(st, detail, p);
            });

    // Act_2
    int rc_cf = run_cli({"porter-config-check", "--check-files", cf_path}, &out, &err);

    // Assert_2
    EXPECT_EQ(2, rc_cf); // [確認_異常系] - 不在・ディレクトリ・fopen 失敗を検出し終了コード 2 になること。

    // [確認_異常系] - ": error: file: /services/500/ca_file: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: file: /services/500/ca_file: "));

    // [確認_異常系] - ": error: file: /services/500/crl_file: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: file: /services/500/crl_file: "));

    // [確認_異常系] - ": error: file: /services/500/pinned_certs/0: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: file: /services/500/pinned_certs/0: "));

    // [確認_異常系] - ": service 500: 3 error(s)\n" を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": service 500: 3 error(s)\n"));

    // [確認_異常系] - ": service 999:" を探した out.find() の戻り値が std::string::npos であること。(差し替え後の 999 が出力されず、1 回の解析結果のみで集計されることの確認)
    EXPECT_EQ(std::string::npos, out.find(": service 999:"));
}

// 読み取れなかった設定ファイルとトレース設定ファイルの名前を診断に出し、見つけた誤りの行を残して、終了コード 1 で終了することの確認
// 開けても読めない状態を、管理者で実行した場合も両 OS で作れるように、ファイルのパスにディレクトリを置く。
// potr-req: id=POTR-CONFIG-FUNC-012; uuid=376296ba-35d3-4490-b63f-5b43c564ef49
// potr-req: id=POTR-TRACE-FUNC-008; uuid=d1da053b-2a4c-48c2-bf9d-b3c915572467
TEST(porter_config_checkTest, namesUnreadableFilesAndKeepsReportedIssues)
{
    // Arrange
    TempDirGuard dir("unreadable");
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    std::string out_trace;
    std::string err_trace;
    std::string out_both;
    std::string err_both;
    std::string out_config;
    std::string err_config;
    std::string out_access;
    std::string err_access;

    // [状態] - 誤りが 1 件ある設定ファイル a.jsonc と、a.trace.jsonc という名前のディレクトリを用意する。
    const std::string config_a = dir.writeFile(
        "a.jsonc", "{\"global\":{\"window_size\":1},\"services\":{\"1\":{\"type\":\"unicast\",\"src_addr1\":"
                   "\"127.0.0.1\",\"dst_addr1\":\"127.0.0.1\",\"dst_port\":5001}}}");
    const std::string trace_a = dir.subDir("a.trace.jsonc");

    // [状態] - b.jsonc と b.trace.jsonc という名前のディレクトリを用意する。
    const std::string config_b = dir.subDir("b.jsonc");
    const std::string trace_b = dir.subDir("b.trace.jsonc");

    // [状態] - c.jsonc という名前のディレクトリと、誤りが 1 件あるトレース設定ファイル c.trace.jsonc を用意する。
    const std::string config_c = dir.subDir("c.jsonc");
    const std::string trace_c = dir.writeFile("c.trace.jsonc", "{\"1\":{\"enabled\":false,\"unknown\":1}}");

    // [状態] - 誤りのない設定ファイル d.jsonc と、d.trace.jsonc という名前のディレクトリを用意する。
    const std::string config_d =
        dir.writeFile("d.jsonc", "{\"services\":{\"1\":{\"type\":\"unicast\",\"src_addr1\":\"127.0.0.1\","
                                 "\"dst_addr1\":\"127.0.0.1\",\"dst_port\":5001}}}");
    const std::string trace_d = dir.subDir("d.trace.jsonc");
    const std::string config_text = "エラー: 設定ファイルを読み取れません: ";
    const std::string trace_text = "エラー: トレース設定ファイルを読み取れません: ";

    // [状態] - d.trace.jsonc のパスを指定した cplat_access() から、有無を確かめられないことを示す EACCES を記録して -1 を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_access(StrEq(trace_d), _, _))
        .WillByDefault(
            [](const char *, int, cplat_error *detail)
            {
                cplat_error_capture_errno(detail, EACCES);
                return -1;
            });

    // Pre-Assert

    // Act
    // [手順] - トレース設定ファイルだけを読み取れない a.jsonc を検査する。
    int rc_trace = run_cli({"porter-config-check", config_a}, &out_trace, &err_trace);

    // [手順] - 両方を読み取れない b.jsonc を検査する。
    int rc_both = run_cli({"porter-config-check", config_b}, &out_both, &err_both);

    // [手順] - 設定ファイルだけを読み取れない c.jsonc を検査する。
    int rc_config = run_cli({"porter-config-check", config_c}, &out_config, &err_config);

    // [手順] - トレース設定ファイルの有無も確かめられない d.jsonc を検査する。
    int rc_access = run_cli({"porter-config-check", config_d}, &out_access, &err_access);

    // Assert
    EXPECT_EQ(1, rc_trace); // [確認_異常系] - トレース設定ファイルを読み取れない場合に、終了コードが 1 であること。

    // [確認_異常系] - 診断が、トレース設定ファイルの名前の 1 行だけであること。
    EXPECT_EQ(trace_text + trace_a + " (POTR_ERR_IO)\n", err_trace);

    // [確認_異常系] - 標準出力に、設定ファイルの誤りの行が残ること。
    EXPECT_NE(std::string::npos, out_trace.find(": error: range: /global/window_size: "));

    // [確認_異常系] - 検査を終えていないため、サービスごとの行を出力しないこと。
    EXPECT_EQ(std::string::npos, out_trace.find(": service "));
    EXPECT_EQ(1, rc_both); // [確認_異常系] - 両方を読み取れない場合に、終了コードが 1 であること。

    // [確認_異常系] - 診断が、設定ファイルとトレース設定ファイルの名前の 2 行であること。
    EXPECT_EQ(config_text + config_b + " (POTR_ERR_IO)\n" + trace_text + trace_b + " (POTR_ERR_IO)\n", err_both);
    EXPECT_EQ("", out_both); // [確認_異常系] - 両方を読み取れない場合に、標準出力へ何も出力しないこと。
    EXPECT_EQ(1, rc_config); // [確認_異常系] - 設定ファイルを読み取れない場合に、終了コードが 1 であること。

    // [確認_異常系] - 診断が、設定ファイルの名前の 1 行だけであること。
    EXPECT_EQ(config_text + config_c + " (POTR_ERR_IO)\n", err_config);

    // [確認_異常系] - 標準出力に、トレース設定ファイルの誤りの行が残ること。
    EXPECT_NE(std::string::npos, out_config.find(": error: unknown-key: /1/unknown: "));

    // [確認_異常系] - トレース設定ファイルの有無を確かめられない場合に、終了コードが 1 であること。
    EXPECT_EQ(1, rc_access);

    // [確認_異常系] - 診断が、トレース設定ファイルの名前の 1 行だけであること。
    EXPECT_EQ(trace_text + trace_d + " (POTR_ERR_IO)\n", err_access);
    EXPECT_FALSE(trace_c.empty()); // [状態確認] - トレース設定ファイル c.trace.jsonc を作成できていること。
}

// 誤りの行を、誤りがあるファイルのパスで始め、サービスごとの行と要約の行は、設定ファイルのパスで始めることの確認
// potr-req: id=POTR-TRACE-FUNC-008; uuid=d1da053b-2a4c-48c2-bf9d-b3c915572467
TEST(porter_config_checkTest, startsIssueLinesWithFileContainingTheIssue)
{
    // Arrange
    TempDirGuard dir("file_path");
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    std::string out_values;
    std::string out_syntax;
    std::string err;
    const std::string service = "\"services\":{\"1\":{\"type\":\"unicast\",\"src_addr1\":\"127.0.0.1\","
                                "\"dst_addr1\":\"127.0.0.1\",\"dst_port\":5001}}";

    // [状態] - 設定ファイル a.jsonc の global に誤りを 1 件、トレース設定ファイル a.trace.jsonc のサービス 1 に誤りを 2 件書く。
    const std::string config_a = dir.writeFile("a.jsonc", "{\"global\":{\"window_size\":1}," + service + "}");
    const std::string trace_a = dir.writeFile("a.trace.jsonc", "{\"1\":{\"enabled\":\"yes\",\"output_dir\":5}}");

    // [状態] - 誤りのない設定ファイル b.jsonc と、2 行目に構文の誤りがあるトレース設定ファイル b.trace.jsonc を用意する。
    const std::string config_b = dir.writeFile("b.jsonc", "{" + service + "}");
    const std::string trace_b = dir.writeFile("b.trace.jsonc", "{\n  \"1\":{,}\n}\n");

    // Pre-Assert

    // Act
    int rc_values = run_cli({"porter-config-check", config_a}, &out_values, &err); // [手順] - a.jsonc を検査する。
    int rc_syntax = run_cli({"porter-config-check", config_b}, &out_syntax, &err); // [手順] - b.jsonc を検査する。

    // Assert
    const std::string shown_config_a = replace_backslashes(config_a);
    const std::string shown_trace_a = replace_backslashes(trace_a);
    EXPECT_EQ(2, rc_values); // [確認_異常系] - 値の誤りがある場合に、終了コードが 2 であること。

    // [確認_異常系] - 設定ファイルの誤りの行が、設定ファイルのパスで始まり、最初に出ること。
    EXPECT_EQ(0U, out_values.find(shown_config_a + ": error: range: /global/window_size: "));

    // [確認_異常系] - トレース設定ファイルの 1 件目の誤りの行が、トレース設定ファイルのパスで始まること。
    EXPECT_NE(std::string::npos, out_values.find("\n" + shown_trace_a + ": error: type: /1/enabled: "));

    // [確認_異常系] - トレース設定ファイルの 2 件目の誤りの行が、トレース設定ファイルのパスで始まること。
    EXPECT_NE(std::string::npos, out_values.find("\n" + shown_trace_a + ": error: type: /1/output_dir: "));

    // [確認_異常系] - サービスごとの行が、設定ファイルのパスで始まること。
    EXPECT_NE(std::string::npos, out_values.find("\n" + shown_config_a + ": service 1: 2 error(s)\n"));

    // [確認_異常系] - 要約の行が、設定ファイルのパスで始まること。
    EXPECT_NE(std::string::npos, out_values.find("\n" + shown_config_a + ": 3 error(s)\n"));
    EXPECT_EQ(2, rc_syntax); // [確認_異常系] - 構文の誤りがある場合に、終了コードが 2 であること。

    // [確認_異常系] - 構文の誤りの行が、トレース設定ファイルのパスと行番号 2 で始まり、最初に出ること。
    EXPECT_EQ(0U, out_syntax.find(replace_backslashes(trace_b) + ":2:"));
}

// 記録領域 OOM (誤り報告後の含む) と stdout fflush/ferror 失敗が終了コード 2 より優先して 1 を返すことの確認
TEST(porter_config_checkTest, prioritizesExecutionFailuresOverConfigErrorExitCode)
{
    // Arrange
    TempDirGuard dir("prio");
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    std::string out;
    std::string err;

    std::string bad_path =
        dir.writeFile("bad.jsonc", "{\"global\":{\"window_size\":1},\"services\":{\"1\":{\"type\":\"unicast\"}}}");

    // Pre-Assert
    // 1) stdout の fflush 失敗 -> 設定誤りがあっても 1 が優先 (stderr の fflush は通常許可)
    // [Pre-Assert確認_正常系] - fflush() が任意の回数呼び出されること。
    EXPECT_CALL(mock_stdio, fflush(_, _, _, _)).Times(AnyNumber());

    // [Pre-Assert確認_異常系] - stdout を指定して fflush() が 1 回呼び出されること。
    // [Pre-Assert手順] - fflush() から EOF を返す。
    EXPECT_CALL(mock_stdio, fflush(_, _, _, stdout)).WillOnce(Return(EOF));

    // Act
    int rc_flush = run_cli({"porter-config-check", bad_path}, &out, &err);

    // Assert
    EXPECT_EQ(1, rc_flush); // [確認_異常系] - fflush(stdout) 失敗で終了コード 1 が優先されること。

    // [確認_異常系] - "標準出力へ書き込めませんでした" を探した err.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, err.find("標準出力へ書き込めませんでした"));

    // Pre-Assert_2
    // 2) on_service 内のサービス記録配列確保 (16 件分。1 件は 32 バイト) を失敗させると
    // すでに標準出力へ出た global 誤りは残し、サービス行と要約を出さずに 1 を返す
    Mock::VerifyAndClearExpectations(&mock_stdio);

    // [Pre-Assert確認_正常系] - cplat_malloc() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_malloc(_)).Times(AnyNumber());

    // [Pre-Assert確認_異常系] - 16U * 32U を指定して cplat_malloc() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_malloc() から nullptr を返す。
    EXPECT_CALL(mock_cplat, cplat_malloc(16U * 32U)).WillOnce(Return(nullptr));

    // Act_2
    int rc_oom = run_cli({"porter-config-check", bad_path}, &out, &err);

    // Assert_2
    EXPECT_EQ(1, rc_oom); // [確認_異常系] - サービス配列確保失敗で終了コード 1 になること。

    // [確認_異常系] - ": error: range: /global/window_size: " を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(": error: range: /global/window_size: "));

    // [確認_異常系] - ": service " を探した out.find() の戻り値が std::string::npos であること。
    EXPECT_EQ(std::string::npos, out.find(": service "));

    // [確認_異常系] - ": 1 error(s)\n" を探した out.find() の戻り値が std::string::npos であること。
    EXPECT_EQ(std::string::npos, out.find(": 1 error(s)\n"));

    // [確認_異常系] - "POTR_ERR_OUT_OF_MEMORY" を探した err.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, err.find("POTR_ERR_OUT_OF_MEMORY"));
}

// 引数の解析の準備に失敗した場合に、診断を出して実行失敗の終了コード (1) を返すことの確認
TEST(porter_config_checkTest, returnsExecutionFailureWhenArgparserInitFails)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    std::string out;
    std::string err;

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_argparser_init() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_argparser_init() から CPLAT_ERR_OUT_OF_MEMORY を返す。
    EXPECT_CALL(mock_cplat, cplat_argparser_init(_, _, _)).WillOnce(Return(CPLAT_ERR_OUT_OF_MEMORY));

    // Act
    // [手順] - 引数の解析の準備が失敗する状態で porter-config-check を実行する。
    int rc = run_cli({"porter-config-check", "a.jsonc"}, &out, &err);

    // Assert
    EXPECT_EQ(1, rc); // [確認_異常系] - 終了コード 1 (実行失敗) を返すこと。

    // [確認_異常系] - 標準エラー出力に準備の失敗の診断が出ること。
    EXPECT_NE(std::string::npos, err.find("引数の解析の準備に失敗しました。"));
    EXPECT_TRUE(out.empty()); // [確認_異常系] - 標準出力に何も出さないこと。
}

// 上限を設定したサービスの行だけに、使われる速度と集中許容量を表示し、誤りがある場合は表示しないことの確認
// potr-req: id=POTR-CONFIG-FUNC-012; uuid=376296ba-35d3-4490-b63f-5b43c564ef49
TEST(porter_config_checkTest, showsEffectiveSendRateOfEachService)
{
    // Arrange
    TempDirGuard dir("send_rate");
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_stdio> mock_stdio;
    std::string out;
    std::string err;
    const std::string common = "\"dst_port\":5001,\"src_addr1\":\"127.0.0.1\",\"dst_addr1\":\"127.0.0.1\"";

    // [状態] - global に上限を書き、上限を使う、外す、適用しない種別、集中許容量が小さすぎる、の 4 件のサービスを用意する。
    const std::string path = dir.writeFile(
        "rate.jsonc", "{\"global\":{\"send_rate_limit\":100000000,\"send_burst_size\":250000},\"services\":{"
                      "\"1001\":{\"type\":\"unicast\"," +
                          common +
                          "},"
                          "\"1002\":{\"type\":\"unicast\",\"send_rate_limit\":-1," +
                          common +
                          "},"
                          "\"1003\":{\"type\":\"unicast_raw\"," +
                          common +
                          "},"
                          "\"1004\":{\"type\":\"tcp\",\"send_burst_size\":1471," +
                          common + "}}}");
    const std::string prefix = replace_backslashes(path);

    // Pre-Assert

    // Act
    const int actual_ret = run_cli({"porter-config-check", path}, &out, &err); // [手順] - 用意した設定を検証する。

    // Assert
    EXPECT_EQ(2, actual_ret); // [確認_異常系] - 1004 の誤りにより、終了コードが 2 であること。

    // [確認_異常系] - 1004 の誤りの行を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(prefix + ": error: constraint: /services/1004/send_burst_size: "));

    // [確認_正常系] - 上限を使うサービスの行を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos,
              out.find(prefix + ": service 1001: OK (send_rate_limit=100000000, send_burst_size=250000)\n"));

    // [確認_正常系] - 上限を外したサービスの行を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(prefix + ": service 1002: OK\n"));

    // [確認_正常系] - 適用しない種別のサービスの行を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(prefix + ": service 1003: OK\n"));

    // [確認_異常系] - 誤りのあるサービスの行を探した out.find() の戻り値が std::string::npos 以外であること。
    EXPECT_NE(std::string::npos, out.find(prefix + ": service 1004: 1 error(s)\n"));
}
