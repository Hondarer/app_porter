/**
 *******************************************************************************
 *  @file           traceMonitorTest.cc
 *  @brief          通信記録の専用ファイルの読み込みと監視の単体テストです。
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
#include <porter/trace/trace_monitor.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

using namespace testing;

namespace
{
cplat_monotonic_time at_ms(int64_t milliseconds)
{
    cplat_monotonic_time t;
    t.tv_sec = 100 + milliseconds / 1000;
    t.tv_nsec = (milliseconds % 1000) * 1000000;
    return t;
}

class TraceMonitorTest : public Test
{
  protected:
    void SetUp() override
    {
        const TestInfo *info = UnitTest::GetInstance()->current_test_info();
        path = std::string("tmp_tm_") + info->name() + ".trace.jsonc";
        std::filesystem::remove(path);
        output_dir = std::filesystem::absolute("tmp_tm_out").generic_string();
        ASSERT_EQ(POTR_OK, potr_internal_trace_monitor_init(&monitor, path.c_str(), 1031));
    }

    void TearDown() override
    {
        potr_internal_trace_monitor_dispose(&monitor);
        std::filesystem::remove(path);
    }

    void write_file(const std::string &content)
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << content;
    }

    /* サービス 1031 の記録を有効にする内容です。extra で長さを変え、同じ時刻の書き換えでもサイズが変わるようにします。 */
    std::string valid_text(const std::string &extra = "") const
    {
        return R"({ "1031": { "enabled": true, "output_dir": ")" + output_dir + R"(" } })" + extra;
    }

    void check(int64_t now_ms)
    {
        cplat_monotonic_time now = at_ms(now_ms);
        potr_internal_trace_monitor_check(&monitor, &now, nullptr, &result);
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_internal_trace_monitor monitor = {};
    potr_internal_trace_monitor_result result = {};
    std::string path;
    std::string output_dir;
};
} // namespace

// 引数が NULL の場合に、引数の誤りを返すことを確認する。
TEST_F(TraceMonitorTest, Init_InvalidArgument)
{
    // Arrange
    potr_internal_trace_monitor other = {};

    // Pre-Assert

    // Act
    // [手順] - monitor に nullptr を指定して potr_internal_trace_monitor_init() を呼び出す。
    int ret_null_monitor = potr_internal_trace_monitor_init(nullptr, "a.trace.jsonc", 1);
    // [手順] - trace_path に nullptr を指定して potr_internal_trace_monitor_init() を呼び出す。
    int ret_null_path = potr_internal_trace_monitor_init(&other, nullptr, 1);

    // Assert
    // [確認_異常系] - monitor が nullptr の場合に POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, ret_null_monitor);
    // [確認_異常系] - trace_path が nullptr の場合に POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, ret_null_path);
}

// 専用ファイルがない場合に、正常として扱い、何も伝えず、以後の作成を検出することを確認する。
// potr-req: id=POTR-TRACE-FUNC-009; uuid=ca651e9c-340d-429c-8431-37e691289ee0
TEST_F(TraceMonitorTest, AbsentAtOpen_IsSilentAndCreationIsDetected)
{
    // Arrange

    // Pre-Assert

    // Act
    check(0); // [手順] - 専用ファイルがない状態で potr_internal_trace_monitor_check() を呼び出す。
    int action_absent = result.action;
    std::string message_absent = result.message;
    check(10000); // [手順] - 10 秒後に、専用ファイルがないままもう一度呼び出す。
    int action_absent_later = result.action;
    std::string message_absent_later = result.message;
    write_file(valid_text()); // [手順] - 記録を有効にする専用ファイルを作成する。
    check(11000);             // [手順] - 11 秒後に potr_internal_trace_monitor_check() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE, action_absent); // [確認_正常系] - ない場合の動作が NONE であること。
    EXPECT_EQ("", message_absent);                            // [確認_正常系] - ない場合に文を残さないこと。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE, action_absent_later); // [確認_正常系] - 10 秒後も動作が NONE であること。
    EXPECT_EQ("", message_absent_later);                            // [確認_正常系] - 10 秒後も文を残さないこと。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_APPLY, result.action);      // [確認_正常系] - 作成後の動作が APPLY であること。
    EXPECT_EQ(1, result.recording);                                 // [確認_正常系] - 記録を有効にする結果であること。
    EXPECT_EQ(0, result.recovered);                                 // [確認_正常系] - 復旧として扱わないこと。
    EXPECT_STREQ("", result.message);                               // [確認_正常系] - 作成の検出で文を残さないこと。
    // [確認_正常系] - 保存先が、専用ファイルに書いたディレクトリであること。
    EXPECT_STREQ(output_dir.c_str(), result.config.output_dir);
}

// 更新時刻、サイズ、識別子の組が変わらない間は読み直さず、変わったときだけ読み直すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-005; uuid=e8a136e1-a492-45e7-b1fe-addfda7ee298
// potr-req: id=POTR-TRACE-FUNC-006; uuid=813361c6-30e0-42c4-a405-a23dc648ee39
TEST_F(TraceMonitorTest, Unchanged_IsNotReadAgain)
{
    // Arrange
    write_file(valid_text()); // [状態] - 記録を有効にする専用ファイルを作成する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_file_open() が、専用ファイルのパスと読み取りだけの指定で 3 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_file_open(_, StrEq(path.c_str()), CPLAT_FILE_OPEN_READ, _)).Times(3);
    // [Pre-Assert確認_正常系] - cplat_file_read() による読み込みが、内容を読む 2 回の確認の分だけであること (1 回の確認で 1 回)。
    EXPECT_CALL(mock_cplat, cplat_file_read(_, _, _, _, _)).Times(2);

    // Act
    check(0); // [手順] - potr_internal_trace_monitor_check() を呼び出す。
    int action_first = result.action;
    check(1000); // [手順] - 専用ファイルを変えずに、1 秒後にもう一度呼び出す。
    int action_unchanged = result.action;
    write_file(valid_text("\n// changed\n")); // [手順] - 専用ファイルを、長さの異なる内容に書き換える。
    check(2000);                              // [手順] - 2 秒後にもう一度呼び出す。

    // Assert
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_APPLY, action_first); // [確認_正常系] - 1 回目の動作が APPLY であること。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE,
              action_unchanged); // [確認_正常系] - 変わらない場合の動作が NONE であること。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_APPLY,
              result.action);       // [確認_正常系] - 書き換えた後の動作が APPLY であること。
    EXPECT_EQ(0, result.recovered); // [確認_正常系] - 正常な変更を復旧として扱わないこと。
}

// 専用ファイルを置き換えた場合に、識別子の変化から変更を検出することを確認する。
// potr-req: id=POTR-TRACE-FUNC-005; uuid=e8a136e1-a492-45e7-b1fe-addfda7ee298
TEST_F(TraceMonitorTest, Replaced_IsDetectedByFileId)
{
    // Arrange
    write_file(valid_text()); // [状態] - 記録を有効にする専用ファイルを作成する。
    check(0);                 // [状態] - potr_internal_trace_monitor_check() を 1 回呼び出しておく。
    // [状態] - 以後の cplat_file_id_equals() が、識別子が異なることを表す 0 を返すように設定する
    //          (同じ長さ、同じ更新時刻の別のファイルへの置き換えを表す)。
    ON_CALL(mock_cplat, cplat_file_id_equals(_, _)).WillByDefault(Return(0));

    // Pre-Assert

    // Act
    check(1000); // [手順] - 1 秒後に potr_internal_trace_monitor_check() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_APPLY, result.action); // [確認_正常系] - 動作が APPLY (読み直した) であること。
}

// 設定の各項目を読み取り、自分のサービスの項目がない場合と無効の場合は、記録しない結果にすることを確認する。
// potr-req: id=POTR-TRACE-FUNC-007; uuid=f9171533-9635-4bc8-866e-08c864c71356
// potr-req: id=POTR-TRACE-FUNC-015; uuid=ae6ffc51-7304-48a1-a8d3-a13f03a53bb6
// potr-req: id=POTR-TRACE-FUNC-037; uuid=5cf65319-021d-4ddf-bb94-fc6214617ae7
TEST_F(TraceMonitorTest, Valid_AppliesItemsAndExplicitDisable)
{
    // Arrange
    // [状態] - 全項目を指定した専用ファイルを作成する。
    write_file(
        R"({ "1031": { "enabled": true, "verbosity": "head_n", "head_bytes": 64, "allow_body_types": ["PING"],
                              "plaintext": true, "output_dir": ")" +
        output_dir +
        R"(", "file_size_limit": 2097152, "generations": 3, "buffer_limit": 4194304, "min_free_space": 4096 } })");

    // Pre-Assert

    // Act
    check(0); // [手順] - potr_internal_trace_monitor_check() を呼び出す。
    potr_trace_service_config config_full = result.config;
    int recording_full = result.recording;
    write_file(R"({ "1031": { "enabled": false, "output_dir": ")" + output_dir +
               R"(" } })"); // [手順] - enabled を false に書き換える。
    check(1000);            // [手順] - 1 秒後に呼び出す。
    int action_disabled = result.action;
    int recording_disabled = result.recording;
    std::string message_disabled = result.message;
    // [手順] - 自分の項目がない内容に書き換える (同じ時刻の書き換えでもサイズが変わるよう、直前の内容と長さを変える)。
    write_file(R"({ "2000": { "enabled": true, "output_dir": ")" + output_dir + R"(" } })");
    check(2000);             // [手順] - 2 秒後に呼び出す。

    // Assert
    EXPECT_EQ(1, recording_full); // [確認_正常系] - 全項目の内容で、記録を有効にする結果であること。
    EXPECT_EQ(POTR_TRACE_VERBOSITY_HEAD_N, config_full.verbosity); // [確認_正常系] - 詳細度が先頭 N バイトであること。
    EXPECT_EQ(64U, config_full.head_size); // [確認_正常系] - 先頭から保存するバイト数が 64 であること。
    EXPECT_EQ(static_cast<uint32_t>(POTR_TRACE_BODY_PING),
              config_full.allow_body_types); // [確認_正常系] - 本文の保存を許可する種別が PING だけであること。
    EXPECT_EQ(1, config_full.plaintext);     // [確認_正常系] - 平文で記録する指定であること。
    EXPECT_EQ(2097152U, config_full.file_size_limit); // [確認_正常系] - ファイル 1 個の容量が 2097152 であること。
    EXPECT_EQ(3U, config_full.generations);           // [確認_正常系] - 保存世代数が 3 であること。
    EXPECT_EQ(4194304U, config_full.buffer_limit);    // [確認_正常系] - メモリの上限が 4194304 であること。
    EXPECT_EQ(4096U, config_full.min_free_space);     // [確認_正常系] - 空き容量の下限が 4096 であること。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_APPLY,
              action_disabled);       // [確認_正常系] - 無効にした場合の動作が、猶予のない APPLY であること。
    EXPECT_EQ(0, recording_disabled); // [確認_正常系] - 無効にした場合に、記録しない結果であること。
    EXPECT_EQ("", message_disabled);  // [確認_正常系] - 無効にした場合に文を残さないこと。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_APPLY,
              result.action);       // [確認_正常系] - 自分の項目がない場合の動作が APPLY であること。
    EXPECT_EQ(0, result.recording); // [確認_正常系] - 自分の項目がない場合に、記録しない結果であること。
}

// ほかのサービスの記録設定に誤りがあっても、自分のサービスの設定を読み取ることを確認する。
// potr-req: id=POTR-TRACE-FUNC-007; uuid=f9171533-9635-4bc8-866e-08c864c71356
TEST_F(TraceMonitorTest, OtherServiceError_DoesNotStopOwnRecording)
{
    // Arrange
    // [状態] - サービス 2000 の head_bytes が範囲外で、サービス 1031 が正しい専用ファイルを作成する。
    write_file(R"({ "2000": { "enabled": true, "head_bytes": 0 }, "1031": { "enabled": true, "output_dir": ")" +
               output_dir + R"(" } })");

    // Pre-Assert

    // Act
    check(0); // [手順] - potr_internal_trace_monitor_check() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_APPLY, result.action); // [確認_正常系] - 動作が APPLY であること。
    EXPECT_EQ(1, result.recording);                            // [確認_正常系] - 記録を有効にする結果であること。
    EXPECT_STREQ("", result.message);                          // [確認_正常系] - 文を残さないこと。
}

// サービスを開く時点で解析できない場合に、記録を始めず、同じ内容の間は 1 回だけ、内容が変わるたびに 1 回、理由を残すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-010; uuid=66581f4e-a0d8-4024-87ab-4a5f975a6c42
TEST_F(TraceMonitorTest, InvalidAtOpen_ReportedOncePerChange)
{
    // Arrange
    write_file("{ broken"); // [状態] - JSON として解析できない専用ファイルを作成する。

    // Pre-Assert

    // Act
    check(0); // [手順] - potr_internal_trace_monitor_check() を呼び出す。
    int action_first = result.action;
    int level_first = result.message_level;
    std::string message_first = result.message;
    check(1000); // [手順] - 内容を変えずに、1 秒後に呼び出す。
    std::string message_same = result.message;
    check(9000); // [手順] - 内容を変えずに、9 秒後に呼び出す。
    int action_same_later = result.action;
    std::string message_same_later = result.message;
    // [手順] - 解析はできるが、自分のサービスの head_bytes が範囲外の内容に書き換える。
    write_file(R"({ "1031": { "enabled": true, "head_bytes": 0 } })");
    check(10000); // [手順] - 10 秒後に呼び出す。
    int action_changed = result.action;
    std::string message_changed = result.message;
    write_file(valid_text()); // [手順] - 正しい内容に書き換える。
    check(11000);             // [手順] - 11 秒後に呼び出す。

    // Assert
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE,
              action_first); // [確認_異常系] - 1 回目の動作が NONE (記録を始めない) であること。
    EXPECT_EQ(CPLAT_TRACE_LEVEL_ERROR, level_first); // [確認_異常系] - 1 回目の文のレベルが ERROR であること。
    // [確認_異常系] - 1 回目の文が、記録を始めないことを表すこと。
    EXPECT_THAT(message_first, HasSubstr("recording is not started"));
    EXPECT_EQ("", message_same); // [確認_異常系] - 同じ内容の 2 回目は文を残さないこと。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE,
              action_same_later);      // [確認_異常系] - 5 秒を過ぎても、動作が NONE のままであること。
    EXPECT_EQ("", message_same_later); // [確認_異常系] - 5 秒を過ぎても、同じ内容では文を残さないこと。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE,
              action_changed); // [確認_異常系] - 内容が変わっても解析できない場合の動作が NONE であること。
    // [確認_異常系] - 内容が変わった場合に、項目の位置 (head_bytes) を含む文をもう 1 回残すこと。
    EXPECT_THAT(message_changed, HasSubstr("head_bytes"));
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_APPLY,
              result.action);       // [確認_正常系] - 正しい内容になった後の動作が APPLY であること。
    EXPECT_EQ(1, result.recording); // [確認_正常系] - 記録を有効にする結果であること。
    EXPECT_EQ(1, result.recovered); // [確認_正常系] - 復旧として扱うこと。
    EXPECT_EQ(CPLAT_TRACE_LEVEL_INFO, result.message_level); // [確認_正常系] - 復旧の文のレベルが INFO であること。
    EXPECT_STRNE("", result.message);                        // [確認_正常系] - 復旧したことを表す文を残すこと。
}

// 一度読めた後に解析に失敗した場合に、最初の失敗から 5 秒まで直前の設定を維持し、再失敗で期限を延長しないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-011; uuid=b00cb8c8-75b8-4a8d-8ee8-50e09c5fb04c
// potr-req: id=POTR-TRACE-FUNC-012; uuid=29d220f9-415a-4638-a9d5-518f00f90a30
TEST_F(TraceMonitorTest, InvalidAfterValid_KeepsSettingsForFiveSecondsWithoutExtension)
{
    // Arrange
    write_file(valid_text()); // [状態] - 記録を有効にする専用ファイルを作成する。
    check(0);                 // [状態] - 時刻 0 [ms] に 1 回確認し、設定を読み取らせる。
    // [状態確認] - result.action が POTR_TRACE_MONITOR_ACTION_APPLY であること。
    ASSERT_EQ(POTR_TRACE_MONITOR_ACTION_APPLY, result.action);

    // Pre-Assert

    // Act
    write_file("{ broken"); // [手順] - 解析できない内容に書き換える。
    check(1000);            // [手順] - 時刻 1000 [ms] に確認する (最初の失敗の検出)。
    int action_fail = result.action;
    int level_fail = result.message_level;
    std::string message_fail = result.message;
    write_file("{ broken again"); // [手順] - 解析できない別の内容に書き換える (再失敗)。
    check(4000);                  // [手順] - 時刻 4000 [ms] に確認する。
    int action_refail = result.action;
    int level_refail = result.message_level;
    check(5999); // [手順] - 時刻 5999 [ms] (最初の失敗から 4999 [ms]) に確認する。
    int action_before_deadline = result.action;
    check(6000); // [手順] - 時刻 6000 [ms] (最初の失敗から 5000 [ms]) に確認する。
    int action_deadline = result.action;
    int level_deadline = result.message_level;
    std::string message_deadline = result.message;
    check(7000); // [手順] - 時刻 7000 [ms] に確認する。

    // Assert
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE,
              action_fail); // [確認_異常系] - 最初の失敗の動作が NONE (直前の設定を維持) であること。
    EXPECT_EQ(CPLAT_TRACE_LEVEL_WARNING, level_fail); // [確認_異常系] - 最初の失敗の文のレベルが WARNING であること。
    EXPECT_STRNE("", message_fail.c_str());           // [確認_異常系] - 最初の失敗で文を残すこと。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE, action_refail); // [確認_異常系] - 再失敗の動作が NONE であること。
    EXPECT_EQ(CPLAT_TRACE_LEVEL_WARNING, level_refail); // [確認_異常系] - 再失敗の文のレベルが WARNING であること。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE,
              action_before_deadline); // [確認_異常系] - 4999 [ms] では動作が NONE であること。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_STOP,
              action_deadline); // [確認_異常系] - 5000 [ms] で動作が STOP であること (再失敗で延長しない)。
    EXPECT_EQ(CPLAT_TRACE_LEVEL_ERROR, level_deadline); // [確認_異常系] - 停止の文のレベルが ERROR であること。
    EXPECT_THAT(message_deadline, HasSubstr("recording is stopped")); // [確認_異常系] - 停止の理由を表す文を残すこと。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE, result.action); // [確認_異常系] - 停止の後は、動作が NONE であること。
    EXPECT_STREQ("", result.message);                         // [確認_異常系] - 停止を繰り返し伝えないこと。
}

// 専用ファイルが一時的に消えた場合に、5 秒まで直前の設定を維持し、猶予の間に復旧すれば記録を止めないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-011; uuid=b00cb8c8-75b8-4a8d-8ee8-50e09c5fb04c
TEST_F(TraceMonitorTest, DisappearedAfterValid_RecoversWithinGrace)
{
    // Arrange
    write_file(valid_text()); // [状態] - 記録を有効にする専用ファイルを作成する。
    check(0);                 // [状態] - 時刻 0 [ms] に 1 回確認し、設定を読み取らせる。

    // Pre-Assert

    // Act
    std::filesystem::remove(path); // [手順] - 専用ファイルを削除する。
    check(1000);                   // [手順] - 時刻 1000 [ms] に確認する。
    int action_gone = result.action;
    int level_gone = result.message_level;
    std::string message_gone = result.message;
    check(2000); // [手順] - 時刻 2000 [ms] に確認する。
    std::string message_gone_again = result.message;
    write_file(valid_text()); // [手順] - 同じ内容の専用ファイルを作成し直す。
    check(5000);              // [手順] - 時刻 5000 [ms] (消えてから 4000 [ms]) に確認する。
    int action_back = result.action;
    int recording_back = result.recording;
    int recovered_back = result.recovered;
    check(20000); // [手順] - 時刻 20000 [ms] に確認する。

    // Assert
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE,
              action_gone); // [確認_異常系] - 消えた直後の動作が NONE (直前の設定を維持) であること。
    EXPECT_EQ(CPLAT_TRACE_LEVEL_WARNING, level_gone); // [確認_異常系] - 消えた直後の文のレベルが WARNING であること。
    EXPECT_STRNE("", message_gone.c_str());           // [確認_異常系] - 消えた直後に文を残すこと。
    EXPECT_EQ("", message_gone_again);                // [確認_異常系] - 消えたままの 2 回目は文を残さないこと。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_APPLY, action_back); // [確認_正常系] - 復旧後の動作が APPLY であること。
    EXPECT_EQ(1, recording_back);                            // [確認_正常系] - 記録を有効にする結果であること。
    EXPECT_EQ(1, recovered_back);                            // [確認_正常系] - 復旧として扱うこと。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE,
              result.action); // [確認_正常系] - 復旧の後は、猶予の期限を過ぎても動作が NONE であること。
}

// 専用ファイルが消えたまま 5 秒たった場合に記録の停止を求め、その後の作成で再開を求めることを確認する。
// potr-req: id=POTR-TRACE-FUNC-012; uuid=29d220f9-415a-4638-a9d5-518f00f90a30
// potr-req: id=POTR-TRACE-FUNC-014; uuid=df167b98-56d9-453b-83b6-1769551f0ebc
TEST_F(TraceMonitorTest, DisappearedAfterValid_StopsAfterGraceAndResumes)
{
    // Arrange
    write_file(valid_text());      // [状態] - 記録を有効にする専用ファイルを作成する。
    check(0);                      // [状態] - 時刻 0 [ms] に 1 回確認し、設定を読み取らせる。
    std::filesystem::remove(path); // [状態] - 専用ファイルを削除する。
    check(1000);                   // [状態] - 時刻 1000 [ms] に確認し、最初の失敗を検出させる。

    // Pre-Assert

    // Act
    check(5999); // [手順] - 時刻 5999 [ms] に確認する。
    int action_before = result.action;
    check(6000); // [手順] - 時刻 6000 [ms] に確認する。
    int action_deadline = result.action;
    int level_deadline = result.message_level;
    write_file(valid_text()); // [手順] - 専用ファイルを作成し直す。
    check(7000);              // [手順] - 時刻 7000 [ms] に確認する。

    // Assert
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE, action_before); // [確認_異常系] - 4999 [ms] では動作が NONE であること。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_STOP, action_deadline); // [確認_異常系] - 5000 [ms] で動作が STOP であること。
    EXPECT_EQ(CPLAT_TRACE_LEVEL_ERROR, level_deadline);         // [確認_異常系] - 停止の文のレベルが ERROR であること。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_APPLY,
              result.action);       // [確認_正常系] - 作成し直した後の動作が APPLY であること。
    EXPECT_EQ(1, result.recording); // [確認_正常系] - 記録を有効にする結果であること。
    EXPECT_EQ(1, result.recovered); // [確認_正常系] - 復旧として扱うこと。
    EXPECT_EQ(CPLAT_TRACE_LEVEL_INFO, result.message_level); // [確認_正常系] - 復旧の文のレベルが INFO であること。
    EXPECT_STRNE("", result.message);                        // [確認_正常系] - 復旧したことを表す文を残すこと。
}

// 読み込みが権限の拒否などで失敗した場合に、猶予を設けずに停止を求め、同じ失敗を繰り返し伝えず、読めるようになれば再開を求めることを確認する。
// potr-req: id=POTR-TRACE-FUNC-013; uuid=8e4932f0-e718-481d-810f-851cfafa074c
// potr-req: id=POTR-TRACE-FUNC-014; uuid=df167b98-56d9-453b-83b6-1769551f0ebc
TEST_F(TraceMonitorTest, ReadFailure_StopsImmediatelyAndResumes)
{
    // Arrange
    write_file(valid_text()); // [状態] - 記録を有効にする専用ファイルを作成する。
    check(0);                 // [状態] - 時刻 0 [ms] に 1 回確認し、設定を読み取らせる。
    // [状態] - cplat_file_open() から、ファイルを開かずに CPLAT_ERR_UNKNOWN (ファイルがない以外の失敗) を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_file_open(_, _, _, _))
        .WillByDefault(
            [](cplat_file *, const char *, int, cplat_error *detail_out) -> int
            {
                cplat_error_clear(detail_out);
                return CPLAT_ERR_UNKNOWN;
            });

    // Pre-Assert

    // Act
    check(1000); // [手順] - 時刻 1000 [ms] に確認する。
    int action_denied = result.action;
    int level_denied = result.message_level;
    std::string message_denied = result.message;
    check(2000); // [手順] - 時刻 2000 [ms] に確認する。
    int action_denied_again = result.action;
    std::string message_denied_again = result.message;

    // Arrange_2
    // [状態] - cplat_file_open() の既定動作を、実際にファイルを開く処理への委譲に戻す。
    ON_CALL(mock_cplat, cplat_file_open(_, _, _, _)).WillByDefault(delegate_real_cplat_file_open);

    // Act_2
    check(3000); // [手順] - 時刻 3000 [ms] に確認する。

    // Assert
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_STOP,
              action_denied);                         // [確認_異常系] - 失敗の直後の動作が STOP であること (猶予なし)。
    EXPECT_EQ(CPLAT_TRACE_LEVEL_ERROR, level_denied); // [確認_異常系] - 文のレベルが ERROR であること。
    EXPECT_THAT(message_denied, HasSubstr("cannot read")); // [確認_異常系] - 読み込めないことを表す文を残すこと。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE,
              action_denied_again);      // [確認_異常系] - 同じ失敗の 2 回目の動作が NONE であること。
    EXPECT_EQ("", message_denied_again); // [確認_異常系] - 同じ失敗を繰り返し伝えないこと。
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_APPLY,
              result.action);       // [確認_正常系] - 読めるようになった後の動作が APPLY であること。
    EXPECT_EQ(1, result.recording); // [確認_正常系] - 記録を有効にする結果であること。
    EXPECT_EQ(1, result.recovered); // [確認_正常系] - 復旧として扱うこと。
}

// 打ち切りの印が立っている場合に、読み取った内容で状態を変えないことを確認する。
// potr-req: id=POTR-TRACE-QUAL-005; uuid=47d13f0d-cbe8-4602-b124-951da72bcfa6
TEST_F(TraceMonitorTest, Abandoned_DoesNotChangeState)
{
    // Arrange
    cplat_atomic_i32 abandoned;
    cplat_atomic_store_i32(&abandoned, 1, CPLAT_MEMORY_ORDER_RELEASE); // [状態] - 打ち切りの印を 1 にする。
    write_file("{ broken");                                            // [状態] - 解析できない専用ファイルを作成する。
    cplat_monotonic_time now = at_ms(0);

    // Pre-Assert

    // Act
    // [手順] - 打ち切りの印を指定して potr_internal_trace_monitor_check() を呼び出す。
    potr_internal_trace_monitor_check(&monitor, &now, &abandoned, &result);

    // Assert
    EXPECT_EQ(POTR_TRACE_MONITOR_ACTION_NONE, result.action); // [確認_正常系] - 動作が NONE であること。
    EXPECT_STREQ("", result.message);                         // [確認_正常系] - 文を残さないこと。
    EXPECT_EQ(POTR_TRACE_MONITOR_STATUS_INITIAL,
              monitor.status); // [確認_正常系] - 監視の状態が INITIAL のままであること。
}
