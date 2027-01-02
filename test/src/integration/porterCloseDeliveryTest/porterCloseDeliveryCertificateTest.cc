/**
 *******************************************************************************
 *  @file           porterCloseDeliveryCertificateTest.cc
 *  @brief          証明書認証を使う場合の、閉じるときの確認と未達の判断を、実ソケットで確かめる結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/31
 *  @version        1.0.0
 *
 *  証明書認証では、N 対 1 のサーバーが、認証の完了の時点で相手の状態を作ります。\n
 *  事前共有鍵や暗号化なしの場合と違う経路で受信を始めるため、受け取った番号を正しく知らせることを、種別ごとに確かめます。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include "porterCloseDeliveryTest.h"

using namespace testing;

namespace
{

constexpr Route kCertificateMulticast = {"multicast", POTR_TYPE_MULTICAST, 1};
constexpr Route kFromServer = {"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1};

/** 相手を証明書で認証する土台です。 */
class porterCloseDeliveryCertificateTest : public porterCloseDeliveryFixture, public WithParamInterface<Route>
{
  protected:
    // [サブ手順 名前=porterCloseDeliveryCertificateTest.connectCertificate]
    // すべての局を開き、局 1 が接続を通知してから、番号 0 のメッセージを届ける。
    void connectCertificate()
    {
        uses_certificate = 1; // [状態] - 相手を証明書で認証する設定にする。

        // [サブ手順参照 名前=porterCloseDeliveryFixture.openAll]
        // [状態確認] - openAll() で致命的な失敗が発生しないこと。
        ASSERT_NO_FATAL_FAILURE(openAll(GetParam()));

        // [状態確認] - 認証が済み、局 1 が接続の通知を受けること。
        ASSERT_TRUE(wait_for([] { return s_logs[1].connected == 1; }));

        // [状態] - 送る局の側でも認証が済み、番号 0 のメッセージが受け付けられるまで、10 ミリ秒ごとに送る。
        const Clock::time_point started = Clock::now();
        int ret = sendNumber();

        while (ret != POTR_OK && elapsed_since(started) < kWaitMs)
        {
            sleep_ms(10);
            ret = sendNumber();
        }

        ASSERT_EQ(POTR_OK, ret);         // [状態確認] - 送信の戻り値が POTR_OK であること。
        ASSERT_TRUE(waitReceived(1, 1)); // [状態確認] - 局 1 に、番号 0 が届くこと。
    }
    // [サブ手順終了]
};

/** 双方向の種別で、相手が先に閉じる場面を確かめる土台です。 */
class porterCloseDeliveryCertificateFinTest : public porterCloseDeliveryCertificateTest
{
};

} // namespace

// 証明書認証を使う種別で、連続で送ってすぐに閉じても、全件が届いて POTR_OK が返ることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryCertificateTest, everything_is_delivered_when_closed_right_after_sending)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterCloseDeliveryCertificateTest.connectCertificate 回数=PARAM]
    // [状態確認] - connectCertificate() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connectCertificate());

    // Pre-Assert

    // Act
    const int failures = sendNumbers(100);    // [手順] - 100 件を続けて送る。
    const CloseResult closed = closeSender(); // [手順] - すぐに送る局を閉じる。
    const bool received = waitReceived(1, 1); // [手順] - 最後の番号の通知を待つ。

    // Assert
    EXPECT_EQ(0, failures);                      // [確認_正常系 回数=PARAM] - 100 件の送信をすべて受け付けたこと。
    EXPECT_EQ(POTR_OK, closed.ret);              // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。
    EXPECT_TRUE(received);                       // [確認_正常系 回数=PARAM] - 局 1 に、最後の番号が届くこと。
    EXPECT_EQ(allReceived(1), receivedBy(1, 1)); // [確認_正常系 回数=PARAM] - 全件が、欠落も重複もなく届くこと。
}

// 証明書認証を使う種別で、受信側が受け取れない大きさのメッセージが未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryCertificateTest, message_too_large_for_receiver_is_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    receiver_global.max_message_size = 2000U; // [状態] - 局 1 が受け取るメッセージの大きさの上限を 2,000 バイトとする。

    // [サブ手順参照 名前=porterCloseDeliveryCertificateTest.connectCertificate 回数=PARAM]
    // [状態確認] - connectCertificate() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connectCertificate());

    // Pre-Assert

    // Act
    const uint32_t large_number = next_number;
    const int large_ret = sendNumber(kFragmentedSize); // [手順] - 3,000 バイトのメッセージを 1 件送る。
    const int failures = sendNumbers(10);              // [手順] - 1,000 バイトのメッセージを 10 件送る。
    const bool received = waitReceived(1, 1);          // [手順] - 最後の番号が届くまで待つ。
    const CloseResult closed = closeSender();          // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(POTR_OK, large_ret); // [確認_正常系 回数=PARAM] - 大きいメッセージの送信の戻り値が POTR_OK であること。
    EXPECT_EQ(0, failures);        // [確認_正常系 回数=PARAM] - 10 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);         // [確認_正常系 回数=PARAM] - 局 1 に、最後の番号が届くこと。

    // [確認_異常系 回数=PARAM] - 大きいメッセージが、局 1 に届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(large_number)));

    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 閉じるまでの未達だけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr("(unconfirmed=0 undelivered=1 result="));
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryCertificateTest,
                         Values(kUnicast, kCertificateMulticast, kBidir, kFromServer, kToServer), route_name);

// 証明書認証を使う双方向の種別で、受け取り終えた相手が先に閉じると、終了の通知に載った番号から POTR_OK が返ることの確認
// potr-req: id=POTR-SERVICE-FUNC-005; uuid=b556164c-2c90-4636-b4d3-1ba8d1adfd35
TEST_P(porterCloseDeliveryCertificateFinTest, end_notice_confirms_received_data)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterCloseDeliveryCertificateTest.connectCertificate 回数=PARAM]
    // [状態確認] - connectCertificate() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connectCertificate());
    sleep_ms(kReportedMs); // [状態] - 局 1 の範囲の通知が、送る局へ届くまで待つ。

    // [状態] - 局 1 が送る範囲の通知を、これ以降、すべて失わせる。(終了の通知だけで確かめるため)
    set_filter([](const Wire &wire)
               { return wire.is_to_receiver != 0 || (wire.flags & POTR_FLAG_FLOW_CONTROL) == 0U; });

    // Pre-Assert

    // Act
    const int failures = sendNumbers(5); // [手順] - 5 件を送り、最後の番号が届くまで待つ。
    const bool received = waitReceived(1, 1);
    const int receiver_ret = handles.close(1); // [手順] - 局 1 を先に閉じ、送る局が切断を通知するまで待つ。
    const bool finished = wait_for([] { return s_logs[kSender].disconnected > 0; });
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures);                      // [確認_正常系 回数=PARAM] - 5 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);                       // [確認_正常系 回数=PARAM] - 局 1 に、最後の番号が届くこと。
    EXPECT_EQ(allReceived(1), receivedBy(1, 1)); // [確認_正常系 回数=PARAM] - 最初の番号 0 を含む 6 件が順に届くこと。
    EXPECT_EQ(POTR_OK, receiver_ret); // [確認_正常系 回数=PARAM] - 局 1 を閉じる戻り値が POTR_OK であること。
    EXPECT_TRUE(finished);            // [確認_正常系 回数=PARAM] - 送る局が、局 1 の終了による切断を通知すること。
    EXPECT_EQ(POTR_OK, closed.ret);   // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryCertificateFinTest, Values(kBidir, kFromServer, kToServer),
                         route_name);
