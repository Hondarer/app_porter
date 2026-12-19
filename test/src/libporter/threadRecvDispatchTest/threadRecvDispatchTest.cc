#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/utc_time.h>
#include <cplat/crt/stdlib.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet_seal.h>
#include "thread_recv_dispatch.h"
#include <array>
#include <cstring>
#include <set>
#include <vector>

using namespace testing;

// 相乗りの受理が、採用している相手のセッションの DATA だけを対象にし、旧セッションの DATA を無視することの確認
TEST(threadRecvDispatchTest, piggyback_dispatch_accepts_only_adopted_session_data)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    cplat_ipv4_endpoint sender = {};
    potr_packet stale_pkt = {};
    potr_packet adopted_pkt = {};
    uint8_t payload[8] = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.global.window_size = 16U;
    ctx.global.max_payload = 128U;
    ctx.peer_session_known = 1;
    ctx.peer_session_id = 200U;
    ctx.peer_session_ts.tv_sec = 500;
    ctx.peer_session_ts.tv_nsec = 100;
    // [状態確認] - 採用中のセッション (ts=500.100, id=200) と受信ウィンドウを用意できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, 0U, 16U, 128U));
    slot.ctx = &ctx;
    slot.peer = nullptr;
    slot.peer_id = POTR_PEER_NA;
    slot.peer_session_known = &ctx.peer_session_known;
    slot.peer_session_id = &ctx.peer_session_id;
    slot.peer_session_ts = &ctx.peer_session_ts;
    slot.recv_window = &ctx.recv_window;
    slot.dest_addr = ctx.dest_addr;
    slot.reorder_pending = &ctx.reorder_pending;
    slot.reorder_nack_num = &ctx.reorder_nack_num;
    slot.reorder_deadline = &ctx.reorder_deadline;
    slot.pending_fin = &ctx.pending_fin;
    slot.fin_target_seq = &ctx.fin_target_seq;
    slot.frag_buf = ctx.frag_buf;
    slot.frag_buf_size = &ctx.frag_buf_size;
    slot.frag_count = &ctx.frag_count;
    slot.frag_compressed = &ctx.frag_compressed;
    slot.path_ping_state = ctx.path_ping_state;
    slot.remote_path_ping_state = ctx.remote_path_ping_state;
    slot.last_recv_at = &ctx.last_recv_at;
    slot.path_last_recv_at = ctx.path_last_recv_at;
    stale_pkt.flags = (uint16_t)(POTR_FLAG_DATA | POTR_FLAG_SEND_LIMIT);
    stale_pkt.session_tv_sec = 400;
    stale_pkt.session_tv_nsec = 0;
    stale_pkt.session_id = 100U;
    stale_pkt.seq_num = 0U;
    stale_pkt.ack_num = 999U;
    stale_pkt.payload = payload;
    stale_pkt.payload_size = (uint16_t)sizeof(payload);
    adopted_pkt = stale_pkt;
    adopted_pkt.session_tv_sec = 500;
    adopted_pkt.session_tv_nsec = 100;
    adopted_pkt.session_id = 200U;
    adopted_pkt.ack_num = 77U;
    // [状態] - 旧セッションの DATA (ack_num=999) と採用中セッションの DATA (ack_num=77) を用意する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 旧セッションの DATA では相乗り受理処理を呼び出さないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &stale_pkt)).Times(0);
    // [Pre-Assert確認_正常系] - 採用中セッションの DATA だけで相乗り受理処理を呼び出すこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &adopted_pkt)).Times(1);
    // Act
    int ret_stale = thread_recv_dispatch_packet(&slot, &stale_pkt, 0, &sender);
    int ret_adopted = thread_recv_dispatch_packet(&slot, &adopted_pkt, 0, &sender);
    // [手順] - 旧セッションと採用中セッションの相乗り DATA を順に振り分ける。
    // Assert
    EXPECT_EQ(0, ret_stale);   // [確認_正常系] - 旧セッションの DATA の振り分けが正常終了すること。
    EXPECT_EQ(0, ret_adopted); // [確認_正常系] - 採用中セッションの DATA の振り分けが正常終了すること。
    // Cleanup
    potr_internal_window_dispose(&ctx.recv_window);
}

// 新しい通信として採用した相手から DATA より先に PING を受理した時点で、最初の送出上限通知処理を呼び出すことの確認
TEST(threadRecvDispatchTest, ping_adoption_triggers_initial_flow_control_notification)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    cplat_ipv4_endpoint sender = {};
    potr_packet ping_pkt = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.global.window_size = 64U;
    ctx.global.max_payload = 128U;
    ctx.peer_session_known = 0;
    // [状態確認] - 未採用状態 (peer_session_known=0) と受信ウィンドウを用意できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, 0U, 64U, 128U));
    slot.ctx = &ctx;
    slot.peer = nullptr;
    slot.peer_id = POTR_PEER_NA;
    slot.peer_session_known = &ctx.peer_session_known;
    slot.peer_session_id = &ctx.peer_session_id;
    slot.peer_session_ts = &ctx.peer_session_ts;
    slot.recv_window = &ctx.recv_window;
    slot.dest_addr = ctx.dest_addr;
    slot.reorder_pending = &ctx.reorder_pending;
    slot.reorder_nack_num = &ctx.reorder_nack_num;
    slot.reorder_deadline = &ctx.reorder_deadline;
    slot.pending_fin = &ctx.pending_fin;
    slot.fin_target_seq = &ctx.fin_target_seq;
    slot.frag_buf = ctx.frag_buf;
    slot.frag_buf_size = &ctx.frag_buf_size;
    slot.frag_count = &ctx.frag_count;
    slot.frag_compressed = &ctx.frag_compressed;
    slot.path_ping_state = ctx.path_ping_state;
    slot.remote_path_ping_state = ctx.remote_path_ping_state;
    slot.last_recv_at = &ctx.last_recv_at;
    slot.path_last_recv_at = ctx.path_last_recv_at;
    // [状態] - 未採用の相手 (ts=600.200, id=300) から DATA より先に届く PING パケットを用意する。
    ping_pkt.flags = POTR_FLAG_PING;
    ping_pkt.session_tv_sec = 600;
    ping_pkt.session_tv_nsec = 200;
    ping_pkt.session_id = 300U;
    ping_pkt.seq_num = 0U;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 10;
                out->tv_nsec = 20;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力に 10 秒 20 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_refused(_, _, _, _))
        .WillByDefault(
            Return(0)); // [状態] - potr_internal_flow_control_refused() から 0 を返すように既定動作を設定する。
    // Pre-Assert
    EXPECT_CALL(mock_porter,
                potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, 300U, &ctx.peer_session_ts, 0U, 0, 0U))
        .Times(2); // [Pre-Assert確認_正常系] - 2 回の PING で data_packet=0 の送出上限通知処理を行うこと。
    // Act
    int actual_ret = thread_recv_dispatch_packet(&slot, &ping_pkt, 0, &sender);
    // [手順] - DATA より先に PING を受信ディスパッチへ渡す。
    // Assert
    EXPECT_EQ(1, actual_ret);             // [確認_正常系] - PING で経路状態が変わったことを返す。
    EXPECT_EQ(1, ctx.peer_session_known); // [確認_正常系] - 新しい相手のセッションが採用されること。
    EXPECT_EQ(300U, ctx.peer_session_id); // [確認_正常系] - 採用したセッション識別子が 300 であること。
    // [確認_正常系] - PING 受信で path_ping_state[0] が NORMAL になること。
    EXPECT_EQ(POTR_PING_STATE_NORMAL, cplat_atomic_load_u8(&ctx.path_ping_state[0], CPLAT_MEMORY_ORDER_RELAXED));
    // Arrange_2
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(Return(
            CPLAT_ERR_UNKNOWN)); // [状態] - cplat_monotonic_time_now() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    // Act_2
    const int fatal_ret = thread_recv_dispatch_packet(&slot, &ping_pkt, 0, &sender);
    // [手順] - 単調時計の失敗を発生させて、致命的エラー後に同じ PING を振り分ける。
    // Assert_2
    EXPECT_EQ(0, fatal_ret); // [確認_異常系] - 致命的な PING 処理失敗を真偽値の 0 として返す。
    // [確認_異常系] - 致命的な失敗を ctx.fatal_error へ設定する。
    EXPECT_EQ(POTR_ERR_IO, cplat_atomic_load_i32(&ctx.fatal_error, CPLAT_MEMORY_ORDER_RELAXED));
    // Cleanup
    potr_internal_window_dispose(&ctx.recv_window);
}

// 双方向 UDP の起床ヘルパーが両通信種別だけを対象にすることの確認
TEST(threadRecvDispatchTest, udp_interrupt_ping_wake_targets_both_bidirectional_types)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    // [状態] - 通知用のロックを ctx.health_mutex[0] へ作成する。
    // [状態確認] - delegate_real_cplat_local_lock_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.health_mutex[0]));
    // [状態] - 起床用の条件変数を ctx.health_wakeup[0] へ作成する。
    // [状態確認] - delegate_real_cplat_condvar_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_condvar_create(&ctx.health_wakeup[0]));
    cplat_atomic_store_i32(&ctx.health_running[0], 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - UDP 双方向 2 種別だけで health thread の条件変数へ通知すること。
    EXPECT_CALL(mock_cplat, cplat_condvar_signal(ctx.health_wakeup[0])).Times(2);
    // Act
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    thread_recv_wake_udp_interrupt_ping(&ctx, 1);
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    thread_recv_wake_udp_interrupt_ping(&ctx, 1);
    ctx.service.type = POTR_TYPE_UNICAST;
    thread_recv_wake_udp_interrupt_ping(&ctx, 1);
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    thread_recv_wake_udp_interrupt_ping(&ctx, 1);
    thread_recv_wake_udp_interrupt_ping(&ctx, 0);
    // [手順] - 対象の 2 種別、対象外の種別、状態変化なしでヘルパーを呼ぶ。
    // Assert
    SUCCEED();
    delegate_real_cplat_condvar_dispose(ctx.health_wakeup[0]);
    delegate_real_cplat_local_lock_dispose(ctx.health_mutex[0]);
}
