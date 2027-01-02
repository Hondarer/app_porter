#ifndef PORTER_CHILD_PROCESS_TEST_H
#define PORTER_CHILD_PROCESS_TEST_H

#include <gtest/gtest.h>
#include <testfw.h>

#include <cstddef>
#include <string>

/**
 * 子プロセスの出力に pattern が現れるまで待つ。
 *
 * 待機そのものは tryWaitForOutput() に委ねる。
 * 期限切れのときは、待ったパターン、期限、子プロセスの標準出力と標準エラーを失敗のメッセージに含めて返す。
 * 子プロセスが起動直後に終了した場合などに、失敗の理由をテストの出力から分かるようにする。
 *
 * @param[in] handle      待機対象の子プロセスのハンドル。
 * @param[in] pattern     待機する文字列 (部分一致)。
 * @param[in] timeout_ms  期限 (ms)。
 * @return  パターンが現れた場合は AssertionSuccess()。期限切れの場合は診断を含む AssertionFailure()。
 */
inline ::testing::AssertionResult waitForChildOutput(AsyncProcessHandle &handle, const std::string &pattern,
                                                     int timeout_ms)
{
    if (tryWaitForOutput(handle, pattern, timeout_ms))
    {
        return ::testing::AssertionSuccess();
    }

    return ::testing::AssertionFailure() << "子プロセスの出力に \"" << pattern << "\" が現れませんでした (期限 "
                                         << timeout_ms << " ms)\n"
                                         << "--- 標準出力 ---\n"
                                         << getStdout(handle) << "\n--- 標準エラー ---\n"
                                         << getStderr(handle);
}

/**
 * 子プロセスの出力から、marker の後に続く行の残りを取り出す。
 *
 * @param[in] text    子プロセスの出力。
 * @param[in] marker  探す文字列。
 * @return  最初の marker の後から行末まで (改行を含まない)。marker がない場合は空文字列。
 */
inline std::string restOfLine(const std::string &text, const std::string &marker)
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

#endif /* PORTER_CHILD_PROCESS_TEST_H */
