/**
 *******************************************************************************
 *  @file           porterCloseDeliveryUndeliveredTest.cc
 *  @brief          再送を行う UDP で、途中で起きた未達を閉じるまで覚えておくことを、実ソケットで確かめる結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/31
 *  @version        1.0.0
 *
 *  受信側のプロセスの強制終了は、その局が送受信するパケットをすべて失わせてから閉じることで起こします。\n
 *  送信側からは、終了の通知がないまま、別のセッションで起動し直したように見えます。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include "porterCloseDeliveryTest.h"

using namespace testing;

namespace
{

/* 閉じるまでの未達だけが理由であることを表す、警告の一部です。 */
constexpr const char *kOnlyUndelivered = "(unconfirmed=0 undelivered=1 result=";

/** 受け取る局を 1 個だけ使う、通信種別です。 */
constexpr Route kSingleMulticast = {"multicast", POTR_TYPE_MULTICAST, 1};
constexpr Route kSingleBroadcast = {"broadcast", POTR_TYPE_BROADCAST, 1};
constexpr Route kSingleServer = {"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1};

/** 受け取る局 1 だけを開き、途中で通信を途切れさせる土台です。 */
class porterCloseDeliveryUndeliveredTest : public porterCloseDeliveryFixture, public WithParamInterface<Route>
{
  protected:
    /* 局 1 が送受信するパケットをすべて失わせてから、局 1 を閉じる。 */
    void killReceiver()
    {
        set_filter(drop_everything());

        /* データを送っていない局のため、戻り値は明示的に破棄する。 */
        (void)handles.close(1);
    }

    /* 双方向の種別で、送る局が、いまの相手の切断と、次の相手との接続の通知を受けるまで待つ。片方向の種別では待たない。 */
    static bool waitReconnected(int64_t receiver_connected)
    {
        if (!is_bidirectional(GetParam().type))
        {
            return true;
        }

        return wait_for(
            [receiver_connected]
            {
                return s_logs[kSender].disconnected > 0 && s_logs[kSender].connected > 1 &&
                       s_logs[1].connected > receiver_connected;
            });
    }

    /* 双方向の種別で、送る局が切断の通知を受けるまで待つ。片方向の種別では待たない。 */
    static bool waitSenderDisconnected()
    {
        return !is_bidirectional(GetParam().type) || wait_for([] { return s_logs[kSender].disconnected > 0; });
    }
};

} // namespace

// 監視の期限より長く途切れた間のデータを飛ばして受け取り直すと、最後まで届いても未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryUndeliveredTest, skipped_data_is_remembered_until_close)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(100, kShortTimeoutMs); // [状態] - 監視の期限を 1 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    set_filter(drop_to_receivers()); // [手順] - 局 1 へ届くパケットだけを、すべて失わせる。
    const uint32_t first_lost = next_number;
    const int failures = sendNumbers(5); // [手順] - 5 件を送り、局 1 が期限切れを通知するまで待つ。
    const bool expired = wait_for([] { return s_logs[1].disconnected > 0; });
    set_filter(nullptr); // [手順] - 通信を戻し、新しい番号が届くまで送る。
    const bool recovered = sendUntilReceived(1);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系 回数=PARAM] - 5 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(expired);   // [確認_異常系 回数=PARAM] - 局 1 が、期限切れによる切断を通知すること。
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - 通信を戻した後のデータが届くこと。

    // [確認_異常系 回数=PARAM] - 途切れた間のデータが、通信を戻した後にも届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(first_lost)));
    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 閉じるまでの未達だけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(kOnlyUndelivered));
}

// 送るのを止めてから監視の期限より長く途切れても、続きから受け取れば、未達にならないことの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryUndeliveredTest, interruption_without_data_is_not_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(100, kShortTimeoutMs); // [状態] - 監視の期限を 1 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));
    ASSERT_EQ(0, sendNumbers(10));   // [状態確認] - 10 件の送信をすべて受け付けること。
    ASSERT_TRUE(waitReceived(1, 1)); // [状態確認] - 局 1 に、最後の番号が届くこと。
    sleep_ms(kConfirmedMs);          // [状態] - 送る局が、届いたことを確かめ終えるまで待つ。

    // Pre-Assert

    // Act
    set_filter(drop_everything()); // [手順] - 両方の向きのパケットをすべて失わせ、両端が期限切れを通知するまで待つ。
    const bool expired = wait_for([] { return s_logs[1].disconnected > 0; }) && waitSenderDisconnected();
    set_filter(nullptr); // [手順] - 通信を戻し、双方向の種別では、つながり直すまで待つ。
    const bool reconnected = waitReconnected(1);
    const bool recovered = sendUntilReceived(1); // [手順] - 新しい番号が届くまで送る。
    const CloseResult closed = closeSender();    // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_TRUE(expired);           // [確認_異常系 回数=PARAM] - 局 1 が、期限切れによる切断を通知すること。
    EXPECT_TRUE(reconnected);       // [確認_正常系 回数=PARAM] - 双方向の種別で、つながり直すこと。
    EXPECT_TRUE(recovered);         // [確認_正常系 回数=PARAM] - 通信を戻した後のデータが届くこと。
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 途切れた前後の全件が、欠落も重複もなく届くこと。
    EXPECT_EQ(allReceived(1), receivedBy(1, 1));
}

// 受信側が受け取れない大きさのメッセージは未達になり、続くメッセージは受け取れることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryUndeliveredTest, message_too_large_for_receiver_is_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    receiver_global.max_message_size = 2000U; // [状態] - 局 1 が受け取るメッセージの大きさの上限を 2,000 バイトとする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    const uint32_t large_number = next_number;
    const int large_ret = sendNumber(kFragmentedSize); // [手順] - 3,000 バイトのメッセージを 1 件送る。
    const int failures = sendNumbers(10);              // [手順] - 1,000 バイトのメッセージを 10 件送る。
    const bool received = waitReceived(1, 1);          // [手順] - 最後の番号が届くまで待つ。
    const int64_t disconnected = disconnectedCount(1); /* 送る局が閉じた後は切断になるため、閉じる前に数える。 */
    const CloseResult closed = closeSender();          // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(POTR_OK, large_ret); // [確認_正常系 回数=PARAM] - 大きいメッセージの送信の戻り値が POTR_OK であること。
    EXPECT_EQ(0, failures);        // [確認_正常系 回数=PARAM] - 10 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);         // [確認_正常系 回数=PARAM] - 局 1 に、最後の番号が届くこと。

    // [確認_異常系 回数=PARAM] - 大きいメッセージが、局 1 に届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(large_number)));

    // [確認_正常系 回数=PARAM] - 大きいメッセージのほかの 11 件が届くこと。
    EXPECT_EQ(static_cast<size_t>(next_number) - 1U, receivedBy(1, 1)[0].size());
    EXPECT_EQ(0, disconnected); // [確認_正常系 回数=PARAM] - 送る局を閉じる前に、局 1 が切断を通知していないこと。
    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 閉じるまでの未達だけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(kOnlyUndelivered));
}

// 展開できないメッセージは未達になり、続くメッセージは受け取れることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryUndeliveredTest, message_failed_to_decompress_is_undelivered)
{
    // Arrange
    int64_t broken_count = 0;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // [状態] - 圧縮したメッセージの、元の大きさに続くデータの先頭を、局 1 が読む前に、展開できない値へ書き換える。
    set_filter(
        [&broken_count](const Wire &wire)
        {
            if (wire.is_to_receiver != 0 && (wire.element_flags & POTR_FLAG_COMPRESSED) != 0U)
            {
                /* ペイロード エレメントのヘッダーと、8 バイトの元の大きさの後が、圧縮したデータである。0xFF は、種類が不正なブロックを表す。 */
                wire.payload[POTR_PAYLOAD_ELEM_HDR_SIZE + 8U] = 0xFFU;
                broken_count++;
            }

            return true;
        });

    // Pre-Assert

    // Act
    const uint32_t broken_number = next_number;
    const int broken_ret = sendNumber(kFragmentedSize, POTR_SEND_COMPRESS); // [手順] - 圧縮を指定して 1 件送る。
    const int failures = sendNumbers(10);              // [手順] - 圧縮しないメッセージを 10 件送る。
    const bool received = waitReceived(1, 1);          // [手順] - 最後の番号が届くまで待つ。
    const int64_t disconnected = disconnectedCount(1); /* 送る局が閉じた後は切断になるため、閉じる前に数える。 */
    const CloseResult closed = closeSender();          // [手順] - 送る局を閉じる。
    set_filter(nullptr);                               // [手順] - 書き換えるのをやめる。

    // Assert
    EXPECT_EQ(POTR_OK, broken_ret); // [確認_正常系 回数=PARAM] - 圧縮を指定した送信の戻り値が POTR_OK であること。
    EXPECT_LT(0, broken_count);     // [確認_異常系 回数=PARAM] - 圧縮したデータを書き換えたこと。
    EXPECT_EQ(0, failures);         // [確認_正常系 回数=PARAM] - 10 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);          // [確認_正常系 回数=PARAM] - 局 1 に、最後の番号が届くこと。

    // [確認_異常系 回数=PARAM] - 展開できないメッセージが、局 1 に届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(broken_number)));

    // [確認_正常系 回数=PARAM] - 展開できないメッセージのほかの 11 件が届くこと。
    EXPECT_EQ(static_cast<size_t>(next_number) - 1U, receivedBy(1, 1)[0].size());
    EXPECT_EQ(0, disconnected); // [確認_正常系 回数=PARAM] - 送る局を閉じる前に、局 1 が切断を通知していないこと。
    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 閉じるまでの未達だけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(kOnlyUndelivered));
}

// 分割したメッセージの途中で監視の期限が切れると、続きから受け取り直しても、そのメッセージは未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryUndeliveredTest, fragmented_message_across_expiration_is_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(100, kShortTimeoutMs); // [状態] - 監視の期限を 1 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_continuation_held = 1; // [状態] - 送る局が、メッセージの続きを載せた DATA を渡すのを止める。
    }

    // [状態] - メッセージの続きが届くまで、局 1 へ届くパケットのうち、DATA だけを渡す。続きが届いた後は、すべて渡す。
    int64_t is_resumed = 0;
    set_filter(
        [&is_resumed](const Wire &wire)
        {
            if (wire.is_to_receiver != 0 && (wire.element_flags & POTR_FLAG_CONTINUATION) != 0U)
            {
                is_resumed = 1;
            }

            return wire.is_to_receiver == 0 || (wire.flags & POTR_FLAG_DATA) != 0U || is_resumed != 0;
        });

    // Pre-Assert

    // Act
    const uint32_t split_number = next_number;
    const int split_ret = sendNumber(kFragmentedSize); // [手順] - 3 個の DATA に分かれるメッセージを 1 件送る。
    const bool expired =
        wait_for([] { return s_logs[1].disconnected > 0; }); // [手順] - 局 1 が期限切れを通知するまで待つ。

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_continuation_held = 0; // [手順] - 続きを載せた DATA を渡す。
        s_changed.notify_all();
    }

    const bool recovered = sendUntilReceived(1); // [手順] - 新しい番号が届くまで送る。
    const CloseResult closed = closeSender();    // [手順] - 送る局を閉じる。
    set_filter(nullptr);

    // Assert
    EXPECT_EQ(POTR_OK, split_ret); // [確認_正常系 回数=PARAM] - 分割するメッセージの送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(expired);          // [確認_異常系 回数=PARAM] - 局 1 が、期限切れによる切断を通知すること。
    EXPECT_TRUE(recovered);        // [確認_正常系 回数=PARAM] - 続くデータが届くこと。

    // [確認_異常系 回数=PARAM] - 分割したメッセージが、局 1 に届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(split_number)));
    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryUndeliveredTest,
                         Values(kUnicast, kSingleMulticast, kSingleBroadcast, kBidir, kSingleServer), route_name);

namespace
{

/** 1 対 1 の種別で、受信側の強制終了と起動し直しを確かめる土台です。 */
class porterCloseDeliveryRestartTest : public porterCloseDeliveryUndeliveredTest
{
};

} // namespace

// 送信中に受信側が異常終了して起動し直すと、最後まで届いても未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryRestartTest, receiver_restarted_while_sending_is_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(100, kShortTimeoutMs); // [状態] - 監視の期限を 1 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    set_filter(drop_everything()); // [手順] - 局 1 が送受信するパケットをすべて失わせ、5 件を送る。
    const int failures = sendNumbers(5);
    killReceiver(); // [手順] - 局 1 を強制終了し、起動し直す。
    set_filter(nullptr);

    // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation 回数=PARAM]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(GetParam(), 1));
    const bool reconnected = waitReconnected(1); // [手順] - 双方向の種別では、つながり直すまで待つ。
    const bool recovered = sendUntilReceived(1); // [手順] - 新しい番号が届くまで送る。
    const CloseResult closed = closeSender();    // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures);   // [確認_正常系 回数=PARAM] - 5 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(reconnected); // [確認_正常系 回数=PARAM] - 双方向の種別で、つながり直すこと。
    EXPECT_TRUE(recovered);   // [確認_正常系 回数=PARAM] - 起動し直した後のデータが届くこと。
    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 閉じるまでの未達だけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(kOnlyUndelivered));
}

// 送るのを止めて 1 秒待った後に受信側が異常終了して起動し直しても、続きから全件が届き、未達にならないことの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryRestartTest, receiver_restarted_after_confirmation_is_not_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(100, kShortTimeoutMs); // [状態] - 監視の期限を 1 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));
    ASSERT_EQ(0, sendNumbers(10));   // [状態確認] - 10 件の送信をすべて受け付けること。
    ASSERT_TRUE(waitReceived(1, 1)); // [状態確認] - 局 1 に、最後の番号が届くこと。

    // Pre-Assert

    // Act
    sleep_ms(kConfirmedMs); // [手順] - 送るのを止めて 1.2 秒待ってから、局 1 を強制終了し、起動し直す。
    killReceiver();
    set_filter(nullptr);

    // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation 回数=PARAM]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(GetParam(), 1));
    const bool reconnected = waitReconnected(1); // [手順] - 双方向の種別では、つながり直すまで待つ。
    const int failures = sendNumbers(10);        // [手順] - 続く 10 件を送り、最後の番号が届くまで待つ。
    const bool received = waitReceived(1, 1);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_TRUE(reconnected);       // [確認_正常系 回数=PARAM] - 双方向の種別で、つながり直すこと。
    EXPECT_EQ(0, failures);         // [確認_正常系 回数=PARAM] - 続く 10 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);          // [確認_正常系 回数=PARAM] - 最後の番号が届くこと。
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 起動し直した前後の全件が、欠落も重複もなく届くこと。(起動し直した直後のデータが失われないことの確認)
    EXPECT_EQ(allReceived(1), receivedBy(1, 1));
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryRestartTest, Values(kUnicast, kBidir, kSingleServer), route_name);

// unicast で、分割したメッセージの先頭だけを受け取った相手が終了し、次の相手が続きの番号から受け取り始めると、未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_F(porterCloseDeliveryFixture, message_split_between_two_receivers_is_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp]
    global.window_size = 2U;
    // [状態] - window_size を 2 とする。(DATA を 1 個受け取るたびに範囲を知らせるため)
    receiver_global.window_size = 2U;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(kUnicast));

    const uint32_t split_number = next_number;
    int64_t head_seq = -1;
    int64_t is_head_notified = 0;
    int64_t is_resumed = 0;

    // [状態] - メッセージの続きが届くまで、局 1 へ届くパケットのうち、DATA だけを渡す。局 1 が先頭を受け取ったと知らせたかを記録する。
    set_filter(
        [&](const Wire &wire)
        {
            if (wire.is_to_receiver == 0)
            {
                if ((wire.flags & POTR_FLAG_FLOW_CONTROL) != 0U && head_seq >= 0 &&
                    wire.seq == static_cast<uint32_t>(head_seq) + 1U)
                {
                    is_head_notified = 1;
                    s_changed.notify_all();
                }

                return true;
            }

            if (wire.number == static_cast<int64_t>(split_number))
            {
                head_seq = static_cast<int64_t>(wire.seq);
            }

            if ((wire.element_flags & POTR_FLAG_CONTINUATION) != 0U)
            {
                is_resumed = 1;
            }

            return (wire.flags & POTR_FLAG_DATA) != 0U || is_resumed != 0;
        });

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_continuation_held = 1; // [状態] - 送る局が、メッセージの続きを載せた DATA を渡すのを止める。
    }

    // Pre-Assert

    // Act
    const int split_ret = sendNumber(kFragmentedSize); // [手順] - 3 個の DATA に分かれるメッセージを 1 件送る。
    const bool notified = wait_for([&] { return is_head_notified != 0; });
    sleep_ms(kReportedMs); // [手順] - 局 1 が先頭を受け取ったことを、送る局が確かめるまで待つ。
    // [手順] - 局 1 を閉じ、別のセッションで開き直す。データを送っていないため、戻り値は明示的に破棄する。
    (void)handles.close(1);

    // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(kUnicast, 1));

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_continuation_held = 0; // [手順] - 続きを載せた DATA を渡す。
        s_changed.notify_all();
    }

    const bool recovered = sendUntilReceived(1); // [手順] - 新しい番号が届くまで送る。
    const CloseResult closed = closeSender();    // [手順] - 送る局を閉じる。
    set_filter(nullptr);

    // Assert
    EXPECT_EQ(POTR_OK, split_ret); // [確認_正常系] - 分割するメッセージの送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(notified);         // [確認_正常系] - 最初の局 1 が、先頭の断片まで受け取ったと知らせること。
    EXPECT_NE(0, is_resumed);      // [確認_正常系] - 開き直した局 1 へ、続きの断片が届くこと。
    EXPECT_TRUE(recovered);        // [確認_正常系] - 続くデータが届くこと。

    // [確認_異常系] - 分割したメッセージが、どちらの局 1 にも届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(split_number)));
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret); // [確認_異常系] - 戻り値が POTR_ERR_DISCONNECTED であること。

    // [確認_異常系] - 閉じるまでの未達だけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(kOnlyUndelivered));
}

namespace
{

/** 控えがなくなるまで相手からの通信を止める場面の条件です。 */
struct RejectParam
{
    const char *name;
    Route route;
    int64_t is_timed_out; /* 閉じるときに、期限を過ぎさせるか */
};

void PrintTo(const RejectParam &, std::ostream *);
void PrintTo(const RejectParam &param, std::ostream *os)
{
    *os << param.name;
}

class porterCloseDeliveryRejectTest : public porterCloseDeliveryFixture, public WithParamInterface<RejectParam>
{
};

} // namespace

// 相手からの通信が 1 秒より長く止まり、失われた DATA を再送できなくなると、最後まで届いても未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_P(porterCloseDeliveryRejectTest, data_that_cannot_be_resent_is_undelivered)
{
    // Arrange
    const bool is_timed_out = GetParam().is_timed_out != 0;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    disableExclusion(); // [状態] - 遅い相手を切断しない設定にする。
    global.window_size = 16U;
    receiver_global.window_size = 16U; // [状態] - 両端の window_size を 16 とする。

    if (is_timed_out)
    {
        global.close_timeout = porter_test_time_setting_ms(300U); // [状態] - 閉じる期限を 300 ミリ秒とする。
    }

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam().route));
    const uint32_t lost_number = next_number;

    // [状態] - 次の番号の DATA と、局 1 が送るパケットを、すべて失わせる。
    set_filter([lost_number](const Wire &wire)
               { return wire.is_to_receiver != 0 && wire.number != static_cast<int64_t>(lost_number); });

    // Pre-Assert

    // Act
    // [手順] - window_size より多い 100 件を送り、最後の番号を渡し終えるまで待つ。
    const int failures = sendNumbers(100);
    const int64_t newest = static_cast<int64_t>(next_number) - 1;
    const bool sent = wait_for([newest] { return s_logs[1].newest == newest; });
    set_filter(nullptr); // [手順] - 通信を戻し、新しい番号が届くまで送る。
    const bool recovered = sendUntilReceived(1);
    int late_ret = POTR_OK;

    if (is_timed_out)
    {
        set_filter(drop_from_receivers()); // [手順] - 期限を過ぎさせる場合は、局 1 からの通信を再び止めて、1 件を送る。
        late_ret = sendNumber();
    }

    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures);       // [確認_正常系 回数=PARAM] - 100 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(sent);            // [確認_正常系 回数=PARAM] - 何も届かない間に、最後の番号まで渡したこと。
    EXPECT_TRUE(recovered);       // [確認_正常系 回数=PARAM] - 通信を戻した後のデータが届くこと。
    EXPECT_EQ(POTR_OK, late_ret); // [確認_正常系 回数=PARAM] - 最後の送信の戻り値が POTR_OK であること。

    // [確認_異常系 回数=PARAM] - 失わせた DATA のメッセージが、局 1 に届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(lost_number)));

    // [確認_異常系 回数=PARAM] - 戻り値が、期限を過ぎれば POTR_ERR_TIMEOUT、過ぎなければ POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(is_timed_out ? POTR_ERR_TIMEOUT : POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 警告に、閉じるまでの未達が出ること。期限を過ぎない場合は、それだけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(is_timed_out ? " undelivered=1 result=" : kOnlyUndelivered));
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryRejectTest,
                         Values(RejectParam{"unicast", kUnicast, 0}, RejectParam{"unicast_bidir", kBidir, 0},
                                RejectParam{"unicast_bidir_n1", kSingleServer, 0},
                                RejectParam{"unicast_timed_out", kUnicast, 1},
                                RejectParam{"unicast_bidir_timed_out", kBidir, 1},
                                RejectParam{"unicast_bidir_n1_timed_out", kSingleServer, 1}),
                         [](const TestParamInfo<RejectParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 分割したメッセージの送信を、途中で失敗させる場合の、待ち合わせの有無です。 */
struct AbortParam
{
    const char *name;
    int flags;
    int expected_close_ret;
};

void PrintTo(const AbortParam &, std::ostream *);
void PrintTo(const AbortParam &param, std::ostream *os)
{
    *os << param.name;
}

class porterCloseDeliveryAbortTest : public porterCloseDeliveryFixture, public WithParamInterface<AbortParam>
{
};

} // namespace

// 分割したメッセージの送信を閉塞で途中でやめると、待ち合わせありでは未達にならず、待ち合わせなしでは未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryAbortTest, partially_sent_message_is_undelivered_only_without_waiting)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    global.window_size = 16U;
    receiver_global.window_size = 16U; // [状態] - 両端の window_size を 16 とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(kUnicast));
    sleep_ms(kReportedMs); // [状態] - 受け取る局のすべての通知が、送る局へ届くまで待つ。

    // [状態] - 局 1 が送るパケットをすべて失わせ、送ってよい範囲が進まないようにする。
    set_filter(drop_from_receivers());
    int split_ret = POTR_ERR_UNKNOWN;

    // Pre-Assert

    // Act
    const uint32_t split_number = next_number;

    // [手順] - 別のスレッドから、約 30 個の DATA に分かれる 40,000 バイトのメッセージを送る。
    std::thread sending([this, &split_ret] { split_ret = sendNumber(40000U, GetParam().flags); });
    const bool started = wait_for([] { return s_logs[1].packets > 5; }); // [手順] - 6 個目の DATA が届くまで待つ。
    const int block_ret = potr_service_block(handles.values[kSender], POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);

    // [手順] - 送る局を閉塞し、送信が戻ってから解除する。
    sending.join();
    next_number = split_number + 1U; /* 失敗した送信の番号も使い終えたものとし、続くメッセージと見分ける。 */
    const int unblock_ret = potr_service_unblock(handles.values[kSender], POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    set_filter(nullptr); // [手順] - 通信を戻し、新しい番号が届くまで送る。
    const bool recovered = sendUntilReceived(1);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_TRUE(started);            // [確認_正常系 回数=PARAM] - 分割したメッセージの一部が渡されたこと。
    EXPECT_EQ(POTR_OK, block_ret);   // [確認_正常系 回数=PARAM] - 閉塞の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, unblock_ret); // [確認_正常系 回数=PARAM] - 解除の戻り値が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 待ち合わせありの送信だけが、失敗を返すこと。
    EXPECT_EQ(GetParam().flags == 0, split_ret == POTR_OK);
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - 解除した後のデータが届くこと。

    // [確認_異常系 回数=PARAM] - 途中でやめたメッセージが、局 1 に届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(split_number)));

    // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が GetParam().expected_close_ret であること。
    EXPECT_EQ(GetParam().expected_close_ret, closed.ret);
}

INSTANTIATE_TEST_SUITE_P(Waiting, porterCloseDeliveryAbortTest,
                         Values(AbortParam{"waiting", POTR_SEND_BLOCKING, POTR_OK},
                                AbortParam{"not_waiting", 0, POTR_ERR_DISCONNECTED}),
                         [](const TestParamInfo<AbortParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 種別ごとに違う場面を確かめる土台です。 */
class porterCloseDeliverySceneTest : public porterCloseDeliveryFixture
{
};

/** 双方向の種別で確かめる土台です。 */
class porterCloseDeliveryFinTest : public porterCloseDeliveryFixture, public WithParamInterface<Route>
{
};

/** 1 対多の種別で確かめる土台です。 */
class porterCloseDeliveryFirstNoticeTest : public porterCloseDeliveryFixture, public WithParamInterface<Route>
{
};

} // namespace

// unicast で受信側を開く前に送ったデータは、その後に最後まで届いても未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_F(porterCloseDeliverySceneTest, data_sent_before_receiver_starts_is_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp]
    // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(kUnicast, kSender));

    // Pre-Assert

    // Act
    const int failures = sendNumbers(3); // [手順] - 局 1 を開く前に、3 件を送る。
    sleep_ms(kReportedMs);               // [手順] - 送信スレッドが 3 件を渡し終えるまで待つ。

    // [手順] - 局 1 を開く。
    // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(kUnicast, 1));
    const bool recovered = sendUntilReceived(1); // [手順] - 新しい番号が届くまで送る。
    const CloseResult closed = closeSender();    // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures);                              // [確認_正常系] - 3 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(recovered);                              // [確認_正常系] - 局 1 を開いた後のデータが届くこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(0U))); // [確認_異常系] - 局 1 を開く前のデータが届いていないこと。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);        // [確認_異常系] - 戻り値が POTR_ERR_DISCONNECTED であること。
}

// unicast_bidir で、両端が送って同時に閉じると、どちらも期限の中で戻り、POTR_OK を返した側のデータがすべて届いていることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_F(porterCloseDeliverySceneTest, both_ends_close_at_the_same_time)
{
    // Arrange
    constexpr uint32_t kCount = 200U;
    std::vector<uint32_t> expected;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp]
    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(kBidir));

    for (uint32_t number = 0U; number < kCount; number++)
    {
        std::vector<uint8_t> message(kMessageSize, 0U);

        std::memcpy(message.data(), &number, sizeof(number));
        expected.push_back(number);

        // [状態] - 局 1 から、番号 0 から 199 までの 200 件を送る。
        // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK,
                  potr_service_send(handles.values[1], POTR_PEER_NA, message.data(), message.size(), 0, nullptr));
    }

    ASSERT_EQ(0, sendNumbers(static_cast<int>(kCount))); // [状態確認] - 送る局からの 200 件を、すべて受け付けること。
    int receiver_ret = POTR_ERR_UNKNOWN;
    int64_t receiver_ms = 0;

    // Pre-Assert

    // Act
    // [手順] - 両方の局を、別のスレッドから同時に閉じる。
    std::thread closer(
        [this, &receiver_ret, &receiver_ms]
        {
            const Clock::time_point started = Clock::now();
            receiver_ret = handles.close(1);
            receiver_ms = elapsed_since(started);
        });
    const CloseResult closed = closeSender();
    closer.join();

    // Assert
    // [確認_正常系] - 送る局を閉じる戻り値が、POTR_OK または POTR_ERR_DISCONNECTED であること。
    EXPECT_THAT(closed.ret, AnyOf(POTR_OK, POTR_ERR_DISCONNECTED));

    // [確認_正常系] - 局 1 を閉じる戻り値が、POTR_OK または POTR_ERR_DISCONNECTED であること。
    EXPECT_THAT(receiver_ret, AnyOf(POTR_OK, POTR_ERR_DISCONNECTED));
    EXPECT_GT(6000, closed.elapsed_ms); // [確認_正常系] - 送る局が、期限の 5 秒に 1 秒を加えた時間より早く閉じること。
    EXPECT_GT(6000, receiver_ms);       // [確認_正常系] - 局 1 が、期限の 5 秒に 1 秒を加えた時間より早く閉じること。

    // [確認_正常系] - 送る局が POTR_OK を返した場合、局 1 に全件が届いていること。
    EXPECT_TRUE(closed.ret != POTR_OK || allReceived(1) == receivedBy(1, 1));

    // [確認_正常系] - 局 1 が POTR_OK を返した場合、送る局に全件が届いていること。
    EXPECT_TRUE(receiver_ret != POTR_OK || expected == receivedBy(kSender, kSender)[0]);
}

// 途中を飛ばしたという通知がすべて失われても、相手の終了の通知に載った番号から、未達と判断することの確認
// potr-req: id=POTR-SERVICE-FUNC-005; uuid=b556164c-2c90-4636-b4d3-1ba8d1adfd35
TEST_P(porterCloseDeliveryFinTest, skipped_data_is_known_from_end_notice)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [状態] - 局 1 の監視の期限だけを 1 秒とする。
    receiver_global.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kShortTimeoutMs));

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    // [手順] - 局 1 へ届くパケットだけを失わせ、5 件を送り、局 1 が期限切れを通知するまで待つ。
    set_filter(drop_to_receivers());
    const int failures = sendNumbers(5);
    const bool expired = wait_for([] { return s_logs[1].disconnected > 0; });

    // [手順] - 局 1 へ届く通信を戻し、局 1 が送る範囲の通知だけを失わせる。
    set_filter([](const Wire &wire)
               { return wire.is_to_receiver != 0 || (wire.flags & POTR_FLAG_FLOW_CONTROL) == 0U; });
    // [手順] - 局 1 がつながり直すのを待ってから、新しい番号が届くまで送る。(つながる前に届いたデータは捨てられ、範囲も増えないため)
    const bool reconnected = wait_for([] { return s_logs[1].connected > 1; });
    const bool recovered = sendUntilReceived(1);
    const int64_t disconnected = disconnectedCount(kSender);

    // [手順] - 局 1 を先に閉じ、送る局が切断を通知するまで待つ。
    const int receiver_ret = handles.close(1);
    const bool finished = wait_for([disconnected] { return s_logs[kSender].disconnected > disconnected; });
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures);           // [確認_正常系 回数=PARAM] - 5 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(expired);             // [確認_異常系 回数=PARAM] - 局 1 が、期限切れによる切断を通知すること。
    EXPECT_TRUE(reconnected);         // [確認_正常系 回数=PARAM] - 局 1 が、つながり直すこと。
    EXPECT_TRUE(recovered);           // [確認_正常系 回数=PARAM] - 通信を戻した後のデータが届くこと。
    EXPECT_EQ(POTR_OK, receiver_ret); // [確認_正常系 回数=PARAM] - 局 1 を閉じる戻り値が POTR_OK であること。
    EXPECT_TRUE(finished);            // [確認_正常系 回数=PARAM] - 送る局が、局 1 の終了による切断を通知すること。
    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryFinTest, Values(kBidir, kSingleServer), route_name);

namespace
{

/** 相手が先に閉じる場面で、最後のデータまで受け取っているかの組です。 */
struct EarlyCloseParam
{
    const char *name;
    int is_complete;
    int expected_ret;
};

void PrintTo(const EarlyCloseParam &, std::ostream *);
void PrintTo(const EarlyCloseParam &param, std::ostream *os)
{
    *os << param.name;
}

class porterCloseDeliveryEarlyCloseTest : public porterCloseDeliveryFixture, public WithParamInterface<EarlyCloseParam>
{
};

} // namespace

// unicast_bidir で相手が先に閉じると、終了の通知に載った番号から、待たずに結果を決めることの確認
// potr-req: id=POTR-SERVICE-FUNC-005; uuid=b556164c-2c90-4636-b4d3-1ba8d1adfd35
TEST_P(porterCloseDeliveryEarlyCloseTest, end_notice_decides_result_without_waiting)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    const bool is_complete = GetParam().is_complete != 0;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(kBidir));
    sleep_ms(kReportedMs); // [状態] - 受け取る局のすべての通知が、送る局へ届くまで待つ。
    const int64_t last_number = static_cast<int64_t>(next_number) + 4;
    const int64_t lost_number =
        is_complete ? INT64_MAX : last_number; /* INT64_MAX は、失わせる DATA がないことを表す */

    // [状態] - 局 1 が送る範囲の通知をすべて失わせる。最後まで受け取らせない場合は、これから送る 5 件の最後の DATA もすべて失わせる。
    set_filter(
        [lost_number](const Wire &wire)
        {
            if (wire.is_to_receiver == 0)
            {
                return (wire.flags & POTR_FLAG_FLOW_CONTROL) == 0U;
            }

            return wire.number != lost_number;
        });

    // Pre-Assert

    // Act
    const int failures = sendNumbers(5); // [手順] - 5 件を送り、最後の番号か、その 1 つ前の番号が届くまで待つ。
    const uint32_t expected_newest = static_cast<uint32_t>(is_complete ? last_number : last_number - 1);
    const bool received = wait_for([expected_newest] { return s_logs[1].numbers.back() == expected_newest; });

    // [手順] - 局 1 を先に閉じ、送る局が切断を通知するまで待つ。
    const int receiver_ret = handles.close(1);
    const bool finished = wait_for([] { return s_logs[kSender].disconnected > 0; });
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures);           // [確認_正常系 回数=PARAM] - 5 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);            // [確認_正常系 回数=PARAM] - 予定した番号まで届くこと。
    EXPECT_EQ(POTR_OK, receiver_ret); // [確認_正常系 回数=PARAM] - 局 1 を閉じる戻り値が POTR_OK であること。
    EXPECT_TRUE(finished);            // [確認_正常系 回数=PARAM] - 送る局が、局 1 の終了による切断を通知すること。

    // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が GetParam().expected_ret であること。
    EXPECT_EQ(GetParam().expected_ret, closed.ret);
    EXPECT_GT(kSilenceMinMs, closed.elapsed_ms); // [確認_正常系 回数=PARAM] - 約 1 秒の確認を待たずに戻ること。
}

INSTANTIATE_TEST_SUITE_P(Progress, porterCloseDeliveryEarlyCloseTest,
                         Values(EarlyCloseParam{"complete", 1, POTR_OK},
                                EarlyCloseParam{"incomplete", 0, POTR_ERR_DISCONNECTED}),
                         [](const TestParamInfo<EarlyCloseParam> &param_info)
                         { return std::string(param_info.param.name); });

// 受信者の最初の通知が失われ、途中を飛ばして受け取り直した後の通知だけが届いた場合も、未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryFirstNoticeTest, skipped_data_is_known_without_first_notice)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(100, kShortTimeoutMs); // [状態] - 監視の期限を 1 秒とする。
    set_filter([](const Wire &wire)
               { return !is_notice(wire); }); // [状態] - 局 1 が送る、範囲の通知と受信報告を、すべて失わせる。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    // [手順] - 両方の向きのパケットを失わせて 5 件を送り、局 1 が期限切れを通知するまで待つ。
    set_filter(drop_everything());
    const int failures = sendNumbers(5);
    const bool expired = wait_for([] { return s_logs[1].disconnected > 0; });
    set_filter([](const Wire &wire) { return !is_notice(wire); });
    const bool recovered = sendUntilReceived(1); // [手順] - 局 1 へ届く通信だけを戻し、新しい番号が届くまで送る。
    set_filter(nullptr);
    sleep_ms(kReportedMs);                    // [手順] - すべての通信を戻し、局 1 の通知が届くまで待つ。
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系 回数=PARAM] - 5 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(expired);   // [確認_異常系 回数=PARAM] - 局 1 が、期限切れによる切断を通知すること。
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - 通信を戻した後のデータが届くこと。
    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 閉じるまでの未達だけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(kOnlyUndelivered));
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryFirstNoticeTest, Values(kSingleMulticast, kSingleBroadcast),
                         route_name);
