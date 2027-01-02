/**
 *******************************************************************************
 *  @file           configTraceTest.cc
 *  @brief          トレース設定ファイルのパス導出・検証の単体テストです。
 *******************************************************************************
 */

#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>

#include <cJSON_JSONC.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <porter/protocol/config_document.h>
#include <porter/protocol/config_trace.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace testing;

namespace
{
/* ビルドした OS で絶対パスとなる保存先と、他方の OS だけで絶対パスとなる保存先です。 */
#if defined(PLATFORM_WINDOWS)
const char *const kAbsoluteDir = "C:/porter/trace";
const char *const kForeignAbsoluteDir = "/var/log/porter/trace";
#else  /* !PLATFORM_WINDOWS */
const char *const kAbsoluteDir = "/var/log/porter/trace";
const char *const kForeignAbsoluteDir = "C:/porter/trace";
#endif /* PLATFORM_WINDOWS */

struct recorded_issue
{
    potr_config_issue_kind kind;
    int has_service_id;
    int64_t service_id;
    std::string key_path;
    std::string message;
    std::string expected;
};

void on_issue_rec(const potr_config_issue *issue, void *user_data)
{
    auto *vec = static_cast<std::vector<recorded_issue> *>(user_data);
    recorded_issue it = {};
    it.kind = issue->kind;
    it.has_service_id = issue->has_service_id;
    it.service_id = issue->service_id;
    it.key_path = issue->key_path != nullptr ? issue->key_path : "";
    it.message = issue->message != nullptr ? issue->message : "";
    it.expected = issue->expected != nullptr ? issue->expected : "";
    vec->push_back(it);
}

class TempJsoncFile
{
  public:
    TempJsoncFile(const std::string &tag, const std::string &content)
    {
        static int seq = 0;
        ++seq;
        path_ = "tmp_ct_" + tag + "_" + std::to_string(seq) + ".jsonc";
        FILE *fp = delegate_real_cplat_fopen(path_.c_str(), "wb", nullptr);
        if (fp != nullptr)
        {
            if (!content.empty())
            {
                std::fwrite(content.data(), 1U, content.size(), fp);
            }
            std::fclose(fp);
        }
    }
    ~TempJsoncFile()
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

/* 専用ファイルを一時ファイルに書き出して検証し、報告された誤りを issues へ追加します。 */
int validate_text(const std::string &tag, const std::string &content, std::vector<recorded_issue> &issues)
{
    TempJsoncFile f(tag, content);
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, f.path(), on_issue_rec, &issues, 0);
    return potr_internal_trace_config_validate(f.path(), &reporter);
}

/* サービス 1001 の output_dir に dir を指定した専用ファイルの内容を返します。 */
std::string output_dir_text(const std::string &dir)
{
    return R"({ "1001": { "output_dir": ")" + dir + R"(" } })";
}
} // namespace

/* ========================================================================== */
/*  パス導出テスト                                                            */
/* ========================================================================== */

class ConfigTraceDerivePath : public Test
{
};

// 設定ファイルのパスに nullptr を指定すると、引数の誤りを返すことを確認する。
TEST_F(ConfigTraceDerivePath, NullConfigPath_ReturnsInvalidArgument)
{
    // Arrange
    char *trace_path = nullptr; // [状態] - 導出したパスの受け取り先を nullptr で用意する。

    // Pre-Assert

    // Act
    // [手順] - 設定ファイルのパスに nullptr を指定して potr_internal_trace_config_derive_path() を呼び出す。
    int ret = potr_internal_trace_config_derive_path(nullptr, &trace_path);

    // Assert
    // [確認_異常系] - potr_internal_trace_config_derive_path() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, ret);
    EXPECT_EQ(nullptr, trace_path); // [確認_異常系] - trace_path が nullptr であること。
}

// 導出したパスの受け取り先に nullptr を指定すると、引数の誤りを返すことを確認する。
TEST_F(ConfigTraceDerivePath, NullTracePathOut_ReturnsInvalidArgument)
{
    // Arrange

    // Pre-Assert

    // Act
    // [手順] - 受け取り先に nullptr を指定して potr_internal_trace_config_derive_path() を呼び出す。
    int ret = potr_internal_trace_config_derive_path("config.json", nullptr);

    // Assert
    // [確認_異常系] - potr_internal_trace_config_derive_path() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, ret);
}

// 拡張子 .json を .trace.jsonc に置き換えることを確認する。
TEST_F(ConfigTraceDerivePath, JsonExtension_ReplacedWithTraceJsonc)
{
    // Arrange
    char *trace_path = nullptr; // [状態] - 導出したパスの受け取り先を用意する。

    // Pre-Assert

    // Act
    // [手順] - "porter-services.json" を指定して potr_internal_trace_config_derive_path() を呼び出す。
    int ret = potr_internal_trace_config_derive_path("porter-services.json", &trace_path);

    // Assert
    EXPECT_EQ(POTR_OK, ret); // [確認_正常系] - potr_internal_trace_config_derive_path() の戻り値が POTR_OK であること。
    ASSERT_NE(nullptr, trace_path); // [確認_正常系] - trace_path が nullptr 以外であること。
    // [確認_正常系] - trace_path が "porter-services.trace.jsonc" であること。
    EXPECT_STREQ("porter-services.trace.jsonc", trace_path);

    // Cleanup
    delegate_real_cplat_free(trace_path);
}

// 拡張子 .jsonc を .trace.jsonc に置き換えることを確認する。
TEST_F(ConfigTraceDerivePath, JsoncExtension_ReplacedWithTraceJsonc)
{
    // Arrange
    char *trace_path = nullptr; // [状態] - 導出したパスの受け取り先を用意する。

    // Pre-Assert

    // Act
    // [手順] - "porter-services.jsonc" を指定して potr_internal_trace_config_derive_path() を呼び出す。
    int ret = potr_internal_trace_config_derive_path("porter-services.jsonc", &trace_path);

    // Assert
    EXPECT_EQ(POTR_OK, ret); // [確認_正常系] - potr_internal_trace_config_derive_path() の戻り値が POTR_OK であること。
    ASSERT_NE(nullptr, trace_path); // [確認_正常系] - trace_path が nullptr 以外であること。
    // [確認_正常系] - trace_path が "porter-services.trace.jsonc" であること。
    EXPECT_STREQ("porter-services.trace.jsonc", trace_path);

    // Cleanup
    delegate_real_cplat_free(trace_path);
}

// 大文字の拡張子 .JSON も大文字と小文字を区別せずに置き換えることを確認する。
TEST_F(ConfigTraceDerivePath, JsonExtensionUpperCase_ReplacedCaseInsensitive)
{
    // Arrange
    char *trace_path = nullptr; // [状態] - 導出したパスの受け取り先を用意する。

    // Pre-Assert

    // Act
    // [手順] - "porter-services.JSON" を指定して potr_internal_trace_config_derive_path() を呼び出す。
    int ret = potr_internal_trace_config_derive_path("porter-services.JSON", &trace_path);

    // Assert
    EXPECT_EQ(POTR_OK, ret); // [確認_正常系] - potr_internal_trace_config_derive_path() の戻り値が POTR_OK であること。
    ASSERT_NE(nullptr, trace_path); // [確認_正常系] - trace_path が nullptr 以外であること。
    // [確認_正常系] - trace_path が "porter-services.trace.jsonc" であること。
    EXPECT_STREQ("porter-services.trace.jsonc", trace_path);

    // Cleanup
    delegate_real_cplat_free(trace_path);
}

// 大文字と小文字が混在した拡張子 .JsOnC も置き換えることを確認する。
TEST_F(ConfigTraceDerivePath, JsoncExtensionMixedCase_ReplacedCaseInsensitive)
{
    // Arrange
    char *trace_path = nullptr; // [状態] - 導出したパスの受け取り先を用意する。

    // Pre-Assert

    // Act
    // [手順] - "config.JsOnC" を指定して potr_internal_trace_config_derive_path() を呼び出す。
    int ret = potr_internal_trace_config_derive_path("config.JsOnC", &trace_path);

    // Assert
    EXPECT_EQ(POTR_OK, ret); // [確認_正常系] - potr_internal_trace_config_derive_path() の戻り値が POTR_OK であること。
    ASSERT_NE(nullptr, trace_path);                 // [確認_正常系] - trace_path が nullptr 以外であること。
    EXPECT_STREQ("config.trace.jsonc", trace_path); // [確認_正常系] - trace_path が "config.trace.jsonc" であること。

    // Cleanup
    delegate_real_cplat_free(trace_path);
}

// 拡張子がない場合は .trace.jsonc を付け加えることを確認する。
TEST_F(ConfigTraceDerivePath, NoExtension_AppendsTraceJsonc)
{
    // Arrange
    char *trace_path = nullptr; // [状態] - 導出したパスの受け取り先を用意する。

    // Pre-Assert

    // Act
    // [手順] - "config" を指定して potr_internal_trace_config_derive_path() を呼び出す。
    int ret = potr_internal_trace_config_derive_path("config", &trace_path);

    // Assert
    EXPECT_EQ(POTR_OK, ret); // [確認_正常系] - potr_internal_trace_config_derive_path() の戻り値が POTR_OK であること。
    ASSERT_NE(nullptr, trace_path);                 // [確認_正常系] - trace_path が nullptr 以外であること。
    EXPECT_STREQ("config.trace.jsonc", trace_path); // [確認_正常系] - trace_path が "config.trace.jsonc" であること。

    // Cleanup
    delegate_real_cplat_free(trace_path);
}

// .json と .jsonc 以外の拡張子は残して .trace.jsonc を付け加えることを確認する。
TEST_F(ConfigTraceDerivePath, OtherExtension_AppendsTraceJsonc)
{
    // Arrange
    char *trace_path = nullptr; // [状態] - 導出したパスの受け取り先を用意する。

    // Pre-Assert

    // Act
    // [手順] - "config.txt" を指定して potr_internal_trace_config_derive_path() を呼び出す。
    int ret = potr_internal_trace_config_derive_path("config.txt", &trace_path);

    // Assert
    EXPECT_EQ(POTR_OK, ret); // [確認_正常系] - potr_internal_trace_config_derive_path() の戻り値が POTR_OK であること。
    ASSERT_NE(nullptr, trace_path); // [確認_正常系] - trace_path が nullptr 以外であること。
    // [確認_正常系] - trace_path が "config.txt.trace.jsonc" であること。
    EXPECT_STREQ("config.txt.trace.jsonc", trace_path);

    // Cleanup
    delegate_real_cplat_free(trace_path);
}

// ディレクトリを含むパスでは、ディレクトリを残して拡張子を置き換えることを確認する。
TEST_F(ConfigTraceDerivePath, WithDirectoryPath_PreservesDirectory)
{
    // Arrange
    char *trace_path = nullptr; // [状態] - 導出したパスの受け取り先を用意する。

    // Pre-Assert

    // Act
    // [手順] - "/etc/porter/services.jsonc" を指定して potr_internal_trace_config_derive_path() を呼び出す。
    int ret = potr_internal_trace_config_derive_path("/etc/porter/services.jsonc", &trace_path);

    // Assert
    EXPECT_EQ(POTR_OK, ret); // [確認_正常系] - potr_internal_trace_config_derive_path() の戻り値が POTR_OK であること。
    ASSERT_NE(nullptr, trace_path); // [確認_正常系] - trace_path が nullptr 以外であること。
    // [確認_正常系] - trace_path が "/etc/porter/services.trace.jsonc" であること。
    EXPECT_STREQ("/etc/porter/services.trace.jsonc", trace_path);

    // Cleanup
    delegate_real_cplat_free(trace_path);
}

/* ========================================================================== */
/*  トレース設定検証テスト                                                    */
/* ========================================================================== */

class ConfigTraceValidate : public Test
{
};

// 専用ファイルのパスに nullptr を指定すると、引数の誤りを返すことを確認する。
TEST_F(ConfigTraceValidate, NullPath_ReturnsInvalidArgument)
{
    // Arrange

    // Pre-Assert

    // Act
    // [手順] - パスと reporter に nullptr を指定して potr_internal_trace_config_validate() を呼び出す。
    int ret = potr_internal_trace_config_validate(nullptr, nullptr);

    // Assert
    // [確認_異常系] - potr_internal_trace_config_validate() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, ret);
}

// 空のオブジェクトは誤りなしとすることを確認する。
TEST_F(ConfigTraceValidate, EmptyObject_ReturnsOk)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    int ret = validate_text("empty", "{}", issues); // [手順] - "{}" を指定して validate_text() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, ret);     // [確認_正常系] - validate_text() の戻り値が POTR_OK であること。
    EXPECT_TRUE(issues.empty()); // [確認_正常系] - issues.empty() の戻り値が true であること。
}

// 有効なサービスの設定は誤りなしとすることを確認する。
TEST_F(ConfigTraceValidate, ValidServiceConfig_ReturnsOk)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。
    // [状態] - enabled を true、verbosity を "metadata"、output_dir を kAbsoluteDir とした内容を用意する。
    std::string text = R"({ "1001": { "enabled": true, "verbosity": "metadata", "output_dir": ")" +
                       std::string(kAbsoluteDir) + R"(" } })";

    // Pre-Assert

    // Act
    int ret = validate_text("valid", text, issues); // [手順] - 用意した内容を指定して validate_text() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, ret);     // [確認_正常系] - validate_text() の戻り値が POTR_OK であること。
    EXPECT_TRUE(issues.empty()); // [確認_正常系] - issues.empty() の戻り値が true であること。
}

// 数値でないサービス ID を誤りとすることを確認する。
TEST_F(ConfigTraceValidate, InvalidServiceId_ReportsError)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - サービス ID を "not_a_number" とした内容を指定して validate_text() を呼び出す。
    int ret = validate_text("invalid_id", R"({ "not_a_number": { "enabled": false } })", issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_INVALID_SERVICE_ID であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_SERVICE_ID, issues[0].kind);
}

// 先頭に 0 があるサービス ID を誤りとすることを確認する。
TEST_F(ConfigTraceValidate, LeadingZeroServiceId_ReportsError)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - サービス ID を "0123" とした内容を指定して validate_text() を呼び出す。
    int ret = validate_text("leading_zero", R"({ "0123": { "enabled": false } })", issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_INVALID_SERVICE_ID であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_SERVICE_ID, issues[0].kind);
}

// サービス ID の "-0" を誤りとすることを確認する。
TEST_F(ConfigTraceValidate, NegativeZeroServiceId_ReportsError)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - サービス ID を "-0" とした内容を指定して validate_text() を呼び出す。
    int ret = validate_text("neg_zero", R"({ "-0": { "enabled": false } })", issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_INVALID_SERVICE_ID であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_SERVICE_ID, issues[0].kind);
}

// 知らない詳細度を誤りとすることを確認する。
TEST_F(ConfigTraceValidate, InvalidVerbosity_ReportsError)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - verbosity を "unknown_level" とした内容を指定して validate_text() を呼び出す。
    int ret =
        validate_text("invalid_verbosity", R"({ "1001": { "enabled": false, "verbosity": "unknown_level" } })", issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_INVALID_VALUE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_VALUE, issues[0].kind);
}

// 詳細度の 3 つの値をすべて受け付けることを確認する。
TEST_F(ConfigTraceValidate, AllVerbosityValues_Valid)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - verbosity を "metadata"、"head_n"、"full" とした 3 サービスの内容を指定して validate_text() を呼び出す。
    int ret = validate_text("all_verbosity",
                            R"({ "2": { "enabled": false, "verbosity": "metadata" },
                                 "3": { "enabled": false, "verbosity": "head_n", "head_bytes": 64 },
                                 "4": { "enabled": false, "verbosity": "full" } })",
                            issues);

    // Assert
    EXPECT_EQ(POTR_OK, ret);     // [確認_正常系] - validate_text() の戻り値が POTR_OK であること。
    EXPECT_TRUE(issues.empty()); // [確認_正常系] - issues.empty() の戻り値が true であること。
}

// head_bytes の 0 を範囲外とすることを確認する。
TEST_F(ConfigTraceValidate, HeadBytesOutOfRange_ReportsError)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - head_bytes を 0 とした内容を指定して validate_text() を呼び出す。
    int ret = validate_text("head_bytes_zero", R"({ "1001": { "enabled": false, "head_bytes": 0 } })", issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_OUT_OF_RANGE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_OUT_OF_RANGE, issues[0].kind);
}

// 上限を超える head_bytes を範囲外とすることを確認する。
TEST_F(ConfigTraceValidate, HeadBytesTooLarge_ReportsError)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - head_bytes を 70000 とした内容を指定して validate_text() を呼び出す。
    int ret = validate_text("head_bytes_large", R"({ "1001": { "enabled": false, "head_bytes": 70000 } })", issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_OUT_OF_RANGE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_OUT_OF_RANGE, issues[0].kind);
}

// 本文の保存を許可できる 4 種別をすべて受け付けることを確認する。
TEST_F(ConfigTraceValidate, AllowBodyTypesValid_ReturnsOk)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - allow_body_types に 4 種別を並べた内容を指定して validate_text() を呼び出す。
    int ret = validate_text(
        "body_types_valid",
        R"({ "1001": { "enabled": false, "allow_body_types": ["PING", "REPORT", "FLOW_CONTROL", "HANDSHAKE"] } })",
        issues);

    // Assert
    EXPECT_EQ(POTR_OK, ret);     // [確認_正常系] - validate_text() の戻り値が POTR_OK であること。
    EXPECT_TRUE(issues.empty()); // [確認_正常系] - issues.empty() の戻り値が true であること。
}

// 知らない種別名を誤りとすることを確認する。
TEST_F(ConfigTraceValidate, AllowBodyTypesInvalid_ReportsError)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - allow_body_types に "UNKNOWN" を指定した内容を指定して validate_text() を呼び出す。
    int ret = validate_text("body_types_invalid",
                            R"({ "1001": { "enabled": false, "allow_body_types": ["UNKNOWN"] } })", issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_INVALID_VALUE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_VALUE, issues[0].kind);
}

// 空文字列の output_dir を誤りとすることを確認する。
TEST_F(ConfigTraceValidate, OutputDirEmpty_ReportsError)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - output_dir を "" とした内容を指定して validate_text() を呼び出す。
    int ret = validate_text("output_dir_empty", output_dir_text(""), issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_INVALID_VALUE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_VALUE, issues[0].kind);
    EXPECT_EQ("/1001/output_dir",
              issues[0].key_path); // [確認_異常系] - issues[0].key_path が "/1001/output_dir" であること。
}

// 相対パスの output_dir を誤りとすることを確認する。
TEST_F(ConfigTraceValidate, OutputDirRelative_ReportsInvalidValue)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - output_dir を "trace/out" とした内容を指定して validate_text() を呼び出す。
    int ret = validate_text("output_dir_relative", output_dir_text("trace/out"), issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_INVALID_VALUE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_VALUE, issues[0].kind);
    EXPECT_EQ("/1001/output_dir",
              issues[0].key_path); // [確認_異常系] - issues[0].key_path が "/1001/output_dir" であること。
    // [確認_異常系] - issues[0].expected が "absolute path" であること。
    EXPECT_EQ("absolute path", issues[0].expected);
}

// ビルドした OS の絶対パスの output_dir を受け付けることを確認する。
TEST_F(ConfigTraceValidate, OutputDirAbsolute_ReturnsOk)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - output_dir を kAbsoluteDir とした内容を指定して validate_text() を呼び出す。
    int ret = validate_text("output_dir_absolute", output_dir_text(kAbsoluteDir), issues);

    // Assert
    EXPECT_EQ(POTR_OK, ret);     // [確認_正常系] - validate_text() の戻り値が POTR_OK であること。
    EXPECT_TRUE(issues.empty()); // [確認_正常系] - issues.empty() の戻り値が true であること。
}

// 他方の OS だけで絶対パスとなる output_dir を誤りとすることを確認する。
TEST_F(ConfigTraceValidate, OutputDirForeignAbsolute_ReportsInvalidValue)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - output_dir を kForeignAbsoluteDir とした内容を指定して validate_text() を呼び出す。
    int ret = validate_text("output_dir_foreign", output_dir_text(kForeignAbsoluteDir), issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_INVALID_VALUE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_VALUE, issues[0].kind);
}

// 知らないキーを誤りとすることを確認する。
TEST_F(ConfigTraceValidate, UnknownKey_ReportsError)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - 知らないキー unknown_field を含む内容を指定して validate_text() を呼び出す。
    int ret = validate_text("unknown_key", R"({ "1001": { "enabled": false, "unknown_field": true } })", issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_UNKNOWN_KEY であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_UNKNOWN_KEY, issues[0].kind);
}

// ルートがオブジェクトでない場合に型の誤りを報告することを確認する。
TEST_F(ConfigTraceValidate, RootNotObject_ReportsError)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    int ret = validate_text("root_array", "[]", issues); // [手順] - "[]" を指定して validate_text() を呼び出す。

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_TYPE_MISMATCH であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_TYPE_MISMATCH, issues[0].kind);
}

// 同じサービス ID の重複を報告することを確認する。
TEST_F(ConfigTraceValidate, DuplicateKey_ReportsError)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - サービス ID "1001" を 2 回書いた内容を指定して validate_text() を呼び出す。
    int ret = validate_text("dup_key",
                            R"({ "1001": { "enabled": false },
                                 "1001": { "enabled": false } })",
                            issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    bool found_dup = false;
    for (const auto &iss : issues)
    {
        if (iss.kind == POTR_CONFIG_ISSUE_DUPLICATE_KEY)
        {
            found_dup = true;
            break;
        }
    }
    // [確認_異常系] - found_dup が true であること。(POTR_CONFIG_ISSUE_DUPLICATE_KEY の報告があることの確認)
    EXPECT_TRUE(found_dup);
}

// JSONC のコメントを受け付けることを確認する。
TEST_F(ConfigTraceValidate, CommentsAllowed_ReturnsOk)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - 行コメントとブロック コメントを含む内容を指定して validate_text() を呼び出す。
    int ret = validate_text("comments",
                            "// file comment\n{\n  /* block */\n  \"1001\": {\n"
                            "    \"enabled\": false // line comment\n  }\n}\n",
                            issues);

    // Assert
    EXPECT_EQ(POTR_OK, ret);     // [確認_正常系] - validate_text() の戻り値が POTR_OK であること。
    EXPECT_TRUE(issues.empty()); // [確認_正常系] - issues.empty() の戻り値が true であること。
}

// enabled を省略すると有効として扱い、output_dir の欠落を報告することを確認する。
TEST_F(ConfigTraceValidate, EnabledOmittedWithoutOutputDir_ReportsMissing)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - enabled と output_dir を省略した内容を指定して validate_text() を呼び出す。
    int ret = validate_text("enabled_omitted", R"({ "1001": { "verbosity": "metadata" } })", issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_MISSING であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_MISSING, issues[0].kind);
    EXPECT_EQ("/1001/output_dir",
              issues[0].key_path); // [確認_異常系] - issues[0].key_path が "/1001/output_dir" であること。
}

// enabled が false なら output_dir を省略できることを確認する。
TEST_F(ConfigTraceValidate, EnabledFalseWithoutOutputDir_ReturnsOk)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - enabled を false とし output_dir を省略した内容を指定して validate_text() を呼び出す。
    int ret = validate_text("enabled_false", R"({ "1001": { "enabled": false } })", issues);

    // Assert
    EXPECT_EQ(POTR_OK, ret);     // [確認_正常系] - validate_text() の戻り値が POTR_OK であること。
    EXPECT_TRUE(issues.empty()); // [確認_正常系] - issues.empty() の戻り値が true であること。
}

// verbosity が head_n で head_bytes がない場合に欠落を報告することを確認する。
TEST_F(ConfigTraceValidate, HeadNWithoutHeadBytes_ReportsMissing)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - verbosity を "head_n" とし head_bytes を省略した内容を指定して validate_text() を呼び出す。
    int ret = validate_text("head_n_missing", R"({ "1001": { "enabled": false, "verbosity": "head_n" } })", issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_MISSING であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_MISSING, issues[0].kind);
    EXPECT_EQ("/1001/head_bytes",
              issues[0].key_path); // [確認_異常系] - issues[0].key_path が "/1001/head_bytes" であること。
}

// 詳細度の "disabled" を誤りとすることを確認する。
TEST_F(ConfigTraceValidate, VerbosityDisabled_ReportsInvalidValue)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - verbosity を "disabled" とした内容を指定して validate_text() を呼び出す。
    int ret =
        validate_text("verbosity_disabled", R"({ "1001": { "enabled": false, "verbosity": "disabled" } })", issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(1U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 1 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_INVALID_VALUE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_VALUE, issues[0].kind);
}

// head_bytes の下限 1 と上限 65411 を受け付けることを確認する。
TEST_F(ConfigTraceValidate, HeadBytesBoundaries_Valid)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - head_bytes を 1 と 65411 とした 2 サービスの内容を指定して validate_text() を呼び出す。
    int ret = validate_text("head_bytes_bounds",
                            R"({ "1": { "enabled": false, "head_bytes": 1 },
                                 "2": { "enabled": false, "head_bytes": 65411 } })",
                            issues);

    // Assert
    EXPECT_EQ(POTR_OK, ret);     // [確認_正常系] - validate_text() の戻り値が POTR_OK であること。
    EXPECT_TRUE(issues.empty()); // [確認_正常系] - issues.empty() の戻り値が true であること。
}

// file_size_limit と buffer_limit の下限 1 MiB の境界を確認する。
TEST_F(ConfigTraceValidate, SizeLimitBoundaries_Checked)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - 下限ちょうどと下限より 1 小さい値の 3 サービスの内容を指定して validate_text() を呼び出す。
    int ret = validate_text("size_bounds",
                            R"({ "1": { "enabled": false, "file_size_limit": 1048576, "buffer_limit": 1048576 },
                                 "2": { "enabled": false, "file_size_limit": 1048575 },
                                 "3": { "enabled": false, "buffer_limit": 1048575 } })",
                            issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    // [確認_異常系] - issues.size() の戻り値が 2 であること。(下限ちょうどのサービス 1 を誤りとしないことの確認)
    ASSERT_EQ(2U, issues.size());
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_OUT_OF_RANGE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_OUT_OF_RANGE, issues[0].kind);
    // [確認_異常系] - issues[0].key_path が "/2/file_size_limit" であること。
    EXPECT_EQ("/2/file_size_limit", issues[0].key_path);
    // [確認_異常系] - issues[1].kind が POTR_CONFIG_ISSUE_OUT_OF_RANGE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_OUT_OF_RANGE, issues[1].kind);
    EXPECT_EQ("/3/buffer_limit",
              issues[1].key_path); // [確認_異常系] - issues[1].key_path が "/3/buffer_limit" であること。
}

// min_free_space が 0 から uint64 の最大値までを受け付け、範囲外の値と型の違いを誤りとすることを確認する。
// potr-req: id=POTR-TRACE-FUNC-084; uuid=0825f7c2-62a2-4a09-b6ab-fc284c73d59f
TEST_F(ConfigTraceValidate, MinFreeSpaceBoundaries_Checked)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - 0、最大値、負の値、最大値より 1 大きい値、小数、文字列の 6 サービスの内容を指定して validate_text() を呼び出す。
    int ret = validate_text("min_free_space",
                            R"({ "1": { "enabled": false, "min_free_space": 0 },
                                 "2": { "enabled": false, "min_free_space": 18446744073709551615 },
                                 "3": { "enabled": false, "min_free_space": -1 },
                                 "4": { "enabled": false, "min_free_space": 18446744073709551616 },
                                 "5": { "enabled": false, "min_free_space": 1.5 },
                                 "6": { "enabled": false, "min_free_space": "0" } })",
                            issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    // [確認_異常系] - issues.size() の戻り値が 4 であること。(0 と最大値を誤りとしないことの確認)
    ASSERT_EQ(4U, issues.size());
    for (size_t i = 0U; i < issues.size(); i++)
    {
        // [確認_異常系] - 誤りの種類が POTR_CONFIG_ISSUE_OUT_OF_RANGE であること。(確認 4 回)
        EXPECT_EQ(POTR_CONFIG_ISSUE_OUT_OF_RANGE, issues[i].kind);
        // [確認_異常系] - 誤りのパスが、サービス 3 から 6 の min_free_space であること。(確認 4 回)
        EXPECT_EQ("/" + std::to_string(i + 3U) + "/min_free_space", issues[i].key_path);
    }
}

// generations の範囲 2..1000 の境界を確認する。
TEST_F(ConfigTraceValidate, GenerationsBoundaries_Checked)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - generations を 2、1000、1、1001 とした 4 サービスの内容を指定して validate_text() を呼び出す。
    int ret = validate_text("generations_bounds",
                            R"({ "1": { "enabled": false, "generations": 2 },
                                 "2": { "enabled": false, "generations": 1000 },
                                 "3": { "enabled": false, "generations": 1 },
                                 "4": { "enabled": false, "generations": 1001 } })",
                            issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    // [確認_異常系] - issues.size() の戻り値が 2 であること。(範囲内の 2 と 1000 を誤りとしないことの確認)
    ASSERT_EQ(2U, issues.size());
    EXPECT_EQ("/3/generations",
              issues[0].key_path); // [確認_異常系] - issues[0].key_path が "/3/generations" であること。
    EXPECT_EQ("/4/generations",
              issues[1].key_path); // [確認_異常系] - issues[1].key_path が "/4/generations" であること。
}

// DATA、KEY、小文字の名前、重複を誤りとすることを確認する。
TEST_F(ConfigTraceValidate, AllowBodyTypesRejected_ReportsError)
{
    // Arrange
    std::vector<recorded_issue> issues; // [状態] - 報告された誤りの記録先を用意する。

    // Pre-Assert

    // Act
    // [手順] - "DATA"、"KEY"、"ping"、重複した "PING" の 4 サービスの内容を指定して validate_text() を呼び出す。
    int ret = validate_text("body_types_rejected",
                            R"({ "1": { "enabled": false, "allow_body_types": ["DATA"] },
                                 "2": { "enabled": false, "allow_body_types": ["KEY"] },
                                 "3": { "enabled": false, "allow_body_types": ["ping"] },
                                 "4": { "enabled": false, "allow_body_types": ["PING", "PING"] } })",
                            issues);

    // Assert
    // [確認_異常系] - validate_text() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);
    ASSERT_EQ(4U, issues.size()); // [確認_異常系] - issues.size() の戻り値が 4 であること。
    // [確認_異常系] - issues[0].kind が POTR_CONFIG_ISSUE_INVALID_VALUE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_VALUE, issues[0].kind);
    // [確認_異常系] - issues[1].kind が POTR_CONFIG_ISSUE_INVALID_VALUE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_VALUE, issues[1].kind);
    // [確認_異常系] - issues[2].kind が POTR_CONFIG_ISSUE_INVALID_VALUE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_VALUE, issues[2].kind);
    // [確認_異常系] - issues[3].kind が POTR_CONFIG_ISSUE_INVALID_VALUE であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_INVALID_VALUE, issues[3].kind);
}

/* ========================================================================== */
/*  既定値初期化テスト                                                        */
/* ========================================================================== */

class ConfigTraceInitDefaults : public Test
{
};

// nullptr を渡しても異常終了しないことを確認する。
TEST_F(ConfigTraceInitDefaults, NullConfig_DoesNotCrash)
{
    // Arrange

    // Pre-Assert

    // Act
    potr_internal_trace_config_init_defaults(
        nullptr); // [手順] - nullptr を指定して potr_internal_trace_config_init_defaults() を呼び出す。

    // Assert
    SUCCEED(); // [確認_異常系] - SUCCEED() に到達すること。(nullptr でも異常終了しないことの確認)
}

// 既定値を設定することを確認する。
TEST_F(ConfigTraceInitDefaults, SetsExpectedDefaults)
{
    // Arrange
    potr_trace_service_config cfg = {}; // [状態] - 設定の構造体を用意する。
    cfg.enabled = 999;                  // [状態] - enabled に既定値でない 999 を設定する。

    // Pre-Assert

    // Act
    potr_internal_trace_config_init_defaults(
        &cfg); // [手順] - cfg を指定して potr_internal_trace_config_init_defaults() を呼び出す。

    // Assert
    EXPECT_EQ(1, cfg.enabled); // [確認_正常系] - cfg.enabled が 1 であること。
    // [確認_正常系] - cfg.verbosity が POTR_TRACE_VERBOSITY_METADATA であること。
    EXPECT_EQ(POTR_TRACE_VERBOSITY_METADATA, cfg.verbosity);
    EXPECT_EQ(0U, cfg.head_size);        // [確認_正常系] - cfg.head_size が 0 であること。
    EXPECT_EQ(0U, cfg.allow_body_types); // [確認_正常系] - cfg.allow_body_types が 0 であること。
    EXPECT_EQ(0, cfg.plaintext);         // [確認_正常系] - cfg.plaintext が 0 であること。
    EXPECT_EQ(nullptr, cfg.output_dir);  // [確認_正常系] - cfg.output_dir が nullptr であること。
    // [確認_正常系] - cfg.file_size_limit が 67108864 であること。(既定の 64 MiB であることの確認)
    EXPECT_EQ(67108864U, cfg.file_size_limit);
    EXPECT_EQ(10U, cfg.generations); // [確認_正常系] - cfg.generations が 10 であること。
    // [確認_正常系] - cfg.buffer_limit が 16777216 であること。(既定の 16 MiB であることの確認)
    EXPECT_EQ(16777216U, cfg.buffer_limit);
    // [確認_正常系] - cfg.min_free_space が 1073741824 であること。(既定の 1 GiB であることの確認)
    EXPECT_EQ(1073741824U, cfg.min_free_space);
}

/* ========================================================================== */
/*  所有物解放テスト                                                          */
/* ========================================================================== */

class ConfigTraceOwnedDispose : public Test
{
};

// nullptr を渡しても異常終了しないことを確認する。
TEST_F(ConfigTraceOwnedDispose, NullOwned_DoesNotCrash)
{
    // Arrange

    // Pre-Assert

    // Act
    potr_internal_trace_config_owned_dispose(
        nullptr); // [手順] - nullptr を指定して potr_internal_trace_config_owned_dispose() を呼び出す。

    // Assert
    SUCCEED(); // [確認_異常系] - SUCCEED() に到達すること。(nullptr でも異常終了しないことの確認)
}

// ゼロで初期化した所有物を渡しても異常終了しないことを確認する。
TEST_F(ConfigTraceOwnedDispose, ZeroInitOwned_DoesNotCrash)
{
    // Arrange
    potr_internal_trace_config_owned owned = {}; // [状態] - ゼロで初期化した所有物を用意する。

    // Pre-Assert

    // Act
    potr_internal_trace_config_owned_dispose(
        &owned); // [手順] - owned を指定して potr_internal_trace_config_owned_dispose() を呼び出す。

    // Assert
    SUCCEED(); // [確認_正常系] - SUCCEED() に到達すること。(空の所有物を解放できることの確認)
}

/* ========================================================================== */
/*  指定したサービスの記録設定の取り出しテスト                                */
/* ========================================================================== */

class ConfigTraceDecodeService : public Test
{
  protected:
    void TearDown() override
    {
        if (root != nullptr)
        {
            cjson_app_cJSON_Delete(root);
        }
    }

    /* text を解析して root に保持し、サービス 1001 の記録設定を取り出す。 */
    int decode(const std::string &text, int64_t service_id = 1001)
    {
        potr_internal_config_reporter_init(&reporter, "decode.trace.jsonc", on_issue_rec, &issues, 0);
        if (potr_internal_config_document_parse(text.c_str(), text.size(), &reporter, &root) != POTR_OK)
        {
            return -9999;
        }
        return potr_internal_trace_config_decode_service(root, service_id, &reporter, &config, &found);
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    cJSON *root = nullptr;
    potr_internal_config_reporter reporter = {};
    std::vector<recorded_issue> issues;
    potr_trace_service_config config = {};
    int found = -1;
    int pad = 0; /* 明示的アラインメントです。 */
};

// 引数が nullptr の場合に、引数の誤りを返すことを確認する。
TEST_F(ConfigTraceDecodeService, NullArgument_ReturnsInvalidArgument)
{
    // Arrange
    // [状態] - 空のオブジェクトを解析した JSON ツリーを用意する。
    // [状態確認] - potr_internal_trace_config_decode_service() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, decode("{}"));

    // Pre-Assert

    // Act
    // [手順] - root に nullptr を指定して potr_internal_trace_config_decode_service() を呼び出す。
    int ret_root = potr_internal_trace_config_decode_service(nullptr, 1001, &reporter, &config, &found);
    // [手順] - config_out に nullptr を指定して potr_internal_trace_config_decode_service() を呼び出す。
    int ret_config = potr_internal_trace_config_decode_service(root, 1001, &reporter, nullptr, &found);
    // [手順] - found_out に nullptr を指定して potr_internal_trace_config_decode_service() を呼び出す。
    int ret_found = potr_internal_trace_config_decode_service(root, 1001, &reporter, &config, nullptr);

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT,
              ret_root); // [確認_異常系] - root が nullptr の場合に POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT,
              ret_config); // [確認_異常系] - config_out が nullptr の場合に POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT,
              ret_found); // [確認_異常系] - found_out が nullptr の場合に POTR_ERR_INVALID_ARGUMENT であること。
}

// 自分のサービスの項目を、全項目の値で取り出すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-007; uuid=f9171533-9635-4bc8-866e-08c864c71356
TEST_F(ConfigTraceDecodeService, OwnEntry_DecodesAllItems)
{
    // Arrange
    // [状態] - サービス 1001 の全項目を指定した内容を用意する。
    std::string text = R"({ "1001": { "enabled": true, "verbosity": "head_n", "head_bytes": 128,
                                      "allow_body_types": ["PING", "HANDSHAKE"], "plaintext": true, "output_dir": ")" +
                       std::string(kAbsoluteDir) +
                       R"(", "file_size_limit": 2097152, "generations": 5, "buffer_limit": 4194304,
                                      "min_free_space": 2147483648 } })";

    // Pre-Assert

    // Act
    int ret =
        decode(text); // [手順] - サービス 1001 を指定して potr_internal_trace_config_decode_service() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, ret);      // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_EQ(1, found);          // [確認_正常系] - found が 1 であること。
    EXPECT_EQ(1, config.enabled); // [確認_正常系] - enabled が 1 であること。
    EXPECT_EQ(POTR_TRACE_VERBOSITY_HEAD_N,
              config.verbosity);       // [確認_正常系] - verbosity が POTR_TRACE_VERBOSITY_HEAD_N であること。
    EXPECT_EQ(128U, config.head_size); // [確認_正常系] - head_size が 128 であること。
    // [確認_正常系] - allow_body_types が PING と HANDSHAKE の OR であること。
    EXPECT_EQ(static_cast<uint32_t>(POTR_TRACE_BODY_PING) | static_cast<uint32_t>(POTR_TRACE_BODY_HANDSHAKE),
              config.allow_body_types);
    EXPECT_EQ(1, config.plaintext);                // [確認_正常系] - plaintext が 1 であること。
    EXPECT_STREQ(kAbsoluteDir, config.output_dir); // [確認_正常系] - output_dir が指定した絶対パスであること。
    EXPECT_EQ(2097152U, config.file_size_limit);   // [確認_正常系] - file_size_limit が 2097152 であること。
    EXPECT_EQ(5U, config.generations);             // [確認_正常系] - generations が 5 であること。
    EXPECT_EQ(4194304U, config.buffer_limit);      // [確認_正常系] - buffer_limit が 4194304 であること。
    EXPECT_EQ(2147483648U, config.min_free_space); // [確認_正常系] - min_free_space が 2147483648 であること。
    EXPECT_EQ(0U, issues.size());                  // [確認_正常系] - 誤りの報告がないこと。
}

// 自分のサービスの項目がない場合に、成功として既定値を返すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-037; uuid=5cf65319-021d-4ddf-bb94-fc6214617ae7
TEST_F(ConfigTraceDecodeService, NoOwnEntry_ReturnsDefaultsAndNotFound)
{
    // Arrange
    // [状態] - サービス 2002 の項目だけがある内容を用意する。
    std::string text = R"({ "2002": { "enabled": true, "output_dir": ")" + std::string(kAbsoluteDir) + R"(" } })";

    // Pre-Assert

    // Act
    int ret =
        decode(text); // [手順] - サービス 1001 を指定して potr_internal_trace_config_decode_service() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, ret);                       // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_EQ(0, found);                           // [確認_正常系] - found が 0 であること。
    EXPECT_EQ(nullptr, config.output_dir);         // [確認_正常系] - output_dir が nullptr (既定値) であること。
    EXPECT_EQ(67108864U, config.file_size_limit);  // [確認_正常系] - file_size_limit が既定の 67108864 であること。
    EXPECT_EQ(10U, config.generations);            // [確認_正常系] - generations が既定の 10 であること。
    EXPECT_EQ(16777216U, config.buffer_limit);     // [確認_正常系] - buffer_limit が既定の 16777216 であること。
    EXPECT_EQ(1073741824U, config.min_free_space); // [確認_正常系] - min_free_space が既定の 1073741824 であること。
}

// min_free_space を省略した場合に既定値を、0 と uint64 の最大値を指定した場合にその値を取り出すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-084; uuid=0825f7c2-62a2-4a09-b6ab-fc284c73d59f
TEST_F(ConfigTraceDecodeService, MinFreeSpace_OmittedZeroAndMaximum)
{
    // Arrange
    // [状態] - 省略、0、最大値の 3 サービスの内容を用意する。
    const std::string dir = std::string("\"output_dir\": \"") + kAbsoluteDir + "\"";
    const std::string text = "{ \"1\": { " + dir + " }, \"2\": { " + dir + ", \"min_free_space\": 0 }, \"3\": { " +
                             dir + ", \"min_free_space\": 18446744073709551615 } }";

    // Pre-Assert

    // Act
    int ret_omitted = decode(text, 1); // [手順] - 省略したサービス 1 を取り出す。
    uint64_t omitted = config.min_free_space;
    // [手順] - 0 を指定したサービス 2 を取り出す。
    int ret_zero = potr_internal_trace_config_decode_service(root, 2, &reporter, &config, &found);
    uint64_t zero = config.min_free_space;
    // [手順] - 最大値を指定したサービス 3 を取り出す。
    int ret_maximum = potr_internal_trace_config_decode_service(root, 3, &reporter, &config, &found);
    uint64_t maximum = config.min_free_space;

    // Assert
    EXPECT_EQ(POTR_OK, ret_omitted); // [確認_正常系] - 省略した場合の戻り値が POTR_OK であること。
    EXPECT_EQ(1073741824U, omitted); // [確認_正常系] - 省略した場合の値が 1073741824 (1 GiB) であること。
    EXPECT_EQ(POTR_OK, ret_zero);    // [確認_正常系] - 0 の場合の戻り値が POTR_OK であること。
    EXPECT_EQ(0U, zero);             // [確認_正常系] - 0 の場合の値が 0 であること。
    EXPECT_EQ(POTR_OK, ret_maximum); // [確認_正常系] - 最大値の場合の戻り値が POTR_OK であること。
    EXPECT_EQ(UINT64_MAX, maximum);  // [確認_正常系] - 最大値の場合の値が UINT64_MAX であること。
    EXPECT_EQ(0U, issues.size());    // [確認_正常系] - 誤りの報告がないこと。
}

// ほかのサービスの項目と、サービス ID として解釈できないキーの誤りを検査しないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-007; uuid=f9171533-9635-4bc8-866e-08c864c71356
TEST_F(ConfigTraceDecodeService, OtherServiceErrors_AreIgnored)
{
    // Arrange
    // [状態] - サービス 2002 の head_bytes が範囲外、キー "abc" の値が数値で、サービス 1001 が正しい内容を用意する。
    std::string text = R"({ "2002": { "enabled": true, "head_bytes": 0 }, "abc": 1, "1001": { "enabled": false } })";

    // Pre-Assert

    // Act
    int ret =
        decode(text); // [手順] - サービス 1001 を指定して potr_internal_trace_config_decode_service() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, ret);      // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_EQ(1, found);          // [確認_正常系] - found が 1 であること。
    EXPECT_EQ(0, config.enabled); // [確認_正常系] - enabled が 0 であること。
    EXPECT_EQ(0U, issues.size()); // [確認_正常系] - 誤りの報告がないこと。
}

// 自分のサービスの項目に誤りがある場合に、構成の誤りを返して報告することを確認する。
TEST_F(ConfigTraceDecodeService, OwnEntryError_ReturnsInvalidConfig)
{
    // Arrange
    // [状態] - サービス 1001 の enabled が true で、output_dir がない内容を用意する。
    std::string text = R"({ "1001": { "enabled": true } })";

    // Pre-Assert

    // Act
    int ret =
        decode(text); // [手順] - サービス 1001 を指定して potr_internal_trace_config_decode_service() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret); // [確認_異常系] - 戻り値が POTR_ERR_INVALID_CONFIG であること。
    ASSERT_EQ(1U, issues.size());            // [確認_異常系] - 誤りの報告が 1 件であること。
    // [確認_異常系] - 報告した誤りが、サービス 1001 のものであること。
    EXPECT_EQ(1001, issues[0].service_id);
    EXPECT_EQ(nullptr, config.output_dir); // [確認_異常系] - 失敗時の output_dir が nullptr (既定値) であること。
}

// 自分のサービスの項目が重複する場合と、最上位がオブジェクトでない場合に、構成の誤りを返すことを確認する。
TEST_F(ConfigTraceDecodeService, DuplicateOwnEntryAndNonObjectRoot_ReturnInvalidConfig)
{
    // Arrange
    // [状態] - サービス 1001 の項目が 2 個ある内容を用意する。
    std::string text = R"({ "1001": { "enabled": false }, "1001": { "enabled": false } })";

    // Pre-Assert

    // Act
    int ret_duplicate =
        decode(text); // [手順] - サービス 1001 を指定して potr_internal_trace_config_decode_service() を呼び出す。
    size_t issues_duplicate = issues.size();
    potr_config_issue_kind kind_duplicate = issues.empty() ? POTR_CONFIG_ISSUE_SYNTAX : issues[0].kind;
    cjson_app_cJSON_Delete(root);
    root = nullptr;
    int ret_array = decode("[]"); // [手順] - 最上位が配列の内容で、同じ関数を呼び出す。

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG,
              ret_duplicate);        // [確認_異常系] - 重複の場合の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(1U, issues_duplicate); // [確認_異常系] - 重複の場合の誤りの報告が 1 件であること。
    // [確認_異常系] - 重複の場合の誤りの種類が POTR_CONFIG_ISSUE_DUPLICATE_KEY であること。
    EXPECT_EQ(POTR_CONFIG_ISSUE_DUPLICATE_KEY, kind_duplicate);
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG,
              ret_array); // [確認_異常系] - 最上位が配列の場合の戻り値が POTR_ERR_INVALID_CONFIG であること。
}

// サービス ID の正規の 10 進表記と一致するキーだけを、自分の項目として扱うことを確認する。
TEST_F(ConfigTraceDecodeService, NonCanonicalKey_IsNotOwnEntry)
{
    // Arrange
    // [状態] - キーが "01001" (先頭に 0 がある) の項目だけがある内容を用意する。
    std::string text = R"({ "01001": { "enabled": false } })";

    // Pre-Assert

    // Act
    int ret =
        decode(text); // [手順] - サービス 1001 を指定して potr_internal_trace_config_decode_service() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, ret); // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_EQ(0, found);     // [確認_正常系] - found が 0 であること。
}
