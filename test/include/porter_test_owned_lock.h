#ifndef PORTER_TEST_OWNED_LOCK_H
#define PORTER_TEST_OWNED_LOCK_H

#include <mock_cplat.h>

/*
 * 製品では常に生成済みの排他を、単体テストのコンテキストへ用意する。
 * 実物を作って *slot へ設定し、有効範囲の終わりで破棄する。モックの呼び出しの回数には数えない。
 */
class porter_test_owned_lock
{
  public:
    explicit porter_test_owned_lock(cplat_local_lock **slot) : slot_{slot}
    {
        EXPECT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(slot_));
    }

    porter_test_owned_lock(const porter_test_owned_lock &) = delete;
    porter_test_owned_lock &operator=(const porter_test_owned_lock &) = delete;

    ~porter_test_owned_lock()
    {
        delegate_real_cplat_local_lock_dispose(*slot_);
        *slot_ = nullptr;
    }

  private:
    cplat_local_lock **slot_;
};

#endif /* PORTER_TEST_OWNED_LOCK_H */
