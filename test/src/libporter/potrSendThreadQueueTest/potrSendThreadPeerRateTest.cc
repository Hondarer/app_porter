#include "potrSendThreadQueueFixture.h"

#include <utility>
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

/* 宛先のピアと、送った時刻 [us] の組です。 */
using PeerTimes = std::vector<std::pair<potr_peer_id, int64_t>>;

} // namespace

/** 3 台のピアを持ち、集中許容量が 1 パケット分の、N:1 のサービスを用意します。 */
class potrSendThreadPeerRateTest : public potrSendThreadQueueFixture
{
  protected:
    // [サブ手順 名前=potrSendThreadPeerRateTest.SetUp]
    void SetUp() override
    {
        potrSendThreadQueueFixture::SetUp();
        use_type(POTR_TYPE_UNICAST_BIDIR_N1);
        // [状態] - 速度を 1 マイクロ秒に 1 バイト、集中許容量を 1 パケットの最大長とし、ピア 11、12、13 を接続中にする。
        use_rate(kRate, kFullPacket);
        cplat_atomic_store_i32(&ctx_.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);
        // [状態] - potr_internal_flow_control_peer_state() から、suppressed_peer_ には 1 を、ほかには 0 を返すように既定動作を設定する。
        ON_CALL(mock_porter_, potr_internal_flow_control_peer_state(_, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, potr_peer_id id, cplat_monotonic_time, int *deferred, uint32_t *)
                {
                    *deferred = peers_[id - 11U].flow_deferred_entries;
                    return (id == suppressed_peer_) ? 1 : 0;
                });
    }
    // [サブ手順終了]

    /* 送出を止めるピアを変え、送信スレッドに判定し直させる。 */
    void suppress(potr_peer_id peer_id)
    {
        suppressed_peer_ = peer_id;
        potr_internal_send_queue_wake_flow(&ctx_.send_queue);
    }

    PeerTimes sent_peers() const
    {
        PeerTimes result;

        for (const SentPacket &packet : sent_)
        {
            result.emplace_back(packet.peer_id, packet.at_ns / kUs);
        }
        return result;
    }

    potr_peer_id suppressed_peer_ = POTR_PEER_NA;
};

// N:1 で、すべてのピアへの送信の合計を、1 つの上限で抑えることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(potrSendThreadPeerRateTest, total_of_all_peers_is_limited)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadPeerRateTest.SetUp]
    // [状態] - 296 バイトのパケットになるメッセージを、ピア 11、12、13、11 の順に 1 件ずつ登録する。
    for (const potr_peer_id id : {11U, 12U, 13U, 11U})
    {
        push_message(kFullMessage, id);
    }

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 登録した順に、296 マイクロ秒の間隔で送ること。
    EXPECT_EQ((PeerTimes{{11U, 0}, {12U, 296}, {13U, 592}, {11U, 888}}), sent_peers());
}

// 残量を待つ間に宛先が抑制された場合に、そのエントリだけを保留し、ほかのピア宛てを先に送ることの確認
// potr-req: id=POTR-DELIVERY-FUNC-015; uuid=38fad08a-fe36-4d9c-824f-301226cb4992
TEST_F(potrSendThreadPeerRateTest, peer_suppressed_while_waiting_does_not_block_others)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadPeerRateTest.SetUp]
    // [状態] - 296 バイトのパケットになるメッセージを、ピア 13、11、12 の順に 1 件ずつ登録する。
    for (const potr_peer_id id : {13U, 11U, 12U})
    {
        push_message(kFullMessage, id);
    }
    at(100 * kUs, [this]() { suppress(11U); });           // [状態] - ピア 11 が、100 マイクロ秒の時点で送出を止める。
    at(5000 * kUs, [this]() { suppress(POTR_PEER_NA); }); // [状態] - 5,000 マイクロ秒の時点で再開させる。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - ピア 12 宛てを、残量がたまった 296 マイクロ秒の時点で送り、ピア 11 宛てを、再開した時点で送ること。
    EXPECT_EQ((PeerTimes{{13U, 0}, {12U, 296}, {11U, 5000}}), sent_peers());
    EXPECT_EQ(0U, ctx_.send_queue.inflight); // [確認_正常系] - 保留したエントリの完了も記録すること。
}

// 保留していたエントリも、残量の範囲で、登録した順に送ることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(potrSendThreadPeerRateTest, deferred_entries_wait_for_budget)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadPeerRateTest.SetUp]
    suppress(11U); // [状態] - ピア 11 が、最初から送出を止めている。
    push_message(kFullMessage, 11U, POTR_FLAG_MORE_FRAG);
    push_message(kFullMessage, 11U, POTR_FLAG_CONTINUATION | POTR_FLAG_MORE_FRAG);
    push_message(10U, 11U,
                 POTR_FLAG_CONTINUATION); // [状態] - ピア 11 宛ての、3 個の断片に分かれたメッセージを登録する。
    at(4000 * kUs, [this]() { suppress(POTR_PEER_NA); }); // [状態] - 4,000 マイクロ秒の時点で再開させる。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 3 個のパケットを、必要な残量がたまるたびに送ること。
    EXPECT_EQ((PeerTimes{{11U, 4000}, {11U, 4296}, {11U, 4408}}), sent_peers());
    // [確認_正常系] - sent_seqs() の戻り値が、0、1、2 の順であること。
    EXPECT_EQ((std::vector<uint32_t>{0U, 1U, 2U}), sent_seqs());
    EXPECT_EQ(0U, ctx_.send_queue.inflight); // [確認_正常系] - ctx_.send_queue.inflight が 0 であること。
}

// 残量を待つ間に宛先が切断された場合に、そのエントリを待たずに失敗とし、次のピア宛てを遅らせないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-010; uuid=9c2e3912-5eb9-4657-989f-b3d5717f0f7d
TEST_F(potrSendThreadPeerRateTest, disconnected_peer_does_not_consume_budget)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadPeerRateTest.SetUp]
    // [状態] - 296 バイトのパケットになるピア 13 と 11 あて、112 バイトのパケットになるピア 12 あてのメッセージを、この順に登録する。
    push_message(kFullMessage, 13U);
    push_message(kFullMessage, 11U);
    push_message(10U, 12U);
    at(100 * kUs,
       [this]()
       {
           peers_[0].active = 0;
           potr_internal_send_queue_wake_flow(&ctx_.send_queue);
       }); // [状態] - ピア 11 が、100 マイクロ秒の時点で切断される。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - ピア 11 宛てを送らず、その分を待たずに、ピア 12 宛てを 112 マイクロ秒の時点で送ること。
    EXPECT_EQ((PeerTimes{{13U, 0}, {12U, 112}}), sent_peers());
    EXPECT_EQ(0U, ctx_.send_queue.inflight); // [確認_異常系] - ピア 11 宛ての失敗も記録すること。
}

// 残量が負の間に、宛先が切断済みのエントリと再送を、残量が戻るのを待たずに終えることの確認
// potr-req: id=POTR-DELIVERY-FUNC-010; uuid=9c2e3912-5eb9-4657-989f-b3d5717f0f7d
TEST_F(potrSendThreadPeerRateTest, disconnected_peer_ends_wait_while_budget_is_negative)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadPeerRateTest.SetUp]
    (void)potr_internal_send_limiter_consume(
        &ctx_.send_limiter, 5000U);  // [状態] - 5,000 バイトの制御パケットを送り、残量が負の状態にする。
    push_message(kFullMessage, 11U); // [状態] - ピア 11 あてのメッセージを、1 件登録する。
    at(100 * kUs,
       [this]()
       {
           peers_[0].active = 0;
           potr_internal_send_queue_wake_flow(&ctx_.send_queue);
       }); // [状態] - ピア 11 が、100 マイクロ秒の時点で切断される。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    EXPECT_TRUE(sent_.empty());              // [確認_異常系] - sent_.empty() の戻り値が true であること。
    EXPECT_EQ(100 * kUs, now_ns_);           // [確認_異常系] - 切断された時点で待つのをやめること。
    EXPECT_EQ(0U, ctx_.send_queue.inflight); // [確認_異常系] - ctx_.send_queue.inflight が 0 であること。
}

// 残量を確かめた後に送る経路が増えた場合に、全経路の分の残量がたまるまで待ってから送ることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(potrSendThreadPeerRateTest, path_added_after_check_waits_for_all_paths)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadPeerRateTest.SetUp]
    int selected = 0;
    // [状態] - 集中許容量を、2 経路のそれぞれへ 1 個ずつ送れる量とする。
    potr_internal_send_limiter_dispose(&ctx_.send_limiter);
    use_rate(kRate, 2U * kFullPacket);
    peers_[0].dest_addr[1] = peers_[0].dest_addr[0];
    // [状態] - 296 バイトのパケットになるメッセージを、ピア 11 宛てに 2 件登録する。
    push_message(kFullMessage, 11U);
    push_message(kFullMessage, 11U);
    // [状態] - 残量を確かめる時点では経路 0 だけを使い、送る時点で経路 1 も加わるものとする。
    ON_CALL(mock_porter_, potr_internal_path_group_select(_, _, _))
        .WillByDefault(
            [&selected](potr_context *, potr_internal_peer_context *, potr_internal_path_group_result *selection)
            {
                *selection = {};
                selection->data_paths = (selected++ == 0) ? 0x01U : 0x03U;
                selection->selected_paths = selection->data_paths;
                return POTR_OK;
            });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 2 個のパケットを、2 経路の分の残量がたまるたびに、0 と 592 マイクロ秒の時点で送ること。
    EXPECT_EQ((PeerTimes{{11U, 0}, {11U, 0}, {11U, 592}, {11U, 592}}), sent_peers());
}

// N:1 の再送も同じ残量を使い、待つ間に渡されたほかのピアの再送を、新しい DATA より先に送ることの確認
// potr-req: id=POTR-DELIVERY-FUNC-047; uuid=d10b3b84-6ea6-4c82-8250-ea4f134fbbef
TEST_F(potrSendThreadPeerRateTest, resend_of_other_peer_is_sent_first_within_limit)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadPeerRateTest.SetUp]
    hold_sent(1U, &peers_[2]); // [状態] - ピア 13 に、103 バイトのパケットの DATA を送り終えた状態にする。
    // [状態] - 296 バイトのパケットになるメッセージを、ピア 11 宛てに 2 件登録する。
    push_message(kFullMessage, 11U);
    push_message(kFullMessage, 11U);
    at(200 * kUs,
       [this]() { request_resend(0U, &peers_[2]); }); // [状態] - 200 マイクロ秒の時点で、ピア 13 の再送を渡す。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - ピア 13 の再送をすぐに送り、その分だけ遅らせて、ピア 11 の 2 個目を送ること。
    EXPECT_EQ((PeerTimes{{11U, 0}, {13U, 200}, {11U, 399}}), sent_peers());
    EXPECT_EQ(1, sent_[1].retransmit); // [確認_正常系] - sent_[1].retransmit が 1 であること。
}

// 残量を待つ間に送信キューが中断された場合に、待つのをやめ、取り出したエントリと保留したエントリの結果をすべて記録することの確認
TEST_F(potrSendThreadPeerRateTest, abort_ends_wait)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadPeerRateTest.SetUp]
    suppress(12U); // [状態] - ピア 12 が送出を止めている。
    // [状態] - 1 件を保留し、2 件目を送り、3 件目で残量を待つ順に登録する。
    push_message(kFullMessage, 12U);
    push_message(kFullMessage, 11U);
    push_message(kFullMessage, 11U);
    // [状態] - 100 マイクロ秒の時点で、送信キューを POTR_ERR_TIMEOUT で中断する。
    at(100 * kUs, [this]() { potr_internal_send_queue_abort(&ctx_.send_queue, POTR_ERR_TIMEOUT); });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、終わるまで動かす。

    // Assert
    EXPECT_EQ((PeerTimes{{11U, 0}}), sent_peers()); // [確認_異常系] - ピア 11 宛ての 1 件だけを送ること。
    // [確認_異常系] - 残量がたまる 296 マイクロ秒を待たず、保留したエントリの次の確認 (10 ミリ秒後) までに終わること。
    EXPECT_EQ(100 * kUs + 10 * kMs, now_ns_);
    EXPECT_EQ(0U, ctx_.send_queue.inflight); // [確認_異常系] - ctx_.send_queue.inflight が 0 であること。
}
