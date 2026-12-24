/**
 *******************************************************************************
 *  @file           potrTraceConfigApiTest.cc
 *  @brief          トレース専用ファイルのパスの導出と検査の公開 API の単体テストです。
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

#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <porter/porter_spec.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using namespace testing;

namespace
{
struct recorded_issue
{
    int64_t service_id;
    std::string key_path;
    int has_service_id;
    int reserved;
};

struct recorder
{
    std::vector<recorded_issue> issues;
    int service_calls;
    int auth_calls;
};

void on_issue_rec(const potr_config_issue *issue, void *user_data)
{
    auto *rec = static_cast<recorder *>(user_data);
    rec->issues.push_back({issue->service_id, issue->key_path, issue->has_service_id, 0});
}

void on_service_rec(const potr_config_service_info *, void *user_data)
{
    static_cast<recorder *>(user_data)->service_calls++;
}

void on_auth_rec(const potr_config_file_ref *, void *user_data)
{
    static_cast<recorder *>(user_data)->auth_calls++;
}

class TempTraceFile
{
  public:
    TempTraceFile(const std::string &tag, const std::string &content)
    {
        path_ = "tmp_tca_" + tag + ".trace.jsonc";
        FILE *fp = delegate_real_cplat_fopen(path_.c_str(), "wb", nullptr);
        if (fp != nullptr)
        {
            std::fwrite(content.data(), 1U, content.size(), fp);
            std::fclose(fp);
        }
    }
    ~TempTraceFile()
    {
        std::remove(path_.c_str());
    }
    const char *path() const
    {
        return path_.c_str();
    }

  private:
    std::string path_;
};

#if defined(PLATFORM_WINDOWS)
    #define ABS_DIR "C:/porter/trace"
#else /* !PLATFORM_WINDOWS */
    #define ABS_DIR "/var/log/porter/trace"
#endif /* PLATFORM_WINDOWS */
} // namespace

// サービス設定のパスから専用ファイルのパスを導き、解放できることと、引数の誤りの確認
// potr-req: id=POTR-TRACE-FUNC-080; uuid=2c7a4068-7e8c-430b-abb5-08ce4d1456a5
TEST(potrTraceConfigApiTest, derivesPathAndRejectsInvalidArguments)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    char *path_jsonc = nullptr;
    char *path_json = nullptr;
    char *path_plain = nullptr;
    char *path_null = reinterpret_cast<char *>(1);

    // Act
    int rc_jsonc = potr_trace_config_path_derive("conf/east.JSONC", &path_jsonc);
    int rc_json = potr_trace_config_path_derive("east.json", &path_json);
    int rc_plain = potr_trace_config_path_derive("east", &path_plain);
    int rc_null_in = potr_trace_config_path_derive(nullptr, &path_null);
    int rc_null_out = potr_trace_config_path_derive("east.jsonc", nullptr);

    // Assert
    EXPECT_EQ(POTR_OK, rc_jsonc);                     // [確認_正常系] - .jsonc (大文字) で POTR_OK を返すこと。
    EXPECT_STREQ("conf/east.trace.jsonc", path_jsonc); // [確認_正常系] - 拡張子を .trace.jsonc に置き換えること。
    EXPECT_EQ(POTR_OK, rc_json);                      // [確認_正常系] - .json で POTR_OK を返すこと。
    EXPECT_STREQ("east.trace.jsonc", path_json);      // [確認_正常系] - .json を .trace.jsonc に置き換えること。
    EXPECT_EQ(POTR_OK, rc_plain);                     // [確認_正常系] - 拡張子なしで POTR_OK を返すこと。
    EXPECT_STREQ("east.trace.jsonc", path_plain);     // [確認_正常系] - 拡張子なしでは .trace.jsonc を付けること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, rc_null_in); // [確認_異常系] - config_path が NULL で失敗すること。
    EXPECT_EQ(nullptr, path_null);                    // [確認_異常系] - 失敗時に出力を NULL にすること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, rc_null_out); // [確認_異常系] - 出力先が NULL で失敗すること。

    potr_trace_config_path_free(path_jsonc);
    potr_trace_config_path_free(path_json);
    potr_trace_config_path_free(path_plain);
    potr_trace_config_path_free(nullptr); // [確認_正常系] - NULL を渡しても安全であること (異常終了しないこと)。
}

// 専用ファイルだけを検査し、誤りにサービス ID を付けて通知することの確認
// potr-req: id=POTR-TRACE-FUNC-081; uuid=a4687b0c-8709-4bb5-a23e-e66086101e9d
TEST(potrTraceConfigApiTest, validatesTraceFileWithServiceIds)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    TempTraceFile ok("ok", "{\n  // コメント\n  \"1001\": {\"output_dir\": \"" ABS_DIR "\"},\n}\n");
    TempTraceFile bad("bad", "{\"1001\": {\"output_dir\": \"" ABS_DIR "\"}, \"2002\": {\"generations\": 1, \"output_dir\": \"" ABS_DIR "\"}, "
                             "\"x\": {}}\n");
    TempTraceFile syntax("syntax", "{\"1001\": \n");
    recorder rec_ok{};
    recorder rec_bad{};
    recorder rec_syntax{};
    potr_config_validate_options opts{};
    size_t count_ok = 99U;
    size_t count_bad = 0U;
    size_t count_syntax = 0U;
    opts.roles = POTR_CONFIG_ROLE_ALL;
    opts.on_issue = on_issue_rec;
    opts.on_service = on_service_rec;
    opts.on_auth_file = on_auth_rec;

    // Act
    opts.user_data = &rec_ok;
    int rc_ok = potr_trace_config_validate_file(ok.path(), &opts, &count_ok);
    opts.user_data = &rec_bad;
    int rc_bad = potr_trace_config_validate_file(bad.path(), &opts, &count_bad);
    opts.user_data = &rec_syntax;
    int rc_syntax = potr_trace_config_validate_file(syntax.path(), &opts, &count_syntax);
    int rc_missing = potr_trace_config_validate_file("tmp_tca_missing.trace.jsonc", nullptr, nullptr);
    int rc_null_options = potr_trace_config_validate_file(ok.path(), nullptr, nullptr);

    // Assert
    EXPECT_EQ(POTR_OK, rc_ok); // [確認_正常系] - 誤りのない専用ファイル (コメントと末尾のコンマを含む) で POTR_OK を返すこと。
    EXPECT_EQ(0U, count_ok);   // [確認_正常系] - 誤りの件数が 0 であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, rc_bad); // [確認_異常系] - 誤りのある専用ファイルで POTR_ERR_INVALID_CONFIG を返すこと。
    ASSERT_EQ(2U, count_bad);           // [状態確認] - 誤りの件数が 2 であること。
    ASSERT_EQ(2U, rec_bad.issues.size()); // [状態確認] - 誤りが 2 件通知されること。
    EXPECT_EQ(1, rec_bad.issues[0].has_service_id);   // [確認_異常系] - サービスの誤りにサービス ID が付くこと。
    EXPECT_EQ(2002, rec_bad.issues[0].service_id);    // [確認_異常系] - サービス ID が 2002 であること。
    EXPECT_EQ("/2002/generations", rec_bad.issues[0].key_path); // [確認_異常系] - 誤りの項目のパスであること。
    EXPECT_EQ(0, rec_bad.issues[1].has_service_id);   // [確認_異常系] - サービス ID の誤りにはサービス ID が付かないこと。
    EXPECT_EQ("/x", rec_bad.issues[1].key_path);      // [確認_異常系] - 誤ったキーのパスであること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, rc_syntax);    // [確認_異常系] - 構文の誤りで POTR_ERR_INVALID_CONFIG を返すこと。
    EXPECT_EQ(1U, count_syntax);                      // [確認_異常系] - 構文の誤りは 1 件だけ報告すること。
    EXPECT_EQ(POTR_ERR_IO, rc_missing);               // [確認_異常系] - ファイルがない場合に POTR_ERR_IO を返すこと。
    EXPECT_EQ(POTR_OK, rc_null_options);              // [確認_正常系] - options が NULL でも検査できること。
    // [確認_正常系] - on_service と on_auth_file を呼ばないこと (3 回の検査の合計)。
    EXPECT_EQ(0, rec_ok.service_calls + rec_bad.service_calls + rec_syntax.service_calls +
                     rec_ok.auth_calls + rec_bad.auth_calls + rec_syntax.auth_calls);
}

// 引数の誤り (NULL パス、予約値、未定義の役割のビット) で POTR_ERR_INVALID_ARGUMENT と件数 0 を返すことの確認
TEST(potrTraceConfigApiTest, rejectsInvalidValidateArguments)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    TempTraceFile ok("args", "{}\n");
    potr_config_validate_options reserved_opts{};
    potr_config_validate_options roles_opts{};
    size_t count_null = 99U;
    size_t count_reserved = 99U;
    size_t count_roles = 99U;
    reserved_opts.reserved = 1U;
    roles_opts.roles = 0x80000000U;

    // Act
    int rc_null = potr_trace_config_validate_file(nullptr, nullptr, &count_null);
    int rc_reserved = potr_trace_config_validate_file(ok.path(), &reserved_opts, &count_reserved);
    int rc_roles = potr_trace_config_validate_file(ok.path(), &roles_opts, &count_roles);

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, rc_null);     // [確認_異常系] - trace_path が NULL で失敗すること。
    EXPECT_EQ(0U, count_null);                         // [確認_異常系] - 件数が 0 であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, rc_reserved); // [確認_異常系] - reserved が 0 でない場合に失敗すること。
    EXPECT_EQ(0U, count_reserved);                     // [確認_異常系] - 件数が 0 であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, rc_roles);    // [確認_異常系] - 未定義の役割のビットで失敗すること。
    EXPECT_EQ(0U, count_roles);                        // [確認_異常系] - 件数が 0 であること。
}
