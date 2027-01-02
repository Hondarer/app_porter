/**
 *******************************************************************************
 *  @file           potrFlowControlTraceTest.cc
 *  @brief          受信側が、通信記録を理由に抑制を要求し、解除する動作を検証します。
 *
 *  記録による抑制の状態は、potr_internal_trace_recorder_is_suppressing() の mock で与えます。
 *  フロー制御パケットの組み立ては Mock_porter で置き換え、状態、送出上限、理由を記録します。
 *******************************************************************************
 */
#include <cplat/base/macro.h>
#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/potr_context.h>
#include <porter/potr_flow_control.h>
#include <porter/protocol/packet.h>
#include <porter/trace/trace_recorder.h>
#include <cplat/net/byteorder.h>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace testing;

namespace
{
const uint8_t kSuppress = (uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS;
const uint8_t kResume = (uint8_t)POTR_FLOW_CONTROL_STATE_RESUME;
const uint8_t kUnlimited = (uint8_t)POTR_FLOW_CONTROL_STATE_UNLIMITED;
const uint8_t kCapacity = (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY;
const uint8_t kTrace = (uint8_t)POTR_FLOW_CONTROL_REASON_TRACE;
const uint8_t kNoSendLimit = (uint8_t)POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT;
const uint8_t kBoth = (uint8_t)(POTR_FLOW_CONTROL_REASON_CAPACITY | POTR_FLOW_CONTROL_REASON_TRACE);
const uint8_t kPending = (uint8_t)POTR_FLOW_CONTROL_REASON_PENDING;
const uint8_t kTraceWithoutLimit = (uint8_t)(POTR_FLOW_CONTROL_REASON_TRACE | POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT);
const uint32_t kSenderSessionId = 1U; // 採用している送信者のセッション識別子
const uint32_t kOwnSessionId = 0x77U; // 受信者自身のセッション識別子

// 送出したフロー制御パケットの内容
struct sent_packet
{
    uint32_t send_limit;
    uint8_t state;
    uint8_t reasons;
    uint8_t padding[2]; // 構造体の末尾を 4 バイト境界にそろえるためのパディング

    bool operator==(const sent_packet &other) const
    {
        return state == other.state && send_limit == other.send_limit && reasons == other.reasons;
    }
};

void PrintTo(const sent_packet &, std::ostream *);
void PrintTo(const sent_packet &p, std::ostream *os)
{
    *os << "{state=" << (unsigned)p.state << " limit=" << p.send_limit << " reasons=" << (unsigned)p.reasons << "}";
}

sent_packet Sent(uint8_t state, uint32_t send_limit, uint8_t reasons)
{
    return sent_packet{send_limit, state, reasons, {}};
}

cplat_monotonic_time from_ms(uint64_t milliseconds)
{
    return cplat_monotonic_time{static_cast<int64_t>(milliseconds / 1000U),
                                static_cast<int64_t>(milliseconds % 1000U) * 1000000};
}

cplat_timespan span_ms(int64_t milliseconds)
{
    return cplat_timespan{milliseconds / 1000, (milliseconds % 1000) * 1000000};
}
} // namespace

class potrFlowControlTraceTest : public Test
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx;
    cplat_monotonic_time now_at = from_ms(1000U);
    cplat_utc_time sender_ts = {100, 5};
    std::vector<sent_packet> sent; // 送出したフロー制御パケットの履歴
    int suppressing = 0;           // 記録による抑制中か
    int recording = 1;             // 記録を受け付けているか
    void *offered = nullptr;       // recorder が用意した、受け取られていない資源

    // [サブ手順 名前=potrFlowControlTraceTest.SetUp]
    void SetUp() override
    {
        memset(&ctx, 0, sizeof(ctx));

        // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
        cplat_local_lock_create(&ctx.send_window_mutex);

        // [状態] - unicast の受信者で、容量 1000 (要求のしきい値 800、解除のしきい値 600)、max_payload 100、再送周期 200 [ms] とし、通信記録を使う。
        ctx.service.type = POTR_TYPE_UNICAST;
        ctx.service.service_id = 1;
        ctx.service.src_port = 5000;
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.n_path = 1;
        ctx.sock[0] = 5;
        ctx.src_addr_resolved[0] = 0x0100007FU;
        ctx.dest_addr[0].address = 0x0200007FU;
        ctx.dest_addr[0].port = cplat_hton16(6000);
        ctx.session_id = kOwnSessionId;
        ctx.session_ts.tv_sec = 200;
        ctx.session_ts.tv_nsec = 7;
        ctx.peer_session_known = 1;
        ctx.peer_session_id = kSenderSessionId;
        ctx.peer_session_ts = sender_ts;
        ctx.flow_control_config.capacity = 1000U;
        ctx.flow_control_config.suppress_percent = 80U;
        ctx.flow_control_config.resume_percent = 60U;
        ctx.flow_control_config.request_interval = span_ms(200);
        ctx.flow_control_config.request_lifetime = span_ms(1000);
        ctx.global.max_payload = 100U;
        ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&suppressing);

        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = now_at;
                    return CPLAT_OK;
                }); // [状態] - 現在時刻を now_at で制御する。
        ON_CALL(mock_porter, potr_internal_trace_recorder_is_suppressing(ctx.trace_recorder))
            .WillByDefault([this](const potr_internal_trace_recorder *)
                           { return suppressing; }); // [状態] - 記録による抑制の状態を suppressing で制御する。
        ON_CALL(mock_porter, potr_internal_trace_recorder_is_recording(ctx.trace_recorder))
            .WillByDefault([this](const potr_internal_trace_recorder *)
                           { return recording; }); // [状態] - 記録を受け付けているかを recording で制御する。
        ON_CALL(mock_porter, potr_internal_trace_recorder_take_request_resource(ctx.trace_recorder))
            .WillByDefault(
                [this](potr_internal_trace_recorder *)
                {
                    void *taken = offered;
                    offered = nullptr;
                    return taken;
                }); // [状態] - recorder が用意した資源を 1 回だけ渡す。
        ON_CALL(mock_porter, potr_internal_packet_build_flow_control(_, _, _, _, _, _, _, _))
            .WillByDefault(
                [this](potr_packet *packet, const potr_internal_packet_session_hdr *, uint8_t *payload, uint8_t state,
                       uint32_t send_limit, uint8_t reasons, uint32_t, uint32_t)
                {
                    sent.push_back(Sent(state, send_limit, reasons));
                    memset(payload, 0, POTR_FLOW_CONTROL_PAYLOAD_SIZE);
                    payload[0] = state;
                    memset(packet, 0, POTR_PACKET_HEADER_SIZE);
                    packet->payload = payload;
                    packet->payload_size = cplat_hton16((uint16_t)POTR_FLOW_CONTROL_PAYLOAD_SIZE);
                    return POTR_OK;
                }); // [状態] - 状態、送出上限、理由を記録し、封緘できる最小のパケットを組み立てる。

        // [状態] - 送出は成功する。
        ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _)).WillByDefault(Return(POTR_OK));
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrFlowControlTraceTest.TearDown]
    void TearDown() override
    {
        potr_internal_flow_control_stop(&ctx);
        cplat_local_lock_dispose(ctx.send_window_mutex);
        ctx.send_window_mutex = nullptr;

        if (ctx.tcp_send_mutex[0] != nullptr)
        {
            cplat_local_lock_dispose(ctx.tcp_send_mutex[0]);
            ctx.tcp_send_mutex[0] = nullptr;
        }
    }
    // [サブ手順終了]

    void received(uint32_t next_seq, int data_packet = 1, uint32_t session_id = kSenderSessionId)
    {
        potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, session_id, &sender_ts, next_seq, data_packet, 0U);
    }

    int admit(size_t size)
    {
        return potr_internal_flow_control_admit(&ctx, POTR_PEER_NA, kSenderSessionId, &sender_ts, size);
    }

    void tick_at(uint64_t milliseconds)
    {
        now_at = from_ms(milliseconds);
        potr_internal_flow_control_tick(&ctx, now_at);
    }

    // 送出の履歴を取り出して消す。
    std::vector<sent_packet> take_sent()
    {
        std::vector<sent_packet> result = sent;
        sent.clear();

        return result;
    }

    // TCP の受信側で、容量を設定せず、「上限なし」を知らせる構成にする。
    void enable_tcp_without_limit()
    {
        ctx.service.type = POTR_TYPE_TCP;
        ctx.flow_control_config.capacity = 0U;
        ctx.tcp_conn_fd[0] = (cplat_socket)7;
        cplat_local_lock_create(&ctx.tcp_send_mutex[0]);
        ON_CALL(mock_porter, potr_internal_tcp_send_all_locked(_, _, _, _, _, _)).WillByDefault(Return(POTR_OK));
    }

    // multicast の受信者で、容量も OS の受信バッファーに基づく送出上限も使わない構成にする。
    void enable_multicast_without_limit()
    {
        ctx.service.type = POTR_TYPE_MULTICAST;
        ctx.flow_control_config.capacity = 0U;
        ctx.flow_control_config.receive_buffer_percent = 0U;
    }
};

// 理由の組が変わるたびに、その時点の理由と従来の式の送出上限を載せて 1 回送り、すべての理由が解けた場合だけ解除を送ることの確認
// potr-req: id=POTR-TRACE-FUNC-039; uuid=f48c5688-db77-4528-8493-f82bdf623cb2
// potr-req: id=POTR-TRACE-FUNC-052; uuid=984f715f-2a7f-43d3-b481-f6bcb0924567
// potr-req: id=POTR-TRACE-FUNC-054; uuid=b943c656-4fa5-4233-b3a3-76960beb38f1
// potr-req: id=POTR-TRACE-FUNC-041; uuid=9df99205-34e5-4f19-8b83-76031973088b
TEST_F(potrFlowControlTraceTest, reason_changes_are_sent_once_and_resume_only_when_all_cleared)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTraceTest.SetUp]
    // [状態確認] - 資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(10U, 0);
    (void)take_sent(); // [状態] - 送信者を採用し、次に受信する通番を 10、最初の通知を送出済みにする。

    // Pre-Assert
    // Act
    suppressing = 1;
    tick_at(1010U);
    std::vector<sent_packet> trace_on = take_sent(); // [手順] - 記録による抑制が始まった後に、周期処理を行う。
    int ret_admit = admit(900U);
    std::vector<sent_packet> capacity_on = take_sent(); // [手順] - 占有量を 900 にし、要求のしきい値を超えさせる。
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 400U);
    std::vector<sent_packet> capacity_off = take_sent(); // [手順] - 占有量を 500 にし、解除のしきい値を下回らせる。
    suppressing = 0;
    tick_at(1020U);
    std::vector<sent_packet> trace_off = take_sent(); // [手順] - 記録による抑制が解けた後に、周期処理を行う。
    suppressing = 1;
    tick_at(1030U);
    (void)admit(400U);
    (void)take_sent();
    suppressing = 0;
    tick_at(1040U);

    // [手順] - 両方の理由がある状態で、記録による抑制を先に解く。
    std::vector<sent_packet> trace_off_first = take_sent();
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 400U);
    std::vector<sent_packet> capacity_off_last = take_sent(); // [手順] - 占有量を 500 に戻す。
    (void)admit(400U);

    // [手順] - 占有量を 900 にし、容量だけを理由に要求させる。
    std::vector<sent_packet> capacity_on_first = take_sent();
    suppressing = 1;
    tick_at(1050U);
    std::vector<sent_packet> trace_on_last = take_sent(); // [手順] - 要求中に、記録による抑制を加える。

    // Assert
    EXPECT_EQ(POTR_OK, ret_admit); // [確認_正常系] - 容量の範囲の DATA を受け入れること。

    // 占有量が 0 でない間は、どの送出にも処理待ちの印が加わる。
    // [確認_正常系] - 記録だけを理由に、送出上限 19 (10 + 800 ÷ 100 + 1) を載せて 1 回要求すること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 19U, kTrace)}, trace_on);

    // [確認_正常系] - 容量が加わると、占有量から求めた許可数 0 の送出上限と、両方の理由で 1 回要求すること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 10U, kBoth | kPending)}, capacity_on);

    // [確認_正常系] - 容量だけが解けると、解除ではなく、記録だけの要求を 1 回送ること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 14U, kTrace | kPending)}, capacity_off);

    // [確認_正常系] - 最後の理由が解けると、処理待ちの印だけを載せた解除を 1 回送ること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kResume, 14U, kPending)}, trace_off);

    // [確認_正常系] - 記録だけが解けると、容量だけの要求を 1 回送ること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 10U, kCapacity | kPending)}, trace_off_first);

    // [確認_正常系] - 最後に容量が解けると、処理待ちの印だけを載せた解除を 1 回送ること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kResume, 14U, kPending)}, capacity_off_last);

    // [確認_正常系] - 記録による抑制がない間は、容量だけを理由に 1 回要求すること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 10U, kCapacity | kPending)}, capacity_on_first);

    // [確認_正常系] - 容量の要求中に記録が加わると、次の再送を待たずに、両方の理由で 1 回要求すること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 10U, kBoth | kPending)}, trace_on_last);
}
// [サブ手順参照 名前=potrFlowControlTraceTest.TearDown]

// 記録を理由に要求している間は送出上限の更新を単独で送らず、1 系統の再送がその時点の送出上限を運び、解除の後は更新へ戻ることの確認
// potr-req: id=POTR-TRACE-FUNC-055; uuid=27cabd35-b189-43d9-8a6f-c5bc99a36c02
TEST_F(potrFlowControlTraceTest, updates_are_carried_only_by_resent_requests)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTraceTest.SetUp]
    // [状態確認] - 資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(10U, 0);
    suppressing = 1;
    tick_at(1010U);
    (void)take_sent(); // [状態] - 時刻 1010 に、記録を理由に要求した状態にする (送出上限 19、次の再送は 1210)。

    // Pre-Assert
    // Act
    received(18U);
    received(19U);

    // [手順] - 知らせた範囲の半分以上と、送出上限までを受信する。
    std::vector<sent_packet> while_requesting = take_sent();
    tick_at(1209U);
    std::vector<sent_packet> before_interval = take_sent(); // [手順] - 再送周期の直前に、周期処理を行う。
    tick_at(1210U);
    std::vector<sent_packet> at_interval = take_sent(); // [手順] - 再送周期ちょうどに、周期処理を行う。
    (void)admit(900U);
    (void)take_sent();
    tick_at(1300U);

    // [手順] - 容量の要求が加わった後、次の再送の前に周期処理を行う。
    std::vector<sent_packet> before_second = take_sent();
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 900U);
    suppressing = 0;
    tick_at(1310U);
    (void)take_sent();
    received(24U);
    std::vector<sent_packet> after_resume = take_sent(); // [手順] - 解除の後に、知らせた範囲の半分以上を受信する。

    // Assert
    EXPECT_TRUE(while_requesting.empty()); // [確認_正常系] - 要求中は、送出上限の更新を送らないこと。
    EXPECT_TRUE(before_interval.empty());  // [確認_正常系] - 再送周期の前は、要求を送り直さないこと。

    // [確認_正常系] - 再送は、次に受信する通番 19 から従来の式で求めた送出上限 28 を運ぶこと。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 28U, kTrace)}, at_interval);
    EXPECT_TRUE(before_second.empty()); // [確認_正常系] - 理由が 2 つでも、再送の予定が 1 つであること。

    // [確認_正常系] - 解除の後は、送出上限の更新 (24 + 9) を送ること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kResume, 33U, 0U)}, after_resume);
}
// [サブ手順参照 名前=potrFlowControlTraceTest.TearDown]

// 次に受信する通番が分からない間は、記録だけの要求と解除に送出上限を運ばない印を立て、容量を理由に含む要求には印を立てないことの確認
// potr-req: id=POTR-TRACE-FUNC-056; uuid=9d9ef55f-c89d-4072-ac62-26b92185e8b4
TEST_F(potrFlowControlTraceTest, unknown_sequence_uses_no_send_limit_mark)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTraceTest.SetUp]
    // [状態確認] - 資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));

    // [状態] - 相手から 1 件も受信していない状態にする。
    // Pre-Assert
    // Act
    suppressing = 1;
    tick_at(1010U);
    std::vector<sent_packet> trace_on = take_sent(); // [手順] - 記録による抑制が始まった後に、周期処理を行う。
    suppressing = 0;
    tick_at(1020U);
    std::vector<sent_packet> trace_off = take_sent(); // [手順] - 記録による抑制が解けた後に、周期処理を行う。
    suppressing = 1;
    tick_at(1030U);
    (void)take_sent();
    (void)admit(900U);

    // [手順] - 通番を受け取る前に、占有量が要求のしきい値を超える。
    std::vector<sent_packet> with_capacity = take_sent();
    received(1U, 0);
    std::vector<sent_packet> first_notice = take_sent(); // [手順] - 次に受信する通番が 1 と分かる。

    // Assert
    // [確認_正常系] - 送出上限を運ばない印を立て、送出上限の欄を 0 にして要求すること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 0U, kTraceWithoutLimit)}, trace_on);

    // [確認_正常系] - 送出上限を運ばない印だけを立て、送出上限の欄を 0 にして解除すること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kResume, 0U, kNoSendLimit)}, trace_off);

    // [確認_正常系] - 容量を理由に含む要求では、送出上限を運ばない印を立てずに、両方の理由と処理待ちの印を載せること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 0U, kBoth | kPending)}, with_capacity);

    // [確認_正常系] - 最初の通知が、送出上限 1、両方の理由、処理待ちの印を載せた要求であること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 1U, kBoth | kPending)}, first_notice);
}
// [サブ手順参照 名前=potrFlowControlTraceTest.TearDown]

// 送出上限を使わない TCP の受信側では、要求と解除に送出上限を運ばない印を立て、最初の通知は要求中も「上限なし」であることの確認
// potr-req: id=POTR-TRACE-FUNC-056; uuid=9d9ef55f-c89d-4072-ac62-26b92185e8b4
TEST_F(potrFlowControlTraceTest, unlimited_receiver_requests_without_limit)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTraceTest.SetUp]
    enable_tcp_without_limit(); // [状態] - 容量が 0 の TCP の受信側とし、TCP の送出は成功させる。

    // [状態確認] - 送出上限を使わない受信側の資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));

    // Pre-Assert
    // Act
    suppressing = 1;
    tick_at(1010U);
    std::vector<sent_packet> trace_on = take_sent(); // [手順] - 記録による抑制が始まった後に、周期処理を行う。
    received(10U);
    std::vector<sent_packet> first_notice = take_sent(); // [手順] - 要求中に、最初の DATA を受信する。
    tick_at(1210U);
    std::vector<sent_packet> resent = take_sent(); // [手順] - 再送周期が経過した時点で、周期処理を行う。
    suppressing = 0;
    tick_at(1220U);
    std::vector<sent_packet> trace_off = take_sent(); // [手順] - 記録による抑制が解けた後に、周期処理を行う。

    // Assert
    // [確認_正常系] - 送出上限を運ばない要求を送ること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 0U, kTraceWithoutLimit)}, trace_on);

    // [確認_正常系] - 最初の通知は「上限なし」であること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kUnlimited, 0U, 0U)}, first_notice);

    // [確認_正常系] - 再送も、送出上限を運ばない要求であること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 0U, kTraceWithoutLimit)}, resent);

    // [確認_正常系] - 送出上限を運ばない解除を送ること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kResume, 0U, kNoSendLimit)}, trace_off);
}
// [サブ手順参照 名前=potrFlowControlTraceTest.TearDown]

// 要求中に相手のセッションが変わった場合に、次の周期処理で待たずに要求し直すことの確認
TEST_F(potrFlowControlTraceTest, new_sender_session_is_requested_without_waiting_for_interval)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTraceTest.SetUp]
    enable_tcp_without_limit(); // [状態] - 容量が 0 の TCP の受信側とし、TCP の送出は成功させる。

    // [状態確認] - 送出上限を使わない受信側の資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(10U);
    suppressing = 1;
    tick_at(1010U);
    (void)take_sent(); // [状態] - 時刻 1010 に、送信者 1 へ要求した状態にする (次の再送は 1210)。

    // Pre-Assert
    // Act
    received(1U, 1, 2U);
    std::vector<sent_packet> on_adopt = take_sent(); // [手順] - 新しいセッション 2 の送信者から DATA を受信する。
    tick_at(1020U);
    std::vector<sent_packet> next_tick = take_sent(); // [手順] - 再送周期の前に、周期処理を行う。

    // Assert
    // [確認_正常系] - 新しい送信者への最初の通知が「上限なし」であること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kUnlimited, 0U, 0U)}, on_adopt);

    // [確認_正常系] - 次の周期処理で、記録を理由とする要求を送ること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 0U, kTraceWithoutLimit)}, next_tick);
}
// [サブ手順参照 名前=potrFlowControlTraceTest.TearDown]

// 容量の超過で切断した双方向の相手へは記録を理由とする要求を送らず、受信を再開した後の周期処理で要求することの確認
TEST_F(potrFlowControlTraceTest, refused_peer_is_not_requested_until_reception_restarts)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTraceTest.SetUp]
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;

    // [状態確認] - 双方向の受信側の資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(10U, 0);
    (void)admit(900U);

    // [状態確認] - 容量を超える DATA で、相手を切断する状態になること。
    ASSERT_EQ(POTR_ERR_FULL, admit(200U));
    (void)take_sent();

    // Pre-Assert
    // Act
    suppressing = 1;
    tick_at(1010U);
    std::vector<sent_packet> while_refused = take_sent(); // [手順] - 受信を再開しない間に、記録による抑制を始める。
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 900U);
    tick_at(1020U);
    std::vector<sent_packet> after_restart = take_sent(); // [手順] - 占有量を 0 に戻して受信を再開し、周期処理を行う。

    // Assert
    EXPECT_TRUE(while_refused.empty()); // [確認_正常系] - 切断した相手へ要求を送らないこと。

    // [確認_正常系] - 受信を再開した後の周期処理で、記録を理由に 1 回要求すること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 19U, kTrace)}, after_restart);
}
// [サブ手順参照 名前=potrFlowControlTraceTest.TearDown]

// TCP のフレームごとの反映が、抑制の状態が変わったときだけ、要求と解除を 1 回ずつ送ることの確認
TEST_F(potrFlowControlTraceTest, sync_trace_sends_only_on_change)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTraceTest.SetUp]
    // [状態確認] - 資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(10U, 0);
    (void)take_sent();

    // Pre-Assert
    // Act
    potr_internal_flow_control_sync_trace(&ctx);
    std::vector<sent_packet> idle = take_sent(); // [手順] - 抑制していない間に呼び出す。

    // [手順] - 抑制が始まった後に 2 回呼び出す。
    suppressing = 1;
    potr_internal_flow_control_sync_trace(&ctx);
    potr_internal_flow_control_sync_trace(&ctx);
    std::vector<sent_packet> on = take_sent();

    // [手順] - 抑制が解けた後に 2 回呼び出す。
    suppressing = 0;
    potr_internal_flow_control_sync_trace(&ctx);
    potr_internal_flow_control_sync_trace(&ctx);
    std::vector<sent_packet> off = take_sent();
    ctx.trace_recorder = nullptr;
    suppressing = 1;
    potr_internal_flow_control_sync_trace(&ctx);
    std::vector<sent_packet> without_recorder = take_sent(); // [手順] - 通信記録を使わないサービスとして呼び出す。

    // Assert
    EXPECT_TRUE(idle.empty()); // [確認_正常系] - 抑制していない間は、何も送らないこと。

    // [確認_正常系] - 抑制が始まった時点で、1 回だけ要求すること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 19U, kTrace)}, on);

    // [確認_正常系] - 抑制が解けた時点で、1 回だけ解除すること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kResume, 19U, 0U)}, off);
    EXPECT_TRUE(without_recorder.empty()); // [確認_正常系] - 通信記録を使わないサービスでは、何も送らないこと。
}
// [サブ手順参照 名前=potrFlowControlTraceTest.TearDown]

// 送出上限を使わない multicast の受信者が、記録の間だけ資源を持ち、要求と解除だけを送り、上限なしと問い合わせへの応答を送らないことの確認
// potr-req: id=POTR-TRACE-FUNC-050; uuid=0bbe8429-bcee-4fdd-a9db-a3a9bdf32b7d
TEST_F(potrFlowControlTraceTest, multicast_receiver_without_limit_sends_only_trace_requests)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTraceTest.SetUp]
    enable_multicast_without_limit();

    // [状態確認] - potr_internal_flow_control_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));

    // [状態確認] - 容量も送出上限も使わない multicast の受信者では、開くときに資源を生成しないこと。
    ASSERT_EQ(nullptr, ctx.flow_control);
    const potr_internal_trace_request_resource_ops *ops = potr_internal_flow_control_trace_resource_ops(&ctx);
    ASSERT_NE(nullptr, ops); // [状態確認] - 記録に合わせて資源を用意する処理が返ること。
    offered = ops->create();
    ASSERT_NE(nullptr, offered); // [状態確認] - 資源を確保できること。

    // [状態] - recorder が資源を用意し、記録の受付をまだ始めていない状態にする。
    uint8_t query_payload[POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_SIZE] = {
        (uint8_t)POTR_FLOW_CONTROL_STATE_QUERY, 1U};
    potr_packet query = {};
    query_payload[POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_UTC_SEC_OFF + 7U] = 200U;
    query_payload[POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_ID_OFF + 3U] = (uint8_t)kOwnSessionId;
    query_payload[POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_UTC_NSEC_OFF + 7U] = 7U;
    query.flags = POTR_FLAG_FLOW_CONTROL;
    query.session_id = kSenderSessionId;
    query.session_tv_sec = sender_ts.tv_sec;
    query.session_tv_nsec = (int32_t)sender_ts.tv_nsec;
    query.ack_num = 256U;
    query.payload = query_payload;
    query.payload_size = (uint16_t)sizeof(query_payload);
    recording = 0;

    // Pre-Assert
    // Act
    potr_internal_flow_control_sync_trace_resource(&ctx, now_at);

    // [手順] - 受付を始める前に反映する。
    int attached_before_recording = static_cast<int>(ctx.flow_control != nullptr);
    recording = 1;
    potr_internal_flow_control_sync_trace_resource(&ctx, now_at);
    int attached = static_cast<int>(ctx.flow_control != nullptr); // [手順] - 受付を始めた後に反映する。
    received(10U);
    received(60U);
    potr_internal_flow_control_on_packet(&ctx, nullptr, &query);
    tick_at(1005U);
    uint32_t report_limit = 0U;
    uint32_t report_allowance = 0U;
    int has_report_limit = potr_internal_flow_control_report_limit(&ctx, &report_limit, &report_allowance);

    // [手順] - 抑制していない間に、DATA と、自身を載せた問い合わせを受ける。
    std::vector<sent_packet> idle = take_sent();
    suppressing = 1;
    tick_at(1010U);
    std::vector<sent_packet> trace_on = take_sent(); // [手順] - 記録による抑制が始まった後に、周期処理を行う。
    suppressing = 0;
    recording = 0;
    potr_internal_flow_control_sync_trace_resource(&ctx, now_at);
    std::vector<sent_packet> stopped = take_sent(); // [手順] - 記録が止まった後に反映する。

    // Assert
    EXPECT_EQ(0, attached_before_recording); // [確認_正常系] - 受付を始めるまで、資源を受け取らないこと。
    EXPECT_EQ(1, attached);                  // [確認_正常系] - 受付を始めた後に、資源を受け取ること。
    EXPECT_TRUE(idle.empty());               // [確認_正常系] - 上限なし、最初の通知、問い合わせへの応答を送らないこと。
    EXPECT_EQ(0, has_report_limit);          // [確認_正常系] - 受信報告に載せる送出上限がないこと。

    // [確認_正常系] - 送出上限を運ばない要求を送ること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kSuppress, 0U, kTraceWithoutLimit)}, trace_on);

    // [確認_正常系] - 記録が止まった時点で、送出上限を運ばない解除を送ること。
    EXPECT_EQ(std::vector<sent_packet>{Sent(kResume, 0U, kNoSendLimit)}, stopped);
    EXPECT_EQ(nullptr, ctx.flow_control); // [確認_正常系] - 解除の後に、資源を解放すること。
}
// [サブ手順参照 名前=potrFlowControlTraceTest.TearDown]

// 記録に合わせて資源を用意する処理が、送出上限を使わない multicast と broadcast の受信者だけに返ることの確認
TEST_F(potrFlowControlTraceTest, trace_resource_is_needed_only_without_existing_resource)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTraceTest.SetUp]
    struct Case
    {
        potr_type type;
        potr_role role;
        int expected;
    };

    // [状態] - 7 通りの種別と役割と、容量を設定した multicast の受信者を用意する。
    const Case cases[] = {
        {POTR_TYPE_MULTICAST, POTR_ROLE_RECEIVER, 1},     {POTR_TYPE_BROADCAST, POTR_ROLE_RECEIVER, 1},
        {POTR_TYPE_MULTICAST, POTR_ROLE_SENDER, 0},       {POTR_TYPE_MULTICAST_RAW, POTR_ROLE_RECEIVER, 0},
        {POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER, 0},       {POTR_TYPE_TCP, POTR_ROLE_RECEIVER, 0},
        {POTR_TYPE_UNICAST_BIDIR_N1, POTR_ROLE_SENDER, 0}};
    const size_t case_count = CPLAT_COUNTOF(cases);
    int actual[CPLAT_COUNTOF(cases)] = {};
    int with_capacity;

    // Pre-Assert
    // Act
    for (size_t i = 0U; i < case_count; i++)
    {
        ctx.service.type = cases[i].type;
        ctx.role = cases[i].role;
        actual[i] = static_cast<int>(potr_internal_flow_control_trace_resource_ops(&ctx) != nullptr);
    }

    // [手順] - 資源を生成していない状態で、7 通りの種別と役割の処理を取得する (ループ 7 回)。
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.role = POTR_ROLE_RECEIVER;

    // [状態確認] - 容量を設定した multicast の受信者の資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));

    // [手順] - 資源を生成した状態で、処理を取得する。
    with_capacity = static_cast<int>(potr_internal_flow_control_trace_resource_ops(&ctx) != nullptr);

    // Assert
    for (size_t i = 0U; i < case_count; i++)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(cases[i].expected, actual[i]); // [確認_正常系] - 条件ごとの期待値と一致すること。(確認 7 回)
    }

    EXPECT_EQ(0, with_capacity); // [確認_正常系] - 開くときに資源を生成した受信者には返らないこと。
}
// [サブ手順参照 名前=potrFlowControlTraceTest.TearDown]

// 容量を設定していない受信側の占有量の減算が、記録に合わせて付け外しする資源を参照しないことの確認
TEST_F(potrFlowControlTraceTest, release_does_not_touch_resource_without_capacity)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTraceTest.SetUp]
    enable_multicast_without_limit();

    // [状態] - 資源のポインターを、参照できない値にする。
    ctx.flow_control = reinterpret_cast<struct potr_internal_flow_control *>(static_cast<uintptr_t>(8U));

    // Pre-Assert
    // Act
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 100U); // [手順] - 通知スレッドと同じく、占有量を減算する。
    ctx.flow_control = nullptr;

    // Assert
    EXPECT_TRUE(sent.empty()); // [確認_正常系] - 資源を参照せずに戻り、何も送らないこと。
}
// [サブ手順参照 名前=potrFlowControlTraceTest.TearDown]
