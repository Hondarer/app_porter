#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/porter_result.h>
#include <porter/potr_delivery.h>
#include <porter/potr_flow_control.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/receiver_report.h>
#include <porter/protocol/window.h>
#include "thread_recv_slot.h"
#include "thread_recv_window.h"

#include <cstdint>
#include <initializer_list>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

/** 通番が一巡する位置で 8 個の DATA を送り終え、新しい 4 個 (通番 0 から 3) だけを保持した、unicast_bidir のサービスを用意します。 */
class threadRecvWindowNackTest : public Test
{
  protected:
    static constexpr int64_t kMs = 1000000;
    static constexpr uint32_t kWindowSize = 4U;             /**< 保持する DATA の数。 */
    static constexpr uint32_t kFirstSent = UINT32_MAX - 3U; /**< 最初に送った通番。 */
    static constexpr uint32_t kMissing = UINT32_MAX;        /**< 送ったが、保持していない通番。 */
    static constexpr uint32_t kUnsent = 4U;                 /**< まだ送っていない通番。 */
    static constexpr uint64_t kNextCounter = 1000U;

    // [サブ手順 名前=threadRecvWindowNackTest.SetUp]
    void SetUp() override
    {
        const potr_internal_packet_session_hdr header = {};
        const uint8_t payload[100] = {};

        ctx_.service.type = POTR_TYPE_UNICAST_BIDIR;
        ctx_.global.window_size = kWindowSize;
        ctx_.global.max_payload = 128U;
        ctx_.recv_payload_capacity = 128U;
        ctx_.n_path = 1;
        ctx_.recv_buf = recv_buf_;
        potr_internal_tx_session_init(&ctx_.tx_session);
        // [状態] - 届いたことを確かめた DATA がない状態にする。
        potr_internal_delivery_init(&ctx_.delivery, kFirstSent);
        delegate_real_cplat_local_lock_create(&ctx_.send_window_mutex);
        delegate_real_cplat_local_lock_create(&ctx_.callback_mutex);
        // [状態確認] - potr_internal_send_queue_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_init(&ctx_.send_queue, 4U, 128U));
        // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&ctx_.send_window, kFirstSent, kWindowSize, 128U, 1));
        for (uint32_t seq = kFirstSent; seq != kUnsent; seq++)
        {
            potr_packet data = {};
            // [状態確認] - potr_internal_packet_build_packed() の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK,
                      potr_internal_packet_build_packed(&data, &header, seq, payload, sizeof(payload), kWindowSize));
            // [状態確認] - potr_internal_window_send_push() の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&ctx_.send_window, &data));
        }
        // [状態] - 100 バイトの DATA を UINT32_MAX - 3 から 3 までの通番で送り、0 から 3 だけを保持した局を用意する。
        slot_.ctx = &ctx_;
        slot_.send_window = &ctx_.send_window;
        slot_.send_window_mutex = ctx_.send_window_mutex;
        slot_.session_id = &ctx_.session_id;
        slot_.session_ts = &ctx_.session_ts;
        slot_.dest_addr = ctx_.dest_addr;
        slot_.reject_record = &ctx_.reject_record;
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
        // [状態] - potr_internal_udp_sendto() から、REJECT で伝えた通番と相手を残して POTR_OK を返すように既定動作を設定する。
        ON_CALL(mock_porter_, potr_internal_udp_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
                {
                    potr_packet sent = {};
                    EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&sent, wire, size));
                    EXPECT_EQ(static_cast<uint32_t>(POTR_FLAG_REJECT), static_cast<uint32_t>(sent.flags));
                    potr_internal_packet_session_hdr target = {};

                    if (reject_is_well_formed(&sent) != 0)
                    {
                        session_identity_decode(sent.payload, &target);
                    }

                    rejected_.push_back(sent.ack_num);
                    reject_targets_.push_back(target.session_id);
                    return POTR_OK;
                });
    }
    // [サブ手順終了]

    void TearDown() override
    {
        potr_internal_window_dispose(&ctx_.send_window);
        potr_internal_send_queue_dispose(&ctx_.send_queue);
        delegate_real_cplat_local_lock_dispose(ctx_.callback_mutex);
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
        receive_request(at_ns, {ack_num}, accepted, max_receive_payload);
    }

    /* 通番の列 sequences (小さい順) の再送を 1 つの要求で求める NACK を、at_ns の時点で、requester_ から受ける。 */
    void receive_request(int64_t at_ns, const std::vector<uint32_t> &sequences, potr_internal_u128 accepted = {0U, 0U},
                         uint16_t max_receive_payload = 128U)
    {
        potr_packet nack = {};
        uint8_t bitmap[POTR_NACK_BITMAP_SIZE] = {};
        uint8_t payload[POTR_NACK_PAYLOAD_SIZE] = {};
        const potr_internal_packet_session_hdr header = {};

        for (uint32_t seq : sequences)
        {
            nack_bitmap_set(bitmap, seq - sequences.front());
        }

        EXPECT_EQ(POTR_OK, potr_internal_packet_build_nack(&nack, &header, sequences.front(), payload,
                                                           static_cast<uint32_t>(accepted.hi), accepted.lo, bitmap));
        nack.payload_size = sizeof(payload);
        nack.session_id = requester_;

        now_ns_ = at_ns;
        nack.flags = POTR_FLAG_NACK;
        nack.ack_num = sequences.front();
        nack.max_receive_payload = max_receive_payload;
        thread_recv_window_on_nack(&slot_, &nack);
    }

    /* 送信スレッドが、渡された再送を at_ns の時点で、path_count 個の経路へ、最後の番号を counter として送る。 */
    void resend_at(int64_t at_ns, uint32_t seq, potr_internal_u128 counter = {0U, 900U}, uint32_t path_count = 1U)
    {
        potr_internal_window_send_clear_resend(&ctx_.send_window, seq);
        potr_internal_window_send_record_resend(&ctx_.send_window, seq, {counter, path_count, 0U}, time_at(at_ns));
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
    uint32_t requester_ = 0U; /**< 再送を求める相手のセッション識別子。 */
    std::vector<uint32_t> rejected_;
    std::vector<uint32_t> reject_targets_;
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
    const int second_taken = potr_internal_send_queue_take_resend(&ctx_.send_queue);

    // Assert
    EXPECT_EQ(1, first_mark);   // [確認_正常系] - first_mark が 1 であること。(渡す印を付けたことの確認)
    EXPECT_EQ(1, first_taken);  // [確認_正常系] - first_taken が 1 であること。(送信スレッドへ知らせたことの確認)
    EXPECT_EQ(0, second_taken); // [確認_正常系] - second_taken が 0 であること。(重ねて渡さないことの確認)
    // [確認_正常系] - 通番 2 の再送の記録がないこと。(再送の時刻を、受信スレッドが記録しないことの確認)
    EXPECT_EQ(nullptr, potr_internal_window_send_resend_record(&ctx_.send_window, 2U));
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
    receive_nack(0, kMissing);             // [手順] - 保持していない通番 UINT32_MAX の NACK を受ける。
    receive_nack(200 * kMs - 1, kMissing); // [手順] - 200 ミリ秒に 1 ナノ秒足りない時点で、同じ通番の NACK を受ける。
    const size_t within_interval = rejected_.size();
    receive_nack(200 * kMs, kMissing); // [手順] - 200 ミリ秒の時点で、同じ通番の NACK を受ける。
    const int taken = potr_internal_send_queue_take_resend(&ctx_.send_queue);

    // Assert
    EXPECT_EQ(1U, within_interval); // [確認_異常系] - within_interval が 1 であること。
    // [確認_異常系] - rejected_ が、通番 UINT32_MAX の 2 件であること。
    EXPECT_EQ((std::vector<uint32_t>{kMissing, kMissing}), rejected_);
    EXPECT_EQ(0, taken); // [確認_異常系] - taken が 0 であること。(送信スレッドへ渡さないことの確認)
}

// 1 つの要求で window_size 個をすべて求められても、すべてを 1 回ずつ再送し、直後の同じ要求では重ねて再送しないことの確認
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_F(threadRecvWindowNackTest, whole_window_is_resent_once)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    const potr_internal_packet_session_hdr header = {};
    const uint8_t payload[1] = {};
    std::vector<uint32_t> sequences;
    int first = 0;
    int repeated = 0;
    int after_interval = 0;

    // [状態] - 送信ウィンドウを、最大の 256 個を保持できる大きさで作り直し、256 個の DATA を保持する。
    potr_internal_window_dispose(&ctx_.send_window);
    // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&ctx_.send_window, 0U, POTR_MAX_WINDOW_SIZE, 64U, 1));

    for (uint32_t seq = 0U; seq < POTR_MAX_WINDOW_SIZE; seq++)
    {
        potr_packet data = {};
        // [状態確認] - potr_internal_packet_build_packed() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&data, &header, seq, payload, sizeof(payload),
                                                             POTR_MAX_WINDOW_SIZE));
        // [状態確認] - potr_internal_window_send_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&ctx_.send_window, &data));
        sequences.push_back(seq);
    }

    // Pre-Assert

    // Act
    receive_request(0, sequences); // [手順] - 256 個の再送を、1 つの要求で求める。

    for (uint32_t seq : sequences)
    {
        first += take_resend(seq);
        resend_at(0, seq); // [手順] - 渡された再送を、すべて送る。
    }

    receive_request(200 * kMs - 1, sequences); // [手順] - 200 ミリ秒に 1 ナノ秒足りない時点で、同じ要求を受ける。

    for (uint32_t seq : sequences)
    {
        repeated += take_resend(seq);
    }

    receive_request(200 * kMs, sequences); // [手順] - 200 ミリ秒の時点で、同じ要求を受ける。

    for (uint32_t seq : sequences)
    {
        after_interval += take_resend(seq);
    }

    // Assert
    EXPECT_EQ(256, first);          // [確認_正常系] - 256 個すべての再送を渡すこと。
    EXPECT_EQ(0, repeated);         // [確認_正常系] - 200 ミリ秒の間は、1 つも重ねて渡さないこと。
    EXPECT_EQ(256, after_interval); // [確認_正常系] - 200 ミリ秒の後は、256 個すべてを渡すこと。
}

// 断る番号が 1 つでもあれば、その最初の番号だけを 1 回断り、同じ要求のほかの番号を再送しないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_F(threadRecvWindowNackTest, first_refused_sequence_is_rejected_alone)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    requester_ = 77U; // [状態] - 要求する相手のセッション識別子を 77 とする。

    // Pre-Assert

    // Act
    // [手順] - 保持していない通番 UINT32_MAX - 1 と UINT32_MAX、保持している通番 0 と 2 を、1 つの要求で求める。
    receive_request(0, {kMissing - 1U, kMissing, 0U, 2U});

    // Assert
    // [確認_異常系] - rejected_ が、通番 UINT32_MAX - 1 の 1 件であること。
    EXPECT_EQ((std::vector<uint32_t>{kMissing - 1U}), rejected_);

    // [確認_異常系] - REJECT に載せた相手が、要求した相手の 77 であること。
    EXPECT_EQ((std::vector<uint32_t>{77U}), reject_targets_);
    EXPECT_EQ(0, take_resend(0U)); // [確認_異常系] - 通番 0 の再送を渡さないこと。
    EXPECT_EQ(0, take_resend(2U)); // [確認_異常系] - 通番 2 の再送を渡さないこと。
}

// 要求にまだ送っていない番号が含まれる場合に、その番号だけを無視し、断りも、未達の記録もしないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_F(threadRecvWindowNackTest, unsent_sequences_are_ignored)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]

    // Pre-Assert

    // Act
    // [手順] - 保持している通番 3 と、まだ送っていない通番 4、5 を求める。
    receive_request(0, {3U, kUnsent, kUnsent + 1U});
    const int resent = take_resend(3U);
    receive_request(0, {kUnsent}); // [手順] - まだ送っていない通番 4 だけを求める。

    // Assert
    EXPECT_EQ(1, resent);           // [確認_正常系] - 通番 3 の再送を渡すこと。
    EXPECT_TRUE(rejected_.empty()); // [確認_正常系] - REJECT を返さないこと。

    // [確認_正常系] - 未達を記録しないこと。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx_.has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE));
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
    receive_nack(0, kMissing); // [状態] - 番号 kNextCounter で、保持していない通番の REJECT を返す。
    ctx_.tx_session.next_counter_lo = kNextCounter + 10U; // [状態] - 続けて、番号を kNextCounter + 9 まで使う。

    // Pre-Assert

    // Act
    // [手順] - しきい値に 1 足りない番号の NACK を受ける。
    receive_nack_with_counter(0, kMissing, {0U, kNextCounter + 2U});
    const size_t below = rejected_.size();
    receive_nack_with_counter(0, kMissing, {0U, kNextCounter + 3U}); // [手順] - しきい値の番号の NACK を受ける。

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
    receive_nack(0, kMissing);                                       // [手順] - 保持していない通番の NACK を受ける。
    ctx_.n_path = 1;                                                 // [手順] - 経路を 1 つ使えるようにする。
    receive_nack_with_counter(0, kMissing, {0U, kNextCounter - 1U}); // [手順] - 最後に使った番号の NACK を受ける。
    const size_t within_interval = rejected_.size();
    receive_nack(200 * kMs, kMissing); // [手順] - 200 ミリ秒の時点で、同じ通番の NACK を受ける。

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

namespace
{

/** 届いたことを確かめた番号の知り方です。 */
enum class KnownBy
{
    kNothing,  /**< 確かめていない。 */
    kNotice,   /**< 範囲の通知。 */
    kDataLimit /**< DATA に載った範囲。 */
};

/** REJECT を返すときに、未達を記録するかを確かめる場面です。 */
struct RefusalCase
{
    const char *name;
    potr_type type;
    int is_multi_peer;
    KnownBy known_by;
    uint32_t requested;           /**< 求める通番。 */
    uint32_t max_receive_payload; /**< 要求する相手が受け取れる大きさ。 */
    int expected_undelivered;
};

void PrintTo(const RefusalCase &, std::ostream *);
void PrintTo(const RefusalCase &p, std::ostream *os)
{
    *os << p.name;
}

const RefusalCase kRefusalCases[] = {
    {"unicast_missing", POTR_TYPE_UNICAST, 0, KnownBy::kNothing, UINT32_MAX, 128U, 1},
    {"unicast_too_large", POTR_TYPE_UNICAST, 0, KnownBy::kNothing, 0U, 64U, 1},
    {"unicast_missing_received", POTR_TYPE_UNICAST, 0, KnownBy::kNotice, UINT32_MAX, 128U, 0},
    {"bidir_missing", POTR_TYPE_UNICAST_BIDIR, 0, KnownBy::kNothing, UINT32_MAX, 128U, 1},
    {"bidir_too_large", POTR_TYPE_UNICAST_BIDIR, 0, KnownBy::kNothing, 0U, 64U, 1},
    {"bidir_missing_received", POTR_TYPE_UNICAST_BIDIR, 0, KnownBy::kNotice, UINT32_MAX, 128U, 0},
    {"bidir_missing_received_by_data_limit", POTR_TYPE_UNICAST_BIDIR, 0, KnownBy::kDataLimit, UINT32_MAX, 128U, 0},
    {"bidir_too_large_received", POTR_TYPE_UNICAST_BIDIR, 0, KnownBy::kNotice, 0U, 64U, 0},
    {"n1_server_missing", POTR_TYPE_UNICAST_BIDIR_N1, 1, KnownBy::kNothing, UINT32_MAX, 128U, 1},
    {"n1_server_missing_received", POTR_TYPE_UNICAST_BIDIR_N1, 1, KnownBy::kNotice, UINT32_MAX, 128U, 0},
    {"n1_server_missing_received_by_data_limit", POTR_TYPE_UNICAST_BIDIR_N1, 1, KnownBy::kDataLimit, UINT32_MAX, 128U,
     0}};

} // namespace

/** 断る要求の場面ごとに確かめる土台です。 */
class threadRecvWindowRefusalTest : public threadRecvWindowNackTest, public WithParamInterface<RefusalCase>
{
};

INSTANTIATE_TEST_SUITE_P(Cases, threadRecvWindowRefusalTest, ValuesIn(kRefusalCases),
                         [](const TestParamInfo<RefusalCase> &p) { return std::string(p.param.name); });

// 再送できない番号を断るときに、相手が受け取り済みと分かっている番号を除いて未達を記録し、受け取り済みの番号にも REJECT を返すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_P(threadRecvWindowRefusalTest, refusal_records_undelivered_unless_received)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp 回数=PARAM]
    const RefusalCase &param = GetParam();
    potr_internal_peer_context peer = {};
    potr_internal_delivery *delivery = &ctx_.delivery;
    ctx_.service.type = param.type;

    if (param.is_multi_peer != 0)
    {
        // [状態] - unicast_bidir_n1 のサーバーでは、相手ごとの状態を使うピアを用意する。
        ctx_.is_multi_peer = 1;
        peer.peer_id = 7U;
        peer.active = 1;
        peer.dest_addr[0].address = 1U;
        peer.dest_addr[0].port = cplat_hton16(4000U);
        potr_internal_tx_session_init(&peer.tx_session);
        peer.tx_session.next_counter_lo = kNextCounter;
        delivery = &peer.delivery;
        potr_internal_delivery_init(delivery, kFirstSent);
        slot_.peer = &peer;
        slot_.peer_id = peer.peer_id;
        slot_.dest_addr = peer.dest_addr;
        slot_.tx_session = &peer.tx_session;
        slot_.reject_record = &peer.reject_record;
    }

    if (param.known_by == KnownBy::kNotice)
    {
        delivery->is_notified = 1;
        delivery->confirmed_seq = 1U; // [状態] - 範囲の通知で、通番 0 まで届いたことを確かめた状態にする。
    }
    else if (param.known_by == KnownBy::kDataLimit)
    {
        // ウィンドウの先頭から末尾までの通番の差。保持する DATA の数より 1 小さい。
        constexpr uint32_t kWindowLastOffset = kWindowSize - 1U;
        // [状態] - DATA に載った範囲で、通番 0 の手前まで届いたと分かる送出上限を受けた状態にする。
        const uint64_t send_limit = POTR_FLOW_SEND_LIMIT_HELD | kWindowLastOffset;
        peer.flow_send_limit = send_limit;
        cplat_atomic_store_u64(&ctx_.flow_send_limit, send_limit, CPLAT_MEMORY_ORDER_RELEASE);
    }

    // Pre-Assert

    // Act
    // [手順] - 通番 param.requested の NACK を受ける。
    receive_nack(0, param.requested, static_cast<uint16_t>(param.max_receive_payload));

    // Assert
    // [確認_異常系 回数=PARAM] - 求められた通番の REJECT を 1 回返すこと。
    EXPECT_EQ((std::vector<uint32_t>{param.requested}), rejected_);

    // [確認_異常系 回数=PARAM] - 未達の記録が param.expected_undelivered と一致すること。
    EXPECT_EQ(param.expected_undelivered, cplat_atomic_load_i32(&ctx_.has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE));
}

// unicast_bidir_n1 のサーバーが、断った記録を相手ごとに持ち、同じ相手の重複した要求だけを無視することの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_F(threadRecvWindowNackTest, reject_is_recorded_for_each_peer)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
    potr_internal_peer_context peers[2] = {};
    ctx_.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx_.is_multi_peer = 1;

    for (size_t i = 0; i < 2U; i++)
    {
        peers[i].peer_id = static_cast<potr_peer_id>(7U + i);
        peers[i].active = 1;
        peers[i].dest_addr[0].address = 1U;
        peers[i].dest_addr[0].port = cplat_hton16(4000U);
        potr_internal_tx_session_init(&peers[i].tx_session);
        peers[i].tx_session.next_counter_lo = kNextCounter;
        potr_internal_delivery_init(&peers[i].delivery, kFirstSent);
    }
    // [状態] - unicast_bidir_n1 のサーバーに、番号 7 と 8 の相手を用意する。

    const auto receive_from = [&](potr_internal_peer_context *peer)
    {
        slot_.peer = peer;
        slot_.peer_id = peer->peer_id;
        slot_.dest_addr = peer->dest_addr;
        slot_.tx_session = &peer->tx_session;
        slot_.reject_record = &peer->reject_record;
        receive_nack(0, kMissing);
    };

    // Pre-Assert

    // Act
    receive_from(&peers[0]); // [手順] - 番号 7 の相手から、保持していない通番の NACK を受ける。
    receive_from(&peers[0]); // [手順] - 同じ時刻に、番号 7 の相手から、同じ通番の NACK をもう一度受ける。
    const size_t rejected_for_first = rejected_.size();
    receive_from(&peers[1]); // [手順] - 番号 8 の相手から、同じ通番の NACK を受ける。

    // Assert
    EXPECT_EQ(1U, rejected_for_first);            // [確認_異常系] - 番号 7 の相手へ REJECT を 1 回だけ返すこと。
    EXPECT_EQ(2U, rejected_.size());              // [確認_異常系] - 番号 8 の相手へも REJECT を返すこと。
    EXPECT_EQ(1U, peers[0].reject_record.is_set); // [確認_異常系] - 番号 7 の相手に、断った記録が残ること。
}

/** 2 つの受信者 (セッション識別子 11 と 12) が受信報告を送っている、片方向の一対多のサービスを用意します。 */
class threadRecvWindowSharedNackTest : public threadRecvWindowNackTest, public WithParamInterface<potr_type>
{
  protected:
    // [サブ手順 名前=threadRecvWindowSharedNackTest.SetUp]
    void SetUp() override
    {
        // [サブ手順参照 名前=threadRecvWindowNackTest.SetUp]
        threadRecvWindowNackTest::SetUp();
        ctx_.service.type = GetParam();
        ctx_.role = POTR_ROLE_SENDER;
        first_.session_id = 11U;
        first_.active = 1;
        first_.next = &second_;
        second_.session_id = 12U;
        second_.active = 1;
        ctx_.receivers = &first_; // [状態] - セッション識別子が 11 と 12 の受信者を登録する。
    }
    // [サブ手順終了]

    void TearDown() override
    {
        ctx_.receivers = nullptr;
        threadRecvWindowNackTest::TearDown();
    }

    potr_internal_receiver first_ = {};
    potr_internal_receiver second_ = {};
};

INSTANTIATE_TEST_SUITE_P(Types, threadRecvWindowSharedNackTest, Values(POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST),
                         [](const TestParamInfo<potr_type> &p)
                         { return std::string((p.param == POTR_TYPE_MULTICAST) ? "multicast" : "broadcast"); });

// 待つのをやめた受信者には、保持している番号でも断り、同じ番号を求めた別の受信者には再送することの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_P(threadRecvWindowSharedNackTest, excluded_receiver_is_refused_and_other_is_resent)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowSharedNackTest.SetUp 回数=PARAM]
    first_.flow_excluded = 1; // [状態] - 識別子 11 の受信者を、待つのをやめた状態にする。

    // Pre-Assert

    // Act
    requester_ = 11U;
    receive_nack(0, 1U); // [手順] - 識別子 11 の受信者から、保持している通番 1 の NACK を受ける。
    const int resent_to_excluded = take_resend(1U);
    requester_ = 12U;
    receive_nack(0, 1U); // [手順] - 識別子 12 の受信者から、同じ通番の NACK を受ける。
    const int resent_to_other = take_resend(1U);

    // Assert
    EXPECT_EQ(0, resent_to_excluded); // [確認_異常系 回数=PARAM] - 待つのをやめた受信者の要求では再送しないこと。
    EXPECT_EQ(1, resent_to_other);    // [確認_正常系 回数=PARAM] - 別の受信者の要求では再送すること。

    // [確認_異常系 回数=PARAM] - 通番 1 の REJECT を 1 回だけ返すこと。
    EXPECT_EQ((std::vector<uint32_t>{1U}), rejected_);

    // [確認_異常系 回数=PARAM] - REJECT の相手が、待つのをやめた受信者であること。
    EXPECT_EQ((std::vector<uint32_t>{11U}), reject_targets_);
}

// 1 つの受信者へ断った直後に、同じ番号を求めた別の受信者へも断り、同じ受信者へは 200 ミリ秒の間断らないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_P(threadRecvWindowSharedNackTest, refusal_is_remembered_for_each_receiver)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowSharedNackTest.SetUp 回数=PARAM]

    // Pre-Assert

    // Act
    // [手順] - 保持していない通番の NACK を、識別子 11、11、12、12 の受信者から順に受ける。
    for (uint32_t requester : {11U, 11U, 12U, 12U})
    {
        requester_ = requester;
        receive_nack(0, kMissing);
    }

    // Assert
    // [確認_異常系 回数=PARAM] - 受信者ごとに 1 回ずつ断ること。
    EXPECT_EQ((std::vector<uint32_t>{11U, 12U}), reject_targets_);
}

// 受け取った番号を知らせていない受信者へ断る場合は未達を記録し、受け取り済みの番号を断る場合は記録しないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_P(threadRecvWindowSharedNackTest, refusal_of_received_sequence_is_not_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowSharedNackTest.SetUp 回数=PARAM]
    first_.delivery.is_notified = 1;
    first_.delivery.confirmed_seq = 2U;  // [状態] - 識別子 11 の受信者に、通番 1 まで届いたことを確かめた状態にする。
    second_.delivery.confirmed_seq = 2U; // [状態] - 識別子 12 の受信者は、受け取った番号を知らせていない状態にする。

    // Pre-Assert

    // Act
    requester_ = 11U;
    receive_nack(0, kMissing); // [手順] - 識別子 11 の受信者から、保持していない通番の NACK を受ける。
    const int32_t after_received = cplat_atomic_load_i32(&ctx_.has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE);
    requester_ = 12U;
    receive_nack(0, kMissing); // [手順] - 識別子 12 の受信者から、同じ通番の NACK を受ける。

    // Assert
    EXPECT_EQ(0, after_received); // [確認_正常系 回数=PARAM] - 受け取り済みの番号では、未達を記録しないこと。

    // [確認_異常系 回数=PARAM] - 確かめていない番号では、未達を記録すること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx_.has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE));

    // [確認_異常系 回数=PARAM] - どちらの受信者にも REJECT を返すこと。
    EXPECT_EQ((std::vector<uint32_t>{11U, 12U}), reject_targets_);
}
