#include "potrSendThreadQueueFixture.h"

#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{

/** 再送を渡す時点で、送信スレッドが何をしているかです。 */
enum class ResendWait
{
    kIdle,        /* 空の送信キューで待つ */
    kFlowControl, /* 相手のフロー制御で待つ */
    kTrace,       /* 自局の通信記録による抑制で待つ */
    kPacking,     /* パッキングで待ち合わせる */
    kDeferredPeer /* N:1 で、止まっている相手あてのエントリを保留している */
};

struct ResendWaitParam
{
    const char *name;
    ResendWait wait;
    potr_type type;
    size_t expected_new; /* 再送の後に送る、新しい DATA の数 */
};

void PrintTo(const ResendWaitParam &, std::ostream *);
void PrintTo(const ResendWaitParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", new data: " << p.expected_new;
}

} // namespace

class potrSendThreadResendTest : public potrSendThreadQueueFixture
{
};

class potrSendThreadResendWaitTest : public potrSendThreadResendTest, public WithParamInterface<ResendWaitParam>
{
};

// 渡された再送を、新しい DATA より先に、古い通番から 1 回ずつ送り、再送の印と、再送した時刻を残すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_F(potrSendThreadResendTest, resends_from_oldest_before_new_data)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    hold_sent(3U);      // [状態] - 通番 0、1、2 の DATA を送り終えた状態にする。
    push_message(100U); // [状態] - 新しいメッセージを 1 件登録する。

    // [状態] - 5 ミリ秒の時点で、通番 2、0、2 の順に再送を渡しておく。
    now_ns_ = 5 * kMs;
    request_resend(2U);
    request_resend(0U);
    request_resend(2U);

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - sent_seqs() の戻り値が、0、2、3 の順であること。
    EXPECT_EQ((std::vector<uint32_t>{0U, 2U, 3U}), sent_seqs());
    ASSERT_EQ(3U, sent_.size());                   // [確認_正常系] - sent_.size() の戻り値が 3 であること。
    EXPECT_EQ(1, sent_[0].retransmit);             // [確認_正常系] - sent_[0].retransmit が 1 であること。
    EXPECT_EQ(1, sent_[1].retransmit);             // [確認_正常系] - sent_[1].retransmit が 1 であること。
    EXPECT_EQ(0, sent_[2].retransmit);             // [確認_正常系] - sent_[2].retransmit が 0 であること。
    EXPECT_NE(sent_[0].counter, sent_[1].counter); // [確認_正常系] - 再送ごとに、違う送出番号で封緘すること。
    const potr_internal_response_record *first = potr_internal_window_send_resend_record(&ctx_.send_window, 0U);
    const potr_internal_response_record *second = potr_internal_window_send_resend_record(&ctx_.send_window, 2U);
    ASSERT_NE(nullptr, first);  // [確認_正常系] - 通番 0 に、再送した記録があること。
    ASSERT_NE(nullptr, second); // [確認_正常系] - 通番 2 に、再送した記録があること。

    // [確認_正常系] - first->sent_at が、再送した 5 ミリ秒の時点であること。
    EXPECT_EQ(5 * kMs, first->sent_at.tv_nsec);
    EXPECT_EQ(5 * kMs, second->sent_at.tv_nsec); // [確認_正常系] - second->sent_at が、5 ミリ秒の時点であること。

    // [確認_正常系] - 再送していない通番 1 に、記録がないこと。
    EXPECT_EQ(nullptr, potr_internal_window_send_resend_record(&ctx_.send_window, 1U));
    EXPECT_EQ(0, ctx_.send_queue.resend_active); // [確認_正常系] - ctx_.send_queue.resend_active が 0 であること。
}

namespace
{

/** 再送の記録を確かめる、通信種別と経路の数です。 */
struct ResendRecordParam
{
    const char *name;
    potr_type type;
    int n_paths;
};

void PrintTo(const ResendRecordParam &, std::ostream *);
void PrintTo(const ResendRecordParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", n_paths: " << p.n_paths;
}

} // namespace

class potrSendThreadResendRecordTest : public potrSendThreadResendTest, public WithParamInterface<ResendRecordParam>
{
};

// 再送するたびに、最後の経路で使った送出番号と、送った経路の数を、失われた再送を見分けるために残すことの確認
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_P(potrSendThreadResendRecordTest, records_last_counter_and_path_count)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread 回数=PARAM]
    const ResendRecordParam &param = GetParam();
    const size_t n_paths = static_cast<size_t>(param.n_paths);
    use_type(param.type);
    use_paths(param.n_paths); // [状態] - 通信種別を param.type、経路の数を param.n_paths とする。
    potr_internal_peer_context *peer = nullptr;
    const potr_internal_window *window = &ctx_.send_window;

    if (ctx_.is_multi_peer != 0)
    {
        peer = &peers_[1];
        window = &peers_[1].send_window;
    }

    hold_sent(2U, peer);
    request_resend(0U, peer); // [状態] - 送り終えた通番 0、1 の DATA の再送を渡す。
    request_resend(1U, peer);

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    ASSERT_EQ(2U * n_paths, sent_.size()); // [確認_正常系] - 2 件の再送を、すべての経路へ送ること。

    for (size_t i = 0U; i < 2U; i++)
    {
        SCOPED_TRACE(i);

        const potr_internal_response_record *record =
            potr_internal_window_send_resend_record(window, static_cast<uint32_t>(i));

        ASSERT_NE(nullptr, record); // [確認_正常系 回数=2] - 再送した通番に、記録があること。

        // [確認_正常系 回数=2] - 記録した通番が、再送した通番と一致すること。
        EXPECT_EQ(static_cast<uint32_t>(i), record->seq_num);

        // [確認_正常系 回数=2] - 記録した送出番号が、最後の経路へ送ったパケットの番号と一致すること。
        EXPECT_EQ(sent_[(i + 1U) * n_paths - 1U].counter, record->counter.lo);
        EXPECT_EQ(0U, record->counter.hi); // [確認_正常系 回数=2] - 記録した送出番号の上位が 0 であること。

        // [確認_正常系 回数=2] - 記録した経路の数が、param.n_paths と一致すること。
        EXPECT_EQ(static_cast<uint32_t>(param.n_paths), record->path_count);
    }
}

INSTANTIATE_TEST_SUITE_P(Paths, potrSendThreadResendRecordTest,
                         Values(ResendRecordParam{"unicast_1_path", POTR_TYPE_UNICAST, 1},
                                ResendRecordParam{"unicast_2_paths", POTR_TYPE_UNICAST, 2},
                                ResendRecordParam{"multicast_2_paths", POTR_TYPE_MULTICAST, 2},
                                ResendRecordParam{"broadcast_2_paths", POTR_TYPE_BROADCAST, 2},
                                ResendRecordParam{"bidir_2_paths", POTR_TYPE_UNICAST_BIDIR, 2},
                                ResendRecordParam{"n1_2_paths", POTR_TYPE_UNICAST_BIDIR_N1, 2}),
                         [](const TestParamInfo<ResendRecordParam> &param_info)
                         { return std::string(param_info.param.name); });

// 送信スレッドが何を待っていても、渡された再送をすぐに送り、待っている新しい DATA は送らないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
// potr-req: id=POTR-DELIVERY-FUNC-013; uuid=4a3efcd2-189f-4b57-aae2-82304f5ba845
// potr-req: id=POTR-TRACE-FUNC-042; uuid=2f8ab4a2-f128-4419-8765-eaabd05a9bb6
TEST_P(potrSendThreadResendWaitTest, resend_is_sent_while_waiting)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread 回数=PARAM]
    const ResendWaitParam &param = GetParam();
    int suppressed = (param.wait == ResendWait::kFlowControl || param.wait == ResendWait::kDeferredPeer) ? 1 : 0;
    int trace_suppressed = (param.wait == ResendWait::kTrace) ? 1 : 0;
    potr_internal_peer_context *resend_peer = nullptr;
    potr_peer_id waiting_peer = POTR_PEER_NA;
    use_type(param.type); // [状態] - 通信種別を param.type とする。

    if (ctx_.is_multi_peer != 0)
    {
        resend_peer = &peers_[1];
        waiting_peer = peers_[0].peer_id;
    }

    hold_sent(2U, resend_peer); // [状態] - 通番 0、1 の DATA を送り終えた状態にする。

    // [状態] - param.wait に応じて、30 ミリ秒の時点まで、新しい DATA を待たせる状態にする。
    cplat_atomic_store_i32(&ctx_.flow_tracked_peers, suppressed, CPLAT_MEMORY_ORDER_RELAXED);

    if (param.wait == ResendWait::kFlowControl)
    {
        cplat_atomic_store_u64(&ctx_.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD, CPLAT_MEMORY_ORDER_RELAXED);
    }

    if (param.wait == ResendWait::kPacking)
    {
        ctx_.service.pack_wait = potr_time_setting{cplat_timespan{0, 30 * kMs}, POTR_TIME_CONTROL_VALUE, 0U};
    }

    // [状態] - potr_internal_flow_control_suppressed() から、待ち時間に 1 秒を設定して suppressed を返すように既定動作を設定する。
    ON_CALL(mock_porter_, potr_internal_flow_control_suppressed(_, _, _, _))
        .WillByDefault(
            [&suppressed](potr_context *, cplat_monotonic_time, cplat_timespan *wait, uint32_t *)
            {
                *wait = cplat_timespan{1, 0};
                return suppressed;
            });

    // [状態] - potr_internal_flow_control_peer_state() から、待たせるピアには suppressed を、ほかには 0 を返すように既定動作を設定する。
    ON_CALL(mock_porter_, potr_internal_flow_control_peer_state(_, _, _, _, _))
        .WillByDefault([&suppressed, waiting_peer](potr_context *, potr_peer_id id, cplat_monotonic_time, int *,
                                                   uint32_t *) { return (id == waiting_peer) ? suppressed : 0; });

    // [状態] - potr_internal_trace_recorder_is_suppressing() から、trace_suppressed を返すように既定動作を設定する。
    ON_CALL(mock_porter_, potr_internal_trace_recorder_is_suppressing(_))
        .WillByDefault([&trace_suppressed](const potr_internal_trace_recorder *) { return trace_suppressed; });

    if (param.expected_new != 0U)
    {
        push_message(100U, waiting_peer); // [状態] - 待たせる新しいメッセージを、param.expected_new 件登録する。
    }

    at(10 * kMs,
       [this, resend_peer]() { request_resend(1U, resend_peer); }); // [状態] - 10 ミリ秒の時点で、再送を渡す。
    at(30 * kMs,
       [this, &suppressed, &trace_suppressed]()
       {
           suppressed = 0;
           trace_suppressed = 0;
           potr_internal_send_queue_wake_flow(&ctx_.send_queue);
       }); // [状態] - 30 ミリ秒の時点で、待たせる状態を解く。

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 送ったパケットの数が、再送の 1 個と param.expected_new の和であること。
    ASSERT_EQ(1U + param.expected_new, sent_.size());
    EXPECT_EQ(1U, sent_[0].seq);         // [確認_正常系] - sent_[0].seq が 1 であること。
    EXPECT_EQ(1, sent_[0].retransmit);   // [確認_正常系] - sent_[0].retransmit が 1 であること。
    EXPECT_EQ(10 * kMs, sent_[0].at_ns); // [確認_正常系] - 再送を、渡された 10 ミリ秒の時点で送ること。

    for (size_t i = 1U; i < sent_.size(); i++)
    {
        EXPECT_EQ(0, sent_[i].retransmit);   // [確認_正常系] - 後に送ったパケットが、再送でないこと。
        EXPECT_LE(30 * kMs, sent_[i].at_ns); // [確認_正常系] - 新しい DATA を、30 ミリ秒の時点まで送らないこと。
    }
}

INSTANTIATE_TEST_SUITE_P(Waits, potrSendThreadResendWaitTest,
                         Values(ResendWaitParam{"idle", ResendWait::kIdle, POTR_TYPE_UNICAST, 0U},
                                ResendWaitParam{"idle_n1", ResendWait::kIdle, POTR_TYPE_UNICAST_BIDIR_N1, 0U},
                                ResendWaitParam{"flow_control", ResendWait::kFlowControl, POTR_TYPE_UNICAST_BIDIR, 1U},
                                ResendWaitParam{"trace", ResendWait::kTrace, POTR_TYPE_MULTICAST, 1U},
                                ResendWaitParam{"trace_n1", ResendWait::kTrace, POTR_TYPE_UNICAST_BIDIR_N1, 1U},
                                ResendWaitParam{"packing", ResendWait::kPacking, POTR_TYPE_BROADCAST, 1U},
                                ResendWaitParam{"deferred_peer", ResendWait::kDeferredPeer, POTR_TYPE_UNICAST_BIDIR_N1,
                                                1U}),
                         [](const TestParamInfo<ResendWaitParam> &param_info)
                         { return std::string(param_info.param.name); });

// 組み立てた後に印が付いた場合も、新しい DATA を送信ウィンドウに登録する前に再送し、求められた DATA を失わないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_F(potrSendThreadResendTest, marked_data_is_resent_before_it_is_evicted)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    int judged = 0;
    use_window(4U);
    hold_sent(4U); // [状態] - 大きさが 4 の送信ウィンドウを、通番 0 から 3 の DATA で満杯にする。

    for (int i = 0; i < 4; i++)
    {
        push_message(180U); // [状態] - 1 件で 1 個のパケットになる新しいメッセージを、4 件登録する。
    }

    cplat_atomic_store_u64(&ctx_.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - 相手のフロー制御の判定の間に、受信スレッドが通番 0 と 1 に印を付ける。要求は、まだ知らせない。
    ON_CALL(mock_porter_, potr_internal_flow_control_suppressed(_, _, _, _))
        .WillByDefault(
            [this, &judged](potr_context *, cplat_monotonic_time, cplat_timespan *, uint32_t *)
            {
                if (judged++ == 0)
                {
                    mark_resend(1U);
                    mark_resend(0U);
                }
                return 0;
            });

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - sent_seqs() の戻り値が、0、1 の後に 4、5、6、7 の順であること。
    EXPECT_EQ((std::vector<uint32_t>{0U, 1U, 4U, 5U, 6U, 7U}), sent_seqs());

    // [確認_正常系] - batches_ が、再送は 1 個ずつ、新しい DATA は 4 個を 1 回で渡したことを示すこと。
    EXPECT_EQ((std::vector<size_t>{1U, 1U, 4U}), batches_);
}

// N:1 で、ピアごとに古い通番から再送し、組み立てた後に印が付いた場合も、同じピアあての新しい DATA より先に送ることの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_F(potrSendThreadResendTest, n1_resends_each_peer_before_new_data)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    int judged = 0;
    use_type(POTR_TYPE_UNICAST_BIDIR_N1);
    use_window(2U);

    // [状態] - ピア 11 と 13 の、大きさが 2 の送信ウィンドウを、通番 0 と 1 の DATA で満杯にする。
    hold_sent(2U, &peers_[0]);
    hold_sent(2U, &peers_[2]);
    push_message(180U, peers_[0].peer_id); // [状態] - ピア 11 あての新しいメッセージを、2 件登録する。
    push_message(180U, peers_[0].peer_id);
    cplat_atomic_store_i32(&ctx_.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - ピア 11 の判定の間に、受信スレッドが、ピア 13 の通番 1、ピア 11 の通番 1、0 の再送を渡す。
    ON_CALL(mock_porter_, potr_internal_flow_control_peer_state(_, _, _, _, _))
        .WillByDefault(
            [this, &judged](potr_context *, potr_peer_id, cplat_monotonic_time, int *, uint32_t *)
            {
                if (judged++ == 0)
                {
                    request_resend(1U, &peers_[2]);
                    request_resend(1U, &peers_[0]);
                    request_resend(0U, &peers_[0]);
                }
                return 0;
            });

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    std::vector<std::pair<potr_peer_id, uint32_t>> actual;

    for (const SentPacket &packet : sent_)
    {
        actual.emplace_back(packet.peer_id, packet.seq);
    }

    // [確認_正常系] - actual が、ピア 11 の 0 と 1、ピア 13 の 1、ピア 11 の新しい 2 と 3 の順であること。
    EXPECT_EQ((std::vector<std::pair<potr_peer_id, uint32_t>>{{11U, 0U}, {11U, 1U}, {13U, 1U}, {11U, 2U}, {11U, 3U}}),
              actual);

    // [確認_正常系] - ピア 11 の、新しい 2 と 3 に置き換わった通番 0 の記録が、残っていないこと。
    EXPECT_EQ(nullptr, potr_internal_window_send_resend_record(&peers_[0].send_window, 0U));

    // [確認_正常系] - 同じく、ピア 11 の通番 1 の記録が、残っていないこと。
    EXPECT_EQ(nullptr, potr_internal_window_send_resend_record(&peers_[0].send_window, 1U));

    // [確認_正常系] - ピア 13 の通番 1 に、再送した記録があること。
    EXPECT_NE(nullptr, potr_internal_window_send_resend_record(&peers_[2].send_window, 1U));

    // [確認_正常系] - 再送していない、ピア 13 の通番 0 に、記録がないこと。
    EXPECT_EQ(nullptr, potr_internal_window_send_resend_record(&peers_[2].send_window, 0U));
}

// N:1 で、保留したエントリがあり、送信キューも空でない間に渡された再送を、ほかのピアあての新しい DATA より先に送ることの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_F(potrSendThreadResendTest, n1_resend_precedes_other_peer_while_entries_are_deferred)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    use_type(POTR_TYPE_UNICAST_BIDIR_N1);
    hold_sent(1U, &peers_[2]);

    // [状態] - 送出を止めているピア 11 と、ピア 12 あてのメッセージを、1 件ずつ登録する。
    push_message(180U, 11U);
    push_message(180U, 12U);
    cplat_atomic_store_i32(&ctx_.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - ピア 11 の判定の間に、受信スレッドが、ピア 13 の通番 0 の再送を渡す。
    ON_CALL(mock_porter_, potr_internal_flow_control_peer_state(_, _, _, _, _))
        .WillByDefault(
            [this](potr_context *, potr_peer_id id, cplat_monotonic_time, int *, uint32_t *)
            {
                if (id == 11U && ctx_.flow_deferred_head == nullptr)
                {
                    request_resend(0U, &peers_[2]);
                }
                return (id == 11U) ? 1 : 0;
            });
    at(10 * kMs, [this]() { potr_internal_send_queue_abort(&ctx_.send_queue, POTR_ERR_CANCELED); });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送信キューが中断されるまで動かす。

    // Assert
    ASSERT_EQ(2U, sent_.size());       // [確認_正常系] - sent_.size() の戻り値が 2 であること。
    EXPECT_EQ(13U, sent_[0].peer_id);  // [確認_正常系] - sent_[0].peer_id が 13 であること。
    EXPECT_EQ(1, sent_[0].retransmit); // [確認_正常系] - sent_[0].retransmit が 1 であること。
    EXPECT_EQ(12U, sent_[1].peer_id);  // [確認_正常系] - sent_[1].peer_id が 12 であること。
}

// N:1 で、再送により送出番号を使い切ったピアを切断し、切断済みのピアには何も送らないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_F(potrSendThreadResendTest, n1_exhausted_peer_is_disconnected_and_lost_peer_is_skipped)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    use_type(POTR_TYPE_UNICAST_BIDIR_N1);
    hold_sent(2U, &peers_[0]);
    hold_sent(1U, &peers_[1]);
    request_resend(0U, &peers_[0]); // [状態] - ピア 11 の通番 0 と 1、ピア 12 の通番 0 の再送を渡しておく。
    request_resend(1U, &peers_[0]);
    request_resend(0U, &peers_[1]);
    peers_[1].active = 0; // [状態] - ピア 12 は、送る前に切断されたものとする。
    cplat_atomic_store_i32(&peers_[0].tx_session.exhausted, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - ピア 11 は、1 個目の再送で送出番号を使い切るものとする。
    ON_CALL(mock_porter_, potr_internal_peer_free(_, _))
        .WillByDefault([](potr_context *, potr_internal_peer_context *peer) { peer->active = 0; });

    // Pre-Assert
    // [Pre-Assert確認_異常系] - thread_recv_disconnect_peer_all_paths() が、ピア 11 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter_, thread_recv_disconnect_peer_all_paths(&ctx_, &peers_[0])).Times(1);

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    EXPECT_EQ(0, peers_[0].active); // [確認_異常系] - peers_[0].active が 0 であること。

    for (const SentPacket &packet : sent_)
    {
        EXPECT_EQ(11U, packet.peer_id); // [確認_異常系] - 送ったパケットの宛先が、ピア 11 だけであること。
    }

    EXPECT_GE(1U, sent_.size()); // [確認_異常系] - 切断した後に、ピア 11 の通番 1 を送らないこと。
}

// 再送を、選択中のグループの経路だけへ、経路ごとに封緘して送ることの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_F(potrSendThreadResendTest, resend_uses_selected_paths)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    ctx_.n_path = 3;

    // [状態] - 3 経路のうち、経路 0 と 2 を選択中とし、切り戻しの間の経路 1 にも新しい DATA を送る状態にする。
    ON_CALL(mock_porter_, potr_internal_path_group_select(_, _, _))
        .WillByDefault(
            [](potr_context *, potr_internal_peer_context *, potr_internal_path_group_result *selection)
            {
                *selection = {};
                selection->selected_paths = 0x05U;
                selection->data_paths = 0x07U;
                return POTR_OK;
            });
    hold_sent(1U);
    request_resend(0U); // [状態] - 通番 0 の再送を渡しておく。

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    ASSERT_EQ(2U, sent_.size());                   // [確認_正常系] - sent_.size() の戻り値が 2 であること。
    EXPECT_EQ(0, sent_[0].path_idx);               // [確認_正常系] - sent_[0].path_idx が 0 であること。
    EXPECT_EQ(2, sent_[1].path_idx);               // [確認_正常系] - sent_[1].path_idx が 2 であること。
    EXPECT_NE(sent_[0].counter, sent_[1].counter); // [確認_正常系] - 経路ごとに、違う送出番号で封緘すること。
}

// 渡された DATA を取り出せない場合に、再送できないことを REJECT で伝えることの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_F(potrSendThreadResendTest, unavailable_data_is_rejected)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    ctx_.session_id = 77U;
    hold_sent(2U);
    request_resend(1U);
    ctx_.send_window.valid[1] = 0U; // [状態] - 通番 1 の再送を渡した後に、その DATA を取り出せない状態にする。

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    ASSERT_EQ(1U, sent_.size()); // [確認_異常系] - sent_.size() の戻り値が 1 であること。
    EXPECT_EQ(static_cast<uint32_t>(POTR_FLAG_REJECT), sent_[0].flags); // [確認_異常系] - REJECT を送ること。
    EXPECT_EQ(1U, sent_[0].seq);       // [確認_異常系] - 再送できない通番として 1 を伝えること。
    EXPECT_EQ(0, sent_[0].retransmit); // [確認_異常系] - REJECT には、再送の印を付けないこと。
}

// 再送を渡した後に、送信セッションがやり直された場合に、前のセッションの通番を送らず、次の待ちに戻ることの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_F(potrSendThreadResendTest, n1_restarted_session_drops_handed_resends)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    use_type(POTR_TYPE_UNICAST_BIDIR_N1);
    hold_sent(3U, &peers_[0]);

    // [状態] - 10 ミリ秒の時点で、ピア 11 の通番 0 と 2 の再送を渡した直後に、そのピアの送信セッションをやり直す。
    at(10 * kMs,
       [this]()
       {
           request_resend(0U, &peers_[0]);
           request_resend(2U, &peers_[0]);
           use_window(8U);
       });
    at(20 * kMs,
       [this]() { push_message(100U, peers_[0].peer_id); }); // [状態] - 20 ミリ秒の時点で、新しいメッセージを登録する。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    ASSERT_EQ(1U, sent_.size());         // [確認_正常系] - sent_.size() の戻り値が 1 であること。
    EXPECT_EQ(0U, sent_[0].seq);         // [確認_正常系] - 新しいセッションの通番 0 の DATA を送ること。
    EXPECT_EQ(0, sent_[0].retransmit);   // [確認_正常系] - sent_[0].retransmit が 0 であること。
    EXPECT_EQ(20 * kMs, sent_[0].at_ns); // [確認_正常系] - sent_[0].at_ns が 20 ミリ秒の時点であること。

    // [確認_正常系] - 送信の完了を待つ処理が、待たずに戻る状態であること。
    EXPECT_EQ(POTR_OK, potr_internal_send_queue_wait_drained_until(&ctx_.send_queue, cplat_monotonic_time{0, 0}));
}

// 送信スレッドの停止を求められた時点で再送が渡されている場合に、それを送ってから終わることの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_F(potrSendThreadResendTest, handed_resend_is_sent_before_stop)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    hold_sent(2U);

    // [状態] - 10 ミリ秒の時点で、通番 1 の再送を渡し、送信スレッドの停止を求める。
    at(10 * kMs,
       [this]()
       {
           request_resend(1U);
           cplat_atomic_store_i32(&ctx_.send_thread_running, 0, CPLAT_MEMORY_ORDER_RELEASE);
       });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、終わるまで動かす。

    // Assert
    EXPECT_EQ((std::vector<uint32_t>{1U}), sent_seqs()); // [確認_正常系] - sent_seqs() の戻り値が、1 だけであること。

    // [確認_正常系] - 送信の完了を待つ処理が、待たずに戻る状態であること。
    EXPECT_EQ(POTR_OK, potr_internal_send_queue_wait_drained_until(&ctx_.send_queue, cplat_monotonic_time{0, 0}));
}

// 送信キューが中断された場合に、渡された再送を送らずに終わり、送信の完了を待つ処理が残らないことの確認
TEST_F(potrSendThreadResendTest, abort_discards_handed_resend)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    hold_sent(2U);

    // [状態] - 10 ミリ秒の時点で、通番 1 の再送を渡し、サービスの継続を妨げる異常で送信キューを中断する。
    at(10 * kMs,
       [this]()
       {
           request_resend(1U);
           cplat_atomic_store_i32(&ctx_.fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
           potr_internal_send_queue_abort(&ctx_.send_queue, POTR_ERR_IO);
       });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、終わるまで動かす。

    // Assert
    EXPECT_TRUE(sent_.empty()); // [確認_異常系] - sent_.empty() の戻り値が true であること。

    // [確認_異常系] - 送信の完了を待つ処理が、待たずに戻ること。
    potr_internal_send_queue_wait_drained(&ctx_.send_queue);
}

namespace
{

/** 送信キューが中断される時点の、送信スレッドの状態です。 */
struct AbortParam
{
    const char *name;
    potr_type type;
    int is_deferred; /* 送出を止めているピアあてのエントリを、保留しているか */
};

void PrintTo(const AbortParam &, std::ostream *);
void PrintTo(const AbortParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", is_deferred: " << p.is_deferred;
}

} // namespace

class potrSendThreadAbortTest : public potrSendThreadQueueFixture, public WithParamInterface<AbortParam>
{
};

// 閉じる期限の超過 (POTR_ERR_TIMEOUT) で送信キューを中断した場合も、再送の要求と区別して、送信スレッドが終わることの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_P(potrSendThreadAbortTest, close_deadline_ends_thread)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp 回数=PARAM]
    const AbortParam &param = GetParam();
    use_type(param.type);

    if (param.is_deferred != 0)
    {
        cplat_atomic_store_i32(&ctx_.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);

        // [状態] - param.is_deferred が 1 の場合は、ピア 11 が送出を止めているものとし、ピア 11 あてのメッセージを 1 件登録する。
        ON_CALL(mock_porter_, potr_internal_flow_control_peer_state(_, _, _, _, _)).WillByDefault(Return(1));
        push_message(10U, 11U);
    }

    // [状態] - 10 ミリ秒の時点で、送信キューを POTR_ERR_TIMEOUT で中断する。
    at(10 * kMs, [this]() { potr_internal_send_queue_abort(&ctx_.send_queue, POTR_ERR_TIMEOUT); });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread 回数=PARAM]
    runSendThread(); // [手順] - 送信スレッドを、終わるまで動かす。

    // Assert
    EXPECT_EQ(10 * kMs, now_ns_);            // [確認_異常系] - 中断した時点で終わること。
    EXPECT_TRUE(sent_.empty());              // [確認_異常系] - sent_.empty() の戻り値が true であること。
    EXPECT_EQ(0U, ctx_.send_queue.inflight); // [確認_異常系] - ctx_.send_queue.inflight が 0 であること。
}

INSTANTIATE_TEST_SUITE_P(States, potrSendThreadAbortTest,
                         Values(AbortParam{"tcp", POTR_TYPE_TCP, 0}, AbortParam{"bidir", POTR_TYPE_UNICAST_BIDIR, 0},
                                AbortParam{"n1", POTR_TYPE_UNICAST_BIDIR_N1, 0},
                                AbortParam{"n1_deferred", POTR_TYPE_UNICAST_BIDIR_N1, 1}),
                         [](const TestParamInfo<AbortParam> &param_info)
                         { return std::string(param_info.param.name); });

// 再送の時刻を取得できない場合に、サービスを異常終了とすることの確認
TEST_F(potrSendThreadResendTest, clock_failure_ends_service)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    hold_sent(1U);
    push_message(100U);
    request_resend(0U);                // [状態] - 通番 0 の再送を渡し、新しいメッセージを 1 件登録しておく。
    clock_result_ = CPLAT_ERR_UNKNOWN; // [状態] - 時刻の取得を失敗させる。

    // Pre-Assert

    // Act
    runSendThread(); // [手順] - 送信スレッドを動かす。

    // Assert
    EXPECT_TRUE(sent_.empty()); // [確認_異常系] - sent_.empty() の戻り値が true であること。

    // [確認_異常系] - ctx_.fatal_error が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, cplat_atomic_load_i32(&ctx_.fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE));

    // [確認_異常系] - ctx_.send_queue.failure が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, ctx_.send_queue.failure);
}
