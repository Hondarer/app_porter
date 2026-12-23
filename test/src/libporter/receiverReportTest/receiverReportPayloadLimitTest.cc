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
#include <cplat/net/byteorder.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

using namespace testing;

// 片方向の送信者が受けるパケットを、受信者と時刻を指定して与える fixture。
class receiverReportPayloadLimitTest : public Test
{
  protected:
    // [サブ手順 名前=receiverReportPayloadLimitTest.SetUp]
    void SetUp() override
    {
        ctx = {};
        ctx.service.type = POTR_TYPE_MULTICAST;
        ctx.role = POTR_ROLE_SENDER;
        ctx.service.max_peers = 8;
        ctx.service.path_group[0] = 1;
        ctx.n_path = 1;
        ctx.global.max_payload = 1376U;
        ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;
        ctx.health_timeout.value = cplat_timespan{10, 0}; // [状態] - 監視の期限が 10 秒の multicast の送信者とする。
        // [状態] - cplat_monotonic_time_now() から、now_sec 秒を設定して CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = cplat_monotonic_time{now_sec, 0};
                    return CPLAT_OK;
                });
        // [状態] - 単一スレッドのテストとして、cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_lock(_, _)).WillByDefault(Return(CPLAT_OK));
        // [状態] - cplat_local_lock_unlock() は、何もしないように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    }
    // [サブ手順終了]

    // [サブ手順 名前=receiverReportPayloadLimitTest.TearDown]
    void TearDown() override
    {
        while (ctx.receivers != nullptr)
        {
            potr_internal_receiver *receiver = ctx.receivers;
            ctx.receivers = receiver->next;
            std::free(receiver);
        }
    }
    // [サブ手順終了]

    // [サブ手順 名前=receiverReportPayloadLimitTest.accept]
    // session の受信者から、自局の上限に limit を載せた flags のパケットを受ける。counter が 0 以外なら、暗号化したパケットとする。
    int accept(uint32_t session, uint32_t limit, uint16_t flags = POTR_FLAG_REPORT, uint64_t counter = 0U)
    {
        uint8_t states[POTR_MAX_PATH] = {};
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        const uint16_t wire_flags =
            cplat_hton16(static_cast<uint16_t>(flags | ((counter != 0U) ? POTR_FLAG_ENCRYPTED : 0U)));
        potr_packet packet = {};

        std::memcpy(wire + POTR_PACKET_FLAGS_OFFSET, &wire_flags, sizeof(wire_flags));
        states[0] = POTR_PING_STATE_NORMAL;
        packet.flags = flags;
        packet.session_id = session;
        packet.max_receive_payload = static_cast<uint16_t>(limit);
        packet.tx_counter = counter;
        if (flags == POTR_FLAG_REPORT)
        {
            packet.payload = states;
            packet.payload_size = POTR_MAX_PATH;
            packet.seq_num = report_allowance;
            packet.ack_num = (report_allowance != 0U) ? 100U + session : 0U;
        }
        return potr_internal_receiver_accept(&ctx, &packet, wire);
    }
    // [サブ手順終了]

    uint32_t peer_limit() const
    {
        return cplat_atomic_load_u32(&ctx.peer_payload_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int64_t now_sec = 100;
    uint32_t report_allowance = 0U; /* 受信報告に載せる許可数の上限。0 は送出上限なし。 */
    int _pad = 0;
};

// 受信者の値の最小値に合わせ、小さい受信者が期限切れになると大きくなり、戻ると再び小さくなることの確認
// potr-req: id=POTR-MESSAGE-FUNC-013; uuid=06c0cc90-7a7f-479a-91cf-0f1b0b52d71a
TEST_F(receiverReportPayloadLimitTest, follows_minimum_of_receivers_within_timeout)
{
    // Arrange
    // [サブ手順参照 名前=receiverReportPayloadLimitTest.SetUp]

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=receiverReportPayloadLimitTest.accept 回数=6]
    accept(1U, 1376U); // [手順] - 100 秒に、受信者 1 から値 1,376 の受信報告を受ける。
    const uint32_t single_limit = peer_limit();
    accept(2U, 1276U); // [手順] - 同じ時刻に、受信者 2 から値 1,276 の受信報告を受ける。
    const uint32_t joined_limit = peer_limit();
    now_sec = 109;
    accept(1U, 1376U); // [手順] - 109 秒に、受信者 1 だけから受信報告を受ける。
    const uint32_t before_expiry_limit = peer_limit();
    now_sec = 110; // [手順] - 受信者 2 の期限の 110 秒に、送信のときの走査を行う。
    (void)potr_internal_receiver_groups_locked(&ctx, cplat_monotonic_time{now_sec, 0});
    const uint32_t expired_limit = peer_limit();
    now_sec = 111;
    accept(2U, 1276U); // [手順] - 111 秒に、受信者 2 から同じ値の受信報告を再び受ける。
    const uint32_t returned_limit = peer_limit();
    accept(2U, 1300U); // [手順] - 受信者 2 から、大きくなった値 1,300 の受信報告を受ける。
    const uint32_t raised_limit = peer_limit();
    now_sec = 200; // [手順] - すべての受信者の期限が切れた後に、送信のときの走査を行う。
    (void)potr_internal_receiver_groups_locked(&ctx, cplat_monotonic_time{now_sec, 0});
    const uint32_t absent_limit = peer_limit();
    accept(3U, 0U); // [手順] - 200 秒に、値を知らせない受信者 3 から受信報告を受ける。
    const uint32_t unknown_limit = peer_limit();

    // Assert
    EXPECT_EQ(1376U, single_limit);        // [確認_正常系] - 1 台のときは、その値であること。
    EXPECT_EQ(1276U, joined_limit);        // [確認_正常系] - 加わった受信者を含めた最小値になること。
    EXPECT_EQ(1276U, before_expiry_limit); // [確認_正常系] - 期限の前は、最小値のままであること。
    EXPECT_EQ(1376U, expired_limit);       // [確認_正常系] - 期限が切れた受信者を除いた最小値になること。
    EXPECT_EQ(1276U, returned_limit);      // [確認_正常系] - 戻った受信者の値が、変わっていなくても反映されること。
    EXPECT_EQ(1300U, raised_limit);        // [確認_正常系] - 大きくなった値が反映されること。
    EXPECT_EQ(1300U, absent_limit);        // [確認_正常系] - 期限の内の受信者がいない間は、最後の値を残すこと。
    EXPECT_EQ(1300U, unknown_limit);       // [確認_正常系] - 値を知らせない受信者は、最小値を変えないこと。
}
// [サブ手順参照 名前=receiverReportPayloadLimitTest.TearDown]

// 受信報告を送らない受信者の値を NACK から取り込み、最後に届いたパケットの時刻で期限を数えることの確認
// [サブ手順参照 名前=receiverReportPayloadLimitTest.SetUp]
TEST_F(receiverReportPayloadLimitTest, counts_receiver_known_only_by_nack)
{
    // Arrange

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=receiverReportPayloadLimitTest.accept 回数=4]
    accept(1U, 1376U);                // [手順] - 100 秒に、受信者 1 から値 1,376 の受信報告を受ける。
    accept(2U, 600U, POTR_FLAG_NACK); // [手順] - 同じ時刻に、受信者 2 から値 600 の NACK だけを受ける。
    const uint32_t nack_limit = peer_limit();
    now_sec = 109;
    accept(1U, 1376U);
    accept(2U, 600U, POTR_FLAG_NACK); // [手順] - 109 秒に、両方の受信者から同じパケットを受ける。
    now_sec = 118;                    // [手順] - 最後の NACK から 9 秒後に、送信のときの走査を行う。
    (void)potr_internal_receiver_groups_locked(&ctx, cplat_monotonic_time{now_sec, 0});
    const uint32_t kept_limit = peer_limit();
    now_sec = 119;
    accept(1U, 1376U); // [手順] - 最後の NACK から 10 秒後に、受信者 1 から受信報告を受ける。
    const uint32_t expired_limit = peer_limit();

    // Assert
    EXPECT_EQ(600U, nack_limit);     // [確認_正常系] - NACK だけの受信者の値にも合わせること。
    EXPECT_EQ(600U, kept_limit);     // [確認_正常系] - 最後の NACK からの期限の前は、値を残すこと。
    EXPECT_EQ(1376U, expired_limit); // [確認_正常系] - 最後の NACK からの期限が過ぎると、その受信者を除くこと。
}
// [サブ手順参照 名前=receiverReportPayloadLimitTest.TearDown]

// 監視の期限を無効にした場合に受信者を期限切れにせず、暗号化ありでは古い番号の値を採用しないことの確認
// [サブ手順参照 名前=receiverReportPayloadLimitTest.SetUp]
TEST_F(receiverReportPayloadLimitTest, keeps_receivers_without_timeout_and_ignores_older_packet)
{
    // Arrange
    ctx.health_timeout.control = POTR_TIME_CONTROL_DISABLED; // [状態] - 監視の期限を無効にする。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=receiverReportPayloadLimitTest.accept 回数=5]
    accept(1U, 1376U, POTR_FLAG_REPORT, 5U); // [手順] - 受信者 1 から、番号 5 で値 1,376 の受信報告を受ける。
    accept(2U, 600U, POTR_FLAG_REPORT, 5U);  // [手順] - 受信者 2 から、番号 5 で値 600 の受信報告を受ける。
    now_sec = 100000;
    accept(1U, 1376U, POTR_FLAG_REPORT, 6U); // [手順] - 長い時間の後に、受信者 1 だけから受信報告を受ける。
    const uint32_t kept_limit = peer_limit();
    accept(2U, 1000U, POTR_FLAG_REPORT, 7U); // [手順] - 受信者 2 から、番号 7 で値 1,000 の受信報告を受ける。
    const int older_ret = accept(2U, 600U, POTR_FLAG_REPORT,
                                 6U); // [手順] - 受信者 2 から、追い越された番号 6 で値 600 の受信報告を受ける。
    const uint32_t newest_limit = peer_limit();

    // Assert
    EXPECT_EQ(600U, kept_limit);    // [確認_正常系] - 期限を無効にした場合は、届かなくなった受信者の値を残すこと。
    EXPECT_EQ(POTR_OK, older_ret);  // [確認_正常系] - 追い越された受信報告も受理すること。
    EXPECT_EQ(1000U, newest_limit); // [確認_正常系] - 追い越されたパケットの値には戻らないこと。
}
// [サブ手順参照 名前=receiverReportPayloadLimitTest.TearDown]

// 監視対象の一覧を、認証タグを含めて送る大きさに収まる数に抑え、値が変わったときに選び直すことの確認
// [サブ手順参照 名前=receiverReportPayloadLimitTest.SetUp]
TEST_F(receiverReportPayloadLimitTest, monitored_receivers_fit_in_one_packet)
{
    // Arrange
    ctx.flow_control_config.monitored_receiver_count = 8U;
    ctx.flow_control_config.request_lifetime = cplat_timespan{1, 0}; // [状態] - 監視する受信者の下限を 8 台とする。
    const auto count_monitored = [this]()
    {
        size_t count = 0U;
        for (const potr_internal_receiver *receiver = ctx.receivers; receiver != nullptr; receiver = receiver->next)
        {
            count += (receiver->flow_monitored != 0) ? 1U : 0U;
        }
        return count;
    };
    // [サブ手順参照 名前=receiverReportPayloadLimitTest.accept 回数=6]
    for (uint32_t session = 1U; session <= 6U; session++)
    {
        report_allowance = 10U;
        accept(session, 1376U); // [状態] - 値が 1,376 で、許可数の上限を知らせた受信者を 6 台登録する。
    }
    const size_t count_default = count_monitored();

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=receiverReportPayloadLimitTest.accept 回数=2]
    accept(1U, 64U, POTR_FLAG_NACK); // [手順] - 監視対象の受信者 1 から、値 64 の NACK を受ける。
    const size_t count_plain = count_monitored();
    ctx.service.encrypt_enabled = 1;
    accept(1U, 65U, POTR_FLAG_NACK); // [手順] - 暗号化ありにして、値 65 の NACK を受ける。
    const size_t count_encrypted = count_monitored();

    // Assert
    EXPECT_EQ(6U, count_default);   // [確認_正常系] - 1,376 では、6 台すべてを監視すること。
    EXPECT_EQ(3U, count_plain);     // [確認_正常系] - 64 では、(64 - 2) ÷ 20 の 3 台に選び直すこと。
    EXPECT_EQ(2U, count_encrypted); // [確認_正常系] - 暗号化ありの 65 では、(65 - 16 - 2) ÷ 20 の 2 台に選び直すこと。
}
// [サブ手順参照 名前=receiverReportPayloadLimitTest.TearDown]
