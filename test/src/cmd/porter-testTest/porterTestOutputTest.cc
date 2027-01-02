#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <mock_stdio.h>
#include <cplat/base/error.h>
#include <cplat/base/error_message.h>
#include <cplat/crt/path.h>
#include <cplat/crt/stdio.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>
#include <cplat/clock/timespan.h>
#include <porter/porter_spec.h>
#include <porter/porter_result.h>
#include <porter_test_helper.h>
#include <porter_test_long_temp_dir.h>
#include <wrapmain.h>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "porter-test.inject.h"

namespace
{
void provideTracer(Mock_porter &mock_porter, Mock_cplat &mock_cplat)
{
    ON_CALL(mock_porter, potr_tracer_get()).WillByDefault(Return(reinterpret_cast<cplat_tracer *>(0x1000)));
    // 疑似トレーサーを実関数へ渡さず、フックの解除は呼び出しだけを確認する。
    ON_CALL(mock_cplat, cplat_tracer_remove_hook(_, _)).WillByDefault(Return());
}

void expectServiceType(Mock_porter &mock_porter, int64_t id, potr_type type, int calls)
{
    EXPECT_CALL(mock_porter, potr_service_get_type(_, id, _))
        .Times(calls)
        .WillRepeatedly(DoAll(SetArgPointee<2>(type), Return(POTR_OK)));
}

void expectTypeFailure(Mock_porter &mock_porter, int64_t id, int result)
{
    EXPECT_CALL(mock_porter, potr_service_get_type(_, id, _)).WillOnce(Return(result));
    EXPECT_CALL(mock_porter, potr_service_open_from_config(_, _, _, _, _, _, _, _, _, _)).Times(0);
}

void expectOpen(Mock_porter &mock_porter, int64_t id, potr_role role, potr_context *handle)
{
    EXPECT_CALL(mock_porter, potr_service_open_from_config(_, id, role, _, _, _, _, _, _, _))
        .WillOnce(DoAll(SetArgPointee<9>(handle), Return(POTR_OK)));
}

void expectClose(Mock_porter &mock_porter, potr_context *handle, int result, int calls = 1)
{
    EXPECT_CALL(mock_porter, potr_service_close(handle)).Times(calls).WillRepeatedly(Return(result));
}

void expectSenderOpen(Mock_porter &mock_porter, const cplat_ipv4_endpoint &listen_addr, cplat_socket &sender,
                      potr_context *handle)
{
    EXPECT_CALL(mock_porter, potr_service_open_from_config(_, 3, POTR_ROLE_SENDER, _, _, _, _, _, _, _))
        .WillOnce(
            [&listen_addr, &sender, handle](const char *, int64_t, potr_role, uint32_t, const char *const *, size_t,
                                            const potr_block_entry *, size_t, potr_recv_fn, potr_context **out)
            {
                size_t sent = 0U;
                if (cplat_socket_open(CPLAT_SOCKET_TCP, &sender, nullptr) != CPLAT_OK ||
                    cplat_socket_connect(sender, &listen_addr, nullptr) != CPLAT_OK ||
                    cplat_socket_send(sender, "x", 1U, &sent, nullptr) != CPLAT_OK || sent != 1U)
                {
                    return POTR_ERR_UNKNOWN;
                }
                *out = handle;
                return POTR_OK;
            });
}

// errno の値に対応する、cplat のエラー メッセージを返す。
std::string errnoMessage(int errno_value)
{
    char text[256] = {};
    cplat_error error;

    cplat_error_capture_errno(&error, errno_value);
    (void)cplat_error_message(text, sizeof(text), &error); // 失敗時は空文字列を返すため、戻り値は明示的に破棄する。
    return text;
}

// 実際の cplat_fopen_temp() へ委譲し、作成したファイルのパスを控えるように期待を設定する。
void expectTempFile(Mock_cplat &mock, std::string &path)
{
    EXPECT_CALL(mock, cplat_fopen_temp(_, _, _, PLATFORM_LONG_PATH_UTF8_SIZE, NotNull()))
        .WillOnce(
            [&path](const char *prefix, const char *modes, char *out, size_t capacity, cplat_error *detail)
            {
                FILE *stream = delegate_real_cplat_fopen_temp(prefix, modes, out, capacity, detail);
                path = out;
                return stream;
            });
}
} // namespace

// バイナリの部分書き込みに失敗した場合に、長いディレクトリの一時ファイルを削除し、書き込みの失敗の原因を出力することの確認
TEST(porterTestOutputTest, removes_temporary_file_after_partial_write)
{
    // Arrange
    PorterLongTempDir work; // [状態] - 一時ディレクトリの配下に、パスが 300 文字を超えるディレクトリを作成する。
    ASSERT_FALSE(work.dir().empty()); // [状態確認] - work.dir().empty() の戻り値が false であること。
    const std::string path = work.dir() + PLATFORM_PATH_SEP + "partial.bin";
    FILE *stream = cplat_fopen(path.c_str(), "wb", nullptr); // [状態] - 長いパスのファイルを作成する。
    ASSERT_NE(nullptr, stream); // [状態確認] - cplat_fopen() の戻り値が nullptr 以外であること。
    const std::string message = "バイナリ データの保存に失敗しました: " + errnoMessage(ENOSPC) + "\n";
    NiceMock<Mock_cplat> mock;
    const uint8_t data[] = {0, 255, 1}; // [状態] - テキストとして扱わないバイナリを用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 長いパスの容量の領域と詳細エラーの格納先を渡して、保存用一時ファイルを 1 回開くこと。
    // [Pre-Assert手順] - 作成済みのストリームとパスを返す。
    EXPECT_CALL(mock, cplat_fopen_temp(_, _, _, PLATFORM_LONG_PATH_UTF8_SIZE, NotNull()))
        .WillOnce(
            [&](const char *, const char *, char *out, size_t capacity, cplat_error *)
            {
                cplat_strcpy(out, capacity, path.c_str());
                return stream;
            });
    // [Pre-Assert確認_異常系] - 保存用の書き込みを 1 回試すこと。
    // [Pre-Assert手順] - 詳細エラーに ENOSPC を設定し、1 バイトだけ書いた結果を返す。
    EXPECT_CALL(mock, cplat_fwrite(_, 1, sizeof(data), stream, NotNull()))
        .WillOnce(
            [](const void *, size_t, size_t, FILE *, cplat_error *detail) -> size_t
            {
                cplat_error_capture_errno(detail, ENOSPC);
                return 1U;
            });
    // [Pre-Assert確認_異常系] - 一時ファイルのパスを渡して、cplat_remove() が 1 回呼び出されること。
    // [Pre-Assert手順] - 実際の cplat_remove() へ委譲する。
    EXPECT_CALL(mock, cplat_remove(StrEq(path), _)).WillOnce(delegate_real_cplat_remove);
    // [Pre-Assert確認_異常系] - 書き込みの失敗の原因を含む表示が、標準エラー出力へ 1 回出力されること。
    // [Pre-Assert手順] - CPLAT_OK を返す。
    EXPECT_CALL(mock, cplat_pinned_prompt_printf(_, CPLAT_PINNED_PROMPT_CHANNEL_STDERR, HasSubstr(message)))
        .WillOnce(Return(CPLAT_OK));

    // Act
    test_binary_receive(data, sizeof(data)); // [手順] - 保存失敗時の受信処理を実行する。
    FILE *remaining = cplat_fopen(path.c_str(), "rb", nullptr);

    // Assert
    EXPECT_EQ(nullptr, remaining); // [確認_異常系] - 失敗した一時ファイルが削除されていること。

    // Cleanup
    if (remaining != nullptr)
    {
        fclose(remaining);
        (void)delegate_real_cplat_remove(path.c_str(), nullptr); // 後始末のため、戻り値は明示的に破棄する。
    }
}

// 書き込んだ後に閉じる処理が失敗した場合に、一時ファイルを削除し、閉じる処理の失敗の原因を出力することの確認
TEST(porterTestOutputTest, removes_temporary_file_after_close_failure)
{
    // Arrange
    const std::string message = "バイナリ データの保存に失敗しました: " + errnoMessage(EIO) + "\n";
    std::string path;
    NiceMock<Mock_cplat> mock;
    const uint8_t data[] = {0, 255, 1}; // [状態] - テキストとして扱わないバイナリを用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 長いパスの容量の領域と詳細エラーの格納先を渡して、保存用一時ファイルを 1 回開くこと。
    // [Pre-Assert手順] - 実際の cplat_fopen_temp() へ委譲する。
    expectTempFile(mock, path);
    // [Pre-Assert確認_異常系] - 詳細エラーの格納先を渡して、ストリームを 1 回閉じること。
    // [Pre-Assert手順] - ストリームを閉じたうえで、詳細エラーに EIO を設定し、EOF を返す。
    EXPECT_CALL(mock, cplat_fclose(_, NotNull()))
        .WillOnce(
            [](FILE *stream, cplat_error *detail)
            {
                (void)delegate_real_cplat_fclose(stream, nullptr); // 失敗を返すため、戻り値は明示的に破棄する。
                cplat_error_capture_errno(detail, EIO);
                return EOF;
            });
    // [Pre-Assert確認_異常系] - 閉じる処理の失敗の原因を含む表示が、標準エラー出力へ 1 回出力されること。
    // [Pre-Assert手順] - CPLAT_OK を返す。
    EXPECT_CALL(mock, cplat_pinned_prompt_printf(_, CPLAT_PINNED_PROMPT_CHANNEL_STDERR, HasSubstr(message)))
        .WillOnce(Return(CPLAT_OK));

    // Act
    test_binary_receive(data, sizeof(data)); // [手順] - 閉じる処理が失敗する受信処理を実行する。
    FILE *remaining = cplat_fopen(path.c_str(), "rb", nullptr);

    // Assert
    EXPECT_NE("", path);           // [確認_正常系] - 一時ファイルのパスを受け取っていたこと。
    EXPECT_EQ(nullptr, remaining); // [確認_異常系] - 失敗した一時ファイルが削除されていること。

    // Cleanup
    if (remaining != nullptr)
    {
        fclose(remaining);
        (void)delegate_real_cplat_remove(path.c_str(), nullptr); // 後始末のため、戻り値は明示的に破棄する。
    }
}

// 一時ファイルを削除できない場合に、残ったファイルのパスと、保存の失敗の原因を出力することの確認
TEST(porterTestOutputTest, reports_path_when_temporary_file_cannot_be_removed)
{
    // Arrange
    const std::string message = "バイナリ データの保存に失敗しました: " + errnoMessage(ENOSPC) + "\n";
    std::string path;
    std::vector<std::string> errors;
    NiceMock<Mock_cplat> mock;
    const uint8_t data[] = {0, 255, 1}; // [状態] - テキストとして扱わないバイナリを用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 長いパスの容量の領域と詳細エラーの格納先を渡して、保存用一時ファイルを 1 回開くこと。
    // [Pre-Assert手順] - 実際の cplat_fopen_temp() へ委譲する。
    expectTempFile(mock, path);
    // [Pre-Assert確認_異常系] - 保存用の書き込みを 1 回試すこと。
    // [Pre-Assert手順] - 詳細エラーに ENOSPC を設定し、0 を返す。
    EXPECT_CALL(mock, cplat_fwrite(_, _, _, _, _))
        .WillOnce(
            [](const void *, size_t, size_t, FILE *, cplat_error *detail) -> size_t
            {
                cplat_error_capture_errno(detail, ENOSPC);
                return 0U;
            });
    // [Pre-Assert確認_異常系] - cplat_remove() が 1 回呼び出されること。
    // [Pre-Assert手順] - -1 を返す。
    EXPECT_CALL(mock, cplat_remove(_, _)).WillOnce(Return(-1));
    // [Pre-Assert確認_異常系] - 標準エラー出力への表示が 2 回行われること。
    // [Pre-Assert手順] - 表示する文字列を控え、CPLAT_OK を返す。
    EXPECT_CALL(mock, cplat_pinned_prompt_printf(_, CPLAT_PINNED_PROMPT_CHANNEL_STDERR, _))
        .Times(2)
        .WillRepeatedly(
            [&errors](cplat_pinned_prompt *, cplat_pinned_prompt_channel, const char *text)
            {
                errors.push_back(text);
                return CPLAT_OK;
            });

    // Act
    test_binary_receive(data, sizeof(data)); // [手順] - 書き込みと削除が失敗する受信処理を実行する。

    // Assert
    // [確認_異常系] - 削除できなかったファイルのパスの表示と、保存の失敗の原因の表示が、この順で出力されること。
    EXPECT_THAT(errors, ElementsAre("一時ファイルを削除できませんでした: " + path + "\n", HasSubstr(message)));

    // Cleanup
    (void)delegate_real_cplat_remove(path.c_str(), nullptr); // 後始末のため、戻り値は明示的に破棄する。
}

// 作成に失敗した場合に、領域に書かれたパスを削除に使用せず、作成の失敗の原因を出力することの確認
TEST(porterTestOutputTest, does_not_remove_path_when_creation_fails)
{
    // Arrange
    const std::string message = "バイナリ データの保存に失敗しました: " + errnoMessage(EACCES) + "\n";
    NiceMock<Mock_cplat> mock;
    const uint8_t data[] = {0, 255, 1}; // [状態] - バイナリ データを用意する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 詳細エラーの格納先を渡して、ファイル作成を 1 回試すこと。
    // [Pre-Assert手順] - パスは書き込むが、詳細エラーに EACCES を設定して、ファイル作成は失敗させる。
    EXPECT_CALL(mock, cplat_fopen_temp(_, _, _, _, NotNull()))
        .WillOnce(
            [](const char *, const char *, char *out, size_t capacity, cplat_error *detail) -> FILE *
            {
                cplat_strcpy(out, capacity, "porter-test-not-owned");
                cplat_error_capture_errno(detail, EACCES);
                return nullptr;
            });
    EXPECT_CALL(mock, cplat_remove(_, _)).Times(0); // [Pre-Assert確認_異常系] - cplat_remove() が呼び出されないこと。
    // [Pre-Assert確認_異常系] - 作成の失敗の原因を含む表示が、標準エラー出力へ 1 回出力されること。
    // [Pre-Assert手順] - CPLAT_OK を返す。
    EXPECT_CALL(mock, cplat_pinned_prompt_printf(_, CPLAT_PINNED_PROMPT_CHANNEL_STDERR, HasSubstr(message)))
        .WillOnce(Return(CPLAT_OK));

    // Act
    test_binary_receive(data, sizeof(data)); // [手順] - 作成失敗を処理する。

    // Assert
    // [確認_異常系] - Pre-Assert の通り、所有していないファイルを削除せず、原因を出力すること。
}

// 保存先のパスの領域を確保できない場合に、一時ファイルを作成せず、原因を出力することの確認
TEST(porterTestOutputTest, reports_out_of_memory_without_creating_temporary_file)
{
    // Arrange
    NiceMock<Mock_cplat> mock;
    // [状態] - cplat_malloc() から nullptr を返すように既定動作を設定する。
    ON_CALL(mock, cplat_malloc(_)).WillByDefault(Return(nullptr));
    // [状態] - cplat_malloc_caller() から nullptr を返すように既定動作を設定する。
    ON_CALL(mock, cplat_malloc_caller(_, _, _, _)).WillByDefault(Return(nullptr));
    const uint8_t data[] = {0, 255, 1}; // [状態] - バイナリ データを用意する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_fopen_temp() が呼び出されないこと。
    EXPECT_CALL(mock, cplat_fopen_temp(_, _, _, _, _)).Times(0);
    // [Pre-Assert確認_異常系] - メモリ確保の失敗を示す表示が、標準エラー出力へ 1 回出力されること。
    // [Pre-Assert手順] - CPLAT_OK を返す。
    EXPECT_CALL(mock, cplat_pinned_prompt_printf(
                          _, CPLAT_PINNED_PROMPT_CHANNEL_STDERR,
                          HasSubstr("バイナリ データの保存に失敗しました: メモリ確保に失敗しました。\n")))
        .WillOnce(Return(CPLAT_OK));

    // Act
    test_binary_receive(data, sizeof(data)); // [手順] - 領域を確保できない受信処理を実行する。

    // Assert
    // [確認_異常系] - Pre-Assert の通り、一時ファイルを作成せず、原因を出力すること。
}

// TCP 双方向サービスの RECEIVER で送信可能状態 (can_send) が有効になり、SENDER 判定も維持することの確認
TEST(porterTestOutputTest, tcp_bidir_receiver_enables_can_send)
{
    // Arrange
    uint16_t port = allocateTestPort(); // [状態] - 待ち受けに使うポートを allocateTestPort() で払い出す。
    ASSERT_NE(0U, port);                // [状態確認] - allocateTestPort() の戻り値が 0 以外であること。
    PorterConfigBuilder cfg;
    std::string config_path = cfg.addTcpBidirService(1, port).build();
    ASSERT_FALSE(config_path.empty()); // [状態確認] - TCP_BIDIR サービス設定ファイルを生成できること。
    // [状態] - TCP_BIDIR の RECEIVER と SENDER を開く条件を用意する。
    int recv_is_bidir = -1;
    int recv_can_send = -1;
    int send_is_bidir = -1;
    int send_can_send = -1;

    NiceMock<Mock_porter> mock_porter;
    auto *handle = reinterpret_cast<potr_context *>(0x4000);

    // Pre-Assert
    // [Pre-Assert手順] - サービス 1 の種別として POTR_TYPE_TCP_BIDIR を返す。
    expectServiceType(mock_porter, 1, POTR_TYPE_TCP_BIDIR, 2);
    // [Pre-Assert手順] - サービス 1 を開くときにハンドルを渡し、POTR_OK を返す。
    expectOpen(mock_porter, 1, POTR_ROLE_RECEIVER, handle);
    expectOpen(mock_porter, 1, POTR_ROLE_SENDER, handle);
    // [Pre-Assert手順] - サービスを閉じるときに POTR_OK を返す。
    expectClose(mock_porter, handle, POTR_OK, 2);

    // Act
    // [手順] - TCP_BIDIR の RECEIVER と SENDER で do_open() を実行する。
    int actual_recv_rc = test_do_open(POTR_ROLE_RECEIVER, config_path.c_str(), 1, &recv_is_bidir, &recv_can_send);
    int actual_send_rc = test_do_open(POTR_ROLE_SENDER, config_path.c_str(), 1, &send_is_bidir, &send_can_send);

    // Assert
    EXPECT_EQ(0, actual_recv_rc); // [確認_正常系] - TCP_BIDIR RECEIVER のオープンに成功すること。
    EXPECT_EQ(1, recv_is_bidir);  // [確認_正常系] - TCP_BIDIR RECEIVER が双方向扱いになること。
    EXPECT_EQ(1, recv_can_send);  // [確認_正常系] - TCP_BIDIR RECEIVER で送信可能になること。
    EXPECT_EQ(0, actual_send_rc); // [確認_正常系] - TCP_BIDIR SENDER のオープンに成功すること。
    EXPECT_EQ(1, send_is_bidir);  // [確認_正常系] - TCP_BIDIR SENDER が双方向扱いを維持すること。
    EXPECT_EQ(1, send_can_send);  // [確認_正常系] - TCP_BIDIR SENDER で送信可能を維持すること。
}

// 片方向サービスの RECEIVER では送信可能状態 (can_send) を無効に保つことの確認
TEST(porterTestOutputTest, one_way_receiver_keeps_can_send_disabled)
{
    // Arrange
    uint16_t port = allocateTestPort(); // [状態] - 待ち受けに使うポートを allocateTestPort() で払い出す。
    ASSERT_NE(0U, port);                // [状態確認] - allocateTestPort() の戻り値が 0 以外であること。
    PorterConfigBuilder cfg;
    std::string config_path = cfg.addUnicastService(2, port).build();
    ASSERT_FALSE(config_path.empty()); // [状態確認] - 片方向 UNICAST サービス設定ファイルを生成できること。
    // [状態] - 片方向 UNICAST の RECEIVER を開く条件を用意する。
    int actual_is_bidir = -1;
    int actual_can_send = -1;

    NiceMock<Mock_porter> mock_porter;
    auto *handle = reinterpret_cast<potr_context *>(0x4000);

    // Pre-Assert
    // [Pre-Assert手順] - サービス 2 の種別として POTR_TYPE_UNICAST を返す。
    expectServiceType(mock_porter, 2, POTR_TYPE_UNICAST, 1);
    // [Pre-Assert手順] - サービス 2 を開くときにハンドルを渡し、POTR_OK を返す。
    expectOpen(mock_porter, 2, POTR_ROLE_RECEIVER, handle);
    // [Pre-Assert手順] - サービスを閉じるときに POTR_OK を返す。
    expectClose(mock_porter, handle, POTR_OK);

    // Act
    // [手順] - 片方向 UNICAST の RECEIVER として do_open() を実行する。
    int actual_rc = test_do_open(POTR_ROLE_RECEIVER, config_path.c_str(), 2, &actual_is_bidir, &actual_can_send);

    // Assert
    EXPECT_EQ(0, actual_rc);       // [確認_正常系] - 片方向 UNICAST RECEIVER のオープンに成功すること。
    EXPECT_EQ(0, actual_is_bidir); // [確認_正常系] - 片方向 RECEIVER は非双方向を維持すること。
    EXPECT_EQ(0, actual_can_send); // [確認_正常系] - 片方向 RECEIVER は送信無効を維持すること。
}

// 種別取得が POTR_ERR_INVALID_CONFIG を返す設定で開く処理を呼ばず、設定誤りの理由を標準エラー出力へ出すことの確認
TEST(porterTestOutputTest, do_open_rejects_invalid_config_from_get_type)
{
    // Arrange
    std::vector<char> path(PLATFORM_LONG_PATH_UTF8_SIZE, '\0');
    FILE *fp = cplat_fopen_temp("pto_cfg", "wb", path.data(), path.size(), nullptr);
    ASSERT_NE(nullptr, fp); // [状態確認] - 一時設定ファイルを作成できること。
    const char *bad_json = "{\"services\":{\"10\":{\"dst_port\":5001}}}\n";
    // [状態確認] - fwrite() の戻り値が strlen(bad_json) と一致すること。
    ASSERT_EQ(strlen(bad_json), fwrite(bad_json, 1U, strlen(bad_json), fp));
    // [状態] - type が欠落したサービス 10 の設定ファイルを用意する。
    (void)fclose(fp); // テスト入力の一時ファイルを閉じて直後の読み取りへ備えるため、戻り値は明示的に破棄する。
    NiceMock<Mock_cplat> mock_cplat;
    int actual_is_bidir = -1;
    int actual_can_send = -1;

    NiceMock<Mock_porter> mock_porter;

    // Pre-Assert
    // [Pre-Assert手順] - サービス 10 の種別取得で POTR_ERR_INVALID_CONFIG を返す。
    expectTypeFailure(mock_porter, 10, POTR_ERR_INVALID_CONFIG);
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(_, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_pinned_prompt_printf() が任意の回数呼び出されること。
    // [Pre-Assert確認_異常系] - 設定誤りを案内する診断が CPLAT_PINNED_PROMPT_CHANNEL_STDERR へ 1 回出力されること。
    // [Pre-Assert手順] - CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat,
                cplat_pinned_prompt_printf(_, CPLAT_PINNED_PROMPT_CHANNEL_STDERR,
                                           HasSubstr("設定に誤りがあります。porter-config-check で確かめてください。")))
        .Times(1)
        .WillOnce(Return(CPLAT_OK));

    // Act
    // [手順] - type 欠落サービス 10 で do_open() を実行する。
    int actual_rc = test_do_open(POTR_ROLE_RECEIVER, path.data(), 10, &actual_is_bidir, &actual_can_send);

    // Assert
    EXPECT_EQ(-1, actual_rc); // [確認_異常系] - do_open() が失敗 (-1) すること。

    // Cleanup
    (void)cplat_remove(path.data(), nullptr); // 後始末のため、戻り値は明示的に破棄する。
}

// 存在しないサービス ID で do_open() が POTR_ERR_NOT_FOUND の文面を標準エラー出力へ出すことの確認
TEST(porterTestOutputTest, do_open_reports_not_found_for_missing_service)
{
    // Arrange
    PorterConfigBuilder cfg;
    std::string config_path = cfg.addUnicastService(1, 19362).build();
    ASSERT_FALSE(config_path.empty()); // [状態確認] - UNICAST サービス 1 の設定ファイルを生成できること。
    // [状態] - サービス 999 が存在しない設定ファイルを用意する。
    NiceMock<Mock_cplat> mock_cplat;
    int actual_is_bidir = -1;
    int actual_can_send = -1;

    NiceMock<Mock_porter> mock_porter;

    // Pre-Assert
    // [Pre-Assert手順] - サービス 999 の種別取得で POTR_ERR_NOT_FOUND を返す。
    expectTypeFailure(mock_porter, 999, POTR_ERR_NOT_FOUND);
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(_, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_pinned_prompt_printf() が任意の回数呼び出されること。
    // [Pre-Assert確認_異常系] - サービス未定義を案内する診断が CPLAT_PINNED_PROMPT_CHANNEL_STDERR へ 1 回出力されること。
    // [Pre-Assert手順] - CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat,
                cplat_pinned_prompt_printf(_, CPLAT_PINNED_PROMPT_CHANNEL_STDERR, HasSubstr("サービスがありません。")))
        .Times(1)
        .WillOnce(Return(CPLAT_OK));

    // Act
    // [手順] - 存在しないサービス ID 999 で do_open() を実行する。
    int actual_rc = test_do_open(POTR_ROLE_RECEIVER, config_path.c_str(), 999, &actual_is_bidir, &actual_can_send);

    // Assert
    EXPECT_EQ(-1, actual_rc); // [確認_異常系] - do_open() が失敗 (-1) すること。
}

// 終了要求 callback が stdin を閉じずに cplat_pinned_prompt_stop_input() を呼ぶことの確認
TEST(porterTestOutputTest, shutdown_callback_stops_pinned_prompt_without_closing_stdin)
{
    // Arrange
    // [状態] - 破棄前の固定プロンプト ハンドルが登録済みである状態を用意する。
    NiceMock<Mock_cplat> mock_cplat;
    cplat_pinned_prompt *fake_screen = reinterpret_cast<cplat_pinned_prompt *>(0x2000);
    test_set_stop_target_screen(fake_screen);

    // Pre-Assert
    EXPECT_CALL(mock_cplat, cplat_close(_, _)).Times(0); // [Pre-Assert確認_正常系] - 標準入力のクローズを行わないこと。
    // [Pre-Assert確認_正常系] - cplat_pinned_prompt_stop_input() が 1 回呼ばれること。
    // [Pre-Assert手順] - CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_stop_input(fake_screen)).Times(1).WillOnce(Return(CPLAT_OK));

    // Act
    // [手順] - 終了要求 callback を実行する。
    test_invoke_shutdown_callback();

    // Assert
    // [確認_正常系] - Pre-Assert の通り stdin を閉じず stop_input が呼ばれること。

    // Cleanup
    test_set_stop_target_screen(nullptr);
}

// 終了要求 callback が cplat_pinned_prompt_stop_input() の失敗を診断することの確認
TEST(porterTestOutputTest, shutdown_callback_diagnoses_stop_input_failure)
{
    // Arrange
    // [状態] - 破棄前の固定プロンプト ハンドルが登録済みである状態を用意する。
    NiceMock<Mock_cplat> mock_cplat;
    cplat_pinned_prompt *fake_screen = reinterpret_cast<cplat_pinned_prompt *>(0x2000);
    test_set_stop_target_screen(fake_screen);

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_pinned_prompt_stop_input() が 1 回呼ばれること。
    // [Pre-Assert手順] - CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_stop_input(fake_screen)).Times(1).WillOnce(Return(CPLAT_ERR_UNKNOWN));

    // Act
    // [手順] - stop_input 失敗条件で終了要求 callback を実行し標準エラー出力を採取する。
    testing::internal::CaptureStderr();
    test_invoke_shutdown_callback();
    std::string actual_stderr = testing::internal::GetCapturedStderr();

    // Assert
    // [確認_異常系] - stop_input の失敗診断メッセージが標準エラー出力へ記録されること。
    EXPECT_NE(std::string::npos, actual_stderr.find("プロンプト入力の中止に失敗しました"));

    // Cleanup
    test_set_stop_target_screen(nullptr);
}

// 画面破棄開始前に保護対象を解除した後は終了要求 callback が stop_input を呼ばないことの確認
TEST(porterTestOutputTest, shutdown_callback_skips_stop_input_after_screen_cleared)
{
    // Arrange
    // [状態] - 破棄直前の手順として中止対象の画面ハンドルを NULL 化した状態を用意する。
    NiceMock<Mock_cplat> mock_cplat;
    cplat_pinned_prompt *fake_screen = reinterpret_cast<cplat_pinned_prompt *>(0x2000);
    test_set_stop_target_screen(fake_screen);
    test_set_stop_target_screen(nullptr);

    // Pre-Assert
    EXPECT_CALL(mock_cplat, cplat_close(_, _)).Times(0); // [Pre-Assert確認_異常系] - cplat_close() が呼ばれないこと。
    // [Pre-Assert確認_異常系] - cplat_pinned_prompt_stop_input() が呼ばれないこと。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_stop_input(_)).Times(0);

    // Act
    // [手順] - 保護対象解除後に終了要求 callback を実行する。
    test_invoke_shutdown_callback();

    // Assert
    // [確認_異常系] - Pre-Assert の通り stop_input を呼び出さないこと。
}

// トレースの hook を設定できない場合に、診断を出して開始済みとしないことの確認 (P-032)
TEST(porterTestOutputTest, ensure_tracer_started_diagnoses_set_hook_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    provideTracer(mock_porter, mock_cplat);
    test_reset_tracer_started(); // [状態] - トレースの表示を開始していない状態を用意する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_tracer_set_hook() が 1 回呼ばれること。
    // [Pre-Assert手順] - nullptr を返す。
    EXPECT_CALL(mock_cplat, cplat_tracer_set_hook(_, _, _)).WillOnce(Return(nullptr));
    // [Pre-Assert確認_異常系] - hook を設定できない場合は cplat_tracer_start() を呼ばないこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_start(_)).Times(0);

    // Act
    testing::internal::CaptureStderr();
    test_ensure_tracer_started(); // [手順] - ensure_tracer_started() を実行する。
    std::string actual_stderr = testing::internal::GetCapturedStderr();

    // Assert
    EXPECT_EQ(0, test_get_tracer_started()); // [確認_異常系] - 開始済みにならないこと。
    // [確認_異常系] - 標準エラー出力へトレースの表示を開始できなかった診断を出すこと。
    EXPECT_NE(std::string::npos, actual_stderr.find("トレースの表示を開始できませんでした"));

    // Cleanup
    test_reset_tracer_started();
}

// トレースを開始できない場合に、設定した hook を外して診断を出し、次の呼び出しで再び開始を試みることの確認 (P-033)
TEST(porterTestOutputTest, ensure_tracer_started_removes_hook_when_start_fails)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    cplat_tracer_hook_entry *fake_entry = reinterpret_cast<cplat_tracer_hook_entry *>(0x3000);
    NiceMock<Mock_porter> mock_porter;
    provideTracer(mock_porter, mock_cplat);
    test_reset_tracer_started(); // [状態] - トレースの表示を開始していない状態を用意する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_tracer_set_hook() が 2 回 (失敗の後の再試行を含む) 呼ばれること。
    // [Pre-Assert手順] - hook のエントリを返す。
    EXPECT_CALL(mock_cplat, cplat_tracer_set_hook(_, _, _)).Times(2).WillRepeatedly(Return(fake_entry));
    // [Pre-Assert確認_異常系] - cplat_tracer_start() が 2 回呼ばれること。
    // [Pre-Assert手順] - 1 回目は CPLAT_ERR_UNKNOWN、2 回目は CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_tracer_start(_)).WillOnce(Return(CPLAT_ERR_UNKNOWN)).WillOnce(Return(CPLAT_OK));
    // [Pre-Assert確認_異常系] - 開始の失敗で、設定した hook のエントリを 1 回外すこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_remove_hook(_, fake_entry)).Times(1);

    // Act
    testing::internal::CaptureStderr();
    test_ensure_tracer_started(); // [手順] - 開始が失敗する条件で ensure_tracer_started() を実行する。
    std::string actual_stderr = testing::internal::GetCapturedStderr();
    int actual_started_after_failure = test_get_tracer_started();
    test_ensure_tracer_started(); // [手順] - 開始が成功する条件で ensure_tracer_started() を再び実行する。
    int actual_started_after_retry = test_get_tracer_started();

    // Assert
    EXPECT_EQ(0, actual_started_after_failure); // [確認_異常系] - 開始の失敗では開始済みにならないこと。
    // [確認_異常系] - 標準エラー出力へ結果コードを含む診断を出すこと。
    EXPECT_NE(std::string::npos, actual_stderr.find("トレースの表示を開始できませんでした (result="));
    EXPECT_EQ(1, actual_started_after_retry); // [確認_異常系] - 再試行で開始に成功すると開始済みになること。

    // Cleanup
    test_reset_tracer_started();
}

// close コマンドでサービスの終了処理が失敗した場合に、結果コードを標準エラー出力のチャネルへ表示することの確認 (P-034)
TEST(porterTestOutputTest, do_close_reports_close_failure)
{
    // Arrange
    // [状態] - potr_service_close() が POTR_ERR_INVALID_HANDLE を返す、開いていないハンドルを用意する。
    NiceMock<Mock_cplat> mock_cplat;
    potr_context *invalid_handle = reinterpret_cast<potr_context *>(0x4000);
    const std::string expected_result = "result=" + std::to_string(POTR_ERR_INVALID_HANDLE);

    NiceMock<Mock_porter> mock_porter;

    // Pre-Assert
    // [Pre-Assert手順] - 開いていないハンドルに対して POTR_ERR_INVALID_HANDLE を返す。
    expectClose(mock_porter, invalid_handle, POTR_ERR_INVALID_HANDLE);
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(_, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_pinned_prompt_printf() が任意の回数呼び出されること。
    // [Pre-Assert確認_異常系] - 標準エラー出力のチャネルへサービス ID と結果コードを含む警告を 1 回表示すること。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(
                                _, CPLAT_PINNED_PROMPT_CHANNEL_STDERR,
                                AllOf(HasSubstr("サービス 7 の終了処理が失敗しました"), HasSubstr(expected_result))))
        .Times(1);
    // [Pre-Assert確認_異常系] - 終了処理の失敗では「サービスを閉じました」を表示しないこと。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(_, _, HasSubstr("サービスを閉じました"))).Times(0);

    // Act
    test_do_close_handle(invalid_handle, 7); // [手順] - 開いていないハンドルで do_close() を実行する。

    // Assert
    // [確認_異常系] - Pre-Assert の通り、終了処理の失敗の警告を表示すること。
}

// close コマンドで、届いたことを確かめられないデータがあった場合に、終了処理の失敗とは別の警告を表示することの確認
TEST(porterTestOutputTest, do_close_reports_unconfirmed_data)
{
    // Arrange
    // [状態] - potr_service_close() が POTR_ERR_DISCONNECTED を返すハンドルを用意する。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context *handle = reinterpret_cast<potr_context *>(0x4000);

    // Pre-Assert
    // [Pre-Assert手順] - サービスを閉じるときに POTR_ERR_DISCONNECTED を返す。
    expectClose(mock_porter, handle, POTR_ERR_DISCONNECTED);
    // [Pre-Assert確認_正常系] - cplat_pinned_prompt_printf() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(_, _, _)).Times(AnyNumber());
    // [Pre-Assert確認_異常系] - 標準エラー出力のチャネルへ、確かめられないデータがあることを示す警告を 1 回表示すること。
    EXPECT_CALL(mock_cplat,
                cplat_pinned_prompt_printf(_, CPLAT_PINNED_PROMPT_CHANNEL_STDERR,
                                           StrEq("警告: サービス 9 を閉じました。"
                                                 "届いたことを確かめられないデータがあります (result=-20)。\n")))
        .Times(1);
    // [Pre-Assert確認_異常系] - 終了処理の失敗の警告を表示しないこと。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(_, _, HasSubstr("終了処理が失敗しました"))).Times(0);

    // Act
    test_do_close_handle(handle, 9); // [手順] - do_close() を実行する。

    // Assert
    // [確認_異常系] - Pre-Assert の通り、届いたことを確かめられないデータがあることの警告を表示すること。
}

// 終了の直前のサービスの終了処理が失敗した場合に、結果コードを表示し、終了コードは EXIT_SUCCESS のままであることの確認 (P-035)
TEST(porterTestOutputTest, main_reports_close_failure_at_exit)
{
    // Arrange
    const uint16_t port = allocateTestPort(); // [状態] - 待ち受けに使うポートを allocateTestPort() で払い出す。
    ASSERT_NE(0U, port);                      // [状態確認] - allocateTestPort() の戻り値が 0 以外であること。
    PorterConfigBuilder cfg;
    std::string config_path = cfg.setTcpHealthInterval("disabled")
                                  .setTcpHealthTimeout("disabled")
                                  .setTcpCloseTimeout("200ms")
                                  .addTcpBidirService(3, port)
                                  .build();
    // [状態確認] - TCP_BIDIR サービス設定ファイルを生成できること。
    // [状態] - FIN_ACK の待機を 200 [ms] とし、定周期のヘルス チェックを無効にした TCP_BIDIR サービスの設定を用意する。
    ASSERT_FALSE(config_path.empty());
    cplat_socket listen_sock = CPLAT_INVALID_SOCKET;
    cplat_socket accepted_sock = CPLAT_INVALID_SOCKET;
    cplat_ipv4_endpoint listen_addr = {};
    // [状態確認] - ループバック アドレスを解釈できること。
    ASSERT_EQ(CPLAT_OK, cplat_ipv4_parse("127.0.0.1", &listen_addr.address));
    listen_addr.port = cplat_hton16(port);
    // [状態確認] - 待ち受けのソケットを作成できること。
    ASSERT_EQ(CPLAT_OK, cplat_socket_open(CPLAT_SOCKET_TCP, &listen_sock, nullptr));
    (void)cplat_socket_set_reuse_address(listen_sock, 1, nullptr);
    // [状態確認] - 待ち受けのソケットを bind できること。
    ASSERT_EQ(CPLAT_OK, cplat_socket_bind(listen_sock, &listen_addr, nullptr));
    // [状態確認] - 待ち受けを開始できること。
    // [状態] - 接続を受け付けるが FIN_ACK を返さない相手を、ループバックの実ソケットで用意する。
    ASSERT_EQ(CPLAT_OK, cplat_socket_listen(listen_sock, 1, nullptr));
    char arg0[] = "porter-test";
    char arg1[] = "sender";
    std::string arg2 = config_path;
    char arg3[] = "3";
    char *argv[] = {arg0, arg1, &arg2[0], arg3};
    cplat_pinned_prompt *fake_screen = reinterpret_cast<cplat_pinned_prompt *>(0x2000);
    int peer_received = 0;
    cplat_timespan socket_wait_timeout = {};
    // [状態確認] - cplat_timespan_from_milliseconds() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_timespan_from_milliseconds(10000, &socket_wait_timeout));
    NiceMock<Mock_cplat> mock_cplat;
    ON_CALL(mock_cplat, cplat_pinned_prompt_create(_))
        .WillByDefault(Return(
            fake_screen)); // [状態] - cplat_pinned_prompt_create() から fake_screen を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_pinned_prompt_dispose(_))
        .WillByDefault(Return()); // [状態] - cplat_pinned_prompt_dispose() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_pinned_prompt_printf(_, _, _))
        .WillByDefault(Return(0)); // [状態] - cplat_pinned_prompt_printf() から 0 を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_shutdown_request_register(_, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_shutdown_request_register() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 入力の待機で、接続を受け付けて最初のパケットを受信してから、入力の失敗を返して入力ループを抜ける。
    ON_CALL(mock_cplat, cplat_pinned_prompt_readline_fmt_at(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_pinned_prompt *, cplat_line_buffer *, const char *, int, const char *, va_list) -> int
            {
                cplat_ipv4_endpoint peer_addr = {};
                uint8_t buffer[256];
                size_t received = 0U;

                if (cplat_socket_wait_readable(listen_sock, socket_wait_timeout, nullptr) == CPLAT_OK &&
                    cplat_socket_accept(listen_sock, &peer_addr, &accepted_sock, nullptr) == CPLAT_OK &&
                    cplat_socket_wait_readable(accepted_sock, socket_wait_timeout, nullptr) == CPLAT_OK &&
                    cplat_socket_recv(accepted_sock, buffer, sizeof(buffer), &received, nullptr) == CPLAT_OK)
                {
                    peer_received = received > 0U;
                }
                return CPLAT_ERR_UNKNOWN;
            });

    NiceMock<Mock_porter> mock_porter;
    auto *handle = reinterpret_cast<potr_context *>(0x4000);
    cplat_socket sender = CPLAT_INVALID_SOCKET;

    // Pre-Assert
    // [Pre-Assert手順] - サービス 3 の種別として POTR_TYPE_TCP_BIDIR を返す。
    expectServiceType(mock_porter, 3, POTR_TYPE_TCP_BIDIR, 1);
    // [Pre-Assert手順] - 送信者を開くときに待ち受け先へ接続し、1 バイト送信してハンドルを渡す。
    expectSenderOpen(mock_porter, listen_addr, sender, handle);
    // [Pre-Assert手順] - 終了時に POTR_ERR_TIMEOUT を返す。
    expectClose(mock_porter, handle, POTR_ERR_TIMEOUT);
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(_, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_pinned_prompt_printf() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(fake_screen, CPLAT_PINNED_PROMPT_CHANNEL_STDERR,
                                                       HasSubstr("サービス 3 の終了処理が失敗しました")))
        .Times(1); // [Pre-Assert確認_異常系] - 標準エラー出力のチャネルへ終了処理の失敗の警告を 1 回表示すること。

    // Act
    int exit_code = __real_main(4, argv); // [手順] - 位置引数 3 個で main() を実行する。

    // Assert
    // [確認_異常系] - 終了処理の前に、送信者からパケットを受信して接続済みになっていたこと。
    EXPECT_EQ(1, peer_received);
    EXPECT_EQ(EXIT_SUCCESS, exit_code); // [確認_異常系] - 終了処理の失敗では終了コードを変えないこと。

    // Cleanup
    if (sender != CPLAT_INVALID_SOCKET)
    {
        cplat_socket_close(sender);
    }
    if (accepted_sock != CPLAT_INVALID_SOCKET)
    {
        cplat_socket_close(accepted_sock);
    }
    cplat_socket_close(listen_sock);
}

// --help 表示で API 戻り値失敗・fflush 失敗・ferror 検出のいずれでも EXIT_FAILURE と診断を返すことの確認 (P-036)
TEST(porterTestOutputTest, help_returns_exit_failure_when_print_or_stream_fails)
{
    // Arrange
    char arg0[] = "porter-test";
    char arg1[] = "--help";
    char *argv[] = {arg0, arg1};

    {
        // Arrange
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_stdio> mock_stdio; // [状態] - print_usage API がエラーを返す条件を用意する。

        // Pre-Assert
        // [Pre-Assert確認_異常系] - cplat_argparser_print_usage() が 1 回呼ばれること。
        // [Pre-Assert手順] - CPLAT_ERR_UNKNOWN を返す。
        EXPECT_CALL(mock_cplat, cplat_argparser_print_usage(stdout)).WillOnce(Return(CPLAT_ERR_UNKNOWN));

        // Act
        testing::internal::CaptureStderr();
        int exit_code = __real_main(2, argv); // [手順] - API 失敗時の --help 経路を実行する。
        std::string errors = testing::internal::GetCapturedStderr();

        // Assert
        EXPECT_EQ(EXIT_FAILURE, exit_code); // [確認_異常系] - API 失敗で EXIT_FAILURE を返すこと。
        // [確認_異常系] - 標準エラー出力へ使い方を出力できなかった診断を出すこと。
        EXPECT_NE(std::string::npos, errors.find("使い方を標準出力へ書き込めませんでした"));
    }

    {
        // Arrange
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_stdio> mock_stdio; // [状態] - fflush(stdout) が失敗する条件を用意する。

        // Pre-Assert
        // [Pre-Assert確認_異常系] - print_usage() が CPLAT_OK を返してもフラッシュ検査へ進むこと。
        // [Pre-Assert手順] - CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_argparser_print_usage(stdout)).WillOnce(Return(CPLAT_OK));
        // [Pre-Assert確認_異常系] - fflush(stdout) が呼ばれること。
        // [Pre-Assert手順] - EOF を返す。
        EXPECT_CALL(mock_stdio, fflush(_, _, _, stdout)).WillOnce(Return(EOF));

        // Act
        testing::internal::CaptureStderr();
        int exit_code = __real_main(2, argv); // [手順] - フラッシュ失敗時の --help 経路を実行する。
        std::string errors = testing::internal::GetCapturedStderr();

        // Assert
        EXPECT_EQ(EXIT_FAILURE, exit_code); // [確認_異常系] - fflush(stdout) 失敗で EXIT_FAILURE を返すこと。
        // [確認_異常系] - 標準エラー出力へ使い方を出力できなかった診断を出すこと。
        EXPECT_NE(std::string::npos, errors.find("使い方を標準出力へ書き込めませんでした"));
    }

    {
        // Arrange
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_stdio> mock_stdio; // [状態] - ferror(stdout) が非 0 になる条件を用意する。

        // Pre-Assert
        // [Pre-Assert確認_異常系] - print_usage() の成功後にストリーム検査へ進むこと。
        // [Pre-Assert手順] - CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_argparser_print_usage(stdout)).WillOnce(Return(CPLAT_OK));
        // [Pre-Assert確認_異常系] - fflush(stdout) が 0 を返しても ferror(stdout) 検査へ進むこと。
        // [Pre-Assert手順] - 0 を返す。
        EXPECT_CALL(mock_stdio, fflush(_, _, _, stdout)).WillOnce(Return(0));
        // [Pre-Assert確認_異常系] - ferror(stdout) が呼ばれること。
        // [Pre-Assert手順] - ストリーム エラーを示す 1 を返す。
        EXPECT_CALL(mock_stdio, ferror(_, _, _, stdout)).WillOnce(Return(1));

        // Act
        testing::internal::CaptureStderr();
        int exit_code = __real_main(2, argv); // [手順] - ストリーム エラー検出時の --help 経路を実行する。
        std::string errors = testing::internal::GetCapturedStderr();

        // Assert
        EXPECT_EQ(EXIT_FAILURE, exit_code); // [確認_異常系] - ferror(stdout) 検出で EXIT_FAILURE を返すこと。
        // [確認_異常系] - 標準エラー出力へ使い方を出力できなかった診断を出すこと。
        EXPECT_NE(std::string::npos, errors.find("使い方を標準出力へ書き込めませんでした"));
    }

    // Cleanup
}

// --help 表示と標準出力の検査が成功した場合に EXIT_SUCCESS を返し、診断を出さないことの確認 (P-036)
TEST(porterTestOutputTest, help_returns_exit_success_when_print_succeeds)
{
    // Arrange
    // [状態] - --help を指定する引数を用意する。
    NiceMock<Mock_cplat> mock_cplat;
    char arg0[] = "porter-test";
    char arg1[] = "--help";
    char *argv[] = {arg0, arg1};

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_argparser_print_usage() が標準出力を指定して 1 回呼ばれること。
    // [Pre-Assert手順] - CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_argparser_print_usage(stdout)).WillOnce(Return(CPLAT_OK));

    // Act
    testing::internal::CaptureStderr();
    int exit_code = __real_main(2, argv); // [手順] - --help 経路を実行する。
    std::string errors = testing::internal::GetCapturedStderr();

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, exit_code); // [確認_正常系] - EXIT_SUCCESS を返すこと。
    // [確認_正常系] - 標準エラー出力へ診断を出さないこと。
    EXPECT_EQ(std::string::npos, errors.find("使い方を標準出力へ書き込めませんでした"));
}

// 位置引数を指定しない場合に、起動時の open を実行せず、対話コンソールへ進むことの確認
TEST(porterTestOutputTest, main_enters_console_without_positional_arguments)
{
    // Arrange
    char arg0[] = "porter-test";
    char *argv[] = {arg0}; // [状態] - 位置引数を指定しない引数を用意する。
    cplat_pinned_prompt *fake_screen = reinterpret_cast<cplat_pinned_prompt *>(0x2000);
    NiceMock<Mock_cplat> mock_cplat;
    ON_CALL(mock_cplat, cplat_pinned_prompt_create(_))
        .WillByDefault(Return(
            fake_screen)); // [状態] - cplat_pinned_prompt_create() から fake_screen を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_pinned_prompt_dispose(_))
        .WillByDefault(Return()); // [状態] - cplat_pinned_prompt_dispose() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_pinned_prompt_printf(_, _, _))
        .WillByDefault(Return(0)); // [状態] - cplat_pinned_prompt_printf() から 0 を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_shutdown_request_register(_, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_shutdown_request_register() から CPLAT_OK を返すように既定動作を設定する。

    // Pre-Assert
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(_, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_pinned_prompt_printf() が任意の回数呼び出されること。
    // [Pre-Assert確認_正常系] - 標準出力のチャネルへ、open コマンドの案内を 1 回表示すること。(起動時の open を実行しないことの確認)
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(fake_screen, CPLAT_PINNED_PROMPT_CHANNEL_STDOUT,
                                                       HasSubstr("open <role> <config_path> <service_id>")))
        .Times(1);
    // [Pre-Assert確認_正常系] - 入力の待機の cplat_pinned_prompt_readline_fmt() が 1 回呼び出されること。(対話コンソールへ進むことの確認)
    // [Pre-Assert手順] - cplat_pinned_prompt_readline_fmt() から CPLAT_ERR_UNKNOWN を返して、入力ループを抜ける。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_readline_fmt_at(_, _, _, _, _, _)).WillOnce(Return(CPLAT_ERR_UNKNOWN));

    // Act
    int exit_code = __real_main(1, argv); // [手順] - 位置引数を指定せずに main() を実行する。

    // Assert
    EXPECT_EQ(EXIT_SUCCESS, exit_code); // [確認_正常系] - main() の戻り値が EXIT_SUCCESS であること。
}

// --recv-delay-ms の範囲の外の値と、整数でない service_id を、引数解析の誤りとして EXIT_FAILURE で終了することの確認
TEST(porterTestOutputTest, main_rejects_recv_delay_out_of_range_and_non_integer_service_id)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    char arg0[] = "porter-test";
    char delay_name[] = "--recv-delay-ms";
    char delay_below[] = "-1";
    char delay_above[] = "600001";
    char role[] = "sender";
    char config_path[] = "porter.conf";
    char service_id_text[] = "12x";
    // [状態] - --recv-delay-ms に下限より小さい -1 と上限より大きい 600001 を指定する引数を用意する。
    char *delay_below_argv[] = {arg0, delay_name, delay_below};
    char *delay_above_argv[] = {arg0, delay_name, delay_above};
    // [状態] - 位置引数 service_id に、整数として解釈できない "12x" を指定する引数を用意する。
    char *service_id_argv[] = {arg0, role, config_path, service_id_text};

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 対話の画面を作成する cplat_pinned_prompt_create() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_create(_)).Times(0);

    // Act
    testing::internal::CaptureStderr();
    int delay_below_exit =
        __real_main(3, delay_below_argv); // [手順] - --recv-delay-ms -1 を指定して main() を実行する。
    std::string delay_below_errors = testing::internal::GetCapturedStderr();
    testing::internal::CaptureStderr();
    // [手順] - --recv-delay-ms 600001 を指定して main() を実行する。
    int delay_above_exit = __real_main(3, delay_above_argv);
    std::string delay_above_errors = testing::internal::GetCapturedStderr();
    testing::internal::CaptureStderr();
    // [手順] - service_id に "12x" を指定して main() を実行する。
    int service_id_exit = __real_main(4, service_id_argv);
    std::string service_id_errors = testing::internal::GetCapturedStderr();

    // Assert
    EXPECT_EQ(EXIT_FAILURE,
              delay_below_exit); // [確認_異常系] - --recv-delay-ms -1 の main() の戻り値が EXIT_FAILURE であること。
    // [確認_異常系] - 標準エラー出力が "error: value of '--recv-delay-ms' must be between 0 and 600000" を含む文字列であること。
    EXPECT_THAT(delay_below_errors, HasSubstr("error: value of '--recv-delay-ms' must be between 0 and 600000"));
    // [確認_異常系] - --recv-delay-ms 600001 の main() の戻り値が EXIT_FAILURE であること。
    EXPECT_EQ(EXIT_FAILURE, delay_above_exit);
    // [確認_異常系] - 標準エラー出力が "error: value of '--recv-delay-ms' must be between 0 and 600000" を含む文字列であること。
    EXPECT_THAT(delay_above_errors, HasSubstr("error: value of '--recv-delay-ms' must be between 0 and 600000"));
    EXPECT_EQ(EXIT_FAILURE,
              service_id_exit); // [確認_異常系] - service_id が "12x" の main() の戻り値が EXIT_FAILURE であること。
    // [確認_異常系] - 標準エラー出力が "error: value of 'service_id' must be an integer" を含む文字列であること。
    EXPECT_THAT(service_id_errors, HasSubstr("error: value of 'service_id' must be an integer"));
}

// 全経路の状態を、指定した順のカンマ区切りへまとめることの確認
TEST(porterTestOutputTest, format_path_states_joins_all_paths_in_order)
{
    // Arrange
    // [状態] - 8 経路の状態 1, 2, 0, 1, 2, 0, 1, 2 と、結果を受けるバッファーを用意する。
    const int states[POTR_MAX_PATH] = {1, 2, 0, 1, 2, 0, 1, 2};
    char dest[64];

    // Pre-Assert

    // Act
    // [手順] - 8 経路の状態を format_path_states() で連結する。
    int actual = test_format_path_states(dest, sizeof(dest), states);

    // Assert
    EXPECT_EQ(CPLAT_OK, actual);           // [確認_正常系] - test_format_path_states() の戻り値が CPLAT_OK であること。
    EXPECT_STREQ("1,2,0,1,2,0,1,2", dest); // [確認_正常系] - dest が "1,2,0,1,2,0,1,2" であること。
}

// 状態の配列が NULL のとき、全経路を 0 として連結することの確認
TEST(porterTestOutputTest, format_path_states_uses_zero_when_states_are_null)
{
    // Arrange
    // [状態] - 状態の配列を渡さず、初期値が Q のバッファーを用意する。
    char dest[64];
    memset(dest, 'Q', sizeof(dest));

    // Pre-Assert

    // Act
    // [手順] - states に nullptr を指定して format_path_states() を呼び出す。
    int actual = test_format_path_states(dest, sizeof(dest), nullptr);

    // Assert
    EXPECT_EQ(CPLAT_OK, actual);           // [確認_正常系] - test_format_path_states() の戻り値が CPLAT_OK であること。
    EXPECT_STREQ("0,0,0,0,0,0,0,0", dest); // [確認_正常系] - dest が "0,0,0,0,0,0,0,0" であること。
}

// 各経路が int の最小値でも、porter-test の出力先の容量に収まることの確認
TEST(porterTestOutputTest, format_path_states_fits_longest_state_values)
{
    // Arrange
    // [状態] - 8 経路すべてを INT_MIN にし、on_recv と同じ容量の出力先を用意する。
    int states[POTR_MAX_PATH];
    std::string expected;
    const size_t capacity = test_path_states_capacity();
    std::vector<char> dest(capacity + 1U, 'Q');
    for (size_t index = 0U; index < POTR_MAX_PATH; index++)
    {
        states[index] = INT_MIN;
        if (index != 0U)
        {
            expected.push_back(',');
        }
        expected += std::to_string(INT_MIN);
    }

    // Pre-Assert

    // Act
    // [手順] - 最長の状態値を、on_recv と同じ容量で format_path_states() に渡す。
    int actual = test_format_path_states(dest.data(), capacity, states);

    // Assert
    EXPECT_EQ(CPLAT_OK, actual); // [確認_正常系] - test_format_path_states() の戻り値が CPLAT_OK であること。
    // [確認_正常系] - dest.data() が expected.c_str() であること。(8 経路の INT_MIN が出力先に収まったことの確認)
    EXPECT_STREQ(expected.c_str(), dest.data());
    // [確認_正常系] - dest[capacity] が 'Q' であること。(容量の直後を書き換えていないことの確認)
    EXPECT_EQ('Q', dest[capacity]);
}

// 3 回目の書式化が失敗したとき、空文字列と、その結果コードを返すことの確認
TEST(porterTestOutputTest, format_path_states_clears_output_when_third_format_fails)
{
    // Arrange
    // [状態] - 8 経路の状態と、Z で埋めた出力先を用意する。
    NiceMock<Mock_cplat> mock_cplat;
    const int states[POTR_MAX_PATH] = {1, 2, 0, 1, 2, 0, 1, 2};
    char dest[64];
    memset(dest, 'Z', sizeof(dest) - 1U);
    dest[sizeof(dest) - 1U] = '\0';

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_snprintf() が 3 回呼び出されること。
    // [Pre-Assert手順] - cplat_snprintf() から 1 回目と 2 回目は製品 (prod) の処理へ委譲し、3 回目は CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_snprintf(_, _, _))
        .WillOnce(DoDefault())
        .WillOnce(DoDefault())
        .WillOnce(Return(CPLAT_ERR_UNKNOWN));

    // Act
    // [手順] - 3 回目の書式化が失敗する状態で format_path_states() を呼び出す。
    int actual = test_format_path_states(dest, sizeof(dest), states);

    // Assert
    // [確認_異常系] - test_format_path_states() の戻り値が CPLAT_ERR_UNKNOWN であること。
    EXPECT_EQ(CPLAT_ERR_UNKNOWN, actual);
    EXPECT_STREQ("", dest); // [確認_異常系] - dest が空文字列であること。(不完全な一覧を残さないことの確認)
}

// 書式化の失敗を受けた経路イベントが、不完全な一覧ではなく states=? を表示することの確認
TEST(porterTestOutputTest, path_event_shows_question_mark_when_format_fails)
{
    // Arrange
    // [状態] - 8 経路の状態 1, 2, 0, 1, 2, 0, 1, 2 を用意する。
    NiceMock<Mock_cplat> mock_cplat;
    const int states[POTR_MAX_PATH] = {1, 2, 0, 1, 2, 0, 1, 2};

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_snprintf() が 3 回呼び出されること。
    // [Pre-Assert手順] - cplat_snprintf() から 1 回目と 2 回目は製品 (prod) の処理へ委譲し、3 回目は CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_snprintf(_, _, _))
        .WillOnce(DoDefault())
        .WillOnce(DoDefault())
        .WillOnce(Return(CPLAT_ERR_UNKNOWN));
    // [Pre-Assert確認_異常系] - states={ を含む文字列を指定した cplat_pinned_prompt_printf() の呼び出しがないこと。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(_, _, HasSubstr("states={"))).Times(0);
    // [Pre-Assert確認_異常系] - 標準出力のチャネルと、"[サービス 11] path[4] CONNECTED states=?" を含む文字列を指定して cplat_pinned_prompt_printf() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_pinned_prompt_printf() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_pinned_prompt_printf(_, CPLAT_PINNED_PROMPT_CHANNEL_STDOUT,
                                                       HasSubstr("[サービス 11] path[4] CONNECTED states=?")))
        .WillOnce(Return(CPLAT_OK));

    // Act
    // [手順] - 経路 4 の CONNECTED を on_recv() へ渡す。
    test_on_path_state_event(11, POTR_EVENT_PATH_CONNECTED, 4U, states);

    // Assert
    // [確認_異常系] - Pre-Assert の通り、不完全な一覧を出さず states=? を表示すること。
}

// 出力先が NULL のとき、書式化せず引数の誤りを返すことの確認
TEST(porterTestOutputTest, format_path_states_rejects_null_destination)
{
    // Arrange
    // [状態] - 8 経路の状態を用意し、出力先は渡さない。
    const int states[POTR_MAX_PATH] = {1, 2, 0, 1, 2, 0, 1, 2};

    // Pre-Assert

    // Act
    // [手順] - dest に nullptr、容量に 16 を指定して format_path_states() を呼び出す。
    int actual = test_format_path_states(nullptr, 16U, states);

    // Assert
    // [確認_異常系] - test_format_path_states() の戻り値が CPLAT_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(CPLAT_ERR_INVALID_ARGUMENT, actual);
}

// 容量が 0 のとき、出力先を書き換えず引数の誤りを返すことの確認
TEST(porterTestOutputTest, format_path_states_rejects_zero_capacity)
{
    // Arrange
    // [状態] - 先頭が A の出力先と、8 経路の状態を用意する。
    const int states[POTR_MAX_PATH] = {1, 2, 0, 1, 2, 0, 1, 2};
    char dest[4] = {'A', 'B', 'C', 'D'};

    // Pre-Assert

    // Act
    // [手順] - 容量に 0 を指定して format_path_states() を呼び出す。
    int actual = test_format_path_states(dest, 0U, states);

    // Assert
    // [確認_異常系] - test_format_path_states() の戻り値が CPLAT_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(CPLAT_ERR_INVALID_ARGUMENT, actual);
    EXPECT_EQ('A', dest[0]); // [確認_異常系] - dest[0] が A であること。(容量 0 では出力先を書き換えないことの確認)
}

// 出力先の容量が全経路の連結に足りないとき、空文字列と容量不足を返すことの確認
TEST(porterTestOutputTest, format_path_states_clears_output_when_capacity_is_insufficient)
{
    // Arrange
    // [状態] - 8 経路の状態と、Q で埋めた 8 byte の出力先を用意する。1 経路目の "1" だけが収まる容量 2 を使う。
    const int states[POTR_MAX_PATH] = {1, 2, 0, 1, 2, 0, 1, 2};
    char dest[8];
    memset(dest, 'Q', sizeof(dest));

    // Pre-Assert

    // Act
    // [手順] - 容量 2 で format_path_states() を呼び出す。
    int actual = test_format_path_states(dest, 2U, states);

    // Assert
    // [確認_異常系] - test_format_path_states() の戻り値が CPLAT_ERR_BUFFER_TOO_SMALL であること。
    EXPECT_EQ(CPLAT_ERR_BUFFER_TOO_SMALL, actual);
    EXPECT_STREQ("", dest); // [確認_異常系] - dest が空文字列であること。(途中までの連結を残さないことの確認)
}

// 経路の接続と切断の表示が、全経路の状態を順番どおりに含むことの確認
TEST(porterTestOutputTest, path_event_shows_all_states_in_order)
{
    // Arrange
    // [状態] - 8 経路の状態 1, 2, 0, 1, 2, 0, 1, 2 を用意する。
    NiceMock<Mock_cplat> mock_cplat;
    const int states[POTR_MAX_PATH] = {1, 2, 0, 1, 2, 0, 1, 2};

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 標準出力のチャネルと、"[サービス 9] path[2] CONNECTED states={1,2,0,1,2,0,1,2}" を含む文字列を指定して cplat_pinned_prompt_printf() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_pinned_prompt_printf() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat,
                cplat_pinned_prompt_printf(_, CPLAT_PINNED_PROMPT_CHANNEL_STDOUT,
                                           HasSubstr("[サービス 9] path[2] CONNECTED states={1,2,0,1,2,0,1,2}")))
        .WillOnce(Return(CPLAT_OK));
    // [Pre-Assert確認_正常系] - 標準出力のチャネルと、"[サービス 9] path[5] DISCONNECTED states={1,2,0,1,2,0,1,2}" を含む文字列を指定して cplat_pinned_prompt_printf() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_pinned_prompt_printf() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat,
                cplat_pinned_prompt_printf(_, CPLAT_PINNED_PROMPT_CHANNEL_STDOUT,
                                           HasSubstr("[サービス 9] path[5] DISCONNECTED states={1,2,0,1,2,0,1,2}")))
        .WillOnce(Return(CPLAT_OK));

    // Act
    // [手順] - 経路 2 の CONNECTED を on_recv() へ渡す。
    test_on_path_state_event(9, POTR_EVENT_PATH_CONNECTED, 2U, states);
    // [手順] - 経路 5 の DISCONNECTED を on_recv() へ渡す。
    test_on_path_state_event(9, POTR_EVENT_PATH_DISCONNECTED, 5U, states);

    // Assert
    // [確認_正常系] - Pre-Assert の通り、接続と切断の両方で全経路の状態を順番どおりに表示すること。
}
