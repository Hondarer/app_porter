#ifndef PORTER_CHILD_PROCESS_TEST_H
#define PORTER_CHILD_PROCESS_TEST_H

#include <gtest/gtest.h>
#include <testfw.h>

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

#endif /* PORTER_CHILD_PROCESS_TEST_H */
