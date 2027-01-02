/**
 *******************************************************************************
 *  @file           traceFileTest.cc
 *  @brief          通信記録の記録ファイルの作成、保護、世代管理の単体テストです。
 *******************************************************************************
 */

#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>

#include <mock_cplat.h>
#include <porter/porter_result.h>
#include <porter/trace/trace_file.h>
#include <porter/trace/trace_format.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace testing;

namespace
{
/* 2023-11-14T22:13:20Z です。 */
const int64_t kOpenedAtSeconds = 1700000000;
const char *const kStem = "porter-trace-1031-20231114T221320Z-4321";

class TraceFileTest : public Test
{
  protected:
    void SetUp() override
    {
        const TestInfo *info = UnitTest::GetInstance()->current_test_info();
        dir = std::string("tmp_tf_") + info->name();
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
        ON_CALL(mock_cplat, cplat_process_get_pid()).WillByDefault(Return(4321U));
        cplat_utc_time opened_at;
        opened_at.tv_sec = kOpenedAtSeconds;
        opened_at.tv_nsec = 0;
        ASSERT_EQ(POTR_OK, potr_internal_trace_file_init(&file, 1031, &opened_at));
    }

    void TearDown() override
    {
        potr_internal_trace_file_dispose(&file);
        std::filesystem::remove_all(dir);
    }

    std::string path_of(unsigned int sequence) const
    {
        char name[16];
        std::snprintf(name, sizeof(name), "-%04u.pcapng", sequence);

        // 実装と同じく cplat_path_join() の区切り文字 (PLATFORM_PATH_SEP) で連結する。
        return dir + PLATFORM_PATH_SEP + kStem + name;
    }

    int open_next(uint64_t limit, uint32_t generations)
    {
        return potr_internal_trace_file_open_next(&file, dir.c_str(), limit, generations, &remove_failures, &detail);
    }

    int write_bytes(size_t size)
    {
        std::vector<uint8_t> data(size, 0x5AU);
        return potr_internal_trace_file_write(&file, data.data(), data.size(), &detail);
    }

    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_trace_file file = {};
    std::string dir;
    size_t remove_failures = 99U;
    cplat_error detail = {};
};
} // namespace

// 記録ファイルを、所有者だけが読み書きできる指定で新規に作成し、先頭のブロックを書くことを確認する。
// potr-req: id=POTR-TRACE-FUNC-062; uuid=09ce60d6-231f-4fbb-b230-3762b15c8232
// potr-req: id=POTR-TRACE-FUNC-063; uuid=92a94f44-7477-4a21-954f-226623e36ff0
TEST_F(TraceFileTest, OpenNext_CreatesOwnerOnlyFileWithHeader)
{
    // Arrange
    std::string expected_path = path_of(1U);
    int expected_flags =
        CPLAT_FILE_OPEN_CREATE | CPLAT_FILE_OPEN_CREATE_NEW | CPLAT_FILE_OPEN_OWNER_ONLY | CPLAT_FILE_OPEN_WRITE;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_file_open() が、サービス ID、開いた時刻、プロセス ID、連番 0001 を含むパスと、
    //                        新規作成のみ、所有者だけの権限、書き込みの指定で 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_file_open(_, StrEq(expected_path.c_str()), expected_flags, _)).Times(1);

    // Act
    int ret = open_next(1000U, 10U); // [手順] - potr_internal_trace_file_open_next() を呼び出す。

    // [手順] - potr_internal_trace_file_close() を呼び出す。
    int close_ret = potr_internal_trace_file_close(&file, &detail);

    // Assert
    EXPECT_EQ(POTR_OK, ret); // [確認_正常系] - potr_internal_trace_file_open_next() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, close_ret);  // [確認_正常系] - potr_internal_trace_file_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(0U, remove_failures); // [確認_正常系] - 削除に失敗した件数が 0 であること。
    ASSERT_TRUE(std::filesystem::exists(expected_path)); // [確認_正常系] - 1 番目の世代の記録ファイルが存在すること。

    // [確認_正常系] - 作成したファイルの長さが、先頭のブロックの 60 バイトであること。
    EXPECT_EQ(60U, std::filesystem::file_size(expected_path));
#if !defined(PLATFORM_WINDOWS)
    // [確認_正常系] - Linux では、作成したファイルの権限が所有者の読み書きだけ (0600) であること。
    EXPECT_EQ(std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
              std::filesystem::status(expected_path).permissions());
#endif /* !PLATFORM_WINDOWS */
}

// 同名のファイルがある場合に、上書きせず、別名で新規に作成することを確認する。
// potr-req: id=POTR-TRACE-FUNC-062; uuid=09ce60d6-231f-4fbb-b230-3762b15c8232
TEST_F(TraceFileTest, OpenNext_UsesAnotherNameWhenFileExists)
{
    // Arrange
    {
        // [状態] - 連番 0001 の名前で、内容が "keep" のファイルを置く。
        std::ofstream existing(path_of(1U), std::ios::binary);
        existing << "keep";
    }

    // Pre-Assert

    // Act
    int ret = open_next(1000U, 10U); // [手順] - potr_internal_trace_file_open_next() を呼び出す。
    potr_internal_trace_file_close(&file, &detail);

    // Assert
    EXPECT_EQ(POTR_OK, ret); // [確認_正常系] - 戻り値が POTR_OK であること。

    // [確認_正常系] - 連番 0002 の名前のファイルを作成していること。
    EXPECT_TRUE(std::filesystem::exists(path_of(2U)));

    // [確認_正常系] - 先にあったファイルの長さが 4 バイトのままであること。
    EXPECT_EQ(4U, std::filesystem::file_size(path_of(1U)));
}

// 保存先がない場合に、記録ファイルを作成できず、開いた状態にならないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-064; uuid=847d085d-906c-45e3-b9a1-b6580a23430f
TEST_F(TraceFileTest, OpenNext_FailsWhenOutputDirIsMissing)
{
    // Arrange
    std::string missing = (std::filesystem::path(dir) / "missing").string(); // [状態] - 存在しない保存先を用意する。

    // Pre-Assert

    // Act
    // [手順] - 存在しない保存先を指定して potr_internal_trace_file_open_next() を呼び出す。
    int ret = potr_internal_trace_file_open_next(&file, missing.c_str(), 1000U, 10U, &remove_failures, &detail);

    // Assert
    EXPECT_EQ(POTR_ERR_IO, ret); // [確認_異常系] - 戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(0, file.is_open);  // [確認_異常系] - 記録ファイルを開いた状態でないこと。

    // [確認_異常系] - 保存先を作成していないこと。
    EXPECT_FALSE(std::filesystem::exists(missing));
}

// 所有者だけの権限で作成できない場合に、別名を試さず、記録ファイルを残さないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-064; uuid=847d085d-906c-45e3-b9a1-b6580a23430f
TEST_F(TraceFileTest, OpenNext_FailsWhenOwnerOnlyCannotBeApplied)
{
    // Arrange

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_file_open() が 1 回だけ呼び出されること。
    // [Pre-Assert手順] - cplat_file_open() から、ファイルを作成せずに CPLAT_ERR_UNSUPPORTED を返す。
    EXPECT_CALL(mock_cplat, cplat_file_open(_, _, _, _))
        .WillOnce(
            [](cplat_file *, const char *, int, cplat_error *detail_out) -> int
            {
                cplat_error_clear(detail_out);
                return CPLAT_ERR_UNSUPPORTED;
            });

    // Act
    int ret = open_next(1000U, 10U); // [手順] - potr_internal_trace_file_open_next() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_ERR_IO, ret); // [確認_異常系] - 戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(0, file.is_open);  // [確認_異常系] - 記録ファイルを開いた状態でないこと。

    // [確認_異常系] - 保存先にファイルが残っていないこと。
    EXPECT_TRUE(std::filesystem::is_empty(dir));
}

// 保存世代数を超える場合に、今回の起動で作成した最古の世代だけを削除し、ほかのファイルを削除しないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-066; uuid=99e07fe8-7a0a-4d39-9e9f-7427744466a4
TEST_F(TraceFileTest, OpenNext_RemovesOnlyOwnOldestGeneration)
{
    // Arrange
    // [状態] - 過去の起動が作成した名前 (プロセス ID が異なる) のファイルと、ほかのサービスの名前のファイルを置く。
    std::string past = (std::filesystem::path(dir) / "porter-trace-1031-20231114T221320Z-1111-0001.pcapng").string();
    std::string other = (std::filesystem::path(dir) / "porter-trace-2000-20231114T221320Z-4321-0001.pcapng").string();

    {
        std::ofstream(past, std::ios::binary) << "past";
        std::ofstream(other, std::ios::binary) << "other";
    }

    // Pre-Assert

    // Act
    // [手順] - 保存世代数 3 で potr_internal_trace_file_open_next() を 3 回呼び出す。
    int ret1 = open_next(1000U, 3U);
    int ret2 = open_next(1000U, 3U);
    int ret3 = open_next(1000U, 3U);
    bool first_exists_at_three = std::filesystem::exists(path_of(1U));

    // [手順] - 保存世代数 3 で potr_internal_trace_file_open_next() をもう 1 回呼び出す。
    int ret4 = open_next(1000U, 3U);
    potr_internal_trace_file_close(&file, &detail);

    // Assert
    EXPECT_EQ(POTR_OK, ret1);           // [確認_正常系] - 1 回目の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret2);           // [確認_正常系] - 2 回目の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret3);           // [確認_正常系] - 3 回目の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret4);           // [確認_正常系] - 4 回目の戻り値が POTR_OK であること。
    EXPECT_TRUE(first_exists_at_three); // [確認_正常系] - 3 世代の時点では、最初の世代が残っていること。

    // [確認_正常系] - 4 世代目の作成で、最初の世代を削除していること。
    EXPECT_FALSE(std::filesystem::exists(path_of(1U)));
    EXPECT_TRUE(std::filesystem::exists(path_of(2U))); // [確認_正常系] - 2 番目の世代が残っていること。
    EXPECT_TRUE(std::filesystem::exists(path_of(3U))); // [確認_正常系] - 3 番目の世代が残っていること。

    // [確認_正常系] - 4 番目の世代が残っていること。(書き込み中を含めて 3 世代を残すことの確認)
    EXPECT_TRUE(std::filesystem::exists(path_of(4U)));
    EXPECT_TRUE(std::filesystem::exists(past));  // [確認_正常系] - 過去の起動が作成したファイルが残っていること。
    EXPECT_TRUE(std::filesystem::exists(other)); // [確認_正常系] - ほかのサービスのファイルが残っていること。
    EXPECT_EQ(0U, remove_failures);              // [確認_正常系] - 削除に失敗した件数が 0 であること。
}

// 保存世代数を引き下げた場合に、次の世代の切り替えで、上限を満たすまで古い世代から削除することを確認する。
// potr-req: id=POTR-TRACE-FUNC-068; uuid=5e447a22-7136-405f-b05c-12e667ed0084
TEST_F(TraceFileTest, OpenNext_PrunesWhenGenerationsLowered)
{
    // Arrange
    // [状態] - 保存世代数 10 で 4 世代を作成する。
    // [状態確認] - potr_internal_trace_file_open_next() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_next(1000U, 10U));

    // [状態確認] - potr_internal_trace_file_open_next() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_next(1000U, 10U));

    // [状態確認] - potr_internal_trace_file_open_next() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_next(1000U, 10U));

    // [状態確認] - potr_internal_trace_file_open_next() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_next(1000U, 10U));

    // Pre-Assert

    // Act
    int ret = open_next(1000U, 2U); // [手順] - 保存世代数 2 で potr_internal_trace_file_open_next() を呼び出す。
    potr_internal_trace_file_close(&file, &detail);

    // Assert
    EXPECT_EQ(POTR_OK, ret);                            // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_FALSE(std::filesystem::exists(path_of(1U))); // [確認_正常系] - 1 番目の世代を削除していること。
    EXPECT_FALSE(std::filesystem::exists(path_of(2U))); // [確認_正常系] - 2 番目の世代を削除していること。
    EXPECT_FALSE(std::filesystem::exists(path_of(3U))); // [確認_正常系] - 3 番目の世代を削除していること。
    EXPECT_TRUE(std::filesystem::exists(path_of(4U)));  // [確認_正常系] - 4 番目の世代が残っていること。

    // [確認_正常系] - 5 番目の世代が残っていること。(書き込み中を含めて 2 世代を残すことの確認)
    EXPECT_TRUE(std::filesystem::exists(path_of(5U)));
}

// 容量の上限を引き下げた場合に、次の世代の切り替えで、合計が上限に収まるまで古い世代から削除することを確認する。
// potr-req: id=POTR-TRACE-FUNC-068; uuid=5e447a22-7136-405f-b05c-12e667ed0084
TEST_F(TraceFileTest, OpenNext_PrunesWhenSizeLimitLowered)
{
    // Arrange
    // [状態] - 容量の上限 1000、保存世代数 5 で、160 バイト (先頭 60 + 記録 100) の世代を 3 個作成する。
    for (int i = 0; i < 3; i++)
    {
        // [状態確認] - potr_internal_trace_file_open_next() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, open_next(1000U, 5U));

        // [状態確認] - potr_internal_trace_file_write() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, write_bytes(100U));
    }

    // Pre-Assert

    // Act
    // [手順] - 容量の上限 50 (書き込み中を除く 4 世代で合計 200 まで)、保存世代数 5 で
    //          potr_internal_trace_file_open_next() を呼び出す。
    int ret = open_next(50U, 5U);
    potr_internal_trace_file_close(&file, &detail);

    // Assert
    EXPECT_EQ(POTR_OK, ret);                            // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_FALSE(std::filesystem::exists(path_of(1U))); // [確認_正常系] - 1 番目の世代を削除していること。

    // [確認_正常系] - 2 番目の世代を削除していること。(合計 480 バイトを 200 バイト以下にすることの確認)
    EXPECT_FALSE(std::filesystem::exists(path_of(2U)));
    EXPECT_TRUE(std::filesystem::exists(path_of(3U))); // [確認_正常系] - 3 番目の世代が残っていること。
    EXPECT_TRUE(std::filesystem::exists(path_of(4U))); // [確認_正常系] - 新しい世代を作成していること。
}

// 古い世代を削除できない場合に件数を返し、利用者が先に削除していた場合は失敗として数えないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-066; uuid=99e07fe8-7a0a-4d39-9e9f-7427744466a4
TEST_F(TraceFileTest, OpenNext_CountsRemoveFailures)
{
    // Arrange
    // [状態] - 保存世代数 10 で 3 世代を作成する。
    // [状態確認] - potr_internal_trace_file_open_next() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_next(1000U, 10U));

    // [状態確認] - potr_internal_trace_file_open_next() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_next(1000U, 10U));

    // [状態確認] - potr_internal_trace_file_open_next() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_next(1000U, 10U));
    potr_internal_trace_file_close(&file, &detail);
    std::filesystem::remove(path_of(1U)); // [状態] - 1 番目の世代を、利用者の操作として先に削除する。
    std::string second = path_of(2U);

    // [状態] - 2 番目の世代に対する cplat_remove() が、削除せずに CPLAT_ERR_UNKNOWN を返すように設定する。
    ON_CALL(mock_cplat, cplat_remove(StrEq(second.c_str()), _))
        .WillByDefault(
            [](const char *, cplat_error *detail_out) -> int
            {
                cplat_error_clear(detail_out);
                return CPLAT_ERR_UNKNOWN;
            });

    // Pre-Assert

    // Act
    int ret = open_next(1000U, 1U); // [手順] - 保存世代数 1 で potr_internal_trace_file_open_next() を呼び出す。
    potr_internal_trace_file_close(&file, &detail);

    // Assert
    EXPECT_EQ(POTR_OK, ret); // [確認_正常系] - 削除に失敗しても、戻り値が POTR_OK であること。

    // [確認_異常系] - 削除に失敗した件数が 1 であること (先に削除されていた 1 件は数えない)。
    EXPECT_EQ(1U, remove_failures);

    // [確認_正常系] - 3 番目の世代を削除していること。
    EXPECT_FALSE(std::filesystem::exists(path_of(3U)));

    // [確認_正常系] - 新しい世代を作成していること。
    EXPECT_TRUE(std::filesystem::exists(path_of(4U)));
}

// 次の書き込みで容量の上限を超える場合にだけ、世代の切り替えを求めることを確認する。
// potr-req: id=POTR-TRACE-FUNC-065; uuid=87c76dbd-caf3-4a2e-b6e2-3e9f0f4e361b
TEST_F(TraceFileTest, NeedsRotation_AtSizeLimitBoundary)
{
    // Arrange
    // [状態] - 記録ファイルを開く前に potr_internal_trace_file_needs_rotation() を呼び出しておく。
    int before_open = potr_internal_trace_file_needs_rotation(&file, 1000U, 200U);

    // [状態] - 記録ファイルを作成する (先頭の 60 バイトだけを書いた状態)。
    // [状態確認] - potr_internal_trace_file_open_next() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_next(200U, 10U));

    // [状態] - 記録を書く前に、上限を超える長さで potr_internal_trace_file_needs_rotation() を呼び出しておく。
    int empty_file = potr_internal_trace_file_needs_rotation(&file, 1000U, 200U);

    // [状態] - 100 バイトを書く (ファイルの長さ 160)。
    // [状態確認] - potr_internal_trace_file_write() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, write_bytes(100U));

    // Pre-Assert

    // Act
    // [手順] - 容量の上限 200 に対して、次の長さ 40 で potr_internal_trace_file_needs_rotation() を呼び出す。
    int at_limit = potr_internal_trace_file_needs_rotation(&file, 40U, 200U);

    // [手順] - 容量の上限 200 に対して、次の長さ 41 で potr_internal_trace_file_needs_rotation() を呼び出す。
    int over_limit = potr_internal_trace_file_needs_rotation(&file, 41U, 200U);
    potr_internal_trace_file_close(&file, &detail);

    // Assert
    EXPECT_EQ(0, before_open); // [確認_正常系] - 記録ファイルを開いていない間は 0 であること。
    EXPECT_EQ(0, empty_file);  // [確認_正常系] - 記録を書いていないファイルでは、上限を超える長さでも 0 であること。
    EXPECT_EQ(0, at_limit);    // [確認_正常系] - 書いた後の長さが上限と一致する場合は 0 であること。
    EXPECT_EQ(1, over_limit);  // [確認_正常系] - 書いた後の長さが上限を 1 バイト超える場合は 1 であること。
}

// 書き込みに失敗した場合と、記録ファイルを開いていない場合に、入出力の失敗を返すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-069; uuid=12a3a9f0-fac1-4d62-9e64-45f6ac4b23b3
TEST_F(TraceFileTest, Write_ReturnsIoErrorOnFailure)
{
    // Arrange
    int not_open = write_bytes(10U); // [状態] - 記録ファイルを開く前に、10 バイトの書き込みを試しておく。

    // [状態] - 記録ファイルを作成する。
    // [状態確認] - potr_internal_trace_file_open_next() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_next(1000U, 10U));

    // [状態] - 以後の cplat_file_write() が CPLAT_ERR_UNKNOWN を返すように設定する。
    ON_CALL(mock_cplat, cplat_file_write(_, _, _, _))
        .WillByDefault(
            [](cplat_file *, const void *, size_t, cplat_error *detail_out) -> int
            {
                cplat_error_clear(detail_out);
                return CPLAT_ERR_UNKNOWN;
            });

    // Pre-Assert

    // Act
    int ret = write_bytes(10U); // [手順] - 10 バイトを指定して potr_internal_trace_file_write() を呼び出す。
    potr_internal_trace_file_close(&file, &detail);

    // Assert
    EXPECT_EQ(POTR_ERR_IO, not_open); // [確認_異常系] - 開いていない場合の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, ret);      // [確認_異常系] - 書き込みに失敗した場合の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(60U, file.written);     // [確認_異常系] - 書き込んだ長さが、先頭のブロックの 60 バイトのままであること。
}
