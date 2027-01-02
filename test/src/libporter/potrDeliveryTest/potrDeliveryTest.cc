/**
 *******************************************************************************
 *  @file           potrDeliveryTest.cc
 *  @brief          相手が知らせた番号から、届いた番号と未達を判定する規則を検証します。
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
#include <cplat/sync/atomic.h>
#include <porter/porter_const.h>
#include <porter/potr_context.h>
#include <porter/potr_delivery.h>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{

/** 相手からの通知 1 つと、それを受けた後に期待する状態です。 */
struct NoticeStep
{
    uint32_t session_id;     /**< 相手のセッション識別子。 */
    uint32_t received_first; /**< 受け取り始めの番号。 */
    uint32_t received_next;  /**< 次に受け取る番号。 */
    int is_skipped;          /**< 途中のデータを利用者へ渡せなかった印。 */
    int expected_undelivered;
    uint32_t expected_confirmed;
    int expected_reason; /**< 期待する理由。未達がない場合は使わない。 */
};

/** 確かめ始める番号、自局が次に使う番号、通知の並びの組です。 */
struct NoticeParam
{
    const char *name;
    uint32_t first_seq;
    uint32_t next_seq;
    std::vector<NoticeStep> steps;
};

void PrintTo(const NoticeParam &, std::ostream *);
void PrintTo(const NoticeParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", first_seq: " << p.first_seq << ", next_seq: " << p.next_seq
        << ", steps: " << p.steps.size();
}

/** 通知を作る。 */
potr_internal_receive_notice MakeNotice(const NoticeStep &step)
{
    potr_internal_receive_notice notice = {};

    notice.session_id = step.session_id;
    notice.received_first = step.received_first;
    notice.received_next = step.received_next;
    notice.is_skipped = step.is_skipped;

    return notice;
}

constexpr int kNoReason = -1;                                /**< 未達がないため、理由を確かめない。 */
constexpr int kPeerGone = POTR_UNDELIVERED_REASON_PEER_GONE; /**< 確かめる前に相手がいなくなった。 */
constexpr int kSkipped = POTR_UNDELIVERED_REASON_SKIPPED;    /**< 相手が途中のデータを渡せなかった。 */

} // namespace

class potrDeliverySingleTest : public TestWithParam<NoticeParam>
{
};

// 1 対 1 の種別で、通知の並びから、確かめた番号と未達が決まることの確認
TEST_P(potrDeliverySingleTest, notices_decide_confirmed_number_and_undelivered)
{
    // Arrange
    const NoticeParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_internal_delivery delivery;
    potr_internal_delivery_init(&delivery, param.first_seq); // [状態] - param.first_seq から確かめ始める。

    // Pre-Assert

    for (size_t i = 0U; i < param.steps.size(); i++)
    {
        SCOPED_TRACE(testing::Message() << "step " << i);
        const NoticeStep &step = param.steps[i];
        const potr_internal_receive_notice notice = MakeNotice(step);
        potr_internal_undelivered_reason reason = POTR_UNDELIVERED_REASON_DROPPED;

        // Act
        // [手順] - param.steps の順に、通知を potr_internal_delivery_accept_single() へ渡す。
        const int actual_undelivered = potr_internal_delivery_accept_single(
            &delivery, &notice, param.next_seq, cplat_monotonic_time{static_cast<int64_t>(i), 0}, &reason);

        // Assert
        // [確認_正常系 回数=28] - 未達の有無が step.expected_undelivered であること。
        EXPECT_EQ(step.expected_undelivered, actual_undelivered);

        // [確認_正常系 回数=28] - 確かめた番号が step.expected_confirmed であること。
        EXPECT_EQ(step.expected_confirmed, delivery.confirmed_seq);

        // [確認_正常系 回数=28] - 未達がある場合の理由が step.expected_reason であること。
        EXPECT_TRUE(step.expected_undelivered == 0 || static_cast<int>(reason) == step.expected_reason);
    }
}

INSTANTIATE_TEST_SUITE_P(
    Notices, potrDeliverySingleTest,
    Values(
        NoticeParam{"all_received_from_first",
                    0U,
                    10U,
                    {{1U, 0U, 4U, 0, 0, 4U, kNoReason}, {1U, 0U, 10U, 0, 0, 10U, kNoReason}}},
        NoticeParam{"started_after_unconfirmed_data", 0U, 10U, {{1U, 3U, 10U, 0, 1, 10U, kPeerGone}}},
        NoticeParam{"restarted_after_all_confirmed",
                    0U,
                    10U,
                    {{1U, 0U, 6U, 0, 0, 6U, kNoReason}, {2U, 6U, 10U, 0, 0, 10U, kNoReason}}},
        NoticeParam{"restarted_before_confirmed",
                    0U,
                    10U,
                    {{1U, 0U, 6U, 0, 0, 6U, kNoReason}, {2U, 8U, 10U, 0, 1, 10U, kPeerGone}}},
        NoticeParam{"restarted_from_received_data",
                    0U,
                    10U,
                    {{1U, 0U, 6U, 0, 0, 6U, kNoReason}, {2U, 4U, 5U, 0, 0, 6U, kNoReason}}},
        NoticeParam{
            "same_session_skipped",
            0U,
            10U,
            {{1U, 0U, 6U, 0, 0, 6U, kNoReason}, {1U, 8U, 9U, 1, 1, 9U, kSkipped}, {1U, 8U, 10U, 1, 0, 10U, kNoReason}}},
        NoticeParam{
            "received_but_dropped",
            0U,
            10U,
            {{1U, 0U, 6U, 0, 0, 6U, kNoReason}, {1U, 0U, 9U, 1, 1, 9U, kSkipped}, {1U, 0U, 10U, 1, 0, 10U, kNoReason}}},
        NoticeParam{"received_but_dropped_in_first_notice",
                    0U,
                    10U,
                    {{1U, 0U, 9U, 1, 1, 9U, kSkipped}, {1U, 0U, 10U, 1, 0, 10U, kNoReason}}},
        NoticeParam{"dropped_mark_in_delayed_notice",
                    0U,
                    10U,
                    {{1U, 0U, 6U, 0, 0, 6U, kNoReason}, {1U, 0U, 5U, 1, 1, 6U, kSkipped}}},
        NoticeParam{
            "dropped_mark_is_cleared_by_new_session",
            0U,
            10U,
            {{1U, 0U, 6U, 1, 1, 6U, kSkipped}, {2U, 6U, 8U, 0, 0, 8U, kNoReason}, {2U, 6U, 9U, 1, 1, 9U, kSkipped}}},
        NoticeParam{"number_ahead_of_sent_is_ignored",
                    0U,
                    10U,
                    {{1U, 0U, 11U, 0, 0, 0U, kNoReason}, {1U, 0U, 10U, 0, 0, 10U, kNoReason}}},
        NoticeParam{"wraparound",
                    UINT32_MAX - 1U,
                    3U,
                    {{1U, UINT32_MAX - 1U, UINT32_MAX, 0, 0, UINT32_MAX, kNoReason},
                     {1U, UINT32_MAX - 1U, 3U, 0, 0, 3U, kNoReason}}},
        NoticeParam{
            "skipped_across_wraparound",
            UINT32_MAX - 1U,
            5U,
            {{1U, UINT32_MAX - 1U, UINT32_MAX, 0, 0, UINT32_MAX, kNoReason}, {1U, 2U, 5U, 1, 1, 5U, kSkipped}}}),
    [](const TestParamInfo<NoticeParam> &param_info) { return std::string(param_info.param.name); });

class potrDeliverySharedTest : public TestWithParam<NoticeParam>
{
};

// multicast と broadcast で、受信者が最初に知らせた番号から数え始め、印が付いた場合だけ未達にすることの確認
TEST_P(potrDeliverySharedTest, notices_decide_confirmed_number_and_undelivered)
{
    // Arrange
    const NoticeParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_internal_delivery delivery;
    potr_internal_delivery_init(&delivery, param.first_seq); // [状態] - 番号をまだ知らせていない受信者にする。

    // Pre-Assert

    for (size_t i = 0U; i < param.steps.size(); i++)
    {
        SCOPED_TRACE(testing::Message() << "step " << i);
        const NoticeStep &step = param.steps[i];
        const potr_internal_receive_notice notice = MakeNotice(step);

        // Act
        // [手順] - param.steps の順に、通知を potr_internal_delivery_accept_shared() へ渡す。
        const int actual_undelivered = potr_internal_delivery_accept_shared(
            &delivery, &notice, param.next_seq, cplat_monotonic_time{static_cast<int64_t>(i), 0});

        // Assert
        // [確認_正常系 回数=12] - 未達の有無が step.expected_undelivered であること。
        EXPECT_EQ(step.expected_undelivered, actual_undelivered);

        // [確認_正常系 回数=12] - 確かめた番号が step.expected_confirmed であること。
        EXPECT_EQ(step.expected_confirmed, delivery.confirmed_seq);
    }
}

INSTANTIATE_TEST_SUITE_P(
    Notices, potrDeliverySharedTest,
    Values(
        NoticeParam{"joined_midway", 0U, 10U, {{1U, 5U, 7U, 0, 0, 7U, kNoReason}, {1U, 5U, 10U, 0, 0, 10U, kNoReason}}},
        NoticeParam{
            "skipped_after_notice",
            0U,
            10U,
            {{1U, 0U, 4U, 0, 0, 4U, kNoReason}, {1U, 8U, 9U, 1, 1, 9U, kSkipped}, {1U, 8U, 10U, 1, 0, 10U, kNoReason}}},
        NoticeParam{"skipped_before_first_notice", 0U, 10U, {{1U, 8U, 9U, 1, 1, 9U, kSkipped}}},
        NoticeParam{
            "mark_in_delayed_notice", 0U, 10U, {{1U, 0U, 6U, 0, 0, 6U, kNoReason}, {1U, 0U, 5U, 1, 1, 6U, kSkipped}}},
        NoticeParam{"number_ahead_of_sent_is_ignored",
                    0U,
                    10U,
                    {{1U, 0U, 11U, 0, 0, 0U, kNoReason}, {1U, 0U, 10U, 0, 0, 10U, kNoReason}}},
        NoticeParam{"wraparound",
                    0U,
                    3U,
                    {{1U, UINT32_MAX - 1U, UINT32_MAX, 0, 0, UINT32_MAX, kNoReason},
                     {1U, UINT32_MAX - 1U, 3U, 0, 0, 3U, kNoReason}}}),
    [](const TestParamInfo<NoticeParam> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** 相手の FIN に載った番号と、期待する確かめた番号の組です。 */
struct FinParam
{
    const char *name;
    int is_notified;     /**< 受け取り始めの番号を知らされているか (1: 知らされている)。 */
    uint32_t session_id; /**< FIN のセッション識別子。知らされている相手は 1 である。 */
    uint32_t seq_num;    /**< FIN に載った番号。 */
    uint32_t expected_confirmed;
};

void PrintTo(const FinParam &, std::ostream *);
void PrintTo(const FinParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", is_notified: " << p.is_notified << ", session_id: " << p.session_id
        << ", seq_num: " << p.seq_num << ", expected_confirmed: " << p.expected_confirmed;
}

} // namespace

class potrDeliveryFinTest : public TestWithParam<FinParam>
{
};

// 番号を知らされた相手のセッションの FIN だけで、確かめた番号を進めることの確認
TEST_P(potrDeliveryFinTest, fin_advances_only_for_notified_session)
{
    // Arrange
    const FinParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_internal_delivery delivery;
    potr_packet fin = {};
    potr_internal_delivery_init(&delivery, 4U);
    delivery.is_notified = param.is_notified;
    delivery.session_id = 1U; // [状態] - 番号 4 の手前まで確かめ、次に使う番号を 10 とする。
    fin.session_id = param.session_id;
    fin.seq_num = param.seq_num;

    // Pre-Assert

    // Act
    potr_internal_delivery_accept_fin(&delivery, &fin, 10U); // [手順] - 相手の FIN を渡す。

    // Assert
    // [確認_正常系 回数=PARAM] - 確かめた番号が param.expected_confirmed であること。
    EXPECT_EQ(param.expected_confirmed, delivery.confirmed_seq);

    // [確認_正常系 回数=PARAM] - 番号を使わない場合も、相手が閉じたことを記録すること。
    EXPECT_EQ(1, delivery.is_peer_closed);
}

INSTANTIATE_TEST_SUITE_P(Fins, potrDeliveryFinTest,
                         Values(FinParam{"received_all", 1, 1U, 10U, 10U}, FinParam{"received_part", 1, 1U, 7U, 7U},
                                FinParam{"behind_confirmed", 1, 1U, 3U, 4U}, FinParam{"ahead_of_sent", 1, 1U, 11U, 4U},
                                FinParam{"not_notified", 0, 1U, 10U, 4U}, FinParam{"other_session", 1, 2U, 10U, 4U}),
                         [](const TestParamInfo<FinParam> &param_info) { return std::string(param_info.param.name); });

// DATA に載った範囲の終わりから、届いたと分かる番号を求め、確かめた番号と未達の判定は変えないことの確認
TEST(potrDeliveryTest, limit_gives_received_hint_without_changing_confirmed)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_internal_delivery delivery;
    potr_internal_delivery_init(&delivery, 4U); // [状態] - 番号 4 の手前まで確かめた状態にする。

    // Pre-Assert

    // Act
    // [手順] - window_size が 16、範囲の終わりが 23 の範囲を渡す。
    potr_internal_delivery_accept_limit(&delivery, 23U, 16U, 20U);

    // Assert
    EXPECT_EQ(1, potr_internal_delivery_has_received(&delivery, 7U)); // [確認_正常系] - 番号 7 が、届いたと分かること。
    EXPECT_EQ(0, potr_internal_delivery_has_received(&delivery, 8U)); // [確認_正常系] - 番号 8 は、分からないこと。
    EXPECT_EQ(4U, delivery.confirmed_seq); // [確認_正常系] - 確かめた番号が 4 のままであること。

    // Act_2
    // [手順] - まだ送っていない番号まで届いたことになる範囲を渡す。
    potr_internal_delivery_accept_limit(&delivery, 36U, 16U, 20U);

    // Assert_2
    // [確認_異常系] - 番号 8 は、分からないままであること。
    EXPECT_EQ(0, potr_internal_delivery_has_received(&delivery, 8U));
}

// 捨てた番号の記録が、セッションの採用の後にだけ、最初の 1 回だけ残ることの確認
TEST(potrDeliveryTest, first_lost_number_is_kept)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const cplat_utc_time session_ts = {10, 0};
    potr_internal_receive_start start = {}; // [状態] - 送信者のセッションを採用していない状態にする。

    // Pre-Assert

    // Act
    const int before_adoption = potr_internal_receive_start_mark_lost(&start, 3U); // [手順] - 採用の前に記録する。
    potr_internal_receive_start_adopt(&start, 30U, &session_ts, 5U); // [手順] - 番号 5 から受け取り始める。
    potr_internal_receive_start_advance(&start, 9U);                 // [手順] - 次に受け取る番号を 9 へ進める。
    const uint32_t fin_before_loss = potr_internal_receive_start_fin_seq(&start);
    const int first = potr_internal_receive_start_mark_lost(&start, 6U);  // [手順] - 番号 6 を捨てたと記録する。
    const int second = potr_internal_receive_start_mark_lost(&start, 7U); // [手順] - 番号 7 を捨てたと記録する。

    // Assert
    EXPECT_EQ(0, before_adoption);  // [確認_正常系] - 採用の前は、記録しないこと。
    EXPECT_EQ(9U, fin_before_loss); // [確認_正常系] - 捨てる前は、FIN に載せる番号が、次に受け取る番号であること。
    EXPECT_EQ(1, first);            // [確認_正常系] - 初めて記録したと返すこと。
    EXPECT_EQ(0, second);           // [確認_正常系] - 2 回目は、記録済みと返すこと。

    // [確認_正常系] - FIN に載せる番号が、最初に捨てた番号 6 であること。
    EXPECT_EQ(6U, potr_internal_receive_start_fin_seq(&start));
    EXPECT_EQ(5U, start.received_first); // [確認_正常系] - 受け取り始めの番号が変わらないこと。
}

namespace
{

/** 未達の理由と、警告に出る文字列の組です。 */
struct ReasonParam
{
    const char *text;
    potr_internal_undelivered_reason reason;
    uint32_t next_seq; /**< 警告に載せる、次に送る番号。 */
};

void PrintTo(const ReasonParam &, std::ostream *);
void PrintTo(const ReasonParam &p, std::ostream *os)
{
    *os << "text: " << p.text;
}

} // namespace

class potrDeliveryReasonTest : public TestWithParam<ReasonParam>
{
};

// 未達を記録し、相手、理由、番号を載せた警告を出すことの確認
TEST_P(potrDeliveryReasonTest, undelivered_is_recorded_with_warning)
{
    // Arrange
    const ReasonParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.service_id = 1; // [状態] - 未達を記録していないサービスを用意する。

    // Pre-Assert
    // [Pre-Assert確認_異常系 回数=PARAM] - 理由を含む WARNING を 1 回出力すること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(
                                _, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                EndsWith("] undelivered[service_id=1]: peer=7 reason=" + std::string(param.text) +
                                         " confirmed=3 next=" + std::to_string(param.next_seq))))
        .Times(1);

    // Act
    potr_internal_report_undelivered(&ctx, 7U, param.reason, 3U, param.next_seq); // [手順] - 未達を記録する。

    // Assert
    // [確認_正常系 回数=PARAM] - 未達の記録が 1 であること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE));
}

INSTANTIATE_TEST_SUITE_P(Reasons, potrDeliveryReasonTest,
                         Values(ReasonParam{"peer_gone", POTR_UNDELIVERED_REASON_PEER_GONE, 9U},
                                ReasonParam{"skipped", POTR_UNDELIVERED_REASON_SKIPPED, 10U},
                                ReasonParam{"dropped", POTR_UNDELIVERED_REASON_DROPPED, 11U}),
                         [](const TestParamInfo<ReasonParam> &param_info)
                         { return std::string(param_info.param.text); });

// 最初の要素を調べた記録が、同じ送信者のセッションを受け取り直しても残り、セッションが替わったときだけ戻ることの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST(potrReceiveStartTest, first_element_check_is_reset_only_for_new_session)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const cplat_utc_time session_ts = {10, 0};
    potr_internal_receive_start start = {};
    potr_internal_receive_start_adopt(&start, 30U, &session_ts, 5U);
    start.is_first_element_checked = 1; // [状態] - 番号 5 から受け取り始め、最初の要素を調べ終えた状態にする。

    // Pre-Assert

    // Act
    potr_internal_receive_start_adopt(&start, 30U, &session_ts, 5U); // [手順] - 同じセッションの続きから受け取り直す。
    const int after_same_session = start.is_first_element_checked;

    // [手順] - 新しいセッションの番号 7 から受け取り始める。
    potr_internal_receive_start_adopt(&start, 31U, &session_ts, 7U);

    // Assert
    EXPECT_EQ(1, after_same_session);             // [確認_正常系] - 同じセッションの続きでは、記録が残ること。
    EXPECT_EQ(0, start.is_first_element_checked); // [確認_正常系] - 新しいセッションでは、記録が戻ること。
}
