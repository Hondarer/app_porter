/**
 *******************************************************************************
 *  @file           threadRecvWindowRejectTest.cc
 *  @brief          REJECT 受信時の切断・復旧および受信ウィンドウ範囲外 DATA の処理を検証します。
 *
 *******************************************************************************
 */
#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
extern "C"
{
#include <porter/potr_delivery.h>
#include <porter/potr_notify.h>
#include <porter/potr_path_event.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/window.h>
#include "thread_recv_session.h"
#include "thread_recv_window.h"
}
#include <algorithm>
#include <cstring>
#include <ostream>
#include <string>
#include <tuple>
#include <vector>

using namespace testing;

namespace
{

// 受信ウィンドウ投入および accept_outer 用のパック済み DATA ペイロードとパケットを構築する。
struct PackedDataFixture
{
    std::vector<uint8_t> packed_payload;
    potr_packet packet = {};
};

PackedDataFixture makePackedDataPacket(uint32_t seq_num, uint32_t session_id, int64_t tv_sec, int32_t tv_nsec,
                                       const char *text)
{
    PackedDataFixture out;
    const size_t text_len = std::strlen(text);
    const uint16_t elem_flags = cplat_hton16(0U);
    const uint32_t elem_len = cplat_hton32(static_cast<uint32_t>(text_len));

    out.packed_payload.resize(6U + text_len);
    std::memcpy(out.packed_payload.data(), &elem_flags, sizeof(elem_flags));
    std::memcpy(out.packed_payload.data() + 2U, &elem_len, sizeof(elem_len));

    if (text_len > 0U)
    {
        std::memcpy(out.packed_payload.data() + 6U, text, text_len);
    }

    out.packet.service_id = 101;
    out.packet.session_tv_sec = tv_sec;
    out.packet.session_id = session_id;
    out.packet.session_tv_nsec = tv_nsec;
    out.packet.seq_num = seq_num;
    out.packet.ack_num = 0U;
    out.packet.flags = POTR_FLAG_DATA;
    out.packet.payload_size = static_cast<uint16_t>(out.packed_payload.size());
    out.packet.protocol_version = POTR_PROTOCOL_VERSION;
    out.packet.payload = out.packed_payload.data();

    return out;
}

/* 再送を求めた相手 (REJECT の宛先) のセッション識別子。既定は、試験の局のセッション (識別子 1、10 秒 20 ナノ秒) とする。 */
struct RejectTarget
{
    uint8_t identity[POTR_REJECT_PAYLOAD_SIZE] = {};

    explicit RejectTarget(uint32_t session_id = 1U)
    {
        potr_packet encoded = {};
        const potr_internal_packet_session_hdr sender = {};
        potr_internal_packet_session_hdr requester = {};
        requester.session_id = session_id;
        requester.session_tv_sec = 10;
        requester.session_tv_nsec = 20;
        EXPECT_EQ(POTR_OK, potr_internal_packet_build_reject(&encoded, &sender, 0U, identity, &requester));
    }
};

/* 試験の局に宛てた REJECT を作る。 */
potr_packet makeRejectPacket(uint32_t ack_num, uint32_t session_id, int64_t tv_sec, int32_t tv_nsec)
{
    static const RejectTarget own;
    potr_packet pkt = {};
    pkt.service_id = 101;
    pkt.session_tv_sec = tv_sec;
    pkt.session_id = session_id;
    pkt.session_tv_nsec = tv_nsec;
    pkt.seq_num = 0U;
    pkt.ack_num = ack_num;
    pkt.flags = POTR_FLAG_REJECT;
    pkt.payload = own.identity;
    pkt.payload_size = sizeof(own.identity);
    pkt.protocol_version = POTR_PROTOCOL_VERSION;

    return pkt;
}

} // namespace

class threadRecvWindowRejectTest : public Test
{
  protected:
    // [サブ手順 名前=threadRecvWindowRejectTest.SetUp]
    void SetUp() override
    {
        current_instance = this;
        ctx = {};
        slot = {};
        sender = {};
        events.clear();
        frag_storage.assign(64U, 0x5AU);

        ctx.role = POTR_ROLE_RECEIVER;
        ctx.service.service_id = 101;
        ctx.service.type = POTR_TYPE_UNICAST;
        ctx.service.src_port = 5000U;
        ctx.service.encrypt_enabled = 0;
        ctx.global.window_size = 8U;
        ctx.global.max_payload = 64U;
        ctx.recv_payload_capacity = 64U;
        ctx.reorder_wait = cplat_timespan_zero();
        ctx.n_path = 1;

        for (size_t i = 0; i < POTR_MAX_PATH; ++i)
        {
            ctx.sock[i] = CPLAT_INVALID_SOCKET;
            ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
            ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
        }

        ctx.sock[0] = static_cast<cplat_socket>(7);
        ctx.dest_addr[0].address = cplat_hton32(0x7F000001U);
        ctx.dest_addr[0].port = cplat_hton16(5000U);
        sender = ctx.dest_addr[0];
        ctx.session_id = 1U;
        ctx.session_ts.tv_sec = 10;
        ctx.session_ts.tv_nsec = 20;
        potr_internal_tx_session_init(&ctx.tx_session);
        ctx.callback = &threadRecvWindowRejectTest::onRecvEvent;

        // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));

        // [状態確認] - cplat_local_lock_create() の戻り値が CPLAT_OK であること。
        ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx.send_window_mutex));

        // [状態確認] - potr_internal_notify_start() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_notify_start(&ctx));

        // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, 100U, 8U, 64U));

        ctx.peer_session_id = 42U;
        ctx.peer_session_ts.tv_sec = 1000;
        ctx.peer_session_ts.tv_nsec = 500;
        ctx.peer_session_known = 1;
        cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
        ctx.path_logical_alive[0] = 1;
        cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_NORMAL, CPLAT_MEMORY_ORDER_RELAXED);
        potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, cplat_monotonic_time{12345, 67890});
        ctx.frag_buf = frag_storage.data();
        ctx.frag_buf_size = 16U;
        ctx.frag_compressed = 1;
        ctx.frag_first_seq = 98U;
        potr_internal_receive_start_adopt(&ctx.receive_start, 42U, &ctx.peer_session_ts, 90U);
        potr_internal_receive_start_advance(&ctx.receive_start, 100U);

        // [状態] - 通番 90 から受け取り始め、通番 98 から始まるメッセージの断片を結合している状態にする。
        ctx.recv_gap.pending = 1;
        ctx.recv_gap.nack_num = 100U;

        slot.ctx = &ctx;
        slot.peer = nullptr;
        slot.peer_id = POTR_PEER_NA;
        slot.recv_window = &ctx.recv_window;
        slot.send_window = &ctx.send_window;
        slot.send_window_mutex = ctx.send_window_mutex;
        slot.session_id = &ctx.session_id;
        slot.session_ts = &ctx.session_ts;
        slot.dest_addr = ctx.dest_addr;
        slot.reject_record = &ctx.reject_record;
        slot.receive_start = &ctx.receive_start;
        slot.peer_window_size = &ctx.peer_window_size;
        slot.peer_session_id = &ctx.peer_session_id;
        slot.peer_session_ts = &ctx.peer_session_ts;
        slot.peer_session_known = &ctx.peer_session_known;
        slot.recv_gap = &ctx.recv_gap;
        slot.pending_fin = &ctx.pending_fin;
        slot.fin_target_seq = &ctx.fin_target_seq;
        slot.frag_buf = ctx.frag_buf;
        slot.frag_buf_size = &ctx.frag_buf_size;
        slot.frag_packet_count = &ctx.frag_packet_count;
        slot.frag_compressed = &ctx.frag_compressed;
        slot.frag_first_seq = &ctx.frag_first_seq;
        slot.health_alive = &ctx.health_alive;
        slot.last_recv_at = &ctx.last_recv_at;
        slot.path_last_recv_at = ctx.path_last_recv_at;
        slot.path_ping_state = ctx.path_ping_state;
        slot.remote_path_ping_state = ctx.remote_path_ping_state;

        // [状態] - thread_recv_fin_pending_reached() から 0 を返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_fin_pending_reached(_, _)).WillByDefault(Return(0));
    }
    // [サブ手順終了]

    // [サブ手順 名前=threadRecvWindowRejectTest.TearDown]
    void TearDown() override
    {
        potr_internal_notify_stop(&ctx);
        potr_internal_window_dispose(&ctx.recv_window);

        if (ctx.send_window_mutex != nullptr)
        {
            cplat_local_lock_dispose(ctx.send_window_mutex);
            ctx.send_window_mutex = nullptr;
        }

        potr_internal_callback_mutex_dispose(&ctx);
        current_instance = nullptr;
    }
    // [サブ手順終了]

    static void onRecvEvent(int64_t, potr_peer_id, potr_event event, const void *, size_t)
    {
        if (current_instance != nullptr)
        {
            current_instance->events.push_back(event);
        }
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    cplat_ipv4_endpoint sender = {};
    uint8_t reject_wire[POTR_PACKET_HEADER_SIZE] = {};
    std::vector<uint8_t> frag_storage;
    std::vector<potr_event> events;
    static threadRecvWindowRejectTest *current_instance;
};

threadRecvWindowRejectTest *threadRecvWindowRejectTest::current_instance = nullptr;

// next_seq と同じ通番の REJECT を欠番として処理し、切断通知と受信状態の破棄を行うことの確認
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, reject_at_next_seq_disconnects_and_discards_recv_state)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    const PackedDataFixture buffered = makePackedDataPacket(101U, 42U, 1000, 500, "hold");

    // [状態確認] - 欠番 100 より先の通番 101 を受信ウィンドウへ事前保持できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_recv_push(&ctx.recv_window, &buffered.packet));

    // [状態] - next_seq と同じ通番 100 の REJECT パケットを用意する。
    const potr_packet reject_pkt = makeRejectPacket(100U, 42U, 1000, 500);

    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_trace_point_record_recv() が &ctx、0、reject_wire、sizeof(reject_wire)、&reject_pkt、&sender、POTR_TRACE_RESULT_OK を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, reject_wire, sizeof(reject_wire),
                                                                   &reject_pkt, &sender, POTR_TRACE_RESULT_OK))
        .Times(1);

    // Act
    // [手順] - next_seq と一致する REJECT を処理する。
    const int state_changed =
        thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));
    potr_internal_notify_stop(&ctx); // [手順] - 通知スレッドを停止して全イベントを回収する。

    // Assert
    EXPECT_EQ(nullptr, ctx.notifications); // [確認_正常系] - potr_internal_notify_stop() で通知資源を回収すること。
    EXPECT_EQ(1, state_changed);           // [確認_正常系] - 経路状態が変わったことを返す。

    // [確認_正常系] - ctx.health_alive が 0 であること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(0, ctx.path_logical_alive[0]); // [確認_正常系] - ctx.path_logical_alive[0] が 0 であること。
    EXPECT_EQ(0, ctx.peer_session_known);    // [確認_正常系] - ctx.peer_session_known が 0 であること。
    EXPECT_EQ(0U, ctx.recv_window.base_seq); // [確認_正常系] - ctx.recv_window.base_seq が 0U であること。

    // [確認_正常系] - potr_internal_window_recv_has_packet() の戻り値が 0 であること。(保持パケット破棄の確認)
    EXPECT_EQ(0, potr_internal_window_recv_has_packet(&ctx.recv_window, 101U));
    EXPECT_EQ(0U, ctx.frag_buf_size);   // [確認_正常系] - ctx.frag_buf_size が 0U であること。
    EXPECT_EQ(0, ctx.frag_compressed);  // [確認_正常系] - ctx.frag_compressed が 0 であること。
    EXPECT_EQ(0, ctx.recv_gap.pending); // [確認_正常系] - ctx.recv_gap.pending が 0 であること。

    // [確認_正常系] - ctx.last_recv_at.value.tv_sec が 12345 であること。(維持の確認)
    EXPECT_EQ(12345, ctx.last_recv_at.value.tv_sec);

    // [確認_正常系] - ctx.last_recv_at.value.tv_nsec が 67890 であること。(維持の確認)
    EXPECT_EQ(67890, ctx.last_recv_at.value.tv_nsec);

    // [確認_正常系] - std::find() の戻り値が events.end() 以外であること。(POTR_EVENT_DISCONNECTED 発火の確認)
    EXPECT_NE(events.end(), std::find(events.begin(), events.end(), POTR_EVENT_DISCONNECTED));
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// 受信ウィンドウより先の通番の REJECT を欠番として処理し、切断通知と受信状態の破棄を行うことの確認
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, reject_beyond_window_disconnects_and_discards_recv_state)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    const PackedDataFixture buffered = makePackedDataPacket(101U, 42U, 1000, 500, "hold");

    // [状態確認] - 受信ウィンドウ内の通番 101 を事前保持できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_recv_push(&ctx.recv_window, &buffered.packet));

    // [状態] - 受信ウィンドウ上限 107 より先の通番 108 の REJECT パケットを用意する。
    const potr_packet reject_pkt = makeRejectPacket(108U, 42U, 1000, 500);

    // Pre-Assert

    // Act
    // [手順] - 受信ウィンドウより先の REJECT を処理する。
    const int state_changed =
        thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));
    potr_internal_notify_stop(&ctx); // [手順] - 通知スレッドを停止して全イベントを回収する。

    // Assert
    EXPECT_EQ(nullptr, ctx.notifications); // [確認_正常系] - potr_internal_notify_stop() で通知資源を回収すること。
    EXPECT_EQ(1, state_changed);           // [確認_正常系] - 経路状態が変わったことを返す。

    // [確認_正常系] - ctx.health_alive が 0 であること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(0, ctx.path_logical_alive[0]); // [確認_正常系] - ctx.path_logical_alive[0] が 0 であること。
    EXPECT_EQ(0, ctx.peer_session_known);    // [確認_正常系] - ctx.peer_session_known が 0 であること。
    EXPECT_EQ(0U, ctx.recv_window.base_seq); // [確認_正常系] - ctx.recv_window.base_seq が 0U であること。

    // [確認_正常系] - potr_internal_window_recv_has_packet() の戻り値が 0 であること。(保持パケット破棄の確認)
    EXPECT_EQ(0, potr_internal_window_recv_has_packet(&ctx.recv_window, 101U));
    EXPECT_EQ(0U, ctx.frag_buf_size);   // [確認_正常系] - ctx.frag_buf_size が 0U であること。
    EXPECT_EQ(0, ctx.frag_compressed);  // [確認_正常系] - ctx.frag_compressed が 0 であること。
    EXPECT_EQ(0, ctx.recv_gap.pending); // [確認_正常系] - ctx.recv_gap.pending が 0 であること。

    // [確認_正常系] - ctx.last_recv_at.value.tv_sec が 12345 であること。(維持の確認)
    EXPECT_EQ(12345, ctx.last_recv_at.value.tv_sec);

    // [確認_正常系] - ctx.last_recv_at.value.tv_nsec が 67890 であること。(維持の確認)
    EXPECT_EQ(67890, ctx.last_recv_at.value.tv_nsec);

    // [確認_正常系] - std::find() の戻り値が events.end() 以外であること。(POTR_EVENT_DISCONNECTED 発火の確認)
    EXPECT_NE(events.end(), std::find(events.begin(), events.end(), POTR_EVENT_DISCONNECTED));
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// 配信済み通番に対する遅着 REJECT を欠番ではないとして無視し、切断も状態破棄も行わないことの確認
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, reject_already_delivered_seq_is_ignored)
{
    // Arrange
    const PackedDataFixture buffered = makePackedDataPacket(101U, 42U, 1000, 500, "hold");

    // [状態確認] - 受信ウィンドウ内の通番 101 を事前保持できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_recv_push(&ctx.recv_window, &buffered.packet));

    // [状態] - 配信済み通番 99 の遅着 REJECT パケットを用意する。
    const potr_packet reject_pkt = makeRejectPacket(99U, 42U, 1000, 500);

    // Pre-Assert

    // Act
    // [手順] - 配信済み通番の REJECT を処理する。
    const int state_changed =
        thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));
    potr_internal_notify_stop(&ctx); // [手順] - 通知スレッドを停止して全イベントを回収する。

    // Assert
    EXPECT_EQ(nullptr, ctx.notifications); // [確認_正常系] - potr_internal_notify_stop() で通知資源を回収すること。
    EXPECT_EQ(0, state_changed);           // [確認_正常系] - 無視した REJECT では状態変化を返さない。

    // [確認_正常系] - ctx.health_alive が 1 であること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(1, ctx.path_logical_alive[0]);   // [確認_正常系] - ctx.path_logical_alive[0] が 1 であること。
    EXPECT_EQ(1, ctx.peer_session_known);      // [確認_正常系] - ctx.peer_session_known が 1 であること。
    EXPECT_EQ(100U, ctx.recv_window.base_seq); // [確認_正常系] - ctx.recv_window.base_seq が 100U であること。

    // [確認_正常系] - potr_internal_window_recv_has_packet() の戻り値が 0 以外であること。(保持パケット維持の確認)
    EXPECT_NE(0, potr_internal_window_recv_has_packet(&ctx.recv_window, 101U));
    EXPECT_EQ(16U, ctx.frag_buf_size);  // [確認_正常系] - ctx.frag_buf_size が 16U であること。
    EXPECT_EQ(1, ctx.frag_compressed);  // [確認_正常系] - ctx.frag_compressed が 1 であること。
    EXPECT_EQ(1, ctx.recv_gap.pending); // [確認_正常系] - ctx.recv_gap.pending が 1 であること。
    EXPECT_TRUE(events.empty());        // [確認_正常系] - events.empty() の戻り値が true であること。(切断未発火の確認)
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// 受信ウィンドウ内ですでに保持済みの通番に対する遅着 REJECT を無視し、切断も状態破棄も行わないことの確認
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, reject_already_buffered_in_window_is_ignored)
{
    // Arrange
    const PackedDataFixture buffered = makePackedDataPacket(101U, 42U, 1000, 500, "hold");

    // [状態確認] - 受信ウィンドウ内の通番 101 を事前保持できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_recv_push(&ctx.recv_window, &buffered.packet));

    // [状態] - 受信ウィンドウ内で保持済みの通番 101 の遅着 REJECT パケットを用意する。
    const potr_packet reject_pkt = makeRejectPacket(101U, 42U, 1000, 500);

    // Pre-Assert

    // Act
    // [手順] - 保持済み通番の REJECT を処理する。
    const int state_changed =
        thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));
    potr_internal_notify_stop(&ctx); // [手順] - 通知スレッドを停止して全イベントを回収する。

    // Assert
    EXPECT_EQ(nullptr, ctx.notifications); // [確認_正常系] - potr_internal_notify_stop() で通知資源を回収すること。
    EXPECT_EQ(0, state_changed);           // [確認_正常系] - 無視した REJECT では状態変化を返さない。

    // [確認_正常系] - ctx.health_alive が 1 であること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(1, ctx.path_logical_alive[0]);   // [確認_正常系] - ctx.path_logical_alive[0] が 1 であること。
    EXPECT_EQ(1, ctx.peer_session_known);      // [確認_正常系] - ctx.peer_session_known が 1 であること。
    EXPECT_EQ(100U, ctx.recv_window.base_seq); // [確認_正常系] - ctx.recv_window.base_seq が 100U であること。

    // [確認_正常系] - potr_internal_window_recv_has_packet() の戻り値が 0 以外であること。(保持パケット維持の確認)
    EXPECT_NE(0, potr_internal_window_recv_has_packet(&ctx.recv_window, 101U));
    EXPECT_EQ(16U, ctx.frag_buf_size);  // [確認_正常系] - ctx.frag_buf_size が 16U であること。
    EXPECT_EQ(1, ctx.frag_compressed);  // [確認_正常系] - ctx.frag_compressed が 1 であること。
    EXPECT_EQ(1, ctx.recv_gap.pending); // [確認_正常系] - ctx.recv_gap.pending が 1 であること。
    EXPECT_TRUE(events.empty());        // [確認_正常系] - events.empty() の戻り値が true であること。(切断未発火の確認)
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// 有効な REJECT でも経路状態がすでに UNDEFINED なら起床要求を返さないことの確認
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, reject_without_path_state_change_returns_zero)
{
    // Arrange
    // [状態] - 経路状態をすでに UNDEFINED にし、有効な欠番 REJECT を用意する。
    cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_UNDEFINED, CPLAT_MEMORY_ORDER_RELAXED);
    const potr_packet reject_pkt = makeRejectPacket(100U, 42U, 1000, 500);

    // Pre-Assert

    // Act
    const int state_changed =
        thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));
    potr_internal_notify_stop(&ctx);

    // Assert
    EXPECT_EQ(0, state_changed); // [確認_正常系] - 状態が変わらないため起床要求を返さない。

    // [確認_正常系] - path_ping_state[0] は UNDEFINED のままである。
    EXPECT_EQ(POTR_PING_STATE_UNDEFINED, cplat_atomic_load_u8(&ctx.path_ping_state[0], CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(nullptr, ctx.notifications); // [確認_正常系] - 通知資源を回収する。
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// FIN を保留中の欠番 REJECT で保留中の FIN を発火して即座に戻り、切断通知を二重発火しないことの確認
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, reject_gap_with_pending_fin_fires_fin_and_returns_immediately)
{
    // Arrange
    // [状態] - 保留 FIN がある状態で欠番通番 100 の REJECT パケットを用意する。
    ctx.pending_fin = 1;
    ctx.fin_target_seq = 102U;
    const potr_packet reject_pkt = makeRejectPacket(100U, 42U, 1000, 500);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - thread_recv_fin_fire() が 1 回呼ばれること。
    EXPECT_CALL(mock_porter, thread_recv_fin_fire(&slot, 102U)).Times(1);

    // Act
    // [手順] - 保留 FIN 中の欠番 REJECT を処理する。
    const int state_changed =
        thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));
    potr_internal_notify_stop(&ctx); // [手順] - 通知スレッドを停止して全イベントを回収する。

    // Assert
    EXPECT_EQ(nullptr, ctx.notifications); // [確認_正常系] - potr_internal_notify_stop() で通知資源を回収すること。
    EXPECT_EQ(0, state_changed);           // [確認_正常系] - FIN の発火では割り込み PING 要求を返さない。

    // [確認_正常系] - events.empty() の戻り値が true であること。(on_reject からの切断通知二重発火なしの確認)
    EXPECT_TRUE(events.empty());
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// N:1 双方向 UDP の有効な REJECT で経路状態の変化を返すことの確認
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, n1_reject_returns_path_state_change)
{
    // Arrange
    // [状態] - N:1 双方向 UDP で next_seq の欠番を示す REJECT を用意する。
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    const potr_packet reject_pkt = makeRejectPacket(100U, 42U, 1000, 500);

    // Pre-Assert

    // Act
    const int state_changed =
        thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));
    potr_internal_notify_stop(&ctx);

    // Assert
    EXPECT_EQ(1, state_changed); // [確認_正常系] - 経路状態の変化を返す。

    // [確認_正常系] - path_ping_state[0] を UNDEFINED に戻す。
    EXPECT_EQ(POTR_PING_STATE_UNDEFINED, cplat_atomic_load_u8(&ctx.path_ping_state[0], CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(nullptr, ctx.notifications); // [確認_正常系] - 通知資源を回収する。
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// 旧セッションからの REJECT と、セッションが分からない相手からの REJECT を、採用していないセッションからの入力として 1 件ずつ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(threadRecvWindowRejectTest, stale_and_unknown_reject_are_recorded_as_session)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);

    // [状態] - 開始時刻が一致し、ID が 1 小さい REJECT を用意する。
    const potr_packet reject_pkt = makeRejectPacket(100U, 41U, 1000, 500);

    // Pre-Assert
    // [Pre-Assert確認_異常系] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);

    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が &ctx、0、reject_wire、sizeof(reject_wire)、&reject_pkt、&sender、POTR_TRACE_DISCARD_SESSION を指定して 2 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, reject_wire, sizeof(reject_wire),
                                                                   &reject_pkt, &sender, POTR_TRACE_DISCARD_SESSION))
        .Times(2);

    // Act
    // [手順] - 既知の相手から旧 REJECT を受信する。
    const int stale = thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));

    // Assert
    EXPECT_EQ(0, stale); // [確認_異常系] - 旧 REJECT の thread_recv_window_on_reject() の戻り値が 0 であること。
    EXPECT_EQ(1, ctx.peer_session_known); // [確認_異常系] - ctx.peer_session_known が 1 であること。

    // Arrange_2
    ctx.peer_session_known = 0; // [状態] - 相手のセッションを未知に戻す。

    // Act_2
    // [手順] - 同じ REJECT を再び受信する。
    const int unknown = thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));

    // Assert_2
    EXPECT_EQ(0, unknown); // [確認_異常系] - 未確立時の thread_recv_window_on_reject() の戻り値が 0 であること。
    EXPECT_EQ(0, ctx.peer_session_known); // [確認_異常系] - ctx.peer_session_known が 0 であること。
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// RAW の REJECT を、受け取らない種別として 1 件ずつ記録し、割り込み PING の起床要求を返さないことの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(threadRecvWindowRejectTest, raw_reject_does_not_return_path_state_change)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
    ctx.service.type = POTR_TYPE_UNICAST_RAW;

    // [状態] - RAW で既知の ID とそれより小さい ID の REJECT を用意する。
    const potr_packet reject_pkt = makeRejectPacket(100U, 42U, 1000, 500);
    const potr_packet stale_pkt = makeRejectPacket(100U, 41U, 1000, 500);

    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);

    // Pre-Assert
    InSequence order;

    // [Pre-Assert確認_正常系] - potr_internal_trace_point_record_recv() が &ctx、0、reject_wire、sizeof(reject_wire)、&reject_pkt、&sender、POTR_TRACE_DISCARD_MALFORMED を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, reject_wire, sizeof(reject_wire),
                                                                   &reject_pkt, &sender, POTR_TRACE_DISCARD_MALFORMED))
        .Times(1);

    // [Pre-Assert確認_正常系] - potr_internal_trace_point_record_recv() が &ctx、0、reject_wire、sizeof(reject_wire)、&stale_pkt、&sender、POTR_TRACE_DISCARD_MALFORMED を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, reject_wire, sizeof(reject_wire),
                                                                   &stale_pkt, &sender, POTR_TRACE_DISCARD_MALFORMED))
        .Times(1);

    // Act
    // [手順] - 既知の ID と小さい ID の REJECT を順に処理する。
    const int state_changed =
        thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));
    const int stale_changed =
        thread_recv_window_on_reject(&slot, &stale_pkt, 0, &sender, reject_wire, sizeof(reject_wire));

    // Assert
    // [確認_正常系] - 既知の ID の thread_recv_window_on_reject() の戻り値が 0 であること。
    EXPECT_EQ(0, state_changed);

    // [確認_正常系] - 小さい ID の thread_recv_window_on_reject() の戻り値が 0 であること。
    EXPECT_EQ(0, stale_changed);

    // [確認_正常系] - path_ping_state[0] を読み取った cplat_atomic_load_u8() の戻り値が POTR_PING_STATE_NORMAL であること。
    EXPECT_EQ(POTR_PING_STATE_NORMAL, cplat_atomic_load_u8(&ctx.path_ping_state[0], CPLAT_MEMORY_ORDER_RELAXED));
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// REJECT の後に届いた DATA で受信ウィンドウを再初期化し、データ配信と再接続通知を行うことの確認
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, reject_then_new_data_readopts_session_and_delivers)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    const PackedDataFixture buffered = makePackedDataPacket(101U, 42U, 1000, 500, "stale");

    // [状態確認] - REJECT 前に受信ウィンドウ内の通番 101 を保持できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_recv_push(&ctx.recv_window, &buffered.packet));

    // [状態] - REJECT とその後に同一セッションから通番 200 で届く DATA を用意する。
    const potr_packet reject_pkt = makeRejectPacket(100U, 42U, 1000, 500);
    const PackedDataFixture next_data = makePackedDataPacket(200U, 42U, 1000, 500, "abcd");
    std::string delivered;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - thread_recv_slot_deliver_payload_elem() が 1 回呼ばれること。
    // [Pre-Assert手順] - 配信されたペイロードを保存する。
    EXPECT_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(&slot, _))
        .Times(1)
        .WillOnce(
            [&](thread_recv_slot *, const potr_packet *elem)
            {
                if (elem != nullptr && elem->payload != nullptr)
                {
                    delivered.assign(reinterpret_cast<const char *>(elem->payload), elem->payload_size);
                }
            });

    // Act
    // [手順] - 欠番 REJECT を処理して状態を破棄する。
    const int reject_state_changed =
        thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));

    // Assert
    EXPECT_EQ(0, ctx.peer_session_known); // [確認_正常系] - ctx.peer_session_known が 0 であること。
    EXPECT_EQ(1, reject_state_changed);   // [確認_正常系] - REJECT による経路状態の変化を返す。

    // [確認_正常系] - ctx.health_alive が 0 であること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));

    // Act_2
    ctx.service.type = POTR_TYPE_UNICAST;

    // [手順] - 後続 DATA でセッションを再採用する。
    const int adopted = thread_recv_session_adopt(&slot, &next_data.packet);

    // [手順] - 後続 DATA を受信ウィンドウへ受理する。
    const int data_state_changed = thread_recv_window_accept_outer(&slot, &next_data.packet, 0);
    potr_internal_notify_stop(&ctx); // [手順] - 通知スレッドを停止して全イベントを回収する。

    // Assert_2
    EXPECT_EQ(1, adopted);                 // [確認_正常系] - thread_recv_session_adopt() の戻り値が 1 であること。
    EXPECT_EQ(0, data_state_changed);      // [確認_正常系] - 通常 DATA では双方向 UDP の割り込み PING を要求しない。
    EXPECT_EQ(nullptr, ctx.notifications); // [確認_正常系] - potr_internal_notify_stop() で通知資源を回収すること。
    EXPECT_EQ(1, ctx.peer_session_known);  // [確認_正常系] - ctx.peer_session_known が 1 であること。

    // [確認_正常系] - ctx.recv_window.base_seq が 201U であること。(200 を起点に再初期化して配信済みの確認)
    EXPECT_EQ(201U, ctx.recv_window.base_seq);

    // [確認_正常系] - ctx.health_alive が 1 であること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_STREQ("abcd", delivered.c_str()); // [確認_正常系] - delivered.c_str() が "abcd" であること。
    const auto disconnected_it = std::find(events.begin(), events.end(), POTR_EVENT_DISCONNECTED);

    // [確認_正常系] - POTR_EVENT_DISCONNECTED を探した std::find() の戻り値が events.end() 以外であること。
    ASSERT_NE(events.end(), disconnected_it);
    const auto connected_it = std::find(disconnected_it, events.end(), POTR_EVENT_CONNECTED);

    // [確認_正常系] - DISCONNECTED 以降から POTR_EVENT_CONNECTED を探した std::find() の戻り値が events.end() 以外であること。
    EXPECT_NE(events.end(), connected_it);
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// 双方向 UDP の通知キュー超過で経路状態を未定義へ戻し、変化を返すことの確認
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, queue_overflow_returns_path_state_change)
{
    // Arrange
    // [状態] - 現在の通番で受理する DATA と双方向 UDP の通信種別を用意する。
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    const PackedDataFixture data = makePackedDataPacket(100U, 42U, 1000, 500, "overflow");

    // Pre-Assert
    // [Pre-Assert確認_正常系] - DATA 配信時に通知キュー超過を設定する。
    // [Pre-Assert手順] - slot のフロー超過フラグを設定する。
    EXPECT_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(&slot, _))
        .WillOnce([&](thread_recv_slot *recv_slot, const potr_packet *) { recv_slot->flow_overflow = 1; });

    // Act
    // [手順] - DATA を受信ウィンドウへ受理する。
    const int state_changed = thread_recv_window_accept_outer(&slot, &data.packet, 0);
    potr_internal_notify_stop(&ctx); // [手順] - 通知スレッドを停止して全イベントを回収する。

    // Assert
    EXPECT_EQ(1, state_changed); // [確認_正常系] - 経路状態の変化を返す。

    // [確認_正常系] - path_ping_state[0] が UNDEFINED に戻る。
    EXPECT_EQ(POTR_PING_STATE_UNDEFINED, cplat_atomic_load_u8(&ctx.path_ping_state[0], CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(0, ctx.peer_session_known);  // [確認_正常系] - 超過したセッション状態を破棄する。
    EXPECT_EQ(nullptr, ctx.notifications); // [確認_正常系] - 通知資源を回収する。
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// 受信ウィンドウより先の DATA を破棄し、next_seq に対して NACK を送信することの確認
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, data_beyond_window_drops_and_sends_nack_for_next_seq)
{
    // Arrange
    // [状態] - 受信ウィンドウ範囲 100〜107 より先の通番 108 の DATA を用意する。
    const PackedDataFixture ahead_data = makePackedDataPacket(108U, 42U, 1000, 500, "ahead");
    std::vector<uint8_t> sent_wire;
    potr_packet sent_pkt = {};

    // Pre-Assert
    // [Pre-Assert確認_正常系] - thread_recv_slot_deliver_payload_elem() が呼ばれないこと。
    EXPECT_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(_, _)).Times(0);

    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が 1 回呼ばれること。
    // [Pre-Assert手順] - 送信されたワイヤー パケットを保存する。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .Times(1)
        .WillOnce(
            [&](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                const auto *bytes = static_cast<const uint8_t *>(wire);
                sent_wire.assign(bytes, bytes + size);
                return POTR_OK;
            });

    // Act
    thread_recv_window_accept_outer(&slot, &ahead_data.packet, 0); // [手順] - 受信ウィンドウより先の DATA を処理する。

    // Assert
    EXPECT_EQ(100U, ctx.recv_window.base_seq); // [確認_正常系] - ctx.recv_window.base_seq が 100U であること。

    // [確認_正常系] - potr_internal_window_recv_has_packet() の戻り値が 0 であること。
    EXPECT_EQ(0, potr_internal_window_recv_has_packet(&ctx.recv_window, 108U));
    ASSERT_FALSE(sent_wire.empty()); // [確認_正常系] - sent_wire.empty() の戻り値が false であること。

    // [確認_正常系] - potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&sent_pkt, sent_wire.data(), sent_wire.size()));
    EXPECT_EQ(POTR_FLAG_NACK, sent_pkt.flags); // [確認_正常系] - sent_pkt.flags が POTR_FLAG_NACK であること。

    // [確認_正常系] - sent_pkt.ack_num が 100U であること。(next_seq に対する NACK 送信の確認)
    EXPECT_EQ(100U, sent_pkt.ack_num);
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// 配信済みの古い通番の DATA を破棄し、NACK を送信しないことの確認
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, data_already_delivered_drops_without_sending_nack)
{
    // Arrange
    // [状態] - 配信済みの古い通番 99 の DATA を用意する。
    const PackedDataFixture old_data = makePackedDataPacket(99U, 42U, 1000, 500, "old");

    // Pre-Assert
    // [Pre-Assert確認_正常系] - thread_recv_slot_deliver_payload_elem() が呼ばれないこと。
    EXPECT_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(_, _)).Times(0);

    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が呼ばれないこと。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _)).Times(0);

    // Act
    thread_recv_window_accept_outer(&slot, &old_data.packet, 0); // [手順] - 配信済みの古い DATA を処理する。

    // Assert
    EXPECT_EQ(100U, ctx.recv_window.base_seq); // [確認_正常系] - ctx.recv_window.base_seq が 100U であること。

    // [確認_正常系] - potr_internal_window_recv_has_packet() の戻り値が 0 であること。
    EXPECT_EQ(0, potr_internal_window_recv_has_packet(&ctx.recv_window, 99U));
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// 受信ウィンドウから順に取り出した DATA パケットごとに、次に受信する通番をフロー制御へ渡すことの確認
// (フラグメントの途中のパケットを含む)
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, drained_data_packets_report_next_seq_to_flow_control)
{
    // Arrange
    PackedDataFixture fragment = makePackedDataPacket(100U, 42U, 1000, 500, "frag");
    const uint16_t more_frag = cplat_hton16((uint16_t)POTR_FLAG_MORE_FRAG);
    std::memcpy(fragment.packed_payload.data(), &more_frag, sizeof(more_frag));

    // [状態] - 通番 100 を、フラグメントの途中の断片を格納した DATA パケットにする。
    const PackedDataFixture last = makePackedDataPacket(101U, 42U, 1000, 500, "last");

    // [状態] - 通番 101 の DATA パケットを、先に受信ウィンドウへ保持する。
    // [状態確認] - 受信ウィンドウへの保持の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_recv_push(&ctx.recv_window, &last.packet));

    // Pre-Assert
    {
        InSequence sequence;

        // [Pre-Assert確認_正常系] - 通番 100 の取り出しの後に、次に受信する通番 101 で 1 回呼ばれること。
        EXPECT_CALL(mock_porter, potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, 42U, _, 101U, 1, _))
            .Times(1);

        // [Pre-Assert確認_正常系] - 通番 101 の取り出しの後に、次に受信する通番 102 で 1 回呼ばれること。
        EXPECT_CALL(mock_porter, potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, 42U, _, 102U, 1, _))
            .Times(1);
    }

    // Act
    thread_recv_window_accept_outer(&slot, &fragment.packet, 0); // [手順] - 通番 100 の DATA パケットを受理する。

    // Assert
    EXPECT_EQ(102U, ctx.recv_window.base_seq); // [確認_正常系] - 通番 100 と 101 を取り出したこと。
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// 新しいセッションを採用した場合に、その相手から受けていた抑制の要求と送出上限を取り消すことの確認
// potr-req: id=POTR-TRACE-FUNC-061; uuid=4407788d-17e5-46ef-a665-e0c329509b3a
TEST_F(threadRecvWindowRejectTest, new_session_adoption_clears_flow_control_state)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
    const PackedDataFixture same_session = makePackedDataPacket(100U, 42U, 1000, 500, "same");
    const PackedDataFixture new_session = makePackedDataPacket(200U, 43U, 1000, 500, "new");

    // [状態確認] - potr_internal_atomic_optional_monotonic_time_store() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, potr_internal_atomic_optional_monotonic_time_store(
                            &ctx.flow_request_expire_at,
                            potr_internal_optional_monotonic_time_some(cplat_monotonic_time{9, 999000000})));
    cplat_atomic_store_i32(&ctx.flow_request_reasons, POTR_FLOW_CONTROL_REASON_TRACE, CPLAT_MEMORY_ORDER_RELEASE);

    // [状態] - 相手から抑制の要求 (期限 9.999 秒、理由は通信記録) と送出上限 5 を受けている状態にする。
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 5U, CPLAT_MEMORY_ORDER_RELEASE);

    // Pre-Assert
    // Act
    const int adopted_same = thread_recv_session_adopt(&slot, &same_session.packet);

    // [手順] - 同じセッション (識別子 42) のパケットで呼び出す。
    uint64_t limit_after_same = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    int32_t reasons_after_same = cplat_atomic_load_i32(&ctx.flow_request_reasons, CPLAT_MEMORY_ORDER_ACQUIRE);
    const int adopted_new = thread_recv_session_adopt(&slot, &new_session.packet);

    // [手順] - 開始時刻が同じで識別子が大きい新しいセッション (識別子 43) のパケットで呼び出す。
    potr_internal_optional_monotonic_time expire_at_after_new{};

    // [確認_正常系] - potr_internal_atomic_optional_monotonic_time_load() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK,
              potr_internal_atomic_optional_monotonic_time_load(&ctx.flow_request_expire_at, &expire_at_after_new));

    // Assert
    EXPECT_EQ(1, adopted_same); // [確認_正常系] - 同じセッションを受理すること。

    // [確認_正常系] - 同じセッションでは送出上限を保つこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 5U, limit_after_same);

    // [確認_正常系] - 同じセッションでは要求の理由の組を保つこと。
    EXPECT_EQ((int32_t)POTR_FLOW_CONTROL_REASON_TRACE, reasons_after_same);
    EXPECT_EQ(1, adopted_new); // [確認_正常系] - 新しいセッションを採用すること。

    // [確認_正常系] - 新しいセッションの採用で送出上限を取り消すこと。
    EXPECT_EQ(0U, cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE));

    // [確認_正常系] - 新しいセッションの採用で抑制の要求を取り消すこと。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&expire_at_after_new));

    // [確認_正常系] - 新しいセッションの採用で、要求の理由の組も 0 へ戻すこと。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.flow_request_reasons, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// 新しいセッションを採用した場合に、その時点で次に割り当てる通番を基準とする「未通知」へ戻ることの確認
// [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
TEST_F(threadRecvWindowRejectTest, new_session_adoption_resets_to_unnotified_at_next_seq)
{
    // Arrange
    // [状態] - 送信ウィンドウの次の通番を 50、送出上限を「上限なし (通知済み)」にする。
    const PackedDataFixture new_session = makePackedDataPacket(200U, 43U, 1000, 500, "new");
    ctx.send_window.next_seq = 50U;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELEASE);

    // Pre-Assert
    // Act
    // [手順] - 新しいセッション (識別子 43) のパケットで呼び出す。
    const int adopted_new = thread_recv_session_adopt(&slot, &new_session.packet);

    // Assert
    EXPECT_EQ(1, adopted_new); // [確認_正常系] - 新しいセッションを採用すること。

    // [確認_正常系] - 次の通番 50 を基準とする未通知へ戻ること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 50U,
              cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=threadRecvWindowRejectTest.TearDown]

// ほかの受信者が求めた再送への REJECT を、受理として記録するだけで、何もしないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_F(threadRecvWindowRejectTest, reject_for_another_requester_is_ignored)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
    const RejectTarget another(2U);
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    potr_packet reject_pkt = makeRejectPacket(100U, 42U, 1000, 500);
    reject_pkt.payload = another.identity; // [状態] - 識別子が 2 の受信者に宛てた、通番 100 の REJECT を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_trace_point_record_recv() が、POTR_TRACE_RESULT_OK を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, reject_wire, sizeof(reject_wire),
                                                                   &reject_pkt, &sender, POTR_TRACE_RESULT_OK))
        .Times(1);

    // Act
    // [手順] - ほかの受信者に宛てた REJECT を処理する。
    const int state_changed =
        thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));
    potr_internal_notify_stop(&ctx); // [手順] - 通知スレッドを停止して全イベントを回収する。

    // Assert
    EXPECT_EQ(0, state_changed);                // [確認_正常系] - 経路状態の変化を返さないこと。
    EXPECT_EQ(1, ctx.peer_session_known);       // [確認_正常系] - 送信者のセッションを保つこと。
    EXPECT_EQ(16U, ctx.frag_buf_size);          // [確認_正常系] - 結合中の断片を保つこと。
    EXPECT_TRUE(events.empty());                // [確認_正常系] - 切断を通知しないこと。
    EXPECT_EQ(0, ctx.receive_start.is_skipped); // [確認_正常系] - 途中のデータを渡せなかった印を付けないこと。
}

// ペイロードの長さが違う REJECT を、形の正しくないパケットとして記録し、何もしないことの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(threadRecvWindowRejectTest, reject_with_wrong_payload_size_is_malformed)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    potr_packet reject_pkt = makeRejectPacket(100U, 42U, 1000, 500);
    reject_pkt.payload_size--; // [状態] - ペイロードが 1 バイト短い REJECT を用意する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が、POTR_TRACE_DISCARD_MALFORMED を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, reject_wire, sizeof(reject_wire),
                                                                   &reject_pkt, &sender, POTR_TRACE_DISCARD_MALFORMED))
        .Times(1);

    // Act
    // [手順] - ペイロードが短い REJECT を処理する。
    (void)thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));
    potr_internal_notify_stop(&ctx); // [手順] - 通知スレッドを停止して全イベントを回収する。

    // Assert
    EXPECT_EQ(1, ctx.peer_session_known); // [確認_異常系] - 送信者のセッションを保つこと。
    EXPECT_TRUE(events.empty());          // [確認_異常系] - 切断を通知しないこと。
}

namespace
{

/** 受信の状態を作り直す原因です。 */
enum class ResetCause
{
    kReject,  /**< REJECT の受信。 */
    kOverflow /**< 通知キューの容量の超過。 */
};

/** 受信の状態を作り直すときに、渡せなかったデータを記録するかを確かめる場面です。 */
struct LostDataCase
{
    const char *name;
    ResetCause cause;
    uint32_t fragment_size;    /**< 結合中の断片の大きさ [byte]。0 は、結合中の断片がないことを表す。 */
    uint32_t fragment_session; /**< 受け取り始めの番号を記録した、送信者のセッション識別子。 */
    int expected_skipped;      /**< 途中のデータを渡せなかった印。 */
    uint64_t expected_fin_seq; /**< FIN に載せる番号。 */
};

void PrintTo(const LostDataCase &, std::ostream *);
void PrintTo(const LostDataCase &p, std::ostream *os)
{
    *os << p.name;
}

const LostDataCase kLostDataCases[] = {{"reject_with_fragments", ResetCause::kReject, 16U, 42U, 1, 98U},
                                       {"reject_without_fragments", ResetCause::kReject, 0U, 42U, 0, 0U},
                                       {"reject_after_session_change", ResetCause::kReject, 16U, 41U, 0, 0U},
                                       {"overflow_with_fragments", ResetCause::kOverflow, 16U, 42U, 1, 98U},
                                       {"overflow_without_fragments", ResetCause::kOverflow, 0U, 42U, 0, 0U}};

} // namespace

/** 受信の状態を作り直す場面ごとに確かめる土台です。 */
class threadRecvWindowLostDataTest : public threadRecvWindowRejectTest,
                                     public WithParamInterface<std::tuple<potr_type, LostDataCase>>
{
};

INSTANTIATE_TEST_SUITE_P(Cases, threadRecvWindowLostDataTest,
                         Combine(Values(POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST,
                                        POTR_TYPE_UNICAST_BIDIR, POTR_TYPE_UNICAST_BIDIR_N1),
                                 ValuesIn(kLostDataCases)),
                         [](const TestParamInfo<std::tuple<potr_type, LostDataCase>> &p)
                         {
                             return "type" + std::to_string(static_cast<int>(std::get<0>(p.param))) + "_" +
                                    std::get<1>(p.param).name;
                         });

// 受信の状態を作り直すときに、結合中の断片があれば、途中のデータを渡せなかった印を付け、先頭の断片の番号を FIN に載せることの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_P(threadRecvWindowLostDataTest, reset_marks_lost_fragments)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp 回数=PARAM]
    const LostDataCase &param = std::get<1>(GetParam());
    const potr_packet reject_pkt = makeRejectPacket(100U, 42U, 1000, 500);
    const PackedDataFixture data = makePackedDataPacket(100U, 42U, 1000, 500, "overflow");
    ctx.service.type = std::get<0>(GetParam());
    ctx.frag_buf_size = param.fragment_size;
    ctx.receive_start.session_id = param.fragment_session;

    // [状態] - thread_recv_slot_deliver_payload_elem() から、slot のフロー超過フラグを設定して戻るように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(_, _))
        .WillByDefault([](thread_recv_slot *recv_slot, const potr_packet *) { recv_slot->flow_overflow = 1; });

    // Pre-Assert

    // Act
    // [手順] - REJECT の受信、または容量を超える DATA の受信により、受信の状態を作り直させる。
    if (param.cause == ResetCause::kReject)
    {
        (void)thread_recv_window_on_reject(&slot, &reject_pkt, 0, &sender, reject_wire, sizeof(reject_wire));
    }
    else
    {
        (void)thread_recv_window_accept_outer(&slot, &data.packet, 0);
    }

    // Assert
    EXPECT_EQ(0, ctx.peer_session_known); // [確認_異常系 回数=PARAM] - 受信の状態を作り直したこと。
    EXPECT_EQ(0U, ctx.frag_buf_size);     // [確認_異常系 回数=PARAM] - 結合中の断片を捨てたこと。

    // [確認_異常系 回数=PARAM] - 途中のデータを渡せなかった印が param.expected_skipped と一致すること。
    EXPECT_EQ(param.expected_skipped, ctx.receive_start.is_skipped);

    // [確認_異常系 回数=PARAM] - FIN に載せる番号が param.expected_fin_seq と一致すること。
    EXPECT_EQ(param.expected_fin_seq, cplat_atomic_load_u64(&ctx.receive_fin_seq, CPLAT_MEMORY_ORDER_ACQUIRE));
}

// 要素の長さが正しくない DATA で、残りの要素と結合中の断片を捨て、印を付けて相手へ知らせ、続く DATA を受け取り続けることの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_F(threadRecvWindowRejectTest, malformed_element_marks_lost_data_and_continues)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRejectTest.SetUp]
    PackedDataFixture malformed = makePackedDataPacket(100U, 42U, 1000, 500, "abcd");
    const uint32_t too_long = cplat_hton32(100U);
    std::memcpy(malformed.packed_payload.data() + 2U, &too_long, sizeof(too_long));

    // [状態] - 要素の長さが、残りのペイロードより長い、通番 100 の DATA を用意する。
    const PackedDataFixture next = makePackedDataPacket(101U, 42U, 1000, 500, "next");

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_flow_control_on_receive_start() が、次に受け取る番号 101 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_on_receive_start(&ctx, POTR_PEER_NA, &ctx.receive_start, 101U))
        .Times(1);

    // [Pre-Assert確認_正常系] - thread_recv_slot_deliver_payload_elem() が、続く DATA で 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(&slot, _)).Times(1);

    // Act
    // [手順] - 要素の長さが正しくない DATA を受理する。
    (void)thread_recv_window_accept_outer(&slot, &malformed.packet, 0);
    const int is_skipped = ctx.receive_start.is_skipped;
    (void)thread_recv_window_accept_outer(&slot, &next.packet, 0); // [手順] - 続けて、通番 101 の DATA を受理する。

    // Assert
    EXPECT_EQ(1, is_skipped); // [確認_異常系] - 途中のデータを渡せなかった印が付くこと。

    // [確認_異常系] - FIN に載せる番号が、結合中のメッセージの先頭の断片の番号 98 であること。
    EXPECT_EQ(98U, cplat_atomic_load_u64(&ctx.receive_fin_seq, CPLAT_MEMORY_ORDER_ACQUIRE));
    EXPECT_EQ(0U, ctx.frag_buf_size);          // [確認_異常系] - 結合中の断片を捨てたこと。
    EXPECT_EQ(102U, ctx.recv_window.next_seq); // [確認_正常系] - 続く DATA まで受け取ったこと。
    EXPECT_EQ(1, ctx.peer_session_known);      // [確認_正常系] - 切断していないこと。
}
