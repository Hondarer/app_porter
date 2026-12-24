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

    /* 通番 ack_num の再送を求める NACK を、at_ns の時点で受ける。 */
    void receive_nack(int64_t at_ns, uint32_t ack_num, uint16_t max_receive_payload = 128U)
    {
        potr_packet nack = {};

        now_ns_ = at_ns;
        nack.flags = POTR_FLAG_NACK;
        nack.ack_num = ack_num;
        nack.max_receive_payload = max_receive_payload;
        thread_recv_window_on_nack(&slot_, &nack);
    }

    /* 送信スレッドが、渡された再送を at_ns の時点で送る。 */
    void resend_at(int64_t at_ns, uint32_t seq)
    {
        potr_internal_window_send_clear_resend(&ctx_.send_window, seq);
        potr_internal_nack_dedup_record(ctx_.nack_dedup_buf, &ctx_.nack_dedup_next, seq, time_at(at_ns));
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
