#include "potrSendThreadQueueFixture.h"

#include <vector>

using namespace testing;

namespace
{

/* 毎秒 8 Mbit。1 マイクロ秒に 1 バイトである。 */
constexpr uint64_t kRate = 8000000U;
/* 200 バイトのペイロードを満たすメッセージの大きさと、そのパケットの長さ。 */
constexpr size_t kFullMessage = 194U;
constexpr uint32_t kFullPacket = 296U;
constexpr int64_t kUs = 1000;

} // namespace

/** 別のグループへ切り替わり、保持中の 4 個の DATA (1 個 103 バイト) を送り直す TCP のサービスを用意します。 */
class potrSendThreadTcpRateTest : public potrSendThreadQueueFixture
{
  protected:
    // [サブ手順 名前=potrSendThreadTcpRateTest.SetUp]
    void SetUp() override
    {
        potrSendThreadQueueFixture::SetUp();
        use_type(POTR_TYPE_TCP);
        use_rate(kRate, kFullPacket); // [状態] - 速度を 1 マイクロ秒に 1 バイト、集中許容量を 296 バイトとする。
        hold_sent(4U);
        push_message(kFullMessage); // [状態] - 296 バイトのパケットになる、新しいメッセージを 1 件登録する。
        ctx_.path_group_state.resend_group = 2U;
        // [状態] - 切り替え先のグループ 2 への送り直しが終わるまで、送り直しを求める経路の選択とする。
        ON_CALL(mock_porter_, potr_internal_path_group_select(_, _, _))
            .WillByDefault(
                [](potr_context *ctx, potr_internal_peer_context *, potr_internal_path_group_result *selection)
                {
                    *selection = {};
                    selection->data_paths = 1U;
                    selection->selected_paths = 1U;
                    selection->next_group = 2U;
                    selection->tcp_resend = (ctx->path_group_state.resend_group != 0U) ? 1U : 0U;
                    return POTR_OK;
                });
    }
    // [サブ手順終了]
};

// 保持中の DATA を送り直す場合も、1 個ずつ残量の範囲で送り、その後に新しい DATA を送ることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(potrSendThreadTcpRateTest, retained_data_is_resent_within_limit)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadTcpRateTest.SetUp]

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - sent_seqs() の戻り値が、保持していた 0 から 3 と、新しい 4 の順であること。
    EXPECT_EQ((std::vector<uint32_t>{0U, 1U, 2U, 3U, 4U}), sent_seqs());
    // [確認_正常系] - それぞれ、必要な残量がたまった 0、0、13、116、412 マイクロ秒の時点で送ること。
    EXPECT_EQ((std::vector<int64_t>{0, 0, 13, 116, 412}), sent_times_us());
    EXPECT_EQ(1, sent_[3].retransmit); // [確認_正常系] - sent_[3].retransmit が 1 であること。
    EXPECT_EQ(0, sent_[4].retransmit); // [確認_正常系] - sent_[4].retransmit が 0 であること。
    // [確認_正常系] - ctx_.path_group_state.resend_group が 0 であること。(送り直しを終えた記録)
    EXPECT_EQ(0, ctx_.path_group_state.resend_group);
}

// 送り直しの途中で残量を待つ間に接続が替わった場合に、保持中の DATA を最初から送り直すことの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(potrSendThreadTcpRateTest, replaced_connection_is_resent_from_oldest)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadTcpRateTest.SetUp]
    at(50 * kUs, [this]() { ctx_.tcp_conn_generation[0] = 9U; }); // [状態] - 50 マイクロ秒の時点で、接続が替わる。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 接続が替わった後に、通番 0 から送り直すこと。
    EXPECT_EQ((std::vector<uint32_t>{0U, 1U, 2U, 0U, 1U, 2U, 3U, 4U}), sent_seqs());
    EXPECT_EQ(116, sent_times_us()[3]); // [確認_正常系] - 送り直しも、残量がたまってから始めること。
}

// 送り直しの途中で相手が送出を止めた場合に、送り直しは続け、新しい DATA だけを止めることの確認
// potr-req: id=POTR-DELIVERY-FUNC-013; uuid=4a3efcd2-189f-4b57-aae2-82304f5ba845
TEST_F(potrSendThreadTcpRateTest, suppress_during_resend_stops_only_new_data)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadTcpRateTest.SetUp]
    int suppressed = 0;
    cplat_atomic_store_u64(&ctx_.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD, CPLAT_MEMORY_ORDER_RELAXED);
    // [状態] - potr_internal_flow_control_suppressed() から、待ち時間に 1 秒を設定して suppressed を返すように既定動作を設定する。
    ON_CALL(mock_porter_, potr_internal_flow_control_suppressed(_, _, _, _))
        .WillByDefault(
            [&suppressed](potr_context *, cplat_monotonic_time, cplat_timespan *wait, uint32_t *)
            {
                *wait = cplat_timespan{1, 0};
                return suppressed;
            });
    at(5 * kUs, [&suppressed]() { suppressed = 1; }); // [状態] - 相手が、5 マイクロ秒の時点で送出を止める。
    at(3000 * kUs,
       [this, &suppressed]()
       {
           suppressed = 0;
           potr_internal_send_queue_wake_flow(&ctx_.send_queue);
       }); // [状態] - 相手が、3,000 マイクロ秒の時点で送出を再開させる。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 保持中の DATA を 116 マイクロ秒までに送り直し、新しい DATA を 3,000 マイクロ秒の時点で送ること。
    EXPECT_EQ((std::vector<int64_t>{0, 0, 13, 116, 3000}), sent_times_us());
}

// 送り直しの間に待った場合は、残量が残っていても、新しい DATA を送る前に、相手の抑制を確かめ直すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-013; uuid=4a3efcd2-189f-4b57-aae2-82304f5ba845
TEST_F(potrSendThreadTcpRateTest, suppress_is_rechecked_even_when_budget_remains)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadTcpRateTest.SetUp]
    int suppressed = 0;
    potr_internal_send_limiter_dispose(&ctx_.send_limiter);
    use_rate(
        kRate,
        410U); // [状態] - 集中許容量を、4 個目の送り直しで待ち、その後に新しい DATA も続けて送れる 410 バイトとする。
    oversleep_ns_ = 1000 * kUs; // [状態] - 待ちが、期限を 1,000 マイクロ秒過ぎて戻るものとする。
    cplat_atomic_store_u64(&ctx_.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD, CPLAT_MEMORY_ORDER_RELAXED);
    // [状態] - potr_internal_flow_control_suppressed() から、待ち時間に 1 秒を設定して suppressed を返すように既定動作を設定する。
    ON_CALL(mock_porter_, potr_internal_flow_control_suppressed(_, _, _, _))
        .WillByDefault(
            [&suppressed](potr_context *, cplat_monotonic_time, cplat_timespan *wait, uint32_t *)
            {
                *wait = cplat_timespan{1, 0};
                return suppressed;
            });
    at(1 * kUs, [&suppressed]() { suppressed = 1; }); // [状態] - 相手が、1 マイクロ秒の時点で送出を止める。
    at(3000 * kUs,
       [this, &suppressed]()
       {
           suppressed = 0;
           potr_internal_send_queue_wake_flow(&ctx_.send_queue);
       }); // [状態] - 相手が、3,000 マイクロ秒の時点で送出を再開させる。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 送り直しを 1,002 マイクロ秒までに終え、新しい DATA を、再開した 3,000 マイクロ秒の時点で送ること。
    EXPECT_EQ((std::vector<int64_t>{0, 0, 0, 1002, 3000}), sent_times_us());
}

// 残量を待つ間に、サービスを閉じる期限の超過 (POTR_ERR_TIMEOUT) で送信キューが中断された場合に、待つのをやめることの確認
TEST_F(potrSendThreadTcpRateTest, close_deadline_ends_wait)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadTcpRateTest.SetUp]
    push_message(kFullMessage);
    // [状態] - 100 マイクロ秒の時点で、送信キューを POTR_ERR_TIMEOUT で中断する。
    at(100 * kUs, [this]() { potr_internal_send_queue_abort(&ctx_.send_queue, POTR_ERR_TIMEOUT); });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、終わるまで動かす。

    // Assert
    // [確認_異常系] - sent_seqs() の戻り値が、中断する前に送った 0、1、2 であること。
    EXPECT_EQ((std::vector<uint32_t>{0U, 1U, 2U}), sent_seqs());
    EXPECT_EQ(100 * kUs, now_ns_);           // [確認_異常系] - 中断した時点で待つのをやめること。
    EXPECT_EQ(0U, ctx_.send_queue.inflight); // [確認_異常系] - ctx_.send_queue.inflight が 0 であること。
}
