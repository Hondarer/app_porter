#include "potrSendThreadQueueFixture.h"

#include <ostream>
#include <string>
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

struct RateTypeParam
{
    const char *name;
    potr_type type;
    int n_path;
    size_t expected_first; /* 開いた直後に、待たずに送るパケットの数 */
    size_t expected_first_batches;
};

void PrintTo(const RateTypeParam &, std::ostream *);
void PrintTo(const RateTypeParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", paths: " << p.n_path
        << ", first packets: " << p.expected_first;
}

} // namespace

class potrSendThreadRateTest : public potrSendThreadQueueFixture
{
  protected:
    /* 任意の 2 つの時刻の間に送った量が、上限の式を超えた組の数を返す。 */
    size_t count_violations(uint64_t burst_size) const
    {
        size_t violations = 0U;

        for (size_t i = 0U; i < sent_.size(); i++)
        {
            uint64_t total = 0U;

            for (size_t j = i; j < sent_.size(); j++)
            {
                const auto elapsed_us = static_cast<uint64_t>((sent_[j].at_ns - sent_[i].at_ns + kUs - 1) / kUs);
                total += sent_[j].size;
                violations += (total > elapsed_us + burst_size) ? 1U : 0U;
            }
        }

        return violations;
    }
};

class potrSendThreadRateTypeTest : public potrSendThreadRateTest, public WithParamInterface<RateTypeParam>
{
};

// N:1 と GROUP を除く通信種別で、開いた直後は集中許容量まで待たずに送り、その後は、任意の区間で上限の式を守って最短の時刻に送ることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
// potr-req: id=POTR-TRANSPORT-FUNC-015; uuid=d0eba4a7-a32a-4079-83f3-9530649b3ca3
TEST_P(potrSendThreadRateTypeTest, data_is_sent_within_limit)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp 回数=PARAM]
    const RateTypeParam &param = GetParam();
    const uint32_t burst_size = 1000U;
    const size_t messages = 40U;
    use_type(param.type);
    ctx_.n_path = param.n_path; // [状態] - 通信種別を param.type、経路の数を param.n_path とする。
    use_window(64U);
    use_rate(kRate, burst_size); // [状態] - 速度を 1 マイクロ秒に 1 バイト、集中許容量を 1,000 バイトとする。

    for (size_t i = 0U; i < messages; i++)
    {
        push_message(kFullMessage); // [状態] - 1 件で 296 バイトのパケットになるメッセージを、40 件登録する。
    }

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread 回数=PARAM]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    const size_t packets = messages * static_cast<size_t>(param.n_path);

    // [確認_正常系] - sent_.size() の戻り値が、メッセージの数と経路の数の積であること。
    ASSERT_EQ(packets, sent_.size());
    size_t first = 0U;
    while (first < packets && sent_[first].at_ns == 0)
    {
        first++;
    }

    EXPECT_EQ(param.expected_first, first); // [確認_正常系] - first が param.expected_first と一致すること。

    // [確認_正常系] - 最初の一括の送信のパケットの数が param.expected_first_batches と一致すること。
    EXPECT_EQ(param.expected_first_batches, batches_[0]);
    EXPECT_EQ(0U, count_violations(burst_size)); // [確認_正常系] - 上限の式を超えた区間の数が 0 であること。

    // [確認_正常系] - 最後のパケットの時刻が、集中許容量を除いた量を設定した速度で送る時間と一致すること。
    EXPECT_EQ(static_cast<int64_t>(packets * kFullPacket - burst_size), sent_times_us().back());
}

INSTANTIATE_TEST_SUITE_P(Types, potrSendThreadRateTypeTest,
                         Values(RateTypeParam{"unicast", POTR_TYPE_UNICAST, 1, 3U, 3U},
                                RateTypeParam{"multicast", POTR_TYPE_MULTICAST, 1, 3U, 3U},
                                RateTypeParam{"broadcast", POTR_TYPE_BROADCAST, 1, 3U, 3U},
                                RateTypeParam{"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 1, 3U, 3U},
                                RateTypeParam{"two_paths", POTR_TYPE_UNICAST, 2, 2U, 1U},
                                RateTypeParam{"tcp", POTR_TYPE_TCP, 1, 3U, 3U},
                                RateTypeParam{"tcp_two_paths", POTR_TYPE_TCP, 2, 2U, 1U}),
                         [](const TestParamInfo<RateTypeParam> &param_info)
                         { return std::string(param_info.param.name); });

// 複数の経路へは、全経路の分の残量がたまってから、同じ時刻に続けて送ることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(potrSendThreadRateTest, copies_for_all_paths_are_sent_together)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    ctx_.n_path = 2;
    use_rate(kRate, 2U * kFullPacket); // [状態] - 集中許容量を、2 経路のそれぞれへ 1 個ずつ送れる量とする。

    // [状態] - 296 バイトのパケットになるメッセージを、2 件登録する。
    push_message(kFullMessage);
    push_message(kFullMessage);

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - sent_times_us() の戻り値が、0、0、592、592 であること。
    EXPECT_EQ((std::vector<int64_t>{0, 0, 592, 592}), sent_times_us());

    // [確認_正常系] - sent_seqs() の戻り値が、0、0、1、1 であること。
    EXPECT_EQ((std::vector<uint32_t>{0U, 0U, 1U, 1U}), sent_seqs());
}

// 上限に達している間も、小さいメッセージを 1 個のパケットに詰めて送ることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(potrSendThreadRateTest, small_messages_are_packed_while_limited)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    use_rate(kRate, kFullPacket); // [状態] - 集中許容量を、1 パケットの最大長とする。

    for (int i = 0; i < 24; i++)
    {
        push_message(10U); // [状態] - 1 件が 16 バイトの要素になるメッセージを、24 件登録する。
    }

    at(300 * kUs, [this]() { push_message(10U); }); // [状態] - 2 個目のパケットを送った後に、2 件に分けて登録する。
    at(310 * kUs, [this]() { push_message(10U); });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 12 件ずつの 288 バイトを 2 個と、後から登録した 2 件の 128 バイトを 1 個送ること。
    EXPECT_EQ((std::vector<size_t>{288U, 288U, 128U}), sent_sizes());

    // [確認_正常系] - それぞれ、必要な残量がたまった 0、280、408 マイクロ秒の時点で送ること。
    EXPECT_EQ((std::vector<int64_t>{0, 280, 408}), sent_times_us());
}

// 残量を確かめた後に登録されたメッセージを、確かめた長さを超えて詰めず、次のパケットで送ることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(potrSendThreadRateTest, message_after_check_goes_to_next_packet)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    int selected = 0;
    use_rate(kRate, kFullPacket); // [状態] - 集中許容量を、1 パケットの最大長とする。

    // [状態] - 296 バイトと 112 バイトのパケットになるメッセージを、1 件ずつ登録する。
    push_message(kFullMessage);
    push_message(10U);

    // [状態] - 2 個目のパケットに必要な長さを求めた後の、経路の選択の間に、もう 1 件の登録が割り込むものとする。
    ON_CALL(mock_porter_, potr_internal_path_group_select(_, _, _))
        .WillByDefault(
            [this, &selected](potr_context *, potr_internal_peer_context *, potr_internal_path_group_result *selection)
            {
                *selection = {};
                selection->data_paths = 1U;
                selection->selected_paths = 1U;
                if (now_ns_ == 112 * kUs && selected++ == 0)
                {
                    push_message(10U);
                }
                return POTR_OK;
            });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 割り込んだ 1 件を、別のパケットで送ること。
    EXPECT_EQ((std::vector<size_t>{296U, 112U, 112U}), sent_sizes());

    // [確認_正常系] - それぞれ、必要な残量がたまった 0、112、224 マイクロ秒の時点で送ること。
    EXPECT_EQ((std::vector<int64_t>{0, 112, 224}), sent_times_us());
}

// 残量を確かめた後に送る経路が増えた場合に、全経路の分の残量がたまるまで待ってから送ることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(potrSendThreadRateTest, path_added_after_check_waits_for_all_paths)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    int selected = 0;
    ctx_.n_path = 2;
    use_rate(kRate, 2U * kFullPacket); // [状態] - 集中許容量を、2 経路のそれぞれへ 1 個ずつ送れる量とする。

    // [状態] - 296 バイトのパケットになるメッセージを、3 件登録する。
    push_message(kFullMessage);
    push_message(kFullMessage);
    push_message(kFullMessage);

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
    // [確認_正常系] - sent_seqs() の戻り値が、通番ごとに 2 経路ずつの順であること。
    EXPECT_EQ((std::vector<uint32_t>{0U, 0U, 1U, 1U, 2U, 2U}), sent_seqs());

    // [確認_正常系] - 2 経路の分の残量がたまるたびに、0、592、1,184 マイクロ秒の時点で送ること。
    EXPECT_EQ((std::vector<int64_t>{0, 0, 592, 592, 1184, 1184}), sent_times_us());
}

// 残量を待つ間に渡された再送を、新しい DATA より先に、残量の範囲で送ることの確認
// potr-req: id=POTR-DELIVERY-FUNC-047; uuid=d10b3b84-6ea6-4c82-8250-ea4f134fbbef
TEST_F(potrSendThreadRateTest, resend_is_sent_first_within_limit)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    hold_sent(2U);                // [状態] - 103 バイトのパケットの DATA を、通番 0 と 1 で送り終えた状態にする。
    use_rate(kRate, kFullPacket); // [状態] - 集中許容量を、1 パケットの最大長とする。

    // [状態] - 296 バイトのパケットになる新しいメッセージを、2 件登録する。
    push_message(kFullMessage);
    push_message(kFullMessage);
    at(50 * kUs,
       [this]() { request_resend(1U); }); // [状態] - 50 マイクロ秒の時点で通番 1、60 の時点で 0 の再送を渡す。
    at(60 * kUs, [this]() { request_resend(0U); });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 新しい通番 2、再送の 0 と 1、新しい通番 3 の順に送ること。
    EXPECT_EQ((std::vector<uint32_t>{2U, 0U, 1U, 3U}), sent_seqs());

    // [確認_正常系] - それぞれ、必要な残量がたまった 0、103、206、502 マイクロ秒の時点で送ること。
    EXPECT_EQ((std::vector<int64_t>{0, 103, 206, 502}), sent_times_us());
    const potr_internal_response_record *record = potr_internal_window_send_resend_record(&ctx_.send_window, 0U);
    ASSERT_NE(nullptr, record); // [確認_正常系] - 通番 0 に、再送した記録があること。

    // [確認_正常系] - 重ねて再送しないために使う時刻が、渡された時刻ではなく、再送した 103 マイクロ秒の時点であること。
    EXPECT_EQ(103 * kUs, record->sent_at.tv_nsec);
}

// 待たずに送った制御パケットの分を、後に続く DATA が待って埋め合わせることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-015; uuid=d0eba4a7-a32a-4079-83f3-9530649b3ca3
TEST_F(potrSendThreadRateTest, control_packets_delay_following_data)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    use_rate(kRate, kFullPacket); // [状態] - 集中許容量を、1 パケットの最大長とする。

    // [状態] - 296 バイトのパケットになるメッセージを、2 件登録する。
    push_message(kFullMessage);
    push_message(kFullMessage);

    // [状態] - 100 マイクロ秒の時点で、ほかのスレッドが 500 バイトの制御パケットを送る。
    at(100 * kUs, [this]() { (void)potr_internal_send_limiter_consume(&ctx_.send_limiter, 500U); });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 2 個目の DATA を、制御パケットの 500 バイトの分だけ遅い 796 マイクロ秒の時点で送ること。
    EXPECT_EQ((std::vector<int64_t>{0, 796}), sent_times_us());
}

// 残量を待つ間に相手が送出を止めた場合に、残量がたまっても、再開するまで送らないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-013; uuid=4a3efcd2-189f-4b57-aae2-82304f5ba845
TEST_F(potrSendThreadRateTest, flow_control_is_rechecked_after_wait)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    int suppressed = 0;
    use_rate(kRate, kFullPacket); // [状態] - 集中許容量を、1 パケットの最大長とする。

    // [状態] - 296 バイトのパケットになるメッセージを、2 件登録する。
    push_message(kFullMessage);
    push_message(kFullMessage);
    cplat_atomic_store_u64(&ctx_.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - potr_internal_flow_control_suppressed() から、待ち時間に 1 秒を設定して suppressed を返すように既定動作を設定する。
    ON_CALL(mock_porter_, potr_internal_flow_control_suppressed(_, _, _, _))
        .WillByDefault(
            [&suppressed](potr_context *, cplat_monotonic_time, cplat_timespan *wait, uint32_t *)
            {
                *wait = cplat_timespan{1, 0};
                return suppressed;
            });

    // [状態] - 相手が、100 マイクロ秒の時点で送出を止め、2,000 マイクロ秒の時点で再開させる。
    at(100 * kUs,
       [this, &suppressed]()
       {
           suppressed = 1;
           potr_internal_send_queue_wake_flow(&ctx_.send_queue);
       });
    at(2000 * kUs,
       [this, &suppressed]()
       {
           suppressed = 0;
           potr_internal_send_queue_wake_flow(&ctx_.send_queue);
       });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    // [確認_正常系] - 2 個目の DATA を、再開した 2,000 マイクロ秒の時点で送ること。
    EXPECT_EQ((std::vector<int64_t>{0, 2000}), sent_times_us());
}

// 残量が負の間に相手が切断された場合に、残量が戻るのを待たずに、メッセージと再送の処理を終えることの確認
// potr-req: id=POTR-DELIVERY-FUNC-010; uuid=9c2e3912-5eb9-4657-989f-b3d5717f0f7d
TEST_F(potrSendThreadRateTest, disconnected_peer_ends_wait_while_budget_is_negative)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    int is_disconnected = 0;
    hold_sent(1U);
    use_rate(kRate, kFullPacket); // [状態] - 集中許容量を、1 パケットの最大長とする。

    // [状態] - 5,000 バイトの制御パケットを送り、残量が負の状態にする。
    (void)potr_internal_send_limiter_consume(&ctx_.send_limiter, 5000U);
    push_message(kFullMessage); // [状態] - 296 バイトのパケットになるメッセージを、1 件登録する。

    // [状態] - 相手が切断された後は、送れる経路がない選択を返すように既定動作を設定する。
    ON_CALL(mock_porter_, potr_internal_path_group_select(_, _, _))
        .WillByDefault(
            [&is_disconnected](potr_context *, potr_internal_peer_context *, potr_internal_path_group_result *selection)
            {
                *selection = {};
                selection->disconnected = static_cast<uint8_t>(is_disconnected);
                selection->data_paths = static_cast<uint8_t>(1 - is_disconnected);
                selection->selected_paths = selection->data_paths;
                return POTR_OK;
            });

    // [状態] - 100 マイクロ秒の時点で、通番 0 の再送が渡され、相手が切断される。
    at(100 * kUs,
       [this, &is_disconnected]()
       {
           is_disconnected = 1;
           request_resend(0U);
           potr_internal_send_queue_wake_flow(&ctx_.send_queue);
       });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    EXPECT_TRUE(sent_.empty());              // [確認_異常系] - sent_.empty() の戻り値が true であること。
    EXPECT_EQ(100 * kUs, now_ns_);           // [確認_異常系] - 切断された時点で待つのをやめること。
    EXPECT_EQ(0U, ctx_.send_queue.inflight); // [確認_異常系] - ctx_.send_queue.inflight が 0 であること。
}

// 残量を待つ間に送信キューが中断された場合に、待つのをやめ、送れなかったメッセージを失敗として記録することの確認
TEST_F(potrSendThreadRateTest, abort_ends_wait)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    use_rate(kRate, kFullPacket); // [状態] - 集中許容量を、1 パケットの最大長とする。

    // [状態] - 296 バイトのパケットになるメッセージを、2 件登録する。
    push_message(kFullMessage);
    push_message(kFullMessage);

    // [状態] - 100 マイクロ秒の時点で、送信キューを POTR_ERR_TIMEOUT で中断する。
    at(100 * kUs, [this]() { potr_internal_send_queue_abort(&ctx_.send_queue, POTR_ERR_TIMEOUT); });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、終わるまで動かす。

    // Assert
    EXPECT_EQ(1U, sent_.size());             // [確認_異常系] - sent_.size() の戻り値が 1 であること。
    EXPECT_EQ(100 * kUs, now_ns_);           // [確認_異常系] - 中断した時点で待つのをやめること。
    EXPECT_EQ(0U, ctx_.send_queue.inflight); // [確認_異常系] - 取り出したメッセージの結果を、すべて記録すること。
}

// 残量を確かめる時刻を取得できない場合に、サービスを異常終了とすることの確認
TEST_F(potrSendThreadRateTest, clock_failure_ends_service)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    use_rate(kRate, kFullPacket); // [状態] - 集中許容量を、1 パケットの最大長とする。

    // [状態] - 296 バイトのパケットになるメッセージを、2 件登録する。
    push_message(kFullMessage);
    push_message(kFullMessage);
    at(100 * kUs, [this]() { clock_result_ = CPLAT_ERR_UNKNOWN; }); // [状態] - 残量を待つ間に、時刻を取得できなくする。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、終わるまで動かす。

    // Assert
    EXPECT_EQ(1U, sent_.size()); // [確認_異常系] - sent_.size() の戻り値が 1 であること。

    // [確認_異常系] - ctx_.fatal_error が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, cplat_atomic_load_i32(&ctx_.fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE));

    // [確認_異常系] - ctx_.send_queue.failure が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, ctx_.send_queue.failure);
}

// 残量を待った場合だけ、待ち始めたことと待った時間を、VERBOSE の診断出力に残すことの確認
TEST_F(potrSendThreadRateTest, wait_is_logged)
{
    // Arrange
    // [サブ手順参照 名前=potrSendThreadQueueFixture.SetUp]
    std::vector<std::string> before_wait;
    std::vector<std::string> logged;
    use_rate(kRate, kFullPacket); // [状態] - 集中許容量を、1 パケットの最大長とする。

    // [状態] - 296 バイトのパケットになるメッセージを、2 件登録する。
    push_message(kFullMessage);
    push_message(kFullMessage);

    // [状態] - VERBOSE の診断出力のうち、"send rate limit" を含むものを残す。
    ON_CALL(mock_cplat_, cplat_tracer_writef_at(_, _, _, _))
        .WillByDefault(
            [this, &before_wait, &logged](cplat_tracer *, cplat_trace_level level, const cplat_utc_time *,
                                          const char *message)
            {
                if (level == CPLAT_TRACE_LEVEL_VERBOSE &&
                    std::string(message).find("send rate limit") != std::string::npos)
                {
                    (sent_.empty() ? before_wait : logged).push_back(message);
                }
                return CPLAT_OK;
            });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadQueueFixture.runSendThread]
    runSendThread(); // [手順] - 送信スレッドを、送るものがなくなるまで動かす。

    // Assert
    EXPECT_TRUE(before_wait.empty()); // [確認_正常系] - 待たずに送る間は、出力しないこと。
    ASSERT_EQ(2U, logged.size());     // [確認_正常系] - logged.size() の戻り値が 2 であること。

    // [確認_正常系] - logged[0] が "send rate limit reached, waiting to send 296 bytes" を含むこと。
    EXPECT_THAT(logged[0], HasSubstr("send rate limit reached, waiting to send 296 bytes"));

    // [確認_正常系] - logged[1] が "waited 0.000296000 s for send rate limit" を含むこと。
    EXPECT_THAT(logged[1], HasSubstr("waited 0.000296000 s for send rate limit"));
}
