#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <mock_stdio.h>
#include <cplat/crt/path.h>
#include <cplat/crt/stdio.h>
#include <porter/porter_result.h>
#include <wrapmain.h>
#include <string>
#include <vector>
#include "porter-test.inject.h"

using namespace testing;

// トレーサーを取得できない間は開始処理を行わず、次回の呼び出しで開始を再試行することの確認
TEST(porterTestOutputTracerTest, retries_start_after_tracer_get_returns_null)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    NiceMock<Mock_stdio> mock_stdio;
    cplat_tracer *const tracer = reinterpret_cast<cplat_tracer *>(1);
    cplat_tracer_hook_entry *const hook_entry = reinterpret_cast<cplat_tracer_hook_entry *>(1);
    test_reset_tracer_started();
    test_reset_tracer_screen();
    // [状態] - 開始前の状態と、2 回目に取得するトレーサーを用意する。

    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_異常系] - 最初の potr_tracer_get() が NULL を返すこと。
    // [Pre-Assert手順] - 1 回目の取得で NULL を返す。
    EXPECT_CALL(mock_porter, potr_tracer_get()).WillOnce(Return(nullptr));
    // [Pre-Assert確認_異常系] - NULL の診断を標準エラー出力へ 1 回表示すること。
    // [Pre-Assert手順] - 診断出力を成功として返す。
    EXPECT_CALL(mock_stdio, fprintf(_, _, _, stderr, HasSubstr("トレースの表示を開始できませんでした。")))
        .WillOnce(Return(0));
    // [Pre-Assert確認_正常系] - 次の potr_tracer_get() がトレーサーを返すこと。
    // [Pre-Assert手順] - 2 回目の取得で共有ハンドルを返す。
    EXPECT_CALL(mock_porter, potr_tracer_get()).WillOnce(Return(tracer));
    // [Pre-Assert確認_正常系] - トレーサー取得後に hook を 1 回設定すること。
    // [Pre-Assert手順] - 有効な hook entry を返す。
    EXPECT_CALL(mock_cplat, cplat_tracer_set_hook(tracer, _, _)).WillOnce(Return(hook_entry));
    // [Pre-Assert確認_正常系] - hook の設定後にトレーサーを 1 回開始すること。
    // [Pre-Assert手順] - 開始を成功として返す。
    EXPECT_CALL(mock_cplat, cplat_tracer_start(tracer)).WillOnce(Return(CPLAT_OK));

    // Act
    test_ensure_tracer_started();
    // [手順] - トレーサーの取得が NULL になる最初の開始を試す。

    // Assert
    EXPECT_EQ(0, test_get_tracer_started()); // [確認_異常系] - NULL では開始済みの印を設定しないこと。

    // Act_2
    test_ensure_tracer_started();
    // [手順_2] - 後続の呼び出しで取得と開始を再試行する。

    // Assert_2
    EXPECT_EQ(1, test_get_tracer_started()); // [確認_正常系] - 2 回目に取得と開始が成功すると開始済みにすること。

    // Cleanup
    test_reset_tracer_started();
    test_reset_tracer_screen();
}

namespace
{
void configurePrompt(Mock_cplat &mock, cplat_pinned_prompt *screen, size_t &limit)
{
    ON_CALL(mock, cplat_pinned_prompt_create(_))
        .WillByDefault(
            [screen, &limit](const cplat_pinned_prompt_options *options)
            {
                limit = options == nullptr ? 0U : options->input.input_max_size;
                return screen;
            });
    ON_CALL(mock, cplat_pinned_prompt_dispose(_)).WillByDefault(Return());
    ON_CALL(mock, cplat_shutdown_request_register(_, _)).WillByDefault(Return(CPLAT_OK));
    ON_CALL(mock, cplat_pinned_prompt_printf(_, _, _)).WillByDefault(Return(0));
}

struct SendRecord
{
    size_t count = 0U;
    size_t size = 0U;

    void configure(Mock_porter &mock_porter)
    {
        ON_CALL(mock_porter, potr_service_get_type(_, _, _))
            .WillByDefault(DoAll(SetArgPointee<2>(POTR_TYPE_UNICAST), Return(POTR_OK)));
        ON_CALL(mock_porter, potr_service_open_from_config(_, _, _, _, _, _, _, _, _, _))
            .WillByDefault(DoAll(SetArgPointee<9>(nullptr), Return(POTR_OK)));
        ON_CALL(mock_porter, potr_service_close(_)).WillByDefault(Return(POTR_OK));
        ON_CALL(mock_porter, potr_service_send(_, _, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, potr_peer_id, const void *, size_t bytes, int, potr_send_results *)
                {
                    ++count;
                    size = bytes;
                    return POTR_OK;
                });
    }
};
} // namespace

// send の本文だけで最大送信サイズを判定し、超過した本文を送信しないことの確認
TEST(porterTestOutputTracerTest, send_checks_payload_size_after_parsing)
{
    // Arrange
    SendRecord sent;
    NiceMock<Mock_porter> mock_porter;
    sent.configure(mock_porter);
    char config[] = "sender.json";
    char arg0[] = "porter-test";
    char arg1[] = "sender";
    char arg3[] = "2";
    char *argv[] = {arg0, arg1, config, arg3};
    std::vector<char> path(PLATFORM_LONG_PATH_UTF8_SIZE, '\0');
    FILE *input = cplat_fopen_temp("pto", "w+b", path.data(), path.size(), nullptr);
    ASSERT_NE(nullptr, input); // [状態確認] - 入力用ファイルを開けること。
    const std::string commands = "send --compress " + std::string(65535U, 'a') + "  \n" +
                                 "send " + std::string(65536U, 'b') + "\n";
    // [状態確認] - 上限と上限超過のコマンドを順に書き込めること。
    ASSERT_EQ(commands.size(), fwrite(commands.data(), 1U, commands.size(), input));
    rewind(input);
    size_t limit = 0U;
    auto *screen = reinterpret_cast<cplat_pinned_prompt *>(0x2000);
    NiceMock<Mock_cplat> mock;
    configurePrompt(mock, screen, limit);
    // [状態] - プロンプトに指定された上限で入力ファイルを 1 行ずつ読む。
    ON_CALL(mock, cplat_pinned_prompt_readline_fmt_at(_, _, _, _, _, _)).WillByDefault(
        [&](cplat_pinned_prompt *, cplat_line_buffer *line, const char *, int, const char *, va_list)
        {
            return cplat_line_buffer_read(line, input, limit, nullptr);
        });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 入力の終了時にサービスを閉じること。
    EXPECT_CALL(mock_porter, potr_service_close(_)).Times(1);
    EXPECT_CALL(mock, cplat_pinned_prompt_printf(_, _, _)).Times(AnyNumber()); // [Pre-Assert確認_正常系] - 通常の表示を許可する。
    // [Pre-Assert確認_正常系] - 上限の本文の送信が完了すること。
    EXPECT_CALL(mock, cplat_pinned_prompt_printf(screen, CPLAT_PINNED_PROMPT_CHANNEL_STDOUT,
                                                 HasSubstr("送信完了。"))).Times(1);
    // [Pre-Assert確認_異常系] - 超過した本文の長さと上限を表示すること。
    EXPECT_CALL(mock, cplat_pinned_prompt_printf(screen, CPLAT_PINNED_PROMPT_CHANNEL_STDERR,
                                                 HasSubstr("65536 バイト) が最大送信サイズ (65535 バイト)"))).Times(1);

    // Act
    int result = __real_main(4, argv); // [手順] - 送信者として対話入力を処理する。

    // Assert
    EXPECT_EQ(1U, sent.count); // [確認_異常系] - 超過した本文は送信せず、送信は 1 回だけであること。
    EXPECT_EQ(65535U, sent.size); // [確認_正常系] - コマンドと空白を除いた本文を送信すること。
    EXPECT_EQ(65535U + 1024U, limit); // [確認_正常系] - 入力上限にコマンドの余裕を含めること。
    EXPECT_EQ(EXIT_SUCCESS, result); // [確認_正常系] - 入力終了で正常終了すること。

    // Cleanup
    fclose(input);
    (void)cplat_remove(path.data(), nullptr); // 後始末のため、戻り値は明示的に破棄する。
}

// burst の件数とバイト数を範囲付きで変換し、範囲の外の値と数値として解釈できない値を送信せずにエラーにすることの確認
TEST(porterTestOutputTracerTest, burst_accepts_only_count_and_bytes_within_range)
{
    // Arrange
    SendRecord sent;
    NiceMock<Mock_porter> mock_porter;
    sent.configure(mock_porter);
    char config[] = "sender.json";
    char arg0[] = "porter-test";
    char arg1[] = "sender";
    char arg3[] = "2";
    char *argv[] = {arg0, arg1, config, arg3};
    std::vector<char> path(PLATFORM_LONG_PATH_UTF8_SIZE, '\0');
    FILE *input = cplat_fopen_temp("ptb", "w+b", path.data(), path.size(), nullptr);
    ASSERT_NE(nullptr, input); // [状態確認] - 入力用ファイルを開けること。
    // [状態] - 件数が下限より小さい値、下限、上限、上限より大きい値、負の数、数値の後に文字が続く値の順に指定する。
    // [状態] - 続けて、バイト数が上限、上限より大きい値、下限より小さい値のコマンドと、区切りに \v と \f を使うコマンドを指定する。
    const std::string commands = std::string("burst 0 64\n") + "burst 1 64\n" + "burst 1000000 64\n" +
                                 "burst 1000001 64\n" + "burst -1 64\n" + "burst 12x 64\n" + "burst 1 65535\n" +
                                 "burst 1 65536\n" + "burst 1 1\n" + "burst\v1\f64\n";
    // [状態確認] - コマンドを順に書き込めること。
    ASSERT_EQ(commands.size(), fwrite(commands.data(), 1U, commands.size(), input));
    rewind(input);
    size_t limit = 0U;
    auto *screen = reinterpret_cast<cplat_pinned_prompt *>(0x2000);
    NiceMock<Mock_cplat> mock;
    // [状態] - cplat_pinned_prompt_create() で入力の上限を記録し、screen を返すように既定動作を設定する。
    ON_CALL(mock, cplat_pinned_prompt_create(_))
        .WillByDefault(
            [&](const cplat_pinned_prompt_options *options)
            {
                limit = options == nullptr ? 0U : options->input.input_max_size;
                return screen;
            });
    // [状態] - cplat_pinned_prompt_dispose() から戻るように既定動作を設定する。
    ON_CALL(mock, cplat_pinned_prompt_dispose(_)).WillByDefault(Return());
    // [状態] - cplat_shutdown_request_register() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock, cplat_shutdown_request_register(_, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_pinned_prompt_printf() から 0 を返すように既定動作を設定する。
    ON_CALL(mock, cplat_pinned_prompt_printf(_, _, _)).WillByDefault(Return(0));
    // [状態] - プロンプトに指定された上限で入力ファイルを 1 行ずつ読む。
    ON_CALL(mock, cplat_pinned_prompt_readline_fmt_at(_, _, _, _, _, _))
        .WillByDefault([&](cplat_pinned_prompt *, cplat_line_buffer *line, const char *, int, const char *, va_list)
                       { return cplat_line_buffer_read(line, input, limit, nullptr); });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 入力の終了時にサービスを閉じること。
    // [Pre-Assert手順] - potr_service_close() から POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_service_close(_)).WillOnce(Return(POTR_OK));
    EXPECT_CALL(mock, cplat_pinned_prompt_printf(_, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - 通常の表示を許可する。
    // [Pre-Assert確認_正常系] - 範囲の中の件数とバイト数の 4 個のコマンドで、送信の開始を表示すること。
    EXPECT_CALL(mock,
                cplat_pinned_prompt_printf(screen, CPLAT_PINNED_PROMPT_CHANNEL_STDOUT, HasSubstr("burst 送信中:")))
        .Times(4);
    // [Pre-Assert確認_異常系] - 件数が 0、1000001、-1、12x の 4 個のコマンドで、件数のエラーを表示すること。
    EXPECT_CALL(mock, cplat_pinned_prompt_printf(screen, CPLAT_PINNED_PROMPT_CHANNEL_STDERR,
                                                 HasSubstr("count は 1 から 1000000 の整数で指定してください。")))
        .Times(4);
    // [Pre-Assert確認_異常系] - バイト数が 65536 と 1 の 2 個のコマンドで、バイト数のエラーを表示すること。
    EXPECT_CALL(mock, cplat_pinned_prompt_printf(screen, CPLAT_PINNED_PROMPT_CHANNEL_STDERR, HasSubstr("bytes は")))
        .Times(2);

    // Act
    int result = __real_main(4, argv); // [手順] - 送信者として対話入力を処理する。

    // Assert
    // [確認_正常系] - 送信の回数が、受け付けた 4 個のコマンドの件数の合計 (1 + 1000000 + 1 + 1) であること。
    EXPECT_EQ(1000003U, sent.count);
    EXPECT_EQ(64U, sent.size);   // [確認_正常系] - 最後に受け付けたコマンドのバイト数で送信すること。
    EXPECT_EQ(EXIT_SUCCESS, result);  // [確認_正常系] - 入力終了で正常終了すること。

    // Cleanup
    fclose(input);
    (void)cplat_remove(path.data(), nullptr); // 後始末のため、戻り値は明示的に破棄する。
}
