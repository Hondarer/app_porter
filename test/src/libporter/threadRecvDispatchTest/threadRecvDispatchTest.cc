#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter_test_owned_lock.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/utc_time.h>
#include <cplat/crt/stdlib.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet_seal.h>
#include "thread_recv_dispatch.h"
#include "thread_recv_window.h"
#include <cplat/compress/compress.h>
#include <porter/potr_notify.h>
#include <porter/potr_path_event.h>
#include <string>
#include <array>
#include <cstring>
#include <ostream>
#include <set>
#include <tuple>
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
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    potr_packet stale_pkt = {};
    potr_packet adopted_pkt = {};
    uint8_t payload[8] = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.global.window_size = 16U;
    ctx.global.max_payload = 128U;
    ctx.recv_payload_capacity = 128U;
    ctx.peer_session_known = 1;
    ctx.peer_session_id = 200U;
    ctx.peer_session_ts.tv_sec = 500;
    ctx.peer_session_ts.tv_nsec = 100;

    // [状態確認] - 採用中のセッション (ts=500.100, id=200) と受信ウィンドウを用意できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, 0U, 16U, 128U));

    // [状態] - 旧セッションの DATA (ack_num=999) と採用中セッションの DATA (ack_num=77) を用意する。
    thread_recv_slot_init_ctx(&slot, &ctx);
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

    // Pre-Assert
    InSequence order;

    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、&stale_pkt、&sender、POTR_TRACE_DISCARD_SESSION を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &stale_pkt, &sender,
                                                                   POTR_TRACE_DISCARD_SESSION))
        .Times(1);

    // [Pre-Assert確認_正常系] - &ctx、nullptr、&stale_pkt を指定した potr_internal_flow_control_on_peer_packet() の呼び出しがないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &stale_pkt)).Times(0);

    // [Pre-Assert確認_正常系] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、&adopted_pkt、&sender、POTR_TRACE_RESULT_OK を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &adopted_pkt, &sender,
                                                                   POTR_TRACE_RESULT_OK))
        .Times(1);

    // [Pre-Assert確認_正常系] - potr_internal_flow_control_on_peer_packet() が &ctx、nullptr、&adopted_pkt を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &adopted_pkt)).Times(1);

    // Act
    // [手順] - 旧セッションと採用中セッションの相乗り DATA を順に振り分ける。
    int ret_stale = thread_recv_dispatch_packet(&slot, &stale_pkt, 0, &sender, wire, sizeof(wire));
    int ret_adopted = thread_recv_dispatch_packet(&slot, &adopted_pkt, 0, &sender, wire, sizeof(wire));

    // Assert
    EXPECT_EQ(0, ret_stale); // [確認_正常系] - 旧 DATA の thread_recv_dispatch_packet() の戻り値が 0 であること。

    // [確認_正常系] - 採用中の DATA の thread_recv_dispatch_packet() の戻り値が 0 であること。
    EXPECT_EQ(0, ret_adopted);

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

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    thread_recv_slot slot = {};
    cplat_ipv4_endpoint sender = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    potr_packet ping_pkt = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.global.window_size = 64U;
    ctx.global.max_payload = 128U;
    ctx.recv_payload_capacity = 128U;
    ctx.peer_session_known = 0;

    // [状態確認] - 未採用状態 (peer_session_known=0) と受信ウィンドウを用意できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, 0U, 64U, 128U));
    thread_recv_slot_init_ctx(&slot, &ctx);

    // [状態] - 未採用の相手 (ts=600.200, id=300) から DATA より先に届く PING パケットを用意する。
    ping_pkt.flags = POTR_FLAG_PING;
    ping_pkt.session_tv_sec = 600;
    ping_pkt.session_tv_nsec = 200;
    ping_pkt.session_id = 300U;
    ping_pkt.seq_num = 0U;
    ping_pkt.ack_num = 256U; // [状態] - 相手の window_size を 256 とする。

    // [状態] - cplat_monotonic_time_now() から、出力に 10 秒 20 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                out->tv_sec = 10;
                out->tv_nsec = 20;
                return CPLAT_OK;
            });

    // [状態] - potr_internal_flow_control_refused() から 0 を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_refused(_, _, _, _)).WillByDefault(Return(0));

    // Pre-Assert
    InSequence order;

    for (int i = 0; i < 2; ++i)
    {
        // [Pre-Assert確認_正常系 回数=2] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、&ping_pkt、&sender、POTR_TRACE_RESULT_OK を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &ping_pkt, &sender,
                                                                       POTR_TRACE_RESULT_OK))
            .Times(1);

        // [Pre-Assert確認_正常系 回数=2] - potr_internal_flow_control_on_received() が &ctx、POTR_PEER_NA、300U、&ctx.peer_session_ts、0U、0、0U を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter,
                    potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, 300U, &ctx.peer_session_ts, 0U, 0, 0U))
            .Times(1);
    }

    // Act
    // [手順] - DATA より先に PING を受信ディスパッチへ渡す。
    int actual_ret = thread_recv_dispatch_packet(&slot, &ping_pkt, 0, &sender, wire, sizeof(wire));

    // Assert
    EXPECT_EQ(1, actual_ret); // [確認_正常系] - 初回の thread_recv_dispatch_packet() の戻り値が 1 であること。
    EXPECT_EQ(1, ctx.peer_session_known); // [確認_正常系] - ctx.peer_session_known が 1 であること。
    EXPECT_EQ(300U, ctx.peer_session_id); // [確認_正常系] - ctx.peer_session_id が 300U であること。

    // [確認_正常系] - path_ping_state[0] を読み取った cplat_atomic_load_u8() の戻り値が POTR_PING_STATE_NORMAL であること。
    EXPECT_EQ(POTR_PING_STATE_NORMAL, cplat_atomic_load_u8(&ctx.path_ping_state[0], CPLAT_MEMORY_ORDER_RELAXED));

    // Arrange_2
    // [状態] - cplat_monotonic_time_now() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_)).WillByDefault(Return(CPLAT_ERR_UNKNOWN));

    // Act_2
    // [手順] - 単調時計の失敗を発生させて、致命的エラー後に同じ PING を振り分ける。
    const int fatal_ret = thread_recv_dispatch_packet(&slot, &ping_pkt, 0, &sender, wire, sizeof(wire));

    // Assert_2
    EXPECT_EQ(0, fatal_ret); // [確認_異常系] - 時計取得失敗時の thread_recv_dispatch_packet() の戻り値が 0 であること。

    // [確認_異常系] - ctx.fatal_error を読み取った cplat_atomic_load_i32() の戻り値が POTR_ERR_IO であること。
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

    // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());

    // Pre-Assert
    // [Pre-Assert確認_正常系] - UDP 双方向 2 種別だけで health thread の条件変数へ通知すること。
    EXPECT_CALL(mock_cplat, cplat_condvar_signal(ctx.health_wakeup[0])).Times(2);

    // Act
    // [手順] - 対象の 2 種別、対象外の種別、状態変化なしでヘルパーを呼ぶ。
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    thread_recv_wake_udp_interrupt_ping(&ctx, 1);
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    thread_recv_wake_udp_interrupt_ping(&ctx, 1);
    ctx.service.type = POTR_TYPE_UNICAST;
    thread_recv_wake_udp_interrupt_ping(&ctx, 1);
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    thread_recv_wake_udp_interrupt_ping(&ctx, 1);
    thread_recv_wake_udp_interrupt_ping(&ctx, 0);

    // Assert
    SUCCEED();
    delegate_real_cplat_condvar_dispose(ctx.health_wakeup[0]);
    delegate_real_cplat_local_lock_dispose(ctx.health_mutex[0]);
}

// 旧 PING と旧 FIN はセッション破棄、受け入れを拒否している相手の DATA と PING は拒否として記録し、解除の後は採用判定に進むことの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(threadRecvDispatchTest, stale_ping_and_fin_and_refused_data)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    ctx.peer_session_known = 1;
    ctx.peer_session_id = 2U;
    thread_recv_slot slot = {};
    thread_recv_slot_init_ctx(&slot, &ctx);
    cplat_ipv4_endpoint sender = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    potr_packet ping = {};
    ping.flags = POTR_FLAG_PING;
    ping.session_id = 1U;
    ping.ack_num = 256U; // [状態] - DATA と PING に載せる、相手の window_size を 256 とする。
    potr_packet fin = ping;
    fin.flags = POTR_FLAG_FIN;
    potr_packet data = ping;
    data.flags = POTR_FLAG_DATA;
    data.session_id = 3U;
    potr_packet refused_ping = data;
    refused_ping.flags = POTR_FLAG_PING;
    int refused = 1;

    // [状態] - 既知の ID は 2 とし、ID 3 の DATA と PING を、refused が 1 の間は流量制御で事前に拒否する。
    ON_CALL(mock_porter, potr_internal_flow_control_refused(&ctx, _, 3U, _))
        .WillByDefault([&refused](auto...) { return refused; });

    // Pre-Assert
    // [Pre-Assert確認_異常系] - thread_recv_fin_on_packet() が呼び出されないこと。
    EXPECT_CALL(mock_porter, thread_recv_fin_on_packet(_, _, _)).Times(0);
    InSequence order;

    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、&ping、&sender、POTR_TRACE_DISCARD_SESSION を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &ping, &sender,
                                                                   POTR_TRACE_DISCARD_SESSION))
        .Times(1);

    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、&fin、&sender、POTR_TRACE_DISCARD_SESSION を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &fin, &sender,
                                                                   POTR_TRACE_DISCARD_SESSION))
        .Times(1);

    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、&data、&sender、POTR_TRACE_DISCARD_REFUSED を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &data, &sender,
                                                                   POTR_TRACE_DISCARD_REFUSED))
        .Times(1);

    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、&refused_ping、&sender、POTR_TRACE_DISCARD_REFUSED を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &refused_ping, &sender,
                                                                   POTR_TRACE_DISCARD_REFUSED))
        .Times(1);

    // [Pre-Assert確認_正常系] - 拒否の解除の後に、potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、&refused_ping、&sender、POTR_TRACE_RESULT_OK を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &refused_ping, &sender,
                                                                   POTR_TRACE_RESULT_OK))
        .Times(1);

    // Act
    // [手順] - 旧 PING、旧 FIN、事前に拒否する DATA と PING を順に振り分ける。
    const int ping_change = thread_recv_dispatch_packet(&slot, &ping, 0, &sender, wire, sizeof(wire));
    const int fin_change = thread_recv_dispatch_packet(&slot, &fin, 0, &sender, wire, sizeof(wire));
    const int data_change = thread_recv_dispatch_packet(&slot, &data, 0, &sender, wire, sizeof(wire));
    const int refused_ping_change = thread_recv_dispatch_packet(&slot, &refused_ping, 0, &sender, wire, sizeof(wire));
    const uint32_t session_while_refused = ctx.peer_session_id;
    refused = 0;

    // [手順] - 拒否を解除し、同じ PING を振り分ける。
    (void)thread_recv_dispatch_packet(&slot, &refused_ping, 0, &sender, wire, sizeof(wire));

    // Assert
    EXPECT_EQ(0, ping_change); // [確認_異常系] - 旧 PING の thread_recv_dispatch_packet() の戻り値が 0 であること。
    EXPECT_EQ(0, fin_change);  // [確認_異常系] - 旧 FIN の thread_recv_dispatch_packet() の戻り値が 0 であること。

    // [確認_異常系] - 拒否した DATA の thread_recv_dispatch_packet() の戻り値が 0 であること。
    EXPECT_EQ(0, data_change);

    // [確認_異常系] - 拒否した PING の thread_recv_dispatch_packet() の戻り値が 0 であること。
    EXPECT_EQ(0, refused_ping_change);

    // [確認_正常系] - 拒否している間は、セッションが 2 のまま替わらないこと。
    EXPECT_EQ(2U, session_while_refused);
    EXPECT_EQ(3U, ctx.peer_session_id); // [確認_正常系] - 解除の後は、セッション 3 を採用すること。
}

namespace
{
/** フロー制御パケットを受けたときに、記録する結果と、処理へ渡すかどうかの条件です。 */
struct FlowControlRecordCase
{
    const char *name;
    int64_t tv_sec;
    int32_t tv_nsec;
    uint32_t session_id;
    int known;           // 相手のセッションを追跡中か
    int expected_result; // 記録する結果
    int expected_calls;  // フロー制御の処理を呼び出す回数
    uint8_t reasons;
    uint8_t padding[3]; // 構造体の末尾を 8 バイト境界にそろえるためのパディング
};
} // namespace

// フロー制御パケットを、形式、セッションの順に調べて、当てはまった理由を 1 件だけ記録し、追跡中のセッションからの、形式の正しいパケットだけを処理へ渡すことの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(threadRecvDispatchTest, flow_control_records_format_and_session_result)
{
    // Arrange
    // [状態] - 追跡中のセッションを (500 秒 100 ナノ秒、識別子 200) とし、一致する場合、一致しない場合、未知の場合と、形式が不正な場合の 7 条件を用意する。
    const uint8_t valid = static_cast<uint8_t>(POTR_FLOW_CONTROL_REASON_CAPACITY);
    const FlowControlRecordCase cases[] = {
        {"adopted", 500, 100, 200U, 1, POTR_TRACE_RESULT_OK, 1, valid, {}},
        {"different_id", 500, 100, 201U, 1, POTR_TRACE_DISCARD_SESSION, 0, valid, {}},
        {"different_sec", 499, 100, 200U, 1, POTR_TRACE_DISCARD_SESSION, 0, valid, {}},
        {"different_nsec", 500, 101, 200U, 1, POTR_TRACE_DISCARD_SESSION, 0, valid, {}},
        {"unknown_session", 500, 100, 200U, 0, POTR_TRACE_DISCARD_SESSION, 0, valid, {}},
        {"malformed", 500, 100, 200U, 1, POTR_TRACE_DISCARD_MALFORMED, 0, 0U, {}},
        {"malformed_of_different_session", 500, 100, 201U, 1, POTR_TRACE_DISCARD_MALFORMED, 0, 0U, {}},
    };
    for (const auto &item : cases)
    {
        SCOPED_TRACE(item.name);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.role = POTR_ROLE_SENDER;
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
        ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
        ctx.peer_session_known = item.known;
        ctx.peer_session_id = 200U;
        ctx.peer_session_ts.tv_sec = 500;
        ctx.peer_session_ts.tv_nsec = 100;
        thread_recv_slot slot = {};
        thread_recv_slot_init_ctx(&slot, &ctx);
        cplat_ipv4_endpoint sender = {};
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_SUPPRESS)};
        potr_packet pkt = {};
        payload[POTR_FLOW_CTRL_OFF_REASONS] = item.reasons;
        pkt.flags = POTR_FLAG_FLOW_CONTROL;
        pkt.session_tv_sec = item.tv_sec;
        pkt.session_tv_nsec = item.tv_nsec;
        pkt.session_id = item.session_id;
        pkt.payload = payload;
        pkt.payload_size = static_cast<uint16_t>(POTR_FLOW_CONTROL_PAYLOAD_SIZE);

        // Pre-Assert
        // [Pre-Assert確認_正常系 回数=7] - potr_internal_trace_point_record_recv() が、条件ごとの expected_result を指定して 1 回だけ呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &pkt, &sender,
                                                                       item.expected_result))
            .Times(1);

        // [Pre-Assert確認_正常系 回数=7] - potr_internal_flow_control_on_peer_packet() が expected_calls 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &pkt))
            .Times(item.expected_calls);

        // [Pre-Assert確認_正常系 回数=7] - potr_internal_flow_control_on_packet() が expected_calls 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_flow_control_on_packet(&ctx, nullptr, &pkt)).Times(item.expected_calls);

        // Act
        // [手順] - サービス用のスロットへパケットを振り分ける。
        const int changed = thread_recv_dispatch_packet(&slot, &pkt, 0, &sender, wire, sizeof(wire));

        // Assert
        // [確認_正常系 回数=7] - thread_recv_dispatch_packet() の戻り値が 0 であること。
        EXPECT_EQ(0, changed);
    }
}

namespace
{
/** 形式の正しいフロー制御パケットを、状態ごとに作ります。戻り値の payload は、同じ状態の間は変わりません。 */
struct FlowControlPayloads
{
    static const size_t kCount = 5U;
    uint8_t bytes[kCount][POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_SIZE] = {
        {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_SUPPRESS), 0U, 0U, 0U, 1U,
         static_cast<uint8_t>(POTR_FLOW_CONTROL_REASON_CAPACITY)},
        {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_RESUME), 0U, 0U, 0U, 1U, 0U},
        {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_QUERY), 1U},
        {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_QUERY)},
        {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_UNLIMITED), 0U, 0U, 0U, 0U},
    };
    uint16_t sizes[kCount] = {static_cast<uint16_t>(POTR_FLOW_CONTROL_PAYLOAD_SIZE),
                              static_cast<uint16_t>(POTR_FLOW_CONTROL_PAYLOAD_SIZE),
                              static_cast<uint16_t>(POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_SIZE),
                              static_cast<uint16_t>(POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE),
                              static_cast<uint16_t>(POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE)};
    uint32_t ack_nums[kCount] = {0U, 0U, 256U, 256U, 0U}; /* 問い合わせだけが、相手の window_size を載せる */
};

/** 通信種別と役割ごとに、受け取る状態です。received の並びは、抑制の要求、解除、受信者を載せた問い合わせ、受信者を載せない問い合わせ、上限なしです。 */
struct FlowControlRoleCase
{
    potr_type type;
    potr_role role;
    int received[FlowControlPayloads::kCount];
    int multi_peer; // ピアごとのスロットを使うか (N 対 1 のサーバー)
};
} // namespace

// 形式の正しいフロー制御パケットを、自分の役割で受け取る状態だけ受け入れた入力として、ほかは役割に合わない入力として、1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(threadRecvDispatchTest, flow_control_of_other_role_is_recorded_as_malformed)
{
    // Arrange
    // [状態] - 振り分けを使う 9 通りの通信種別と役割について、フロー制御パケットの 5 種の状態を、追跡中のセッションから受ける条件を用意する。
    const FlowControlPayloads payloads = {};
    const FlowControlRoleCase cases[] = {
        {POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER, {0, 0, 0, 1, 0}, 0},
        {POTR_TYPE_MULTICAST, POTR_ROLE_RECEIVER, {0, 0, 1, 0, 0}, 0},
        {POTR_TYPE_BROADCAST, POTR_ROLE_RECEIVER, {0, 0, 1, 0, 0}, 0},
        {POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_SENDER, {1, 1, 0, 1, 0}, 0},
        {POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_RECEIVER, {1, 1, 0, 1, 0}, 0},
        {POTR_TYPE_UNICAST_BIDIR_N1, POTR_ROLE_RECEIVER, {1, 1, 0, 1, 0}, 1},
        {POTR_TYPE_UNICAST_RAW, POTR_ROLE_RECEIVER, {0, 0, 0, 0, 0}, 0},
        {POTR_TYPE_MULTICAST_RAW, POTR_ROLE_RECEIVER, {0, 0, 0, 0, 0}, 0},
        {POTR_TYPE_BROADCAST_RAW, POTR_ROLE_RECEIVER, {0, 0, 0, 0, 0}, 0},
    };
    for (const auto &item : cases)
    {
        for (size_t i = 0U; i < FlowControlPayloads::kCount; i++)
        {
            SCOPED_TRACE(Message() << "type " << item.type << ", role " << item.role << ", payload " << i);
            NiceMock<Mock_cplat> mock_cplat;
            NiceMock<Mock_porter> mock_porter;
            potr_context ctx = {};
            potr_internal_peer_context peer = {};
            thread_recv_slot slot = {};
            cplat_ipv4_endpoint sender = {};
            uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
            potr_packet pkt = {};
            ctx.role = item.role;
            ctx.service.type = item.type;
            ctx.is_multi_peer = item.multi_peer;
            ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
            ctx.peer_session_known = 1;
            ctx.peer_session_id = 200U;
            peer.active = 1;
            peer.peer_session_known = 1;
            peer.peer_session_id = 200U;
            potr_internal_peer_context *expected_peer = nullptr;

            if (item.multi_peer != 0)
            {
                expected_peer = &peer;
                thread_recv_slot_init_peer(&slot, &ctx, &peer);
            }
            else
            {
                thread_recv_slot_init_ctx(&slot, &ctx);
            }

            pkt.flags = POTR_FLAG_FLOW_CONTROL;
            pkt.session_id = 200U;
            pkt.payload = payloads.bytes[i];
            pkt.payload_size = payloads.sizes[i];
            pkt.ack_num = payloads.ack_nums[i];
            int expected_result = static_cast<int>(POTR_TRACE_DISCARD_MALFORMED);

            if (item.received[i] != 0)
            {
                expected_result = static_cast<int>(POTR_TRACE_RESULT_OK);
            }

            // Pre-Assert
            // [Pre-Assert確認_正常系 回数=9*5] - potr_internal_trace_point_record_recv() が、条件ごとの expected_result を指定して 1 回だけ呼び出されること。
            EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &pkt, &sender,
                                                                           expected_result))
                .Times(1);

            // [Pre-Assert確認_正常系 回数=9*5] - potr_internal_flow_control_on_packet() が、受け入れた場合だけ 1 回呼び出されること。
            EXPECT_CALL(mock_porter, potr_internal_flow_control_on_packet(&ctx, expected_peer, &pkt))
                .Times(item.received[i]);

            // Act
            // [手順] - パケットを振り分ける。
            const int changed = thread_recv_dispatch_packet(&slot, &pkt, 0, &sender, wire, sizeof(wire));

            // Assert
            // [確認_正常系 回数=9*5] - thread_recv_dispatch_packet() の戻り値が 0 であること。
            EXPECT_EQ(0, changed);
        }
    }
}

// 双方向 1 対 1 の送信者で、受信スレッドから渡された各パケットを 1 回だけ記録することの確認
TEST(threadRecvDispatchTest, bidirectional_sender_records_each_control_packet_once)
{
    // Arrange
    // [状態] - 追跡中の相手から FIN、配信済み通番の REJECT、PING、FLOW_CONTROL を受信する。
    const uint16_t inputs[] = {POTR_FLAG_FIN, POTR_FLAG_REJECT, POTR_FLAG_PING, POTR_FLAG_FLOW_CONTROL};

    for (const auto flags : inputs)
    {
        SCOPED_TRACE(flags);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.role = POTR_ROLE_SENDER;
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
        ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
        ctx.peer_session_known = 1;
        ctx.peer_session_id = 42U;
        ctx.n_path = 1;
        ctx.global.window_size = 8U;
        ctx.global.max_payload = 128U;
        ctx.recv_payload_capacity = 128U;

        // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, 1U, 8U, 128U));

        // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));
        thread_recv_slot slot = {};
        thread_recv_slot_init_ctx(&slot, &ctx);
        cplat_ipv4_endpoint sender = {};
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        potr_packet pkt = {};
        pkt.flags = flags;
        pkt.session_id = 42U;
        pkt.seq_num = 1U;
        pkt.ack_num = 0U;
        const uint8_t suppress_payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {
            static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_SUPPRESS), 0U, 0U, 0U, 0U,
            static_cast<uint8_t>(POTR_FLOW_CONTROL_REASON_CAPACITY)};
        const uint8_t requester[POTR_REJECT_PAYLOAD_SIZE] = {}; /* 自局のセッション (識別子と開始時刻が 0) */

        if (flags == POTR_FLAG_PING)
        {
            pkt.ack_num = 256U; /* 相手の window_size */
        }
        else if (flags == POTR_FLAG_REJECT)
        {
            // REJECT は、自局のいまのセッションの求めに対するものとする。
            pkt.payload = requester;
            pkt.payload_size = static_cast<uint16_t>(POTR_REJECT_PAYLOAD_SIZE);
        }
        else if (flags == POTR_FLAG_FLOW_CONTROL)
        {
            // フロー制御パケットは、形式の正しい抑制の要求とする (通番は 0)。
            pkt.seq_num = 0U;
            pkt.payload = suppress_payload;
            pkt.payload_size = static_cast<uint16_t>(POTR_FLOW_CONTROL_PAYLOAD_SIZE);
        }

        int expected_change = 0;

        if (flags == POTR_FLAG_PING)
        {
            expected_change = 1;
        }

        // Pre-Assert
        InSequence order;

        // [Pre-Assert確認_正常系 回数=4] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、&pkt、&sender、POTR_TRACE_RESULT_OK を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &pkt, &sender,
                                                                       POTR_TRACE_RESULT_OK))
            .Times(1);

        if (flags == POTR_FLAG_FIN)
        {
            // [Pre-Assert確認_正常系] - thread_recv_fin_on_packet() が &slot、&pkt を指定して 1 回呼び出されること。
            EXPECT_CALL(mock_porter, thread_recv_fin_on_packet(&slot, &pkt, _)).Times(1);
        }
        else if (flags == POTR_FLAG_FLOW_CONTROL)
        {
            // [Pre-Assert確認_正常系] - potr_internal_flow_control_on_packet() が &ctx、nullptr、&pkt を指定して 1 回呼び出されること。
            EXPECT_CALL(mock_porter, potr_internal_flow_control_on_packet(&ctx, nullptr, &pkt)).Times(1);
        }

        // Act
        // [手順] - サービス用のスロットへパケットを振り分ける。
        const int changed = thread_recv_dispatch_packet(&slot, &pkt, 0, &sender, wire, sizeof(wire));

        // Assert
        // [確認_正常系 回数=4] - thread_recv_dispatch_packet() の戻り値が expected_change と一致すること。
        EXPECT_EQ(expected_change, changed);

        // Cleanup
        potr_internal_window_dispose(&ctx.recv_window);
        potr_internal_callback_mutex_dispose(&ctx);
    }
}

// 振り分けを使う UDP の局が受け取らない受信報告と FIN_ACK を、受け取らない種別として 1 件だけ記録し、処理へ渡さないことの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(threadRecvDispatchTest, unused_kinds_are_recorded_as_malformed)
{
    // Arrange
    // [状態] - 片方向と RAW の受信者、双方向 1 対 1、N 対 1 のサーバーのピアで、追跡中のセッションから、受信報告と FIN_ACK を 1 件ずつ受ける条件を用意する。
    const potr_type types[] = {POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST, POTR_TYPE_UNICAST_RAW, POTR_TYPE_UNICAST_BIDIR,
                               POTR_TYPE_UNICAST_BIDIR_N1};
    const uint16_t kinds[] = {POTR_FLAG_REPORT, POTR_FLAG_FIN_ACK};

    for (const auto type : types)
    {
        for (const auto flags : kinds)
        {
            SCOPED_TRACE(Message() << "type " << type << ", flags " << flags);
            NiceMock<Mock_cplat> mock_cplat;
            NiceMock<Mock_porter> mock_porter;
            potr_context ctx = {};
            potr_internal_peer_context peer = {};
            thread_recv_slot slot = {};
            cplat_ipv4_endpoint sender = {};
            uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
            uint8_t payload[POTR_MAX_PATH] = {};
            potr_packet pkt = {};
            ctx.role = POTR_ROLE_RECEIVER;
            ctx.service.type = type;
            ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
            ctx.peer_session_known = 1;
            ctx.peer_session_id = 200U;
            peer.active = 1;
            peer.peer_session_known = 1;
            peer.peer_session_id = 200U;

            if (type == POTR_TYPE_UNICAST_BIDIR_N1)
            {
                ctx.is_multi_peer = 1;
                thread_recv_slot_init_peer(&slot, &ctx, &peer);
            }
            else
            {
                thread_recv_slot_init_ctx(&slot, &ctx);
            }

            pkt.flags = flags;
            pkt.session_id = 200U;
            pkt.payload = payload;
            pkt.payload_size = static_cast<uint16_t>(POTR_MAX_PATH);

            // Pre-Assert
            // [Pre-Assert確認_異常系 回数=5*2] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
            EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);

            // [Pre-Assert確認_異常系 回数=5*2] - potr_internal_trace_point_record_recv() が、POTR_TRACE_DISCARD_MALFORMED を指定して 1 回だけ呼び出されること。
            EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &pkt, &sender,
                                                                           POTR_TRACE_DISCARD_MALFORMED))
                .Times(1);

            // Act
            // [手順] - パケットを振り分ける。
            const int changed = thread_recv_dispatch_packet(&slot, &pkt, 0, &sender, wire, sizeof(wire));

            // Assert
            // [確認_異常系 回数=5*2] - thread_recv_dispatch_packet() の戻り値が 0 であること。
            EXPECT_EQ(0, changed);
        }
    }
}

// サービス用とピア用の FIN は、切断処理に入る前に 1 回だけ記録する。
TEST(threadRecvDispatchTest, accepted_fin_is_recorded_before_fin_handling)
{
    // Arrange
    // [状態] - 追跡中のセッションと一致する FIN を用意する。
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    ctx.peer_session_known = 1;
    ctx.peer_session_id = 42U;
    potr_internal_peer_context peer = {};
    peer.peer_session_known = 1;
    peer.peer_session_id = 42U;
    thread_recv_slot service_slot = {};
    thread_recv_slot peer_slot = {};
    thread_recv_slot_init_ctx(&service_slot, &ctx);
    thread_recv_slot_init_peer(&peer_slot, &ctx, &peer);
    cplat_ipv4_endpoint sender = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    potr_packet fin = {};
    fin.flags = POTR_FLAG_FIN;
    fin.session_id = 42U;

    // Pre-Assert
    InSequence order;

    for (auto *slot : {&service_slot, &peer_slot})
    {
        // [Pre-Assert確認_正常系 回数=2] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、&fin、&sender、POTR_TRACE_RESULT_OK を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &fin, &sender,
                                                                       POTR_TRACE_RESULT_OK))
            .Times(1);

        // [Pre-Assert確認_正常系 回数=2] - thread_recv_fin_on_packet() が slot、&fin を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - thread_recv_fin_on_packet() から THREAD_RECV_FIN_PENDING を返す。
        EXPECT_CALL(mock_porter, thread_recv_fin_on_packet(slot, &fin, _)).WillOnce(Return(THREAD_RECV_FIN_PENDING));
    }

    // Act
    // [手順] - 1 対 1 のサービス用スロットと N 対 1 のピア用スロットで FIN を処理する。
    const int service_change = thread_recv_dispatch_packet(&service_slot, &fin, 0, &sender, wire, sizeof(wire));
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    const int peer_change = thread_recv_dispatch_packet(&peer_slot, &fin, 0, &sender, wire, sizeof(wire));

    // Assert
    // [確認_正常系] - サービス用の thread_recv_dispatch_packet() の戻り値が 0 であること。
    EXPECT_EQ(0, service_change);
    EXPECT_EQ(0, peer_change); // [確認_正常系] - ピア用の thread_recv_dispatch_packet() の戻り値が 0 であること。
}

// N 対 1 で受信バッファーを REJECT の封緘に使う前に、受信した NACK を記録することの確認
TEST(threadRecvDispatchTest, peer_nack_is_recorded_before_reject)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE + 128U] = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(7);
    ctx.service.path_group[0] = 1;
    ctx.global.max_payload = 128U;
    ctx.recv_payload_capacity = 128U;
    ctx.recv_buf = wire;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    peer.peer_id = 1U;
    peer.dest_addr[0].address = cplat_hton32(0x7F000001U);
    peer.dest_addr[0].port = cplat_hton16(5000U);
    peer.path_logical_alive[0] = 1;
    potr_internal_tx_session_init(&peer.tx_session);
    peer.tx_session.next_counter_lo = 1U; // [状態] - 送出番号 0 を使用済みとする。

    // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));

    // [状態確認] - delegate_real_cplat_local_lock_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&peer.send_window_mutex));

    // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&peer.send_window, 1U, 4U, 128U, 1));
    thread_recv_slot slot = {};
    thread_recv_slot_init_peer(&slot, &ctx, &peer);
    const cplat_ipv4_endpoint sender = peer.dest_addr[0];

    // [状態] - 送信済みで、ピアの送信ウィンドウにない通番 0 の DATA に対する、送出番号 0 を載せた NACK を用意する。
    potr_packet nack = {};
    uint8_t nack_payload[POTR_NACK_PAYLOAD_SIZE] = {};
    nack_bitmap_set(nack_payload + POTR_NACK_OFF_BITMAP, 0U);
    nack.flags = POTR_FLAG_NACK;
    nack.payload = nack_payload;
    nack.payload_size = POTR_NACK_PAYLOAD_SIZE;

    // Pre-Assert
    InSequence order;

    // [Pre-Assert確認_正常系] - potr_internal_trace_point_record_recv() が &ctx、0、wire、POTR_PACKET_HEADER_SIZE、&nack、&sender、POTR_TRACE_RESULT_OK を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, POTR_PACKET_HEADER_SIZE, &nack,
                                                                   &sender, POTR_TRACE_RESULT_OK))
        .Times(1);

    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が &ctx、0、wire、&peer.dest_addr[0] を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_udp_sendto() から POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, wire, _, &peer.dest_addr[0], _))
        .WillOnce(Return(POTR_OK));

    // [Pre-Assert確認_正常系] - potr_internal_trace_point_record_send() が &ctx、0、wire、&peer.dest_addr[0]、POTR_OK、0 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_send(&ctx, 0, _, wire, _, &peer.dest_addr[0], POTR_OK, 0))
        .Times(1);

    // Act
    // [手順] - 通番 0 の再送要求をピア用スロットで処理する。
    const int changed = thread_recv_dispatch_packet(&slot, &nack, 0, &sender, wire, POTR_PACKET_HEADER_SIZE);

    // Assert
    EXPECT_EQ(0, changed); // [確認_正常系] - thread_recv_dispatch_packet() の戻り値が 0 であること。

    // Cleanup
    potr_internal_window_dispose(&peer.send_window);
    delegate_real_cplat_local_lock_dispose(peer.send_window_mutex);
    potr_internal_callback_mutex_dispose(&ctx);
}

namespace
{

/** 1:1 のサービスで受けた再送の要求へ、応えるかどうかの組です。 */
struct ServiceNackParam
{
    const char *name;
    potr_type type;
    potr_role role;
    uint32_t payload_size;     // NACK のペイロードの長さ
    uint32_t accepted_counter; // NACK に載せる送出番号
    int is_first_requested;    // ビット列の 0 番目 (先頭の番号) を求めるか
    int expected_requests;
    int expected_result; // 記録する結果
    int padding;         // 構造体の末尾を 8 バイト境界にそろえるためのパディング
};

void PrintTo(const ServiceNackParam &, std::ostream *);
void PrintTo(const ServiceNackParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", role: " << static_cast<int>(p.role)
        << ", payload_size: " << p.payload_size << ", accepted_counter: " << p.accepted_counter
        << ", is_first_requested: " << p.is_first_requested << ", expected_requests: " << p.expected_requests
        << ", expected_result: " << p.expected_result;
}

} // namespace

class threadRecvDispatchServiceNackTest : public TestWithParam<ServiceNackParam>
{
};

// unicast_bidir では役割によらず、再送を送信スレッドへ渡し、片方向の受信者と RAW では受け取らない種別として、
// unicast_bidir でも、長さが違う NACK、先頭の番号を求めない NACK、まだ使っていない送出番号を示す NACK は形式の誤りとして、記録するだけであることの確認
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_P(threadRecvDispatchServiceNackTest, bidir_requests_resend_in_either_role)
{
    // Arrange
    const ServiceNackParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE + 128U] = {};

    // [状態] - 通信種別が param.type、役割が param.role で、経路 0 が通じている 1:1 のサービスを用意する。
    ctx.service.type = param.type;
    ctx.role = param.role;
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(7);
    ctx.service.path_group[0] = 1;
    ctx.path_logical_alive[0] = 1;
    ctx.dest_addr[0].address = cplat_hton32(0x7F000001U);
    ctx.dest_addr[0].port = cplat_hton16(5000U);
    ctx.global.max_payload = 128U;
    ctx.recv_payload_capacity = 128U;
    ctx.recv_buf = wire;
    potr_internal_tx_session_init(&ctx.tx_session);
    ctx.tx_session.next_counter_lo = 3U; // [状態] - 送出番号 0 から 2 を使用済みとする。

    // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);

    // [状態確認] - potr_internal_window_send_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_init(&ctx.send_window, 0U, 4U, 128U, 1));
    thread_recv_slot slot = {};
    thread_recv_slot_init_ctx(&slot, &ctx);
    const cplat_ipv4_endpoint sender = ctx.dest_addr[0];
    potr_packet data = {};
    potr_internal_packet_session_hdr identity = {};
    const uint8_t payload[] = {0, 0, 0, 0, 0, 1, 'C'};

    // [状態確認] - potr_internal_packet_build_packed() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&data, &identity, 0U, payload, sizeof(payload), 256U));

    // [状態確認] - potr_internal_window_send_push() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&ctx.send_window, &data));

    // [状態] - 通信記録を有効にし、送信ウィンドウに保持した通番 0 の DATA に対する、長さが param.payload_size、送出番号が param.accepted_counter の NACK を用意する。
    potr_packet nack = {};
    uint8_t nack_payload[POTR_NACK_PAYLOAD_SIZE + 1U] = {};

    /* 文字列の大きさの例外: size-minus-one - 送出番号の最下位のバイトの位置であり、文字列の長さではない。 */
    nack_payload[POTR_NACK_OFF_BITMAP - 1U] = static_cast<uint8_t>(param.accepted_counter);

    if (param.is_first_requested != 0)
    {
        nack_bitmap_set(nack_payload + POTR_NACK_OFF_BITMAP, 0U);
    }
    else
    {
        nack_bitmap_set(nack_payload + POTR_NACK_OFF_BITMAP, 1U);
    }

    nack.flags = POTR_FLAG_NACK;
    nack.payload = nack_payload;
    nack.payload_size = static_cast<uint16_t>(param.payload_size);
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);

    // [Pre-Assert確認_正常系] - potr_internal_trace_point_record_recv() が、&nack、param.expected_result を指定して 1 回だけ呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, POTR_PACKET_HEADER_SIZE, &nack,
                                                                   &sender, param.expected_result))
        .Times(1);

    // [Pre-Assert確認_正常系] - potr_internal_send_queue_request_resend() が &ctx.send_queue を指定して param.expected_requests 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_request_resend(&ctx.send_queue)).Times(param.expected_requests);

    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が呼び出されないこと。(受信スレッドが再送しないことの確認)
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _)).Times(0);

    // Act
    // [手順] - 通番 0 の再送要求を、サービス用のスロットで処理する。
    const int changed = thread_recv_dispatch_packet(&slot, &nack, 0, &sender, wire, POTR_PACKET_HEADER_SIZE);

    // Assert
    EXPECT_EQ(0, changed); // [確認_正常系] - thread_recv_dispatch_packet() の戻り値が 0 であること。

    // Cleanup
    potr_internal_window_dispose(&ctx.send_window);
    potr_internal_callback_mutex_dispose(&ctx);
}

INSTANTIATE_TEST_SUITE_P(Services, threadRecvDispatchServiceNackTest,
                         Values(ServiceNackParam{"bidir_sender", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_SENDER, 44U, 2U, 1,
                                                 1, POTR_TRACE_RESULT_OK, 0},
                                ServiceNackParam{"bidir_receiver", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_RECEIVER, 44U, 2U,
                                                 1, 1, POTR_TRACE_RESULT_OK, 0},
                                ServiceNackParam{"bidir_unused_counter", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_SENDER, 44U,
                                                 3U, 1, 0, POTR_TRACE_DISCARD_MALFORMED, 0},
                                ServiceNackParam{"bidir_without_first", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_SENDER, 44U,
                                                 2U, 0, 0, POTR_TRACE_DISCARD_MALFORMED, 0},
                                ServiceNackParam{"bidir_empty_payload", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_SENDER, 0U,
                                                 0U, 1, 0, POTR_TRACE_DISCARD_MALFORMED, 0},
                                ServiceNackParam{"bidir_short_payload", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_SENDER, 43U,
                                                 0U, 1, 0, POTR_TRACE_DISCARD_MALFORMED, 0},
                                ServiceNackParam{"bidir_long_payload", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_SENDER, 45U,
                                                 0U, 1, 0, POTR_TRACE_DISCARD_MALFORMED, 0},
                                ServiceNackParam{"oneway_receiver", POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER, 44U, 2U, 1,
                                                 0, POTR_TRACE_DISCARD_MALFORMED, 0},
                                ServiceNackParam{"multicast_receiver", POTR_TYPE_MULTICAST, POTR_ROLE_RECEIVER, 44U, 2U,
                                                 1, 0, POTR_TRACE_DISCARD_MALFORMED, 0},
                                ServiceNackParam{"raw_receiver", POTR_TYPE_UNICAST_RAW, POTR_ROLE_RECEIVER, 44U, 2U, 1,
                                                 0, POTR_TRACE_DISCARD_MALFORMED, 0}),
                         [](const TestParamInfo<ServiceNackParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 相手の値を取り込むパケットの条件です。 */
struct ObserveLimitParam
{
    const char *name;
    potr_type type;
    int use_peer;
    uint32_t flags;
    uint32_t session_id;
    int64_t expected_observed;
    int64_t expected_applied;
};

void PrintTo(const ObserveLimitParam &, std::ostream *);
void PrintTo(const ObserveLimitParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", use_peer: " << p.use_peer
        << ", flags: " << p.flags << ", session_id: " << p.session_id << ", expected_observed: " << p.expected_observed
        << ", expected_applied: " << p.expected_applied;
}

} // namespace

class threadRecvDispatchObserveLimitTest : public TestWithParam<ObserveLimitParam>
{
};

// 追跡中のセッションのパケットだけから、相手ごとの置き場所へ、再送の判定より前に相手の値を取り込み、変わった場合だけ許可数の計算に反映することの確認
TEST_P(threadRecvDispatchObserveLimitTest, observes_limit_of_adopted_session_before_handling)
{
    // Arrange
    const ObserveLimitParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    thread_recv_slot slot = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    cplat_ipv4_endpoint sender = {};
    ctx.service.type = param.type;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 1;

    // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    porter_test_owned_lock peer_window_lock(&peer.send_window_mutex);
    peer.active = 1;
    peer.peer_id = 5U;
    peer.peer_session_id = 42U;
    peer.peer_session_known = 1;
    ctx.peer_session_id = 42U;
    ctx.peer_session_known = 1; // [状態] - セッション 42 の相手を追跡中とする。

    if (param.use_peer != 0)
    {
        thread_recv_slot_init_peer(&slot, &ctx, &peer);
    }
    else
    {
        thread_recv_slot_init_ctx(&slot, &ctx);
    }

    potr_packet pkt = {};
    pkt.flags = static_cast<uint16_t>(param.flags);
    pkt.session_id = param.session_id;
    pkt.max_receive_payload = 1276U;
    uint8_t nack_payload[POTR_NACK_PAYLOAD_SIZE] = {};
    const uint8_t query_payload[POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE] = {
        static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_QUERY)};
    nack_bitmap_set(nack_payload + POTR_NACK_OFF_BITMAP, 0U);

    if (param.flags == POTR_FLAG_NACK)
    {
        pkt.payload = nack_payload;
        pkt.payload_size = POTR_NACK_PAYLOAD_SIZE;
    }
    else
    {
        pkt.ack_num = 256U; /* PING と問い合わせが載せる、相手の window_size */

        if (param.flags == POTR_FLAG_FLOW_CONTROL)
        {
            pkt.payload = query_payload;
            pkt.payload_size = static_cast<uint16_t>(POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE);
        }
    }

    ctx.tx_session.next_counter_lo = 1U;
    peer.tx_session.next_counter_lo = 1U; // [状態] - NACK に載せる送出番号 0 を使用済みとする。
    cplat_atomic_u32 *limit = &ctx.peer_payload_limit;
    const potr_internal_replay_window *window = &ctx.replay_window;

    if (param.use_peer != 0)
    {
        limit = &peer.payload_limit;
        window = &peer.replay_window;
    }

    int64_t observed = 0;
    int64_t observed_before_flow = -1;

    // [状態] - セッション param.session_id、種別 param.flags で、値 1,276 を載せたパケットを用意する。
    // [状態] - potr_internal_flow_control_on_peer_packet() から、呼ばれた時点の取り込みの回数を残して戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_on_peer_packet(_, _, _))
        .WillByDefault([&](potr_context *, potr_internal_peer_context *, const potr_packet *)
                       { observed_before_flow = observed; });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_payload_limit_observe() が、相手ごとの置き場所、受信の記録、pkt、wire を指定して param.expected_observed 回呼び出されること。
    // [Pre-Assert手順] - 呼び出しを数え、param.expected_applied と同じ、値が変わったかどうかを返す。
    EXPECT_CALL(mock_porter, potr_internal_payload_limit_observe(limit, window, &pkt, wire))
        .Times(static_cast<int>(param.expected_observed))
        .WillRepeatedly(
            [&](cplat_atomic_u32 *, const potr_internal_replay_window *, const potr_packet *, const uint8_t *)
            {
                observed++;
                return static_cast<int>(param.expected_applied);
            });

    // [Pre-Assert確認_正常系] - potr_internal_flow_control_on_payload_limit() が、相手を指定して param.expected_applied 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_on_payload_limit(&ctx, slot.peer))
        .Times(static_cast<int>(param.expected_applied));

    // Act
    // [手順] - パケットを振り分ける。
    (void)thread_recv_dispatch_packet(&slot, &pkt, 0, &sender, wire, sizeof(wire));

    // Assert
    // [確認_正常系] - フロー制御の処理を呼ぶ場合は、その前に取り込みを終えていること。
    EXPECT_TRUE(observed_before_flow == -1 || observed_before_flow == param.expected_observed);

    // Cleanup
    potr_internal_callback_mutex_dispose(&ctx);
}

INSTANTIATE_TEST_SUITE_P(
    Packets, threadRecvDispatchObserveLimitTest,
    Values(ObserveLimitParam{"bidir_nack", POTR_TYPE_UNICAST_BIDIR, 0, POTR_FLAG_NACK, 42U, 1, 1},
           ObserveLimitParam{"bidir_flow_control", POTR_TYPE_UNICAST_BIDIR, 0, POTR_FLAG_FLOW_CONTROL, 42U, 1, 1},
           ObserveLimitParam{"bidir_ping", POTR_TYPE_UNICAST_BIDIR, 0, POTR_FLAG_PING, 42U, 1, 1},
           ObserveLimitParam{"bidir_ping_without_change", POTR_TYPE_UNICAST_BIDIR, 0, POTR_FLAG_PING, 42U, 1, 0},
           ObserveLimitParam{"bidir_nack_of_other_session", POTR_TYPE_UNICAST_BIDIR, 0, POTR_FLAG_NACK, 41U, 0, 0},
           ObserveLimitParam{"bidir_flow_control_of_other_session", POTR_TYPE_UNICAST_BIDIR, 0, POTR_FLAG_FLOW_CONTROL,
                             41U, 0, 0},
           ObserveLimitParam{"n1_nack", POTR_TYPE_UNICAST_BIDIR_N1, 1, POTR_FLAG_NACK, 42U, 1, 1},
           ObserveLimitParam{"n1_ping", POTR_TYPE_UNICAST_BIDIR_N1, 1, POTR_FLAG_PING, 42U, 1, 1},
           ObserveLimitParam{"oneway_receiver_ping", POTR_TYPE_MULTICAST, 0, POTR_FLAG_PING, 42U, 1, 1}),
    [](const TestParamInfo<ObserveLimitParam> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** NACK に載せる送出番号へ、受信したパケットの番号を反映するかどうかの条件です。 */
struct AcceptedCounterParam
{
    const char *name;
    int use_peer;
    uint32_t flags;
    uint32_t session_id;
    uint32_t payload_size;
    int64_t expected_known; // 番号を記録するか。構造体の末尾にパディングが入らないよう 8 バイトにする
};

void PrintTo(const AcceptedCounterParam &, std::ostream *);
void PrintTo(const AcceptedCounterParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", use_peer: " << p.use_peer << ", flags: " << p.flags
        << ", session_id: " << p.session_id << ", payload_size: " << p.payload_size
        << ", expected_known: " << p.expected_known;
}

} // namespace

class threadRecvDispatchAcceptedCounterTest : public TestWithParam<AcceptedCounterParam>
{
};

// 追跡中のセッションから受け入れたパケットの送出番号だけを記録し、破棄したパケットの番号は記録しないことの確認
// potr-req: id=POTR-DELIVERY-QUAL-003; uuid=d061a42f-9ba1-4c5a-95eb-476f5117f0a6
TEST_P(threadRecvDispatchAcceptedCounterTest, records_counter_of_accepted_packet_only)
{
    // Arrange
    const AcceptedCounterParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    thread_recv_slot slot = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    cplat_ipv4_endpoint sender = {};
    ctx.service.type = (param.use_peer != 0) ? POTR_TYPE_UNICAST_BIDIR_N1 : POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 1;

    // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));

    // [状態] - 送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    porter_test_owned_lock peer_window_lock(&peer.send_window_mutex);
    peer.active = 1;
    peer.peer_id = 5U;
    peer.peer_session_id = 42U;
    peer.peer_session_known = 1;
    ctx.peer_session_id = 42U;
    ctx.peer_session_known = 1; // [状態] - セッション 42 の相手を追跡中とする。
    ctx.tx_session.next_counter_lo = 1U;
    peer.tx_session.next_counter_lo = 1U; // [状態] - NACK に載せる送出番号 0 を使用済みとする。

    if (param.use_peer != 0)
    {
        thread_recv_slot_init_peer(&slot, &ctx, &peer);
    }
    else
    {
        thread_recv_slot_init_ctx(&slot, &ctx);
    }

    uint8_t payload[POTR_NACK_PAYLOAD_SIZE] = {};

    if (param.flags == POTR_FLAG_FLOW_CONTROL)
    {
        payload[POTR_FLOW_CTRL_OFF_STATE] = static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_QUERY);
    }
    else if (param.flags == POTR_FLAG_NACK)
    {
        nack_bitmap_set(payload + POTR_NACK_OFF_BITMAP, 0U);
    }
    else
    {
        /* PING のペイロードは使わない。 */
    }

    // [状態] - セッション param.session_id、種別 param.flags、送出番号の上位 7、下位 9 のパケットを用意する。
    potr_packet pkt = {};
    pkt.flags = static_cast<uint16_t>(param.flags);
    pkt.session_id = param.session_id;
    pkt.payload = payload;
    pkt.payload_size = static_cast<uint16_t>(param.payload_size);

    if (param.flags != POTR_FLAG_NACK)
    {
        pkt.ack_num = 256U; /* PING と問い合わせが載せる、相手の window_size */
    }

    pkt.tx_counter_high = 7U;
    pkt.tx_counter = 9U;
    const potr_internal_accepted_counter &expected_place =
        (param.use_peer != 0) ? peer.accepted_counter : ctx.accepted_counter;
    const potr_internal_accepted_counter &other_place =
        (param.use_peer != 0) ? ctx.accepted_counter : peer.accepted_counter;

    // Pre-Assert

    // Act
    // [手順] - パケットを振り分ける。
    (void)thread_recv_dispatch_packet(&slot, &pkt, 0, &sender, wire, sizeof(wire));

    // Assert
    // [確認_正常系] - 記録の有無が param.expected_known と一致すること。
    EXPECT_EQ(param.expected_known, expected_place.known);
    EXPECT_EQ(0, other_place.known); // [確認_正常系] - 使わない側の置き場所に記録しないこと。

    if (param.expected_known != 0)
    {
        EXPECT_EQ(7U, expected_place.highest.hi); // [確認_正常系] - 記録した番号の上位が 7 であること。
        EXPECT_EQ(9U, expected_place.highest.lo); // [確認_正常系] - 記録した番号の下位が 9 であること。
    }

    // Cleanup
    potr_internal_callback_mutex_dispose(&ctx);
}

INSTANTIATE_TEST_SUITE_P(Packets, threadRecvDispatchAcceptedCounterTest,
                         Values(AcceptedCounterParam{"nack", 0, POTR_FLAG_NACK, 42U, 44U, 1},
                                AcceptedCounterParam{"nack_of_other_session", 0, POTR_FLAG_NACK, 41U, 44U, 0},
                                AcceptedCounterParam{"malformed_nack", 0, POTR_FLAG_NACK, 42U, 43U, 0},
                                AcceptedCounterParam{"flow_control", 0, POTR_FLAG_FLOW_CONTROL, 42U, 1U, 1},
                                AcceptedCounterParam{"flow_control_of_other_session", 0, POTR_FLAG_FLOW_CONTROL, 41U,
                                                     1U, 0},
                                AcceptedCounterParam{"malformed_flow_control", 0, POTR_FLAG_FLOW_CONTROL, 42U, 0U, 0},
                                AcceptedCounterParam{"ping", 0, POTR_FLAG_PING, 42U, 0U, 1},
                                AcceptedCounterParam{"ping_of_older_session", 0, POTR_FLAG_PING, 41U, 0U, 0},
                                AcceptedCounterParam{"n1_nack", 1, POTR_FLAG_NACK, 42U, 44U, 1},
                                AcceptedCounterParam{"n1_ping", 1, POTR_FLAG_PING, 42U, 0U, 1}),
                         [](const TestParamInfo<AcceptedCounterParam> &param_info)
                         { return std::string(param_info.param.name); });

// セッション採用から通知キューを経て届く DATA までを、入力列ごとに独立して照合する。
TEST(threadRecvDispatchTest, multicast_delivery_across_sessions)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    enum scenario : size_t
    {
        replace_single,
        replace_split,
        continue_split,
        interrupt_split,
        earlier_time,
        smaller_id
    };
    struct sample
    {
        scenario mode;
        const char *body;
        std::vector<int> expected_results;
    };
    const int ok = POTR_TRACE_RESULT_OK;
    const int discarded = POTR_TRACE_DISCARD_SESSION;
    const sample cases[] = {
        {replace_single, "C", {ok, ok}},       {replace_split, "CD", {ok, ok, ok}},
        {continue_split, "CD", {ok, ok}},      {interrupt_split, "CD", {ok, discarded, ok}},
        {earlier_time, "B1", {ok, discarded}}, {smaller_id, "B1", {ok, discarded}},
    };
    static std::vector<std::string> delivered;

    // [状態] - 接続中のマルチキャストで断片の 4 通りを圧縮ありとなしで試し、B1 の後の旧 A2 も 2 通り試す。
    for (const auto &input : cases)
    {
        const auto mode = input.mode;
        const std::string expected = input.body;
        const auto &expected_results = input.expected_results;

        for (const bool compressed : {false, true})
        {
            const bool stale_after = mode == earlier_time || mode == smaller_id;
            if (stale_after && compressed)
            {
                continue;
            }

            SCOPED_TRACE(mode);
            SCOPED_TRACE(compressed);
            delivered.clear();
            potr_context ctx = {};
            ctx.role = POTR_ROLE_RECEIVER;
            ctx.service.type = POTR_TYPE_MULTICAST;
            ctx.n_path = 1;
            ctx.global.window_size = 8U;
            ctx.global.max_payload = 128U;
            ctx.recv_payload_capacity = 128U;
            ctx.global.max_message_size = 128U;
            uint8_t fragments[128] = {};
            uint8_t expanded[128] = {};
            ctx.frag_buf = fragments;
            ctx.recv_compress_buf = expanded;
            ctx.compress_buf_size = sizeof(expanded);
            ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
            ctx.callback = [](int64_t, potr_peer_id, potr_event event, const void *body, size_t body_size)
            {
                if (event == POTR_EVENT_DATA)
                {
                    delivered.emplace_back(static_cast<const char *>(body), body_size);
                }
            };
            ctx.path_logical_alive[0] = 1;
            cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
            cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_NORMAL, CPLAT_MEMORY_ORDER_RELEASE);
            thread_recv_slot slot = {};
            thread_recv_slot_init_ctx(&slot, &ctx);
            cplat_ipv4_endpoint sender = {};
            std::vector<uint8_t> payload(expected.begin(), expected.end());

            if (compressed)
            {
                payload.resize(96U);
                size_t compressed_size = payload.size();

                // [状態確認] - cplat_compress() の戻り値が CPLAT_OK であること。
                ASSERT_EQ(CPLAT_OK,
                          cplat_compress(payload.data(), &compressed_size,
                                         reinterpret_cast<const uint8_t *>(expected.data()), expected.size()));
                payload.resize(compressed_size);
            }

            // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));

            // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, 0U, 8U, 128U));

            // [状態確認] - potr_internal_notify_start() の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK, potr_internal_notify_start(&ctx));
            std::vector<int> results;
            int admissions = 0;

            // [状態] - 記録結果を順に保存する。
            ON_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _))
                .WillByDefault(WithArg<6>([&](int result) { results.push_back(result); }));

            // [状態] - 通知キューへの登録を許可して回数を数える。
            ON_CALL(mock_porter, potr_internal_flow_control_admit(_, _, _, _, _))
                .WillByDefault(
                    [&](auto...)
                    {
                        ++admissions;
                        return POTR_OK;
                    });
            auto dispatch = [&](uint32_t id, uint32_t seq, uint16_t flags, const uint8_t *body, size_t body_size)
            {
                uint8_t wire[POTR_PACKET_HEADER_SIZE + 128U] = {};
                uint8_t *elem = wire + POTR_PACKET_HEADER_SIZE;
                const uint16_t net_flags = cplat_hton16(flags);
                const uint32_t net_size = cplat_hton32(static_cast<uint32_t>(body_size));
                std::memcpy(elem, &net_flags, sizeof(net_flags));
                std::memcpy(elem + POTR_ELEM_HDR_PLEN_OFF, &net_size, sizeof(net_size));
                std::memcpy(elem + POTR_PAYLOAD_ELEM_HDR_SIZE, body, body_size);
                potr_packet pkt = {};
                pkt.flags = POTR_FLAG_DATA;
                pkt.ack_num = 256U; /* 相手の window_size */
                pkt.session_id = id;
                pkt.session_tv_sec = 100;

                if (mode == earlier_time && id == 1U)
                {
                    pkt.session_tv_sec = 99;
                }

                pkt.seq_num = seq;
                pkt.payload = elem;
                pkt.payload_size = static_cast<uint16_t>(POTR_PAYLOAD_ELEM_HDR_SIZE + body_size);
                thread_recv_dispatch_packet(&slot, &pkt, 0, &sender, wire, POTR_PACKET_HEADER_SIZE + pkt.payload_size);
            };

            const uint8_t old[] = {'A', 'B'};
            const uint8_t stale[] = {'A', '2'};
            const uint16_t compression = static_cast<uint16_t>(compressed ? POTR_FLAG_COMPRESSED : 0U);
            const uint16_t old_flags =
                static_cast<uint16_t>(POTR_FLAG_MORE_FRAG | (compressed ? 0U : POTR_FLAG_COMPRESSED));
            size_t offset = 0U;
            uint32_t final_seq = 0U;

            if (!stale_after && mode != replace_single)
            {
                offset = payload.size() / 2U;
                final_seq = 1U;
            }

            const uint16_t final_flags = static_cast<uint16_t>(offset == 0U ? compression : POTR_FLAG_CONTINUATION);

            // Pre-Assert

            // Act
            if (mode == replace_single || mode == replace_split)
            {
                // [手順] - 更新前の未完の AB は、更新後と逆の圧縮フラグで受信する。
                dispatch(1U, 0U, old_flags, old, sizeof(old));
            }

            if (offset != 0U)
            {
                // [手順] - CD の先頭断片を受信し、旧入力を挟む場合は A2 を続けて受信する。
                dispatch(2U, 0U, static_cast<uint16_t>(POTR_FLAG_MORE_FRAG | compression), payload.data(), offset);

                if (mode == interrupt_split)
                {
                    dispatch(1U, 1U, 0U, stale, sizeof(stale));
                }
            }

            const int before_completion = admissions;

            // [手順] - 単発の C、最終断片、または B1 を受信する。B1 の後には旧 A2 を入力する。
            dispatch(2U, final_seq, final_flags, payload.data() + offset, payload.size() - offset);

            if (stale_after)
            {
                dispatch(1U, 1U, 0U, stale, sizeof(stale));
            }

            potr_internal_notify_stop(&ctx); // [手順] - 登録済みの通知の配送を待つ。

            // Assert
            // [確認_正常系 回数=10] - before_completion が 0 であること。
            EXPECT_EQ(0, before_completion);
            EXPECT_EQ(1, admissions); // [確認_正常系 回数=10] - admissions が 1 であること。

            // [確認_正常系 回数=10] - results が expected_results と一致すること。
            EXPECT_EQ(expected_results, results);

            // [確認_正常系 回数=10] - delivered が expected だけを含む配列と一致すること。
            EXPECT_EQ(std::vector<std::string>{expected}, delivered);

            // Cleanup
            potr_internal_window_dispose(&ctx.recv_window);
            potr_internal_callback_mutex_dispose(&ctx);
        }
    }
}

namespace
{

/** 受信役が、分割したメッセージの途中から受信を続ける状況です。 */
enum class FragmentRestScenario
{
    JoinMiddle, /**< 分割したメッセージの送信中に、途中の断片から受信を始める。 */
    LostMiddle  /**< 途中の断片を失い、RAW では欠番による切断、RAW 以外では REJECT の後に受信を再開する。 */
};

/** 通信種別と状況の組です。 */
struct FragmentRestParam
{
    const char *name;
    potr_type type;
    FragmentRestScenario scenario;
};

void PrintTo(const FragmentRestParam &, std::ostream *);
void PrintTo(const FragmentRestParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << p.type << ", scenario: " << static_cast<int>(p.scenario);
}

/** 送信役のセッションから届く DATA または REJECT のパケットを組み立て、受信処理へ渡します。 */
void dispatchFromSender(thread_recv_slot *slot, uint32_t seq, uint16_t elem_flags, const char *body)
{
    cplat_ipv4_endpoint sender = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE + 64U] = {};
    uint8_t *elem = wire + POTR_PACKET_HEADER_SIZE;
    const uint8_t requester[POTR_REJECT_PAYLOAD_SIZE] = {}; /* 自局のセッション (識別子と開始時刻が 0) */
    potr_packet pkt = {};
    pkt.session_id = 7U;
    pkt.session_tv_sec = 100;

    if (body == nullptr)
    {
        pkt.flags = POTR_FLAG_REJECT;
        pkt.ack_num = seq;
        pkt.payload = requester;
        pkt.payload_size = static_cast<uint16_t>(POTR_REJECT_PAYLOAD_SIZE);
    }
    else
    {
        const size_t body_size = std::strlen(body);
        const uint16_t net_flags = cplat_hton16(elem_flags);
        const uint32_t net_size = cplat_hton32(static_cast<uint32_t>(body_size));
        std::memcpy(elem, &net_flags, sizeof(net_flags));
        std::memcpy(elem + POTR_ELEM_HDR_PLEN_OFF, &net_size, sizeof(net_size));
        std::memcpy(elem + POTR_PAYLOAD_ELEM_HDR_SIZE, body, body_size);
        pkt.flags = POTR_FLAG_DATA;
        pkt.seq_num = seq;
        pkt.ack_num = 256U; /* 相手の window_size */
        pkt.payload = elem;
        pkt.payload_size = static_cast<uint16_t>(POTR_PAYLOAD_ELEM_HDR_SIZE + body_size);
    }

    (void)thread_recv_dispatch_packet(slot, &pkt, 0, &sender, wire, POTR_PACKET_HEADER_SIZE + pkt.payload_size);
}

} // namespace

class threadRecvDispatchFragmentRestTest : public TestWithParam<FragmentRestParam>
{
};

// 途中加入、欠番による切断、REJECT の後に残った断片を通知せず、後続のメッセージをすべて通知することの確認 (AC-31)
TEST_P(threadRecvDispatchFragmentRestTest, notifies_only_messages_received_from_their_first_fragment)
{
    // Arrange
    const FragmentRestParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const uint16_t first = POTR_FLAG_MORE_FRAG;
    const uint16_t middle = POTR_FLAG_MORE_FRAG | POTR_FLAG_CONTINUATION;
    const uint16_t last = POTR_FLAG_CONTINUATION;
    static std::vector<std::string> delivered;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    uint8_t fragments[64] = {};
    delivered.clear();
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = param.type;
    ctx.n_path = 1;
    ctx.global.window_size = 8U;
    ctx.global.max_payload = 64U;
    ctx.recv_payload_capacity = 64U;
    ctx.global.max_message_size = sizeof(fragments);
    ctx.frag_buf = fragments;
    ctx.callback = [](int64_t, potr_peer_id, potr_event event, const void *body, size_t body_size)
    {
        if (event == POTR_EVENT_DATA)
        {
            delivered.emplace_back(static_cast<const char *>(body), body_size);
        }
    };

    // [状態] - potr_internal_flow_control_admit() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_admit(_, _, _, _, _)).WillByDefault(Return(POTR_OK));

    // [状態] - param.type の受信役を、まだ何も受信していない状態で用意する。
    thread_recv_slot_init_ctx(&slot, &ctx);

    // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));

    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, 0U, 8U, 64U));

    // [状態確認] - potr_internal_notify_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_notify_start(&ctx));

    // Pre-Assert

    // Act
    if (param.scenario == FragmentRestScenario::LostMiddle)
    {
        dispatchFromSender(&slot, 10U, first, "a");  // [手順] - 先頭の断片 (通番 10) を渡す。
        dispatchFromSender(&slot, 12U, middle, "c"); // [手順] - 通番 11 を飛ばして、途中の断片 (通番 12) を渡す。

        if (is_raw_type(param.type) == 0)
        {
            dispatchFromSender(&slot, 11U, 0U, nullptr); // [手順] - 通番 11 を再送できないことを表す REJECT を渡す。
        }
    }
    else
    {
        dispatchFromSender(&slot, 12U, middle, "c"); // [手順] - 途中の断片 (通番 12) から受信を始める。
    }

    dispatchFromSender(&slot, 13U, last, "d"); // [手順] - 最後の断片 (通番 13) を渡す。

    // [手順] - 分割しないメッセージ X と、2 個に分割したメッセージ YZ を渡す。
    dispatchFromSender(&slot, 14U, 0U, "X");
    dispatchFromSender(&slot, 15U, first, "Y");
    dispatchFromSender(&slot, 16U, last, "Z");
    potr_internal_notify_stop(&ctx); // [手順] - 登録済みの通知の配送を待つ。

    // Assert
    // [確認_正常系] - delivered が X と YZ だけを含む配列と一致すること。
    EXPECT_EQ((std::vector<std::string>{"X", "YZ"}), delivered);

    // Cleanup
    potr_internal_window_dispose(&ctx.recv_window);
    potr_internal_callback_mutex_dispose(&ctx);
}

INSTANTIATE_TEST_SUITE_P(
    Types, threadRecvDispatchFragmentRestTest,
    Values(FragmentRestParam{"unicast_raw_join", POTR_TYPE_UNICAST_RAW, FragmentRestScenario::JoinMiddle},
           FragmentRestParam{"multicast_raw_join", POTR_TYPE_MULTICAST_RAW, FragmentRestScenario::JoinMiddle},
           FragmentRestParam{"broadcast_raw_join", POTR_TYPE_BROADCAST_RAW, FragmentRestScenario::JoinMiddle},
           FragmentRestParam{"unicast_join", POTR_TYPE_UNICAST, FragmentRestScenario::JoinMiddle},
           FragmentRestParam{"multicast_join", POTR_TYPE_MULTICAST, FragmentRestScenario::JoinMiddle},
           FragmentRestParam{"broadcast_join", POTR_TYPE_BROADCAST, FragmentRestScenario::JoinMiddle},
           FragmentRestParam{"unicast_raw_gap", POTR_TYPE_UNICAST_RAW, FragmentRestScenario::LostMiddle},
           FragmentRestParam{"multicast_raw_gap", POTR_TYPE_MULTICAST_RAW, FragmentRestScenario::LostMiddle},
           FragmentRestParam{"broadcast_raw_gap", POTR_TYPE_BROADCAST_RAW, FragmentRestScenario::LostMiddle},
           FragmentRestParam{"unicast_reject", POTR_TYPE_UNICAST, FragmentRestScenario::LostMiddle},
           FragmentRestParam{"multicast_reject", POTR_TYPE_MULTICAST, FragmentRestScenario::LostMiddle},
           FragmentRestParam{"broadcast_reject", POTR_TYPE_BROADCAST, FragmentRestScenario::LostMiddle}),
    [](const TestParamInfo<FragmentRestParam> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** 待たせている間に欠けたままの断片の組です。 */
struct GapFragmentParam
{
    const char *name;
    potr_type type;
    uint32_t lost_seq; /**< 失わせる通番 (11 から 13 が、1 件のメッセージの 3 個の断片)。 */
};

void PrintTo(const GapFragmentParam &, std::ostream *);
void PrintTo(const GapFragmentParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", lost_seq: " << p.lost_seq;
}

} // namespace

class threadRecvDispatchGapFragmentTest : public TestWithParam<GapFragmentParam>
{
};

// 欠番を待つ RAW で、欠けた断片を含むメッセージだけを捨て、通知の待ち行列に、欠落の位置の切断と接続、後続のデータの順で登録することの確認 (AC-10、AC-31)
TEST_P(threadRecvDispatchGapFragmentTest, notifies_loss_before_following_message)
{
    // Arrange
    const GapFragmentParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    static std::string events;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    uint8_t fragments[64] = {};
    cplat_monotonic_time now = {100, 0};
    events.clear();
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = param.type;
    ctx.n_path = 1;
    ctx.global.window_size = 8U;
    ctx.global.max_payload = 64U;
    ctx.recv_payload_capacity = 64U;
    ctx.global.max_message_size = sizeof(fragments);
    ctx.reorder_wait = cplat_timespan{0, 10000000};
    ctx.frag_buf = fragments;
    ctx.callback = [](int64_t, potr_peer_id, potr_event event, const void *body, size_t body_size)
    {
        if (event == POTR_EVENT_DATA)
        {
            events += std::string(static_cast<const char *>(body), body_size) + " ";
        }
        else if (event == POTR_EVENT_CONNECTED)
        {
            events += "C ";
        }
        else if (event == POTR_EVENT_DISCONNECTED)
        {
            events += "D ";
        }
    };

    // [状態] - potr_internal_flow_control_admit() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_admit(_, _, _, _, _)).WillByDefault(Return(POTR_OK));
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = now;
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、テストが進める時刻を返すように既定動作を設定する。

    // [状態] - 欠番を 10 ミリ秒だけ待つ、param.type の受信役を、まだ何も受信していない状態で用意する。
    thread_recv_slot_init_ctx(&slot, &ctx);

    // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));

    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, 0U, 8U, 64U));

    // [状態確認] - potr_internal_notify_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_notify_start(&ctx));

    // Pre-Assert

    // Act
    dispatchFromSender(&slot, 10U, 0U, "W"); // [手順] - 分割しないメッセージ W (通番 10) を渡す。
    const uint16_t flags[3] = {POTR_FLAG_MORE_FRAG, POTR_FLAG_MORE_FRAG | POTR_FLAG_CONTINUATION,
                               POTR_FLAG_CONTINUATION};
    const char *bodies[3] = {"a", "b", "c"};

    for (uint32_t i = 0U; i < 3U; i++)
    {
        if (11U + i != param.lost_seq)
        {
            dispatchFromSender(&slot, 11U + i, flags[i], bodies[i]);
        }
    } // [手順] - 3 個の断片 (通番 11 から 13) のうち、param.lost_seq を除いて渡す。

    dispatchFromSender(&slot, 14U, 0U, "X"); // [手順] - 分割しないメッセージ X (通番 14) を渡す。
    now.tv_nsec = 10000000;
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 待つ期限の時刻に、期限を判定する。
    potr_internal_notify_stop(&ctx);                 // [手順] - 登録済みの通知の配送を待つ。

    // Assert
    // [確認_正常系] - 接続、W、欠落の位置の切断と接続、X の順に通知されること。(欠けたメッセージの断片を通知しないことの確認)
    EXPECT_EQ("C W D C X ", events);

    // Cleanup
    potr_internal_window_dispose(&ctx.recv_window);
    potr_internal_callback_mutex_dispose(&ctx);
}

INSTANTIATE_TEST_SUITE_P(Fragments, threadRecvDispatchGapFragmentTest,
                         Values(GapFragmentParam{"unicast_raw_first", POTR_TYPE_UNICAST_RAW, 11U},
                                GapFragmentParam{"unicast_raw_middle", POTR_TYPE_UNICAST_RAW, 12U},
                                GapFragmentParam{"unicast_raw_last", POTR_TYPE_UNICAST_RAW, 13U},
                                GapFragmentParam{"multicast_raw_first", POTR_TYPE_MULTICAST_RAW, 11U},
                                GapFragmentParam{"multicast_raw_middle", POTR_TYPE_MULTICAST_RAW, 12U},
                                GapFragmentParam{"multicast_raw_last", POTR_TYPE_MULTICAST_RAW, 13U},
                                GapFragmentParam{"broadcast_raw_first", POTR_TYPE_BROADCAST_RAW, 11U},
                                GapFragmentParam{"broadcast_raw_middle", POTR_TYPE_BROADCAST_RAW, 12U},
                                GapFragmentParam{"broadcast_raw_last", POTR_TYPE_BROADCAST_RAW, 13U}),
                         [](const TestParamInfo<GapFragmentParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 相手が FIN を送らずに再起動する前後の、受信役の状況です。 */
enum class RestartScenario
{
    Connected,    /**< 接続中に、1 個の欠番の後ろの DATA を待たせたまま、相手が再起動する。 */
    Disconnected, /**< 切断を通知した後に、相手が再起動する。 */
    DataFirst     /**< 接続中に相手が再起動し、新しいセッションの DATA が PING より先に届く。 */
};

/** 通信種別、状況、期待する通知の組です。 */
struct RestartParam
{
    const char *name;
    potr_type type;
    RestartScenario scenario;
    const char *expected;
};

void PrintTo(const RestartParam &, std::ostream *);
void PrintTo(const RestartParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", expected: \"" << p.expected << "\"";
}

/** 指定したセッションの DATA を組み立て、受信処理へ渡します。 */
int dispatchSessionData(thread_recv_slot *slot, uint32_t session_id, uint32_t seq, const std::string &body)
{
    cplat_ipv4_endpoint sender = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE + 64U] = {};
    uint8_t *elem = wire + POTR_PACKET_HEADER_SIZE;
    const uint32_t net_size = cplat_hton32(static_cast<uint32_t>(body.size()));
    potr_packet pkt = {};

    std::memcpy(elem + POTR_ELEM_HDR_PLEN_OFF, &net_size, sizeof(net_size));
    std::memcpy(elem + POTR_PAYLOAD_ELEM_HDR_SIZE, body.data(), body.size());
    pkt.session_id = session_id;
    pkt.session_tv_sec = 100;
    pkt.flags = POTR_FLAG_DATA;
    pkt.seq_num = seq;
    pkt.ack_num = 256U; /* 相手の window_size */
    pkt.payload = elem;
    pkt.payload_size = static_cast<uint16_t>(POTR_PAYLOAD_ELEM_HDR_SIZE + body.size());

    return thread_recv_dispatch_packet(slot, &pkt, 0, &sender, wire, POTR_PACKET_HEADER_SIZE + pkt.payload_size);
}

/** 指定したセッションの PING を組み立て、受信処理へ渡します。state は、相手が知らせる経路 0 の受信状態です。 */
int dispatchSessionPing(thread_recv_slot *slot, uint32_t session_id, uint32_t seq, potr_ping_state state)
{
    cplat_ipv4_endpoint sender = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE + POTR_MAX_PATH] = {};
    potr_packet pkt = {};

    wire[POTR_PACKET_HEADER_SIZE] = static_cast<uint8_t>(state);
    pkt.session_id = session_id;
    pkt.session_tv_sec = 100;
    pkt.flags = POTR_FLAG_PING;
    pkt.seq_num = seq;
    pkt.ack_num = 256U; /* 相手の window_size */
    pkt.payload = wire + POTR_PACKET_HEADER_SIZE;
    pkt.payload_size = static_cast<uint16_t>(POTR_MAX_PATH);

    return thread_recv_dispatch_packet(slot, &pkt, 0, &sender, wire, sizeof(wire));
}

} // namespace

class threadRecvDispatchRestartTest : public TestWithParam<RestartParam>
{
};

// UDP の 1 対 1 の 7 種別で、相手が FIN を送らずに再起動したら、切断と接続を 1 回ずつ通知してから、新しいセッションのデータを通知することの確認 (AC-32)
// potr-req: id=POTR-SESSION-FUNC-015; uuid=3d7b9845-64bf-4c14-8b65-f02690a45960
TEST_P(threadRecvDispatchRestartTest, notifies_restart_before_new_session_data)
{
    // Arrange
    const RestartParam &param = GetParam();
    const bool is_bidir = (param.type == POTR_TYPE_UNICAST_BIDIR);
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    static std::string events;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    uint8_t fragments[64] = {};
    int alive_before_ping = -1;
    int wants_ping = 0;
    events.clear();
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = param.type;
    ctx.n_path = 1;
    ctx.global.window_size = 8U;
    ctx.global.max_payload = 64U;
    ctx.recv_payload_capacity = 64U;
    ctx.global.max_message_size = sizeof(fragments);
    ctx.reorder_wait = cplat_timespan{1, 0};
    ctx.frag_buf = fragments;
    ctx.callback = [](int64_t, potr_peer_id, potr_event event, const void *body, size_t body_size)
    {
        if (event == POTR_EVENT_DATA)
        {
            events += std::string(static_cast<const char *>(body), body_size) + " ";
        }
        else if (event == POTR_EVENT_CONNECTED)
        {
            events += "C ";
        }
        else if (event == POTR_EVENT_DISCONNECTED)
        {
            events += "D ";
        }
    };

    // [状態] - potr_internal_flow_control_admit() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_admit(_, _, _, _, _)).WillByDefault(Return(POTR_OK));
    thread_recv_slot_init_ctx(&slot, &ctx);

    // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));

    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, 0U, 8U, 64U));

    // [状態確認] - potr_internal_notify_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_notify_start(&ctx));

    if (is_bidir)
    {
        (void)dispatchSessionPing(&slot, 7U, 5U, POTR_PING_STATE_NORMAL);
    }

    (void)dispatchSessionData(&slot, 7U, 5U,
                              "a"); // [状態] - セッション 7 で接続し、通番 5 の "a" を受け取った状態にする。

    if (param.scenario == RestartScenario::Disconnected)
    {
        (void)thread_recv_set_all_path_ping_states(ctx.path_ping_state, POTR_MAX_PATH, POTR_PING_STATE_ABNORMAL);
        thread_recv_disconnect_service_all_paths(&ctx); // [状態] - 切断を通知した状態にする。
    }
    else
    {
        (void)dispatchSessionData(&slot, 7U, 7U, "x"); // [状態] - 通番 6 が欠けたまま、通番 7 の "x" を待たせる。
    }

    // Pre-Assert

    // Act
    if (is_bidir && param.scenario != RestartScenario::DataFirst)
    {
        // [手順] - より新しいセッション 8 の、経路の受信状態が不定の PING を渡す。
        wants_ping = dispatchSessionPing(&slot, 8U, 0U, POTR_PING_STATE_UNDEFINED);
        alive_before_ping = cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_ACQUIRE);

        // [手順] - 双方向の到達を示す、経路の受信状態が正常の PING を渡す。
        (void)dispatchSessionPing(&slot, 8U, 0U, POTR_PING_STATE_NORMAL);
        (void)dispatchSessionData(&slot, 8U, 0U, "b"); // [手順] - セッション 8 の通番 0 の "b" を渡す。
    }
    else
    {
        // [手順] - より新しいセッション 8 の通番 0 の "b" を渡す。
        wants_ping = dispatchSessionData(&slot, 8U, 0U, "b");
    }

    (void)dispatchSessionData(&slot, 8U, 1U, "c"); // [手順] - セッション 8 の通番 1 の "c" を渡す。
    (void)dispatchSessionData(&slot, 7U, 6U, "y"); // [手順] - 前のセッション 7 の、遅れて届いた通番 6 の "y" を渡す。
    potr_internal_notify_stop(&ctx);               // [手順] - 登録済みの通知の配送を待つ。

    // Assert
    EXPECT_EQ(param.expected, events); // [確認_正常系] - 通知の列が param.expected と一致すること。

    // [確認_正常系] - 割り込みの PING の要求が、双方向の種別だけで 1 であること。(到達の確認を早く終えるための要求)
    EXPECT_EQ(is_bidir ? 1 : 0, wants_ping);

    if (is_bidir && param.scenario != RestartScenario::DataFirst)
    {
        EXPECT_EQ(0, alive_before_ping); // [確認_正常系] - 双方向の到達を確かめるまで、接続にならないこと。
    }

    // Cleanup
    potr_internal_window_dispose(&ctx.recv_window);
    potr_internal_callback_mutex_dispose(&ctx);
}

INSTANTIATE_TEST_SUITE_P(
    Types, threadRecvDispatchRestartTest,
    Values(
        RestartParam{"unicast", POTR_TYPE_UNICAST, RestartScenario::Connected, "C a D C b c "},
        RestartParam{"multicast", POTR_TYPE_MULTICAST, RestartScenario::Connected, "C a D C b c "},
        RestartParam{"broadcast", POTR_TYPE_BROADCAST, RestartScenario::Connected, "C a D C b c "},
        RestartParam{"unicast_raw", POTR_TYPE_UNICAST_RAW, RestartScenario::Connected, "C a D C x D C b c "},
        RestartParam{"multicast_raw", POTR_TYPE_MULTICAST_RAW, RestartScenario::Connected, "C a D C x D C b c "},
        RestartParam{"broadcast_raw", POTR_TYPE_BROADCAST_RAW, RestartScenario::Connected, "C a D C x D C b c "},
        RestartParam{"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, RestartScenario::Connected, "C a D C b c "},
        RestartParam{"unicast_bidir_data_first", POTR_TYPE_UNICAST_BIDIR, RestartScenario::DataFirst, "C a D C b c "},
        RestartParam{"unicast_disconnected", POTR_TYPE_UNICAST, RestartScenario::Disconnected, "C a D C b c "},
        RestartParam{"multicast_disconnected", POTR_TYPE_MULTICAST, RestartScenario::Disconnected, "C a D C b c "},
        RestartParam{"broadcast_disconnected", POTR_TYPE_BROADCAST, RestartScenario::Disconnected, "C a D C b c "},
        RestartParam{"unicast_raw_disconnected", POTR_TYPE_UNICAST_RAW, RestartScenario::Disconnected, "C a D C b c "},
        RestartParam{"multicast_raw_disconnected", POTR_TYPE_MULTICAST_RAW, RestartScenario::Disconnected,
                     "C a D C b c "},
        RestartParam{"broadcast_raw_disconnected", POTR_TYPE_BROADCAST_RAW, RestartScenario::Disconnected,
                     "C a D C b c "},
        RestartParam{"unicast_bidir_disconnected", POTR_TYPE_UNICAST_BIDIR, RestartScenario::Disconnected,
                     "C a D C b c "}),
    [](const TestParamInfo<RestartParam> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** 問い合わせを受ける、再送を行う UDP の局です。 */
struct QueryStation
{
    const char *name;
    potr_type type;
    int is_multi_peer; /**< 相手ごとのスロットで受けるか (N 対 1 のサーバー)。 */
};

/** 問い合わせが示す番号と、再送を求めるかどうかの条件です。 */
struct QueryGap
{
    const char *name;
    uint32_t next_seq;       /**< 次に受け取る番号。 */
    uint32_t query_seq;      /**< 問い合わせが示す、送信側が次に使う番号。 */
    int is_addressed;        /**< 自局への問い合わせか。 */
    int is_waiting;          /**< 順序の入れ替わりを待つ時間を 50 ミリ秒とするか。0 の場合は待たない。 */
    uint32_t expected_count; /**< 再送を求める番号の数。 */
    uint32_t padding;        /**< 構造体の末尾を 8 バイト境界にそろえるためのパディング。 */
};

void PrintTo(const QueryStation &, std::ostream *);
void PrintTo(const QueryStation &p, std::ostream *os)
{
    *os << p.name;
}

void PrintTo(const QueryGap &, std::ostream *);
void PrintTo(const QueryGap &p, std::ostream *os)
{
    *os << p.name << ", next_seq: " << p.next_seq << ", query_seq: " << p.query_seq
        << ", is_addressed: " << p.is_addressed << ", is_waiting: " << p.is_waiting
        << ", expected_count: " << p.expected_count;
}

const QueryStation kQueryStations[] = {{"unicast", POTR_TYPE_UNICAST, 0},
                                       {"multicast", POTR_TYPE_MULTICAST, 0},
                                       {"broadcast", POTR_TYPE_BROADCAST, 0},
                                       {"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 0},
                                       {"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1}};

const QueryGap kQueryGaps[] = {{"last_is_missing", 100U, 101U, 1, 0, 1U, 0U},
                               {"all_are_missing", 100U, 104U, 1, 0, 4U, 0U},
                               {"nothing_is_missing", 100U, 100U, 1, 0, 0U, 0U},
                               {"older_query", 100U, 98U, 1, 0, 0U, 0U},
                               {"waits_for_reorder", 100U, 101U, 1, 1, 0U, 0U},
                               {"wraparound", UINT32_MAX, 1U, 1, 0, 2U, 0U},
                               {"older_query_across_wraparound", 1U, UINT32_MAX, 1, 0, 0U, 0U}};

/** 受信者を載せる種別で、自局が問い合わせに載っていない条件です。 */
const QueryGap kUnaddressedQuery = {"not_addressed", 100U, 101U, 0, 0, 0U, 0U};

} // namespace

/** 追跡中の相手から問い合わせを受ける局を用意します。相手のセッションは、サービスと 2 つのピアで同じ識別子とします。 */
class threadRecvDispatchQueryTest : public Test, public WithParamInterface<std::tuple<QueryStation, QueryGap>>
{
  protected:
    // [サブ手順 名前=threadRecvDispatchQueryTest.SetUp]
    void SetUp() override
    {
        const QueryStation &station = std::get<0>(GetParam());
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.service.type = station.type;
        ctx.is_multi_peer = station.is_multi_peer;
        ctx.n_path = 1;
        ctx.sock[0] = static_cast<cplat_socket>(7);
        ctx.service.path_group[0] = 1;
        ctx.path_logical_alive[0] = 1;
        ctx.service.src_port = 4000U;
        ctx.src_addr_resolved[0] = cplat_hton32(0x7F000001U);
        ctx.dest_addr[0].address = cplat_hton32(0x7F000001U);
        ctx.dest_addr[0].port = cplat_hton16(4000U);
        ctx.global.window_size = 8U;
        ctx.global.max_payload = 128U;
        ctx.recv_payload_capacity = 128U;
        ctx.recv_buf = recv_buf;
        ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
        ctx.peer_session_known = 1;
        ctx.peer_session_id = 42U;
        potr_internal_tx_session_init(&ctx.tx_session);

        // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));

        for (potr_internal_peer_context &peer : peers)
        {
            peer.active = 1;
            peer.peer_session_known = 1;
            peer.peer_session_id = 42U;
            peer.path_logical_alive[0] = 1;
            peer.dest_addr[0] = ctx.dest_addr[0];
            potr_internal_tx_session_init(&peer.tx_session);

            // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK, potr_internal_window_init(&peer.recv_window, nextSeq(), 8U, 128U));
        }

        // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, nextSeq(), 8U, 128U));

        // [状態] - 時刻のナノ秒部を、待つ時間の倍数にする。(multicast と broadcast で、期限に加える分散を 0 にするため)
        // [状態] - cplat_monotonic_time_now() から、テストが進める時刻を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = now;
                    return CPLAT_OK;
                });

        // [状態] - potr_internal_udp_sendto() から、送った再送の要求の番号を残して POTR_OK を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
                {
                    potr_packet sent = {};
                    std::vector<uint32_t> sequences;
                    EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&sent, wire, size));
                    EXPECT_NE(0, nack_is_well_formed(&sent));

                    for (uint32_t i = 0U; i < POTR_NACK_BITMAP_BITS; i++)
                    {
                        if (nack_bitmap_test(sent.payload + POTR_NACK_OFF_BITMAP, i) != 0)
                        {
                            sequences.push_back(sent.ack_num + i);
                        }
                    }

                    requests.push_back(sequences);
                    return POTR_OK;
                });
    }
    // [サブ手順終了]

    void TearDown() override
    {
        potr_internal_window_dispose(&ctx.recv_window);

        for (potr_internal_peer_context &peer : peers)
        {
            potr_internal_window_dispose(&peer.recv_window);
        }

        potr_internal_callback_mutex_dispose(&ctx);
    }

    /** 条件が示す、次に受け取る番号を返す。 */
    static uint32_t nextSeq()
    {
        return std::get<1>(GetParam()).next_seq;
    }

    /** 相手の番号 (N 対 1 以外では使わない) を指定して、スロットを用意する。 */
    thread_recv_slot slotOf(size_t peer_index)
    {
        thread_recv_slot slot = {};

        if (ctx.is_multi_peer != 0)
        {
            thread_recv_slot_init_peer(&slot, &ctx, &peers[peer_index]);
        }
        else
        {
            thread_recv_slot_init_ctx(&slot, &ctx);
        }

        return slot;
    }

    /** 送信側が次に使う番号が query_seq の問い合わせを受け、最初の再送の要求を分散させる時間 (5 ミリ秒) まで処理する。 */
    void receiveQuery(thread_recv_slot *slot, uint32_t query_seq)
    {
        cplat_ipv4_endpoint sender = {};
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        uint8_t payload[POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_SIZE] = {
            static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_QUERY)};
        potr_packet query = {};
        query.flags = POTR_FLAG_FLOW_CONTROL;
        query.session_id = 42U;
        query.seq_num = query_seq;
        query.ack_num = 256U;
        query.payload = payload;
        query.payload_size = static_cast<uint16_t>(POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE);

        if (type_uses_shared_destination(ctx.service.type))
        {
            payload[POTR_FLOW_CTRL_OFF_QUERY_COUNT] = 1U;
            query.payload_size = static_cast<uint16_t>(sizeof(payload));
        }

        (void)thread_recv_dispatch_packet(slot, &query, 0, &sender, wire, sizeof(wire));
        now.tv_nsec += 5000000;
        thread_recv_window_check_reorder_timeout(slot);
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peers[2] = {};
    uint8_t recv_buf[256] = {};
    cplat_monotonic_time now = {1000, 0};
    std::vector<std::vector<uint32_t>> requests; /**< 送った再送の要求ごとの、求めた番号。 */
};

INSTANTIATE_TEST_SUITE_P(Stations, threadRecvDispatchQueryTest, Combine(ValuesIn(kQueryStations), ValuesIn(kQueryGaps)),
                         [](const TestParamInfo<std::tuple<QueryStation, QueryGap>> &p)
                         { return std::string(std::get<0>(p.param).name) + "_" + std::get<1>(p.param).name; });

INSTANTIATE_TEST_SUITE_P(NotAddressed, threadRecvDispatchQueryTest,
                         Combine(ValuesIn(std::vector<QueryStation>(&kQueryStations[1], &kQueryStations[3])),
                                 Values(kUnaddressedQuery)),
                         [](const TestParamInfo<std::tuple<QueryStation, QueryGap>> &p)
                         { return std::string(std::get<0>(p.param).name) + "_" + std::get<1>(p.param).name; });

// 自局への問い合わせが示す番号より前に受け取っていない番号があれば、PING を待たずに再送を求め、欠番がない場合、古い問い合わせ、順序の入れ替わりを待つ間、自局が載っていない場合は求めないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-011; uuid=5f4ebd3c-2656-428f-9683-340467f3b7ca
TEST_P(threadRecvDispatchQueryTest, addressed_query_requests_missing_sequences)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvDispatchQueryTest.SetUp 回数=PARAM]
    const QueryGap &gap = std::get<1>(GetParam());
    thread_recv_slot slot = slotOf(0U);
    std::vector<std::vector<uint32_t>> expected(gap.expected_count > 0U ? 1U : 0U);

    for (uint32_t i = 0U; i < gap.expected_count; i++)
    {
        expected[0].push_back(gap.next_seq + i);
    }

    // [状態] - 次に受け取る番号が gap.next_seq の局で、順序の入れ替わりを待つ時間を gap.is_waiting に従って決める。
    ctx.reorder_wait = cplat_timespan{0, (gap.is_waiting != 0) ? 50000000 : 0};

    // [状態] - potr_internal_flow_control_query_is_addressed() から gap.is_addressed を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_query_is_addressed(&ctx, _))
        .WillByDefault(Return(gap.is_addressed));

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - 応答を返す potr_internal_flow_control_on_packet() が、再送を求める前に 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_flow_control_on_packet() から、再送をまだ求めていないことを確かめて戻る。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_on_packet(&ctx, slot.peer, _))
        .WillOnce([this](auto...) { EXPECT_TRUE(requests.empty()); });

    // Act
    receiveQuery(&slot, gap.query_seq); // [手順] - 番号が gap.query_seq の問い合わせを受ける。

    // Assert
    EXPECT_EQ(expected, requests); // [確認_正常系 回数=PARAM] - 求めた再送の番号が、欠けている番号と一致すること。

    // [確認_正常系 回数=PARAM] - 次に受け取る番号が変わらないこと。
    EXPECT_EQ(gap.next_seq, slot.recv_window->next_seq);
}

/** 問い合わせの条件によらない確認に使う組です。 */
class threadRecvDispatchQuerySingleTest : public threadRecvDispatchQueryTest
{
};

INSTANTIATE_TEST_SUITE_P(Server, threadRecvDispatchQuerySingleTest,
                         Values(std::make_tuple(kQueryStations[4], kQueryGaps[0])),
                         [](const TestParamInfo<std::tuple<QueryStation, QueryGap>> &p)
                         { return std::string(std::get<0>(p.param).name); });

// N 対 1 のサーバーで、問い合わせの番号を、問い合わせを送った相手の受信の状態とだけ比べることの確認
// potr-req: id=POTR-DELIVERY-FUNC-011; uuid=5f4ebd3c-2656-428f-9683-340467f3b7ca
TEST_P(threadRecvDispatchQuerySingleTest, query_is_compared_with_own_peer_only)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvDispatchQueryTest.SetUp]
    thread_recv_slot complete = slotOf(0U);
    thread_recv_slot missing = slotOf(1U);
    potr_internal_window_recv_reset(complete.recv_window, 101U);

    // [状態] - 番号 100 を受け取った相手と、受け取っていない相手を用意し、自局への問い合わせとする。
    ON_CALL(mock_porter, potr_internal_flow_control_query_is_addressed(&ctx, _)).WillByDefault(Return(1));

    // Pre-Assert

    // Act
    receiveQuery(&complete, 101U); // [手順] - 受け取った相手から、次に使う番号が 101 の問い合わせを受ける。
    const size_t requested_by_complete = requests.size();
    receiveQuery(&missing, 101U); // [手順] - 受け取っていない相手から、同じ番号の問い合わせを受ける。

    // Assert
    EXPECT_EQ(0U, requested_by_complete); // [確認_正常系] - 受け取った相手には再送を求めないこと。

    // [確認_正常系] - 受け取っていない相手にだけ、番号 100 の再送を求めること。
    EXPECT_EQ((std::vector<std::vector<uint32_t>>{{100U}}), requests);
    EXPECT_EQ(1, missing.recv_gap->has_sent_end);  // [確認_正常系] - 欠番があることを、その相手の状態に残すこと。
    EXPECT_EQ(0, complete.recv_gap->has_sent_end); // [確認_正常系] - もう一方の相手の状態に残さないこと。
}

namespace
{

/** window_size を載せるパケットと、その値の条件です。 */
struct WindowSizeParam
{
    const char *name;
    potr_type type;
    uint32_t flags;
    uint32_t window_size;  // ack_num に載せる値
    int expected_accepted; // 受け入れるか
};

void PrintTo(const WindowSizeParam &, std::ostream *);
void PrintTo(const WindowSizeParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", flags: " << p.flags
        << ", window_size: " << p.window_size << ", expected_accepted: " << p.expected_accepted;
}

} // namespace

class threadRecvDispatchWindowSizeTest : public TestWithParam<WindowSizeParam>
{
};

// 相手の window_size を載せるパケットで、範囲の外の値をセッションの採用より前に破棄し、範囲の中の値は相手のセッションごとに 1 回だけ反映することの確認
// potr-req: id=POTR-DELIVERY-FUNC-018; uuid=7ec73e14-fe88-4e9c-994a-6d8990caa4ba
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_P(threadRecvDispatchWindowSizeTest, invalid_window_size_is_discarded_and_valid_one_is_noted_once)
{
    // Arrange
    const WindowSizeParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    cplat_ipv4_endpoint sender = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE + 64U] = {};
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = param.type;
    ctx.n_path = 1;
    ctx.global.window_size = 8U;
    ctx.global.max_payload = 64U;
    ctx.recv_payload_capacity = 64U;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);

    // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));

    // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, 0U, 8U, 64U));
    thread_recv_slot_init_ctx(&slot, &ctx);

    // [状態] - まだ追跡していない相手のセッション 42 から、ack_num が param.window_size で、中身が空のパケットを用意する。
    potr_packet pkt = {};
    pkt.flags = static_cast<uint16_t>(param.flags);
    pkt.session_id = 42U;
    pkt.ack_num = param.window_size;
    pkt.payload = wire + POTR_PACKET_HEADER_SIZE;
    const int expected_result = (param.expected_accepted != 0) ? static_cast<int>(POTR_TRACE_RESULT_OK)
                                                               : static_cast<int>(POTR_TRACE_DISCARD_MALFORMED);

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - potr_internal_trace_point_record_recv() が、expected_result を指定して 2 回呼び出されること。
    EXPECT_CALL(mock_porter,
                potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), &pkt, &sender, expected_result))
        .Times(2);

    // [Pre-Assert確認_正常系 回数=PARAM] - potr_internal_flow_control_on_window_size() が、受け入れる場合だけ、相手のセッションと param.window_size を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_on_window_size(&ctx, POTR_PEER_NA, 42U, &ctx.peer_session_ts,
                                                                       param.window_size))
        .Times(param.expected_accepted);

    // Act
    // [手順] - 同じ相手から、同じ値のパケットを 2 回受ける。
    (void)thread_recv_dispatch_packet(&slot, &pkt, 0, &sender, wire, sizeof(wire));
    (void)thread_recv_dispatch_packet(&slot, &pkt, 0, &sender, wire, sizeof(wire));

    // Assert
    // [確認_正常系 回数=PARAM] - 受け入れた場合だけ、相手のセッションを採用していること。
    EXPECT_EQ(param.expected_accepted, ctx.peer_session_known);

    // Cleanup
    potr_internal_window_dispose(&ctx.recv_window);
    potr_internal_callback_mutex_dispose(&ctx);
}

INSTANTIATE_TEST_SUITE_P(
    Packets, threadRecvDispatchWindowSizeTest,
    Values(WindowSizeParam{"ping_zero", POTR_TYPE_UNICAST, POTR_FLAG_PING, 0U, 0},
           WindowSizeParam{"ping_below_minimum", POTR_TYPE_MULTICAST, POTR_FLAG_PING, 1U, 0},
           WindowSizeParam{"ping_minimum", POTR_TYPE_MULTICAST, POTR_FLAG_PING, 2U, 1},
           WindowSizeParam{"ping_maximum", POTR_TYPE_BROADCAST, POTR_FLAG_PING, POTR_MAX_WINDOW_SIZE, 1},
           WindowSizeParam{"ping_over_maximum", POTR_TYPE_UNICAST_BIDIR, POTR_FLAG_PING, POTR_MAX_WINDOW_SIZE + 1U, 0},
           WindowSizeParam{"data_zero", POTR_TYPE_MULTICAST, POTR_FLAG_DATA, 0U, 0},
           WindowSizeParam{"data_over_maximum", POTR_TYPE_UNICAST_BIDIR, POTR_FLAG_DATA, POTR_MAX_WINDOW_SIZE + 1U, 0}),
    [](const TestParamInfo<WindowSizeParam> &param_info) { return std::string(param_info.param.name); });
