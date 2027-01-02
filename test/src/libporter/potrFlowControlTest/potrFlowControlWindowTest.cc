/**
 *******************************************************************************
 *  @file           potrFlowControlWindowTest.cc
 *  @brief          両端の window_size による許可数、範囲の通知に載せる受け取った番号、問い合わせの送出を検証します。
 *
 *  範囲の通知と問い合わせの組み立ては Mock_porter で置き換え、渡された値を記録します。
 *  封緘は実物 (packet_seal.c) を使います。
 *******************************************************************************
 */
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
#include <porter/potr_delivery.h>
#include <porter/potr_flow_control.h>
#include <porter/protocol/packet.h>
#include <cplat/base/macro.h>
#include <cplat/net/byteorder.h>
#include <cstring>
#include <vector>
using namespace testing;

namespace
{
const uint32_t kPeerSessionId = 1U; // 採用している相手のセッション識別子

// 組み立てた範囲の通知の内容
struct NoticeRecord
{
    uint32_t send_limit;
    uint32_t received_next;
    uint32_t received_first;
    uint8_t state;
    uint8_t reasons;
    uint8_t padding[2]; // 構造体の末尾を 4 バイト境界にそろえるためのパディング
};

// 組み立てた問い合わせの内容
struct QueryRecord
{
    size_t count;
    uint32_t next_seq;
    uint32_t window_size;
    uint32_t session_id;
    uint32_t first_receiver; // 先頭に載せた受信者のセッション識別子。載せていない場合は 0
};

// 両端の window_size と、期待する許可数の組
struct WindowCase
{
    uint32_t expected_allowance;
    uint16_t own_window_size;
    uint16_t peer_window_size;
};
} // namespace

class potrFlowControlWindowTest : public Test
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx;
    std::vector<NoticeRecord> notices;
    std::vector<QueryRecord> queries;
    cplat_utc_time peer_ts = {100, 5};
    cplat_monotonic_time now_at = {1, 0};

    // [サブ手順 名前=potrFlowControlWindowTest.SetUp]
    void SetUp() override
    {
        memset(&ctx, 0, sizeof(ctx));
        cplat_local_lock_create(&ctx.send_window_mutex);
        cplat_local_lock_create(&ctx.callback_mutex); // [状態] - 送信ウィンドウと、届いたことの記録を守る排他を作る。
        ctx.service.type = POTR_TYPE_UNICAST;
        ctx.service.service_id = 1;
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.n_path = 1;
        ctx.sock[0] = 5;
        ctx.dest_addr[0].address = 0x0200007FU;
        ctx.dest_addr[0].port = cplat_hton16(6000);
        ctx.peer_address[0] = ctx.dest_addr[0].address;
        ctx.peer_port[0] = ctx.dest_addr[0].port; // [状態] - 相手の送信元から、返送先が分かっている状態にする。

        // [状態] - unicast の受信者で、容量 0、受信バッファーの幅を使わず、自局の window_size を 256 とする。
        ctx.session_id = 0x77U;
        ctx.session_ts.tv_sec = 200;
        ctx.session_ts.tv_nsec = 7;
        ctx.peer_session_known = 1;
        ctx.peer_session_id = kPeerSessionId;
        ctx.peer_session_ts = peer_ts;
        ctx.flow_control_config.suppress_percent = 80U;
        ctx.flow_control_config.resume_percent = 60U;
        ctx.flow_control_config.request_interval = cplat_timespan{0, 200000000};
        ctx.flow_control_config.request_lifetime = cplat_timespan{1, 0};
        ctx.flow_control_config.window_limited = 1U;
        ctx.global.max_payload = 100U;
        ctx.global.window_size = 256U;

        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = now_at;
                    return CPLAT_OK;
                }); // [状態] - 現在時刻を now_at で制御する。

        // [状態] - 送出は成功する。
        ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _)).WillByDefault(Return(POTR_OK));
        ON_CALL(mock_porter, potr_internal_packet_build_flow_control(_, _, _, _, _, _, _, _))
            .WillByDefault(
                [this](potr_packet *packet, const potr_internal_packet_session_hdr *, uint8_t *payload, uint8_t state,
                       uint32_t send_limit, uint8_t reasons, uint32_t received_next, uint32_t received_first)
                {
                    notices.push_back(NoticeRecord{send_limit, received_next, received_first, state, reasons, {}});
                    fill_packet(packet, payload, state, POTR_FLOW_CONTROL_PAYLOAD_SIZE);
                    return POTR_OK;
                }); // [状態] - 範囲の通知の値を記録し、封緘できる最小のパケットを組み立てる。
        ON_CALL(mock_porter, potr_internal_packet_build_flow_control_query(_, _, _, _, _, _, _))
            .WillByDefault(
                [this](potr_packet *packet, const potr_internal_packet_session_hdr *shdr, uint8_t *payload,
                       uint32_t next_seq, uint32_t window_size, const potr_internal_packet_session_hdr *receivers,
                       size_t count)
                {
                    queries.push_back(QueryRecord{count, next_seq, window_size, shdr->session_id,
                                                  (count != 0U) ? receivers[0].session_id : 0U});
                    fill_packet(packet, payload, (uint8_t)POTR_FLOW_CONTROL_STATE_QUERY,
                                POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE);
                    return POTR_OK;
                }); // [状態] - 問い合わせの値を記録し、封緘できる最小のパケットを組み立てる。
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrFlowControlWindowTest.TearDown]
    void TearDown() override
    {
        potr_internal_flow_control_stop(&ctx);
        cplat_local_lock_dispose(ctx.send_window_mutex);
        cplat_local_lock_dispose(ctx.callback_mutex);
        ctx.send_window_mutex = nullptr;
        ctx.callback_mutex = nullptr;
    }
    // [サブ手順終了]

    static void fill_packet(potr_packet *packet, uint8_t *payload, uint8_t state, size_t payload_size)
    {
        memset(payload, 0, payload_size);
        payload[0] = state;
        memset(packet, 0, POTR_PACKET_HEADER_SIZE);
        packet->payload = payload;
        packet->payload_size = cplat_hton16((uint16_t)payload_size);
    }

    void tell_window_size(uint32_t window_size)
    {
        potr_internal_flow_control_on_window_size(&ctx, POTR_PEER_NA, kPeerSessionId, &peer_ts, window_size);
    }

    void received(uint32_t next_seq, int data_packet = 1)
    {
        potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, kPeerSessionId, &peer_ts, next_seq, data_packet, 0U);
    }

    void receive_start(uint32_t first, uint32_t next, int is_skipped)
    {
        potr_internal_receive_start start = {};
        start.session_ts = peer_ts;
        start.session_id = kPeerSessionId;
        start.received_first = first;
        start.received_next = next;
        start.is_known = 1;
        start.is_skipped = is_skipped;
        potr_internal_flow_control_on_receive_start(&ctx, POTR_PEER_NA, &start, next);
    }

    int admit(size_t size)
    {
        return potr_internal_flow_control_admit(&ctx, POTR_PEER_NA, kPeerSessionId, &peer_ts, size);
    }

    // 知らせた送出上限だけを返す。
    std::vector<uint32_t> limits() const
    {
        std::vector<uint32_t> result;

        for (const NoticeRecord &notice : notices)
        {
            result.push_back(notice.send_limit);
        }

        return result;
    }
};

// 許可する数が、両端の window_size の小さいほうから 1 を引いた数になることの確認
// potr-req: id=POTR-DELIVERY-FUNC-018; uuid=7ec73e14-fe88-4e9c-994a-6d8990caa4ba
// [サブ手順参照 名前=potrFlowControlWindowTest.SetUp]
TEST_F(potrFlowControlWindowTest, allowance_is_smaller_window_size_minus_one)
{
    // Arrange
    // [状態] - 両端の window_size が 2、64、256 の 9 通りの組み合わせを用意する。
    const WindowCase cases[] = {{1U, 2U, 2U},     {1U, 2U, 64U},  {1U, 2U, 256U},   {1U, 64U, 2U},     {63U, 64U, 64U},
                                {63U, 64U, 256U}, {1U, 256U, 2U}, {63U, 256U, 64U}, {255U, 256U, 256U}};
    const size_t case_count = CPLAT_COUNTOF(cases);
    std::vector<uint32_t> actual[CPLAT_COUNTOF(cases)];
    std::vector<uint32_t> before_half[CPLAT_COUNTOF(cases)];
    std::vector<uint32_t> at_half[CPLAT_COUNTOF(cases)];

    // Pre-Assert
    // Act
    // [手順] - 組み合わせごとに、相手の window_size を反映し、次に受信する通番 1000 を渡す。
    for (size_t i = 0U; i < case_count; i++)
    {
        notices.clear();
        ctx.global.window_size = cases[i].own_window_size;

        // [状態確認] - 受信側の資源を生成できること。
        ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
        tell_window_size(cases[i].peer_window_size);
        received(1000U, 0);
        actual[i] = limits();

        if (cases[i].expected_allowance == 63U)
        {
            for (uint32_t next = 1001U; next < 1032U; next++)
            {
                received(next);
            }

            before_half[i] = limits();
            received(1032U);
            at_half[i] = limits();
        }

        // [手順] - 許可数が 63 の組では、問い合わせなしで 32 個まで受信する。
        potr_internal_flow_control_stop(&ctx);
    }

    // Assert
    for (size_t i = 0U; i < case_count; i++)
    {
        SCOPED_TRACE(i);

        // [確認_正常系 回数=9] - 知らせた送出上限が、1000 + (両端の window_size の小さいほう − 1) の 1 回だけであること。
        EXPECT_EQ(std::vector<uint32_t>{1000U + cases[i].expected_allowance}, actual[i]);

        if (cases[i].expected_allowance == 63U)
        {
            // [確認_正常系 回数=3] - 31 個目までは初回の上限 1063 だけを知らせること。
            EXPECT_EQ(std::vector<uint32_t>{1063U}, before_half[i]);

            // [確認_正常系 回数=3] - 32 個目で上限 1095 を追加で知らせること。
            EXPECT_EQ((std::vector<uint32_t>{1063U, 1095U}), at_half[i]);
        }
    }
}
// [サブ手順参照 名前=potrFlowControlWindowTest.TearDown]

// 相手の window_size が分からない間は 1 個だけを許可し、分かった後の最初の契機で広げることの確認
// potr-req: id=POTR-DELIVERY-FUNC-018; uuid=7ec73e14-fe88-4e9c-994a-6d8990caa4ba
// [サブ手順参照 名前=potrFlowControlWindowTest.SetUp]
TEST_F(potrFlowControlWindowTest, unknown_peer_window_size_allows_one_packet)
{
    // Arrange
    // [状態確認] - 受信側の資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));

    // Pre-Assert
    // Act
    received(10U);
    received(11U);
    received(12U); // [手順] - 相手の window_size を反映せずに、DATA を 3 個受信する。
    std::vector<uint32_t> unknown = limits();
    notices.clear();
    tell_window_size(64U);
    std::vector<uint32_t> on_told = limits(); // [手順] - 相手の window_size の 64 を反映する。
    received(12U, 0);                         // [手順] - 番号の進まないパケットを受信する。
    std::vector<uint32_t> known = limits();
    tell_window_size(64U);
    received(12U, 0); // [手順] - 同じ window_size をもう一度反映し、番号の進まないパケットを受信する。

    // Assert
    // [確認_正常系] - 分かるまでは、受信のたびに 1 個先までだけを知らせること。
    EXPECT_EQ((std::vector<uint32_t>{11U, 12U, 13U}), unknown);
    EXPECT_TRUE(on_told.empty()); // [確認_正常系] - 反映した時点では送出しないこと。

    // [確認_正常系] - 番号が進まなくても、次の契機で 12 + 63 = 75 を知らせること。
    EXPECT_EQ(std::vector<uint32_t>{75U}, known);
    EXPECT_EQ(std::vector<uint32_t>{75U}, limits()); // [確認_正常系] - 2 回目の反映では、知らせ直さないこと。
}
// [サブ手順参照 名前=potrFlowControlWindowTest.TearDown]

// 通番が一巡しても、許可する数と、範囲の半分を受信した時点の更新が変わらないことの確認
// [サブ手順参照 名前=potrFlowControlWindowTest.SetUp]
TEST_F(potrFlowControlWindowTest, allowance_and_update_survive_sequence_wraparound)
{
    // Arrange
    const uint32_t base = UINT32_MAX - 9U; // 10 個先で 0 に戻る通番
    ctx.global.window_size = 65U;

    // [状態確認] - 受信側の資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    tell_window_size(256U); // [状態] - 許可する数を 64 にする。

    // Pre-Assert
    // Act
    received(base, 0);

    for (uint32_t i = 1U; i <= 31U; i++)
    {
        received(base + i);
    }

    size_t count_before_half = notices.size();
    received(base + 32U); // [手順] - 0 をまたいで、範囲の半分の 32 個まで受信する。

    // Assert
    EXPECT_EQ(1U, count_before_half); // [確認_正常系] - 範囲の半分より前には、最初の通知だけを送出すること。

    // [確認_正常系] - 送出上限が 54 と 86 (どちらも 64 個先) であること。
    EXPECT_EQ((std::vector<uint32_t>{54U, 86U}), limits());
}
// [サブ手順参照 名前=potrFlowControlWindowTest.TearDown]

// 許可する数が、占有量による数、受信バッファーの幅、window_size による数の、最も小さいものになることの確認
// potr-req: id=POTR-DELIVERY-FUNC-018; uuid=7ec73e14-fe88-4e9c-994a-6d8990caa4ba
// [サブ手順参照 名前=potrFlowControlWindowTest.SetUp]
TEST_F(potrFlowControlWindowTest, allowance_is_minimum_of_three_limits)
{
    // Arrange
    std::vector<uint32_t> by_occupancy;
    std::vector<uint32_t> by_buffer;
    std::vector<uint32_t> by_window;
    ctx.flow_control_config.capacity = 10000U; // 要求のしきい値 8000
    ctx.flow_control_config.receive_buffer_percent = 100U;
    ON_CALL(mock_cplat, cplat_socket_get_receive_buffer_size(_, _, _))
        .WillByDefault(
            [](cplat_socket, size_t *size_out, cplat_error *)
            {
                *size_out = 20U * (2U * ((size_t)POTR_PACKET_HEADER_WIRE_SIZE + 100U + (size_t)POTR_CRYPTO_TAG_SIZE) +
                                   (size_t)POTR_FLOW_RECEIVE_BUFFER_OVERHEAD);
                return CPLAT_OK;
            }); // [状態] - 容量 10000、max_payload 100、受信バッファーの幅 20 とする。

    // Pre-Assert
    // Act
    // [状態確認] - 受信側の資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    tell_window_size(256U);
    received(10U, 0);
    by_buffer = limits(); // [手順] - 占有量 0、window_size 256 で送出上限を知らせる。
    potr_internal_flow_control_stop(&ctx);
    notices.clear();

    // [状態確認] - 受信側の資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    tell_window_size(8U);
    received(10U, 0);
    by_window = limits(); // [手順] - 相手の window_size 8 で送出上限を知らせる。
    potr_internal_flow_control_stop(&ctx);
    notices.clear();

    // [状態確認] - 受信側の資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    tell_window_size(256U);

    // [状態確認] - 占有量 7650 が容量に収まること。
    ASSERT_EQ(POTR_OK, admit(7650U));
    received(10U, 0);
    by_occupancy = limits(); // [手順] - 占有量 7650 で送出上限を知らせる。

    // Assert
    EXPECT_EQ(std::vector<uint32_t>{30U}, by_buffer); // [確認_正常系] - 受信バッファーの幅の 20 になること。
    EXPECT_EQ(std::vector<uint32_t>{17U}, by_window); // [確認_正常系] - window_size による 7 になること。

    // [確認_正常系] - 占有量による (8000 − 7650) ÷ 100 + 1 = 4 になること。
    EXPECT_EQ(std::vector<uint32_t>{14U}, by_occupancy);
}
// [サブ手順参照 名前=potrFlowControlWindowTest.TearDown]

// 範囲の通知に、次に受け取る番号、受け取り始めの番号、途中を飛ばした印が載り、変わったら次の契機で知らせ直すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
// [サブ手順参照 名前=potrFlowControlWindowTest.SetUp]
TEST_F(potrFlowControlWindowTest, notice_carries_received_numbers_and_skipped_mark)
{
    // Arrange
    // [状態確認] - 受信側の資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    tell_window_size(256U);

    // Pre-Assert
    // Act
    receive_start(10U, 10U, 0);
    received(10U, 0); // [手順] - 番号 10 から受け取り始める。
    received(11U);    // [手順] - 続きの DATA を 1 個受信する。
    size_t count_unchanged = notices.size();
    receive_start(50U, 50U, 1);
    received(50U, 0); // [手順] - 途中を飛ばして、番号 50 から受け取り直す。

    // Assert
    // [確認_正常系] - 受け取り始めの番号が変わらない間は、更新の時機まで送出しないこと。
    EXPECT_EQ(1U, count_unchanged);
    ASSERT_EQ(2U, notices.size());             // [確認_正常系] - 受け取り直した後の最初の契機で知らせ直すこと。
    EXPECT_EQ(10U, notices[0].received_next);  // [確認_正常系] - 最初の通知に、次に受け取る番号 10 が載ること。
    EXPECT_EQ(10U, notices[0].received_first); // [確認_正常系] - 最初の通知に、受け取り始めの番号 10 が載ること。
    EXPECT_EQ(0U, notices[0].reasons);         // [確認_正常系] - 最初の通知に、途中を飛ばした印がないこと。
    EXPECT_EQ(50U, notices[1].received_next);  // [確認_正常系] - 2 回目の通知に、次に受け取る番号 50 が載ること。
    EXPECT_EQ(50U, notices[1].received_first); // [確認_正常系] - 2 回目の通知に、受け取り始めの番号 50 が載ること。

    // [確認_正常系] - 2 回目の通知に、途中を飛ばした印が載ること。
    EXPECT_EQ((uint8_t)POTR_FLOW_CONTROL_REASON_SKIPPED, notices[1].reasons);

    // [確認_正常系] - 途中を飛ばした通知の状態が「解除」のままであること。
    EXPECT_EQ((uint8_t)POTR_FLOW_CONTROL_STATE_RESUME, notices[1].state);
}
// [サブ手順参照 名前=potrFlowControlWindowTest.TearDown]

// 容量を設定した受信側が、コールバックから復帰していないデータがある間だけ、処理待ちの印を付けることの確認
// potr-req: id=POTR-DELIVERY-FUNC-022; uuid=2afb0842-3057-414d-a6a8-91085ef935e3
// [サブ手順参照 名前=potrFlowControlWindowTest.SetUp]
TEST_F(potrFlowControlWindowTest, notice_marks_pending_data_until_callback_returns)
{
    // Arrange
    ctx.flow_control_config.capacity = 10000U; // [状態] - 容量を 10000 とする。

    // [状態確認] - 受信側の資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    tell_window_size(256U);
    received(10U, 0);

    // [状態確認] - 100 バイトのデータが容量に収まること。
    ASSERT_EQ(POTR_OK, admit(100U));
    received(11U);
    uint8_t payload[POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE] = {(uint8_t)POTR_FLOW_CONTROL_STATE_QUERY};
    potr_packet query = {};
    query.flags = POTR_FLAG_FLOW_CONTROL;
    query.session_id = kPeerSessionId;
    query.session_tv_sec = peer_ts.tv_sec;
    query.session_tv_nsec = peer_ts.tv_nsec;
    query.seq_num = 11U;
    query.ack_num = 256U;
    query.payload = payload;
    query.payload_size = sizeof(payload); // [状態] - 相手からの問い合わせを用意する。
    notices.clear(); // [状態] - 100 バイトのデータが 1 個、コールバックから復帰していない状態にする。

    // Pre-Assert

    // Act
    potr_internal_flow_control_on_packet(&ctx, NULL, &query); // [手順] - データがある間に、問い合わせを受ける。
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 100U);

    // [手順] - コールバックから復帰した後に、問い合わせを受ける。
    potr_internal_flow_control_on_packet(&ctx, NULL, &query);

    // Assert
    ASSERT_EQ(2U, notices.size()); // [確認_正常系] - 応答を 2 回送出すること。

    // [確認_正常系] - データがある間の応答に、処理待ちの印だけが載ること。
    EXPECT_EQ((uint8_t)POTR_FLOW_CONTROL_REASON_PENDING, notices[0].reasons);
    EXPECT_EQ(0U, notices[1].reasons); // [確認_正常系] - 復帰した後の応答に、印がないこと。
}
// [サブ手順参照 名前=potrFlowControlWindowTest.TearDown]

// 番号を変えずに途中を飛ばした印だけが付いた場合も、次の契機で知らせ直すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
// [サブ手順参照 名前=potrFlowControlWindowTest.SetUp]
TEST_F(potrFlowControlWindowTest, skipped_mark_alone_is_notified_and_kept)
{
    // Arrange
    // [状態確認] - 受信側の資源を生成できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    tell_window_size(256U);
    receive_start(10U, 10U, 0);
    received(10U, 0);
    notices.clear(); // [状態] - 番号 10 から受け取り始め、最初の通知を終えた状態にする。

    // Pre-Assert
    // Act
    receive_start(10U, 11U, 1);
    received(11U); // [手順] - 番号 10 のメッセージを渡せず、印だけが付いた状態で、番号を進める。

    // [手順] - 範囲の半分の 128 個を続けて受信する。
    for (uint32_t next = 12U; next <= 11U + 128U; next++)
    {
        receive_start(10U, next, 1);
        received(next);
    }

    // Assert
    ASSERT_EQ(2U, notices.size()); // [確認_正常系] - 印が付いた時点と、範囲の半分を受信した時点の 2 回送出すること。
    EXPECT_EQ(11U, notices[0].received_next);  // [確認_正常系] - 印が付いた通知の、次に受け取る番号が 11 であること。
    EXPECT_EQ(10U, notices[0].received_first); // [確認_正常系] - 受け取り始めの番号が変わらないこと。

    // [確認_正常系] - 印が付いた通知に、途中を飛ばした印が載ること。
    EXPECT_EQ((uint8_t)POTR_FLOW_CONTROL_REASON_SKIPPED, notices[0].reasons);

    // [確認_正常系] - 続く通知にも、途中を飛ばした印が載ること。
    EXPECT_EQ((uint8_t)POTR_FLOW_CONTROL_REASON_SKIPPED, notices[1].reasons);
}
// [サブ手順参照 名前=potrFlowControlWindowTest.TearDown]

// 問い合わせに載せる受信者の数の上限が、1 パケットに収まる数と 64 の小さいほうになることの確認
// [サブ手順参照 名前=potrFlowControlWindowTest.SetUp]
TEST_F(potrFlowControlWindowTest, query_capacity_fits_payload_limit)
{
    // Arrange
    // [状態] - multicast の送信者とし、max_payload を 64、1281、1282、9000 の順に変える。
    const uint16_t payload_sizes[4] = {64U, 1281U, 1282U, 9000U};
    size_t plain[4] = {};
    size_t encrypted[4] = {};
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.role = POTR_ROLE_SENDER;

    // Pre-Assert
    // Act
    for (size_t i = 0U; i < 4U; i++)
    {
        ctx.global.max_payload = payload_sizes[i];
        ctx.service.encrypt_enabled = 0;
        plain[i] = potr_internal_flow_control_query_capacity(&ctx);
        ctx.service.encrypt_enabled = 1;
        encrypted[i] = potr_internal_flow_control_query_capacity(&ctx);
    }

    // [手順] - 暗号化しない場合とする場合の上限を求める。
    ctx.service.encrypt_enabled = 0;

    // Assert
    EXPECT_EQ(3U, plain[0]);      // [確認_正常系] - max_payload 64 では (64 − 2) ÷ 20 = 3 であること。
    EXPECT_EQ(2U, encrypted[0]);  // [確認_正常系] - 暗号化する場合は (64 − 16 − 2) ÷ 20 = 2 であること。
    EXPECT_EQ(63U, plain[1]);     // [確認_正常系] - max_payload 1281 では 63 であること。
    EXPECT_EQ(64U, plain[2]);     // [確認_正常系] - max_payload 1282 では (1282 − 2) ÷ 20 = 64 であること。
    EXPECT_EQ(63U, encrypted[2]); // [確認_正常系] - max_payload 1282 で暗号化する場合は 63 であること。
    EXPECT_EQ(64U, plain[3]);     // [確認_正常系] - max_payload が大きくても 64 を超えないこと。
    EXPECT_EQ(64U, encrypted[3]); // [確認_正常系] - 暗号化する場合も 64 を超えないこと。
}
// [サブ手順参照 名前=potrFlowControlWindowTest.TearDown]

// 受信者への問い合わせを、1 パケットに収まる数ずつに分けて、次に送る番号と window_size を載せて送出することの確認
// potr-req: id=POTR-DELIVERY-FUNC-026; uuid=55deaea0-e802-48d3-803e-e25927ee47bb
// [サブ手順参照 名前=potrFlowControlWindowTest.SetUp]
TEST_F(potrFlowControlWindowTest, receiver_query_is_split_by_capacity)
{
    // Arrange
    // [状態] - multicast の送信者で、次に送る番号を 77、window_size を 256、問い合わせる受信者を 65 個とする。
    std::vector<potr_internal_packet_session_hdr> receivers(65U);
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.role = POTR_ROLE_SENDER;
    ctx.global.max_payload = 1400U;
    ctx.send_window.next_seq = 77U;

    for (size_t i = 0U; i < receivers.size(); i++)
    {
        receivers[i].session_id = 100U + (uint32_t)i;
    }

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 問い合わせを 2 パケットで送出すること。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _)).Times(2);

    // Act
    potr_internal_flow_control_send_receiver_query(&ctx, receivers.data(), receivers.size()); // [手順] - 問い合わせる。

    // Assert
    ASSERT_EQ(2U, queries.size());              // [確認_正常系] - 問い合わせを 2 回組み立てること。
    EXPECT_EQ(64U, queries[0].count);           // [確認_正常系] - 1 個目に 64 個を載せること。
    EXPECT_EQ(100U, queries[0].first_receiver); // [確認_正常系] - 1 個目が先頭の受信者から始まること。
    EXPECT_EQ(1U, queries[1].count);            // [確認_正常系] - 2 個目に残りの 1 個を載せること。
    EXPECT_EQ(164U, queries[1].first_receiver); // [確認_正常系] - 2 個目が 65 個目の受信者であること。
    EXPECT_EQ(77U, queries[0].next_seq);        // [確認_正常系] - 次に送る番号の 77 を載せること。
    EXPECT_EQ(256U, queries[0].window_size);    // [確認_正常系] - window_size の 256 を載せること。
}
// [サブ手順参照 名前=potrFlowControlWindowTest.TearDown]

// 1 対 1 の種別の問い合わせに、次に送る番号と window_size が載り、対象外の種別と役割では送出しないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-026; uuid=55deaea0-e802-48d3-803e-e25927ee47bb
// [サブ手順参照 名前=potrFlowControlWindowTest.SetUp]
TEST_F(potrFlowControlWindowTest, one_to_one_query_carries_next_seq_and_window_size)
{
    // Arrange
    // [状態] - 次に送る番号を 500、自局の window_size を 64 とする。
    std::vector<QueryRecord> actual_unicast;
    std::vector<QueryRecord> actual_bidir;
    ctx.send_window.next_seq = 500U;
    ctx.global.window_size = 64U;

    // Pre-Assert
    // Act
    ctx.role = POTR_ROLE_SENDER;
    potr_internal_flow_control_send_query(&ctx, nullptr); // [手順] - unicast の送信者で問い合わせる。
    actual_unicast.swap(queries);
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    potr_internal_flow_control_send_query(&ctx, nullptr); // [手順] - unicast_bidir で問い合わせる。
    actual_bidir.swap(queries);
    ctx.service.type = POTR_TYPE_TCP;
    potr_internal_flow_control_send_query(&ctx, nullptr);
    ctx.service.type = POTR_TYPE_MULTICAST;
    potr_internal_flow_control_send_query(&ctx, nullptr); // [手順] - tcp と multicast の送信者で呼び出す。

    // Assert
    ASSERT_EQ(1U, actual_unicast.size());          // [確認_正常系] - unicast で 1 回送出すること。
    EXPECT_EQ(500U, actual_unicast[0].next_seq);   // [確認_正常系] - 次に送る番号の 500 が載ること。
    EXPECT_EQ(64U, actual_unicast[0].window_size); // [確認_正常系] - window_size の 64 が載ること。
    EXPECT_EQ(0U, actual_unicast[0].count);        // [確認_正常系] - 受信者を載せないこと。
    ASSERT_EQ(1U, actual_bidir.size());            // [確認_正常系] - unicast_bidir で 1 回送出すること。
    EXPECT_EQ(500U, actual_bidir[0].next_seq);     // [確認_正常系] - 次に送る番号の 500 が載ること。
    EXPECT_TRUE(queries.empty());                  // [確認_正常系] - tcp と multicast では送出しないこと。
}
// [サブ手順参照 名前=potrFlowControlWindowTest.TearDown]
