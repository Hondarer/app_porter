/**
 *******************************************************************************
 *  @file           threadRecvWindowResendTimeoutTest.cc
 *  @brief          再送を求めた欠番が埋まらない場合に、再送を求め直し、期限を過ぎると切断することを検証します (AC-26)。
 *
 *******************************************************************************
 */
#include "threadRecvWindowRawFixture.h"
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>

#include <algorithm>
#include <cstdint>
#include <tuple>
#include <vector>

namespace
{

/** 再送する UDP の通信種別と、自局の役割の組です。 */
struct ResendType
{
    const char *name;
    potr_type type;
    potr_role role;
    int is_multi_peer;
    int starts_key; /**< 証明書方式で、自局が鍵の確立を始めるか。 */
};

void PrintTo(const ResendType &, std::ostream *);
void PrintTo(const ResendType &p, std::ostream *os)
{
    *os << p.name;
}

const ResendType kResendTypes[] = {{"unicast", POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER, 0, 1},
                                   {"multicast", POTR_TYPE_MULTICAST, POTR_ROLE_RECEIVER, 0, 1},
                                   {"broadcast", POTR_TYPE_BROADCAST, POTR_ROLE_RECEIVER, 0, 1},
                                   {"unicast_bidir_receiver", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_RECEIVER, 0, 0},
                                   {"unicast_bidir_sender", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_SENDER, 0, 1},
                                   {"unicast_bidir_n1_server", POTR_TYPE_UNICAST_BIDIR_N1, POTR_ROLE_RECEIVER, 1, 0},
                                   {"unicast_bidir_n1_client", POTR_TYPE_UNICAST_BIDIR_N1, POTR_ROLE_SENDER, 0, 1}};

constexpr int64_t kResendTimeoutMs = 1000; /**< 実効の health_timeout。 */
constexpr int64_t kRetryIntervalMs = 100;  /**< 再送を求め直す間隔。期限の 10 分の 1。 */
constexpr size_t kReceiveCapacity = 5000U;

} // namespace

/** 接続済みで、通番 100 を待っている局を用意する土台です。欠番を待つ時間は 0 です。 */
class threadRecvWindowResendTest : public threadRecvWindowRawTest
{
  protected:
    // [サブ手順 名前=threadRecvWindowResendTest.SetUp]
    void SetUp() override
    {
        // [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
        threadRecvWindowRawTest::SetUp();

        if (resendType().is_multi_peer != 0)
        {
            // [サブ手順参照 名前=threadRecvWindowRawTest.UseGroupPeer]
            // [状態確認] - UseGroupPeer() で致命的な失敗が発生しないこと。
            ASSERT_NO_FATAL_FAILURE(UseGroupPeer());
            peer.path_logical_alive[0] = 1;
            peer.dest_addr[0].address = 1U;
            peer.dest_addr[0].port = cplat_hton16(4000U);
        }

        ctx.service.type = resendType().type;
        ctx.role = resendType().role;
        ctx.is_multi_peer = resendType().is_multi_peer;
        ctx.service.src_port = 4000U;
        ctx.src_addr_resolved[0] = 1U;
        ctx.n_path = 1;
        ctx.path_logical_alive[0] = 1;
        cplat_atomic_store_i32(slot.health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
        cplat_atomic_store_u8(&slot.path_ping_state[0], POTR_PING_STATE_NORMAL, CPLAT_MEMORY_ORDER_RELAXED);
        slot.session_id = &ctx.session_id;
        slot.session_ts = &ctx.session_ts;
        ctx.dest_addr[0].address = 1U;
        ctx.dest_addr[0].port = cplat_hton16(4000U);
        slot.dest_addr = ctx.dest_addr;
        potr_internal_tx_session_init(&ctx.tx_session);
        slot.tx_session = &ctx.tx_session;
        ctx.recv_buf = wire_buf;

        // [状態] - 実効の health_timeout を 1 秒、欠番を待つ時間を 0 とする。
        ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;
        ctx.health_timeout.value = cplat_timespan{1, 0};
        ctx.reorder_wait = cplat_timespan{0, 0};
        now = cplat_monotonic_time{1000, 0};

        // [状態] - cplat_socket_get_receive_buffer_size() から、5000 バイトを設定して CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_get_receive_buffer_size(_, _, _))
            .WillByDefault(DoAll(SetArgPointee<1>(kReceiveCapacity), Return(CPLAT_OK)));

        // [状態] - potr_internal_udp_sendto() から、NACK が求めた通番の列と、その先頭を残して POTR_OK を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
                {
                    potr_packet sent = {};
                    EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&sent, wire, size));
                    requests.push_back(requestedSequences(sent));
                    requested.push_back(sent.ack_num);
                    return POTR_OK;
                });
    }
    // [サブ手順終了]

    /** 通番 seq_num の DATA を受ける。 */
    void receiveData(uint32_t seq_num)
    {
        const DataPacket packet(seq_num, "d");
        (void)thread_recv_window_accept_outer(&slot, &packet.packet, 0);
    }

    /** 次に割り当てる通番が seq_num の PING を受ける。 */
    void receivePing(uint32_t seq_num)
    {
        potr_packet packet = {};
        packet.flags = POTR_FLAG_PING;
        packet.seq_num = seq_num;
        thread_recv_window_scan_ping_gap(&slot, &packet, 0);
    }

    /** 1 ミリ秒ずつ時刻を進めながら、期限の経過を処理する。割り込み PING を要求された回数を返す。 */
    int checkFor(int64_t milliseconds)
    {
        int wakes = 0;

        for (int64_t i = 0; i < milliseconds; i++)
        {
            advanceMs(1);
            thread_recv_window_check_reorder_timeout(&slot);
            wakes += thread_recv_window_check_resend_timeout(&slot);
        }

        return wakes;
    }

    /** 最初の再送を求めるまで、1 ミリ秒ずつ期限の経過を処理する。multicast と broadcast では、最大 5 ミリ秒かかる。 */
    void waitFirstRequest()
    {
        for (int i = 0; i < 5 && requested.empty(); i++)
        {
            (void)checkFor(1);
        }
    }

    /** 経路のソケットが空になったことを記録し、期限の経過を処理する。 */
    int checkAfterEmptied()
    {
        ctx.recv_backlog_read[0] = (std::max)(ctx.recv_backlog_read[0], ctx.recv_backlog_end[0]);
        return thread_recv_window_check_resend_timeout(&slot);
    }

    /** 通信種別と、自局の役割を返す。 */
    virtual const ResendType &resendType() const = 0;

    std::vector<uint32_t> requested;             /**< 送った再送の要求ごとの、先頭の通番。 */
    std::vector<std::vector<uint32_t>> requests; /**< 送った再送の要求ごとの、求めた通番。 */
    uint8_t wire_buf[256] = {};
};

/** 通信種別ごとに確かめる土台です。 */
class threadRecvWindowResendTimeoutTest : public threadRecvWindowResendTest, public WithParamInterface<ResendType>
{
  protected:
    const ResendType &resendType() const override
    {
        return GetParam();
    }
};

INSTANTIATE_TEST_SUITE_P(Types, threadRecvWindowResendTimeoutTest, ValuesIn(kResendTypes),
                         [](const TestParamInfo<ResendType> &p) { return std::string(p.param.name); });

// 何も届かない間も期限の 10 分の 1 ごとに再送を求め直し、期限を過ぎると、届いていた分を読み終えた時点で 1 回だけ切断することの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(threadRecvWindowResendTimeoutTest, retries_until_deadline_then_disconnects)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowResendTest.SetUp 回数=PARAM]
    ctx.recv_backlog_read[0] = 700U; // [状態] - ソケットから、すでに 700 バイトを読んだ状態にする。

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - ほかの診断ログが、任意の回数出力されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());

    // [Pre-Assert確認_異常系 回数=PARAM] - 欠番の通番 100 と、待った時間 1.250 秒を載せた WARNING が 1 回出力されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, _,
                                                   AllOf(HasSubstr("seq=100"), HasSubstr("1.250000000s"))))
        .Times(1);

    // Act
    receiveData(kFirstSeq + 1U); // [手順] - 通番 100 を受けずに、通番 101 の DATA を受ける。
    waitFirstRequest();          // [手順] - 最初の再送を求めるまで、期限の経過を処理する。
    const size_t first_requests = requested.size();
    int wakes = checkFor(kResendTimeoutMs - 1); // [手順] - 期限の 1 ミリ秒前まで、期限の経過を処理する。
    const size_t requests_before = requested.size();
    wakes += checkFor(250); // [手順] - 期限を過ぎてから、249 ミリ秒の間、期限の経過を処理する。

    // [手順] - 期限の後に、受信バッファーより 1 バイト少ない分を読む。
    ctx.recv_backlog_read[0] += kReceiveCapacity - 1U;
    wakes += thread_recv_window_check_resend_timeout(&slot); // [手順] - 期限の経過を処理する。
    const size_t disconnected_before = countEvent(POTR_EVENT_DISCONNECTED);
    ctx.recv_backlog_read[0] += 1U; // [手順] - さらに 1 バイトを読む。
    advanceMs(1);
    wakes += thread_recv_window_check_resend_timeout(&slot); // [手順] - 期限の経過を処理する。
    wakes += checkFor(kResendTimeoutMs * 2);                 // [手順] - 続けて 2 秒の間、期限の経過を処理する。

    // Assert
    EXPECT_EQ(1U, first_requests); // [確認_正常系 回数=PARAM] - 5 ミリ秒以内に、再送を 1 回求めること。

    // [確認_正常系 回数=PARAM] - 期限の前に、100 ミリ秒ごとに 9 回求め直すこと。
    EXPECT_EQ(static_cast<size_t>(kResendTimeoutMs / kRetryIntervalMs) - 1U, requests_before - first_requests);

    // [確認_正常系 回数=PARAM] - 期限の後に再送を求めず、求めた通番がすべて 100 であること。
    EXPECT_EQ(std::vector<uint32_t>(requests_before, kFirstSeq), requested);

    // [確認_正常系 回数=PARAM] - 届いていた分を読み終えるまで、切断の通知がないこと。
    EXPECT_EQ(0U, disconnected_before);
    EXPECT_EQ(1U, countEvent(POTR_EVENT_DISCONNECTED)); // [確認_異常系 回数=PARAM] - 切断の通知が 1 回であること。
    EXPECT_EQ(0U, countEvent(POTR_EVENT_DATA));         // [確認_異常系 回数=PARAM] - 保持していた DATA を渡さないこと。

    // [確認_異常系 回数=PARAM] - 割り込み PING の要求が、双方向の種別で 1 回、片方向の種別で 0 回であること。
    EXPECT_EQ(is_bidirectional_udp_type(GetParam().type) ? 1 : 0, wakes);
    EXPECT_EQ(0, *slot.peer_session_known);              // [確認_異常系 回数=PARAM] - 相手のセッションを忘れること。
    EXPECT_EQ(0, slot.recv_gap->resend_wait.is_waiting); // [確認_異常系 回数=PARAM] - 再送を待つ状態を終えること。
}

// 欠番を待つ時間が 0 でない場合に、期限を、欠番を見つけた時点ではなく、再送を最初に求めた時点から数えることの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(threadRecvWindowResendTimeoutTest, deadline_starts_at_first_request)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowResendTest.SetUp 回数=PARAM]
    ctx.reorder_wait = cplat_timespan{0, kReorderTimeoutMs * 1000000}; // [状態] - 欠番を待つ時間を 50 ミリ秒とする。
    int64_t requested_after_ms = 0;

    // Pre-Assert

    // Act
    receiveData(kFirstSeq + 1U); // [手順] - 通番 100 を受けずに、通番 101 の DATA を受ける。

    // [手順] - 再送を求めるまで、1 ミリ秒ずつ期限の経過を処理する。
    while (requested.empty() && requested_after_ms < 2 * kReorderTimeoutMs)
    {
        advanceMs(1);
        requested_after_ms++;
        thread_recv_window_check_reorder_timeout(&slot);
    }

    (void)checkFor(kResendTimeoutMs - 1);
    (void)checkAfterEmptied(); // [手順] - 最初の要求から 999 ミリ秒後に、ソケットを空にして期限の経過を処理する。
    const size_t before = countEvent(POTR_EVENT_DISCONNECTED);
    (void)checkFor(1);
    (void)checkAfterEmptied(); // [手順] - 最初の要求から 1000 ミリ秒後に、ソケットを空にして期限の経過を処理する。

    // Assert
    // [確認_正常系 回数=PARAM] - 50 ミリ秒以上待って再送を求めること。
    EXPECT_LE(kReorderTimeoutMs, requested_after_ms);
    EXPECT_EQ(0U, before);                              // [確認_正常系 回数=PARAM] - 期限の前に切断の通知がないこと。
    EXPECT_EQ(1U, countEvent(POTR_EVENT_DISCONNECTED)); // [確認_異常系 回数=PARAM] - 期限で切断の通知があること。
}

// 期限を過ぎた後でも、届いていた分に再送が含まれていれば、切断せずにすべてを渡すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(threadRecvWindowResendTimeoutTest, arrived_resend_after_deadline_keeps_connection)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowResendTest.SetUp 回数=PARAM]
    receiveData(kFirstSeq + 1U); // [状態] - 通番 100 を受けずに、通番 101 の DATA を受ける。
    waitFirstRequest();
    (void)checkFor(kResendTimeoutMs); // [状態] - 期限を過ぎ、届いていた分を読み終えるのを待っている状態にする。
    ASSERT_NE(0, slot.recv_gap->resend_wait.is_expired); // [状態確認] - 期限を過ぎた状態であること。

    // Pre-Assert

    // Act
    receiveData(kFirstSeq);               // [手順] - 通番 100 の DATA を受ける。
    (void)checkAfterEmptied();            // [手順] - ソケットを空にして、期限の経過を処理する。
    (void)checkFor(kResendTimeoutMs * 2); // [手順] - 続けて 2 秒の間、期限の経過を処理する。

    // Assert
    EXPECT_EQ(0U, countEvent(POTR_EVENT_DISCONNECTED));  // [確認_正常系 回数=PARAM] - 切断の通知がないこと。
    EXPECT_EQ(2U, countEvent(POTR_EVENT_DATA));          // [確認_正常系 回数=PARAM] - DATA が 2 件渡ること。
    EXPECT_EQ(0, slot.recv_gap->resend_wait.is_waiting); // [確認_正常系 回数=PARAM] - 再送を待つ状態を終えること。
}

// 先頭の欠番が埋まった後の次の欠番の期限を、次の欠番の再送を求めた時点から数えることの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(threadRecvWindowResendTimeoutTest, next_gap_has_its_own_deadline)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowResendTest.SetUp 回数=PARAM]
    receiveData(kFirstSeq + 1U); // [状態] - 通番 100 を受けずに、通番 101 の DATA を受ける。
    receiveData(kFirstSeq + 3U); // [状態] - 通番 102 を受けずに、通番 103 の DATA を受ける。
    waitFirstRequest();
    (void)checkFor(950); // [状態] - 最初の要求から 950 ミリ秒を過ぎ、次に求められる時刻も過ぎた状態にする。

    // Pre-Assert

    // Act
    receiveData(kFirstSeq);               // [手順] - 通番 100 の DATA を受ける。
    (void)checkFor(kResendTimeoutMs - 1); // [手順] - 999 ミリ秒の間、期限の経過を処理する。
    (void)checkAfterEmptied();            // [手順] - ソケットを空にして、期限の経過を処理する。
    const size_t before = countEvent(POTR_EVENT_DISCONNECTED);
    (void)checkFor(1);
    (void)checkAfterEmptied(); // [手順] - さらに 1 ミリ秒後に、ソケットを空にして期限の経過を処理する。

    // Assert
    EXPECT_EQ(kFirstSeq + 2U, requested.back()); // [確認_正常系 回数=PARAM] - 最後に求めた通番が 102 であること。
    EXPECT_EQ(0U, before); // [確認_正常系 回数=PARAM] - 通番 102 の期限の前に切断の通知がないこと。
    EXPECT_EQ(1U, countEvent(POTR_EVENT_DISCONNECTED)); // [確認_異常系 回数=PARAM] - 期限で切断の通知があること。
}

// 監視を無効にしている場合に、監視の既定の期限である 10 秒で切断し、その 10 分の 1 ごとに再送を求め直すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(threadRecvWindowResendTimeoutTest, uses_default_timeout_without_monitoring)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowResendTest.SetUp 回数=PARAM]
    ctx.health_timeout.control = POTR_TIME_CONTROL_DISABLED; // [状態] - 監視を無効にする。

    // Pre-Assert

    // Act
    receiveData(kFirstSeq + 1U); // [手順] - 通番 100 を受けずに、通番 101 の DATA を受ける。
    waitFirstRequest();          // [手順] - 最初の再送を求めるまで、期限の経過を処理する。
    const size_t first_requests = requested.size();
    (void)checkFor(static_cast<int64_t>(POTR_DEFAULT_UDP_HEALTH_TIMEOUT_MS) - 1);
    (void)checkAfterEmptied(); // [手順] - 9999 ミリ秒後に、ソケットを空にして期限の経過を処理する。
    const size_t before = countEvent(POTR_EVENT_DISCONNECTED);
    (void)checkFor(1);
    (void)checkAfterEmptied(); // [手順] - 10000 ミリ秒後に、ソケットを空にして期限の経過を処理する。

    // Assert
    EXPECT_EQ(9U, requested.size() - first_requests);   // [確認_正常系 回数=PARAM] - 1 秒ごとに 9 回求め直すこと。
    EXPECT_EQ(0U, before);                              // [確認_正常系 回数=PARAM] - 期限の前に切断の通知がないこと。
    EXPECT_EQ(1U, countEvent(POTR_EVENT_DISCONNECTED)); // [確認_異常系 回数=PARAM] - 期限で切断の通知があること。
}

// FIN を保留している間に期限を過ぎた場合に、FIN による切断として終え、鍵の確立の状態を残すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(threadRecvWindowResendTimeoutTest, pending_fin_is_fired_at_deadline)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowResendTest.SetUp 回数=PARAM]
    ctx.service.auth = POTR_AUTH_CERT; // [状態] - 証明書方式とする。
    receiveData(kFirstSeq + 1U);       // [状態] - 通番 100 を受けずに、通番 101 の DATA を受ける。
    waitFirstRequest();
    *slot.pending_fin = 1;
    *slot.fin_target_seq = kFirstSeq + 2U; // [状態] - 通番 102 を目標とする FIN を保留した状態にする。
    (void)checkFor(kResendTimeoutMs);      // [状態] - 期限を過ぎた状態にする。

    // Pre-Assert
    // [Pre-Assert確認_異常系 回数=PARAM] - thread_recv_fin_fire() が、&slot と通番 102 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_fin_fire(&slot, kFirstSeq + 2U)).Times(1);

    // [Pre-Assert確認_異常系 回数=PARAM] - potr_internal_certificate_state_dispose() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_certificate_state_dispose(_)).Times(0);

    // Act
    const int wakes = checkAfterEmptied(); // [手順] - ソケットを空にして、期限の経過を処理する。

    // Assert
    EXPECT_EQ(0, wakes); // [確認_異常系 回数=PARAM] - 割り込み PING を要求しないこと。

    // [確認_異常系 回数=PARAM] - thread_recv_fin_fire() のほかに、切断を通知しないこと。
    EXPECT_EQ(0U, countEvent(POTR_EVENT_DISCONNECTED));
}

// 証明書方式で、鍵の確立を始める側だけが、期限による切断で鍵の確立の状態を消すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(threadRecvWindowResendTimeoutTest, only_starting_side_forgets_key)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowResendTest.SetUp 回数=PARAM]
    ctx.service.auth = POTR_AUTH_CERT; // [状態] - 証明書方式とする。

    // [状態確認] - certificate_mutex の cplat_local_lock_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx.certificate_mutex));
    receiveData(kFirstSeq + 1U); // [状態] - 通番 100 を受けずに、通番 101 の DATA を受ける。
    waitFirstRequest();
    (void)checkFor(kResendTimeoutMs); // [状態] - 期限を過ぎた状態にする。

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - potr_internal_certificate_state_dispose() が、鍵の確立を始める側だけで、&ctx.certificate を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_certificate_state_dispose(&ctx.certificate)).Times(GetParam().starts_key);

    // Act
    (void)checkAfterEmptied(); // [手順] - ソケットを空にして、期限の経過を処理する。

    // Assert
    EXPECT_EQ(1U, countEvent(POTR_EVENT_DISCONNECTED)); // [確認_異常系 回数=PARAM] - 切断の通知が 1 回であること。
    cplat_local_lock_dispose(ctx.certificate_mutex);
    ctx.certificate_mutex = nullptr;
}

// PING の走査で先に再送を求めた後続の欠番が先頭になり、その後に何も届かない場合も、期限で切断することの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(threadRecvWindowResendTimeoutTest, gap_requested_by_ping_scan_expires)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowResendTest.SetUp 回数=PARAM]
    receivePing(kFirstSeq + 2U); // [状態] - 通番 100 と 101 を受けずに、次の通番が 102 の PING を受ける。
    waitFirstRequest();
    const std::vector<std::vector<uint32_t>> scanned = requests;

    // Pre-Assert

    // Act
    receiveData(kFirstSeq); // [手順] - 通番 100 の DATA を受ける。
    (void)checkFor(1);      // [手順] - 期限の経過を処理する。
    const uint32_t waited_seq = slot.recv_gap->resend_wait.seq;
    const int is_waiting = slot.recv_gap->resend_wait.is_waiting;
    (void)checkFor(kResendTimeoutMs);
    (void)checkAfterEmptied(); // [手順] - 1 秒後に、ソケットを空にして期限の経過を処理する。

    // Assert
    // [確認_正常系 回数=PARAM] - PING の走査で、2 つの欠番の再送を 1 つの要求で求めること。
    EXPECT_EQ((std::vector<std::vector<uint32_t>>{{kFirstSeq, kFirstSeq + 1U}}), scanned);
    EXPECT_EQ(1, is_waiting);                           // [確認_正常系 回数=PARAM] - 求めていた欠番を待ち続けること。
    EXPECT_EQ(kFirstSeq + 1U, waited_seq);              // [確認_正常系 回数=PARAM] - 待つ通番が 101 であること。
    EXPECT_EQ(1U, countEvent(POTR_EVENT_DISCONNECTED)); // [確認_異常系 回数=PARAM] - 期限で切断の通知があること。
}

// 時計を読めない場合に、サービスを異常終了の状態にすることの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(threadRecvWindowResendTimeoutTest, clock_failure_is_fatal)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowResendTest.SetUp 回数=PARAM]
    receiveData(kFirstSeq + 1U); // [状態] - 通番 100 を受けずに、通番 101 の DATA を受ける。
    waitFirstRequest();          // [状態] - 再送を求め、その再送を待っている状態にする。

    // Pre-Assert
    // [Pre-Assert確認_異常系 回数=PARAM] - cplat_monotonic_time_now() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_monotonic_time_now() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_)).WillOnce(Return(CPLAT_ERR_UNKNOWN));

    // Act
    const int wakes = thread_recv_window_check_resend_timeout(&slot); // [手順] - 期限の経過を処理する。

    // Assert
    EXPECT_EQ(0, wakes); // [確認_異常系 回数=PARAM] - 割り込み PING を要求しないこと。

    // [確認_異常系 回数=PARAM] - ctx.fatal_error が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, cplat_atomic_load_i32(&ctx.fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE));
}

/** 監視の期限が短い場合の、再送を待つ期限を確かめる土台です。 */
class threadRecvWindowShortTimeoutTest : public threadRecvWindowResendTest,
                                         public WithParamInterface<std::tuple<ResendType, int64_t>>
{
  protected:
    const ResendType &resendType() const override
    {
        return std::get<0>(GetParam());
    }
};

INSTANTIATE_TEST_SUITE_P(
    Types, threadRecvWindowShortTimeoutTest, Combine(ValuesIn(kResendTypes), Values(int64_t{40}, int64_t{200})),
    [](const TestParamInfo<std::tuple<ResendType, int64_t>> &p)
    { return std::string(std::get<0>(p.param).name) + "_" + std::to_string(std::get<1>(p.param)) + "_ms"; });

// 監視の期限が短くても、最初の要求から期限までは切断せず、期限で切断することと、求め直す間隔が 10 ミリ秒より短くならないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(threadRecvWindowShortTimeoutTest, short_timeout_keeps_deadline_and_minimum_interval)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowResendTest.SetUp 回数=PARAM]
    const int64_t timeout_ms = std::get<1>(GetParam());
    const size_t max_retries = static_cast<size_t>(timeout_ms / 10 - 1);

    // [状態] - 監視の期限を timeout_ms とする。
    ctx.health_timeout.value = cplat_timespan{0, timeout_ms * 1000000};

    // Pre-Assert

    // Act
    receiveData(kFirstSeq + 1U); // [手順] - 通番 100 を受けずに、通番 101 の DATA を受ける。
    waitFirstRequest();          // [手順] - 最初の再送を求めるまで、期限の経過を処理する。
    (void)checkFor(timeout_ms - 1);
    (void)checkAfterEmptied(); // [手順] - 期限の 1 ミリ秒前に、ソケットを空にして期限の経過を処理する。
    const size_t before = countEvent(POTR_EVENT_DISCONNECTED);
    const size_t retries = requested.size() - 1U;
    (void)checkFor(1);
    (void)checkAfterEmptied(); // [手順] - 期限に、ソケットを空にして期限の経過を処理する。

    // Assert
    EXPECT_EQ(0U, before);  // [確認_正常系 回数=PARAM] - 期限の前に切断の通知がないこと。
    EXPECT_LE(1U, retries); // [確認_正常系 回数=PARAM] - 期限までに求め直した回数が 1 回以上であること。

    // [確認_正常系 回数=PARAM] - 求め直す間隔が 10 ミリ秒より短くならない回数であること。
    EXPECT_GE(max_retries, retries);
    EXPECT_EQ(1U, countEvent(POTR_EVENT_DISCONNECTED)); // [確認_異常系 回数=PARAM] - 期限で切断の通知があること。
}

namespace
{

/** PING が示す通番と、再送を求める欠番の数の組です。 */
struct PingRange
{
    const char *name;
    uint32_t ahead;         /**< PING の通番と、次に受け取る通番の差。 */
    uint32_t request_count; /**< 再送を求める欠番の数。 */
};

void PrintTo(const PingRange &, std::ostream *);
void PrintTo(const PingRange &p, std::ostream *os)
{
    *os << "ahead: " << p.ahead << ", request_count: " << p.request_count;
}

const PingRange kPingRanges[] = {{"one_before", UINT32_MAX, 0U},
                                 {"same", 0U, 0U},
                                 {"next", 1U, 1U},
                                 {"inside_window", kWindowSize - 1U, kWindowSize - 1U},
                                 {"window_end", kWindowSize, kWindowSize},
                                 {"one_beyond_window", kWindowSize + 1U, kWindowSize},
                                 {"far_beyond_window", 1000U, kWindowSize},
                                 {"farthest", static_cast<uint32_t>(INT32_MAX), kWindowSize}};

/** 次に受け取る通番です。2 つ目は、受信ウィンドウの途中で通番が 0 に戻ります。 */
const uint32_t kNextSeqs[] = {kFirstSeq, UINT32_MAX - 2U};

} // namespace

/** PING だけが届く場合に、欠番の再送を求める範囲を確かめる土台です。 */
class threadRecvWindowPingRangeTest : public threadRecvWindowResendTest,
                                      public WithParamInterface<std::tuple<ResendType, PingRange, uint32_t>>
{
  protected:
    const ResendType &resendType() const override
    {
        return std::get<0>(GetParam());
    }
};

INSTANTIATE_TEST_SUITE_P(Types, threadRecvWindowPingRangeTest,
                         Combine(ValuesIn(kResendTypes), ValuesIn(kPingRanges), ValuesIn(kNextSeqs)),
                         [](const TestParamInfo<std::tuple<ResendType, PingRange, uint32_t>> &p)
                         {
                             return std::string(std::get<0>(p.param).name) + "_" + std::get<1>(p.param).name +
                                    ((std::get<2>(p.param) == kFirstSeq) ? "" : "_wraparound");
                         });

// 新しい DATA が届かず、PING だけで欠番が分かる場合に、受信ウィンドウに入る欠番の再送を求め、届かなければ期限で切断することの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(threadRecvWindowPingRangeTest, ping_alone_requests_missing_data_and_expires)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowResendTest.SetUp 回数=PARAM]
    const PingRange &range = std::get<1>(GetParam());
    const uint32_t next_seq = std::get<2>(GetParam());

    // [状態] - 次に受け取る通番を next_seq とする。
    slot.recv_window->base_seq = next_seq;
    slot.recv_window->next_seq = next_seq;
    std::vector<std::vector<uint32_t>> expected(range.request_count > 0U ? 1U : 0U);

    for (uint32_t i = 0U; i < range.request_count; i++)
    {
        expected[0].push_back(next_seq + i);
    }

    // Pre-Assert

    // Act
    receivePing(next_seq + range.ahead); // [手順] - 通番が next_seq + range.ahead の PING を受ける。
    waitFirstRequest();                  // [手順] - 最初の再送を求めるまで、期限の経過を処理する。
    const std::vector<std::vector<uint32_t>> scanned = requests;
    (void)checkFor(kResendTimeoutMs - 1);
    (void)checkAfterEmptied(); // [手順] - 999 ミリ秒後に、ソケットを空にして期限の経過を処理する。
    const size_t before = countEvent(POTR_EVENT_DISCONNECTED);
    (void)checkFor(1);
    (void)checkAfterEmptied(); // [手順] - 1000 ミリ秒後に、ソケットを空にして期限の経過を処理する。

    // Assert
    // [確認_正常系 回数=PARAM] - 受信ウィンドウに入る欠番のすべての再送を、1 つの要求で求めること。
    EXPECT_EQ(expected, scanned);
    EXPECT_EQ(0U, before); // [確認_正常系 回数=PARAM] - 期限の前に切断の通知がないこと。

    // [確認_異常系 回数=PARAM] - 欠番がある場合だけ、期限で切断の通知が 1 回あること。
    EXPECT_EQ((range.request_count > 0U) ? 1U : 0U, countEvent(POTR_EVENT_DISCONNECTED));
}
