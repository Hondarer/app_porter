#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/window.h>
#include "thread_recv_slot.h"
#include "thread_recv_window.h"

#include <cstdint>
#include <vector>

using namespace testing;

/** 通番 0 から 3 の DATA を送り終えた、unicast_bidir のサービスを用意します。 */
class threadRecvWindowNackTest : public Test
{
  protected:
    static constexpr int64_t kMs = 1000000;
    static constexpr uint32_t kHeld = 4U;
    static constexpr uint64_t kNextCounter = 1000U;

    // [サブ手順 名前=threadRecvWindowNackTest.SetUp]
    void SetUp() override
    {
        const potr_internal_packet_session_hdr header = {};
        const uint8_t payload[100] = {};

        ctx_.service.type = POTR_TYPE_UNICAST_BIDIR;
        ctx_.global.max_payload = 128U;
        ctx_.recv_payload_capacity = 128U;
        ctx_.n_path = 1;
        ctx_.recv_buf = recv_buf_;
        potr_internal_tx_session_init(&ctx_.tx_session);
        delegate_real_cplat_local_lock_create(&ctx_.send_window_mutex);
        // [状態確認] - potr_internal_send_queue_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_init(&ctx_.send_queue, 4U, 128U));
        // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx_.send_window, 0U, 8U, 128U));
        for (uint32_t seq = 0U; seq < kHeld; seq++)
        {
            potr_packet data = {};
            // [状態確認] - potr_internal_packet_build_packed() の戻り値が POTR_OK であること。(確認 4 回)
            ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&data, &header, seq, payload, sizeof(payload)));
            // [状態確認] - potr_internal_window_send_push() の戻り値が POTR_OK であること。(確認 4 回)
            ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&ctx_.send_window, &data));
        }
        // [状態] - 100 バイトの DATA を、通番 0 から 3 で送信ウィンドウに保持した局を用意する。
        slot_.ctx = &ctx_;
        slot_.send_window = &ctx_.send_window;
        slot_.send_window_mutex = ctx_.send_window_mutex;
        slot_.session_id = &ctx_.session_id;
        slot_.session_ts = &ctx_.session_ts;
        slot_.dest_addr = ctx_.dest_addr;
        slot_.nack_dedup_buf = ctx_.nack_dedup_buf;
        slot_.nack_dedup_next = &ctx_.nack_dedup_next;
        slot_.tx_session = &ctx_.tx_session;
        ctx_.tx_session.next_counter_lo = kNextCounter;

        // [状態] - 送出番号を kNextCounter - 1 まで使ったことにする。
        // [状態] - cplat_monotonic_time_now() から、now_ns_ と clock_result_ を返すように既定動作を設定する。
        ON_CALL(mock_cplat_, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = time_at(now_ns_);
                    return clock_result_;
                });
        // [状態] - potr_internal_udp_sendto() から、REJECT で伝えた通番を残して POTR_OK を返すように既定動作を設定する。
        ON_CALL(mock_porter_, potr_internal_udp_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
                {
                    potr_packet sent = {};
                    EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&sent, wire, size));
                    EXPECT_EQ(static_cast<uint32_t>(POTR_FLAG_REJECT), static_cast<uint32_t>(sent.flags));
                    rejected_.push_back(sent.ack_num);
                    return POTR_OK;
                });
    }
    // [サブ手順終了]

    void TearDown() override
    {
        potr_internal_window_dispose(&ctx_.send_window);
        potr_internal_send_queue_dispose(&ctx_.send_queue);
        delegate_real_cplat_local_lock_dispose(ctx_.send_window_mutex);
    }

    static cplat_monotonic_time time_at(int64_t ns)
    {
        return cplat_monotonic_time{ns / 1000000000, ns % 1000000000};
    }

    /* 通番 ack_num の再送を求める NACK を、at_ns の時点で受ける。受け入れた最大の送出番号は 0 とする。 */
    void receive_nack(int64_t at_ns, uint32_t ack_num, uint16_t max_receive_payload = 128U)
    {
        receive_nack_with_counter(at_ns, ack_num, {0U, 0U}, max_receive_payload);
    }

    /* 受け入れた最大の送出番号 accepted を示す NACK を、at_ns の時点で受ける。 */
    void receive_nack_with_counter(int64_t at_ns, uint32_t ack_num, potr_internal_u128 accepted,
                                   uint16_t max_receive_payload = 128U)
    {
        potr_packet nack = {};
        uint8_t payload[POTR_NACK_PAYLOAD_SIZE] = {};
        const potr_internal_packet_session_hdr header = {};

        EXPECT_EQ(POTR_OK, potr_internal_packet_build_nack(&nack, &header, ack_num, payload,
                                                           static_cast<uint32_t>(accepted.hi), accepted.lo));
        nack.payload_size = sizeof(payload);

        now_ns_ = at_ns;
        nack.flags = POTR_FLAG_NACK;
        nack.ack_num = ack_num;
        nack.max_receive_payload = max_receive_payload;
        thread_recv_window_on_nack(&slot_, &nack);
    }

    /* 送信スレッドが、渡された再送を at_ns の時点で、path_count 個の経路へ、最後の番号を counter として送る。 */
    void resend_at(int64_t at_ns, uint32_t seq, potr_internal_u128 counter = {0U, 900U}, uint32_t path_count = 1U)
    {
        potr_internal_window_send_clear_resend(&ctx_.send_window, seq);
        potr_internal_nack_dedup_record(ctx_.nack_dedup_buf, &ctx_.nack_dedup_next, seq, {counter, path_count, 0U},
                                        time_at(at_ns));
    }

    /* 再送を送信スレッドへ渡したかを調べ、渡した場合は印を消す。渡した場合は 1、渡していない場合は 0 を返す。 */
    int take_resend(uint32_t seq)
    {
        const int marked = potr_internal_window_send_is_resend_marked(&ctx_.send_window, seq);

        potr_internal_window_send_clear_resend(&ctx_.send_window, seq);

        return marked;
    }

    NiceMock<Mock_cplat> mock_cplat_;
    NiceMock<Mock_porter> mock_porter_;
    potr_context ctx_ = {};
    thread_recv_slot slot_ = {};
    uint8_t recv_buf_[256] = {};
    int64_t now_ns_ = 0;
    int clock_result_ = CPLAT_OK;
    int pad_ = 0;
    std::vector<uint32_t> rejected_;
};

// 保持している DATA の再送を求められた場合に、自分では送らず、送信スレッドへ 1 回だけ渡すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_F(threadRecvWindowNackTest, held_data_is_handed_to_send_thread_once)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が呼び出されないこと。
    EXPECT_CALL(mock_porter_, potr_internal_udp_sendto(_, _, _, _, _, _)).Times(0);

    // Act
    receive_nack(0, 2U); // [手順] - 通番 2 の再送を求める NACK を受ける。
    const int first_mark = potr_internal_window_send_is_resend_marked(&ctx_.send_window, 2U);
    const int first_taken = potr_internal_send_queue_take_resend(&ctx_.send_queue);
    receive_nack(1000 * kMs, 2U); // [手順] - 再送を送る前の 1 秒後に、同じ通番の NACK を受ける。
    receive_nack(1000 * kMs, 2U,
                 64U); // [手順] - 続けて、64 バイトまでしか受け取れない相手から、同じ通番の NACK を受ける。
    const int second_taken = potr_internal_send_queue_take_resend(&ctx_.send_queue);

    // Assert
    EXPECT_EQ(1, first_mark);   // [確認_正常系] - first_mark が 1 であること。(渡す印を付けたことの確認)
    EXPECT_EQ(1, first_taken);  // [確認_正常系] - first_taken が 1 であること。(送信スレッドへ知らせたことの確認)
    EXPECT_EQ(0, second_taken); // [確認_正常系] - second_taken が 0 であること。(重ねて渡さないことの確認)
    // [確認_正常系] - ctx_.nack_dedup_next が 0 であること。(再送の時刻を、受信スレッドが記録しないことの確認)
    EXPECT_EQ(0, ctx_.nack_dedup_next);
}

// 同じ通番の NACK を重複として無視する 200 ミリ秒を、NACK を受けた時刻ではなく、再送した時刻から数えることの確認
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_F(threadRecvWindowNackTest, duplicate_interval_starts_at_resend)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    receive_nack(0, 1U);      // [状態] - 0 ミリ秒の時点で、通番 1 の NACK を受ける。
    resend_at(150 * kMs, 1U); // [状態] - 150 ミリ秒の時点で、送信スレッドが再送する。
    // [状態確認] - potr_internal_send_queue_take_resend() の戻り値が 1 であること。
    ASSERT_EQ(1, potr_internal_send_queue_take_resend(&ctx_.send_queue));

    // Pre-Assert

    // Act
    receive_nack(350 * kMs - 1,
                 1U); // [手順] - 再送から 200 ミリ秒に 1 ナノ秒足りない時点で、同じ通番の NACK を受ける。
    const int before = potr_internal_send_queue_take_resend(&ctx_.send_queue);
    receive_nack(350 * kMs, 1U); // [手順] - 再送から 200 ミリ秒の時点で、同じ通番の NACK を受ける。
    const int after = potr_internal_send_queue_take_resend(&ctx_.send_queue);

    // Assert
    EXPECT_EQ(0, before); // [確認_正常系] - before が 0 であること。
    EXPECT_EQ(1, after);  // [確認_正常系] - after が 1 であること。
}

// 送信ウィンドウにない通番には、受信スレッドがその場で REJECT を返し、返した時刻から 200 ミリ秒は繰り返さないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_F(threadRecvWindowNackTest, missing_data_is_rejected_immediately)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]

    // Pre-Assert

    // Act
    receive_nack(0, kHeld);             // [手順] - まだ送っていない通番 4 の NACK を受ける。
    receive_nack(200 * kMs - 1, kHeld); // [手順] - 200 ミリ秒に 1 ナノ秒足りない時点で、同じ通番の NACK を受ける。
    const size_t within_interval = rejected_.size();
    receive_nack(200 * kMs, kHeld); // [手順] - 200 ミリ秒の時点で、同じ通番の NACK を受ける。
    const int taken = potr_internal_send_queue_take_resend(&ctx_.send_queue);

    // Assert
    EXPECT_EQ(1U, within_interval); // [確認_異常系] - within_interval が 1 であること。
    // [確認_異常系] - rejected_ が、通番 4 の 2 件であること。
    EXPECT_EQ((std::vector<uint32_t>{kHeld, kHeld}), rejected_);
    EXPECT_EQ(0, taken); // [確認_異常系] - taken が 0 であること。(送信スレッドへ渡さないことの確認)
}

// 重複の判定で POTR_NACK_DEDUP_SLOTS 件の通番を覚え、超えた分は最も古い通番から忘れることの確認
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_F(threadRecvWindowNackTest, duplicate_check_remembers_latest_slots)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    std::vector<uint32_t> expected;
    // [状態] - 送信ウィンドウにない通番 100 から順に、POTR_NACK_DEDUP_SLOTS 件の NACK を受ける。
    for (uint32_t i = 0U; i < POTR_NACK_DEDUP_SLOTS; i++)
    {
        receive_nack(0, 100U + i);
        expected.push_back(100U + i);
    }

    // Pre-Assert

    // Act
    for (uint32_t i = 0U; i < POTR_NACK_DEDUP_SLOTS; i++)
    {
        receive_nack(0, 100U + i); // [手順] - 同じ通番の NACK を、もう一度ずつ受ける。
    }
    const std::vector<uint32_t> repeated = rejected_;
    receive_nack(0, 200U); // [手順] - 新しい通番 200 の NACK を受け、最も古い通番 100 を忘れさせる。
    receive_nack(0, 101U); // [手順] - 2 番目に古かった通番 101 と、最も古かった通番 100 の NACK を受ける。
    receive_nack(0, 100U);

    // Assert
    EXPECT_EQ(expected, repeated); // [確認_正常系] - repeated が、最初の POTR_NACK_DEDUP_SLOTS 件だけであること。
    expected.push_back(200U);
    expected.push_back(100U);
    EXPECT_EQ(expected, rejected_); // [確認_正常系] - rejected_ に、通番 200 と 100 だけが加わること。
}

// NACK の処理で時刻を扱えない場合に、応答せず、サービスを異常終了とすることの確認
TEST_F(threadRecvWindowNackTest, clock_failure_ends_service)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    clock_result_ = CPLAT_ERR_UNKNOWN; // [状態] - 時刻の取得を失敗させる。

    // Pre-Assert

    // Act
    receive_nack(0, 1U); // [手順] - 通番 1 の NACK を受ける。

    // Assert
    // [確認_異常系] - ctx_.fatal_error が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, cplat_atomic_load_i32(&ctx_.fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE));
    EXPECT_EQ(POTR_ERR_IO,
              ctx_.send_queue.failure); // [確認_異常系] - ctx_.send_queue.failure が POTR_ERR_IO であること。
    // [確認_異常系] - 通番 1 の再送を渡さないこと。
    EXPECT_EQ(0, potr_internal_window_send_is_resend_marked(&ctx_.send_window, 1U));
}

// 再送からの経過時間を求められない場合に、応答せず、サービスを異常終了とすることの確認
TEST_F(threadRecvWindowNackTest, elapsed_time_failure_ends_service)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    resend_at(0, 1U); // [状態] - 通番 1 を再送した記録を残す。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_monotonic_time_difference() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_monotonic_time_difference() から CPLAT_ERR_OUT_OF_RANGE を返す。
    EXPECT_CALL(mock_cplat_, cplat_monotonic_time_difference(_, _, _)).WillOnce(Return(CPLAT_ERR_OUT_OF_RANGE));

    // Act
    receive_nack(300 * kMs, 1U); // [手順] - 通番 1 の NACK を受ける。

    // Assert
    // [確認_異常系] - ctx_.fatal_error が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, cplat_atomic_load_i32(&ctx_.fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE));
    EXPECT_EQ(POTR_ERR_IO,
              ctx_.send_queue.failure); // [確認_異常系] - ctx_.send_queue.failure が POTR_ERR_IO であること。
    // [確認_異常系] - 通番 1 の再送を渡さないこと。
    EXPECT_EQ(0, potr_internal_window_send_is_resend_marked(&ctx_.send_window, 1U));
}

// 受け入れた最大の送出番号を使って失われた再送を見分けるしきい値が、再送の番号に経路の数の 3 倍を足した番号であることの確認
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_F(threadRecvWindowNackTest, lost_resend_threshold_scales_with_path_count)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    const uint32_t path_counts[] = {1U, 2U, 8U};
    std::vector<int> below;
    std::vector<int> reached;

    // Pre-Assert

    // Act
    for (uint32_t path_count : path_counts)
    {
        // [手順] - 最後の番号 900 で再送し、しきい値に 1 足りない番号と、しきい値の番号を示す NACK を、同じ時刻に受ける。
        resend_at(0, 1U, {0U, 900U}, path_count);
        receive_nack_with_counter(0, 1U, {0U, 900U + 3U * path_count - 1U});
        below.push_back(take_resend(1U));
        receive_nack_with_counter(0, 1U, {0U, 900U + 3U * path_count});
        reached.push_back(take_resend(1U));
    }

    // Assert
    // [確認_正常系] - below が、経路の数が 1、2、8 のどれでも 0 であること。(追い越しの範囲では再送しないことの確認)
    EXPECT_EQ((std::vector<int>{0, 0, 0}), below);

    // [確認_正常系] - reached が、経路の数が 1、2、8 のどれでも 1 であること。(200 ミリ秒を待たずに再送することの確認)
    EXPECT_EQ((std::vector<int>{1, 1, 1}), reached);
}

// 再送を送ってから 200 ミリ秒までの間に、番号で失われたと分からない場合は、時間の条件で判定することの確認
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_F(threadRecvWindowNackTest, undetected_lost_resend_waits_for_interval)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    resend_at(0, 1U, {0U, 900U}); // [状態] - 0 ミリ秒の時点で、番号 900 で再送する。

    // Pre-Assert

    // Act
    receive_nack_with_counter(200 * kMs - 1, 1U, {0U, 899U}); // [手順] - 再送より前の番号を示す NACK を受ける。
    const int before = take_resend(1U);
    receive_nack_with_counter(200 * kMs, 1U, {0U, 899U}); // [手順] - 200 ミリ秒の時点で、同じ NACK を受ける。
    const int after = take_resend(1U);

    // Assert
    EXPECT_EQ(0, before); // [確認_正常系] - before が 0 であること。
    EXPECT_EQ(1, after);  // [確認_正常系] - after が 1 であること。
}

// 番号の下位 96 ビットが一巡する前後でも、しきい値の判定が変わらないことの確認
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_F(threadRecvWindowNackTest, lost_resend_is_detected_across_96bit_wrap)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    // [状態] - 番号を 2^96 + 9 まで使い、2^96 - 1 で再送したことにする。
    ctx_.tx_session.next_counter_hi = UINT64_C(0x100000000);
    ctx_.tx_session.next_counter_lo = 10U;
    resend_at(0, 1U, {UINT64_C(0xFFFFFFFF), UINT64_MAX});

    // Pre-Assert

    // Act
    receive_nack_with_counter(0, 1U, {0U, 1U}); // [手順] - 一巡した後の番号 2^96 + 1 を示す NACK を受ける。
    const int below = take_resend(1U);
    receive_nack_with_counter(0, 1U, {0U, 2U}); // [手順] - 一巡した後の番号 2^96 + 2 を示す NACK を受ける。
    const int reached = take_resend(1U);

    // Assert
    EXPECT_EQ(0, below);   // [確認_正常系] - below が 0 であること。
    EXPECT_EQ(1, reached); // [確認_正常系] - reached が 1 であること。
}

// 複数の受信者が同じ通番を求めても、失われた再送を示した受信者の NACK にだけ応じ、応じた後は新しい再送の番号で判定することの確認
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_F(threadRecvWindowNackTest, receivers_share_latest_resend_counter)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    resend_at(0, 1U, {0U, 900U}, 2U); // [状態] - 2 つの経路へ、最後の番号 900 で再送する。

    // Pre-Assert

    // Act
    std::vector<int> resent;
    receive_nack_with_counter(1 * kMs, 1U, {0U, 899U}); // [手順] - 再送がまだ届いていない受信者 A の NACK を受ける。
    resent.push_back(take_resend(1U));
    receive_nack_with_counter(2 * kMs, 1U, {0U, 906U}); // [手順] - 再送を失った受信者 B の NACK を受ける。
    resent.push_back(take_resend(1U));
    resend_at(3 * kMs, 1U, {0U, 910U}, 2U); // [手順] - もう一度、最後の番号 910 で再送する。

    // [手順] - 最初の再送だけを失ったと分かる受信者 C の NACK を受ける。
    receive_nack_with_counter(4 * kMs, 1U, {0U, 915U});
    resent.push_back(take_resend(1U));
    receive_nack_with_counter(5 * kMs, 1U, {0U, 916U}); // [手順] - 2 回目の再送も失った受信者 B の NACK を受ける。
    resent.push_back(take_resend(1U));

    // Assert
    // [確認_正常系] - resent が 0、1、0、1 であること。(最後の再送の番号だけで判定することの確認)
    EXPECT_EQ((std::vector<int>{0, 1, 0, 1}), resent);
}

// 失われた REJECT も、送出番号で見分けて返し直すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_F(threadRecvWindowNackTest, lost_reject_is_detected_by_counter)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    receive_nack(0, kHeld);                               // [状態] - 番号 kNextCounter で、通番 4 の REJECT を返す。
    ctx_.tx_session.next_counter_lo = kNextCounter + 10U; // [状態] - 続けて、番号を kNextCounter + 9 まで使う。

    // Pre-Assert

    // Act
    // [手順] - しきい値に 1 足りない番号の NACK を受ける。
    receive_nack_with_counter(0, kHeld, {0U, kNextCounter + 2U});
    const size_t below = rejected_.size();
    receive_nack_with_counter(0, kHeld, {0U, kNextCounter + 3U}); // [手順] - しきい値の番号の NACK を受ける。

    // Assert
    EXPECT_EQ(1U, below);            // [確認_異常系] - below が 1 であること。
    EXPECT_EQ(2U, rejected_.size()); // [確認_異常系] - rejected_.size() が 2 であること。
}

// REJECT を 1 つの経路にも送れなかった場合は、番号で判定せず、200 ミリ秒が過ぎてから返し直すことの確認
TEST_F(threadRecvWindowNackTest, unsent_reject_waits_for_interval)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    ctx_.n_path = 0; // [状態] - 送れる経路がない状態にする。

    // Pre-Assert

    // Act
    receive_nack(0, kHeld);                                       // [手順] - 通番 4 の NACK を受ける。
    ctx_.n_path = 1;                                              // [手順] - 経路を 1 つ使えるようにする。
    receive_nack_with_counter(0, kHeld, {0U, kNextCounter - 1U}); // [手順] - 最後に使った番号の NACK を受ける。
    const size_t within_interval = rejected_.size();
    receive_nack(200 * kMs, kHeld); // [手順] - 200 ミリ秒の時点で、同じ通番の NACK を受ける。

    // Assert
    EXPECT_EQ(0U, within_interval);  // [確認_異常系] - within_interval が 0 であること。
    EXPECT_EQ(1U, rejected_.size()); // [確認_異常系] - rejected_.size() が 1 であること。
}

// まだ使っていない番号を示す NACK と、ペイロードの長さが違う NACK に応じないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_F(threadRecvWindowNackTest, malformed_nack_is_ignored)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    potr_packet nack = {};
    nack.flags = POTR_FLAG_NACK;
    nack.ack_num = 2U; // [状態] - ペイロードを持たない NACK を用意する。

    // Pre-Assert

    // Act
    receive_nack_with_counter(0, 1U, {0U, kNextCounter}); // [手順] - 次に使う番号を示す NACK を受ける。
    thread_recv_window_on_nack(&slot_, &nack);            // [手順] - ペイロードを持たない NACK を受ける。

    // Assert
    EXPECT_EQ(0, take_resend(1U)); // [確認_異常系] - take_resend(1U) の戻り値が 0 であること。
    EXPECT_EQ(0, take_resend(2U)); // [確認_異常系] - take_resend(2U) の戻り値が 0 であること。
}
