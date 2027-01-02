/**
 *******************************************************************************
 *  @file           receiverReportRangeTest.cc
 *  @brief          受信者ごとの送ってよい範囲と、届いた番号の記録を検証します。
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
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/receiver_report.h>
#include <cstdint>
#include <cstdlib>
#include <ostream>
#include <string>
#include <tuple>
#include <vector>

using namespace testing;

namespace
{

/** ミリ秒を単調時刻にする。 */
cplat_monotonic_time monotonicMs(int64_t milliseconds)
{
    return cplat_monotonic_time{milliseconds / 1000, (milliseconds % 1000) * 1000000};
}

/** 単調時刻をミリ秒にする。未設定の場合は -1 を返す。 */
int64_t toMs(const potr_internal_optional_monotonic_time &time)
{
    int64_t milliseconds = -1;

    if (potr_internal_optional_monotonic_time_is_set(&time))
    {
        milliseconds = time.value.tv_sec * 1000 + time.value.tv_nsec / 1000000;
    }

    return milliseconds;
}

/** セッション識別子の番号だけを取り出す。 */
std::vector<uint32_t> sessionIds(const std::vector<potr_internal_packet_session_hdr> &list, size_t count)
{
    std::vector<uint32_t> ids;

    for (size_t i = 0U; i < count; i++)
    {
        ids.push_back(list[i].session_id);
    }

    return ids;
}

} // namespace

// 受信者の一覧を持つ送信者を、時刻を指定して動かす fixture。
class receiverReportRangeTest : public Test
{
  protected:
    // [サブ手順 名前=receiverReportRangeTest.SetUp]
    void SetUp() override
    {
        ctx = static_cast<potr_context *>(std::calloc(1U, sizeof(potr_context)));
        ASSERT_NE(nullptr, ctx); // [状態確認] - コンテキストを確保できること。
        ctx->service.type = POTR_TYPE_MULTICAST;
        ctx->role = POTR_ROLE_SENDER;
        ctx->service.max_peers = 1000U;
        ctx->global.window_size = 256U;
        ctx->health_timeout.control = POTR_TIME_CONTROL_DISABLED;
        ctx->flow_control_config.request_lifetime = cplat_timespan{1, 0};

        // [状態] - 要求の有効期限が 1 秒で、監視の期限がない、multicast の送信者を用意する。
        // [状態] - cplat_monotonic_time_now() から、now_ms のミリ秒を設定して CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = monotonicMs(now_ms);
                    return CPLAT_OK;
                });

        // [状態] - 単一スレッドのテストとして、cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_lock(_, _)).WillByDefault(Return(CPLAT_OK));

        // [状態] - cplat_local_lock_unlock() は、何もしないように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    }
    // [サブ手順終了]

    // [サブ手順 名前=receiverReportRangeTest.TearDown]
    void TearDown() override
    {
        while (ctx != nullptr && ctx->receivers != nullptr)
        {
            potr_internal_receiver *receiver = ctx->receivers;

            ctx->receivers = receiver->next;
            std::free(receiver);
        }

        std::free(ctx); // [手順] - 受信者の一覧とコンテキストを解放する。
    }
    // [サブ手順終了]

    /** 送出上限 send_limit を知らせた活動中の受信者を、管理表の先頭へ加える。 */
    potr_internal_receiver *addReceiver(uint32_t session_id, uint32_t send_limit)
    {
        potr_internal_receiver *receiver =
            static_cast<potr_internal_receiver *>(std::calloc(1U, sizeof(potr_internal_receiver)));

        receiver->session_id = session_id;
        receiver->active = 1;
        receiver->last_report_at = monotonicMs(now_ms);
        receiver->flow_last_packet_at = monotonicMs(now_ms);
        receiver->flow_limit_received_at = monotonicMs(now_ms);
        receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | static_cast<uint64_t>(send_limit);
        receiver->next = ctx->receivers;
        ctx->receivers = receiver;

        return receiver;
    }

    /** 受信者が、confirmed_seq の手前まで受け取ったことを知らせた状態にする。 */
    static void confirm(potr_internal_receiver *receiver, uint32_t confirmed_seq)
    {
        receiver->delivery.is_notified = 1;
        receiver->delivery.confirmed_seq = confirmed_seq;
    }

    /** セッション識別子を作る。 */
    static potr_internal_packet_session_hdr identityOf(uint32_t session_id)
    {
        potr_internal_packet_session_hdr identity = {};

        identity.session_id = session_id;

        return identity;
    }

    /** 範囲の通知 (解除) を 1 個受理させる。 */
    int acceptNotice(uint32_t session_id, uint32_t received_first, uint32_t received_next, uint8_t reasons = 0U)
    {
        uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_RESUME)};
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        potr_packet packet = {};

        payload[POTR_FLOW_CTRL_OFF_REASONS] = reasons;
        packet.flags = POTR_FLAG_FLOW_CONTROL;
        packet.session_id = session_id;
        packet.seq_num = received_next;
        packet.ack_num = received_first;
        packet.payload = payload;
        packet.payload_size = sizeof(payload);

        return potr_internal_receiver_accept(ctx, &packet, wire);
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context *ctx = nullptr;
    int64_t now_ms = 1000;
};

namespace
{

/** 受信者の数と、範囲の起点になる通番の組です。 */
struct ScaleParam
{
    uint32_t count;
    uint32_t base_seq;
};

void PrintTo(const ScaleParam &, std::ostream *);
void PrintTo(const ScaleParam &p, std::ostream *os)
{
    *os << "count: " << p.count << ", base_seq: " << p.base_seq;
}

} // namespace

class receiverReportScaleTest : public receiverReportRangeTest, public WithParamInterface<ScaleParam>
{
};

INSTANTIATE_TEST_SUITE_P(Counts, receiverReportScaleTest,
                         Values(ScaleParam{1U, 0U}, ScaleParam{64U, 0U}, ScaleParam{65U, 0U}, ScaleParam{1000U, 0U},
                                ScaleParam{1U, UINT32_MAX - 50U}, ScaleParam{64U, UINT32_MAX - 50U},
                                ScaleParam{65U, UINT32_MAX - 50U}, ScaleParam{1000U, UINT32_MAX - 50U}),
                         [](const TestParamInfo<ScaleParam> &p)
                         {
                             return "receivers_" + std::to_string(p.param.count) +
                                    ((p.param.base_seq == 0U) ? "_from_zero" : "_across_wraparound");
                         });

// 受信者の数にかかわらず、全員の範囲の残りの最小値を返し、1 個でも範囲の終わりに達したら止まり、待つのをやめた受信者を数えないことの確認
// potr-req: id=POTR-TRACE-FUNC-061; uuid=4407788d-17e5-46ef-a665-e0c329509b3a
TEST_P(receiverReportScaleTest, one_receiver_at_end_of_range_stops_sending)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp 回数=PARAM]
    const uint32_t base_seq = GetParam().base_seq;
    potr_internal_receiver *narrow = addReceiver(1U, base_seq + 100U);

    for (uint32_t session_id = 2U; session_id <= GetParam().count; session_id++)
    {
        addReceiver(session_id, base_seq + 200U);
    }

    // [状態] - 管理表の最後の 1 個だけが起点から 100、ほかの受信者が 200 までの範囲を知らせた状態を用意する。
    const uint32_t others_allowance = (GetParam().count == 1U) ? UINT32_MAX : 100U;
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until = potr_internal_optional_monotonic_time_none();
    uint32_t allowance_before = 0U;
    uint32_t allowance_excluded = 0U;
    uint32_t allowance_at_end = 0U;

    // Pre-Assert

    // Act
    // [手順] - 次の通番が、範囲の終わりの 1 つ手前と、終わりにある場合で、送出を止めるかを判定する。
    const int before = potr_internal_receiver_flow_suppressed(ctx, monotonicMs(1000), base_seq + 99U, &tracked, &until,
                                                              &allowance_before);
    const size_t tracked_before = tracked;
    const int at_end = potr_internal_receiver_flow_suppressed(ctx, monotonicMs(1000), base_seq + 100U, &tracked, &until,
                                                              &allowance_at_end);
    const int is_stalled = ctx->flow_receiver_limit_stalled;
    narrow->flow_excluded = 1; // [手順] - 終わりに達した受信者を、待つのをやめた状態にして判定する。
    const int excluded = potr_internal_receiver_flow_suppressed(ctx, monotonicMs(1000), base_seq + 100U, &tracked,
                                                                &until, &allowance_excluded);

    // Assert
    EXPECT_EQ(0, before);            // [確認_正常系 回数=PARAM] - 終わりの手前では止まらないこと。
    EXPECT_EQ(1U, allowance_before); // [確認_正常系 回数=PARAM] - 残りの最小値として 1 を返すこと。

    // [確認_正常系 回数=PARAM] - 範囲を知らせた全員を数えること。
    EXPECT_EQ(GetParam().count, tracked_before);
    EXPECT_EQ(1, at_end);     // [確認_正常系 回数=PARAM] - 1 個が終わりに達したら止まること。
    EXPECT_EQ(1, is_stalled); // [確認_正常系 回数=PARAM] - 範囲の終わりで止まったことを記録すること。
    EXPECT_EQ(0, excluded);   // [確認_正常系 回数=PARAM] - 待つのをやめた受信者の範囲では止まらないこと。

    // [確認_正常系 回数=PARAM] - 待つのをやめた受信者を除いた残りの最小値を返すこと。
    EXPECT_EQ(others_allowance, allowance_excluded);
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown 回数=PARAM]

// 範囲を知らせていない受信者は送出を止めず、残りの最小値にも含めないことの確認
TEST_F(receiverReportRangeTest, receiver_without_range_does_not_limit_sending)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp]
    addReceiver(1U, 0U)->flow_send_limit = 0U; // [状態] - 範囲を知らせていない受信者を 1 個用意する。
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until = potr_internal_optional_monotonic_time_none();
    uint32_t allowance = 0U;

    // Pre-Assert

    // Act
    // [手順] - 次の通番が 500 の場合で、送出を止めるかを判定する。
    const int suppressed =
        potr_internal_receiver_flow_suppressed(ctx, monotonicMs(1000), 500U, &tracked, &until, &allowance);

    // Assert
    EXPECT_EQ(0, suppressed);         // [確認_正常系] - 止まらないこと。
    EXPECT_EQ(UINT32_MAX, allowance); // [確認_正常系] - 残りに制限がないこと。
    EXPECT_EQ(0U, tracked);           // [確認_正常系] - 範囲を知らせた受信者として数えないこと。
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown]

namespace
{

/** 100 ミリ秒のうち、送信を待たせる時間と、待つのをやめるかの組です。 */
struct StallShareParam
{
    int64_t stalled_ms;
    int is_excluded;
    int _pad;
};

void PrintTo(const StallShareParam &, std::ostream *);
void PrintTo(const StallShareParam &p, std::ostream *os)
{
    *os << "stalled_ms: " << p.stalled_ms;
}

} // namespace

class receiverReportStallShareTest : public receiverReportRangeTest,
                                     public WithParamInterface<std::tuple<potr_type, StallShareParam>>
{
};

INSTANTIATE_TEST_SUITE_P(Shares, receiverReportStallShareTest,
                         Combine(Values(POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST),
                                 Values(StallShareParam{49, 0, 0}, StallShareParam{50, 0, 0},
                                        StallShareParam{51, 1, 0})),
                         [](const TestParamInfo<std::tuple<potr_type, StallShareParam>> &p)
                         {
                             return std::string((std::get<0>(p.param) == POTR_TYPE_MULTICAST) ? "multicast"
                                                                                              : "broadcast") +
                                    "_stalled_" + std::to_string(std::get<1>(p.param).stalled_ms) + "_of_100_ms";
                         });

// 送信を待たせる割合が 50% を超える状態が続いた受信者だけを、待つのをやめる対象にすることの確認
// potr-req: id=POTR-TRACE-FUNC-061; uuid=4407788d-17e5-46ef-a665-e0c329509b3a
TEST_P(receiverReportStallShareTest, receiver_is_excluded_only_over_half)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp 回数=PARAM]
    const StallShareParam &param = std::get<1>(GetParam());
    ctx->service.type = std::get<0>(GetParam());
    ctx->flow_control_config.grace = cplat_timespan{0, 200000000};
    ctx->flow_control_config.excluded_receiver_count = 1U;
    ctx->flow_control_config.excluded_receiver_percent = 10U;
    potr_internal_receiver *slow = addReceiver(1U, 1000U);
    confirm(addReceiver(2U, 1000U), 100U);
    confirm(addReceiver(3U, 1000U), 100U);

    // [状態] - 猶予時間が 200 ミリ秒で、ほかの 2 個が手待ちの、受信者が 3 個の送信者を用意する。
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until = potr_internal_optional_monotonic_time_none();
    uint32_t allowance = 0U;
    int is_excluded = 0;

    // Pre-Assert

    // Act
    // [手順] - 100 ミリ秒ごとに、1 個の受信者が決まった時間だけ送信を待たせることを、200 回まで繰り返す。
    for (int64_t cycle = 0; cycle < 200 && is_excluded == 0; cycle++)
    {
        const int64_t start_ms = 1000 + cycle * 100;

        for (potr_internal_receiver *receiver = ctx->receivers; receiver != nullptr; receiver = receiver->next)
        {
            receiver->flow_last_packet_at = monotonicMs(start_ms);
        }

        slow->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 100U;
        (void)potr_internal_receiver_flow_suppressed(ctx, monotonicMs(start_ms), 100U, &tracked, &until, &allowance);
        (void)potr_internal_receiver_flow_suppressed(ctx, monotonicMs(start_ms + param.stalled_ms), 100U, &tracked,
                                                     &until, &allowance);
        is_excluded = slow->flow_excluded;
        slow->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 1000U;
        (void)potr_internal_receiver_flow_suppressed(ctx, monotonicMs(start_ms + param.stalled_ms), 100U, &tracked,
                                                     &until, &allowance);
        (void)potr_internal_receiver_flow_suppressed(ctx, monotonicMs(start_ms + 100), 100U, &tracked, &until,
                                                     &allowance);
    }

    // Assert
    // [確認_正常系 回数=PARAM] - 50% を超える場合だけ、待つのをやめること。
    EXPECT_EQ(param.is_excluded, is_excluded);
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown 回数=PARAM]

namespace
{

/** 手待ちかどうかを確かめる受信者の状態です。 */
enum class OtherState
{
    IDLE,       /**< すべて受け取り、処理も終えている。 */
    BEHIND,     /**< 最後の 1 個を受け取っていない。 */
    PENDING,    /**< すべて受け取ったが、処理待ちのデータがある。 */
    REQUESTING, /**< すべて受け取ったが、止めるよう求めている。 */
    UNKNOWN,    /**< 番号を知らせていない。 */
    EXCLUDED,   /**< 待つのをやめている。 */
    INACTIVE,   /**< 活動していない。 */
    ABSENT      /**< ほかの受信者がいない。 */
};

/** 送信を止めている受信者と、ほかの受信者の状態、および積算の期待値の組です。 */
struct IdleParam
{
    const char *name;
    OtherState other_state; /**< ほかの受信者の状態。 */
    int is_at_limit;        /**< 止めている受信者が、範囲の終わりに達しているか。 */
    int expected_ms;        /**< 100 ミリ秒の積算が、30 ミリ秒止まった後になる値。 */
    uint8_t reasons;        /**< 止めている受信者の有効な要求の理由。0 は要求なし。 */
    uint8_t is_self_idle;   /**< 止めている受信者自身が、すべて受け取り、処理も終えているか。 */
    uint8_t _pad[2];
};

void PrintTo(const IdleParam &, std::ostream *);
void PrintTo(const IdleParam &p, std::ostream *os)
{
    *os << p.name;
}

} // namespace

class receiverReportIdleTest : public receiverReportRangeTest,
                               public WithParamInterface<std::tuple<potr_type, uint32_t, IdleParam>>
{
};

INSTANTIATE_TEST_SUITE_P(
    Cases, receiverReportIdleTest,
    Combine(Values(POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST), Values(5000U, 0U),
            Values(IdleParam{"limit_other_idle", OtherState::IDLE, 1, 130, 0U, 0U, {}},
                   IdleParam{"limit_other_one_behind", OtherState::BEHIND, 1, 70, 0U, 0U, {}},
                   IdleParam{"limit_other_pending", OtherState::PENDING, 1, 70, 0U, 0U, {}},
                   IdleParam{"limit_other_requesting", OtherState::REQUESTING, 1, 70, 0U, 0U, {}},
                   IdleParam{"limit_other_unknown", OtherState::UNKNOWN, 1, 70, 0U, 0U, {}},
                   IdleParam{"limit_other_excluded", OtherState::EXCLUDED, 1, 70, 0U, 0U, {}},
                   IdleParam{"limit_other_inactive", OtherState::INACTIVE, 1, 70, 0U, 0U, {}},
                   IdleParam{"limit_no_other", OtherState::ABSENT, 1, 70, 0U, 0U, {}},
                   IdleParam{"limit_only_self_idle", OtherState::PENDING, 1, 70, 0U, 1U, {}},
                   IdleParam{"request_other_idle", OtherState::IDLE, 0, 130, POTR_FLOW_CONTROL_REASON_CAPACITY, 0U, {}},
                   IdleParam{
                       "request_other_pending", OtherState::PENDING, 0, 70, POTR_FLOW_CONTROL_REASON_CAPACITY, 0U, {}},
                   IdleParam{"request_no_other", OtherState::ABSENT, 0, 70, POTR_FLOW_CONTROL_REASON_CAPACITY, 0U, {}},
                   IdleParam{"trace_other_idle", OtherState::IDLE, 1, 100, POTR_FLOW_CONTROL_REASON_TRACE, 0U, {}})),
    [](const TestParamInfo<std::tuple<potr_type, uint32_t, IdleParam>> &param_info)
    {
        return std::string((std::get<0>(param_info.param) == POTR_TYPE_MULTICAST) ? "multicast_" : "broadcast_") +
               ((std::get<1>(param_info.param) == 0U) ? "across_wraparound_" : "") + std::get<2>(param_info.param).name;
    });

// 送信を止めている受信者の積算が、待つ対象のほかの受信者の 1 個以上が手待ちの間だけ増え、それ以外の間は減ることの確認
// potr-req: id=POTR-DELIVERY-FUNC-022; uuid=2afb0842-3057-414d-a6a8-91085ef935e3
TEST_P(receiverReportIdleTest, stall_is_counted_only_while_another_receiver_is_idle)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp 回数=PARAM]
    const uint32_t next_seq = std::get<1>(GetParam());
    const IdleParam &param = std::get<2>(GetParam());
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until = potr_internal_optional_monotonic_time_none();
    uint32_t allowance = 0U;
    cplat_timespan expected = {0, static_cast<int64_t>(param.expected_ms) * 1000000};
    int compared = 99;

    ctx->service.type = std::get<0>(GetParam());
    ctx->flow_control_config.grace = cplat_timespan{0, 200000000};
    ctx->flow_control_config.excluded_receiver_count = 2U;

    // [状態] - 積算が 100 ミリ秒で送信を止めている受信者 1 個と、受け取りの途中の 3 個、状態の違う 1 個を用意する。
    if (param.other_state != OtherState::ABSENT)
    {
        for (uint32_t session_id = 3U; session_id <= 5U; session_id++)
        {
            confirm(addReceiver(session_id, next_seq + 300U), next_seq - 100U);
        }

        potr_internal_receiver *other = addReceiver(2U, next_seq + 300U);
        confirm(other, (param.other_state == OtherState::BEHIND) ? next_seq - 1U : next_seq);
        other->delivery.has_pending = (param.other_state == OtherState::PENDING) ? 1 : 0;
        other->delivery.is_notified = (param.other_state == OtherState::UNKNOWN) ? 0 : 1;
        other->flow_excluded = (param.other_state == OtherState::EXCLUDED) ? 1 : 0;
        other->active = (param.other_state == OtherState::INACTIVE) ? 0 : 1;

        if (param.other_state == OtherState::REQUESTING)
        {
            other->flow_request_reasons = POTR_FLOW_CONTROL_REASON_CAPACITY;
            potr_internal_optional_monotonic_time_set(&other->flow_request_expires_at, monotonicMs(5000));
        }
    }

    potr_internal_receiver *stalled = addReceiver(1U, next_seq + ((param.is_at_limit != 0) ? 0U : 50U));
    confirm(stalled, (param.is_self_idle != 0U) ? next_seq : next_seq - 50U);
    stalled->delivery.has_pending = (param.is_self_idle != 0U) ? 0 : 1;
    stalled->flow_stall_accum = cplat_timespan{0, 100000000};

    if (param.reasons != 0U)
    {
        stalled->flow_request_reasons = param.reasons;
        potr_internal_optional_monotonic_time_set(&stalled->flow_request_expires_at, monotonicMs(5000));
    }

    // Pre-Assert

    // Act
    // [手順] - 時刻 1000 と、30 ミリ秒後の時刻 1030 に、送出を止めるかを判定する。
    (void)potr_internal_receiver_flow_suppressed(ctx, monotonicMs(1000), next_seq, &tracked, &until, &allowance);
    const int suppressed =
        potr_internal_receiver_flow_suppressed(ctx, monotonicMs(1030), next_seq, &tracked, &until, &allowance);
    const int rtc = cplat_timespan_compare(&stalled->flow_stall_accum, &expected, &compared);

    // Assert
    EXPECT_EQ(1, suppressed);             // [確認_正常系 回数=PARAM] - 数えない間も、送出は止めていること。
    EXPECT_EQ(CPLAT_OK, rtc);             // [確認_正常系 回数=PARAM] - 積算を比べられること。
    EXPECT_EQ(0, compared);               // [確認_正常系 回数=PARAM] - 積算が、条件どおりに増えるか減ること。
    EXPECT_EQ(0, stalled->flow_excluded); // [確認_正常系 回数=PARAM] - 猶予時間に達する前は、待つのをやめないこと。
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown 回数=PARAM]

// 範囲の通知の印から、処理待ちのデータがあるかを記録し、次の通知で改めることの確認
TEST_F(receiverReportRangeTest, pending_mark_follows_latest_notice)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp]
    ctx->send_window.next_seq = 20U;
    potr_internal_receiver *receiver = addReceiver(1U, 100U); // [状態] - 範囲を知らせた受信者を 1 個用意する。

    // Pre-Assert

    // Act
    // [手順] - 番号 20 まで受け取った通知を、印あり、印なしの順に受理させる。
    const int first_ret = acceptNotice(1U, 0U, 20U, static_cast<uint8_t>(POTR_FLOW_CONTROL_REASON_PENDING));
    const int first_pending = receiver->delivery.has_pending;
    const int second_ret = acceptNotice(1U, 0U, 20U);

    // Assert
    EXPECT_EQ(POTR_OK, first_ret);                // [確認_正常系] - 印のある通知を受理すること。
    EXPECT_EQ(1, first_pending);                  // [確認_正常系] - 処理待ちのデータがあると記録すること。
    EXPECT_EQ(POTR_OK, second_ret);               // [確認_正常系] - 印のない通知を受理すること。
    EXPECT_EQ(0, receiver->delivery.has_pending); // [確認_正常系] - 処理待ちのデータがないと記録すること。
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown]

// 問い合わせに、止めている受信者に続けて、手待ちか分からない受信者を番号が先のものから順に載せ、そのために 1 個分を空けることの確認
// potr-req: id=POTR-DELIVERY-FUNC-026; uuid=55deaea0-e802-48d3-803e-e25927ee47bb
TEST_F(receiverReportRangeTest, receivers_not_known_idle_follow_stalled_ones)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp]
    const uint32_t next_seq = 2U;
    confirm(addReceiver(1U, 2U), 0U);
    confirm(addReceiver(2U, 1U), 0U); // [状態] - 範囲の終わりに達した受信者を 2 個用意する。
    addReceiver(3U, 300U);
    confirm(addReceiver(4U, 300U), UINT32_MAX - 7U);
    confirm(addReceiver(5U, 300U), 1U);
    confirm(addReceiver(6U, 300U), 2U);
    ctx->receivers->delivery.has_pending = 1;

    // [状態] - 番号を知らせていない、10 個手前、1 個手前、処理待ちのデータがある受信者を、番号 3 から 6 とする。
    confirm(addReceiver(7U, 300U), 2U); // [状態] - 手待ちの受信者を、番号 7 とする。
    confirm(addReceiver(8U, 300U), 1U);
    ctx->receivers->flow_excluded = 1;
    confirm(addReceiver(9U, 300U), 1U);
    ctx->receivers->active = 0;
    confirm(addReceiver(10U, 300U), 1U);
    potr_internal_optional_monotonic_time_set(&ctx->receivers->flow_request_expires_at, monotonicMs(5000));

    // [状態] - 待つのをやめた、活動していない、止めるよう求めている受信者を、番号 8 から 10 とする。
    std::vector<potr_internal_packet_session_hdr> list(POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX);

    // Pre-Assert

    // Act
    // [手順] - 最大 64 個、3 個、2 個、1 個の受信者を選ぶ。
    const std::vector<uint32_t> all =
        sessionIds(list, potr_internal_receiver_query_list(ctx, monotonicMs(1000), next_seq, list.data(), 64U));
    const std::vector<uint32_t> three =
        sessionIds(list, potr_internal_receiver_query_list(ctx, monotonicMs(1000), next_seq, list.data(), 3U));
    const std::vector<uint32_t> two =
        sessionIds(list, potr_internal_receiver_query_list(ctx, monotonicMs(1000), next_seq, list.data(), 2U));
    const std::vector<uint32_t> one =
        sessionIds(list, potr_internal_receiver_query_list(ctx, monotonicMs(1000), next_seq, list.data(), 1U));

    // Assert
    // [確認_正常系] - 止めている 2 個の後に、手待ちか分からない 4 個を、番号が先のものから順に返すこと。
    EXPECT_EQ((std::vector<uint32_t>{2U, 1U, 6U, 5U, 4U, 3U}), all);

    // [確認_正常系] - 3 個の場合は、止めている 2 個と、番号が最も先の 1 個を返すこと。
    EXPECT_EQ((std::vector<uint32_t>{2U, 1U, 6U}), three);

    // [確認_正常系] - 2 個の場合は、手待ちか分からない受信者のために 1 個分を空けること。
    EXPECT_EQ((std::vector<uint32_t>{2U, 6U}), two);

    // [確認_正常系] - 1 個の場合は、止めている受信者を返すこと。
    EXPECT_EQ((std::vector<uint32_t>{2U}), one);
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown]

// 問い合わせに載せる受信者として、範囲の終わりに達した受信者だけを、範囲が手前のものから順に、番号の一巡をまたいで選ぶことの確認
// potr-req: id=POTR-TRACE-FUNC-061; uuid=4407788d-17e5-46ef-a665-e0c329509b3a
TEST_F(receiverReportRangeTest, stalled_receivers_are_listed_from_nearest_limit)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp]
    addReceiver(1U, 2U);
    addReceiver(2U, UINT32_MAX);
    addReceiver(3U, UINT32_MAX - 5U);
    confirm(addReceiver(4U, 3U), 2U);
    addReceiver(5U, UINT32_MAX - 9U)->flow_excluded = 1;
    addReceiver(6U, 0U)->flow_send_limit = 0U;
    confirm(ctx->receivers, 2U);

    // [状態] - 範囲の終わりが 2、-1、-6、3 の受信者、待つのをやめた受信者、範囲を知らせていない受信者を用意する。
    std::vector<potr_internal_packet_session_hdr> list(POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX + 1U);

    // Pre-Assert

    // Act
    // [手順] - 次の通番が 2 の時点で、最大 64 個、2 個、0 個の受信者を選ぶ。
    const std::vector<uint32_t> all =
        sessionIds(list, potr_internal_receiver_query_list(ctx, monotonicMs(1000), 2U, list.data(), 64U));
    const std::vector<uint32_t> two =
        sessionIds(list, potr_internal_receiver_query_list(ctx, monotonicMs(1000), 2U, list.data(), 2U));
    const size_t none = potr_internal_receiver_query_list(ctx, monotonicMs(1000), 2U, list.data(), 0U);

    for (uint32_t session_id = 100U; session_id < 200U; session_id++)
    {
        addReceiver(session_id, 1U);
    }

    // [手順] - 範囲の終わりに達した受信者を 100 個増やし、上限より多い 65 個を求める。
    const size_t capped = potr_internal_receiver_query_list(ctx, monotonicMs(1000), 2U, list.data(), 65U);
    ctx->service.type = POTR_TYPE_UNICAST;

    // [手順] - unicast で求める。
    const size_t unicast = potr_internal_receiver_query_list(ctx, monotonicMs(1000), 2U, list.data(), 64U);

    // Assert
    // [確認_正常系] - 終わりに達した 3 個を、範囲が手前のものから順に返すこと。
    EXPECT_EQ((std::vector<uint32_t>{3U, 2U, 1U}), all);

    // [確認_正常系] - 入りきらない場合は、範囲が手前の 2 個を返すこと。
    EXPECT_EQ((std::vector<uint32_t>{3U, 2U}), two);
    EXPECT_EQ(0U, none);    // [確認_正常系] - 格納先がない場合は 0 個であること。
    EXPECT_EQ(64U, capped); // [確認_正常系] - 1 つの問い合わせに載せる 64 個を超えないこと。
    EXPECT_EQ(0U, unicast); // [確認_正常系] - 受信者を載せない通信種別では 0 個であること。
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown]

// 再送を求めた受信者の状態を、受信者ごとに返し、unicast では受信者の記録がなくても、サービスで確かめた番号を返すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_F(receiverReportRangeTest, requester_state_is_kept_for_each_receiver)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp]
    const potr_internal_packet_session_hdr first = identityOf(1U);
    const potr_internal_packet_session_hdr second = identityOf(2U);
    const potr_internal_packet_session_hdr unknown = identityOf(9U);
    potr_internal_packet_session_hdr restarted = identityOf(1U);
    potr_internal_nack_sent sent = {};
    potr_internal_requester_state states[5] = {};
    int found[5] = {};
    potr_internal_receiver *excluded = addReceiver(1U, 100U);
    excluded->flow_excluded = 1;
    confirm(excluded, 7U);

    // [状態] - 7 まで受け取って待つのをやめた受信者と、50 まで受け取った受信者を用意する。
    confirm(addReceiver(2U, 100U), 50U);
    ctx->delivery.confirmed_seq = 0xC0000000U;
    restarted.session_tv_sec = 1;
    sent.path_count = 1U;

    // Pre-Assert

    // Act
    // [手順] - 受信者 1 へ番号 8 を断ったことを記録し、2 個の受信者、知らない受信者、開始時刻の違う受信者の状態を求める。
    potr_internal_receiver_record_reject(ctx, &first, 8U, sent, monotonicMs(1000));
    potr_internal_receiver_record_reject(ctx, &unknown, 9U, sent, monotonicMs(1000));
    found[0] = potr_internal_receiver_requester_state(ctx, &first, &states[0]);
    found[1] = potr_internal_receiver_requester_state(ctx, &second, &states[1]);
    found[2] = potr_internal_receiver_requester_state(ctx, &unknown, &states[2]);
    found[3] = potr_internal_receiver_requester_state(ctx, &restarted, &states[3]);
    ctx->service.type = POTR_TYPE_UNICAST;

    // [手順] - unicast で、記録のない相手の状態を求める。
    found[4] = potr_internal_receiver_requester_state(ctx, &unknown, &states[4]);

    // Assert
    EXPECT_EQ(1, found[0]);                           // [確認_正常系] - 受信者 1 が見つかること。
    EXPECT_EQ(1, states[0].is_excluded);              // [確認_正常系] - 受信者 1 が、待つのをやめた状態であること。
    EXPECT_EQ(7U, states[0].delivery.confirmed_seq);  // [確認_正常系] - 受信者 1 の確かめた番号が 7 であること。
    EXPECT_EQ(1U, states[0].reject_record.is_set);    // [確認_正常系] - 受信者 1 へ断った記録があること。
    EXPECT_EQ(8U, states[0].reject_record.seq_num);   // [確認_正常系] - 断った番号が 8 であること。
    EXPECT_EQ(1, found[1]);                           // [確認_正常系] - 受信者 2 が見つかること。
    EXPECT_EQ(0, states[1].is_excluded);              // [確認_正常系] - 受信者 2 を待っていること。
    EXPECT_EQ(50U, states[1].delivery.confirmed_seq); // [確認_正常系] - 受信者 2 の確かめた番号が 50 であること。
    EXPECT_EQ(0U, states[1].reject_record.is_set);    // [確認_正常系] - 受信者 2 へ断った記録がないこと。
    EXPECT_EQ(0, found[2]);                           // [確認_正常系] - 知らない受信者が見つからないこと。
    EXPECT_EQ(0, states[2].delivery.is_notified);     // [確認_正常系] - 知らない受信者の番号が未通知であること。
    EXPECT_EQ(0, found[3]);                           // [確認_正常系] - 開始時刻の違う受信者が見つからないこと。
    EXPECT_EQ(0, found[4]);                           // [確認_正常系] - unicast で、記録のない相手が見つからないこと。

    // [確認_正常系] - unicast では、サービスで確かめた番号を返すこと。(受け取り済みかを 0 と比べて誤らないことの確認)
    EXPECT_EQ(0xC0000000U, states[4].delivery.confirmed_seq);
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown]

// unicast の初回通知で、ハンドルの上限を解除した時点で管理表を調べる必要があることの確認
TEST_F(receiverReportRangeTest, unicast_tracks_receiver_before_releasing_initial_limit)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp]
    ctx->service.type = POTR_TYPE_UNICAST;
    int pending = -1;

    // [状態] - 上限なしが初めて見えたロック解放時点の、管理表の追跡状態を記録する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(
            [this, &pending](cplat_local_lock *)
            {
                if (pending == -1 && cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE) ==
                                         POTR_FLOW_SEND_LIMIT_UNLIMITED)
                {
                    pending = cplat_atomic_load_i32(&ctx->flow_request_pending, CPLAT_MEMORY_ORDER_ACQUIRE);
                }
            });

    // Pre-Assert

    // Act
    const int result = acceptNotice(1U, 0U, 0U); // [手順] - 最初の範囲の通知を受ける。

    // Assert
    EXPECT_EQ(POTR_OK, result); // [確認_正常系] - 通知を受理すること。
    EXPECT_EQ(1, pending);      // [確認_正常系] - 上限なしを読んだ送信側が管理表を調べること。
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown]

// 範囲の通知だけを受けた受信者の項目を、監視の期限が切れたときから再利用できることの確認
TEST_F(receiverReportRangeTest, range_only_receiver_keeps_slot_until_expiry)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp]
    ctx->service.max_peers = 1U;
    ctx->health_timeout.control = POTR_TIME_CONTROL_VALUE;
    ctx->health_timeout.value = cplat_timespan{3, 0};

    // [状態確認] - 時刻 1,000 ミリ秒に最初の通知を受け、管理表が満杯になること。
    ASSERT_EQ(POTR_OK, acceptNotice(1U, 0U, 0U));

    // Pre-Assert

    // Act
    now_ms = 3999;
    const int before = acceptNotice(2U, 0U, 0U); // [手順] - 期限の直前に別の受信者から通知を受ける。
    const uint32_t retained = ctx->receivers->session_id;
    now_ms = 4000;
    const int expired = acceptNotice(2U, 0U, 0U); // [手順] - 期限に達した時点でもう一度受ける。

    // Assert
    EXPECT_EQ(POTR_ERR_FULL, before);          // [確認_異常系] - 期限の前は満杯を返すこと。
    EXPECT_EQ(1U, retained);                   // [確認_正常系] - 最初の受信者を残すこと。
    EXPECT_EQ(POTR_OK, expired);               // [確認_正常系] - 期限が切れたら受理すること。
    EXPECT_EQ(2U, ctx->receivers->session_id); // [確認_正常系] - 新しい受信者を登録すること。
    EXPECT_EQ(nullptr, ctx->receivers->next);  // [確認_正常系] - 項目を増やさないこと。
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown]

// 分割した問い合わせの間に先頭の受信者が応答しても、次の受信者を飛ばさないことの確認
TEST_F(receiverReportRangeTest, confirmation_between_queries_keeps_next_receiver)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp]
    addReceiver(1U, 100U);
    potr_internal_receiver *first = addReceiver(2U, 100U);
    potr_internal_packet_session_hdr list[2] = {};
    size_t position = 0U;

    // Pre-Assert

    // Act
    // [手順] - 1 件ずつ問い合わせ、最初の受信者だけが直ちに最後までの受け取りを知らせる。
    const size_t head = potr_internal_receiver_unconfirmed_list(ctx, monotonicMs(1000), 10U, &position, list, 1U);
    confirm(first, 10U);
    const size_t tail = potr_internal_receiver_unconfirmed_list(ctx, monotonicMs(1001), 10U, &position, list + 1, 1U);

    // Assert
    EXPECT_EQ(1U, head);               // [確認_正常系] - 初回は 1 件を返すこと。
    EXPECT_EQ(2U, list[0].session_id); // [確認_正常系] - 先頭の受信者を返すこと。
    EXPECT_EQ(1U, tail);               // [確認_正常系] - 続きも 1 件を返すこと。
    EXPECT_EQ(1U, list[1].session_id); // [確認_正常系] - 残った受信者を返すこと。
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown]

// 閉じるときの問い合わせに載せる受信者として、最後まで受け取ったことを確かめていない受信者だけを、分割して選び、最初に問い合わせた時刻を残すことの確認
// potr-req: id=POTR-TRACE-FUNC-061; uuid=4407788d-17e5-46ef-a665-e0c329509b3a
TEST_F(receiverReportRangeTest, unconfirmed_receivers_are_listed_in_parts)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp]
    confirm(addReceiver(1U, 100U), 10U);
    potr_internal_receiver *late = addReceiver(2U, 100U);
    confirm(late, 9U);
    potr_internal_receiver *silent = addReceiver(3U, 100U);
    addReceiver(4U, 100U)->active = 0;
    confirm(addReceiver(5U, 100U), 0U);

    // [状態] - 受け取り終えた受信者 1、終えていない受信者 2 と 5、範囲を知らせていない受信者 3、活動中でない受信者 4 を用意する。
    std::vector<potr_internal_packet_session_hdr> list(2U);

    size_t position = 0U;

    // Pre-Assert

    // Act
    // [手順] - 次に使う番号が 10 の時点で、2 個ずつ選ぶ。先頭から選び直すときは時刻を 100 ミリ秒進める。
    const std::vector<uint32_t> head =
        sessionIds(list, potr_internal_receiver_unconfirmed_list(ctx, monotonicMs(1000), 10U, &position, list.data(),
                                                                 list.size()));
    const std::vector<uint32_t> tail =
        sessionIds(list, potr_internal_receiver_unconfirmed_list(ctx, monotonicMs(1000), 10U, &position, list.data(),
                                                                 list.size()));
    const size_t end =
        potr_internal_receiver_unconfirmed_list(ctx, monotonicMs(1000), 10U, &position, list.data(), list.size());
    position = 0U;
    (void)potr_internal_receiver_unconfirmed_list(ctx, monotonicMs(1100), 10U, &position, list.data(), list.size());

    // Assert
    // [確認_正常系] - 先頭の 2 個が、受信者 5 と 3 であること。
    EXPECT_EQ((std::vector<uint32_t>{5U, 3U}), head);
    EXPECT_EQ((std::vector<uint32_t>{2U}), tail); // [確認_正常系] - 残りが受信者 2 だけであること。
    EXPECT_EQ(0U, end);                           // [確認_正常系] - 最後まで選ぶと 0 個になること。

    // [確認_正常系] - 最初に問い合わせた時刻を、2 回目の問い合わせで変えないこと。
    EXPECT_EQ(1000, toMs(silent->delivery.close_query_at));
    EXPECT_EQ(1000, toMs(late->delivery.close_query_at)); // [確認_正常系] - 受信者 2 の問い合わせた時刻が残ること。
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown]

namespace
{

/** 閉じるときに受信者を待つ条件 1 つの場面です。 */
struct CloseWaitParam
{
    const char *name;
    int active;
    int is_notified;
    uint32_t confirmed_seq;
    int is_excluded;
    int64_t is_silent;
    int64_t query_ms;       /**< 最初に問い合わせた時刻。負の値は、まだ問い合わせていない。 */
    int64_t last_packet_ms; /**< 最後に何かが届いた時刻。 */
    int64_t now_ms;
    size_t expected_found;
    size_t expected_unconfirmed;
    size_t expected_waiting;
    int64_t expected_until_ms; /**< 待つのをやめる時刻。待たない場合は -1。 */
};

void PrintTo(const CloseWaitParam &, std::ostream *);
void PrintTo(const CloseWaitParam &p, std::ostream *os)
{
    *os << p.name;
}

const CloseWaitParam kCloseWaits[] = {
    {"confirmed_to_end", 1, 1, 10U, 0, 0, 1000, 1000, 1100, 1U, 0U, 0U, -1},
    {"waits_before_first_query", 1, 1, 9U, 0, 0, -1, 500, 1100, 1U, 1U, 1U, 2100},
    {"waits_one_second_from_query", 1, 1, 9U, 0, 0, 1000, 500, 1999, 1U, 1U, 1U, 2000},
    {"gives_up_one_second_after_query", 1, 1, 9U, 0, 0, 1000, 500, 2000, 1U, 1U, 0U, -1},
    {"restarts_one_second_on_packet", 1, 1, 9U, 0, 0, 1000, 1900, 2000, 1U, 1U, 1U, 2900},
    {"never_notified_is_waited", 1, 0, 0U, 0, 0, 1000, 500, 1500, 1U, 1U, 1U, 2000},
    {"excluded_is_not_waited", 1, 1, 9U, 1, 0, 1000, 1000, 1100, 1U, 1U, 0U, -1},
    {"silent_is_not_waited", 1, 1, 9U, 0, 1, 1000, 500, 1100, 1U, 1U, 0U, -1},
    {"excluded_and_confirmed", 1, 1, 10U, 1, 0, 1000, 1000, 1100, 1U, 0U, 0U, -1},
    {"inactive_is_not_a_target", 0, 0, 9U, 0, 0, 1000, 1000, 1100, 0U, 0U, 0U, -1},
    {"notified_without_report_is_a_target", 0, 1, 9U, 0, 0, 1000, 500, 1100, 1U, 1U, 1U, 2000}};

} // namespace

class receiverReportCloseWaitTest : public receiverReportRangeTest, public WithParamInterface<CloseWaitParam>
{
};

INSTANTIATE_TEST_SUITE_P(Waits, receiverReportCloseWaitTest, ValuesIn(kCloseWaits),
                         [](const TestParamInfo<CloseWaitParam> &p) { return std::string(p.param.name); });

// 閉じるときに受信者を待つかと、待つのをやめる時刻が、確認の問い合わせ、最後に届いた時刻、待つのをやめた状態から決まることの確認
// potr-req: id=POTR-TRACE-FUNC-061; uuid=4407788d-17e5-46ef-a665-e0c329509b3a
TEST_P(receiverReportCloseWaitTest, waiting_follows_query_and_last_packet)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp 回数=PARAM]
    const CloseWaitParam &param = GetParam();
    potr_internal_receiver *receiver = addReceiver(1U, 100U);
    receiver->active = param.active;
    receiver->delivery.is_notified = param.is_notified;
    receiver->delivery.confirmed_seq = param.confirmed_seq;
    receiver->flow_excluded = param.is_excluded;
    receiver->flow_silent = static_cast<int>(param.is_silent);
    receiver->flow_last_packet_at = monotonicMs(param.last_packet_ms);

    if (param.query_ms >= 0)
    {
        potr_internal_optional_monotonic_time_set(&receiver->delivery.close_query_at, monotonicMs(param.query_ms));
    }

    // [状態] - param の状態の受信者を 1 個用意する。
    potr_internal_optional_monotonic_time until = potr_internal_optional_monotonic_time_none();

    // Pre-Assert

    // Act
    // [手順] - 次に使う番号が 10 の時点で、待つ受信者を数える。
    const potr_internal_receiver_close_status status =
        potr_internal_receiver_get_close_status(ctx, monotonicMs(param.now_ms), 10U, &until);

    // Assert
    EXPECT_EQ(param.expected_found, status.found); // [確認_正常系 回数=PARAM] - 確かめる受信者の数が期待値であること。

    // [確認_正常系 回数=PARAM] - 確かめていない受信者の数が期待値であること。
    EXPECT_EQ(param.expected_unconfirmed, status.unconfirmed);
    EXPECT_EQ(param.expected_waiting, status.waiting); // [確認_正常系 回数=PARAM] - 待つ受信者の数が期待値であること。

    // [確認_正常系 回数=PARAM] - 待つのをやめる時刻が期待値であること。
    EXPECT_EQ(param.expected_until_ms, toMs(until));
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown 回数=PARAM]

// 監視の期限が過ぎた受信者を、閉じるときに確かめる相手から外すことの確認
// potr-req: id=POTR-TRACE-FUNC-061; uuid=4407788d-17e5-46ef-a665-e0c329509b3a
TEST_F(receiverReportRangeTest, expired_receiver_is_not_confirmed_on_close)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp]
    ctx->health_timeout.control = POTR_TIME_CONTROL_VALUE;
    ctx->health_timeout.value = cplat_timespan{3, 0};
    confirm(addReceiver(1U, 100U), 5U); // [状態] - 監視の期限が 3 秒で、途中まで受け取った受信者を用意する。
    potr_internal_optional_monotonic_time until = potr_internal_optional_monotonic_time_none();

    // Pre-Assert

    // Act
    // [手順] - 最後の受信報告から 2,999 ミリ秒と 3,000 ミリ秒の時点で、待つ受信者を数える。
    const size_t before = potr_internal_receiver_get_close_status(ctx, monotonicMs(3999), 10U, &until).unconfirmed;
    const size_t after = potr_internal_receiver_get_close_status(ctx, monotonicMs(4000), 10U, &until).found;

    // Assert
    EXPECT_EQ(1U, before); // [確認_正常系] - 期限の前は、確かめていない受信者として数えること。
    EXPECT_EQ(0U, after);  // [確認_正常系] - 期限が過ぎた受信者を、確かめる相手に数えないこと。
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown]

namespace
{

/** 範囲の通知だけが届いた受信者の、期限切れの場面です。 */
struct RangeOnlyParam
{
    const char *name;
    potr_type type;
    int is_timeout_set;    /**< 監視の期限を 3 秒とするか。0 の場合は、監視しない。 */
    size_t expected_after; /**< 期限が過ぎた時点の、確かめる受信者の数。 */
};

void PrintTo(const RangeOnlyParam &, std::ostream *);
void PrintTo(const RangeOnlyParam &p, std::ostream *os)
{
    *os << p.name;
}

} // namespace

class receiverReportRangeOnlyTest : public receiverReportRangeTest, public WithParamInterface<RangeOnlyParam>
{
};

INSTANTIATE_TEST_SUITE_P(Types, receiverReportRangeOnlyTest,
                         Values(RangeOnlyParam{"multicast", POTR_TYPE_MULTICAST, 1, 0U},
                                RangeOnlyParam{"broadcast", POTR_TYPE_BROADCAST, 1, 0U},
                                RangeOnlyParam{"multicast_without_timeout", POTR_TYPE_MULTICAST, 0, 1U}),
                         [](const TestParamInfo<RangeOnlyParam> &p) { return std::string(p.param.name); });

// 受信報告が届かないまま、範囲の通知だけを送った受信者がいなくなった場合も、最後のパケットから監視の期限が過ぎた時点で、待つ対象と確かめる対象から外すことの確認
// potr-req: id=POTR-TRACE-FUNC-061; uuid=4407788d-17e5-46ef-a665-e0c329509b3a
TEST_P(receiverReportRangeOnlyTest, receiver_without_report_expires_after_last_packet)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp 回数=PARAM]
    ctx->service.type = GetParam().type;
    ctx->send_window.next_seq = 10U;

    if (GetParam().is_timeout_set != 0)
    {
        ctx->health_timeout.control = POTR_TIME_CONTROL_VALUE;
        ctx->health_timeout.value = cplat_timespan{3, 0}; // [状態] - 監視の期限を param のとおりにする。
    }

    potr_internal_optional_monotonic_time until = potr_internal_optional_monotonic_time_none();

    // Pre-Assert

    // Act
    const int notice_ret = acceptNotice(1U, 0U, 5U); // [手順] - 時刻 1,000 ミリ秒に、範囲の通知だけを受ける。

    // [手順] - 最後のパケットから 2,999 ミリ秒と 3,000 ミリ秒の時点で、確かめる受信者を数える。
    const size_t before = potr_internal_receiver_get_close_status(ctx, monotonicMs(3999), 10U, &until).unconfirmed;
    const size_t after = potr_internal_receiver_get_close_status(ctx, monotonicMs(4000), 10U, &until).found;

    // Assert
    ASSERT_NE(nullptr, ctx->receivers);   // [確認_正常系 回数=PARAM] - 受信者の項目が残っていること。
    EXPECT_EQ(POTR_OK, notice_ret);       // [確認_正常系 回数=PARAM] - 範囲の通知を受理すること。
    EXPECT_EQ(0, ctx->receivers->active); // [確認_正常系 回数=PARAM] - 受信報告が届いていない受信者であること。
    EXPECT_EQ(1U, before); // [確認_正常系 回数=PARAM] - 期限の前は、確かめていない受信者として数えること。

    // [確認_正常系 回数=PARAM] - 期限が過ぎた時点の、確かめる受信者の数が param.expected_after であること。
    EXPECT_EQ(GetParam().expected_after, after);

    // [確認_正常系 回数=PARAM] - 確かめる対象から外した受信者の送出上限を、残さないこと。
    EXPECT_EQ(GetParam().expected_after == 0U, ctx->receivers->flow_send_limit == 0U);
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown 回数=PARAM]

// unicast で、最後にパケットが届いた受信者が、一度は範囲を知らせた後にいなくなった場合だけ、いなくなったと判断済みとすることの確認
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_F(receiverReportRangeTest, silent_unicast_receiver_is_known_only_after_notice)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp]
    ctx->service.type = POTR_TYPE_UNICAST; // [状態] - 要求の有効期限が 1 秒の、unicast の送信者を用意する。
    potr_internal_optional_monotonic_time until = potr_internal_optional_monotonic_time_none();
    size_t tracked = 0U;
    uint32_t allowance = 0U;

    // Pre-Assert

    // Act
    const int without_receiver = potr_internal_receiver_is_silent(ctx); // [手順] - 受信者がいない時点で調べる。
    (void)acceptNotice(1U, 0U, 0U);                                     // [手順] - 受信者 1 から範囲の通知を受ける。
    const uint32_t limit = static_cast<uint32_t>(ctx->receivers->flow_send_limit & 0xFFFFFFFFU);

    // [手順] - 送出上限まで送り、止まった時点と、何も届かずに 1 秒が過ぎた時点で判定する。
    (void)potr_internal_receiver_flow_suppressed(ctx, monotonicMs(1100), limit, &tracked, &until, &allowance);
    const int before_expiry = potr_internal_receiver_is_silent(ctx);
    (void)potr_internal_receiver_flow_suppressed(ctx, monotonicMs(2200), limit, &tracked, &until, &allowance);
    const int after_expiry = potr_internal_receiver_is_silent(ctx);
    potr_internal_receiver *silent = ctx->receivers;
    now_ms = 3000;
    potr_internal_receiver *latest = addReceiver(2U, 100U); // [手順] - 後からパケットが届いた受信者 2 を加えて調べる。
    const int with_new_receiver = potr_internal_receiver_is_silent(ctx);
    latest->flow_silent = 1; // [手順] - 受信者 2 が、範囲を一度も知らせないまま、いなくなったと判断された状態で調べる。
    const int never_notified = potr_internal_receiver_is_silent(ctx);

    // Assert
    EXPECT_EQ(0, without_receiver);    // [確認_正常系] - 受信者がいない場合は 0 であること。
    EXPECT_EQ(0, before_expiry);       // [確認_正常系] - 期限の前は 0 であること。
    EXPECT_EQ(1, after_expiry);        // [確認_正常系] - 何も届かずに期限を過ぎた場合は 1 であること。
    EXPECT_NE(0, silent->flow_silent); // [確認_正常系] - 受信者 1 が、いなくなったと判断された状態であること。
    EXPECT_EQ(0, with_new_receiver);   // [確認_正常系] - 後から届いた受信者がいる場合は 0 であること。
    EXPECT_EQ(0, never_notified);      // [確認_正常系] - 一度も範囲を知らせていない場合は 0 であること。
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown]

class receiverReportSkippedNoticeTest : public receiverReportRangeTest, public WithParamInterface<potr_type>
{
};

INSTANTIATE_TEST_SUITE_P(Types, receiverReportSkippedNoticeTest,
                         Values(POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST),
                         [](const TestParamInfo<potr_type> &p)
                         { return "type_" + std::to_string(static_cast<int>(p.param)); });

// 片方向の種別で、範囲の通知から届いた番号を進め、途中のデータを渡せなかった印を受けると未達を記録することの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_P(receiverReportSkippedNoticeTest, skipped_notice_records_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp 回数=PARAM]
    ctx->service.type = GetParam();
    ctx->send_window.next_seq = 30U; // [状態] - 番号 0 から 29 までを送った、param の種別の送信者を用意する。

    // Pre-Assert

    // Act
    const int first_ret = acceptNotice(1U, 0U, 20U); // [手順] - 20 の手前まで受け取ったことを知らせる通知を受ける。
    const int undelivered_first = cplat_atomic_load_i32(&ctx->has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE);

    // [手順] - 続けて 30 の手前まで進み、途中のデータを渡せなかった印のある通知を受ける。
    const int second_ret = acceptNotice(1U, 0U, 30U, static_cast<uint8_t>(POTR_FLOW_CONTROL_REASON_SKIPPED));

    // Assert
    const potr_internal_delivery &delivery =
        (GetParam() == POTR_TYPE_UNICAST) ? ctx->delivery : ctx->receivers->delivery;
    EXPECT_EQ(POTR_OK, first_ret);   // [確認_正常系 回数=PARAM] - 1 個目の通知を受理すること。
    EXPECT_EQ(0, undelivered_first); // [確認_正常系 回数=PARAM] - 続きを受け取った通知では、未達を記録しないこと。
    EXPECT_EQ(POTR_OK, second_ret);  // [確認_正常系 回数=PARAM] - 印のある通知を受理すること。
    EXPECT_EQ(30U, delivery.confirmed_seq); // [確認_正常系 回数=PARAM] - 確かめた番号が 30 へ進むこと。

    // [確認_異常系 回数=PARAM] - 最後まで届いていても、未達を記録すること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx->has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown 回数=PARAM]

// 途中から加わった受信者を未達にせず、unicast で確かめる前に相手が替わった場合だけ未達にすることの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_F(receiverReportRangeTest, joining_receiver_is_not_undelivered_but_replaced_peer_is)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportRangeTest.SetUp]
    ctx->send_window.next_seq = 30U; // [状態] - 番号 0 から 29 までを送った multicast の送信者を用意する。

    // Pre-Assert

    // Act
    (void)acceptNotice(1U, 0U, 20U);

    // [手順] - multicast で、番号 25 から受け取り始めた 2 個目の受信者の通知を受ける。
    (void)acceptNotice(2U, 25U, 26U);
    const int undelivered_shared = cplat_atomic_load_i32(&ctx->has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE);
    ctx->service.type = POTR_TYPE_UNICAST;
    (void)acceptNotice(3U, 0U, 20U);
    (void)acceptNotice(4U, 20U, 22U); // [手順] - unicast で、続きの 20 から受け取り始めた別のセッションの通知を受ける。
    const int undelivered_continued = cplat_atomic_load_i32(&ctx->has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE);
    (void)acceptNotice(5U, 25U, 26U); // [手順] - 22 から 24 までを飛ばした、さらに別のセッションの通知を受ける。
    const int undelivered_replaced = cplat_atomic_load_i32(&ctx->has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE);

    // Assert
    EXPECT_EQ(0, undelivered_shared);    // [確認_正常系] - 途中から加わった受信者では、未達を記録しないこと。
    EXPECT_EQ(0, undelivered_continued); // [確認_正常系] - 続きから受け取り始めた相手では、未達を記録しないこと。
    EXPECT_EQ(1, undelivered_replaced);  // [確認_異常系] - 飛ばした番号があれば、未達を記録すること。
}
// [サブ手順参照 名前=receiverReportRangeTest.TearDown]
