/**
 *******************************************************************************
 *  @file           groupKeyTest.cc
 *  @brief          番号を付けたグループ鍵の束の単体テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/26
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/security/group_key.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

using namespace testing;

namespace
{

using Secret = std::array<uint8_t, POTR_CRYPTO_KEY_SIZE>;

/** 値 value の繰り返しの鍵です。 */
Secret makeSecret(uint8_t value)
{
    Secret secret;
    secret.fill(value);

    return secret;
}

cplat_monotonic_time at(int64_t sec, int32_t nsec = 0)
{
    cplat_monotonic_time time = {};
    time.tv_sec = sec;
    time.tv_nsec = nsec;

    return time;
}

/** 番号 number の鍵があれば、鍵の 1 バイト目を返し、なければ -1 を返します。 */
int findSecret(potr_internal_group_keys &keys, uint8_t number, cplat_monotonic_time now)
{
    const potr_internal_group_key *key = potr_internal_group_keys_find(&keys, number, now);

    return (key != nullptr) ? key->secret[0] : -1;
}

} // namespace

class groupKeyTest : public Test
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_internal_group_keys keys = {};
};

// 鍵の番号が 1 から 255 を循環し、0 を使わないことの確認
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_F(groupKeyTest, numbers_cycle_without_zero)
{
    // Arrange
    std::vector<int> numbers;
    int rets = 0;

    // Pre-Assert

    // Act
    for (int i = 0; i < 257; i++)
    {
        // [手順] - 送信者の鍵の生成と切り替えを 257 回繰り返す。
        rets += potr_internal_group_keys_generate(&keys);
        potr_internal_group_keys_switch(&keys);
        numbers.push_back(keys.current.number);
    }

    // Assert
    EXPECT_EQ(0, rets); // [確認_正常系] - 生成の戻り値の合計が 0 であること。(すべて POTR_OK であることの確認)
    EXPECT_EQ(1, numbers.front());  // [確認_正常系] - 最初の番号が 1 であること。
    EXPECT_EQ(255, numbers[254]);   // [確認_正常系] - 255 回目の番号が 255 であること。
    EXPECT_EQ(1, numbers[255]);     // [確認_正常系] - 256 回目の番号が 1 に戻ること。
    EXPECT_EQ(2, numbers.back());   // [確認_正常系] - 257 回目の番号が 2 であること。
    EXPECT_EQ(0, keys.next.number); // [確認_正常系] - 切り替えの後に次の鍵を持たないこと。
}

// 送信者の次の鍵の生成ではいまの鍵を変えず、切り替えで次の鍵に替え、乱数の取得の失敗では何も変えないことの確認
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_F(groupKeyTest, sender_generates_next_key_and_switches)
{
    // Arrange
    uint8_t fill = 0x10U;

    // [状態] - cplat_random_bytes() が、呼び出しのたびに 1 ずつ増える値で満たすように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_random_bytes(_, _))
        .WillByDefault(
            [&](void *buffer, size_t size)
            {
                std::memset(buffer, ++fill, size);
                return CPLAT_OK;
            });

    // Pre-Assert

    // Act
    const int first_ret = potr_internal_group_keys_generate(&keys);  // [手順] - 最初の鍵を作る。
    const int second_ret = potr_internal_group_keys_generate(&keys); // [手順] - 次の鍵を作る。
    const potr_internal_group_keys distributing = keys;
    potr_internal_group_keys_switch(&keys); // [手順] - 次の鍵に替える。
    const potr_internal_group_keys switched = keys;

    // [状態] - cplat_random_bytes() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_random_bytes(_, _)).WillByDefault(Return(CPLAT_ERR_UNKNOWN));

    // [手順] - 乱数を取得できない状態で、次の鍵を作る。
    const int failed_ret = potr_internal_group_keys_generate(&keys);

    // Assert
    EXPECT_EQ(POTR_OK, first_ret);                   // [確認_正常系] - first_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, second_ret);                  // [確認_正常系] - second_ret が POTR_OK であること。
    EXPECT_EQ(1, distributing.current.number);       // [確認_正常系] - 配布中のいまの鍵の番号が 1 であること。
    EXPECT_EQ(0x11, distributing.current.secret[0]); // [確認_正常系] - 配布中のいまの鍵が最初の鍵であること。
    EXPECT_EQ(2, distributing.next.number);          // [確認_正常系] - 次の鍵の番号が 2 であること。
    EXPECT_EQ(2, switched.current.number);           // [確認_正常系] - 切り替えの後のいまの鍵の番号が 2 であること。
    EXPECT_EQ(0x12, switched.current.secret[31]);    // [確認_正常系] - 切り替えの後のいまの鍵が 2 番目の鍵であること。
    EXPECT_EQ(0, switched.next.number);              // [確認_正常系] - 切り替えの後に次の鍵を持たないこと。
    EXPECT_EQ(0, switched.next.secret[0]);           // [確認_正常系] - 次の鍵の領域が消去されていること。
    EXPECT_EQ(POTR_ERR_IO, failed_ret);              // [確認_異常系] - failed_ret が POTR_ERR_IO であること。
    EXPECT_EQ(2, keys.current.number);               // [確認_異常系] - 失敗の後もいまの鍵の番号が 2 であること。
    EXPECT_EQ(0, keys.next.number);                  // [確認_異常系] - 失敗の後に次の鍵を持たないこと。
}

// AC-07: 受信者が、切り替えの直後 1 秒の間だけ前の鍵を使え、鍵を替えると認証の失敗の数が 0 に戻ることの確認
// potr-req: id=POTR-SECURITY-FUNC-021; uuid=25aa3765-d6ea-43d6-b536-b2ff78db4211
TEST_F(groupKeyTest, receiver_keeps_previous_key_for_one_second)
{
    // Arrange
    // [状態] - 番号 1 の鍵を時刻 100 秒、番号 2 の鍵を 110 秒に受け取った状態にし、番号 1 の失敗の数を 5 にする。
    const potr_internal_group_key_accept first =
        potr_internal_group_keys_accept(&keys, 1U, makeSecret(0x11U).data(), at(100));
    const potr_internal_group_key_accept second =
        potr_internal_group_keys_accept(&keys, 2U, makeSecret(0x22U).data(), at(110));
    keys.current.auth_failures.count = 5U;

    // Pre-Assert

    // Act
    const int waiting_first = findSecret(keys, 1U, at(120)); // [手順] - 切り替えの前に、両方の番号の鍵を探す。
    const int waiting_second = findSecret(keys, 2U, at(120));
    potr_internal_group_keys_note_authenticated(&keys, 1U, at(120)); // [手順] - 番号 1 の認証の合格を記録する。
    const int current_before = keys.current.number;
    potr_internal_group_keys_note_authenticated(&keys, 2U, at(130)); // [手順] - 番号 2 の認証の合格を記録する。
    const uint64_t failure_count = keys.current.auth_failures.count;

    // [手順] - 切り替えの 0.999999999 秒後と 1 秒後に、番号 1 の鍵を探す。
    const int before_expiry = findSecret(keys, 1U, at(130, 999999999));
    const int after_expiry = findSecret(keys, 1U, at(131));
    potr_internal_group_keys_expire(&keys, at(131)); // [手順] - 期限を過ぎた鍵を消去する。

    // Assert
    EXPECT_EQ(POTR_INTERNAL_GROUP_KEY_ACCEPT_STORED, first);  // [確認_正常系] - 番号 1 を保存したこと。
    EXPECT_EQ(POTR_INTERNAL_GROUP_KEY_ACCEPT_STORED, second); // [確認_正常系] - 番号 2 を保存したこと。
    EXPECT_EQ(0x11, waiting_first);        // [確認_正常系] - 切り替えの前に、番号 1 の鍵を使えること。
    EXPECT_EQ(0x22, waiting_second);       // [確認_正常系] - 切り替えの前に、番号 2 の鍵を使えること。
    EXPECT_EQ(1, current_before);          // [確認_正常系] - いまの鍵での認証では、鍵を替えないこと。
    EXPECT_EQ(2, keys.current.number);     // [確認_正常系] - 次の鍵での認証で、鍵を替えること。
    EXPECT_EQ(0U, failure_count);          // [確認_正常系] - 替えた後の失敗の数が 0 であること。
    EXPECT_EQ(0x11, before_expiry);        // [確認_正常系] - 1 秒が経つ前は、前の鍵を使えること。
    EXPECT_EQ(-1, after_expiry);           // [確認_異常系] - 1 秒が経つと、前の鍵を使えないこと。
    EXPECT_EQ(0, keys.previous.number);    // [確認_正常系] - 前の鍵を消去していること。
    EXPECT_EQ(0, keys.previous.secret[0]); // [確認_正常系] - 前の鍵の値が残っていないこと。
}

// 受信者が、再送された KEY と古い KEY を次の鍵として保存せず、次の鍵のさらに次の鍵を受け取ると先に鍵を替えることの確認
// potr-req: id=POTR-SECURITY-FUNC-021; uuid=25aa3765-d6ea-43d6-b536-b2ff78db4211
TEST_F(groupKeyTest, receiver_classifies_received_keys)
{
    // Arrange
    // [状態] - 番号 4 の鍵をいまの鍵として持つ状態にする。
    // [状態確認] - 番号 4 の鍵を保存したこと。
    ASSERT_EQ(POTR_INTERNAL_GROUP_KEY_ACCEPT_STORED,
              potr_internal_group_keys_accept(&keys, 4U, makeSecret(0x44U).data(), at(100)));

    // Pre-Assert

    // Act
    // [手順] - いまの番号、古い番号、番号を飛ばした鍵、次の番号、次の番号の再送、さらに次の番号の順に受け取る。
    const std::vector<potr_internal_group_key_accept> results = {
        potr_internal_group_keys_accept(&keys, 4U, makeSecret(0x44U).data(), at(101)),
        potr_internal_group_keys_accept(&keys, 3U, makeSecret(0x33U).data(), at(101)),
        potr_internal_group_keys_accept(&keys, 6U, makeSecret(0x66U).data(), at(101)),
        potr_internal_group_keys_accept(&keys, 5U, makeSecret(0x55U).data(), at(102)),
        potr_internal_group_keys_accept(&keys, 5U, makeSecret(0x55U).data(), at(103)),
        potr_internal_group_keys_accept(&keys, 6U, makeSecret(0x66U).data(), at(104))};

    // Assert
    // [確認_正常系] - 扱いが、順に、保存済み、対象外、対象外、保存、保存済み、保存であること。
    EXPECT_EQ(std::vector<potr_internal_group_key_accept>(
                  {POTR_INTERNAL_GROUP_KEY_ACCEPT_KNOWN, POTR_INTERNAL_GROUP_KEY_ACCEPT_STALE,
                   POTR_INTERNAL_GROUP_KEY_ACCEPT_STALE, POTR_INTERNAL_GROUP_KEY_ACCEPT_STORED,
                   POTR_INTERNAL_GROUP_KEY_ACCEPT_KNOWN, POTR_INTERNAL_GROUP_KEY_ACCEPT_STORED}),
              results);
    EXPECT_EQ(5, keys.current.number);  // [確認_正常系] - いまの鍵の番号が 5 であること。
    EXPECT_EQ(6, keys.next.number);     // [確認_正常系] - 次の鍵の番号が 6 であること。
    EXPECT_EQ(4, keys.previous.number); // [確認_正常系] - 前の鍵の番号が 4 であること。
}

// 鍵の確立をやり直す間は鍵を使えず、同じ鍵を受け取り直すと失敗の数を引き継ぎ、別の鍵では 0 から数えることの確認
// potr-req: id=POTR-SECURITY-FUNC-021; uuid=25aa3765-d6ea-43d6-b536-b2ff78db4211
TEST_F(groupKeyTest, resumed_key_keeps_its_failure_count)
{
    // Arrange
    // [状態] - 番号 1 の鍵を持ち、失敗の数が 5 の状態にする。
    // [状態確認] - 番号 1 の鍵を保存したこと。
    ASSERT_EQ(POTR_INTERNAL_GROUP_KEY_ACCEPT_STORED,
              potr_internal_group_keys_accept(&keys, 1U, makeSecret(0x11U).data(), at(100)));
    keys.current.auth_failures.count = 5U;

    // Pre-Assert

    // Act
    const int available_before = potr_internal_group_keys_is_available(&keys);
    potr_internal_group_keys_suspend(&keys); // [手順] - 鍵の確立のやり直しを始める。
    const int available_suspended = potr_internal_group_keys_is_available(&keys);
    const int suspended_secret = findSecret(keys, 1U, at(101));

    // [手順] - 同じ鍵を受け取り直す。
    const potr_internal_group_key_accept same =
        potr_internal_group_keys_accept(&keys, 1U, makeSecret(0x11U).data(), at(102));
    const uint64_t same_count = keys.current.auth_failures.count;
    const int available_after = potr_internal_group_keys_is_available(&keys);
    potr_internal_group_keys_suspend(&keys); // [手順] - もう一度やり直し、同じ番号で値の異なる鍵を受け取る。
    const potr_internal_group_key_accept other =
        potr_internal_group_keys_accept(&keys, 1U, makeSecret(0x77U).data(), at(103));

    // Assert
    EXPECT_EQ(1, available_before);                         // [確認_正常系] - やり直しの前は鍵を使えること。
    EXPECT_EQ(0, available_suspended);                      // [確認_異常系] - やり直しの間は鍵を使えないこと。
    EXPECT_EQ(-1, suspended_secret);                        // [確認_異常系] - やり直しの間は鍵を探せないこと。
    EXPECT_EQ(POTR_INTERNAL_GROUP_KEY_ACCEPT_STORED, same); // [確認_正常系] - 同じ鍵を保存したこと。
    EXPECT_EQ(5U, same_count);                              // [確認_正常系] - 同じ鍵では失敗の数が 5 のままであること。
    EXPECT_EQ(1, available_after);                          // [確認_正常系] - 受け取り直した後は鍵を使えること。
    EXPECT_EQ(POTR_INTERNAL_GROUP_KEY_ACCEPT_STORED, other); // [確認_正常系] - 別の鍵を保存したこと。
    EXPECT_EQ(0U, keys.current.auth_failures.count);         // [確認_正常系] - 別の鍵では失敗の数が 0 であること。
    EXPECT_EQ(0x77, findSecret(keys, 1U, at(104)));          // [確認_正常系] - 別の鍵を使えること。
}

// KEY と KEY_ACK の平文の形式と、番号と予約の検査の確認
// potr-req: id=POTR-SECURITY-FUNC-020; uuid=4d4c5eac-4047-4837-a347-5b8a7d9b7e27
TEST_F(groupKeyTest, payload_is_encoded_and_checked)
{
    // Arrange
    potr_internal_group_key key = {};
    key.number = 0xFEU;
    const Secret secret = makeSecret(0x5AU);
    std::memcpy(key.secret, secret.data(), secret.size());
    std::array<uint8_t, POTR_INTERNAL_KEY_PAYLOAD_SIZE> payload;
    payload.fill(0xFFU);
    std::vector<uint8_t> expected(4U + secret.size(), 0U);
    expected[0] = 0xFEU;
    std::copy(secret.begin(), secret.end(), expected.begin() + 4);
    uint8_t number = 0U;
    uint8_t untouched = 0x99U;

    // Pre-Assert

    // Act
    potr_internal_group_key_encode(&key, payload.data()); // [手順] - 番号 254 の鍵の平文を組み立てる。
    const int decode_ret = potr_internal_group_key_decode_number(payload.data(), &number); // [手順] - 番号を取り出す。
    std::vector<int> rejected;

    for (size_t i = 0U; i < POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE; i++)
    {
        // [手順] - 番号を 0 にした平文と、予約の 3 バイトを 1 つずつ 1 にした平文から、番号を取り出す。
        std::array<uint8_t, POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE> broken = {7U, 0U, 0U, 0U};
        broken[i] = (i == 0U) ? 0U : 1U;
        rejected.push_back(potr_internal_group_key_decode_number(broken.data(), &untouched));
    }

    // Assert
    // [確認_正常系] - 平文が、番号、予約の 3 バイト、鍵の順の 36 バイトであること。
    EXPECT_EQ(expected, std::vector<uint8_t>(payload.begin(), payload.end()));
    EXPECT_EQ(POTR_OK, decode_ret); // [確認_正常系] - decode_ret が POTR_OK であること。
    EXPECT_EQ(0xFEU, number);       // [確認_正常系] - number が 254 であること。

    // [確認_異常系] - 誤った 4 件が、すべて POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(std::vector<int>(4U, POTR_ERR_PROTOCOL), rejected);
    EXPECT_EQ(0x99U, untouched); // [確認_異常系] - 失敗時に格納先を変更しないこと。
}
