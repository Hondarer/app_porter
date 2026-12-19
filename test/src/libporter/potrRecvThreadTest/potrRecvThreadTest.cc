#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <mock_string.h>
#include <porter/porter_result.h>
#include <algorithm>
#include <cstring>
#include <vector>

using namespace testing;

// UDP recv の生成失敗で状態を戻すことの確認
TEST(potrRecvThreadTest, udp_create_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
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
    uint8_t recv_buf[POTR_PACKET_HEADER_SIZE + 64U] = {};
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.service.service_id = 10;
    ctx.global.max_payload = 64U;
    ctx.n_path = 1;
    ctx.sock[0] = (cplat_socket)1;
    ctx.recv_buf = recv_buf;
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
    {
        InSequence sequence;
        // [Pre-Assert確認_正常系] - 受信した PING を 1 回解析すること。
        // [Pre-Assert手順] - potr_internal_packet_parse() から、ping_pkt を設定して POTR_OK を返す。
        EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
            .WillOnce(DoAll(SetArgPointee<0>(ping_pkt), Return(POTR_OK)));
        // [Pre-Assert手順] - thread_recv_dispatch_packet() から 1 を返す。
        // [Pre-Assert確認_正常系] - 経路状態の変化を返すこと。
        EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, _, 0, _)).WillOnce(Return(1));
        // [Pre-Assert確認_正常系] - 変化を受けて割り込み PING の起床を 1 回要求すること。
        EXPECT_CALL(mock_porter, thread_recv_wake_udp_interrupt_ping(&ctx, 1)).Times(1);
    }
    // Act
    // [状態確認] - 受信スレッドの開始準備に成功すること。
    ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx));
    ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);          // [手順] - PING を受信するスレッド本体を同期実行する。

    // Assert
    EXPECT_EQ(2, poll_calls); // [確認_正常系] - 受信後に次の poll で停止したこと。
}

TEST(potrRecvThreadTest, poll_timeout_calls_peer_monitor)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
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

// multicast の送信者の受信ループが、周回ごとに監視対象の一覧の送出を判定し、次の送出の時刻までに待機を抑えることの確認
TEST(potrRecvThreadTest, multicast_sender_loop_calls_monitor_tick)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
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
    uint8_t recv_buf[POTR_PACKET_HEADER_SIZE + 64U] = {};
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
                if (poll_calls <= 2)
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
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 1 回目に PING、2 回目に DATA を解析すること。
    // [Pre-Assert手順] - potr_internal_packet_parse() から 1 回目は ping_pkt、2 回目は data_pkt を設定して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillOnce(DoAll(SetArgPointee<0>(ping_pkt), Return(POTR_OK)))
        .WillOnce(DoAll(SetArgPointee<0>(data_pkt), Return(POTR_OK)));
    // [Pre-Assert確認_正常系] - PING と DATA の両方で遅いピア拒否の照合が行われること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_slow_peer_rejected_locked(&ctx, 301U, _, _)).Times(2);
    // [Pre-Assert確認_正常系] - 拒否期間内は新しいピアを作成しないこと。
    EXPECT_CALL(mock_porter, potr_internal_peer_create(_, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 拒否期間内はパケットをディスパッチせず破棄すること。
    EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, _, _, _)).Times(0);
    // Act
    ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx)); // [状態確認] - 受信スレッド開始準備が成功すること。
    ASSERT_NE(nullptr, entry);                                      // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg); // [手順] - 受信ループを実行し、PING と DATA を処理する。
    // Assert
    EXPECT_EQ(3, poll_calls); // [確認_正常系] - PING と DATA の 2 回の受信後に停止したこと。
}

// N:1 モードで拒否期間を過ぎたセッションからの PING で新しいピアを作成することの確認
TEST(potrRecvThreadTest, n1_creates_peer_when_slow_peer_reject_expired)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context new_peer = {};
    uint8_t recv_buf[POTR_PACKET_HEADER_SIZE + 64U] = {};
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
    ON_CALL(mock_porter, thread_recv_dispatch_packet(_, _, _, _))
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
    // [Pre-Assert確認_正常系] - PING を 1 回解析すること。
    // [Pre-Assert手順] - potr_internal_packet_parse() から、ping_pkt を設定して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillOnce(DoAll(SetArgPointee<0>(ping_pkt), Return(POTR_OK)));
    // [Pre-Assert手順] - potr_internal_peer_create() から &new_peer を返す。
    // [Pre-Assert確認_正常系] - 拒否されていないため新しいピアを 1 回作成すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_create(&ctx, _, 0)).WillOnce(Return(&new_peer));
    {
        InSequence sequence;
        // [Pre-Assert手順] - thread_recv_dispatch_packet() から 1 を返す。
        // [Pre-Assert確認_正常系] - 作成したピアへパケットをディスパッチし、経路状態の変化を返すこと。
        EXPECT_CALL(mock_porter, thread_recv_dispatch_packet(_, _, 0, _)).WillOnce(Return(1));
        // [Pre-Assert確認_正常系] - peers_mutex を 1 回解放すること。
        EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(lock)).Times(1);
        // [Pre-Assert確認_正常系] - peers_mutex 解放後に割り込み PING の起床を要求すること。
        EXPECT_CALL(mock_porter, thread_recv_wake_udp_interrupt_ping(&ctx, 1)).Times(1);
    }
    // Act
    ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx)); // [状態確認] - 受信スレッド開始準備が成功すること。
    ASSERT_NE(nullptr, entry);                                      // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                               // [手順] - 受信ループを実行し、PING を処理する。
    // Assert
    EXPECT_EQ(301U, new_peer.peer_session_id); // [確認_正常系] - 新しいピアにセッション識別子 301 が設定されること。
    EXPECT_EQ(1, new_peer.peer_session_known); // [確認_正常系] - 新しいピアのセッション既知フラグが 1 になること。
}

// UDP 受信で ready 後の WOULD_BLOCK と 0 byte データグラムを異常終了せず無視し、解除で抜けることの確認
TEST(potrRecvThreadTest, udp_ready_would_block_zero_byte_and_cancel)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint8_t recv_buf[POTR_PACKET_HEADER_SIZE + 64U] = {};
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
