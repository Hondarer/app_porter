#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <mock_string.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/trace/trace_point.h>
#include <porter_test_owned_lock.h>
#include <algorithm>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

class potrRecvThreadTcpDataTest : public Test
{
  protected:
    // [サブ手順 名前=potrRecvThreadTcpDataTest.SetUp]
    void SetUp() override
    {
        memset(&ctx, 0, sizeof(ctx));
        ctx.recv_payload_capacity = 1400U;
        recv_buf.assign(POTR_PACKET_HEADER_SIZE + (size_t)ctx.recv_payload_capacity, 0U);
        first_pkt_buf.assign(POTR_PACKET_HEADER_SIZE, 0U);
        ctx.role = POTR_ROLE_SENDER;            // [状態] - 受理セッションの照合を行わない送信側とする。
        ctx.service.type = POTR_TYPE_TCP_BIDIR; // [状態] - TCP_BIDIR とする。
        ctx.n_path = 1;                         // [状態] - path 数を 1 とする。
        ctx.tcp_conn_fd[0] = (cplat_socket)7;   // [状態] - path 0 を接続済みとする。
        ctx.tcp_conn_watch[0] = reinterpret_cast<cplat_socket_watch *>(&watch_token);
        ctx.tcp_conn_cancel[0] = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_token);
        ctx.tcp_conn_generation[0] = 1U;
        ctx.tcp_recv_buf[0] = recv_buf.data(); // [状態] - 受信バッファーを設定する。
        ctx.tcp_first_pkt_buf[0] = first_pkt_buf.data();
        ctx.tcp_first_pkt_len[0] = POTR_PACKET_HEADER_SIZE; // [状態] - ペイロードのない 1 パケットを先読み済みとする。
        ctx.recv_window.base_seq = 100U;                    // [状態] - 受信ウィンドウ先頭の通番を 100 とする。
        ctx.tcp_recv_start_checked = 1; // [状態] - 接続が 0 番から始まったことを確かめ終えたものとする。
        delegate_real_cplat_local_lock_create(&ctx.tcp_recv_mutex);
        delegate_real_cplat_local_lock_create(&ctx.recv_window_mutex);
        delegate_real_cplat_local_lock_create(&ctx.tcp_lifecycle_mutex[0]);
        ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
            .WillByDefault(
                [this](cplat_thread **out, cplat_thread_fn fn, void *arg)
                {
                    *out = nullptr;
                    entry = fn;
                    entry_arg = arg;
                    return CPLAT_OK;
                }); // [状態] - スレッド本体を捕捉し、同じスレッドで実行できるようにする。

        // [状態] - thread_recv_slot_init_ctx() から、受信スロットを初期化して ctx を設定して戻るように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
            .WillByDefault(
                [](thread_recv_slot *slot, potr_context *context)
                {
                    *slot = thread_recv_slot{};
                    slot->ctx = context;
                });

        // [状態] - thread_recv_session_adopt() から 1 を返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_session_adopt(_, _)).WillByDefault(Return(1));
        ON_CALL(mock_porter, potr_internal_window_recv_push(&ctx.recv_window, _))
            .WillByDefault(Return(POTR_ERR_OUT_OF_WINDOW)); // [状態] - DATA が受信ウィンドウの範囲外となるものとする。

        // [状態] - cplat_socket_watch_wait_readable_multi() から、ready[0] に 1 を設定して CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, _, _, _, _))
            .WillByDefault(
                [](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan,
                   unsigned char *ready, cplat_error *)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                });

        // [状態] - 2 パケット目の読み取りは EOF で終了するものとする。
        ON_CALL(mock_porter, potr_internal_tcp_frame_reader_step(_, _, _, _, _, _)).WillByDefault(Return(POTR_ERR_EOF));
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrRecvThreadTcpDataTest.TearDown]
    void TearDown() override
    {
        delegate_real_cplat_local_lock_dispose(ctx.tcp_lifecycle_mutex[0]);
        delegate_real_cplat_local_lock_dispose(ctx.recv_window_mutex);
        delegate_real_cplat_local_lock_dispose(ctx.tcp_recv_mutex);
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrRecvThreadTcpDataTest.receiveData]
    void receiveData(uint32_t seq_num)
    {
        potr_packet pkt = {};
        pkt.flags = POTR_FLAG_DATA;
        pkt.seq_num = seq_num;

        // [Pre-Assert確認_正常系] - 先読みしたパケットを 1 回解析すること。
        // [Pre-Assert手順] - 指定の通番の DATA を返す。
        EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
            .WillOnce(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

        // [手順] - 受信処理を準備する。
        // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
        ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
        entry(entry_arg);          // [手順] - 受信ループを同じスレッドで同期実行する。
    }
    // [サブ手順終了]

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx;
    int watch_token = 0;
    int cancel_token = 0;
    std::vector<uint8_t> recv_buf;
    std::vector<uint8_t> first_pkt_buf;
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
};

// TCP で受信ウィンドウより先の DATA を受信した場合、欠番として以降の読み取りをやめて切断することの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
TEST_F(potrRecvThreadTcpDataTest, data_beyond_window_disconnects_stream)
{
    // Arrange

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 範囲外の DATA の後は、次のパケットを読み取らないこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_frame_reader_step(_, _, _, _, _, _)).Times(0);

    // [Pre-Assert確認_異常系] - 受信ウィンドウから配信しないこと。
    EXPECT_CALL(mock_porter, potr_internal_window_recv_pop(_, _)).Times(0);

    // Act
    // [サブ手順参照 名前=potrRecvThreadTcpDataTest.receiveData]
    receiveData(100U + 64U); // [手順] - ウィンドウ先頭より 64 先の通番の DATA を受信する。

    // Assert
    // [確認_異常系] - 受信ループが終了し、実行フラグが 0 であること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_RELAXED));
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// TCP で受けたパケットから、種別ごとの処理より前に相手の値を取り込むことの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
TEST_F(potrRecvThreadTcpDataTest, payload_limit_is_observed_before_handling)
{
    // Arrange
    Sequence order;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_payload_limit_observe() が、&ctx.peer_payload_limit、&ctx.replay_window を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - 値が変わったことを示す 1 を返す。
    EXPECT_CALL(mock_porter, potr_internal_payload_limit_observe(&ctx.peer_payload_limit, &ctx.replay_window, _, _))
        .InSequence(order)
        .WillOnce(Return(1));

    // [Pre-Assert確認_正常系] - potr_internal_flow_control_on_payload_limit() が、&ctx、nullptr を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_on_payload_limit(&ctx, nullptr)).InSequence(order);

    // [Pre-Assert確認_正常系] - 取り込みの後に、thread_recv_session_adopt() が 1 回呼び出されること。
    // [Pre-Assert手順] - 採用したことを示す 1 を返す。
    EXPECT_CALL(mock_porter, thread_recv_session_adopt(_, _)).InSequence(order).WillOnce(Return(1));

    // Act
    // [サブ手順参照 名前=potrRecvThreadTcpDataTest.receiveData]
    receiveData(100U + 64U); // [手順] - ウィンドウ先頭より 64 先の通番の DATA を受信する。

    // Assert
    // [確認_正常系] - 受信ループが終了し、実行フラグが 0 であること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_RELAXED));
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// TCP で他の path から受信済みの DATA を受信した場合、重複として破棄して読み取りを続けることの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
TEST_F(potrRecvThreadTcpDataTest, duplicate_data_is_skipped_and_reading_continues)
{
    // Arrange

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 重複の DATA の後も、次のパケットの読み取りを 1 回行うこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_frame_reader_step(_, _, _, _, _, _)).Times(1);

    // [Pre-Assert確認_正常系] - 重複の DATA を配信しないこと。
    EXPECT_CALL(mock_porter, potr_internal_window_recv_pop(_, _)).Times(0);

    // Act
    // [サブ手順参照 名前=potrRecvThreadTcpDataTest.receiveData]
    receiveData(100U - 1U); // [手順] - ウィンドウ先頭より 1 前の通番の DATA を受信する。

    // Assert
    // [確認_正常系] - 読み取り失敗で受信ループが終了し、実行フラグが 0 であること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_RELAXED));
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// TCP で受けたフロー制御パケットを、形式が正しい場合は受け入れ、不正な場合は解析できない入力として、1 件だけ記録することの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
TEST_F(potrRecvThreadTcpDataTest, flow_control_is_recorded_once_and_passed_to_handler)
{
    // Arrange
    const uint8_t reasons[2] = {static_cast<uint8_t>(POTR_FLOW_CONTROL_REASON_CAPACITY), 0U};
    const int expected_results[2] = {static_cast<int>(POTR_TRACE_RESULT_OK),
                                     static_cast<int>(POTR_TRACE_DISCARD_MALFORMED)};
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);

    // [状態] - 通信記録を有効にし、理由が容量の抑制の要求 (正しい形式) と、理由のない抑制の要求 (不正な形式) を用意する。
    for (size_t i = 0U; i < 2U; i++)
    {
        SCOPED_TRACE(i);
        uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_SUPPRESS)};
        potr_packet pkt = {};
        payload[POTR_FLOW_CTRL_OFF_REASONS] = reasons[i];
        pkt.flags = POTR_FLAG_FLOW_CONTROL;
        pkt.payload = payload;
        pkt.payload_size = static_cast<uint16_t>(POTR_FLOW_CONTROL_PAYLOAD_SIZE);
        ctx.tcp_first_pkt_len[0] = first_pkt_buf.size();

        // Pre-Assert
        // [Pre-Assert確認_正常系 回数=2] - 先読みしたパケットを 1 回解析すること。
        // [Pre-Assert手順] - フロー制御パケットを返す。
        EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
            .WillOnce(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

        // [Pre-Assert確認_正常系 回数=2] - potr_internal_trace_point_record_recv() が、条件ごとの expected_results[i] を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter,
                    potr_internal_trace_point_record_recv(
                        &ctx, 0, _, _, Field(&potr_packet::flags, POTR_FLAG_FLOW_CONTROL), _, expected_results[i]))
            .Times(1);

        // [Pre-Assert確認_正常系 回数=2] - 形式の検査を行う potr_internal_flow_control_on_packet() が 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_flow_control_on_packet(&ctx, nullptr, _)).Times(1);

        // Act
        // [手順] - 受信処理を準備する。
        // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。(確認 2 回)
        ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
        ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。(確認 2 回)
        entry(entry_arg);          // [手順] - 受信ループを同じスレッドで同期実行する。

        // Assert
        // [確認_正常系] - 次の読み取りの EOF で受信ループが終了し、実行フラグが 0 であること。(確認 2 回)
        EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_RELAXED));
        Mock::VerifyAndClearExpectations(&mock_porter);
    }
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// TCP で受けたフロー制御パケットを、自分の役割で受け取る状態だけ受け入れた入力として記録し、TCP で使わない問い合わせを受け入れないことの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(potrRecvThreadTcpDataTest, flow_control_of_other_role_is_recorded_as_malformed)
{
    // Arrange
    // [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
    struct Case
    {
        potr_type type;
        potr_role role;
        int expected_results[3]; // 抑制の要求、使わない状態の値、問い合わせの順
        int padding;             // 構造体の末尾を 8 バイト境界にそろえるためのパディング
    };
    const int ok = static_cast<int>(POTR_TRACE_RESULT_OK);
    const int malformed = static_cast<int>(POTR_TRACE_DISCARD_MALFORMED);
    const Case cases[] = {
        {POTR_TYPE_TCP, POTR_ROLE_SENDER, {ok, malformed, malformed}, 0},
        {POTR_TYPE_TCP, POTR_ROLE_RECEIVER, {malformed, malformed, malformed}, 0},
        {POTR_TYPE_TCP_BIDIR, POTR_ROLE_SENDER, {ok, malformed, malformed}, 0},
        {POTR_TYPE_TCP_BIDIR, POTR_ROLE_RECEIVER, {ok, malformed, malformed}, 0},
    };
    const uint8_t suppress[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {
        static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_SUPPRESS), 0U, 0U, 0U, 1U,
        static_cast<uint8_t>(POTR_FLOW_CONTROL_REASON_CAPACITY)};
    const uint8_t unused[POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE] = {3U};
    const uint8_t query[POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE] = {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_QUERY)};
    const uint8_t *const payloads[3] = {suppress, unused, query};
    const size_t sizes[3] = {sizeof(suppress), sizeof(unused), sizeof(query)};
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);

    // [状態] - 通信記録を有効にし、TCP の 4 通りの通信種別と役割について、TCP で使う抑制の要求と、TCP では使わない 2 種の状態のパケットを用意する。
    for (const auto &item : cases)
    {
        for (size_t i = 0U; i < 3U; i++)
        {
            SCOPED_TRACE(Message() << "type " << item.type << ", role " << item.role << ", payload " << i);
            potr_packet pkt = {};
            pkt.flags = POTR_FLAG_FLOW_CONTROL;
            pkt.payload = payloads[i];
            pkt.payload_size = static_cast<uint16_t>(sizes[i]);
            ctx.service.type = item.type;
            ctx.role = item.role;
            ctx.tcp_first_pkt_len[0] = first_pkt_buf.size();

            // Pre-Assert
            // [Pre-Assert確認_正常系 回数=4*3] - 先読みしたパケットを 1 回解析すること。
            // [Pre-Assert手順] - フロー制御パケットを返す。
            EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
                .WillOnce(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

            // [Pre-Assert確認_正常系 回数=4*3] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
            EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);

            // [Pre-Assert確認_正常系 回数=4*3] - potr_internal_trace_point_record_recv() が、条件ごとの expected_results[i] を指定して 1 回だけ呼び出されること。
            EXPECT_CALL(mock_porter,
                        potr_internal_trace_point_record_recv(&ctx, 0, _, _, _, _, item.expected_results[i]))
                .Times(1);

            // [Pre-Assert確認_正常系 回数=4*3] - 反映するかどうかを決める potr_internal_flow_control_on_packet() が、状態によらず 1 回呼び出されること。
            EXPECT_CALL(mock_porter, potr_internal_flow_control_on_packet(&ctx, nullptr, _)).Times(1);

            // Act
            // [手順] - 受信処理を準備する。
            // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。(確認 4*3 回)
            ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
            entry(entry_arg); // [手順] - 受信ループを同じスレッドで同期実行する。

            // Assert
            Mock::VerifyAndClearExpectations(&mock_porter);
        }
    }
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// TCP で受けたパケットの認証と開封の失敗を、メモリの不足は資源の不足、TCP では使わない鍵のパケットは受け取らない種別、それ以外は認証の失敗として、1 件だけ記録し、先読みしたパケットを処理済みにすることの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(potrRecvThreadTcpDataTest, authentication_failure_is_recorded_by_cause)
{
    // Arrange
    // [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
    struct Case
    {
        potr_auth auth;
        int auth_result; // 認証の処理の戻り値
        int expected_result;
        uint16_t flags;
        uint16_t padding; // 構造体の末尾を 4 バイト境界にそろえるためのパディング
    };
    const uint16_t key = POTR_FLAG_KEY | POTR_FLAG_ENCRYPTED;

    // [状態] - 証明書方式の PING でメモリが不足した場合と認証に失敗した場合、鍵のパケットと HANDSHAKE、事前共有鍵方式の鍵のパケットと HANDSHAKE の 6 条件を用意する。
    const Case cases[] = {
        {POTR_AUTH_CERT, POTR_ERR_OUT_OF_MEMORY, POTR_TRACE_DISCARD_RESOURCE, POTR_FLAG_PING, 0U},
        {POTR_AUTH_CERT, POTR_ERR_PROTOCOL, POTR_TRACE_DISCARD_AUTHENTICATION, POTR_FLAG_PING, 0U},
        {POTR_AUTH_CERT, POTR_ERR_PROTOCOL, POTR_TRACE_DISCARD_MALFORMED, key, 0U},
        {POTR_AUTH_CERT, POTR_ERR_PROTOCOL, POTR_TRACE_DISCARD_AUTHENTICATION, POTR_FLAG_HANDSHAKE, 0U},
        {POTR_AUTH_PSK, POTR_ERR_PROTOCOL, POTR_TRACE_DISCARD_MALFORMED, key, 0U},
        {POTR_AUTH_PSK, POTR_ERR_PROTOCOL, POTR_TRACE_DISCARD_AUTHENTICATION, POTR_FLAG_HANDSHAKE, 0U},
    };
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx); // [状態] - 通信記録を有効にする。

    for (const auto &item : cases)
    {
        SCOPED_TRACE(Message() << "auth " << item.auth << ", auth_result " << item.auth_result << ", flags "
                               << item.flags);
        potr_packet pkt = {};
        pkt.flags = item.flags;
        ctx.service.auth = item.auth;
        ctx.tcp_first_pkt_len[0] = first_pkt_buf.size();

        // [状態] - thread_recv_authenticate_packet() から、条件ごとの auth_result を返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_authenticate_packet(&ctx, _, _, _, 0)).WillByDefault(Return(item.auth_result));

        // Pre-Assert
        // [Pre-Assert確認_異常系 回数=6] - 先読みしたパケットを 1 回解析すること。
        // [Pre-Assert手順] - 条件ごとの種別のパケットを返す。
        EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
            .WillOnce(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

        // [Pre-Assert確認_異常系 回数=6] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);

        // [Pre-Assert確認_異常系 回数=6] - potr_internal_trace_point_record_recv() が、条件ごとの expected_result を指定して 1 回だけ呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, _, _, _, _, item.expected_result))
            .Times(1);

        // Act
        // [手順] - 受信処理を準備する。
        // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。(確認 6 回)
        ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
        entry(entry_arg); // [手順] - 受信ループを同じスレッドで同期実行する。

        // Assert
        EXPECT_EQ(0U, ctx.tcp_first_pkt_len[0]); // [確認_異常系 回数=6] - 先読みしたパケットが処理済みであること。
        Mock::VerifyAndClearExpectations(&mock_porter);
    }
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// TCP で受けた、サービス ID の違うパケットを、認証の処理へ渡さずに、サービス ID の違いとして 1 件だけ記録し、読み取りを続けることの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(potrRecvThreadTcpDataTest, service_mismatch_is_recorded_once)
{
    // Arrange
    // [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
    potr_packet pkt = {};
    pkt.flags = POTR_FLAG_PING;
    pkt.service_id = 11;
    ctx.service.service_id = 10; // [状態] - 自分のサービス ID を 10、届くパケットのサービス ID を 11 とする。
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx); // [状態] - 通信記録を有効にする。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 先読みしたパケットを 1 回解析すること。
    // [Pre-Assert手順] - サービス ID が 11 の PING を返す。
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillOnce(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

    // [Pre-Assert確認_異常系] - 認証の処理の thread_recv_authenticate_packet() が呼び出されないこと。
    EXPECT_CALL(mock_porter, thread_recv_authenticate_packet(_, _, _, _, _)).Times(0);

    // [Pre-Assert確認_異常系] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);

    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が、サービス ID の違いを指定して 1 回だけ呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(
                                 &ctx, 0, _, POTR_PACKET_HEADER_SIZE, Field(&potr_packet::flags, POTR_FLAG_PING),
                                 nullptr, static_cast<int>(POTR_TRACE_DISCARD_SERVICE_MISMATCH)))
        .Times(1);

    // [Pre-Assert確認_正常系] - 続けて、次のパケットの読み取りを 1 回行うこと。
    // [Pre-Assert手順] - EOF を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_frame_reader_step(_, _, _, _, _, _)).WillOnce(Return(POTR_ERR_EOF));

    // Act
    // [手順] - 受信処理を準備する。
    // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
    entry(entry_arg); // [手順] - 受信ループを同じスレッドで同期実行する。

    // Assert
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// 先読みしたパケットを処理する前に受信を止められた場合に、処理と記録をせず、接続スレッドが未処理と見分けられるように先読みの長さを残すことの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(potrRecvThreadTcpDataTest, first_packet_is_left_when_stopped_before_handling)
{
    // Arrange
    // [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx); // [状態] - 通信記録を有効にする。

    // [状態] - ctx.tcp_recv_mutex を指定した cplat_local_lock_lock() が、受信の実行フラグを 0 にしてから、実際のロックを取得するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(ctx.tcp_recv_mutex, _))
        .WillByDefault(
            [this](cplat_local_lock *lock, cplat_timespan timeout)
            {
                cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return delegate_real_cplat_local_lock_lock(lock, timeout);
            });

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_packet_parse() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _)).Times(0);

    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);

    // Act
    // [手順] - 受信処理を準備する。
    // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
    entry(entry_arg); // [手順] - 受信ループを同じスレッドで同期実行する。

    // Assert
    // [確認_異常系] - 先読みしたパケットの長さが、96 [byte] のヘッダーの長さのまま残ること。
    EXPECT_EQ(static_cast<size_t>(POTR_PACKET_HEADER_SIZE), ctx.tcp_first_pkt_len[0]);
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// TCP で受けたパケットを、種別によらず 1 件だけ記録し、セッションを採用しない DATA と FIN、TCP では受け取らない種別を、破棄した理由とともに記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_F(potrRecvThreadTcpDataTest, each_packet_is_recorded_once_with_session_result)
{
    // Arrange
    // [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
    struct Case
    {
        uint16_t flags;
        uint16_t padding; // expected_result を 4 バイト境界にそろえるためのパディング
        int adopted;      // thread_recv_session_adopt() の戻り値
        int expected_result;
        int expected_pushes;       // 受信ウィンドウへ渡す回数
        int expected_fin_handling; // FIN の処理へ渡す回数
    };
    const int ok = static_cast<int>(POTR_TRACE_RESULT_OK);
    const int session = static_cast<int>(POTR_TRACE_DISCARD_SESSION);
    const int malformed = static_cast<int>(POTR_TRACE_DISCARD_MALFORMED);
    const Case cases[] = {
        {POTR_FLAG_DATA, 0U, 1, ok, 1, 0},          {POTR_FLAG_DATA, 0U, 0, session, 0, 0},
        {POTR_FLAG_FIN, 0U, 1, ok, 0, 1},           {POTR_FLAG_FIN, 0U, 0, session, 0, 0},
        {POTR_FLAG_PING, 0U, 0, ok, 0, 0},          {POTR_FLAG_FIN_ACK, 0U, 0, ok, 0, 0},
        {POTR_FLAG_NACK, 0U, 0, malformed, 0, 0},   {POTR_FLAG_REJECT, 0U, 0, malformed, 0, 0},
        {POTR_FLAG_REPORT, 0U, 0, malformed, 0, 0},
    };
    porter_test_owned_lock state_lock(&ctx.tcp_state_mutex); // [状態] - 経路の状態の排他を作る。
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);

    // [状態] - 通信記録を有効にし、セッションを採用する DATA と FIN、採用しない DATA と FIN、PING、FIN_ACK、TCP では受け取らない NACK、REJECT、REPORT の 9 条件を用意する。
    for (const auto &item : cases)
    {
        SCOPED_TRACE(Message() << "flags " << item.flags << ", adopted " << item.adopted);
        potr_packet pkt = {};
        pkt.flags = item.flags;
        pkt.seq_num = 99U;
        ctx.tcp_first_pkt_len[0] = first_pkt_buf.size();

        // [状態] - thread_recv_session_adopt() から、条件ごとの adopted を返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_session_adopt(_, _)).WillByDefault(Return(item.adopted));

        // Pre-Assert
        // [Pre-Assert確認_正常系 回数=9] - 先読みしたパケットを 1 回解析すること。
        // [Pre-Assert手順] - 条件ごとの種別のパケットを返す。
        EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
            .WillOnce(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

        // [Pre-Assert確認_正常系 回数=9] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
        Sequence push_order;
        Sequence fin_order;

        // [Pre-Assert確認_正常系 回数=9] - potr_internal_trace_point_record_recv() が、条件ごとの expected_result を指定して 1 回だけ呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(
                                     &ctx, 0, _, _, Field(&potr_packet::flags, item.flags), _, item.expected_result))
            .Times(1)
            .InSequence(push_order, fin_order);

        // [Pre-Assert確認_正常系 回数=9] - 記録の後に、potr_internal_window_recv_push() が expected_pushes 回呼び出されること。
        // [Pre-Assert手順] - 受信済みの重複であることを示す POTR_ERR_OUT_OF_WINDOW を返す。
        EXPECT_CALL(mock_porter, potr_internal_window_recv_push(&ctx.recv_window, _))
            .Times(item.expected_pushes)
            .InSequence(push_order)
            .WillRepeatedly(Return(POTR_ERR_OUT_OF_WINDOW));

        // [Pre-Assert確認_正常系 回数=9] - 記録の後に、thread_recv_fin_on_packet() が expected_fin_handling 回呼び出されること。
        // [Pre-Assert手順] - 残りの DATA を待つことを示す THREAD_RECV_FIN_PENDING を返す。
        EXPECT_CALL(mock_porter, thread_recv_fin_on_packet(_, _, _))
            .Times(item.expected_fin_handling)
            .InSequence(fin_order)
            .WillRepeatedly(Return(THREAD_RECV_FIN_PENDING));

        // Act
        // [手順] - 受信処理を準備する。
        // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。(確認 9 回)
        ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
        entry(entry_arg); // [手順] - 受信ループを同じスレッドで同期実行する。

        // Assert
        Mock::VerifyAndClearExpectations(&mock_porter);
    }
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// TCP で、フレームを 1 個処理するたびに記録による抑制の変化を相手への要求へ反映し、抑制中は待ち時間を 10 [ms] に抑え、時間切れでも停滞を確かめることの確認
// potr-req: id=POTR-TRACE-QUAL-002; uuid=2dcaf726-de2b-4d39-b02d-60269cd4d98c
TEST_F(potrRecvThreadTcpDataTest, trace_request_is_synced_after_each_frame)
{
    // Arrange
    // [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
    const uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {
        static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_RESUME), 0U, 0U, 0U, 1U, 0U};
    potr_packet pkt = {};
    std::vector<int64_t> waits;
    std::vector<std::string> order;
    pkt.flags = POTR_FLAG_FLOW_CONTROL;
    pkt.payload = payload;
    pkt.payload_size = static_cast<uint16_t>(POTR_FLOW_CONTROL_PAYLOAD_SIZE);
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    ctx.flow_control = reinterpret_cast<struct potr_internal_flow_control *>(&ctx);
    ctx.flow_control_config.request_interval = cplat_timespan{0, 200000000};

    // [状態] - 通信記録とフロー制御を使う受信側で、解除のパケットを先読み済みとする。
    // [状態] - potr_internal_packet_parse() から、pkt を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

    // [状態] - 記録による抑制中とする。
    ON_CALL(mock_porter, potr_internal_trace_recorder_is_suppressing(ctx.trace_recorder)).WillByDefault(Return(1));

    // [状態] - cplat_socket_watch_wait_readable_multi() から、待ち時間を記録し、1 回目は CPLAT_ERR_TIMEOUT、2 回目は ready[0] に 1 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan timeout,
                unsigned char *ready, cplat_error *)
            {
                waits.push_back(timeout.tv_sec * INT64_C(1000) + timeout.tv_nsec / INT64_C(1000000));
                order.push_back("wait");
                ready[0] = 1U;
                if (waits.size() == 1U)
                {
                    return CPLAT_ERR_TIMEOUT;
                }
                return CPLAT_OK;
            });

    // [状態] - パケットの処理、停滞の確認、相手への要求の呼び出しの順を記録する。
    ON_CALL(mock_porter, potr_internal_flow_control_on_packet(&ctx, _, _))
        .WillByDefault([&order](potr_context *, potr_internal_peer_context *, const potr_packet *)
                       { order.push_back("packet"); });

    // [状態] - potr_internal_trace_recorder_poll() の呼び出しを、"poll" として記録する。
    ON_CALL(mock_porter, potr_internal_trace_recorder_poll(ctx.trace_recorder))
        .WillByDefault([&order](potr_internal_trace_recorder *) { order.push_back("poll"); });

    // [状態] - potr_internal_flow_control_sync_trace() の呼び出しを、"sync" として記録する。
    ON_CALL(mock_porter, potr_internal_flow_control_sync_trace(&ctx))
        .WillByDefault([&order](potr_context *) { order.push_back("sync"); });

    // [状態] - potr_internal_flow_control_tick() の呼び出しを、"tick" として記録する。
    ON_CALL(mock_porter, potr_internal_flow_control_tick(&ctx, _))
        .WillByDefault([&order](potr_context *, cplat_monotonic_time) { order.push_back("tick"); });

    // Pre-Assert

    // Act
    // [手順] - 受信処理を準備する。
    // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
    ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);          // [手順] - 受信ループを同じスレッドで同期実行する。

    // Assert
    // [確認_正常系] - パケットを処理した直後と、待ちの時間切れの両方で、停滞を確かめてから相手への要求へ反映すること。
    EXPECT_EQ((std::vector<std::string>{"packet", "poll", "sync", "wait", "poll", "tick", "wait"}), order);
    EXPECT_EQ((std::vector<int64_t>{10, 10}), waits); // [確認_正常系] - 抑制中の待ち時間が 10 [ms] であること。
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// 通知キューの容量を超えて DATA を捨てた場合に、受信した経路だけでなく、すべての経路を閉じることの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
TEST_F(potrRecvThreadTcpDataTest, callback_queue_overflow_requests_close_of_all_paths)
{
    // Arrange
    const uint8_t payload[POTR_PAYLOAD_ELEM_HDR_SIZE + 1U] = {};
    potr_packet popped = {};
    popped.flags = POTR_FLAG_DATA;
    popped.payload = payload;
    popped.payload_size = static_cast<uint16_t>(sizeof(payload));

    // [状態] - potr_internal_window_recv_push() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_window_recv_push(&ctx.recv_window, _)).WillByDefault(Return(POTR_OK));

    // [状態] - potr_internal_window_recv_pop() から、popped を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_window_recv_pop(&ctx.recv_window, _))
        .WillByDefault(DoAll(SetArgPointee<1>(popped), Return(POTR_OK)));

    // [状態] - potr_internal_packet_unpack_next() から、1 回目はエレメントを返し、2 回目は POTR_ERR_EOF を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_unpack_next(_, _, _))
        .WillByDefault(
            [](const potr_packet *, size_t *offset, potr_packet *)
            {
                const int result = (*offset == 0U) ? POTR_OK : POTR_ERR_EOF;
                *offset = 1U;
                return result;
            });

    // [状態] - thread_recv_slot_deliver_payload_elem() から、通知キューの超過を記録して戻るように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(_, _))
        .WillByDefault([](thread_recv_slot *slot, const potr_packet *) { slot->flow_overflow = 1; });

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_tcp_conn_request_close_all() が ctx のアドレスを指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_conn_request_close_all(&ctx)).Times(1);

    // [Pre-Assert確認_異常系] - 次のパケットを読み取らないこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_frame_reader_step(_, _, _, _, _, _)).Times(0);

    // Act
    // [サブ手順参照 名前=potrRecvThreadTcpDataTest.receiveData]
    receiveData(100U);

    // Assert
    // [確認_異常系] - 受信スレッド動作フラグが 0 になること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_RELAXED));
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// 1:1 TCP で即時 FIN を受理して FIN_ACK を送信した後、受信ループを終了することの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
TEST_F(potrRecvThreadTcpDataTest, fin_fire_stops_tcp_recv_loop)
{
    // Arrange
    potr_packet pkt = {};
    pkt.flags = POTR_FLAG_FIN;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 先読みした FIN パケットを 1 回解析すること。
    // [Pre-Assert手順] - potr_internal_packet_parse() から、pkt を設定して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillOnce(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

    // [Pre-Assert確認_正常系] - FIN パケットを即時発動として判定すること。
    // [Pre-Assert手順] - thread_recv_fin_on_packet() から、出力引数に 7 を設定して THREAD_RECV_FIN_FIRE を返す。
    EXPECT_CALL(mock_porter, thread_recv_fin_on_packet(_, _, _))
        .WillOnce(DoAll(SetArgPointee<2>(7U), Return(THREAD_RECV_FIN_FIRE)));

    // [Pre-Assert確認_正常系] - FIN 発動処理 (FIN_ACK 送信等) を 1 回呼び出すこと。
    EXPECT_CALL(mock_porter, thread_recv_fin_fire(_, 7U)).Times(1);

    // [Pre-Assert確認_正常系] - FIN 発動後は次のパケット読み取りを行わず受信ループを終了すること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_frame_reader_step(_, _, _, _, _, _)).Times(0);

    // Act
    // [手順] - 受信処理を準備する。
    // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
    ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);          // [手順] - 受信ループを同じスレッドで同期実行する。

    // Assert
    // [確認_正常系] - 相手の正常 FIN 受理フラグが 1 になること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.tcp_peer_fin_received, CPLAT_MEMORY_ORDER_RELAXED));

    // [確認_正常系] - 受信スレッド動作フラグが 0 になること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_RELAXED));
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// 1:1 TCP で保留 FIN が DATA 到達により発動した後、受信ループを終了することの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
TEST_F(potrRecvThreadTcpDataTest, pending_fin_triggered_by_data_stops_tcp_recv_loop)
{
    // Arrange
    potr_packet pkt = {};
    pkt.flags = POTR_FLAG_DATA;
    pkt.seq_num = 1U;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 先読みした DATA パケットを 1 回解析すること。
    // [Pre-Assert手順] - potr_internal_packet_parse() から、pkt を設定して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillOnce(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

    // [Pre-Assert手順] - potr_internal_window_recv_push() から POTR_OK を返す。
    // [Pre-Assert確認_正常系] - 受信ウィンドウへの投入が成功すること。
    EXPECT_CALL(mock_porter, potr_internal_window_recv_push(&ctx.recv_window, _)).WillOnce(Return(POTR_OK));

    // [Pre-Assert手順] - potr_internal_window_recv_pop() から POTR_ERR_NOT_FOUND を返す。
    // [Pre-Assert確認_正常系] - 取り出す連続 DATA がない状態で保留 FIN 判定へ進むこと。
    EXPECT_CALL(mock_porter, potr_internal_window_recv_pop(&ctx.recv_window, _)).WillOnce(Return(POTR_ERR_NOT_FOUND));

    // [Pre-Assert手順] - thread_recv_fin_pending_reached() から、出力引数に 2 を設定して 1 を返す。
    // [Pre-Assert確認_正常系] - 保留 FIN の target 通番に追いついたと判定すること。
    EXPECT_CALL(mock_porter, thread_recv_fin_pending_reached(_, _)).WillOnce(DoAll(SetArgPointee<1>(2U), Return(1)));

    // [Pre-Assert確認_正常系] - 保留 FIN の発動処理を 1 回呼び出すこと。
    EXPECT_CALL(mock_porter, thread_recv_fin_fire(_, 2U)).Times(1);

    // [Pre-Assert確認_正常系] - 保留 FIN 発動後は次のパケット読み取りを行わず受信ループを終了すること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_frame_reader_step(_, _, _, _, _, _)).Times(0);

    // Act
    // [手順] - 受信処理を準備する。
    // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
    ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);          // [手順] - 受信ループを同じスレッドで同期実行する。

    // Assert
    // [確認_正常系] - 相手の正常 FIN 受理フラグが 1 になること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.tcp_peer_fin_received, CPLAT_MEMORY_ORDER_RELAXED));

    // [確認_正常系] - 受信スレッド動作フラグが 0 になること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_RELAXED));
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// 自局の閉じる処理が FIN_ACK を待つ間は、1:1 TCP で FIN を処理した後も、同じ経路の受信を続けることの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
TEST_F(potrRecvThreadTcpDataTest, fin_fire_keeps_reading_while_waiting_for_fin_ack)
{
    // Arrange
    potr_packet pkt = {};
    pkt.flags = POTR_FLAG_FIN;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 先読みした FIN パケットを 1 回解析すること。
    // [Pre-Assert手順] - potr_internal_packet_parse() から、pkt を設定して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillOnce(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

    // [Pre-Assert確認_正常系] - FIN パケットを即時発動として判定すること。
    // [Pre-Assert手順] - thread_recv_fin_on_packet() から、出力引数に 7 を設定して THREAD_RECV_FIN_FIRE を返す。
    EXPECT_CALL(mock_porter, thread_recv_fin_on_packet(_, _, _))
        .WillOnce(DoAll(SetArgPointee<2>(7U), Return(THREAD_RECV_FIN_FIRE)));

    // [Pre-Assert確認_正常系] - FIN 発動処理 (FIN_ACK 送信等) を 1 回呼び出すこと。
    // [Pre-Assert手順] - thread_recv_fin_fire() から、FIN_ACK を待っている状態として、終えた接続の世代 1 を記録して復帰する。
    EXPECT_CALL(mock_porter, thread_recv_fin_fire(_, 7U))
        .WillOnce([this](thread_recv_slot *, uint32_t) { ctx.tcp_finished_generation[0] = 1U; });

    // [Pre-Assert確認_正常系] - FIN を処理した後も、同じ経路で次のパケットを 1 回読み取ること。
    // [Pre-Assert手順] - potr_internal_tcp_frame_reader_step() から POTR_ERR_EOF を返し、受信ループを終える。
    EXPECT_CALL(mock_porter, potr_internal_tcp_frame_reader_step(_, _, _, _, _, _)).WillOnce(Return(POTR_ERR_EOF));

    // Act
    // [手順] - 受信処理を準備する。
    // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
    ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);          // [手順] - 受信ループを同じスレッドで同期実行する。

    // Assert
    // [確認_正常系] - 相手の正常 FIN 受理フラグが 1 になること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.tcp_peer_fin_received, CPLAT_MEMORY_ORDER_RELAXED));

    // [確認_正常系] - 受信スレッド動作フラグが 0 になること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_RELAXED));
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// 自局の閉じる処理が FIN_ACK を待つ間は、保留 FIN が DATA 到達により発動した後も、同じ経路の受信を続けることの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
TEST_F(potrRecvThreadTcpDataTest, pending_fin_keeps_reading_while_waiting_for_fin_ack)
{
    // Arrange
    potr_packet pkt = {};
    pkt.flags = POTR_FLAG_DATA;
    pkt.seq_num = 1U;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 先読みした DATA パケットを 1 回解析すること。
    // [Pre-Assert手順] - potr_internal_packet_parse() から、pkt を設定して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillOnce(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

    // [Pre-Assert手順] - potr_internal_window_recv_push() から POTR_OK を返す。
    // [Pre-Assert確認_正常系] - 受信ウィンドウへの投入が成功すること。
    EXPECT_CALL(mock_porter, potr_internal_window_recv_push(&ctx.recv_window, _)).WillOnce(Return(POTR_OK));

    // [Pre-Assert手順] - potr_internal_window_recv_pop() から POTR_ERR_NOT_FOUND を返す。
    // [Pre-Assert確認_正常系] - 取り出す連続 DATA がない状態で保留 FIN 判定へ進むこと。
    EXPECT_CALL(mock_porter, potr_internal_window_recv_pop(&ctx.recv_window, _)).WillOnce(Return(POTR_ERR_NOT_FOUND));

    // [Pre-Assert手順] - thread_recv_fin_pending_reached() から、出力引数に 2 を設定して 1 を返す。
    // [Pre-Assert確認_正常系] - 保留 FIN の target 通番に追いついたと判定すること。
    EXPECT_CALL(mock_porter, thread_recv_fin_pending_reached(_, _)).WillOnce(DoAll(SetArgPointee<1>(2U), Return(1)));

    // [Pre-Assert確認_正常系] - 保留 FIN の発動処理を 1 回呼び出すこと。
    // [Pre-Assert手順] - thread_recv_fin_fire() から、FIN_ACK を待っている状態として、終えた接続の世代 1 を記録して復帰する。
    EXPECT_CALL(mock_porter, thread_recv_fin_fire(_, 2U))
        .WillOnce([this](thread_recv_slot *, uint32_t) { ctx.tcp_finished_generation[0] = 1U; });

    // [Pre-Assert確認_正常系] - FIN を処理した後も、同じ経路で次のパケットを 1 回読み取ること。
    // [Pre-Assert手順] - potr_internal_tcp_frame_reader_step() から POTR_ERR_EOF を返し、受信ループを終える。
    EXPECT_CALL(mock_porter, potr_internal_tcp_frame_reader_step(_, _, _, _, _, _)).WillOnce(Return(POTR_ERR_EOF));

    // Act
    // [手順] - 受信処理を準備する。
    // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
    ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);          // [手順] - 受信ループを同じスレッドで同期実行する。

    // Assert
    // [確認_正常系] - 相手の正常 FIN 受理フラグが 1 になること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.tcp_peer_fin_received, CPLAT_MEMORY_ORDER_RELAXED));

    // [確認_正常系] - 受信スレッド動作フラグが 0 になること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_RELAXED));
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// TCP 受信スレッドが順序整列済み DATA を配信した直後に potr_internal_flow_control_on_received を呼び出すことの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
TEST_F(potrRecvThreadTcpDataTest, tcp_recv_data_calls_flow_control_on_received)
{
    // Arrange
    potr_packet pkt = {};
    pkt.flags = POTR_FLAG_DATA;
    pkt.seq_num = 100U;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_TCP;
    ctx.peer_session_id = 77U;
    ctx.peer_session_ts.tv_sec = 500;
    ctx.peer_session_ts.tv_nsec = 600;
    ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
        .WillByDefault(
            [](thread_recv_slot *slot, potr_context *context)
            {
                *slot = thread_recv_slot{}; // 実関数と同じく、未設定のメンバーを 0 にする。
                slot->ctx = context;
                slot->peer_session_id = &context->peer_session_id;
                slot->peer_session_ts = &context->peer_session_ts;
            }); // [状態] - 受信スロットに相手セッション識別子と時刻のポインターを結び付ける。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 先読みした DATA パケットを 1 回解析すること。
    // [Pre-Assert手順] - 通番 100 の DATA パケットを返す。
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillOnce(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

    // [Pre-Assert確認_正常系] - 受信ウィンドウへの投入が 1 回呼び出されること。
    // [Pre-Assert手順] - 投入成功 (POTR_OK) を返す。
    EXPECT_CALL(mock_porter, potr_internal_window_recv_push(&ctx.recv_window, _)).WillOnce(Return(POTR_OK));

    // [Pre-Assert確認_正常系] - 受信ウィンドウからの取り出しが 2 回呼び出されること。
    // [Pre-Assert手順] - 1 回目は通番 100 の DATA を返し、2 回目は空 (POTR_ERR_NOT_FOUND) を返す。
    EXPECT_CALL(mock_porter, potr_internal_window_recv_pop(&ctx.recv_window, _))
        .WillOnce(DoAll(SetArgPointee<1>(pkt), Return(POTR_OK)))
        .WillOnce(Return(POTR_ERR_NOT_FOUND));

    // [Pre-Assert確認_正常系] - ペイロードの取り出しが 1 回呼び出されること。
    // [Pre-Assert手順] - 取り出す要素なしを返す。
    EXPECT_CALL(mock_porter, potr_internal_packet_unpack_next(_, _, _)).WillOnce(Return(POTR_ERR_NOT_FOUND));

    // [Pre-Assert確認_正常系] - TCP DATA 配信後に次通番 101、data_packet=1 でフロー制御通知処理が 1 回呼び出されること。
    EXPECT_CALL(mock_porter,
                potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, 77U, &ctx.peer_session_ts, 101U, 1, 0U))
        .Times(1);

    // Act
    int actual_ret = potr_internal_tcp_recv_thread_start(&ctx, 0); // [手順] - TCP 受信処理を準備する。
    ASSERT_NE(nullptr, entry);                                     // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                              // [手順] - TCP 受信ループを同期実行する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - TCP 受信スレッド開始準備が成功すること。

    // [確認_正常系] - 後続の読み取り失敗で受信ループが終了すること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_RELAXED));
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

// TCP 受信でフレーム途中の監視期限超過・解除で部分フレームを配信せず終了することの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
TEST_F(potrRecvThreadTcpDataTest, tcp_mid_frame_timeout_and_cancel_do_not_deliver_partial_frame)
{
    // Arrange
    ctx.tcp_first_pkt_len[0] = 0U;
    ctx.health_interval = potr_time_setting{cplat_timespan{0, 100000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.health_timeout = potr_time_setting{cplat_timespan{0, 500000000}, POTR_TIME_CONTROL_VALUE, 0U};
    int wait_calls = 0;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_watch_wait_readable_multi() が 1、ctx.tcp_conn_cancel[0] を指定して 3 回呼び出されること。
    // [Pre-Assert手順] - cplat_socket_watch_wait_readable_multi() から 1 回目は ready[0] に 1 を設定して CPLAT_OK を、2 回目は ready[0] に 0 を設定して CPLAT_ERR_TIMEOUT を、3 回目は CPLAT_ERR_CANCELED を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, ctx.tcp_conn_cancel[0], _, _, _))
        .WillOnce(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                wait_calls++;
                ready[0] = 1U;
                return CPLAT_OK;
            })
        .WillOnce(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                wait_calls++;
                ready[0] = 0U;
                return CPLAT_ERR_TIMEOUT;
            })
        .WillOnce(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *,
                cplat_error *)
            {
                wait_calls++;
                return CPLAT_ERR_CANCELED;
            });

    // [Pre-Assert確認_正常系] - potr_internal_tcp_frame_reader_step() が 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_tcp_frame_reader_step() から、出力引数に 0 を設定して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_frame_reader_step(_, _, _, _, _, _))
        .WillOnce(DoAll(SetArgPointee<4>(0), Return(POTR_OK)));

    // [Pre-Assert確認_正常系] - cplat_monotonic_time_now() が 1 回以上呼び出されること。
    // [Pre-Assert手順] - cplat_monotonic_time_now() から、単調時刻に 0 秒 100000000 ナノ秒を設定して CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .Times(AtLeast(1))
        .WillRepeatedly(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{0, 100000000};
                return CPLAT_OK;
            });

    // [Pre-Assert確認_正常系] - potr_internal_packet_parse() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_packet_parse(_, _, _)).Times(0);

    // Act
    // [手順] - 受信処理を準備する。
    // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
    ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);          // [手順] - 受信ループを同じスレッドで同期実行する。

    // Assert
    EXPECT_EQ(3, wait_calls); // [確認_正常系] - 部分受信、監視タイムアウト、解除の順で処理されたこと。
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

namespace
{

/** TCP のフレームの読み取りをやめた位置と、記録と警告の組です。 */
struct TcpProtocolErrorParam
{
    const char *name;
    const char *expected_warning;
    size_t received;
    int64_t expected_records;
};

void PrintTo(const TcpProtocolErrorParam &, std::ostream *);
void PrintTo(const TcpProtocolErrorParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", received: " << p.received << ", expected_records: " << p.expected_records;
}

} // namespace

class potrRecvThreadTcpProtocolErrorTest : public potrRecvThreadTcpDataTest,
                                           public WithParamInterface<TcpProtocolErrorParam>
{
};

// TCP で受信容量を超えるフレームを受信した場合だけ、大きすぎるパケットとして記録してから切断することの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp]
TEST_P(potrRecvThreadTcpProtocolErrorTest, only_oversized_frame_is_recorded_before_disconnect)
{
    // Arrange
    const TcpProtocolErrorParam &param = GetParam();
    potr_packet pkt = {};
    pkt.service_id = 11;
    ctx.service.service_id = 11;
    ctx.tcp_first_pkt_len[0] = 0U; // [状態] - 先読みしたパケットがない状態にする。
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);

    // [状態] - potr_internal_packet_parse() から、サービス ID が一致するパケットを設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - フレームの読み取りを、受信バッファーの大きさを指定して 1 回行うこと。
    // [Pre-Assert手順] - 読み取った長さを param.received、ヘッダーが示すペイロード長を 1,401 にして POTR_ERR_PROTOCOL を返す。
    EXPECT_CALL(mock_porter,
                potr_internal_tcp_frame_reader_step(_, _, recv_buf.data(), POTR_PACKET_HEADER_SIZE + 1400U, _, _))
        .WillOnce(
            [&](potr_internal_tcp_frame_reader *reader, cplat_socket, uint8_t *buf, size_t, int *, cplat_error *)
            {
                buf[POTR_PACKET_PAYLOAD_SIZE_OFFSET] = static_cast<uint8_t>(1401U >> 8);
                buf[POTR_PACKET_PAYLOAD_SIZE_OFFSET + 1U] = static_cast<uint8_t>(1401U & 0xFFU);
                reader->received = param.received;
                return POTR_ERR_PROTOCOL;
            });

    // [Pre-Assert確認_異常系] - POTR_TRACE_DISCARD_TOO_LARGE を指定した記録を、param.expected_records 回行うこと。
    EXPECT_CALL(mock_porter,
                potr_internal_trace_point_record_recv(&ctx, 0, recv_buf.data(), POTR_PACKET_HEADER_SIZE + 1401U, _,
                                                      nullptr, static_cast<int>(POTR_TRACE_DISCARD_TOO_LARGE)))
        .Times(static_cast<int>(param.expected_records));

    // [Pre-Assert確認_異常系] - この接続の切断を 1 回要求すること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_conn_request_close(&ctx, 0, 1U)).Times(1);

    // [Pre-Assert確認_異常系] - ほかの出力を、任意の回数行うこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());

    // [Pre-Assert確認_異常系] - param.expected_warning を含む WARNING を 1 回出力すること。
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr(param.expected_warning)))
        .Times(1);

    // Act
    // [手順] - 受信処理を準備する。
    // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
    ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);          // [手順] - 受信ループを同じスレッドで同期実行する。

    // Assert
    // [確認_異常系] - 受信ループが終了し、実行フラグが 0 であること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_RELAXED));
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Positions, potrRecvThreadTcpProtocolErrorTest,
                         Values(TcpProtocolErrorParam{"oversized", "oversized payload, disconnecting",
                                                      POTR_PACKET_HEADER_SIZE, 1},
                                TcpProtocolErrorParam{"other_version", "unsupported protocol version, disconnecting",
                                                      POTR_PACKET_VERSION_PREFIX_SIZE, 0}),
                         [](const TestParamInfo<TcpProtocolErrorParam> &param_info)
                         { return std::string(param_info.param.name); });

/* 接続の最初の PING または DATA の番号ごとの、受け入れるかどうか。 */
struct connection_start_case
{
    const char *name;
    uint16_t flags;
    uint16_t _pad;
    uint32_t seq_num;
    int is_checked;        /* ほかの経路で 0 番を受けた後である場合は 1 */
    int expected_accepted; /* 受け入れる場合は 1 */
};

void PrintTo(const connection_start_case &, std::ostream *);
void PrintTo(const connection_start_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", flags: " << p.flags << ", seq_num: " << p.seq_num
        << ", is_checked: " << p.is_checked << ", expected_accepted: " << p.expected_accepted;
}

class potrRecvThreadTcpStartTest : public potrRecvThreadTcpDataTest, public WithParamInterface<connection_start_case>
{
};

// 接続のどの経路でも 0 番を受けていないのに途中の番号から始まる経路を、相手だけが続けている前の接続とみなして閉じることの確認
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.SetUp 回数=PARAM]
TEST_P(potrRecvThreadTcpStartTest, connection_not_starting_from_zero_is_closed)
{
    // Arrange
    const connection_start_case param = GetParam();
    porter_test_owned_lock state_lock(&ctx.tcp_state_mutex); // [状態] - 経路の状態の排他を作る。
    potr_packet pkt = {};
    pkt.flags = param.flags;
    pkt.seq_num = param.seq_num;

    // [状態] - 接続が 0 番から始まったことを確かめ終えたかを param.is_checked にする。
    ctx.tcp_recv_start_checked = param.is_checked;

    // [状態] - potr_internal_packet_parse() から、pkt を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(pkt), Return(POTR_OK)));

    // [状態] - potr_internal_window_recv_push() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_window_recv_push(&ctx.recv_window, _)).WillByDefault(Return(POTR_OK));

    // [状態] - potr_internal_window_recv_pop() から POTR_ERR_NOT_FOUND を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_window_recv_pop(&ctx.recv_window, _)).WillByDefault(Return(POTR_ERR_NOT_FOUND));

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - 受け入れた場合だけ、次のパケットの読み取りへ進むこと。
    // [Pre-Assert手順] - potr_internal_tcp_frame_reader_step() から POTR_ERR_EOF を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_frame_reader_step(_, _, _, _, _, _))
        .Times(param.expected_accepted)
        .WillRepeatedly(Return(POTR_ERR_EOF));

    // [Pre-Assert確認_正常系 回数=PARAM] - 受信した経路だけを閉じ、すべての経路は閉じないこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_conn_request_close_all(_)).Times(0);

    // [Pre-Assert確認_異常系 回数=PARAM] - 終了した経路の接続を閉じる要求を 1 回出すこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_conn_request_close(&ctx, 0, 1U)).Times(1);

    // Act
    // [手順] - 受信処理を準備する。
    // [状態確認] - potr_internal_tcp_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_tcp_recv_thread_start(&ctx, 0));
    ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);          // [手順] - 受信ループを同じスレッドで同期実行する。

    // Assert
    // [確認_正常系 回数=PARAM] - 受け入れた場合だけ、確かめ終えた記録が 1 であること。
    EXPECT_EQ(param.expected_accepted, ctx.tcp_recv_start_checked);
}
// [サブ手順参照 名前=potrRecvThreadTcpDataTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(, potrRecvThreadTcpStartTest,
                         Values(connection_start_case{"ping_zero", POTR_FLAG_PING, 0U, 0U, 0, 1},
                                connection_start_case{"data_zero", POTR_FLAG_DATA, 0U, 0U, 0, 1},
                                connection_start_case{"ping_three", POTR_FLAG_PING, 0U, 3U, 0, 0},
                                connection_start_case{"data_three", POTR_FLAG_DATA, 0U, 3U, 0, 0},
                                connection_start_case{"added_path_ping_three", POTR_FLAG_PING, 0U, 3U, 1, 1}),
                         [](const TestParamInfo<connection_start_case> &param_info)
                         { return std::string(param_info.param.name); });
