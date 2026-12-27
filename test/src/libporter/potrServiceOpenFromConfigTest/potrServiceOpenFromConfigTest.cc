/**
 *******************************************************************************
 *  @file           potrServiceOpenFromConfigTest.cc
 *  @brief          サービス設定から開く場合の、通信記録の専用ファイルのパスの導出の単体テストです。
 *******************************************************************************
 */

#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>

#include <cplat/crt/path.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter.h>
#include <porter_test_helper.h>

#include <cstring>
#include <string>
#include <vector>

using namespace testing;

namespace
{
const int64_t kServiceId = 1031;

class PotrServiceOpenFromConfigTest : public Test
{
  protected:
    void SetUp() override
    {
        // 実在するサービス設定を一時ファイルに書き、どのパスの読み込みもそのファイルへ向ける。
        builder.addUnicastService(kServiceId, 5001);
        real_config_path = builder.build();
        ASSERT_FALSE(real_config_path.empty());

        ON_CALL(mock_cplat, cplat_file_open(_, _, _, _))
            .WillByDefault(
                [this](cplat_file *file, const char *path, int flags, cplat_error *detail_out) -> int
                {
                    opened_paths.push_back(path);
                    return delegate_real_cplat_file_open(file, real_config_path.c_str(), flags, detail_out);
                });
        ON_CALL(mock_porter, api_service_open_validated(_, _, _, _, _, _, _, _, _, _, _))
            .WillByDefault(
                [this](const potr_global_config *, const potr_service_def *service, potr_role, uint32_t,
                       const char *const *, size_t, const potr_block_entry *, size_t, potr_recv_fn, potr_context **,
                       const char *trace_config_path)
                {
                    open_calls++;
                    opened_service_id = service->service_id;
                    has_trace_path = (trace_config_path != nullptr) ? 1 : 0;
                    trace_path = (has_trace_path != 0) ? trace_config_path : "";
                    return open_result;
                });
        ON_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
            .WillByDefault(
                [this](cplat_tracer *, cplat_trace_level level, const cplat_utc_time *, const char *format) -> int
                {
                    if (level == CPLAT_TRACE_LEVEL_WARNING && format != nullptr &&
                        std::strstr(format, "is too long, packet trace is not used") != nullptr)
                    {
                        too_long_warnings++;
                    }

                    return CPLAT_OK;
                });
    }

    int open(const std::string &config_path)
    {
        return potr_service_open_from_config(config_path.c_str(), kServiceId, POTR_ROLE_SENDER, 0U, nullptr, 0U,
                                             nullptr, 0U, nullptr, &handle);
    }

    /* 終端を含めない長さが len で、末尾が suffix のパスを作る。 */
    static std::string path_of_length(size_t len, const std::string &suffix)
    {
        return std::string(len - suffix.size(), 'a') + suffix;
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    PorterConfigBuilder builder;
    std::string real_config_path;
    std::vector<std::string> opened_paths;
    potr_context *handle = nullptr;
    std::string trace_path;
    int64_t opened_service_id = 0;
    int64_t open_calls = 0;
    int64_t too_long_warnings = 0;
    int open_result = POTR_OK;
    int has_trace_path = 0;
};

// サービス設定のファイル名の末尾の .json または .jsonc を、大文字と小文字を区別せずに .trace.jsonc へ置き換えた、
// 同じディレクトリのパスを、サービスを開く処理へ渡すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-001; uuid=563a3dad-2b38-4acf-923a-4b2dabb19a33
TEST_F(PotrServiceOpenFromConfigTest, DerivesTraceConfigPathFromConfigPath)
{
    // Arrange
    struct
    {
        const char *config_path;
        const char *expected;
    } cases[] = {
        {"conf/porter-services.json", "conf/porter-services.trace.jsonc"},
        {"conf/porter-services.jsonc", "conf/porter-services.trace.jsonc"},
        {"conf/PORTER.JSON", "conf/PORTER.trace.jsonc"},
        {"conf/Porter.JsonC", "conf/Porter.trace.jsonc"},
        {"conf/porter-services", "conf/porter-services.trace.jsonc"},
    };

    // Pre-Assert

    for (const auto &c : cases)
    {
        SCOPED_TRACE(c.config_path);

        // Act
        int actual_ret =
            open(c.config_path); // [手順] - サービス設定のパスを指定して potr_service_open_from_config() を呼び出す。

        // Assert
        EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 戻り値が POTR_OK であること。
        EXPECT_EQ(kServiceId,
                  opened_service_id);      // [確認_正常系] - サービスを開く処理へ、指定したサービスの定義が渡ること。
        EXPECT_EQ(1, has_trace_path);      // [確認_正常系] - サービスを開く処理へ、専用ファイルのパスが渡ること。
        EXPECT_EQ(c.expected, trace_path); // [確認_正常系] - 専用ファイルのパスが、規則どおりに導いたパスであること。
        EXPECT_EQ(c.config_path,
                  opened_paths.back()); // [確認_正常系] - 読み込むサービス設定が、指定したパスであること。
    }

    EXPECT_EQ(5, open_calls);        // [確認_正常系] - サービスを開く処理が、呼び出しごとに 1 回呼ばれること。
    EXPECT_EQ(0, too_long_warnings); // [確認_正常系] - パスが長すぎる旨の診断出力がないこと。
}

// 導いた専用ファイルのパスが OS の扱える長さを超える場合に、通信記録を利用せずにサービスを開き、
// 理由を診断出力に 1 回残すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-004; uuid=90169d07-f092-4d40-b329-72e44e301c50
TEST_F(PotrServiceOpenFromConfigTest, TooLongDerivedPath_OpensWithoutTrace)
{
    // Arrange
    // [状態] - 導いたパスの長さが、終端を含めて PLATFORM_LONG_PATH_UTF8_SIZE を 1 文字超えるサービス設定のパスを用意する
    //          (.json の 5 文字が .trace.jsonc の 12 文字に置き換わり、7 文字伸びる)。
    std::string config_path = path_of_length(static_cast<size_t>(PLATFORM_LONG_PATH_UTF8_SIZE) - 7U, ".json");

    // Pre-Assert
    // [Pre-Assert確認_正常系] - サービス設定のパス自体は、終端を含めて PLATFORM_LONG_PATH_UTF8_SIZE に収まること。
    ASSERT_LT(config_path.size(), static_cast<size_t>(PLATFORM_LONG_PATH_UTF8_SIZE));

    // Act
    int actual_ret =
        open(config_path); // [手順] - サービス設定のパスを指定して potr_service_open_from_config() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);  // [確認_正常系] - 戻り値が POTR_OK であること (サービスを開くことは成功する)。
    EXPECT_EQ(1, open_calls);        // [確認_正常系] - サービスを開く処理が 1 回呼ばれること。
    EXPECT_EQ(0, has_trace_path);    // [確認_正常系] - 専用ファイルのパスに NULL が渡ること (通信記録を利用しない)。
    EXPECT_EQ(1, too_long_warnings); // [確認_正常系] - パスが長すぎる旨の診断出力が、WARNING で 1 回であること。
}

// 導いた専用ファイルのパスの終端を含めた長さが、OS が扱える上限の 1 文字手前と、上限ちょうどの場合は、そのパスを使うことを確認する。
// potr-req: id=POTR-TRACE-FUNC-004; uuid=90169d07-f092-4d40-b329-72e44e301c50
TEST_F(PotrServiceOpenFromConfigTest, LongestDerivedPath_IsUsed)
{
    // Arrange
    // [状態] - 導いたパスの、終端を含めない長さの期待値を 2 通り用意する。
    const size_t expected_sizes[] = {static_cast<size_t>(PLATFORM_LONG_PATH_UTF8_SIZE) - 2U,
                                     static_cast<size_t>(PLATFORM_LONG_PATH_UTF8_SIZE) - 1U};

    // Pre-Assert

    for (size_t expected_size : expected_sizes)
    {
        SCOPED_TRACE(expected_size);

        // Act
        // [手順] - 導くと 7 文字伸びるサービス設定のパスを指定して potr_service_open_from_config() を呼び出す。(ループ 2 回)
        int actual_ret = open(path_of_length(expected_size - 7U, ".json"));

        // Assert
        EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 戻り値が POTR_OK であること。(確認 2 回)
        EXPECT_EQ(1, has_trace_path); // [確認_正常系] - サービスを開く処理へ、専用ファイルのパスが渡ること。(確認 2 回)
        EXPECT_EQ(expected_size,
                  trace_path.size()); // [確認_正常系] - 専用ファイルのパスの長さが期待値であること。(確認 2 回)
    }

    EXPECT_EQ(0, too_long_warnings); // [確認_正常系] - パスが長すぎる旨の診断出力がないこと。
}

// サービスを開く処理の失敗を、そのまま返すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-001; uuid=563a3dad-2b38-4acf-923a-4b2dabb19a33
TEST_F(PotrServiceOpenFromConfigTest, OpenFailure_IsReturned)
{
    // Arrange
    open_result = POTR_ERR_IO; // [状態] - サービスを開く処理が POTR_ERR_IO で失敗する状態にする。

    // Pre-Assert

    // Act
    int actual_ret = open("conf/porter-services.json"); // [手順] - potr_service_open_from_config() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_ERR_IO, actual_ret); // [確認_異常系] - 戻り値が POTR_ERR_IO であること。
    // [確認_異常系] - 失敗した場合も、専用ファイルのパスを導いて渡していること。
    EXPECT_EQ("conf/porter-services.trace.jsonc", trace_path);
}
} // namespace
