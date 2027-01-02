#include "threadRecvWindowRawFixture.h"
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace
{

/** 再送する UDP の通信種別です。 */
struct ReorderType
{
    const char *name;
    potr_type type;
    int is_multi_peer;
};

void PrintTo(const ReorderType &, std::ostream *);
void PrintTo(const ReorderType &p, std::ostream *os)
{
    *os << p.name;
}

const ReorderType kReorderTypes[] = {{"unicast", POTR_TYPE_UNICAST, 0},
                                     {"multicast", POTR_TYPE_MULTICAST, 0},
                                     {"broadcast", POTR_TYPE_BROADCAST, 0},
                                     {"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 0},
                                     {"unicast_bidir_n1_server", POTR_TYPE_UNICAST_BIDIR_N1, 1}};

} // namespace

/** 通番 100 を待っている間に、同じ通番の PING を受ける局を用意します。欠番を待つ時間は 50 ミリ秒です。 */
class threadRecvWindowReorderTest : public threadRecvWindowRawTest, public WithParamInterface<ReorderType>
{
  protected:
    // [サブ手順 名前=threadRecvWindowReorderTest.SetUp]
    void SetUp() override
    {
        // [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
        threadRecvWindowRawTest::SetUp();

        if (GetParam().is_multi_peer != 0)
        {
            // [サブ手順参照 名前=threadRecvWindowRawTest.UseGroupPeer]
            // [状態確認] - UseGroupPeer() で致命的な失敗が発生しないこと。
            ASSERT_NO_FATAL_FAILURE(UseGroupPeer());
            potr_internal_tx_session_init(&peer.tx_session);
            peer.dest_addr[0].address = 1U;
            peer.dest_addr[0].port = cplat_hton16(4000U);
        }

        ctx.service.type = GetParam().type;
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.is_multi_peer = GetParam().is_multi_peer;
        ctx.service.src_port = 4000U;
        ctx.src_addr_resolved[0] = 1U;
        ctx.n_path = 1;
        ctx.recv_buf = wire_buf;
        slot.session_id = &ctx.session_id;
        slot.session_ts = &ctx.session_ts;
        slot.dest_addr = (GetParam().is_multi_peer != 0) ? peer.dest_addr : ctx.dest_addr;
        potr_internal_tx_session_init(&ctx.tx_session);

        // [状態] - 時刻のナノ秒部を、待つ時間の倍数にする。(multicast と broadcast で、期限に加える分散を 0 にするため)
        now = cplat_monotonic_time{1000, 0};

        // [状態] - potr_internal_udp_sendto() から、NACK で求めた通番を残して POTR_OK を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
                {
                    potr_packet sent = {};
                    EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&sent, wire, size));
                    EXPECT_EQ(static_cast<uint32_t>(POTR_FLAG_NACK), static_cast<uint32_t>(sent.flags));
                    requests.push_back(requestedSequences(sent));
                    return POTR_OK;
                });
    }
    // [サブ手順終了]

    /** 通番 seq_num の DATA を受ける。 */
    void receiveData(uint32_t seq_num)
    {
        const DataPacket packet(seq_num, "d");
        (void)thread_recv_window_accept_outer(&slot, &packet.packet, 0);
    }

    /** 次に割り当てる通番が seq_num の PING を受ける。 */
    void receivePing(uint32_t seq_num)
    {
        potr_packet packet = {};
        packet.flags = POTR_FLAG_PING;
        packet.seq_num = seq_num;
        thread_recv_window_scan_ping_gap(&slot, &packet, 0);
    }

    /** 欠番を待つ時間を 0 とし、通番 100 を待っている状態へ戻す。 */
    void restartWithoutReorderWait(cplat_monotonic_time started_at)
    {
        ctx.reorder_wait = cplat_timespan{0, 0};
        potr_internal_window_recv_reset(slot.recv_window, kFirstSeq);
        potr_internal_recv_gap_clear(slot.recv_gap);
        requests.clear();
        now = started_at;
    }

    /** 再送を求める期限から、いまの時刻までを差し引いた時間 [ns] を返す。 */
    int64_t nanosecondsUntilRequest() const
    {
        return (slot.recv_gap->request_at.tv_sec - now.tv_sec) * 1000000000 +
               (slot.recv_gap->request_at.tv_nsec - now.tv_nsec);
    }

    /** 指定した時間 [ns] だけ、テストの時刻を進める。 */
    void advanceNs(int64_t nanoseconds)
    {
        now.tv_nsec += nanoseconds;
        now.tv_sec += now.tv_nsec / 1000000000;
        now.tv_nsec %= 1000000000;
    }

    std::vector<std::vector<uint32_t>> requests; /**< 送った再送の要求ごとの、求めた通番。 */
    uint8_t wire_buf[256] = {};
};

INSTANTIATE_TEST_SUITE_P(Types, threadRecvWindowReorderTest, ValuesIn(kReorderTypes),
                         [](const TestParamInfo<ReorderType> &p) { return std::string(p.param.name); });

// 欠番を待つ間に、次に受け取る通番と同じ通番の PING が届いても、待つ期限を変えず、期限の後に 1 回だけ再送を要求することの確認
// potr-req: id=POTR-DELIVERY-FUNC-011; uuid=5f4ebd3c-2656-428f-9683-340467f3b7ca
TEST_P(threadRecvWindowReorderTest, same_sequence_ping_keeps_deadline)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowReorderTest.SetUp]
    receiveData(kFirstSeq + 1U); // [状態] - 通番 100 を受けずに、通番 101 の DATA を受ける。
    advanceMs(kReorderTimeoutMs - 1);

    // Pre-Assert

    // Act
    receivePing(kFirstSeq);                          // [手順] - 期限の 1 ミリ秒前に、通番 100 の PING を受ける。
    receiveData(kFirstSeq + 2U);                     // [手順] - 続けて、通番 102 の DATA を受ける。
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 期限の 1 ミリ秒前に、期限の経過を処理する。
    const size_t before = requests.size();
    advanceMs(1);
    receivePing(kFirstSeq); // [手順] - 期限の時点で、通番 100 の PING を受ける。
    const size_t after_ping = requests.size();
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 期限の時点で、期限の経過を処理する。

    // Assert
    EXPECT_EQ(0U, before);     // [確認_正常系 回数=PARAM] - 期限の前に再送を求めないこと。
    EXPECT_EQ(1U, after_ping); // [確認_正常系 回数=PARAM] - 期限の時点で届いた PING で、再送を求めること。

    // [確認_正常系 回数=PARAM] - 要求が 1 回で、求めた通番が 100 だけであること。
    EXPECT_EQ((std::vector<std::vector<uint32_t>>{{kFirstSeq}}), requests);
}

// 欠番を待つ間に同じ通番の PING が届き、その後に欠番の DATA が届いた場合に、再送を要求しないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-011; uuid=5f4ebd3c-2656-428f-9683-340467f3b7ca
TEST_P(threadRecvWindowReorderTest, late_data_ends_wait_without_request)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowReorderTest.SetUp]
    receiveData(kFirstSeq + 1U); // [状態] - 通番 100 を受けずに、通番 101 の DATA を受ける。

    // Pre-Assert

    // Act
    receivePing(kFirstSeq); // [手順] - 通番 100 の PING を受ける。
    receiveData(kFirstSeq); // [手順] - 通番 100 の DATA を受ける。
    advanceMs(kReorderTimeoutMs);
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 期限の時点で、期限の経過を処理する。

    // Assert
    EXPECT_TRUE(requests.empty()); // [確認_正常系 回数=PARAM] - 再送を求めないこと。

    // [確認_正常系 回数=PARAM] - slot.recv_window->next_seq が 102 であること。
    EXPECT_EQ(kFirstSeq + 2U, slot.recv_window->next_seq);
}

// NACK が、追跡中のセッションから受け入れた最大の送出番号を、暗号化の有無によらず載せることの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_P(threadRecvWindowReorderTest, nack_carries_highest_accepted_counter)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowReorderTest.SetUp]
    std::vector<std::pair<uint64_t, uint64_t>> counters; /* 上位 64 ビットと下位 64 ビット */
    ctx.reorder_wait = cplat_timespan{0, 0};             // [状態] - 欠番を待たずに、再送を要求する構成にする。
    slot.tx_session = &ctx.tx_session;
    slot.accepted_counter = &ctx.accepted_counter;

    // [状態] - 追跡中のセッションから、送出番号の上位が 3 で、下位が 5、9、7 の順にパケットを受け入れたことにする。
    for (uint64_t counter : {UINT64_C(5), UINT64_C(9), UINT64_C(7)})
    {
        potr_packet accepted = {};
        accepted.tx_counter_high = 3U;
        accepted.tx_counter = counter;
        potr_internal_accepted_counter_note(&ctx.accepted_counter, &accepted);
    }

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が 3 回呼び出されること。
    // [Pre-Assert手順] - NACK を開封し、載せた送出番号を残して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, _, _, _, _))
        .Times(3)
        .WillRepeatedly(
            [&](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                potr_packet sent = {};
                uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
                uint8_t plaintext[POTR_NACK_PAYLOAD_SIZE] = {};
                potr_internal_u128 resolved = {0U, 0U};
                potr_internal_tx_session sender = {};
                sender.next_counter_hi = 3U;
                sender.next_counter_lo = 100U;
                EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&sent, wire, size));
                EXPECT_EQ(POTR_OK, potr_internal_psk_derive_session_key(ctx.service.encrypt_key, sent.service_id, 0U,
                                                                        sent.session_tv_sec, sent.session_tv_nsec,
                                                                        sent.session_id, POTR_INTERNAL_PSK_DEST_UNICAST,
                                                                        0U, potr_internal_u128{0U, 0U}, key));
                EXPECT_EQ(POTR_OK, potr_internal_packet_open(&sent, static_cast<const uint8_t *>(wire),
                                                             (ctx.service.encrypt_enabled != 0) ? key : nullptr,
                                                             plaintext, sizeof(plaintext)));
                EXPECT_EQ(static_cast<uint32_t>(POTR_FLAG_NACK), static_cast<uint32_t>(sent.flags));
                EXPECT_EQ(POTR_OK, potr_internal_tx_session_resolve_nack(&sender, &sent, &resolved));
                counters.emplace_back(resolved.hi, resolved.lo);
                return POTR_OK;
            });

    // Act
    receiveData(kFirstSeq + kWindowSize); // [手順] - 暗号化なしで、受信ウィンドウより先の DATA を受ける。
    advanceMs(5);
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 5 ミリ秒後に、期限の経過を処理する。
    ctx.service.encrypt_enabled = 1;
    advanceMs(20);
    receiveData(kFirstSeq + kWindowSize); // [手順] - 20 ミリ秒後に、暗号化ありで、同じ DATA を受ける。
    ctx.accepted_counter.session_id = 1U;
    advanceMs(20);

    // [手順] - 20 ミリ秒後に、記録を別のセッションのものにして、同じ DATA を受ける。
    receiveData(kFirstSeq + kWindowSize);

    // Assert
    // [確認_正常系] - counters の上位と下位が、(3, 9)、(3, 9)、(0, 0) であること。(別のセッションの番号を載せないことの確認)
    EXPECT_EQ((std::vector<std::pair<uint64_t, uint64_t>>{{3U, 9U}, {3U, 9U}, {0U, 0U}}), counters);
}

// 離れた複数の欠番を 1 つの要求で求め、求めた後に気付いた欠番も、次に求められる時刻の後にまとめて求めることの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_P(threadRecvWindowReorderTest, separate_gaps_are_requested_together)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowReorderTest.SetUp 回数=PARAM]
    restartWithoutReorderWait(cplat_monotonic_time{1000, 0}); // [状態] - 欠番を待つ時間を 0 とする。

    // Pre-Assert

    // Act
    receiveData(kFirstSeq + 1U); // [手順] - 通番 101 の DATA を受ける。
    advanceMs(5);
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 5 ミリ秒後に、期限の経過を処理する。
    const std::vector<std::vector<uint32_t>> first = requests;
    receiveData(kFirstSeq + 3U); // [手順] - 続けて、通番 103 と 106 の DATA を受ける。
    receiveData(kFirstSeq + 6U);
    const size_t within_interval = requests.size();
    advanceMs(20);
    receivePing(kFirstSeq + 7U); // [手順] - 20 ミリ秒後に、次に使う通番が 107 の PING を受ける。

    // Assert
    // [確認_正常系 回数=PARAM] - 最初の要求が 1 回で、求めた通番が 100 だけであること。
    EXPECT_EQ((std::vector<std::vector<uint32_t>>{{kFirstSeq}}), first);
    EXPECT_EQ(1U, within_interval); // [確認_正常系 回数=PARAM] - 求めた直後に、重ねて求めないこと。

    // [確認_正常系 回数=PARAM] - 要求が合わせて 2 回であること。
    ASSERT_EQ(2U, requests.size());

    // [確認_正常系 回数=PARAM] - 2 回目の要求で求めた通番が、100、102、104、105 であること。
    EXPECT_EQ((std::vector<uint32_t>{kFirstSeq, kFirstSeq + 2U, kFirstSeq + 4U, kFirstSeq + 5U}), requests[1]);
}

// 最初の要求まで待つ時間が、multicast と broadcast で 0 から 5 ミリ秒、ほかの種別で 0 であり、求めた後の 10 から 20 ミリ秒は求め直さないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_P(threadRecvWindowReorderTest, request_times_stay_within_ranges)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowReorderTest.SetUp 回数=PARAM]
    constexpr int kTrials = 200;
    const int64_t first_limit_ns = type_uses_shared_destination(GetParam().type) ? 5000000 : 0;
    std::vector<int64_t> first_waits;
    std::vector<int64_t> next_waits;
    int early_requests = 0;
    int late_requests = 0;

    // Pre-Assert

    // Act
    for (int i = 0; i < kTrials; i++)
    {
        // [手順] - 時刻を変えながら、通番 100 を受けずに、通番 101 の DATA を受ける。
        restartWithoutReorderWait(cplat_monotonic_time{1000 + i, i * INT64_C(1234500)});
        receiveData(kFirstSeq + 1U);

        if (requests.empty())
        {
            const int64_t wait_ns = nanosecondsUntilRequest();

            // [手順] - 再送を求めていなければ、期限の 1 ナノ秒前と、期限の時点で、期限の経過を処理する。
            first_waits.push_back(wait_ns);
            advanceNs(wait_ns - 1);
            thread_recv_window_check_reorder_timeout(&slot);
            early_requests += static_cast<int>(requests.size());
            advanceNs(1);
            thread_recv_window_check_reorder_timeout(&slot);
        }
        else
        {
            first_waits.push_back(0);
        }

        late_requests += (requests.size() == 1U) ? 0 : 1;

        // [手順] - 求め直せる時刻の 1 ナノ秒前と、その時刻に、DATA を受ける。
        const int64_t next_ns = nanosecondsUntilRequest();
        next_waits.push_back(next_ns);
        advanceNs(next_ns - 1);
        receiveData(kFirstSeq + 2U);
        early_requests += static_cast<int>(requests.size()) - 1;
        advanceNs(1);
        receiveData(kFirstSeq + 3U);
        late_requests += (requests.size() == 2U) ? 0 : 1;
    }

    const auto first_range = std::minmax_element(first_waits.begin(), first_waits.end());
    const auto next_range = std::minmax_element(next_waits.begin(), next_waits.end());

    // Assert
    EXPECT_LE(0, *first_range.first); // [確認_正常系 回数=PARAM] - 最初の要求まで待つ時間が 0 以上であること。

    // [確認_正常系 回数=PARAM] - 最初の要求まで待つ時間が first_limit_ns 以下であること。
    EXPECT_GE(first_limit_ns, *first_range.second);

    // [確認_正常系 回数=PARAM] - 待つ時間が、multicast と broadcast だけで、回によって違うこと。
    EXPECT_EQ(first_limit_ns != 0, *first_range.first != *first_range.second);
    EXPECT_LE(10000000, *next_range.first); // [確認_正常系 回数=PARAM] - 求め直すまでの時間が 10 ミリ秒以上であること。

    // [確認_正常系 回数=PARAM] - 求め直すまでの時間が 20 ミリ秒以下であること。
    EXPECT_GE(20000000, *next_range.second);

    // [確認_正常系 回数=PARAM] - 求め直すまでの時間が、回によって違うこと。
    EXPECT_NE(*next_range.first, *next_range.second);
    EXPECT_EQ(0, early_requests); // [確認_正常系 回数=PARAM] - 期限の前に求めないこと。
    EXPECT_EQ(0, late_requests);  // [確認_正常系 回数=PARAM] - 期限の時点で 1 回だけ求めること。
}

// 最初の要求を待つ間に欠番が届けば求めず、求めた欠番が埋まった後の新しい欠番も、求め直せる時刻まで求めないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_P(threadRecvWindowReorderTest, filled_gap_is_not_requested_again)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowReorderTest.SetUp 回数=PARAM]
    const size_t immediate = type_uses_shared_destination(GetParam().type) ? 0U : 1U;
    restartWithoutReorderWait(cplat_monotonic_time{1000, 0}); // [状態] - 欠番を待つ時間を 0 とする。

    // Pre-Assert

    // Act
    receiveData(kFirstSeq + 1U); // [手順] - 通番 101、100 の順に DATA を受ける。
    receiveData(kFirstSeq);
    advanceMs(5);
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 5 ミリ秒後に、期限の経過を処理する。
    const size_t after_fill = requests.size();
    receiveData(kFirstSeq + 3U); // [手順] - 通番 102 を受けずに、通番 103 の DATA を受ける。
    const size_t after_new_gap = requests.size();
    advanceMs(20);
    receiveData(kFirstSeq + 4U); // [手順] - 20 ミリ秒後に、通番 104 の DATA を受ける。

    // Assert
    // [確認_正常系 回数=PARAM] - 待つ間に届いた通番 100 を、multicast と broadcast では求めないこと。
    EXPECT_EQ(immediate, after_fill);

    // [確認_正常系 回数=PARAM] - 新しい欠番に気付いた時点では求めないこと。
    EXPECT_EQ(immediate, after_new_gap);

    // [確認_正常系 回数=PARAM] - 時刻が過ぎた後に、1 回だけ求めること。
    ASSERT_EQ(immediate + 1U, requests.size());

    // [確認_正常系 回数=PARAM] - 最後に求めた通番が 102 だけであること。
    EXPECT_EQ((std::vector<uint32_t>{kFirstSeq + 2U}), requests.back());
}

// 通番が一巡する位置の欠番も、1 つの要求で求めることの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_P(threadRecvWindowReorderTest, request_covers_sequence_wraparound)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowReorderTest.SetUp 回数=PARAM]
    restartWithoutReorderWait(cplat_monotonic_time{1000, 0});

    // [状態] - 次に受け取る通番を UINT32_MAX - 1 とする。
    potr_internal_window_recv_reset(slot.recv_window, UINT32_MAX - 1U);

    // Pre-Assert

    // Act
    receiveData(1U); // [手順] - 一巡した後の通番 1 の DATA を受ける。
    advanceMs(5);
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 5 ミリ秒後に、期限の経過を処理する。

    // Assert
    // [確認_正常系 回数=PARAM] - 1 つの要求で、UINT32_MAX - 1、UINT32_MAX、0 を求めること。
    EXPECT_EQ((std::vector<std::vector<uint32_t>>{{UINT32_MAX - 1U, UINT32_MAX, 0U}}), requests);
}
