/**
 *******************************************************************************
 *  @file           threadRecvWindowConnectTest.cc
 *  @brief          受け付けた DATA による接続の確立と、接続の通知と DATA の配送の順序を検証します。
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
#include <porter/potr_path_event.h>
#include <porter/protocol/window.h>
#include "thread_recv_window.h"
}
#include <cstring>
#include <string>
#include <vector>

using namespace testing;

namespace
{

// accept_outer に渡す、パック済みペイロード 1 件の DATA パケットを構築する。
struct PackedDataFixture
{
    std::vector<uint8_t> packed_payload;
    potr_packet packet = {};
};

PackedDataFixture makePackedDataPacket(uint32_t seq_num, const char *text)
{
    PackedDataFixture out;
    const size_t text_len = std::strlen(text);
    const uint16_t elem_flags = cplat_hton16(0U);
    const uint32_t elem_len = cplat_hton32(static_cast<uint32_t>(text_len));

    out.packed_payload.resize(6U + text_len);
    std::memcpy(out.packed_payload.data(), &elem_flags, sizeof(elem_flags));
    std::memcpy(out.packed_payload.data() + 2U, &elem_len, sizeof(elem_len));
    std::memcpy(out.packed_payload.data() + 6U, text, text_len);

    out.packet.service_id = 101;
    out.packet.session_tv_sec = 1000;
    out.packet.session_id = 42U;
    out.packet.session_tv_nsec = 500;
    out.packet.seq_num = seq_num;
    out.packet.ack_num = 0U;
    out.packet.flags = POTR_FLAG_DATA;
    out.packet.payload_size = static_cast<uint16_t>(out.packed_payload.size());
    out.packet.protocol_version = POTR_PROTOCOL_VERSION;
    out.packet.payload = out.packed_payload.data();

    return out;
}

} // namespace

class threadRecvWindowConnectTest : public Test
{
  protected:
    // [サブ手順 名前=threadRecvWindowConnectTest.SetUp]
    void SetUp() override
    {
        current_instance = this;
        ctx = {};
        peer = {};
        slot = {};
        timeline.clear();
        timeline_peers.clear();
        delivered.clear();

        ctx.role = POTR_ROLE_RECEIVER;
        ctx.service.service_id = 101;
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
        ctx.global.window_size = 8U;
        ctx.global.max_payload = 64U;
        ctx.global.reorder_timeout.control = POTR_TIME_CONTROL_VALUE;
        ctx.global.reorder_timeout.value = cplat_timespan_zero();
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
        ctx.session_id = 1U;
        ctx.session_ts.tv_sec = 10;
        ctx.session_ts.tv_nsec = 20;
        potr_internal_tx_session_init(&ctx.tx_session);

        // 通知スレッドを起動せず (ctx.notifications が nullptr)、通知をコールバックへ同期的に渡す。
        ctx.callback = &threadRecvWindowConnectTest::onRecvEvent;

        // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));
        // [状態確認] - cplat_local_lock_create() の戻り値が CPLAT_OK であること。
        ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx.send_window_mutex));
        // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, 100U, 8U, 64U));

        ctx.peer_session_id = 42U;
        ctx.peer_session_ts.tv_sec = 1000;
        ctx.peer_session_ts.tv_nsec = 500;
        ctx.peer_session_known = 1;

        slot.ctx = &ctx;
        slot.peer = nullptr;
        slot.peer_id = POTR_PEER_NA;
        slot.recv_window = &ctx.recv_window;
        slot.send_window = &ctx.send_window;
        slot.send_window_mutex = ctx.send_window_mutex;
        slot.session_id = &ctx.session_id;
        slot.session_ts = &ctx.session_ts;
        slot.dest_addr = ctx.dest_addr;
        slot.nack_dedup_buf = ctx.nack_dedup_buf;
        slot.nack_dedup_next = &ctx.nack_dedup_next;
        slot.peer_session_id = &ctx.peer_session_id;
        slot.peer_session_ts = &ctx.peer_session_ts;
        slot.peer_session_known = &ctx.peer_session_known;
        slot.reorder_pending = &ctx.reorder_pending;
        slot.reorder_nack_num = &ctx.reorder_nack_num;
        slot.reorder_deadline = &ctx.reorder_deadline;
        slot.pending_fin = &ctx.pending_fin;
        slot.fin_target_seq = &ctx.fin_target_seq;
        slot.frag_buf = ctx.frag_buf;
        slot.frag_buf_size = &ctx.frag_buf_size;
        slot.frag_count = &ctx.frag_count;
        slot.frag_compressed = &ctx.frag_compressed;
        slot.health_alive = &ctx.health_alive;
        slot.last_recv_at = &ctx.last_recv_at;
        slot.path_last_recv_at = ctx.path_last_recv_at;
        slot.path_ping_state = ctx.path_ping_state;
        slot.remote_path_ping_state = ctx.remote_path_ping_state;
        // [状態] - 1:1 双方向 UDP の未接続の受信状態 (経路 0 の自分と相手の受信状態は UNDEFINED) を用意する。

        ON_CALL(mock_porter, thread_recv_fin_pending_reached(_, _))
            .WillByDefault(
                Return(0)); // [状態] - thread_recv_fin_pending_reached() から 0 を返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(_, _))
            .WillByDefault(
                [this](thread_recv_slot *recv_slot, const potr_packet *elem)
                {
                    if (cplat_atomic_load_i32(recv_slot->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
                    {
                        return;
                    }
                    timeline.push_back(POTR_EVENT_DATA);
                    timeline_peers.push_back(recv_slot->peer_id);
                    delivered.assign(reinterpret_cast<const char *>(elem->payload), elem->payload_size);
                }); // [状態] - thread_recv_slot_deliver_payload_elem() が、製品と同じく未接続 (health_alive が 0) の DATA を破棄し、接続済みの DATA を配送として記録するように既定動作を設定する。
    }
    // [サブ手順終了]

    // [サブ手順 名前=threadRecvWindowConnectTest.TearDown]
    void TearDown() override
    {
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

    static void onRecvEvent(int64_t, potr_peer_id peer_id, potr_event event, const void *, size_t)
    {
        if (current_instance != nullptr)
        {
            current_instance->timeline.push_back(event);
            current_instance->timeline_peers.push_back(peer_id);
        }
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    thread_recv_slot slot = {};
    std::vector<potr_event> timeline;
    std::vector<potr_peer_id> timeline_peers;
    std::string delivered;
    static threadRecvWindowConnectTest *current_instance;
};

threadRecvWindowConnectTest *threadRecvWindowConnectTest::current_instance = nullptr;

// 1:1 双方向 UDP で、相手の PING を受信している経路に届いた DATA により相手の受信状態を NORMAL とみなし、
// CONNECTED と経路の CONNECTED を通知してから DATA を配送することの確認
// [サブ手順参照 名前=threadRecvWindowConnectTest.SetUp]
TEST_F(threadRecvWindowConnectTest, bidir_data_on_received_path_connects_before_delivery)
{
    // Arrange
    cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_NORMAL, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.remote_path_ping_state[0] = POTR_PING_STATE_UNDEFINED;
    // [状態] - 経路 0 の自分の受信状態を NORMAL、相手が通知した受信状態を UNDEFINED にする。
    const PackedDataFixture data = makePackedDataPacket(100U, "first");
    // [状態] - next_seq と同じ通番 100 の DATA を用意する。
    const std::vector<potr_event> expected_timeline = {POTR_EVENT_PATH_CONNECTED, POTR_EVENT_CONNECTED,
                                                       POTR_EVENT_DATA};

    // Pre-Assert
    // [Pre-Assert確認_正常系] - slot を指定した thread_recv_slot_deliver_payload_elem() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(&slot, _)).Times(1);

    // Act
    (void)thread_recv_window_accept_outer(&slot, &data.packet, 0); // [手順] - 経路 0 で受信した DATA を受け付ける。

    // Assert
    // [確認_正常系] - ctx.remote_path_ping_state[0] が POTR_PING_STATE_NORMAL であること。
    EXPECT_EQ(POTR_PING_STATE_NORMAL, ctx.remote_path_ping_state[0]);
    // [確認_正常系] - ctx.health_alive が 1 であること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(1, ctx.path_logical_alive[0]); // [確認_正常系] - ctx.path_logical_alive[0] が 1 であること。
    // [確認_正常系] - timeline が経路の CONNECTED、CONNECTED、DATA の順であること。(接続の通知が配送より先の確認)
    EXPECT_EQ(expected_timeline, timeline);
    // [確認_正常系] - timeline_peers のすべてが POTR_PEER_NA であること。
    EXPECT_THAT(timeline_peers, Each(POTR_PEER_NA));
    EXPECT_STREQ("first", delivered.c_str());  // [確認_正常系] - delivered.c_str() が "first" であること。
    EXPECT_EQ(101U, ctx.recv_window.base_seq); // [確認_正常系] - ctx.recv_window.base_seq が 101U であること。
    // [確認_正常系] - ctx.path_last_recv_at[0] が未設定であること。(双方向 UDP の DATA が経路の生存を更新しないことの確認)
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&ctx.path_last_recv_at[0]));
}
// [サブ手順参照 名前=threadRecvWindowConnectTest.TearDown]

// N:1 双方向 UDP のピアで、相手の PING を受信している経路に届いた DATA により相手の受信状態を NORMAL とみなし、
// ピアの CONNECTED と経路の CONNECTED を通知してから DATA を配送することの確認
// [サブ手順参照 名前=threadRecvWindowConnectTest.SetUp]
TEST_F(threadRecvWindowConnectTest, n1_peer_data_on_received_path_connects_before_delivery)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    peer.peer_id = 3U;
    peer.active = 1;
    slot.peer = &peer;
    slot.peer_id = peer.peer_id;
    slot.health_alive = &peer.health_alive;
    slot.path_ping_state = peer.path_ping_state;
    slot.remote_path_ping_state = peer.remote_path_ping_state;
    // [状態] - N:1 双方向 UDP の未接続のピア (ピア ID 3) を受信状態ビューに割り当てる。
    cplat_atomic_store_u8(&peer.path_ping_state[0], POTR_PING_STATE_NORMAL, CPLAT_MEMORY_ORDER_RELAXED);
    peer.remote_path_ping_state[0] = POTR_PING_STATE_UNDEFINED;
    // [状態] - ピアの経路 0 の自分の受信状態を NORMAL、相手が通知した受信状態を UNDEFINED にする。
    const PackedDataFixture data = makePackedDataPacket(100U, "first");
    // [状態] - next_seq と同じ通番 100 の DATA を用意する。
    const std::vector<potr_event> expected_timeline = {POTR_EVENT_PATH_CONNECTED, POTR_EVENT_CONNECTED,
                                                       POTR_EVENT_DATA};

    // Pre-Assert
    // [Pre-Assert確認_正常系] - slot を指定した thread_recv_slot_deliver_payload_elem() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(&slot, _)).Times(1);

    // Act
    // [手順] - ピアの経路 0 で受信した DATA を受け付ける。
    (void)thread_recv_window_accept_outer(&slot, &data.packet, 0);

    // Assert
    // [確認_正常系] - peer.remote_path_ping_state[0] が POTR_PING_STATE_NORMAL であること。
    EXPECT_EQ(POTR_PING_STATE_NORMAL, peer.remote_path_ping_state[0]);
    // [確認_正常系] - peer.health_alive が 1 であること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&peer.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(1, peer.path_logical_alive[0]); // [確認_正常系] - peer.path_logical_alive[0] が 1 であること。
    // [確認_正常系] - ctx.health_alive が 0 であること。(サービス全体の状態を変更しないことの確認)
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    // [確認_正常系] - timeline が経路の CONNECTED、CONNECTED、DATA の順であること。(接続の通知が配送より先の確認)
    EXPECT_EQ(expected_timeline, timeline);
    // [確認_正常系] - timeline_peers のすべてがピア ID 3 であること。
    EXPECT_THAT(timeline_peers, Each(3U));
    EXPECT_STREQ("first", delivered.c_str()); // [確認_正常系] - delivered.c_str() が "first" であること。
}
// [サブ手順参照 名前=threadRecvWindowConnectTest.TearDown]

// 相手が受信できていないと通知している経路 (ABNORMAL) に届いた DATA では、状態を変えず、DATA を破棄することの確認
// [サブ手順参照 名前=threadRecvWindowConnectTest.SetUp]
TEST_F(threadRecvWindowConnectTest, bidir_data_with_remote_abnormal_keeps_state_and_drops)
{
    // Arrange
    cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_NORMAL, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.remote_path_ping_state[0] = POTR_PING_STATE_ABNORMAL;
    // [状態] - 経路 0 の自分の受信状態を NORMAL、相手が通知した受信状態を ABNORMAL にする。
    const PackedDataFixture data = makePackedDataPacket(100U, "first");
    // [状態] - next_seq と同じ通番 100 の DATA を用意する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - slot を指定した thread_recv_slot_deliver_payload_elem() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(&slot, _)).Times(1);

    // Act
    (void)thread_recv_window_accept_outer(&slot, &data.packet, 0); // [手順] - 経路 0 で受信した DATA を受け付ける。

    // Assert
    // [確認_異常系] - ctx.remote_path_ping_state[0] が POTR_PING_STATE_ABNORMAL であること。(維持の確認)
    EXPECT_EQ(POTR_PING_STATE_ABNORMAL, ctx.remote_path_ping_state[0]);
    // [確認_異常系] - ctx.health_alive が 0 であること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(0, ctx.path_logical_alive[0]); // [確認_異常系] - ctx.path_logical_alive[0] が 0 であること。
    // [確認_異常系] - timeline.empty() の戻り値が true であること。(接続の通知がなく、DATA を破棄したことの確認)
    EXPECT_TRUE(timeline.empty());
}
// [サブ手順参照 名前=threadRecvWindowConnectTest.TearDown]

// 自分が相手の PING を受信していない経路 (UNDEFINED) に届いた DATA では、状態を変えず、DATA を破棄することの確認
// [サブ手順参照 名前=threadRecvWindowConnectTest.SetUp]
TEST_F(threadRecvWindowConnectTest, bidir_data_without_own_reception_keeps_state_and_drops)
{
    // Arrange
    cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_UNDEFINED, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.remote_path_ping_state[0] = POTR_PING_STATE_UNDEFINED;
    // [状態] - 経路 0 の自分の受信状態と、相手が通知した受信状態を UNDEFINED にする。
    const PackedDataFixture data = makePackedDataPacket(100U, "first");
    // [状態] - next_seq と同じ通番 100 の DATA を用意する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - slot を指定した thread_recv_slot_deliver_payload_elem() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(&slot, _)).Times(1);

    // Act
    (void)thread_recv_window_accept_outer(&slot, &data.packet, 0); // [手順] - 経路 0 で受信した DATA を受け付ける。

    // Assert
    // [確認_異常系] - ctx.path_ping_state[0] が POTR_PING_STATE_UNDEFINED であること。(維持の確認)
    EXPECT_EQ(POTR_PING_STATE_UNDEFINED, cplat_atomic_load_u8(&ctx.path_ping_state[0], CPLAT_MEMORY_ORDER_RELAXED));
    // [確認_異常系] - ctx.remote_path_ping_state[0] が POTR_PING_STATE_UNDEFINED であること。(維持の確認)
    EXPECT_EQ(POTR_PING_STATE_UNDEFINED, ctx.remote_path_ping_state[0]);
    // [確認_異常系] - ctx.health_alive が 0 であること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    // [確認_異常系] - timeline.empty() の戻り値が true であること。(接続の通知がなく、DATA を破棄したことの確認)
    EXPECT_TRUE(timeline.empty());
}
// [サブ手順参照 名前=threadRecvWindowConnectTest.TearDown]

// すでに接続済みの経路に届いた DATA では、接続を重ねて通知せず、DATA を配送することの確認
// [サブ手順参照 名前=threadRecvWindowConnectTest.SetUp]
TEST_F(threadRecvWindowConnectTest, bidir_data_when_connected_delivers_without_connect_notice)
{
    // Arrange
    cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_NORMAL, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.remote_path_ping_state[0] = POTR_PING_STATE_NORMAL;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.path_logical_alive[0] = 1;
    // [状態] - 経路 0 の自分と相手の受信状態を NORMAL にし、サービスと経路 0 を接続済みにする。
    const PackedDataFixture data = makePackedDataPacket(100U, "next");
    // [状態] - next_seq と同じ通番 100 の DATA を用意する。
    const std::vector<potr_event> expected_timeline = {POTR_EVENT_DATA};

    // Pre-Assert
    // [Pre-Assert確認_正常系] - slot を指定した thread_recv_slot_deliver_payload_elem() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(&slot, _)).Times(1);

    // Act
    (void)thread_recv_window_accept_outer(&slot, &data.packet, 0); // [手順] - 経路 0 で受信した DATA を受け付ける。

    // Assert
    // [確認_正常系] - ctx.remote_path_ping_state[0] が POTR_PING_STATE_NORMAL であること。
    EXPECT_EQ(POTR_PING_STATE_NORMAL, ctx.remote_path_ping_state[0]);
    // [確認_正常系] - ctx.health_alive が 1 であること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    // [確認_正常系] - timeline が DATA だけであること。(接続の通知が重ならないことの確認)
    EXPECT_EQ(expected_timeline, timeline);
    EXPECT_STREQ("next", delivered.c_str()); // [確認_正常系] - delivered.c_str() が "next" であること。
}
// [サブ手順参照 名前=threadRecvWindowConnectTest.TearDown]

// 片方向の通信種別 (type 4) では、従来どおり DATA で経路の生存を更新し、相手の受信状態を変えないことの確認
// [サブ手順参照 名前=threadRecvWindowConnectTest.SetUp]
TEST_F(threadRecvWindowConnectTest, oneway_data_updates_path_health_as_before)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST;
    cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_UNDEFINED, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.remote_path_ping_state[0] = POTR_PING_STATE_UNDEFINED;
    // [状態] - 片方向 UDP (type 4) の未接続の状態で、経路 0 の受信状態を UNDEFINED にする。
    const PackedDataFixture data = makePackedDataPacket(100U, "oneway");
    // [状態] - next_seq と同じ通番 100 の DATA を用意する。
    const std::vector<potr_event> expected_timeline = {POTR_EVENT_PATH_CONNECTED, POTR_EVENT_CONNECTED,
                                                       POTR_EVENT_DATA};

    // Pre-Assert
    // [Pre-Assert確認_正常系] - slot を指定した thread_recv_slot_deliver_payload_elem() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(&slot, _)).Times(1);

    // Act
    (void)thread_recv_window_accept_outer(&slot, &data.packet, 0); // [手順] - 経路 0 で受信した DATA を受け付ける。

    // Assert
    // [確認_正常系] - ctx.path_ping_state[0] が POTR_PING_STATE_NORMAL であること。(DATA による経路の生存の更新の確認)
    EXPECT_EQ(POTR_PING_STATE_NORMAL, cplat_atomic_load_u8(&ctx.path_ping_state[0], CPLAT_MEMORY_ORDER_RELAXED));
    // [確認_正常系] - ctx.path_last_recv_at[0] が設定済みであること。(DATA による受信時刻の更新の確認)
    EXPECT_TRUE(potr_internal_optional_monotonic_time_is_set(&ctx.path_last_recv_at[0]));
    // [確認_正常系] - ctx.remote_path_ping_state[0] が POTR_PING_STATE_UNDEFINED であること。(変更しないことの確認)
    EXPECT_EQ(POTR_PING_STATE_UNDEFINED, ctx.remote_path_ping_state[0]);
    // [確認_正常系] - timeline が経路の CONNECTED、CONNECTED、DATA の順であること。
    EXPECT_EQ(expected_timeline, timeline);
    EXPECT_STREQ("oneway", delivered.c_str()); // [確認_正常系] - delivered.c_str() が "oneway" であること。
}
// [サブ手順参照 名前=threadRecvWindowConnectTest.TearDown]
