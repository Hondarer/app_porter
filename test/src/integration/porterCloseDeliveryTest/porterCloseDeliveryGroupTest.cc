/**
 *******************************************************************************
 *  @file           porterCloseDeliveryGroupTest.cc
 *  @brief          multicast と broadcast で、複数の受信者のうち 1 個が遅れたり、失われたりする場面を、実ソケットで確かめる結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/31
 *  @version        1.0.0
 *
 *  局 1 を、送る局が待つのをやめる受信者とします。局 1 の通知だけを失わせることで、送る局からは、局 1 が止まったように見えます。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include "porterCloseDeliveryTest.h"

using namespace testing;

namespace
{

/** 局 1 の番号です。送る局が待つのをやめる受信者とします。 */
constexpr int kExcluded = 1;

/** 複数の受信者で確かめる土台です。 */
class porterCloseDeliveryGroupTest : public porterCloseDeliveryFixture, public WithParamInterface<Route>
{
  protected:
    // [サブ手順 名前=porterCloseDeliveryGroupTest.connectSmallWindow]
    // 両端の window_size を 16 とし、3 個の受信者をつなげる。
    void connectSmallWindow()
    {
        global.window_size = 16U;
        receiver_global.window_size = 16U; // [状態] - 両端の window_size を 16 とする。

        // [サブ手順参照 名前=porterCloseDeliveryFixture.connect]
        // [状態確認] - connect() で致命的な失敗が発生しないこと。
        ASSERT_NO_FATAL_FAILURE(connect(GetParam()));
    }
    // [サブ手順終了]
};

} // namespace

// 1 個の受信者が止まっても、待つのをやめて残りの全員へ全件を届け、閉じるときはその 1 個の確認を待たないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-020; uuid=0d15f044-4a27-4d1e-b35c-6916f8380497
// potr-req: id=POTR-DELIVERY-FUNC-022; uuid=2afb0842-3057-414d-a6a8-91085ef935e3
TEST_P(porterCloseDeliveryGroupTest, stalled_receiver_does_not_stop_others)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterCloseDeliveryGroupTest.connectSmallWindow 回数=PARAM]
    // [状態確認] - connectSmallWindow() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connectSmallWindow());
    sleep_ms(kReportedMs); // [状態] - 受け取る局のすべての通知が、送る局へ届くまで待つ。

    // [状態] - 局 1 が送る、範囲の通知と受信報告を、すべて失わせる。
    set_filter([](const Wire &wire) { return wire.station != kExcluded || !is_notice(wire); });

    // Pre-Assert

    // Act
    const int failures = sendNumbers(300);    // [手順] - window_size より多い 300 件を続けて送る。
    const CloseResult closed = closeSender(); // [手順] - すぐに送る局を閉じる。
    const bool received = waitReceived(2, GetParam().receiver_count); // [手順] - 残りの局に最後の番号が届くのを待つ。

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系 回数=PARAM] - 300 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);  // [確認_正常系 回数=PARAM] - 局 1 を除く全員に、最後の番号が届くこと。

    // [確認_正常系 回数=PARAM] - 局 1 を除く全員に、欠落も重複もなく全件が届くこと。
    EXPECT_EQ(allReceived(GetParam().receiver_count - 1), receivedBy(2, GetParam().receiver_count));

    // [確認_異常系 回数=PARAM] - 局 1 が受け取ったことを確かめていないため、戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_正常系 回数=PARAM] - 閉じる期限の 5 秒を待たずに、3 秒より早く戻ること。
    EXPECT_GT(kSilenceMaxMs, closed.elapsed_ms);

    // [確認_異常系 回数=PARAM] - 確かめられなかった受信者が 1 個であること。
    EXPECT_THAT(closed.trace, HasSubstr("(unconfirmed=1 "));
}

// 全員が同じ番号の DATA を失っても、全員に再送が届き、切断が起きないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-026; uuid=55deaea0-e802-48d3-803e-e25927ee47bb
TEST_P(porterCloseDeliveryGroupTest, data_lost_by_everyone_is_resent_to_everyone)
{
    // Arrange
    const int last = GetParam().receiver_count;
    const auto lost = std::make_shared<int64_t>(0);

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterCloseDeliveryGroupTest.connectSmallWindow 回数=PARAM]
    // [状態確認] - connectSmallWindow() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connectSmallWindow());

    // [状態] - 番号 5 の DATA を、受け取る局のすべてで 1 回ずつ失わせる。
    set_filter(drop_first_time(5U, 5U, lost));

    // Pre-Assert

    // Act
    const int failures = sendNumbers(100);       // [手順] - 100 件を続けて送る。
    const bool received = waitReceived(1, last); // [手順] - 最後の番号の通知を待つ。
    const std::vector<int64_t> disconnected = {disconnectedCount(1), disconnectedCount(2), disconnectedCount(3)};
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系 回数=PARAM] - 100 件の送信をすべて受け付けたこと。
    EXPECT_EQ(last, *lost); // [確認_正常系 回数=PARAM] - 受け取る局のすべてで、DATA を 1 回ずつ失わせたこと。
    EXPECT_TRUE(received);  // [確認_正常系 回数=PARAM] - 全員に、最後の番号が届くこと。
    EXPECT_EQ(allReceived(last), receivedBy(1, last)); // [確認_正常系 回数=PARAM] - 全員に全件が届くこと。

    // [確認_正常系 回数=PARAM] - 送る局を閉じる前に、どの局も切断を通知していないこと。
    EXPECT_EQ(std::vector<int64_t>(3U, 0), disconnected);
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。
}

// 送信中に受信者の 1 個が異常終了しても、残りの全員に全件が届き、監視の期限の後に閉じると POTR_OK になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryGroupTest, terminated_receiver_is_not_undelivered_after_expiration)
{
    // Arrange
    const int last = GetParam().receiver_count;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(100, kShortTimeoutMs); // [状態] - 監視の期限を 1 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryGroupTest.connectSmallWindow 回数=PARAM]
    // [状態確認] - connectSmallWindow() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connectSmallWindow());

    // Pre-Assert

    // Act
    const int first_failures = sendNumbers(100); // [手順] - 100 件を続けて送る。

    // [手順] - 局 1 が送受信するパケットをすべて失わせてから、局 1 を閉じる。
    set_filter([](const Wire &wire) { return wire.station != kExcluded; });
    (void)handles.close(kExcluded); /* データを送っていない局のため、戻り値は明示的に破棄する。 */
    // [手順] - 送る局で、局 1 の監視の期限が過ぎるまで待つ。過ぎたことは通知されないため、状態では待てない。
    sleep_ms(kShortTimeoutMs + kReportedMs);
    const int second_failures = sendNumbers(100); // [手順] - 続けて 100 件を送る。
    const CloseResult closed = closeSender();     // [手順] - すぐに送る局を閉じる。
    const bool received = waitReceived(2, last);  // [手順] - 残りの局に最後の番号が届くのを待つ。

    // Assert
    EXPECT_EQ(0, first_failures);   // [確認_正常系 回数=PARAM] - 前半の 100 件の送信をすべて受け付けたこと。
    EXPECT_EQ(0, second_failures);  // [確認_正常系 回数=PARAM] - 後半の 100 件の送信をすべて受け付けたこと。
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。
    EXPECT_TRUE(received);          // [確認_正常系 回数=PARAM] - 局 1 を除く全員に、最後の番号が届くこと。

    // [確認_正常系 回数=PARAM] - 局 1 を除く全員に、欠落も重複もなく全件が届くこと。
    EXPECT_EQ(allReceived(last - 1), receivedBy(2, last));
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryGroupTest, Values(kMulticast, kBroadcast), route_name);

namespace
{

/** 待つのをやめた受信者が、欠落の後に追い付く場面の条件です。 */
struct ExcludedParam
{
    const char *name;
    Route route;
    int64_t is_timed_out; /* 閉じるときに、期限を過ぎさせるか */
};

void PrintTo(const ExcludedParam &, std::ostream *);
void PrintTo(const ExcludedParam &param, std::ostream *os)
{
    *os << param.name;
}

/* 局 1 が失った DATA と、その再送の要求に対する拒否を照合する。s_mutex の下で記録する。 */
struct Refusal
{
    int64_t missing = -1;
    std::string reason;
    int matched = 0;
    int excluded = 0;

    void observe(const Wire &wire)
    {
        potr_packet header = {};

        if (wire.size < POTR_PACKET_HEADER_SIZE || missing < 0)
        {
            return;
        }

        std::memcpy(&header, wire.data, POTR_PACKET_HEADER_SIZE);
        if (cplat_ntoh32(header.ack_num) != missing)
        {
            return;
        }

        if (wire.is_to_receiver == 0 && (wire.flags & POTR_FLAG_NACK) != 0U)
        {
            reason = "NACK seq=" + std::to_string(missing) +
                     " from excluded receiver=" + std::to_string(cplat_ntoh32(header.session_id)) + " -> REJECT";
            std::memcpy(identity.data() + POTR_IDENTITY_UTC_SEC_OFF, &header.session_tv_sec,
                        sizeof(header.session_tv_sec));
            std::memcpy(identity.data() + POTR_IDENTITY_UTC_NSEC_OFF, &header.session_tv_nsec,
                        sizeof(header.session_tv_nsec));
            std::memcpy(identity.data() + POTR_IDENTITY_ID_OFF, &header.session_id, sizeof(header.session_id));
        }

        if (wire.is_to_receiver != 0 && (wire.flags & POTR_FLAG_REJECT) != 0U && !reason.empty() &&
            wire.payload_size == identity.size() && std::equal(identity.begin(), identity.end(), wire.payload))
        {
            matched = 1;
        }
    }

    std::array<uint8_t, POTR_REJECT_PAYLOAD_SIZE> identity{};
    uint32_t _pad = 0U; /**< 8 [byte] アラインメント用の明示パディング。 */
};

class porterCloseDeliveryExcludedTest : public porterCloseDeliveryFixture, public WithParamInterface<ExcludedParam>
{
};

} // namespace

// 待つのをやめた受信者の再送だけを断り、同じ番号を求めたほかの受信者には再送し、断った分を閉じるまで未達として覚えておくことの確認
// potr-req: id=POTR-DELIVERY-FUNC-020; uuid=0d15f044-4a27-4d1e-b35c-6916f8380497
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_P(porterCloseDeliveryExcludedTest, only_excluded_receiver_is_refused)
{
    // Arrange
    const Route &route = GetParam().route;
    const bool is_timed_out = GetParam().is_timed_out != 0;
    const auto lost = std::make_shared<int64_t>(0);

    const auto refusal = std::make_shared<Refusal>();

    // [状態] - 控えがないための拒否と区別するため、除外した局の再送を断った警告を記録する。
    ON_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .WillByDefault(
            [refusal](cplat_tracer *tracer, cplat_trace_level level, const cplat_utc_time *timestamp, const char *text)
            {
                if (text != nullptr && std::strstr(text, "from excluded receiver=") != nullptr)
                {
                    std::lock_guard<std::mutex> lock(s_mutex);
                    if (!refusal->reason.empty() && std::strstr(text, refusal->reason.c_str()) != nullptr)
                    {
                        refusal->excluded = 1;
                    }
                }
                return record_trace(tracer, level, timestamp, text);
            });

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    global.window_size = 16U;
    receiver_global.window_size = 16U; // [状態] - 両端の window_size を 16 とする。

    if (is_timed_out)
    {
        global.close_timeout = porter_test_time_setting_ms(300U); // [状態] - 閉じる期限を 300 ミリ秒とする。
    }

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(route));
    sleep_ms(kReportedMs); // [状態] - 受け取る局のすべての通知が、送る局へ届くまで待つ。
    const int failures_before = sendNumbers(100);

    // Pre-Assert

    // Act
    // [手順] - 局 1 が送る通知をすべて失わせて 100 件を送り、送る局に、局 1 を待つのをやめさせる。
    set_filter([](const Wire &wire) { return wire.station != kExcluded || !is_notice(wire); });
    const int failures = sendNumbers(100);
    const bool excluded = waitReceived(2, route.receiver_count);
    const uint32_t lost_number = next_number;

    // [手順] - 次の番号の DATA を、局 1 ではすべて、局 2 では 1 回だけ失わせ、続く 100 件を送る。
    const Filter drop_once = drop_first_time(lost_number, lost_number, lost);
    set_filter(
        [excluded_number = static_cast<int64_t>(lost_number), drop_once, refusal](const Wire &wire)
        {
            if (wire.station == kExcluded)
            {
                if (wire.is_to_receiver != 0 && wire.number == excluded_number)
                {
                    refusal->missing = wire.seq;
                    return false;
                }
                refusal->observe(wire);
                return !is_notice(wire);
            }

            return wire.station != 2 || drop_once(wire);
        });
    const int failures_after = sendNumbers(100);
    const bool others_received = waitReceived(2, route.receiver_count);
    const bool refused = wait_for([] { return s_logs[kExcluded].disconnected > 0; });
    set_filter(nullptr); // [手順] - 通信を戻し、局 1 に新しい番号が届くまで送る。
    const bool recovered = sendUntilReceived(kExcluded);
    const std::vector<int64_t> disconnected = {disconnectedCount(2), disconnectedCount(3)};
    // [手順] - 局 1 の通知が、送る局に届くまで待つ。届いたことは通知されないため、状態では待てない。
    sleep_ms(kReportedMs);
    int late_ret = POTR_OK;

    if (is_timed_out)
    {
        set_filter(drop_from_receivers()); // [手順] - 期限を過ぎさせる場合は、全員からの通信を止めて、1 件を送る。
        late_ret = sendNumber();
    }

    // [手順] - 期限を過ぎさせる場合の追加分も含め、局 1 から全員に最後の番号が届くまで待つ。
    const bool finished = waitReceived(1, route.receiver_count);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    // [確認_正常系 回数=PARAM] - すべての送信を受け付けたこと。
    EXPECT_EQ(0, failures_before + failures + failures_after);
    EXPECT_TRUE(excluded);        // [確認_正常系 回数=PARAM] - 局 1 の通知が届かなくても、ほかの局に届き続けること。
    EXPECT_EQ(1, *lost);          // [確認_正常系 回数=PARAM] - 局 2 で、DATA を 1 回失わせたこと。
    EXPECT_TRUE(others_received); // [確認_正常系 回数=PARAM] - ほかの局に、続く 100 件の最後まで届くこと。
    // [確認_異常系 回数=PARAM] - 局 1 が失った通番への要求を、除外を理由に断ったこと。
    EXPECT_EQ(1, refusal->excluded);
    // [確認_異常系 回数=PARAM] - 局 1 の要求とセッション識別子と通番が一致する REJECT が届いたこと。
    EXPECT_EQ(1, refusal->matched);
    EXPECT_TRUE(refused);         // [確認_異常系 回数=PARAM] - 局 1 が、再送を断られて切断を通知すること。
    EXPECT_TRUE(recovered);       // [確認_正常系 回数=PARAM] - 局 1 が、その後のデータを受け取ること。
    EXPECT_EQ(POTR_OK, late_ret); // [確認_正常系 回数=PARAM] - 最後の送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(finished);        // [確認_正常系 回数=PARAM] - 局 1 を含む全員に、最後の番号が届くこと。

    // [確認_異常系 回数=PARAM] - 再送を断られた番号が、局 1 に届いていないこと。
    EXPECT_THAT(receivedBy(kExcluded, kExcluded)[0], Not(Contains(lost_number)));

    // [確認_正常系 回数=PARAM] - ほかの局に、欠落も重複もなく全件が届くこと。
    EXPECT_EQ(allReceived(route.receiver_count - 1), receivedBy(2, route.receiver_count));

    // [確認_正常系 回数=PARAM] - ほかの局が、切断を通知していないこと。
    EXPECT_EQ(std::vector<int64_t>(2U, 0), disconnected);

    // [確認_異常系 回数=PARAM] - 戻り値が、期限を過ぎれば POTR_ERR_TIMEOUT、過ぎなければ POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(is_timed_out ? POTR_ERR_TIMEOUT : POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 警告に、閉じるまでの未達が出ること。期限を過ぎない場合は、それだけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(is_timed_out ? " undelivered=1 result=" : "(unconfirmed=0 undelivered=1 "));
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryExcludedTest,
                         Values(ExcludedParam{"multicast", kMulticast, 0}, ExcludedParam{"broadcast", kBroadcast, 0},
                                ExcludedParam{"multicast_timed_out", kMulticast, 1},
                                ExcludedParam{"broadcast_timed_out", kBroadcast, 1}),
                         [](const TestParamInfo<ExcludedParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 1 個だけの受信者がいる状態から始める土台です。 */
class porterCloseDeliveryJoinTest : public porterCloseDeliveryFixture, public WithParamInterface<Route>
{
};

/** 1 つの問い合わせに全員を載せられない構成で確かめる土台です。 */
class porterCloseDeliveryQuerySplitTest : public porterCloseDeliveryFixture, public WithParamInterface<Route>
{
};

} // namespace

// 分割したメッセージの送信の途中から加わった受信者がいても、未達にならないことの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryJoinTest, receiver_joining_in_middle_of_message_is_not_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));
    int64_t is_joined = 0;

    // [状態] - 局 2 へ届くパケットを、メッセージの続きを載せた DATA が届くまで、すべて失わせる。
    set_filter(
        [&is_joined](const Wire &wire)
        {
            if (wire.station == 2 && (wire.element_flags & POTR_FLAG_CONTINUATION) != 0U)
            {
                is_joined = 1;
            }

            return wire.station != 2 || is_joined != 0;
        });

    // [状態] - 局 2 を開く。
    // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation 回数=PARAM]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(GetParam(), 2));

    // Pre-Assert

    // Act
    const int split_ret = sendNumber(kFragmentedSize); // [手順] - 3 個の DATA に分かれるメッセージを 1 件送る。
    const uint32_t first_whole = next_number;
    const int failures = sendNumbers(5);      // [手順] - 分割しないメッセージを 5 件送る。
    const bool received = waitReceived(1, 2); // [手順] - 最後の番号の通知を待つ。
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。
    set_filter(nullptr);

    // Assert
    EXPECT_EQ(POTR_OK, split_ret); // [確認_正常系 回数=PARAM] - 分割するメッセージの送信の戻り値が POTR_OK であること。
    EXPECT_EQ(0, failures);        // [確認_正常系 回数=PARAM] - 5 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);         // [確認_正常系 回数=PARAM] - 局 1 と局 2 に、最後の番号が届くこと。

    // [確認_正常系 回数=PARAM] - 局 1 に全件が、局 2 に、加わった後に始まる 5 件だけが届くこと。
    EXPECT_EQ((std::vector<std::vector<uint32_t>>{numbersFrom(0U), numbersFrom(first_whole)}), receivedBy(1, 2));
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryJoinTest,
                         Values(Route{"multicast", POTR_TYPE_MULTICAST, 1}, Route{"broadcast", POTR_TYPE_BROADCAST, 1}),
                         route_name);

// max_payload が小さく、1 つの問い合わせに受信者の全員を載せられない場合も、分けて問い合わせ、全員の受け取りを確かめることの確認
// potr-req: id=POTR-DELIVERY-FUNC-026; uuid=55deaea0-e802-48d3-803e-e25927ee47bb
TEST_P(porterCloseDeliveryQuerySplitTest, query_is_split_when_payload_is_small)
{
    // Arrange
    constexpr uint16_t kSmallPayload = 64U;
    constexpr size_t kSmallMessage = 16U;
    const int last = GetParam().receiver_count;
    const auto lost = std::make_shared<int64_t>(0);
    int64_t query_count = 0;
    size_t largest_payload = 0U;
    size_t largest_receivers = 0U;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(10000, 30000); // [状態] - PING の間隔を 10 秒、監視の期限を 30 秒とする。
    global.max_payload = kSmallPayload;
    receiver_global.max_payload = kSmallPayload; // [状態] - 1 パケットのペイロードの上限を 64 バイトとする。

    // [状態] - 5 個の受信者とつなげる。
    // [サブ手順参照 名前=porterCloseDeliveryFixture.openAll 回数=PARAM]
    // [状態確認] - openAll() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openAll(GetParam()));
    ASSERT_EQ(0, sendNumbers(1, kSmallMessage)); // [状態確認] - 最初の送信を受け付けること。
    ASSERT_TRUE(waitReceived(1, last));          // [状態確認] - 全員に、最初の番号が届くこと。

    // [状態] - 次の番号の DATA を、受け取る局のすべてで 1 回ずつ失わせ、問い合わせの大きさと、載っている受信者の数を記録する。
    const Filter drop_data = drop_first_time(next_number, next_number, lost);
    set_filter(
        [&, drop_data](const Wire &wire)
        {
            if (wire.is_to_receiver != 0 && is_query(wire) && wire.payload_size > POTR_FLOW_CTRL_OFF_QUERY_COUNT)
            {
                query_count++;
                largest_payload = (std::max)(largest_payload, wire.payload_size);
                largest_receivers = std::max<size_t>(largest_receivers, wire.payload[POTR_FLOW_CTRL_OFF_QUERY_COUNT]);
            }

            return drop_data(wire);
        });

    // Pre-Assert

    // Act
    const int failures = sendNumbers(1, kSmallMessage); // [手順] - 1 件を送る。
    const CloseResult closed = closeSender();           // [手順] - すぐに送る局を閉じる。
    const bool received = waitReceived(1, last);        // [手順] - 最後の番号の通知を待つ。
    set_filter(nullptr);

    // Assert
    EXPECT_EQ(0, failures);    // [確認_正常系 回数=PARAM] - 送信を受け付けたこと。
    EXPECT_EQ(last, *lost);    // [確認_正常系 回数=PARAM] - 受け取る局のすべてで、DATA を 1 回ずつ失わせたこと。
    EXPECT_LT(0, query_count); // [確認_正常系 回数=PARAM] - 問い合わせが届いたこと。

    // [確認_正常系 回数=PARAM] - 問い合わせのペイロードが、64 バイトに収まること。
    EXPECT_GE(static_cast<size_t>(kSmallPayload), largest_payload);

    // [確認_正常系 回数=PARAM] - 1 つの問い合わせに載る受信者が、64 バイトに収まる 3 個であること。
    EXPECT_EQ(3U, largest_receivers);
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。
    EXPECT_TRUE(received);          // [確認_正常系 回数=PARAM] - 全員に、最後の番号が届くこと。
    EXPECT_EQ(allReceived(last), receivedBy(1, last)); // [確認_正常系 回数=PARAM] - 全員に全件が届くこと。
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryQuerySplitTest,
                         Values(Route{"multicast", POTR_TYPE_MULTICAST, kMaxReceivers},
                                Route{"broadcast", POTR_TYPE_BROADCAST, kMaxReceivers}),
                         route_name);
