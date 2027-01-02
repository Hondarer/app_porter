#ifndef PORTER_TEST_LONG_TEMP_DIR_H
#define PORTER_TEST_LONG_TEMP_DIR_H

#include <cplat/base/platform.h>
#include <cplat/crt/path.h>
#include <cplat/crt/stdio.h>
#include <cplat/crt/sys/stat.h>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

/**
 * 一時ディレクトリの配下に、長いパスの作業用のディレクトリを作る。
 * デストラクターで、作ったディレクトリを削除する。中のファイルは、作った側が先に削除する。
 *
 * 一時ディレクトリのパスの長さによらず、作るディレクトリのパスは ADDED_MIN_LEN 文字を超える。
 * Windows の従来の上限 (MAX_PATH の 260 文字) と、cplat が OS の関数を呼ばずに TMP を使う長さ (262 文字) の
 * どちらも超える。
 */
class PorterLongTempDir
{
  public:
    PorterLongTempDir()
    {
        std::vector<char> path(PLATFORM_LONG_PATH_UTF8_SIZE, '\0');
        FILE *reserved = cplat_fopen_temp("ptl", "wb", path.data(), path.size(), nullptr);

        if (reserved == nullptr)
        {
            return;
        }

        /* 重ならない名前を得るために作ったファイルを消し、同じ名前のディレクトリを作る。 */
        std::string dir = path.data();
        const int closed = cplat_fclose(reserved, nullptr);
        const int removed = cplat_remove(dir.c_str(), nullptr);
        if (closed != 0 || removed != 0 || !create(dir))
        {
            return;
        }

        const size_t target_len = dir.size() + ADDED_MIN_LEN;
        while (dir.size() < target_len)
        {
            dir += PLATFORM_PATH_SEP + std::string(NAME_LEN, 'd');
            if (!create(dir))
            {
                return;
            }
        }

        dir_ = dir;
    }

    ~PorterLongTempDir()
    {
        for (auto it = created_.rbegin(); it != created_.rend(); ++it)
        {
            (void)cplat_rmdir(it->c_str(), nullptr); // 後始末のため、戻り値は明示的に破棄する。
        }
    }

    PorterLongTempDir(const PorterLongTempDir &) = delete;
    PorterLongTempDir &operator=(const PorterLongTempDir &) = delete;

    /** 作ったディレクトリのパス (末尾の区切りを含まない)。作れなかった場合は空文字列。 */
    const std::string &dir() const
    {
        return dir_;
    }

  private:
    /** 一時ディレクトリの配下へ加える長さの下限 [文字]。 */
    static constexpr size_t ADDED_MIN_LEN = 300U;

    /** 加える階層 1 つの名前の長さ [文字]。 */
    static constexpr size_t NAME_LEN = 50U;

    bool create(const std::string &dir)
    {
        if (cplat_mkdir(dir.c_str(), nullptr) != 0)
        {
            return false;
        }

        created_.push_back(dir);

        return true;
    }

    std::vector<std::string> created_;
    std::string dir_;
};

#endif /* PORTER_TEST_LONG_TEMP_DIR_H */
