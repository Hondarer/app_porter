#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <mock_string.h>
#include <porter_test_owned_lock.h>
#include <porter/porter_result.h>
#include <porter/protocol/config_member.h>
#include <algorithm>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

// UDP recv の生成失敗で状態を戻すことの確認
TEST(potrRecvThreadTest, udp_create_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(Return(
            CPLAT_ERR_UNKNOWN)); // [状態] - cplat_thread_create() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    // Pre-Assert
    // [Pre-Assert確認_異常系] - 未生成のスレッドを join しないこと。
    EXPECT_CALL(mock_cplat, cplat_thread_join(_, _)).Times(0);

    // Act
    int actual_ret = potr_internal_comm_recv_thread_start(&ctx); // [手順] - recv の開始を失敗させる。

    // Assert
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual_ret); // [確認_異常系] - 生成失敗を返すこと。
    EXPECT_EQ(nullptr, ctx.recv_thread[0]);  // [確認_異常系] - ハンドルが NULL であること。
}

// UDP recv の自然終了したスレッドを一度だけ回収することの確認
TEST(potrRecvThreadTest, udp_stop_joins_finished_thread_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    int token = 0;
    ctx.recv_thread[0] = reinterpret_cast<cplat_thread *>(&token);
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 生成済み recv を 1 回だけ join すること。
    // [Pre-Assert手順] - join 成功を返す。
    EXPECT_CALL(mock_cplat, cplat_thread_join(ctx.recv_thread[0], _)).WillOnce(Return(CPLAT_OK));
    // Act
    potr_internal_comm_recv_thread_stop(&ctx); // [手順] - recv の終了を待つ。
    potr_internal_comm_recv_thread_stop(&ctx); // [手順] - 停止済み recv を再度停止する。
    // Assert
    EXPECT_EQ(nullptr, ctx.recv_thread[0]); // [確認_正常系] - ハンドルが NULL であること。
}

// TCP recv の生成失敗で状態を戻すことの確認
TEST(potrRecvThreadTest, tcp_create_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(Return(
            CPLAT_ERR_UNKNOWN)); // [状態] - cplat_thread_create() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    // Pre-Assert
    // [Pre-Assert確認_異常系] - 未生成のスレッドを join しないこと。
    EXPECT_CALL(mock_cplat, cplat_thread_join(_, _)).Times(0);

    // Act
    int actual_ret = potr_internal_tcp_recv_thread_start(&ctx, 0); // [手順] - recv の開始を失敗させる。

    // Assert
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual_ret); // [確認_異常系] - 生成失敗を返すこと。
    EXPECT_EQ(nullptr, ctx.recv_thread[0]);  // [確認_異常系] - ハンドルが NULL であること。
}

// TCP recv の自然終了したスレッドを一度だけ回収することの確認
TEST(potrRecvThreadTest, tcp_stop_joins_finished_thread_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    int token = 0;
    ctx.recv_thread[0] = reinterpret_cast<cplat_thread *>(&token);
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 生成済み recv を 1 回だけ join すること。
    // [Pre-Assert手順] - join 成功を返す。
    EXPECT_CALL(mock_cplat, cplat_thread_join(ctx.recv_thread[0], _)).WillOnce(Return(CPLAT_OK));
    // Act
    potr_internal_tcp_recv_thread_stop(&ctx, 0); // [手順] - recv の終了を待つ。
    potr_internal_tcp_recv_thread_stop(&ctx, 0); // [手順] - 停止済み recv を再度停止する。
    // Assert
    EXPECT_EQ(nullptr, ctx.recv_thread[0]); // [確認_正常系] - ハンドルが NULL であること。
}

TEST(potrRecvThreadTest, poll_timeout_calls_service_monitor)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 1;
    ctx.is_multi_peer = 0;
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    // [状態] - cplat_thread_create() から、スレッド本体と引数を捕捉し、スレッド ハンドルに nullptr を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            });
    // [状態] - thread_recv_slot_init_ctx() から、受信スロットを初期化して ctx を設定して戻るように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
        .WillByDefault(
            [](thread_recv_slot *slot, potr_context *context)
            {
                *slot = thread_recv_slot{};
                slot->ctx = context;
            });
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                ready[0] = 0;
                cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_TIMEOUT;
            }); // [状態] - スレッド本体を捕捉し、1 回の poll タイムアウト後に終了させる。
    // Pre-Assert
    EXPECT_CALL(mock_porter, thread_recv_health_check_peers(&ctx))
        .Times(0); // [Pre-Assert確認_正常系] - N:1 ではピア監視を 1 回呼び、それ以外では呼ばないこと。
    EXPECT_CALL(mock_porter, thread_recv_health_check_service(_))
        .Times(1); // [Pre-Assert確認_正常系] - 1:1 ではサービス監視を 1 回呼び、N:1 では呼ばないこと。
    // Act
    int actual_ret = potr_internal_comm_recv_thread_start(&ctx); // [手順] - 受信処理を準備する。
    ASSERT_NE(nullptr, entry);                                   // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                            // [手順] - 受信ループを同じスレッドで同期実行する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始準備に成功すること。
}

// 1:1 双方向 UDP の受信状態変化を通知した後に割り込み PING の起床を要求することの確認
TEST(potrRecvThreadTest, unicast_bidir_dispatch_change_wakes_health_thread)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    uint8_t recv_buf[POTR_PACKET_HEADER_SIZE + 64U + 1U] = {};
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.service.service_id = 10;
    ctx.global.max_payload = 64U;
    ctx.n_path = 1;
    ctx.sock[0] = (cplat_socket)1;
    ctx.recv_buf = recv_buf;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int poll_calls = 0;
    potr_packet ping_pkt = {};
    ping_pkt.service_id = 10;
    ping_pkt.flags = POTR_FLAG_PING;
    // [状態] - 1:1 双方向 UDP で 1 パケットを受信する条件を用意する。
    // [状態] - cplat_thread_create() から、スレッド本体と引数を捕捉し、スレッド ハンドルに nullptr を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            });
    // [状態] - thread_recv_slot_init_ctx() から、受信スロットを初期化して ctx を設定して戻るように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
        .WillByDefault(
            [](thread_recv_slot *slot, potr_context *context)
            {
                *slot = thread_recv_slot{};
                slot->ctx = context;
            });
    // [状態] - cplat_socket_watch_wait_readable_multi() から、1 回目は ready[0] に 1 を設定して CPLAT_OK を返し、2 回目以降は受信ループを停止して CPLAT_ERR_TIMEOUT を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                poll_calls++;
                if (poll_calls == 1)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                }
                cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_TIMEOUT;
            });
    // [状態] - cplat_socket_recvfrom() から、送信元アドレスと受信長 POTR_PACKET_HEADER_SIZE を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_recvfrom(_, _, _, _, _, _))
        .WillByDefault(
            [](cplat_socket, void *, size_t, cplat_ipv4_endpoint *sender, size_t *recv_len, cplat_error *)
            {
                sender->address = 0x0100007FU;
                sender->port = 0x3930U;
                *recv_len = POTR_PACKET_HEADER_SIZE;
                return CPLAT_OK;
            });
    ON_CALL(mock_porter, thread_recv_check_src_addr(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_check_src_addr() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_certificate_receive(_, _, _, _, _))
        .WillByDefault(Return(
            POTR_ERR_NOT_FOUND)); // [状態] - potr_internal_certificate_receive() から POTR_ERR_NOT_FOUND を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_authenticate_packet(_, _, _, _, _))
        .WillByDefault(Return(
            POTR_OK)); // [状態] - thread_recv_authenticate_packet() から POTR_OK を返すように既定動作を設定する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_trace_point_record_recv() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
    {
        InSequence sequence;
        // [Pre-Assert確認_正常系] - potr_internal_packet_parse() が 1 回呼び出されること。
        // [Pre-Assert手順] - potr_internal_packet_parse() から、ping_pkt を設定して POTR_OK を返す。
        EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
            .WillOnce(DoAll(SetArgPointee<0>(ping_pkt), Return(POTR_OK)));
        // [Pre-Assert確認_正常系] - thread_recv_dispatch_packet() が PING、0、ポートが 0x3930U の送信元、recv_buf、POTR_PACKET_HEADER_SIZE を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - thread_recv_dispatch_packet() から 1 を返す。
        EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, Field(&potr_packet::flags, POTR_FLAG_PING), 0,
                                                             Field(&cplat_ipv4_endpoint::port, 0x3930U), recv_buf,
                                                             POTR_PACKET_HEADER_SIZE))
            .WillOnce(Return(1));
        // [Pre-Assert確認_正常系] - thread_recv_wake_udp_interrupt_ping() が &ctx、1 を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, thread_recv_wake_udp_interrupt_ping(&ctx, 1)).Times(1);
    }
    // Act
    // [状態確認] - 受信スレッドの開始準備に成功すること。
    ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx));
    ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);          // [手順] - PING を受信するスレッド本体を同期実行する。

    // Assert
    EXPECT_EQ(2, poll_calls); // [確認_正常系] - poll_calls が 2 であること。
}

TEST(potrRecvThreadTest, poll_timeout_calls_peer_monitor)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 1;
    ctx.is_multi_peer = 1;
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    // [状態] - cplat_thread_create() から、スレッド本体と引数を捕捉し、スレッド ハンドルに nullptr を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            });
    // [状態] - thread_recv_slot_init_ctx() から、受信スロットを初期化して ctx を設定して戻るように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
        .WillByDefault(
            [](thread_recv_slot *slot, potr_context *context)
            {
                *slot = thread_recv_slot{};
                slot->ctx = context;
            });
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                ready[0] = 0;
                cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_TIMEOUT;
            }); // [状態] - スレッド本体を捕捉し、1 回の poll タイムアウト後に終了させる。
    // Pre-Assert
    EXPECT_CALL(mock_porter, thread_recv_health_check_peers(&ctx))
        .Times(1); // [Pre-Assert確認_正常系] - N:1 ではピア監視を 1 回呼び、それ以外では呼ばないこと。
    EXPECT_CALL(mock_porter, thread_recv_health_check_service(_))
        .Times(0); // [Pre-Assert確認_正常系] - 1:1 ではサービス監視を 1 回呼び、N:1 では呼ばないこと。
    // Act
    int actual_ret = potr_internal_comm_recv_thread_start(&ctx); // [手順] - 受信処理を準備する。
    ASSERT_NE(nullptr, entry);                                   // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                            // [手順] - 受信ループを同じスレッドで同期実行する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始準備に成功すること。
}

// UDP の受信ループが、周回ごとに停滞の確認、資源の反映、相手への要求の順で処理し、記録による抑制の間だけ待ち時間を 10 [ms] に抑えることの確認
// potr-req: id=POTR-TRACE-QUAL-002; uuid=2dcaf726-de2b-4d39-b02d-60269cd4d98c
TEST(potrRecvThreadTest, udp_loop_polls_trace_before_tick_and_limits_wait_while_suppressing)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.n_path = 1;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    ctx.flow_control = reinterpret_cast<struct potr_internal_flow_control *>(&ctx);
    ctx.flow_control_config.request_interval = cplat_timespan{0, 200000000};
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int suppressing = 0;
    std::vector<int64_t> waits;
    std::vector<std::string> order;
    // [状態] - 通信記録を使う multicast の受信者で、要求の再送周期を 200 [ms] とする。
    // [状態] - cplat_thread_create() から、スレッド本体と引数を捕捉し、スレッド ハンドルに nullptr を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            });
    // [状態] - thread_recv_slot_init_ctx() から、受信スロットを初期化して ctx を設定して戻るように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
        .WillByDefault(
            [](thread_recv_slot *slot, potr_context *context)
            {
                *slot = thread_recv_slot{};
                slot->ctx = context;
            });
    // [状態] - cplat_socket_watch_wait_readable_multi() から、待ち時間を記録し、1 回目の後に抑制を始め、2 回目で受信ループを停止して CPLAT_ERR_TIMEOUT を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan timeout,
                unsigned char *, cplat_error *)
            {
                waits.push_back(timeout.tv_sec * INT64_C(1000) + timeout.tv_nsec / INT64_C(1000000));
                if (waits.size() == 2U)
                {
                    cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                }
                suppressing = 1;
                return CPLAT_ERR_TIMEOUT;
            });
    ON_CALL(mock_porter, potr_internal_trace_recorder_is_suppressing(ctx.trace_recorder))
        .WillByDefault([&suppressing](const potr_internal_trace_recorder *)
                       { return suppressing; }); // [状態] - 記録による抑制の状態を suppressing で制御する。
    // [状態] - 停滞の確認、資源の反映、相手への要求の呼び出しの順を記録する。
    ON_CALL(mock_porter, potr_internal_trace_recorder_poll(ctx.trace_recorder))
        .WillByDefault([&order](potr_internal_trace_recorder *) { order.push_back("poll"); });
    // [状態] - potr_internal_flow_control_sync_trace_resource() の呼び出しを、"resource" として記録する。
    ON_CALL(mock_porter, potr_internal_flow_control_sync_trace_resource(&ctx, _))
        .WillByDefault([&order](potr_context *, cplat_monotonic_time) { order.push_back("resource"); });
    // [状態] - potr_internal_flow_control_tick() の呼び出しを、"tick" として記録する。
    ON_CALL(mock_porter, potr_internal_flow_control_tick(&ctx, _))
        .WillByDefault([&order](potr_context *, cplat_monotonic_time) { order.push_back("tick"); });
    // Pre-Assert
    // Act
    // [状態確認] - 受信スレッドの開始準備に成功すること。
    ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx));
    ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);          // [手順] - 受信ループを 2 周、同じスレッドで同期実行する。
    // Assert
    // [確認_正常系] - 待ち時間が、抑制していない間は 200 [ms]、抑制している間は 10 [ms] であること。
    EXPECT_EQ((std::vector<int64_t>{200, 10}), waits);
    // [確認_正常系] - どの周回でも、停滞の確認、資源の反映、相手への要求の順であること。
    EXPECT_EQ((std::vector<std::string>{"poll", "resource", "tick", "poll", "resource", "tick"}), order);
}

// multicast の送信者の受信ループが、周回ごとに監視対象の一覧の送出を判定し、次の送出の時刻までに待機を抑えることの確認
TEST(potrRecvThreadTest, multicast_sender_loop_calls_monitor_tick)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.n_path = 1;
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    cplat_timespan waited = cplat_timespan_zero();
    // [状態] - cplat_thread_create() から、スレッド本体と引数を捕捉し、スレッド ハンドルに nullptr を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            });
    // [状態] - thread_recv_slot_init_ctx() から、受信スロットを初期化して ctx を設定して戻るように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
        .WillByDefault(
            [](thread_recv_slot *slot, potr_context *context)
            {
                *slot = thread_recv_slot{};
                slot->ctx = context;
            });
    // [状態] - cplat_monotonic_time_now() から、単調時刻に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });
    // [状態] - スレッド本体を捕捉し、時刻 1000 で 1 回の poll タイムアウト後に終了させ、待機の上限を記録する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan timeout,
                unsigned char *ready, cplat_error *)
            {
                waited = timeout;
                ready[0] = 0;
                cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_TIMEOUT;
            });
    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_flow_control_monitor_tick() が 1 秒の単調時刻で 1 回呼び出されること。
    // [Pre-Assert手順] - 次の周期の送出を 1 秒後の 30 [ms] に予定する。
    EXPECT_CALL(mock_porter,
                potr_internal_flow_control_monitor_tick(
                    &ctx, Truly([](cplat_monotonic_time now) { return now.tv_sec == 1 && now.tv_nsec == 0; })))
        .WillOnce(
            [](potr_context *context, cplat_monotonic_time now)
            {
                const cplat_timespan delay = {0, 30000000};
                cplat_monotonic_time next_at;
                if (cplat_monotonic_time_add_timespan(&now, &delay, &next_at) != CPLAT_OK)
                {
                    return POTR_ERR_IO;
                }
                potr_internal_optional_monotonic_time_set(&context->flow_monitor_next_at, next_at);
                return POTR_OK;
            });
    // Act
    int actual_ret = potr_internal_comm_recv_thread_start(&ctx); // [手順] - 受信処理を準備する。
    ASSERT_NE(nullptr, entry);                                   // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                            // [手順] - 受信ループを同じスレッドで同期実行する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始準備に成功すること。
    // [確認_正常系] - 次の送出までの 30 [ms] を待つこと。
    EXPECT_TRUE(waited.tv_sec == 0 && waited.tv_nsec == 30000000);
}

// multicast の受信者の受信ループは、監視対象の一覧を送出しないことの確認
TEST(potrRecvThreadTest, receiver_loop_does_not_call_monitor_tick)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.n_path = 1;
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    // [状態] - cplat_thread_create() から、スレッド本体と引数を捕捉し、スレッド ハンドルに nullptr を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            });
    // [状態] - thread_recv_slot_init_ctx() から、受信スロットを初期化して ctx を設定して戻るように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
        .WillByDefault(
            [](thread_recv_slot *slot, potr_context *context)
            {
                *slot = thread_recv_slot{};
                slot->ctx = context;
            });
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                ready[0] = 0;
                cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_TIMEOUT;
            }); // [状態] - スレッド本体を捕捉し、1 回の poll タイムアウト後に終了させる。
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_flow_control_monitor_tick(_, _))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_flow_control_monitor_tick() が呼び出されないこと。
    // Act
    int actual_ret = potr_internal_comm_recv_thread_start(&ctx); // [手順] - 受信処理を準備する。
    ASSERT_NE(nullptr, entry);                                   // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                            // [手順] - 受信ループを同じスレッドで同期実行する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始準備に成功すること。
}

// N:1 モードで遅いピアとして拒否中のセッションからの PING と DATA を破棄し、ピアを作らないことの確認
TEST(potrRecvThreadTest, n1_drops_ping_and_data_from_rejected_slow_peer_without_creating_peer)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    uint8_t recv_buf[POTR_PACKET_HEADER_SIZE + 64U + 1U] = {};
    cplat_local_lock *lock = reinterpret_cast<cplat_local_lock *>(0x200);
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.service.service_id = 10;
    ctx.global.max_payload = 64U;
    ctx.n_path = 1;
    ctx.is_multi_peer = 1;
    ctx.peers_mutex = lock;
    ctx.sock[0] = (cplat_socket)1;
    ctx.recv_buf = recv_buf;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int poll_calls = 0;
    potr_packet ping_pkt = {};
    ping_pkt.service_id = 10;
    ping_pkt.session_id = 301U;
    ping_pkt.session_tv_sec = 500;
    ping_pkt.session_tv_nsec = 600;
    ping_pkt.flags = POTR_FLAG_PING;
    potr_packet data_pkt = ping_pkt;
    data_pkt.flags = POTR_FLAG_DATA;
    // [状態] - N:1 サーバーで、拒否中の未知セッション (301, 500.600) から PING と DATA を順に受信する条件を用意する。
    // [状態] - cplat_thread_create() から、スレッド本体と引数を捕捉し、スレッド ハンドルに nullptr を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            });
    // [状態] - cplat_monotonic_time_now() から、単調時刻に 1 秒 500000000 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 500000000};
                return CPLAT_OK;
            });
    // [状態] - cplat_socket_watch_wait_readable_multi() から、2 回目までは ready[0] に 1 を設定して CPLAT_OK を返し、3 回目以降は受信ループを停止して CPLAT_ERR_TIMEOUT を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                poll_calls++;
                if (poll_calls <= 3)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                }
                cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_TIMEOUT;
            });
    // [状態] - cplat_socket_recvfrom() から、送信元アドレスと受信長 POTR_PACKET_HEADER_SIZE を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_recvfrom(_, _, _, _, _, _))
        .WillByDefault(
            [](cplat_socket, void *, size_t, cplat_ipv4_endpoint *sender, size_t *recv_len, cplat_error *)
            {
                sender->address = 0x0100007FU;
                sender->port = 0x3930U;
                *recv_len = POTR_PACKET_HEADER_SIZE;
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_local_lock_lock(lock, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(lock))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_check_src_addr(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_check_src_addr() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_certificate_receive(_, _, _, _, _))
        .WillByDefault(Return(
            POTR_ERR_NOT_FOUND)); // [状態] - potr_internal_certificate_receive() から POTR_ERR_NOT_FOUND を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_authenticate_packet(_, _, _, _, _))
        .WillByDefault(Return(
            POTR_OK)); // [状態] - thread_recv_authenticate_packet() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_find_by_session(_, _, _))
        .WillByDefault(Return(
            nullptr)); // [状態] - potr_internal_peer_find_by_session() から nullptr を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_refused(_, _, _, _))
        .WillByDefault(
            Return(0)); // [状態] - potr_internal_flow_control_refused() から 0 を返すように既定動作を設定する。
    // [状態] - potr_internal_flow_control_slow_peer_rejected_locked() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_slow_peer_rejected_locked(&ctx, 301U, _, _))
        .WillByDefault(Return(1));
    data_pkt.session_id = 302U;
    potr_packet refused_data = data_pkt;
    refused_data.session_id = 301U;
    // [状態] - セッション 301 は拒否期間中、302 は未登録とする。
    ON_CALL(mock_porter, potr_internal_flow_control_slow_peer_rejected_locked(&ctx, 302U, _, _))
        .WillByDefault(Return(0));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_flow_control_slow_peer_rejected_locked() が &ctx、302U を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_slow_peer_rejected_locked(&ctx, 302U, _, _)).Times(1);
    {
        InSequence order;
        // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が &ctx、0、recv_buf、POTR_PACKET_HEADER_SIZE、POTR_TRACE_DISCARD_REFUSED を指定して 2 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, recv_buf, POTR_PACKET_HEADER_SIZE, _, _,
                                                                       POTR_TRACE_DISCARD_REFUSED))
            .Times(2);
        // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が &ctx、0、recv_buf、POTR_PACKET_HEADER_SIZE、POTR_TRACE_DISCARD_SESSION を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, recv_buf, POTR_PACKET_HEADER_SIZE, _, _,
                                                                       POTR_TRACE_DISCARD_SESSION))
            .Times(1);
    }
    // [Pre-Assert確認_正常系] - potr_internal_packet_parse() が 3 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_packet_parse() から 1 回目は ping_pkt、2 回目は refused_data、3 回目は data_pkt を設定して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillOnce(DoAll(SetArgPointee<0>(ping_pkt), Return(POTR_OK)))
        .WillOnce(DoAll(SetArgPointee<0>(refused_data), Return(POTR_OK)))
        .WillOnce(DoAll(SetArgPointee<0>(data_pkt), Return(POTR_OK)));
    // [Pre-Assert確認_正常系] - potr_internal_flow_control_slow_peer_rejected_locked() が &ctx、301U を指定して 2 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_slow_peer_rejected_locked(&ctx, 301U, _, _)).Times(2);
    // [Pre-Assert確認_正常系] - potr_internal_peer_create() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_peer_create(_, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - thread_recv_dispatch_packet() が呼び出されないこと。
    EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, _, _, _, _, _)).Times(0);
    // Act
    ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx)); // [状態確認] - 受信スレッド開始準備が成功すること。
    ASSERT_NE(nullptr, entry);                                      // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg); // [手順] - 受信ループを実行し、PING と DATA を処理する。
    // Assert
    EXPECT_EQ(4, poll_calls); // [確認_正常系] - poll_calls が 4 であること。
}

// N:1 モードで拒否期間を過ぎたセッションからの PING で新しいピアを作成することの確認
TEST(potrRecvThreadTest, n1_creates_peer_when_slow_peer_reject_expired)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    potr_internal_peer_context new_peer = {};
    uint8_t recv_buf[POTR_PACKET_HEADER_SIZE + 64U + 1U] = {};
    cplat_local_lock *lock = reinterpret_cast<cplat_local_lock *>(0x200);
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.service.service_id = 10;
    ctx.global.max_payload = 32U;
    ctx.n_path = 1;
    ctx.is_multi_peer = 1;
    ctx.peers_mutex = lock;
    ctx.sock[0] = (cplat_socket)1;
    ctx.recv_buf = recv_buf;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    new_peer.peer_id = 5U;
    new_peer.active = 1;
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int poll_calls = 0;
    potr_packet ping_pkt = {};
    ping_pkt.service_id = 10;
    ping_pkt.session_id = 301U;
    ping_pkt.session_tv_sec = 500;
    ping_pkt.session_tv_nsec = 600;
    ping_pkt.flags = POTR_FLAG_PING;
    // [状態] - N:1 サーバーで、拒否期間を過ぎた未知セッション (301, 500.600) から PING を受信する条件を用意する。
    // [状態] - cplat_thread_create() から、スレッド本体と引数を捕捉し、スレッド ハンドルに nullptr を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            });
    // [状態] - cplat_monotonic_time_now() から、単調時刻に 4 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{4, 0};
                return CPLAT_OK;
            });
    // [状態] - cplat_socket_watch_wait_readable_multi() から、1 回目は ready[0] に 1 を設定して CPLAT_OK を返し、2 回目以降は受信ループを停止して CPLAT_ERR_TIMEOUT を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                poll_calls++;
                if (poll_calls == 1)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                }
                cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_TIMEOUT;
            });
    // [状態] - cplat_socket_recvfrom() から、送信元アドレスと受信長 POTR_PACKET_HEADER_SIZE を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_recvfrom(_, _, _, _, _, _))
        .WillByDefault(
            [](cplat_socket, void *, size_t, cplat_ipv4_endpoint *sender, size_t *recv_len, cplat_error *)
            {
                sender->address = 0x0100007FU;
                sender->port = 0x3930U;
                *recv_len = POTR_PACKET_HEADER_SIZE;
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_local_lock_lock(lock, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(lock))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_check_src_addr(_, _))
        .WillByDefault(Return(1)); // [状態] - thread_recv_check_src_addr() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_certificate_receive(_, _, _, _, _))
        .WillByDefault(Return(
            POTR_ERR_NOT_FOUND)); // [状態] - potr_internal_certificate_receive() から POTR_ERR_NOT_FOUND を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_authenticate_packet(_, _, _, _, _))
        .WillByDefault(Return(
            POTR_OK)); // [状態] - thread_recv_authenticate_packet() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_find_by_session(_, _, _))
        .WillByDefault(Return(
            nullptr)); // [状態] - potr_internal_peer_find_by_session() から nullptr を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_refused(_, _, _, _))
        .WillByDefault(
            Return(0)); // [状態] - potr_internal_flow_control_refused() から 0 を返すように既定動作を設定する。
    // [状態] - potr_internal_flow_control_slow_peer_rejected_locked() から 0 を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_slow_peer_rejected_locked(&ctx, 301U, _, _))
        .WillByDefault(Return(0));
    ON_CALL(mock_porter, thread_recv_replay_packet(_, _, _))
        .WillByDefault(
            Return(POTR_OK)); // [状態] - thread_recv_replay_packet() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_dispatch_packet(_, _, _, _, _, _))
        .WillByDefault(Return(0)); // [状態] - thread_recv_dispatch_packet() から 0 を返すように既定動作を設定する。
    // [状態] - thread_recv_slot_init_peer() から、スロットを 0 で初期化し、コンテキスト、ピア、ピア ID を設定するように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_init_peer(_, _, _))
        .WillByDefault(
            [](thread_recv_slot *slot, potr_context *slot_ctx, potr_internal_peer_context *peer)
            {
                *slot = thread_recv_slot{};
                slot->ctx = slot_ctx;
                slot->peer = peer;
                slot->peer_id = peer->peer_id;
            });
    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_trace_point_record_recv() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - potr_internal_packet_parse() が 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_packet_parse() から、ping_pkt を設定して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillOnce(DoAll(SetArgPointee<0>(ping_pkt), Return(POTR_OK)));
    // [Pre-Assert確認_正常系] - potr_internal_peer_create() が &ctx、0 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_peer_create() から &new_peer を返す。
    EXPECT_CALL(mock_porter, potr_internal_peer_create(&ctx, _, 0)).WillOnce(Return(&new_peer));
    // [Pre-Assert確認_正常系] - 新しいピアの受信ウィンドウを、max_payload の 32 ではなく、受信容量の 64 で初期化すること。
    EXPECT_CALL(mock_porter, potr_internal_window_init(&new_peer.recv_window, _, _, 64U)).Times(1);
    {
        InSequence sequence;
        // [Pre-Assert確認_正常系] - thread_recv_dispatch_packet() が PING、0、ポートが 0x3930U の送信元、recv_buf、POTR_PACKET_HEADER_SIZE を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - thread_recv_dispatch_packet() から 1 を返す。
        EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, Field(&potr_packet::flags, POTR_FLAG_PING), 0,
                                                             Field(&cplat_ipv4_endpoint::port, 0x3930U), recv_buf,
                                                             POTR_PACKET_HEADER_SIZE))
            .WillOnce(Return(1));
        // [Pre-Assert確認_正常系] - cplat_local_lock_unlock() が lock を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(lock)).Times(1);
        // [Pre-Assert確認_正常系] - thread_recv_wake_udp_interrupt_ping() が &ctx、1 を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, thread_recv_wake_udp_interrupt_ping(&ctx, 1)).Times(1);
    }
    // Act
    ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx)); // [状態確認] - 受信スレッド開始準備が成功すること。
    ASSERT_NE(nullptr, entry);                                      // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                               // [手順] - 受信ループを実行し、PING を処理する。
    // Assert
    EXPECT_EQ(301U, new_peer.peer_session_id); // [確認_正常系] - new_peer.peer_session_id が 301U であること。
    EXPECT_EQ(1, new_peer.peer_session_known); // [確認_正常系] - new_peer.peer_session_known が 1 であること。
}

// UDP 受信で ready 後の WOULD_BLOCK と 0 byte データグラムを異常終了せず無視し、解除で抜けることの確認
TEST(potrRecvThreadTest, udp_ready_would_block_zero_byte_and_cancel)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    uint8_t recv_buf[POTR_PACKET_HEADER_SIZE + 64U + 1U] = {};
    int watch_tok = 0;
    int cancel_tok = 0;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.global.max_payload = 64U;
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(1);
    ctx.udp_watch[0] = reinterpret_cast<cplat_socket_watch *>(&watch_tok);
    ctx.recv_cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_tok);
    ctx.recv_buf = recv_buf;
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int poll_calls = 0;

    // [状態] - cplat_thread_create() から、スレッド本体と引数を捕捉し、スレッド ハンドルに nullptr を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            });
    // [状態] - thread_recv_slot_init_ctx() から、受信スロットを初期化して ctx を設定して戻るように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
        .WillByDefault(
            [](thread_recv_slot *slot, potr_context *context)
            {
                *slot = thread_recv_slot{};
                slot->ctx = context;
            });
    // [状態] - cplat_socket_watch_wait_readable_multi() から、2 回目までは ready[0] に 1 を設定して CPLAT_OK を返し、3 回目以降は CPLAT_ERR_CANCELED を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, ctx.recv_cancel, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                poll_calls++;
                if (poll_calls <= 2)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                }
                return CPLAT_ERR_CANCELED;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_recvfrom() が 1 を指定して 2 回呼び出されること。
    // [Pre-Assert手順] - cplat_socket_recvfrom() から 1 回目は CPLAT_ERR_WOULD_BLOCK を返し、2 回目は受信長に 0 を設定して CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_recvfrom(static_cast<cplat_socket>(1), _, _, _, _, _))
        .WillOnce(Return(CPLAT_ERR_WOULD_BLOCK))
        .WillOnce(
            [](cplat_socket, void *, size_t, cplat_ipv4_endpoint *, size_t *recv_len, cplat_error *)
            {
                *recv_len = 0U;
                return CPLAT_OK;
            });
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_packet_parse() が呼び出されないこと。

    // Act
    // [手順] - 受信処理を準備する。
    // [状態確認] - potr_internal_comm_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx));
    ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);          // [手順] - 受信ループを同じスレッドで同期実行する。

    // Assert
    EXPECT_EQ(3, poll_calls); // [確認_正常系] - WOULD_BLOCK と 0 byte を通過し、3 回目の解除で終了すること。
}

// 双方向の送信者の役割で、認証の失敗とリプレイだけを記録し、再送要求と DATA を振り分けへ渡すことの確認
TEST(potrRecvThreadTest, sender_records_validation_failures_and_dispatches_nack_and_data)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    uint8_t wire[POTR_PACKET_HEADER_SIZE + 64U] = {};
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.service.service_id = 10;
    ctx.global.max_payload = 64U;
    ctx.n_path = 1;
    ctx.sock[0] = (cplat_socket)1;
    ctx.recv_buf = wire;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    cplat_thread_fn entry = nullptr;
    int received = 0;
    // [状態] - 受信スレッドの入口を保存する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(nullptr), SaveArg<1>(&entry), Return(CPLAT_OK)));
    // [状態] - 4 件の受信後に停止する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                if (received == 4)
                {
                    cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                    return CPLAT_ERR_TIMEOUT;
                }
                ready[0] = 1U;
                return CPLAT_OK;
            });
    // [状態] - 受信長を sizeof(wire) に設定し、CPLAT_OK を返す。
    ON_CALL(mock_cplat, cplat_socket_recvfrom(_, _, _, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<4>(sizeof(wire)), Return(CPLAT_OK)));
    // [状態] - 送信元の検査で 1 を返す。
    ON_CALL(mock_porter, thread_recv_check_src_addr(_, _)).WillByDefault(Return(1));
    // [状態] - 証明書の処理で POTR_ERR_NOT_FOUND を返す。
    ON_CALL(mock_porter, potr_internal_certificate_receive(_, _, _, _, _)).WillByDefault(Return(POTR_ERR_NOT_FOUND));
    // [状態] - サービスのスロットにコンテキストを設定する。
    ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
        .WillByDefault([](thread_recv_slot *slot, potr_context *context) { slot->ctx = context; });
    const uint8_t accepted_counter[POTR_NACK_PAYLOAD_SIZE] = {};
    // [状態] - 3 件目を NACK、ほかを DATA として解析する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(
            [&](potr_packet *pkt, const void *, size_t)
            {
                *pkt = {};
                pkt->service_id = 10;
                pkt->flags = POTR_FLAG_DATA;
                if (++received == 3)
                {
                    pkt->flags = POTR_FLAG_NACK;
                    pkt->payload = accepted_counter;
                    pkt->payload_size = POTR_NACK_PAYLOAD_SIZE;
                }
                return POTR_OK;
            });
    // [状態] - 1 件目だけ認証に失敗する。
    ON_CALL(mock_porter, thread_recv_authenticate_packet(_, _, _, _, _))
        .WillByDefault(
            [&](auto...)
            {
                if (received == 1)
                {
                    return POTR_ERR_UNKNOWN;
                }
                return POTR_OK;
            });
    // [状態] - 2 件目だけリプレイ検査に失敗する。
    ON_CALL(mock_porter, thread_recv_replay_packet(_, _, _))
        .WillByDefault(
            [&](auto...)
            {
                if (received == 2)
                {
                    return POTR_ERR_UNKNOWN;
                }
                return POTR_OK;
            });

    // Pre-Assert
    InSequence order;
    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、POTR_TRACE_DISCARD_AUTHENTICATION を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), _, _,
                                                                   POTR_TRACE_DISCARD_AUTHENTICATION))
        .Times(1);
    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、POTR_TRACE_DISCARD_REPLAY を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter,
                potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire), _, _, POTR_TRACE_DISCARD_REPLAY))
        .Times(1);
    // [Pre-Assert確認_正常系] - thread_recv_dispatch_packet() が NACK、0、wire、sizeof(wire) を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter,
                thread_recv_dispatch_packet(_, Field(&potr_packet::flags, POTR_FLAG_NACK), 0, _, wire, sizeof(wire)))
        .Times(1);
    // [Pre-Assert確認_正常系] - thread_recv_dispatch_packet() が DATA、0、wire、sizeof(wire) を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter,
                thread_recv_dispatch_packet(_, Field(&potr_packet::flags, POTR_FLAG_DATA), 0, _, wire, sizeof(wire)))
        .Times(1);

    // Act
    // [状態確認] - potr_internal_comm_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx));
    ASSERT_NE(nullptr, entry); // [状態確認] - entry が nullptr 以外であること。
    entry(&ctx);               // [手順] - 受信スレッドを同期実行する。

    // Assert
    EXPECT_EQ(4, received); // [確認_正常系] - received が 4 であること。
}

// [サブ手順 名前=potrRecvThreadTest.PrepareDatagram]
static void prepare_datagram(Mock_cplat &mock_cplat, Mock_porter &mock_porter, potr_context &ctx, uint8_t *wire,
                             uint16_t flags, cplat_thread_fn &entry)
{
    // [状態] - 経路 0 で 1 件だけ受信し、通信記録を有効にする。
    ctx.service.service_id = 10;
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(1);
    ctx.recv_buf = wire;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    potr_packet pkt = {};
    pkt.service_id = ctx.service.service_id;
    pkt.session_id = 42U;
    pkt.flags = flags;
    // [状態] - cplat_thread_create() から、entry にスレッド本体を保存して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(nullptr), SaveArg<1>(&entry), Return(CPLAT_OK)));
    // [状態] - cplat_socket_watch_wait_readable_multi() から、経路 0 を受信可能にして CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<4>(static_cast<unsigned char>(1U)), Return(CPLAT_OK)));
    // [状態] - cplat_socket_recvfrom() から、受信長を設定し、次の周回を止めて CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_recvfrom(_, _, _, _, _, _))
        .WillByDefault(WithArg<4>(
            [&ctx](size_t *recv_len)
            {
                *recv_len = POTR_PACKET_HEADER_SIZE;
                cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_OK;
            }));
    // [状態] - potr_internal_packet_parse() から、pkt を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, wire, POTR_PACKET_HEADER_SIZE))
        .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));
    // [状態] - thread_recv_check_src_addr() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_check_src_addr(_, _)).WillByDefault(Return(1));
    // [状態] - thread_recv_slot_init_ctx() でサービス用スロットに ctx を設定するように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
        .WillByDefault(
            [](thread_recv_slot *slot, potr_context *context)
            {
                *slot = {};
                slot->ctx = context;
            });
}
// [サブ手順終了]

// [サブ手順 名前=potrRecvThreadTest.ReceiveDatagram]
static void receive_datagram(potr_context &ctx, cplat_thread_fn &entry)
{
    // [状態確認] - potr_internal_comm_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx));
    ASSERT_NE(nullptr, entry); // [状態確認] - entry が nullptr 以外であること。
    entry(&ctx);               // [手順] - 受信スレッドを同期実行する。
}
// [サブ手順終了]

// サービス ID の違うパケットと、送信元アドレスが条件に合わないパケットを、認証の処理へ渡さずに、それぞれの理由で 1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(potrRecvThreadTest, service_and_source_mismatch_are_recorded_once)
{
    // Arrange
    struct Case
    {
        potr_type type;
        potr_role role;
        int source_allowed;  // 送信元の検査の結果
        int expected_result; // 記録する結果
        int64_t service_id;  // 自分のサービス ID。届くパケットのサービス ID は 10 とする
    };
    // [状態] - 片方向と双方向 1 対 1 の受信側、N 対 1 のサーバー、片方向の送信側に、サービス ID が違うパケットと、送信元アドレスが条件に合わないパケットが届く 8 条件を用意する。
    const Case cases[] = {
        {POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER, 1, POTR_TRACE_DISCARD_SERVICE_MISMATCH, 11},
        {POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER, 0, POTR_TRACE_DISCARD_SOURCE_MISMATCH, 10},
        {POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_RECEIVER, 1, POTR_TRACE_DISCARD_SERVICE_MISMATCH, 11},
        {POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_RECEIVER, 0, POTR_TRACE_DISCARD_SOURCE_MISMATCH, 10},
        {POTR_TYPE_UNICAST_BIDIR_N1, POTR_ROLE_RECEIVER, 1, POTR_TRACE_DISCARD_SERVICE_MISMATCH, 11},
        {POTR_TYPE_UNICAST_BIDIR_N1, POTR_ROLE_RECEIVER, 0, POTR_TRACE_DISCARD_SOURCE_MISMATCH, 10},
        {POTR_TYPE_UNICAST, POTR_ROLE_SENDER, 1, POTR_TRACE_DISCARD_SERVICE_MISMATCH, 11},
        {POTR_TYPE_UNICAST, POTR_ROLE_SENDER, 0, POTR_TRACE_DISCARD_SOURCE_MISMATCH, 10},
    };
    for (const auto &item : cases)
    {
        SCOPED_TRACE(Message() << "type " << item.type << ", role " << item.role << ", expected_result "
                               << item.expected_result);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.recv_payload_capacity = 64U;
        ctx.role = item.role;
        ctx.service.type = item.type;
        if (item.type == POTR_TYPE_UNICAST_BIDIR_N1)
        {
            ctx.is_multi_peer = 1;
        }
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        cplat_thread_fn entry = nullptr;
        prepare_datagram(mock_cplat, mock_porter, ctx, wire, POTR_FLAG_PING,
                         entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareDatagram 回数=8]
        ctx.service.service_id = item.service_id;
        // [状態] - thread_recv_check_src_addr() から、条件ごとの source_allowed を返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_check_src_addr(&ctx, _)).WillByDefault(Return(item.source_allowed));

        // Pre-Assert
        // [Pre-Assert確認_異常系 回数=8] - 認証の処理の thread_recv_authenticate_packet() が呼び出されないこと。
        EXPECT_CALL(mock_porter, thread_recv_authenticate_packet(_, _, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=8] - thread_recv_dispatch_packet() が呼び出されないこと。
        EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, _, _, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=8] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=8] - potr_internal_trace_point_record_recv() が、条件ごとの expected_result を指定して 1 回だけ呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire),
                                                                       Field(&potr_packet::flags, POTR_FLAG_PING),
                                                                       NotNull(), item.expected_result))
            .Times(1);

        // Act
        receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=8]

        // Assert
    }
}

// 片方向の送信者は制御パケットを処理する前に記録し、RAW では、どの種別も受け取らない入力として、記録だけを行うことの確認
TEST(potrRecvThreadTest, oneway_sender_records_before_handling)
{
    // Arrange
    // [状態] - 片方向 UDP の 3 種と各 RAW で REPORT、FLOW_CONTROL、NACK を 1 件ずつ受信する。
    const uint16_t inputs[] = {POTR_FLAG_REPORT, POTR_FLAG_FLOW_CONTROL, POTR_FLAG_NACK};
    for (const auto type : {POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST, POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST_RAW,
                            POTR_TYPE_BROADCAST_RAW, POTR_TYPE_UNICAST_RAW})
    {
        for (const auto flags : inputs)
        {
            SCOPED_TRACE(Message() << "type " << type << ", flags " << flags);
            NiceMock<Mock_cplat> mock_cplat;
            NiceMock<Mock_porter> mock_porter;
            potr_context ctx = {};
            ctx.recv_payload_capacity = 64U;
            // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
            porter_test_owned_lock window_lock(&ctx.send_window_mutex);
            ctx.role = POTR_ROLE_SENDER;
            ctx.service.type = type;
            uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
            cplat_thread_fn entry = nullptr;
            prepare_datagram(mock_cplat, mock_porter, ctx, wire, flags,
                             entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareDatagram 回数=6*3]

            // 受信者表の更新は実関数で行うため、どの種別にも形式の正しいペイロードを持たせる。
            uint8_t payload[POTR_NACK_PAYLOAD_SIZE] = {};
            ctx.tx_session.next_counter_lo = 1U; // [状態] - NACK に載せる送出番号 0 を使用済みとする。
            potr_packet pkt = {};
            pkt.service_id = ctx.service.service_id;
            pkt.session_id = 42U;
            pkt.flags = flags;
            if (flags == POTR_FLAG_REPORT)
            {
                pkt.payload = payload;
                pkt.payload_size = static_cast<uint16_t>(POTR_MAX_PATH);
            }
            else if (flags == POTR_FLAG_FLOW_CONTROL)
            {
                payload[POTR_FLOW_CTRL_OFF_STATE] = static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_SUPPRESS);
                payload[POTR_FLOW_CTRL_OFF_REASONS] = static_cast<uint8_t>(POTR_FLOW_CONTROL_REASON_CAPACITY);
                pkt.payload = payload;
                pkt.payload_size = static_cast<uint16_t>(POTR_FLOW_CONTROL_PAYLOAD_SIZE);
            }
            else
            {
                pkt.payload = payload;
                pkt.payload_size = POTR_NACK_PAYLOAD_SIZE;
            }
            // [状態] - potr_internal_packet_parse() から、受信した種別に合うペイロードを持つ pkt を設定して POTR_OK を返すように既定動作を設定する。
            ON_CALL(mock_porter, potr_internal_packet_parse(_, wire, POTR_PACKET_HEADER_SIZE))
                .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));
            int pending_at_record = -1;
            const bool raw =
                type == POTR_TYPE_MULTICAST_RAW || type == POTR_TYPE_BROADCAST_RAW || type == POTR_TYPE_UNICAST_RAW;
            // 片方向 UNICAST は、リプレイ検査で新しい受信者を登録した時点 (記録の前) に抑制の判定を要求する。
            // FLOW_CONTROL は、記録の後の処理で抑制の判定を要求する。
            const int expected_pending_at_record =
                (type == POTR_TYPE_UNICAST && flags != POTR_FLAG_FLOW_CONTROL) ? 1 : 0;
            const int expected_pending = (!raw && flags == POTR_FLAG_FLOW_CONTROL) ? 1 : expected_pending_at_record;
            int expected_result = static_cast<int>(POTR_TRACE_RESULT_OK);
            if (raw)
            {
                expected_result = static_cast<int>(POTR_TRACE_DISCARD_MALFORMED);
            }

            // Pre-Assert
            // [Pre-Assert確認_正常系 回数=6*3] - thread_recv_dispatch_packet() が呼び出されないこと。
            EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, _, _, _, _, _)).Times(0);
            InSequence order;
            if (!raw)
            {
                // [Pre-Assert確認_正常系 回数=3*3] - potr_internal_path_group_select() が &ctx、nullptr を指定して 1 回呼び出されること。
                EXPECT_CALL(mock_porter, potr_internal_path_group_select(&ctx, nullptr, _)).Times(1);
            }
            // [Pre-Assert確認_正常系 回数=6*3] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、flags と同じフラグのパケット、条件ごとの expected_result を指定して 1 回呼び出されること。
            // [Pre-Assert手順] - potr_internal_trace_point_record_recv() で記録時の抑制要求フラグを pending_at_record に保存する。
            EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire),
                                                                           Field(&potr_packet::flags, flags), _,
                                                                           expected_result))
                .WillOnce(WithoutArgs(
                    [&]
                    {
                        pending_at_record =
                            cplat_atomic_load_i32(&ctx.flow_request_pending, CPLAT_MEMORY_ORDER_ACQUIRE);
                    }));
            if (raw)
            {
                // [Pre-Assert確認_正常系 回数=3*3] - potr_internal_send_queue_wake_flow() が呼び出されないこと。
                EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(_)).Times(0);
                // [Pre-Assert確認_正常系 回数=3*3] - thread_recv_window_on_nack() が呼び出されないこと。
                EXPECT_CALL(mock_porter, thread_recv_window_on_nack(_, _)).Times(0);
            }
            else if (flags == POTR_FLAG_NACK)
            {
                // [Pre-Assert確認_正常系 回数=3] - thread_recv_window_on_nack() が NACK を指定して 1 回呼び出されること。
                EXPECT_CALL(mock_porter, thread_recv_window_on_nack(_, Field(&potr_packet::flags, flags))).Times(1);
            }
            else
            {
                if (flags == POTR_FLAG_REPORT)
                {
                    // [Pre-Assert確認_正常系 回数=3] - 記録後に potr_internal_path_group_select() が &ctx、nullptr を指定して 1 回呼び出されること。
                    EXPECT_CALL(mock_porter, potr_internal_path_group_select(&ctx, nullptr, _)).Times(1);
                }
                // [Pre-Assert確認_正常系 回数=3*2] - potr_internal_send_queue_wake_flow() が &ctx.send_queue を指定して 1 回呼び出されること。
                EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(&ctx.send_queue)).Times(1);
            }

            // Act
            receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=6*3]

            // Assert
            // [確認_正常系 回数=6*3] - pending_at_record が expected_pending_at_record と一致すること。
            EXPECT_EQ(expected_pending_at_record, pending_at_record);
            // [確認_正常系 回数=6*3] - 処理後の cplat_atomic_load_i32() の戻り値が expected_pending と一致すること。
            EXPECT_EQ(expected_pending, cplat_atomic_load_i32(&ctx.flow_request_pending, CPLAT_MEMORY_ORDER_ACQUIRE));
            // [確認_正常系 回数=6*3] - ctx.receivers が nullptr 以外かどうかが、RAW でないかどうかと一致すること。
            EXPECT_EQ(!raw, ctx.receivers != nullptr);

            // Cleanup
            while (ctx.receivers != nullptr)
            {
                potr_internal_receiver *source = ctx.receivers;
                ctx.receivers = source->next;
                cplat_free(source);
            }
        }
    }
}

namespace
{
/** 破棄するフロー制御パケットを受けたときに記録する結果の条件です。 */
struct MalformedFlowControlCase
{
    potr_type type;
    int replay_result;   // リプレイの検査の戻り値 (片方向 UDP の送信者では使わない)
    int expected_result; // 記録する結果
};
} // namespace

// 形式が不正なフロー制御パケットを、片方向の送信者は解析できない入力として、リプレイの検査で破棄した場合はその理由で、1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(potrRecvThreadTest, malformed_flow_control_is_recorded_once_and_discarded)
{
    // Arrange
    // [状態] - 片方向 UDP の 3 種と RAW の 3 種の送信者、およびリプレイの検査で破棄する双方向 1 対 1 の送信者で、理由のない抑制の要求を 1 件ずつ受信する。
    const MalformedFlowControlCase cases[] = {
        {POTR_TYPE_UNICAST, POTR_OK, POTR_TRACE_DISCARD_MALFORMED},
        {POTR_TYPE_MULTICAST, POTR_OK, POTR_TRACE_DISCARD_MALFORMED},
        {POTR_TYPE_BROADCAST, POTR_OK, POTR_TRACE_DISCARD_MALFORMED},
        {POTR_TYPE_UNICAST_RAW, POTR_OK, POTR_TRACE_DISCARD_MALFORMED},
        {POTR_TYPE_MULTICAST_RAW, POTR_OK, POTR_TRACE_DISCARD_MALFORMED},
        {POTR_TYPE_BROADCAST_RAW, POTR_OK, POTR_TRACE_DISCARD_MALFORMED},
        {POTR_TYPE_UNICAST_BIDIR, POTR_ERR_PROTOCOL, POTR_TRACE_DISCARD_REPLAY},
    };
    for (const auto &item : cases)
    {
        SCOPED_TRACE(Message() << "type " << item.type);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.recv_payload_capacity = 64U;
        // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
        porter_test_owned_lock window_lock(&ctx.send_window_mutex);
        ctx.role = POTR_ROLE_SENDER;
        ctx.service.type = item.type;
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        cplat_thread_fn entry = nullptr;
        prepare_datagram(mock_cplat, mock_porter, ctx, wire, POTR_FLAG_FLOW_CONTROL,
                         entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareDatagram 回数=7]
        uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_SUPPRESS)};
        potr_packet pkt = {};
        pkt.service_id = ctx.service.service_id;
        pkt.session_id = 42U;
        pkt.flags = POTR_FLAG_FLOW_CONTROL;
        pkt.payload = payload;
        pkt.payload_size = static_cast<uint16_t>(POTR_FLOW_CONTROL_PAYLOAD_SIZE);
        // [状態] - potr_internal_packet_parse() から、理由が 0 の抑制の要求を設定して POTR_OK を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_packet_parse(_, wire, POTR_PACKET_HEADER_SIZE))
            .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));
        // [状態] - thread_recv_replay_packet() から、条件ごとの replay_result を返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_replay_packet(_, _, _)).WillByDefault(Return(item.replay_result));

        // Pre-Assert
        // [Pre-Assert確認_異常系 回数=7] - thread_recv_dispatch_packet() が呼び出されないこと。
        EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, _, _, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=7] - potr_internal_send_queue_wake_flow() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(_)).Times(0);
        // [Pre-Assert確認_異常系 回数=7] - potr_internal_trace_point_record_recv() が、条件ごとの expected_result を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(
                                     &ctx, 0, wire, sizeof(wire), Field(&potr_packet::flags, POTR_FLAG_FLOW_CONTROL), _,
                                     item.expected_result))
            .Times(1);

        // Act
        receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=7]

        // Assert
        EXPECT_EQ(nullptr, ctx.receivers); // [確認_異常系 回数=7] - 受信者を登録しないこと。
    }
}

// 片方向の送信者が、受け取らない種別、受け取らない状態のフロー制御パケット、形式が不正な受信報告と NACK を、再送攻撃の検出での破棄と区別して、1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(potrRecvThreadTest, oneway_sender_records_unreceivable_control_packets_as_malformed)
{
    // Arrange
    struct Input
    {
        const char *name;
        uint8_t payload[POTR_FLOW_CONTROL_MONITOR_HEADER_SIZE + POTR_FLOW_CONTROL_MONITOR_ENTRY_SIZE];
        uint16_t payload_size;
        uint32_t ack_num;
        uint16_t flags;
        uint8_t padding[2]; // 構造体の末尾を 4 バイト境界にそろえるためのパディング
    };
    // [状態] - 片方向 UDP の 3 種と各 RAW の送信者で、DATA、PING、FIN、REJECT、FIN_ACK、問い合わせ、監視対象の一覧、長さが不正な受信報告、
    //          状態の値が不正な受信報告、許可数が 0 なのに送出上限がある受信報告、ペイロードのない NACK、長さが 1 バイト違う NACK、
    //          まだ使っていない送出番号を示す NACK を 1 件ずつ受信する。
    const Input inputs[] = {
        {"data", {}, 0U, 0U, POTR_FLAG_DATA, {}},
        {"ping", {}, 0U, 0U, POTR_FLAG_PING, {}},
        {"fin", {}, 0U, 0U, POTR_FLAG_FIN, {}},
        {"reject", {}, 0U, 0U, POTR_FLAG_REJECT, {}},
        {"fin_ack", {}, 0U, 0U, POTR_FLAG_FIN_ACK, {}},
        {"query", {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_QUERY)}, 1U, 0U, POTR_FLAG_FLOW_CONTROL, {}},
        {"monitor",
         {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_MONITOR), 1U},
         static_cast<uint16_t>(POTR_FLOW_CONTROL_MONITOR_HEADER_SIZE + POTR_FLOW_CONTROL_MONITOR_ENTRY_SIZE),
         0U,
         POTR_FLAG_FLOW_CONTROL,
         {}},
        {"report_size", {}, static_cast<uint16_t>(POTR_MAX_PATH - 1U), 0U, POTR_FLAG_REPORT, {}},
        {"report_state", {0xFFU}, static_cast<uint16_t>(POTR_MAX_PATH), 0U, POTR_FLAG_REPORT, {}},
        {"report_limit", {}, static_cast<uint16_t>(POTR_MAX_PATH), 1U, POTR_FLAG_REPORT, {}},
        {"nack_empty", {}, 0U, 0U, POTR_FLAG_NACK, {}},

        /* 文字列の大きさの例外: size-minus-one - 1 バイト短いペイロードであり、文字列の長さではない。 */
        {"nack_short", {}, static_cast<uint16_t>(POTR_NACK_PAYLOAD_SIZE - 1U), 0U, POTR_FLAG_NACK, {}},
        {"nack_long", {}, static_cast<uint16_t>(POTR_NACK_PAYLOAD_SIZE + 1U), 0U, POTR_FLAG_NACK, {}},
        {"nack_unused_counter",
         {0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 1U},
         POTR_NACK_PAYLOAD_SIZE,
         0U,
         POTR_FLAG_NACK,
         {}},
    };
    for (const auto type : {POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST, POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST_RAW,
                            POTR_TYPE_BROADCAST_RAW, POTR_TYPE_UNICAST_RAW})
    {
        for (const auto &input : inputs)
        {
            SCOPED_TRACE(Message() << "type " << type << ", " << input.name);
            NiceMock<Mock_cplat> mock_cplat;
            NiceMock<Mock_porter> mock_porter;
            potr_context ctx = {};
            ctx.recv_payload_capacity = 64U;
            // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
            porter_test_owned_lock window_lock(&ctx.send_window_mutex);
            ctx.role = POTR_ROLE_SENDER;
            ctx.service.type = type;
            ctx.tx_session.next_counter_lo = 1U; // [状態] - 送出番号 0 だけを使用済みとする。
            uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
            cplat_thread_fn entry = nullptr;

            // [サブ手順参照 名前=potrRecvThreadTest.PrepareDatagram 回数=6*14]
            prepare_datagram(mock_cplat, mock_porter, ctx, wire, input.flags, entry);
            potr_packet pkt = {};
            pkt.service_id = ctx.service.service_id;
            pkt.session_id = 42U;
            pkt.flags = input.flags;
            pkt.ack_num = input.ack_num;
            pkt.payload = input.payload;
            pkt.payload_size = input.payload_size;
            // [状態] - potr_internal_packet_parse() から、条件ごとの pkt を設定して POTR_OK を返すように既定動作を設定する。
            ON_CALL(mock_porter, potr_internal_packet_parse(_, wire, POTR_PACKET_HEADER_SIZE))
                .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

            // Pre-Assert
            // [Pre-Assert確認_異常系 回数=6*14] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
            EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);

            // [Pre-Assert確認_異常系 回数=6*14] - potr_internal_trace_point_record_recv() が、POTR_TRACE_DISCARD_MALFORMED を指定して 1 回だけ呼び出されること。
            EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire),
                                                                           Field(&potr_packet::flags, input.flags), _,
                                                                           POTR_TRACE_DISCARD_MALFORMED))
                .Times(1);

            // [Pre-Assert確認_異常系 回数=6*14] - potr_internal_send_queue_wake_flow() が呼び出されないこと。
            EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(_)).Times(0);

            // [Pre-Assert確認_異常系 回数=6*14] - thread_recv_dispatch_packet() が呼び出されないこと。
            EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, _, _, _, _, _)).Times(0);

            // Act
            receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=6*14]

            // Assert
            EXPECT_EQ(nullptr, ctx.receivers); // [確認_異常系 回数=6*14] - 受信者を登録しないこと。
        }
    }
}

// 片方向の送信者が、受信者を登録できずに捨てた入力を、相手の数の上限と、資源の不足とに分けて、1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(potrRecvThreadTest, oneway_sender_records_peer_limit_and_resource_shortage_separately)
{
    // Arrange
    struct Case
    {
        const char *name;
        uint16_t flags;
        uint16_t max_peers;
        int select_result;   // 経路グループの選択の戻り値 (時計を読み取れない場合は POTR_ERR_IO)
        int fails_calloc;    // 受信者の項目の確保を失敗させるか
        int expected_result; // 記録する結果
    };
    // [状態] - 受信者 1 台を登録済みの unicast の送信者で、相手の数の上限、メモリの不足、時計の読み取りの失敗のために捨てる条件と、
    //          受け取らない種別を、時計の読み取りの失敗のために捨てる条件を用意する。
    const Case cases[] = {
        {"peer_limit", POTR_FLAG_NACK, 1U, POTR_OK, 0, POTR_TRACE_DISCARD_PEER_LIMIT},
        {"out_of_memory", POTR_FLAG_NACK, 2U, POTR_OK, 1, POTR_TRACE_DISCARD_RESOURCE},
        {"clock_failure", POTR_FLAG_NACK, 2U, POTR_ERR_IO, 0, POTR_TRACE_DISCARD_RESOURCE},
        {"clock_failure_of_unused_kind", POTR_FLAG_DATA, 2U, POTR_ERR_IO, 0, POTR_TRACE_DISCARD_RESOURCE},
    };
    for (const auto &item : cases)
    {
        SCOPED_TRACE(item.name);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        potr_internal_receiver registered = {};
        ctx.recv_payload_capacity = 64U;
        // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
        porter_test_owned_lock window_lock(&ctx.send_window_mutex);
        ctx.role = POTR_ROLE_SENDER;
        ctx.service.type = POTR_TYPE_UNICAST;
        ctx.service.max_peers = item.max_peers;
        registered.active = 1;
        registered.session_id = 7U;
        ctx.receivers = &registered;
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        cplat_thread_fn entry = nullptr;
        prepare_datagram(mock_cplat, mock_porter, ctx, wire, item.flags,
                         entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareDatagram 回数=4]
        const uint8_t accepted_counter[POTR_NACK_PAYLOAD_SIZE] = {};
        potr_packet pkt = {};
        pkt.service_id = ctx.service.service_id;
        pkt.session_id = 42U;
        pkt.flags = item.flags;
        pkt.payload = accepted_counter;
        pkt.payload_size = POTR_NACK_PAYLOAD_SIZE;
        ctx.tx_session.next_counter_lo = 1U;

        // [状態] - potr_internal_packet_parse() から、使用済みの送出番号 0 をペイロードに持つ pkt を設定して POTR_OK を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_packet_parse(_, wire, POTR_PACKET_HEADER_SIZE))
            .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));
        // [状態] - potr_internal_path_group_select() から、条件ごとの select_result を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_path_group_select(&ctx, nullptr, _))
            .WillByDefault(Return(item.select_result));
        if (item.fails_calloc != 0)
        {
            // [状態] - 受信者の項目を確保する cplat_calloc() から nullptr を返すように既定動作を設定する。
            ON_CALL(mock_cplat, cplat_calloc(1U, sizeof(potr_internal_receiver))).WillByDefault(Return(nullptr));
        }

        // Pre-Assert
        // [Pre-Assert確認_異常系 回数=4] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=4] - potr_internal_trace_point_record_recv() が、条件ごとの expected_result を指定して 1 回だけ呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire),
                                                                       Field(&potr_packet::flags, item.flags), _,
                                                                       item.expected_result))
            .Times(1);
        // [Pre-Assert確認_異常系 回数=4] - thread_recv_window_on_nack() が呼び出されないこと。
        EXPECT_CALL(mock_porter, thread_recv_window_on_nack(_, _)).Times(0);

        // Act
        receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=4]

        // Assert
        // [確認_異常系 回数=4] - 登録済みの受信者 1 台だけが残っていること。
        EXPECT_EQ(&registered, ctx.receivers);
        EXPECT_EQ(nullptr, registered.next); // [確認_異常系 回数=4] - 新しい受信者を登録していないこと。
    }
}

// 双方向 1 対 1 の送信者は受信記録を振り分け先に任せることの確認
TEST(potrRecvThreadTest, bidirectional_sender_delegates_recording)
{
    // Arrange
    // [状態] - 双方向 1 対 1 の送信者に FIN、REJECT、PING、FLOW_CONTROL を 1 件ずつ渡す。
    const uint16_t inputs[] = {POTR_FLAG_FIN, POTR_FLAG_REJECT, POTR_FLAG_PING, POTR_FLAG_FLOW_CONTROL};
    for (const auto flags : inputs)
    {
        SCOPED_TRACE(flags);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.recv_payload_capacity = 64U;
        ctx.role = POTR_ROLE_SENDER;
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        cplat_thread_fn entry = nullptr;
        prepare_datagram(mock_cplat, mock_porter, ctx, wire, flags,
                         entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareDatagram 回数=4]

        // Pre-Assert
        // [Pre-Assert確認_正常系 回数=4] - potr_internal_trace_point_record_recv() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
        // [Pre-Assert確認_正常系 回数=4] - thread_recv_dispatch_packet() が flags と同じフラグのパケット、0、nullptr 以外の送信元、wire、sizeof(wire) を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter,
                    thread_recv_dispatch_packet(_, Field(&potr_packet::flags, flags), 0, NotNull(), wire, sizeof(wire)))
            .Times(1);

        // Act
        receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=4]

        // Assert
    }
}

// N 対 1 で振り分け前に破棄した PING の理由を 1 件だけ記録することの確認
TEST(potrRecvThreadTest, n1_records_validation_failures_before_dispatch)
{
    // Arrange
    // [状態] - 認証失敗、登録済みピアのリプレイ、未登録ピアの流量制御による拒否を個別に起こす。
    for (const auto result : {POTR_TRACE_DISCARD_AUTHENTICATION, POTR_TRACE_DISCARD_REPLAY, POTR_TRACE_DISCARD_REFUSED})
    {
        SCOPED_TRACE(result);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.recv_payload_capacity = 64U;
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
        ctx.is_multi_peer = 1;
        potr_internal_peer_context peer = {};
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        cplat_thread_fn entry = nullptr;
        prepare_datagram(mock_cplat, mock_porter, ctx, wire, POTR_FLAG_PING,
                         entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareDatagram 回数=3]
        // [状態確認] - delegate_real_cplat_local_lock_create() の戻り値が CPLAT_OK であること。
        ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.peers_mutex));

        // Pre-Assert
        // [Pre-Assert確認_異常系 回数=3] - potr_internal_peer_create() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_peer_create(_, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=3] - thread_recv_dispatch_packet() が呼び出されないこと。
        EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, _, _, _, _, _)).Times(0);
        InSequence order;
        if (result == POTR_TRACE_DISCARD_AUTHENTICATION)
        {
            // [Pre-Assert確認_異常系] - thread_recv_authenticate_packet() が &ctx、wire、-1 を指定して 1 回呼び出されること。
            // [Pre-Assert手順] - thread_recv_authenticate_packet() から POTR_ERR_UNKNOWN を返す。
            EXPECT_CALL(mock_porter, thread_recv_authenticate_packet(&ctx, _, wire, _, -1))
                .WillOnce(Return(POTR_ERR_UNKNOWN));
        }
        else if (result == POTR_TRACE_DISCARD_REPLAY)
        {
            // [Pre-Assert確認_異常系] - potr_internal_peer_find_by_session() が &ctx、42U を指定して 1 回呼び出されること。
            // [Pre-Assert手順] - potr_internal_peer_find_by_session() から &peer を返す。
            EXPECT_CALL(mock_porter, potr_internal_peer_find_by_session(&ctx, 42U, _)).WillOnce(Return(&peer));
            // [Pre-Assert確認_異常系] - thread_recv_replay_packet() が &peer.replay_window、wire を指定して 1 回呼び出されること。
            // [Pre-Assert手順] - thread_recv_replay_packet() から POTR_ERR_UNKNOWN を返す。
            EXPECT_CALL(mock_porter, thread_recv_replay_packet(&peer.replay_window, _, wire))
                .WillOnce(Return(POTR_ERR_UNKNOWN));
        }
        else
        {
            // [Pre-Assert確認_異常系] - potr_internal_flow_control_refused() が &ctx、POTR_PEER_NA、42U を指定して 1 回呼び出されること。
            // [Pre-Assert手順] - potr_internal_flow_control_refused() から 1 を返す。
            EXPECT_CALL(mock_porter, potr_internal_flow_control_refused(&ctx, POTR_PEER_NA, 42U, _))
                .WillOnce(Return(1));
        }
        // [Pre-Assert確認_異常系 回数=3] - potr_internal_trace_point_record_recv() が &ctx、0、wire、sizeof(wire)、PING、result を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter,
                    potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire),
                                                          Field(&potr_packet::flags, POTR_FLAG_PING), _, result))
            .Times(1);

        // Act
        receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=3]

        // Assert

        // Cleanup
        delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
    }
}

// N 対 1 のサーバーが、新しい相手の PING を、相手の数の上限で捨てた場合と資源の不足で捨てた場合とに分け、
// 未登録の相手の DATA は採用していないセッションからの入力として、1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(potrRecvThreadTest, n1_records_peer_limit_and_resource_shortage_separately)
{
    // Arrange
    struct Case
    {
        const char *name;
        int n_peers;
        int expected_creates; // ピアを作成しようとする回数
        int expected_result;  // 記録する結果
        uint16_t flags;
        uint8_t padding[2]; // 構造体の末尾を 8 バイト境界にそろえるためのパディング
    };
    // [状態] - 上限が 2 のサーバーで、ピアが 2 個 (上限) と 1 個の場合に新しい相手から PING を受ける条件と、未登録の相手から DATA を受ける条件を用意する。
    const Case cases[] = {
        {"peer_limit", 2, 1, POTR_TRACE_DISCARD_PEER_LIMIT, POTR_FLAG_PING, {}},
        {"resource", 1, 1, POTR_TRACE_DISCARD_RESOURCE, POTR_FLAG_PING, {}},
        {"unknown_data", 2, 0, POTR_TRACE_DISCARD_SESSION, POTR_FLAG_DATA, {}},
    };
    for (const auto &item : cases)
    {
        SCOPED_TRACE(item.name);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.recv_payload_capacity = 64U;
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
        ctx.is_multi_peer = 1;
        ctx.max_peers = 2;
        ctx.n_peers = item.n_peers;
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        cplat_thread_fn entry = nullptr;
        prepare_datagram(mock_cplat, mock_porter, ctx, wire, item.flags,
                         entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareDatagram 回数=3]
        // [状態確認] - delegate_real_cplat_local_lock_create() の戻り値が CPLAT_OK であること。(確認 3 回)
        ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.peers_mutex));

        // Pre-Assert
        // [Pre-Assert確認_異常系 回数=3] - potr_internal_peer_create() が、条件ごとの expected_creates 回呼び出されること。
        // [Pre-Assert手順] - potr_internal_peer_create() から nullptr を返す。
        EXPECT_CALL(mock_porter, potr_internal_peer_create(&ctx, _, 0))
            .Times(item.expected_creates)
            .WillRepeatedly(Return(nullptr));
        // [Pre-Assert確認_異常系 回数=3] - thread_recv_dispatch_packet() が呼び出されないこと。
        EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, _, _, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=3] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=3] - potr_internal_trace_point_record_recv() が、条件ごとの expected_result を指定して 1 回だけ呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire),
                                                                       Field(&potr_packet::flags, item.flags), _,
                                                                       item.expected_result))
            .Times(1);

        // Act
        receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=3]

        // Assert

        // Cleanup
        delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
    }
}

// 認証と開封の失敗を、メモリの不足の場合は資源の不足、それ以外は認証の失敗として、1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(potrRecvThreadTest, authentication_failure_is_recorded_by_cause)
{
    // Arrange
    struct Case
    {
        potr_type type;
        int auth_result;     // 認証の処理の戻り値
        int expected_result; // 記録する結果
    };
    // [状態] - 双方向 1 対 1 と N 対 1 のサーバーで、PING の認証の処理が、メモリの不足と、認証の失敗を返す条件を用意する。
    const Case cases[] = {
        {POTR_TYPE_UNICAST_BIDIR, POTR_ERR_OUT_OF_MEMORY, POTR_TRACE_DISCARD_RESOURCE},
        {POTR_TYPE_UNICAST_BIDIR, POTR_ERR_PROTOCOL, POTR_TRACE_DISCARD_AUTHENTICATION},
        {POTR_TYPE_UNICAST_BIDIR_N1, POTR_ERR_OUT_OF_MEMORY, POTR_TRACE_DISCARD_RESOURCE},
        {POTR_TYPE_UNICAST_BIDIR_N1, POTR_ERR_PROTOCOL, POTR_TRACE_DISCARD_AUTHENTICATION},
    };
    for (const auto &item : cases)
    {
        SCOPED_TRACE(Message() << "type " << item.type << ", auth_result " << item.auth_result);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.recv_payload_capacity = 64U;
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.service.type = item.type;
        if (item.type == POTR_TYPE_UNICAST_BIDIR_N1)
        {
            ctx.is_multi_peer = 1;
        }
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        cplat_thread_fn entry = nullptr;
        prepare_datagram(mock_cplat, mock_porter, ctx, wire, POTR_FLAG_PING,
                         entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareDatagram 回数=4]
        // [状態確認] - delegate_real_cplat_local_lock_create() の戻り値が CPLAT_OK であること。(確認 4 回)
        ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.peers_mutex));
        // [状態] - thread_recv_authenticate_packet() から、条件ごとの auth_result を返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_authenticate_packet(&ctx, _, wire, _, -1))
            .WillByDefault(Return(item.auth_result));

        // Pre-Assert
        // [Pre-Assert確認_異常系 回数=4] - thread_recv_dispatch_packet() が呼び出されないこと。
        EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, _, _, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=4] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=4] - potr_internal_trace_point_record_recv() が、条件ごとの expected_result を指定して 1 回だけ呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire),
                                                                       Field(&potr_packet::flags, POTR_FLAG_PING), _,
                                                                       item.expected_result))
            .Times(1);

        // Act
        receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=4]

        // Assert

        // Cleanup
        delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
    }
}

// [サブ手順 名前=potrRecvThreadTest.PrepareGroupDatagram]
// 固定のメンバー 1 (自局) と 2 を持つ GROUP のサービスが、127.0.0.2 から member_id の DATA を 1 件受信する状態にする。
static void prepare_group_datagram(Mock_cplat &mock_cplat, Mock_porter &mock_porter, potr_context &ctx,
                                   potr_internal_group_member (&members)[2], uint8_t *wire, uint32_t member_id,
                                   uint16_t flags, cplat_thread_fn &entry)
{
    prepare_datagram(mock_cplat, mock_porter, ctx, wire, flags,
                     entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareDatagram]
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    ctx.is_multi_peer = 1;
    ctx.self_member_id = 1U;
    ctx.session_id = 900U;
    ctx.group_members = members;
    ctx.group_member_count = 2U;
    members[0].member_id = 1U;
    members[0].path_present[0] = 1U;
    // [状態確認] - メンバー 1 のアドレスの potr_internal_ipv4_range_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_ipv4_range_parse("127.0.0.2", &members[0].path_range[0]));
    members[1].member_id = 2U;
    members[1].path_present[0] = 1U;
    // [状態確認] - メンバー 2 のアドレスの potr_internal_ipv4_range_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_ipv4_range_parse("127.0.0.2", &members[1].path_range[0]));
    potr_packet pkt = {};
    pkt.service_id = ctx.service.service_id;
    pkt.session_id = 42U;
    pkt.member_id = member_id;
    pkt.flags = flags;
    if ((flags & POTR_FLAG_ENCRYPTED) != 0U)
    {
        static const uint8_t kInvalidTag[POTR_CRYPTO_TAG_SIZE] = {};
        pkt.payload = kInvalidTag;
        // [状態] - 照合できない認証タグだけの本文にする。
        pkt.payload_size = static_cast<uint16_t>(sizeof(kInvalidTag));
    }

    const uint16_t wire_flags = cplat_hton16(flags);
    memcpy(wire + POTR_PACKET_FLAGS_OFFSET, &wire_flags, sizeof(wire_flags));
    // [状態] - potr_internal_packet_parse() から、pkt を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, wire, POTR_PACKET_HEADER_SIZE))
        .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));
    // [状態] - cplat_socket_recvfrom() から、送信元 127.0.0.2 と受信長を設定し、次の周回を止めて CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_recvfrom(_, _, _, _, _, _))
        .WillByDefault(
            [&ctx](cplat_socket, void *, size_t, cplat_ipv4_endpoint *sender, size_t *recv_len, cplat_error *)
            {
                sender->address = cplat_hton32(0x7F000002U);
                *recv_len = POTR_PACKET_HEADER_SIZE;
                cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_OK;
            });
    // [状態確認] - peers_mutex の delegate_real_cplat_local_lock_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.peers_mutex));
    // [状態確認] - certificate_mutex の delegate_real_cplat_local_lock_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.certificate_mutex));
}
// [サブ手順終了]

namespace
{

/** 証明書方式で受信したパケットのセッションと、認証の失敗として数える件数の条件です。 */
struct GroupAuthFailureParam
{
    const char *name;
    uint32_t established_session_id;
    uint32_t expected_failures;
};

void PrintTo(const GroupAuthFailureParam &, std::ostream *);
void PrintTo(const GroupAuthFailureParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", established_session_id: " << p.established_session_id
        << ", expected_failures: " << p.expected_failures;
}

} // namespace

class potrRecvThreadGroupAuthTest : public TestWithParam<GroupAuthFailureParam>
{
};

// 証明書方式で、鍵を確立したセッションと違うパケットは、認証の失敗として数えずに破棄することの確認
TEST_P(potrRecvThreadGroupAuthTest, counts_only_failures_of_established_session)
{
    // Arrange
    const GroupAuthFailureParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    potr_internal_group_member members[2] = {};
    potr_internal_peer_context peer = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    uint8_t opened[POTR_PACKET_HEADER_SIZE] = {};
    cplat_thread_fn entry = nullptr;
    prepare_group_datagram(mock_cplat, mock_porter, ctx, members, wire, 2U, POTR_FLAG_DATA | POTR_FLAG_ENCRYPTED,
                           entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareGroupDatagram]
    ctx.service.auth = POTR_AUTH_CERT;
    ctx.recv_crypto_buf = opened;
    peer.active = 1;
    peer.is_fixed = 1;
    peer.member_id = 2U;
    peer.peer_session_known = 1;
    peer.peer_session_id = param.established_session_id;
    peer.certificate.established = 1;
    // [状態] - 受信を止める基準を 100 回にする。
    potr_internal_auth_failure_init(&peer.certificate.auth_failures, 100U);
    // [状態] - param のセッションで鍵を確立済みのメンバー 2 と、セッション 42 の照合できない DATA を用意する。
    // [状態] - potr_internal_peer_find_group_fixed() から &peer を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_find_group_fixed(&ctx, 2U)).WillByDefault(Return(&peer));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 鍵を確立したセッションの場合だけ、復号の出力先の容量に受信容量の 64 を指定して、1 回照合すること。
    EXPECT_CALL(mock_cplat, cplat_crypto_decrypt(opened, Pointee(Eq(64U)), _, _, _, _, _, _))
        .Times(static_cast<int>(param.expected_failures));
    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が POTR_TRACE_DISCARD_AUTHENTICATION を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter,
                potr_internal_trace_point_record_recv(&ctx, 0, wire, _, _, _, POTR_TRACE_DISCARD_AUTHENTICATION))
        .Times(1);

    // Act
    receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram]

    // Assert
    // [確認_正常系] - peer.certificate.auth_failures.count が param.expected_failures であること。
    EXPECT_EQ(param.expected_failures, peer.certificate.auth_failures.count);

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.certificate_mutex);
}

INSTANTIATE_TEST_SUITE_P(
    Sessions, potrRecvThreadGroupAuthTest,
    Values(GroupAuthFailureParam{"other_session", 41U, 0U}, GroupAuthFailureParam{"same_session", 42U, 1U}),
    [](const TestParamInfo<GroupAuthFailureParam> &param_info) { return std::string(param_info.param.name); });

// GROUP の局が、開封の処理の中のメモリの不足を資源の不足として、照合の失敗を認証の失敗として、1 件だけ記録し、メモリの不足を認証の失敗の件数に数えないことの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(potrRecvThreadTest, group_records_open_failure_by_cause)
{
    // Arrange
    struct Case
    {
        int decrypt_result;         // cplat_crypto_decrypt() の戻り値
        int expected_result;        // 記録する結果
        uint32_t expected_failures; // 認証の失敗の件数
    };
    // [状態] - 事前共有鍵方式の GROUP の局で、開封が、メモリの不足と、照合の失敗を返す条件を用意する。
    const Case cases[] = {
        {CPLAT_ERR_OUT_OF_MEMORY, POTR_TRACE_DISCARD_RESOURCE, 0U},
        {CPLAT_ERR_AUTHENTICATION_FAILED, POTR_TRACE_DISCARD_AUTHENTICATION, 1U},
    };
    for (const auto &item : cases)
    {
        SCOPED_TRACE(item.decrypt_result);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.recv_payload_capacity = 64U;
        potr_internal_group_member members[2] = {};
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        uint8_t opened[POTR_PACKET_HEADER_SIZE] = {};
        cplat_thread_fn entry = nullptr;
        prepare_group_datagram(mock_cplat, mock_porter, ctx, members, wire, 2U, POTR_FLAG_DATA | POTR_FLAG_ENCRYPTED,
                               entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareGroupDatagram 回数=2]
        ctx.service.auth = POTR_AUTH_PSK;
        ctx.service.encrypt_enabled = 1;
        ctx.recv_crypto_buf = opened;
        // [状態] - 受信を止める基準を 100 回にする。
        potr_internal_auth_failure_init(&ctx.auth_failures, 100U);
        // [状態] - cplat_crypto_decrypt() から、条件ごとの decrypt_result を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_crypto_decrypt(_, _, _, _, _, _, _, _)).WillByDefault(Return(item.decrypt_result));

        // Pre-Assert
        // [Pre-Assert確認_異常系 回数=2] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=2] - potr_internal_trace_point_record_recv() が、条件ごとの expected_result を指定して 1 回だけ呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, _, _, _, item.expected_result))
            .Times(1);

        // Act
        receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=2]

        // Assert
        // [確認_異常系 回数=2] - 認証の失敗の件数が、条件ごとの expected_failures であること。
        EXPECT_EQ(item.expected_failures, ctx.auth_failures.count);

        // Cleanup
        delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
        delegate_real_cplat_local_lock_dispose(ctx.certificate_mutex);
    }
}

// 自局の固定の ID を名乗る別のセッションのパケットでは、ピアを作らずに破棄することの確認
TEST(potrRecvThreadTest, group_never_creates_peer_for_own_fixed_member_id)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    potr_internal_group_member members[2] = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    uint8_t opened[POTR_PACKET_HEADER_SIZE] = {};
    cplat_thread_fn entry = nullptr;
    prepare_group_datagram(mock_cplat, mock_porter, ctx, members, wire, 1U, POTR_FLAG_DATA,
                           entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareGroupDatagram]
    ctx.recv_crypto_buf = opened;
    // [状態] - 自局の ID 1 を名乗り、自局のセッション 900 と違うセッション 42 の DATA を用意する。

    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_peer_create_group_range(_, _, _, _, _))
        .Times(0); // [Pre-Assert確認_異常系] - potr_internal_peer_create_group_range() が呼び出されないこと。
    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が POTR_TRACE_DISCARD_SESSION を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, _, _, _, POTR_TRACE_DISCARD_SESSION))
        .Times(1);

    // Act
    receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram]

    // Assert

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.certificate_mutex);
}

// メンバー ID、セッションの開始時刻、識別子がすべて自局と一致するパケットを、相手を探さずに破棄することの確認 (AC-07)
TEST(potrRecvThreadTest, group_discards_packet_returned_from_own_station)
{
    // Arrange
    // [状態] - 自局が固定の局 (0) と範囲の端局 (1) のそれぞれで、自局の送ったパケットが戻る場合を順に起こす。
    for (const int is_range : {0, 1})
    {
        SCOPED_TRACE(is_range);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.recv_payload_capacity = 64U;
        potr_internal_group_member members[2] = {};
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        uint8_t opened[POTR_PACKET_HEADER_SIZE] = {};
        cplat_thread_fn entry = nullptr;
        prepare_group_datagram(mock_cplat, mock_porter, ctx, members, wire, 1U, POTR_FLAG_DATA,
                               entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareGroupDatagram 回数=2]
        ctx.recv_crypto_buf = opened;
        ctx.session_id = 42U; // [状態] - 自局の ID 1 とセッション 42 が、届く DATA と一致するようにする。
        ctx.group_self_index = 0;
        members[0].is_range = is_range;

        // Pre-Assert
        // [Pre-Assert確認_異常系 回数=2] - potr_internal_peer_find_group_fixed() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_peer_find_group_fixed(_, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=2] - potr_internal_peer_find_group_by_session() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_peer_find_group_by_session(_, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=2] - potr_internal_peer_create_group_range() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_peer_create_group_range(_, _, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=2] - potr_internal_trace_point_record_recv() が POTR_TRACE_DISCARD_SESSION を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter,
                    potr_internal_trace_point_record_recv(&ctx, 0, wire, _, _, _, POTR_TRACE_DISCARD_SESSION))
            .Times(1);

        // Act
        receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=2]

        // Assert

        // Cleanup
        delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
        delegate_real_cplat_local_lock_dispose(ctx.certificate_mutex);
    }
}

// GROUP の局が、受け取らない種別のパケットを、フロー制御では形式が正しい場合も含めて、受け取らない入力として 1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(potrRecvThreadTest, group_records_unused_kinds_as_malformed)
{
    // Arrange
    const uint8_t payloads[6][POTR_MAX_PATH] = {{static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_SUPPRESS), 0U, 0U, 0U, 1U,
                                                 static_cast<uint8_t>(POTR_FLOW_CONTROL_REASON_CAPACITY)},
                                                {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_QUERY)}};
    const size_t sizes[6] = {
        POTR_FLOW_CONTROL_PAYLOAD_SIZE, POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE, 0U, 0U, POTR_MAX_PATH, 0U};
    const uint16_t kinds[6] = {POTR_FLAG_FLOW_CONTROL, POTR_FLAG_FLOW_CONTROL, POTR_FLAG_NACK,
                               POTR_FLAG_REJECT,       POTR_FLAG_REPORT,       POTR_FLAG_FIN_ACK};
    // [状態] - 固定のメンバー 2 の追跡中のセッションから、形式の正しい抑制の要求と問い合わせ、NACK、REJECT、受信報告、FIN_ACK を 1 件ずつ受信する。
    for (size_t i = 0U; i < 6U; i++)
    {
        SCOPED_TRACE(i);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.recv_payload_capacity = 64U;
        potr_internal_group_member members[2] = {};
        potr_internal_peer_context peer = {};
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        uint8_t opened[POTR_PACKET_HEADER_SIZE] = {};
        cplat_thread_fn entry = nullptr;
        prepare_group_datagram(mock_cplat, mock_porter, ctx, members, wire, 2U, kinds[i],
                               entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareGroupDatagram 回数=6]
        ctx.recv_crypto_buf = opened;
        peer.active = 1;
        peer.is_fixed = 1;
        peer.member_id = 2U;
        peer.peer_session_known = 1;
        peer.peer_session_id = 42U;
        potr_packet pkt = {};
        pkt.service_id = ctx.service.service_id;
        pkt.session_id = 42U;
        pkt.member_id = 2U;
        pkt.flags = kinds[i];
        pkt.payload = payloads[i];
        pkt.payload_size = static_cast<uint16_t>(sizes[i]);
        // [状態] - potr_internal_packet_parse() から、条件ごとの pkt を設定して POTR_OK を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_packet_parse(_, wire, POTR_PACKET_HEADER_SIZE))
            .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));
        // [状態] - potr_internal_peer_find_group_fixed() から &peer を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_peer_find_group_fixed(&ctx, 2U)).WillByDefault(Return(&peer));

        // Pre-Assert
        // [Pre-Assert確認_異常系 回数=6] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
        // [Pre-Assert確認_異常系 回数=6] - potr_internal_trace_point_record_recv() が POTR_TRACE_DISCARD_MALFORMED を指定して 1 回だけ呼び出されること。
        EXPECT_CALL(mock_porter,
                    potr_internal_trace_point_record_recv(&ctx, 0, wire, _, _, _, POTR_TRACE_DISCARD_MALFORMED))
            .Times(1);
        // [Pre-Assert確認_異常系 回数=6] - potr_internal_flow_control_on_packet() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_flow_control_on_packet(_, _, _)).Times(0);

        // Act
        receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=6]

        // Assert

        // Cleanup
        delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
        delegate_real_cplat_local_lock_dispose(ctx.certificate_mutex);
    }
}

// GROUP の局が、時計を読み取れずに捨てた HANDSHAKE を、資源の不足として 1 件だけ記録してからサービスを止めることの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(potrRecvThreadTest, group_records_handshake_dropped_by_clock_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    potr_internal_group_member members[2] = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    cplat_thread_fn entry = nullptr;
    prepare_group_datagram(mock_cplat, mock_porter, ctx, members, wire, 2U, POTR_FLAG_HANDSHAKE,
                           entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareGroupDatagram]
    // [状態] - cplat_monotonic_time_now() から、HANDSHAKE を受信した後だけ CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&ctx](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{4, 0};
                if (cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
                {
                    return CPLAT_ERR_UNKNOWN;
                }
                return CPLAT_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_異常系] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が、POTR_TRACE_DISCARD_RESOURCE を指定して 1 回だけ呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, sizeof(wire),
                                                                   Field(&potr_packet::flags, POTR_FLAG_HANDSHAKE), _,
                                                                   POTR_TRACE_DISCARD_RESOURCE))
        .Times(1);
    // [Pre-Assert確認_異常系] - potr_internal_certificate_receive() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_certificate_receive(_, _, _, _, _)).Times(0);

    // Act
    receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram]

    // Assert
    // [確認_異常系] - サービスを止める理由が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, cplat_atomic_load_i32(&ctx.fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE));

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.certificate_mutex);
}

// 範囲の新しい端局の受信を、相手の数の上限で破棄した場合と資源の不足で破棄した場合に、違う理由を記録することの確認
// potr-req: id=POTR-TRACE-FUNC-083; uuid=a61619c3-4ff1-4b35-8ec0-394b566fe218
TEST(potrRecvThreadTest, group_records_peer_limit_and_resource_shortage_separately)
{
    // Arrange
    // [状態] - 端局の枠の確保が、相手の数の上限 (1) と、資源の不足 (0) のそれぞれで失敗する場合を順に起こす。
    for (const int is_peer_limit : {1, 0})
    {
        SCOPED_TRACE(is_peer_limit);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.recv_payload_capacity = 64U;
        potr_internal_group_member members[2] = {};
        uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
        uint8_t opened[POTR_PACKET_HEADER_SIZE] = {};
        cplat_thread_fn entry = nullptr;
        prepare_group_datagram(mock_cplat, mock_porter, ctx, members, wire, 2U, POTR_FLAG_DATA,
                               entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareGroupDatagram 回数=2]
        ctx.recv_crypto_buf = opened;
        members[1].is_range = 1; // [状態] - メンバー 2 を範囲のメンバーにする。
        int expected_reason = POTR_TRACE_DISCARD_RESOURCE;
        if (is_peer_limit != 0)
        {
            expected_reason = POTR_TRACE_DISCARD_PEER_LIMIT;
        }

        // Pre-Assert
        // [Pre-Assert確認_異常系 回数=2] - potr_internal_peer_create_group_range() がメンバー ID 2 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - potr_internal_peer_create_group_range() から、上限の出力に is_peer_limit を設定して nullptr を返す。
        EXPECT_CALL(mock_porter, potr_internal_peer_create_group_range(&ctx, 2U, _, 0, _))
            .WillOnce(DoAll(SetArgPointee<4>(is_peer_limit), Return(nullptr)));
        // [Pre-Assert確認_異常系 回数=2] - potr_internal_trace_point_record_recv() が expected_reason を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, _, _, _, expected_reason))
            .Times(1);

        // Act
        receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=2]

        // Assert

        // Cleanup
        delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
        delegate_real_cplat_local_lock_dispose(ctx.certificate_mutex);
    }
}

// 自局が範囲の端局のとき、範囲のメンバーからのパケットでは、ピア、受信状態、仮の枠を使わずに破棄することの確認
TEST(potrRecvThreadTest, group_range_station_ignores_other_range_stations)
{
    // Arrange
    // [状態] - 自局と同じ範囲の ID 1 と、別の範囲の ID 2 のそれぞれから、DATA、PING、HANDSHAKE が届く場合を順に起こす。
    for (const uint32_t sender_member_id : {1U, 2U})
    {
        for (const uint32_t flags : {POTR_FLAG_DATA, POTR_FLAG_PING, POTR_FLAG_HANDSHAKE})
        {
            SCOPED_TRACE(Message() << "member " << sender_member_id << ", flags " << flags);
            NiceMock<Mock_cplat> mock_cplat;
            NiceMock<Mock_porter> mock_porter;
            potr_context ctx = {};
            ctx.recv_payload_capacity = 64U;
            potr_internal_group_member members[2] = {};
            uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
            uint8_t opened[POTR_PACKET_HEADER_SIZE] = {};
            cplat_thread_fn entry = nullptr;
            // [サブ手順参照 名前=potrRecvThreadTest.PrepareGroupDatagram 回数=2*3]
            prepare_group_datagram(mock_cplat, mock_porter, ctx, members, wire, sender_member_id,
                                   static_cast<uint16_t>(flags), entry);
            ctx.recv_crypto_buf = opened;
            ctx.group_self_index = 0;
            members[0].is_range = 1;
            members[1].is_range = 1; // [状態] - 自局のメンバー 1 と、メンバー 2 を、どちらも範囲のメンバーにする。

            // Pre-Assert
            // [Pre-Assert確認_異常系 回数=2*3] - potr_internal_peer_create_group_range() が呼び出されないこと。
            EXPECT_CALL(mock_porter, potr_internal_peer_create_group_range(_, _, _, _, _)).Times(0);
            // [Pre-Assert確認_異常系 回数=2*3] - potr_internal_peer_ensure_recv_state() が呼び出されないこと。
            EXPECT_CALL(mock_porter, potr_internal_peer_ensure_recv_state(_, _)).Times(0);
            // [Pre-Assert確認_異常系 回数=2*3] - potr_internal_certificate_receive() が呼び出されないこと。
            EXPECT_CALL(mock_porter, potr_internal_certificate_receive(_, _, _, _, _)).Times(0);
            // [Pre-Assert確認_異常系 回数=2*3] - potr_internal_trace_point_record_recv() が POTR_TRACE_DISCARD_SOURCE_MISMATCH を指定して 1 回呼び出されること。
            EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, wire, _, _, _,
                                                                           POTR_TRACE_DISCARD_SOURCE_MISMATCH))
                .Times(1);

            // Act
            receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram 回数=2*3]

            // Assert

            // Cleanup
            delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
            delegate_real_cplat_local_lock_dispose(ctx.certificate_mutex);
        }
    }
}

namespace
{

/** GROUP の受信の状態を作り直す、または切断する契機です。 */
enum class GroupDisconnect
{
    NewSession,  /**< より新しいセッションの DATA を受信する。 */
    CertStopped, /**< 証明書方式で、相手ごとの認証の失敗が基準に達する。 */
    PskStopped   /**< 事前共有鍵方式で、サービス全体の認証の失敗が基準に達する。 */
};

struct GroupDisconnectParam
{
    const char *name;
    GroupDisconnect kind;
    int _pad; /**< 8 [byte] アラインメント用の明示パディング。 */
};

void PrintTo(const GroupDisconnectParam &, std::ostream *);
void PrintTo(const GroupDisconnectParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\"";
}

} // namespace

class potrRecvThreadGroupDisconnectTest : public TestWithParam<GroupDisconnectParam>
{
};

// GROUP で、相手の受信の状態を作り直す、または切断する前に、待たせていた DATA を渡し終え、相手宛ての未送信の DATA を捨てる世代へ進めることの確認 (AC-10、AC-12)
TEST_P(potrRecvThreadGroupDisconnectTest, releases_held_data_before_disconnect)
{
    // Arrange
    const GroupDisconnectParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    potr_internal_group_member members[2] = {};
    potr_internal_peer_context peer = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    uint8_t opened[POTR_PACKET_HEADER_SIZE] = {};
    cplat_thread_fn entry = nullptr;
    uint32_t session_at_release = 0U;
    uint16_t flags = POTR_FLAG_DATA;
    if (param.kind != GroupDisconnect::NewSession)
    {
        flags = POTR_FLAG_DATA | POTR_FLAG_ENCRYPTED;
    }
    prepare_group_datagram(mock_cplat, mock_porter, ctx, members, wire, 2U, flags,
                           entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareGroupDatagram]
    ctx.recv_crypto_buf = opened;
    ctx.peers = &peer;
    ctx.max_peers = 1;
    peer.active = 1;
    peer.is_fixed = 1;
    peer.member_id = 2U;
    peer.recv_allocated = 1;
    peer.peer_session_known = 1;
    peer.peer_session_id = 42U;
    if (param.kind == GroupDisconnect::NewSession)
    {
        peer.peer_session_id = 41U; // [状態] - 届く DATA のセッション 42 より古い、セッション 41 の相手とする。
    }
    else if (param.kind == GroupDisconnect::CertStopped)
    {
        ctx.service.auth = POTR_AUTH_CERT;
        peer.certificate.established = 1;
        // [状態] - 証明書方式とし、相手ごとの認証の失敗の基準を 1 回にする。
        potr_internal_auth_failure_init(&peer.certificate.auth_failures, 1U);
    }
    else
    {
        ctx.service.auth = POTR_AUTH_PSK;
        ctx.service.encrypt_enabled = 1;
        // [状態] - 事前共有鍵方式とし、サービス全体の認証の失敗の基準を 1 回にする。
        potr_internal_auth_failure_init(&ctx.auth_failures, 1U);
    }
    // [状態] - potr_internal_peer_find_group_fixed() から &peer を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_find_group_fixed(&ctx, 2U)).WillByDefault(Return(&peer));
    // [状態] - thread_recv_slot_init_peer() から、対象の相手を指すビューを返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_init_peer(_, _, _))
        .WillByDefault(
            [](thread_recv_slot *slot, potr_context *context, potr_internal_peer_context *target)
            {
                *slot = {};
                slot->ctx = context;
                slot->peer = target;
            });

    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_正常系] - 切断の通知より前に、相手の thread_recv_window_release_held() が 1 回呼び出されること。
    // [Pre-Assert手順] - thread_recv_window_release_held() から、その時点の相手のセッションを残して戻る。
    EXPECT_CALL(mock_porter, thread_recv_window_release_held(Field(&thread_recv_slot::peer, &peer)))
        .WillOnce([&](thread_recv_slot *) { session_at_release = peer.peer_session_id; });
    // [Pre-Assert確認_正常系] - thread_recv_disconnect_peer_all_paths() が、その後に 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peer)).Times(1);
    const uint32_t session_before = peer.peer_session_id;
    peer.send_drop_epoch = 4U;

    // Act
    receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram]

    // Assert
    // [確認_正常系] - 渡し終える時点のセッションが、更新する前のセッションであること。
    EXPECT_EQ(session_before, session_at_release);
    // [確認_正常系 回数=PARAM] - peer.send_drop_epoch が 4 から 1 進んで 5 であること。(それまでに登録した未送信の DATA を捨てることの確認)
    EXPECT_EQ(5U, peer.send_drop_epoch);

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.certificate_mutex);
}

INSTANTIATE_TEST_SUITE_P(Kinds, potrRecvThreadGroupDisconnectTest,
                         Values(GroupDisconnectParam{"new_session", GroupDisconnect::NewSession, 0},
                                GroupDisconnectParam{"cert_stopped", GroupDisconnect::CertStopped, 0},
                                GroupDisconnectParam{"psk_stopped", GroupDisconnect::PskStopped, 0}),
                         [](const TestParamInfo<GroupDisconnectParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 1 対 1 の受信者が、認証の失敗で切断する契機です。 */
enum class ServiceStop
{
    Psk,    /**< 事前共有鍵方式で、サービス全体の認証の失敗が基準に達する。 */
    Cert,   /**< 証明書方式で、相手の認証の失敗が基準に達する。 */
    KeyFail /**< 鍵のパケットの処理が、切断を求める。 */
};

struct ServiceStopParam
{
    const char *name;
    ServiceStop kind;
    int _pad; /**< 8 [byte] アラインメント用の明示パディング。 */
};

void PrintTo(const ServiceStopParam &, std::ostream *);
void PrintTo(const ServiceStopParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\"";
}

} // namespace

class potrRecvThreadServiceStopTest : public TestWithParam<ServiceStopParam>
{
};

// 1 対 1 の RAW で、認証の失敗で切断する前に、待たせていた DATA を渡し終えることの確認 (AC-10)
TEST_P(potrRecvThreadServiceStopTest, releases_held_data_before_disconnect)
{
    // Arrange
    const ServiceStopParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.recv_payload_capacity = 64U;
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    cplat_thread_fn entry = nullptr;
    prepare_datagram(mock_cplat, mock_porter, ctx, wire, POTR_FLAG_DATA,
                     entry); // [サブ手順参照 名前=potrRecvThreadTest.PrepareDatagram]
    ctx.service.type = POTR_TYPE_UNICAST_RAW;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.certificate_mutex = reinterpret_cast<cplat_local_lock *>(0x200);
    // [状態] - certificate_mutex の取得は、何もせずに成功するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(ctx.certificate_mutex, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - certificate_mutex の解放は、何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(ctx.certificate_mutex)).WillByDefault(Return());
    if (param.kind == ServiceStop::KeyFail)
    {
        // [状態] - potr_internal_certificate_receive() から POTR_ERR_DISCONNECTED を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_certificate_receive(_, _, _, _, _))
            .WillByDefault(Return(POTR_ERR_DISCONNECTED));
    }
    else
    {
        potr_internal_auth_failure_state *failures = &ctx.auth_failures;
        // [状態] - potr_internal_certificate_receive() から POTR_ERR_PROTOCOL を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_certificate_receive(_, _, _, _, _)).WillByDefault(Return(POTR_ERR_PROTOCOL));
        // [状態] - thread_recv_authenticate_packet() から POTR_ERR_PROTOCOL を返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_authenticate_packet(_, _, _, _, _)).WillByDefault(Return(POTR_ERR_PROTOCOL));
        if (param.kind == ServiceStop::Cert)
        {
            ctx.service.auth = POTR_AUTH_CERT;
            failures = &ctx.certificate.auth_failures;
        }
        potr_internal_auth_failure_init(failures, 1U);
        // [状態] - 認証を失敗させ、失敗の件数が基準に達した状態にする。
        // [状態確認] - potr_internal_auth_failure_record() の戻り値が POTR_INTERNAL_AUTH_FAIL_STOPPED であること。
        ASSERT_EQ(POTR_INTERNAL_AUTH_FAIL_STOPPED, potr_internal_auth_failure_record(failures, "test", 10));
    }

    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_正常系] - 切断の通知より前に、thread_recv_window_release_held() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_window_release_held(Field(&thread_recv_slot::ctx, &ctx))).Times(1);
    // [Pre-Assert確認_正常系] - thread_recv_disconnect_service_all_paths() が、その後に 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx)).Times(1);

    // Act
    receive_datagram(ctx, entry); // [サブ手順参照 名前=potrRecvThreadTest.ReceiveDatagram]

    // Assert
}

INSTANTIATE_TEST_SUITE_P(Kinds, potrRecvThreadServiceStopTest,
                         Values(ServiceStopParam{"psk", ServiceStop::Psk, 0},
                                ServiceStopParam{"cert", ServiceStop::Cert, 0},
                                ServiceStopParam{"key_failure", ServiceStop::KeyFail, 0}),
                         [](const TestParamInfo<ServiceStopParam> &param_info)
                         { return std::string(param_info.param.name); });
