/**
 *******************************************************************************
 *  @file           threadRecvFinTest.cc
 *  @brief          FIN による切断について、待たせていたデータを渡す順と、受信の状態の後始末を検証します。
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
#include <porter/porter_result.h>
#include "thread_recv_fin.h"
#include <ostream>
#include <string>

using namespace testing;

namespace
{

/** FIN を発火する受信の状態の持ち主の組です。 */
struct FinOwnerParam
{
    const char *name;
    potr_type type;
    int is_multi_peer;
};

void PrintTo(const FinOwnerParam &, std::ostream *);
void PrintTo(const FinOwnerParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", is_multi_peer: " << p.is_multi_peer;
}

} // namespace

class threadRecvFinTest : public TestWithParam<FinOwnerParam>
{
};

// FIN の発火が、待たせていたデータを渡し終える処理、全経路の切断の通知、受信の状態の後始末の順に行うことの確認 (AC-10)
TEST_P(threadRecvFinTest, releases_held_data_before_disconnect)
{
    // Arrange
    const FinOwnerParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    thread_recv_slot slot = {};
    ctx.service.type = param.type;
    ctx.recv_payload_capacity = 1376U;
    slot.ctx = &ctx;
    slot.recv_window = &ctx.recv_window;
    slot.recv_gap = &ctx.recv_gap;
    slot.pending_fin = &ctx.pending_fin;
    slot.fin_target_seq = &ctx.fin_target_seq;
    slot.last_recv_at = &ctx.last_recv_at;
    ctx.pending_fin = 1;
    ctx.fin_target_seq = 14U;
    ctx.peer_session_known = 1;
    ctx.recv_gap.pending = 1;
    if (param.is_multi_peer != 0)
    {
        ctx.is_multi_peer = 1;
        peer.active = 1;
        peer.is_fixed = 1;
        slot.peer = &peer;
    } // [状態] - 目標通番 14 の FIN を保留し、欠番を待っている、param の受信の状態を用意する。

    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_正常系] - 最初に、thread_recv_window_release_held() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_window_release_held(&slot)).Times(1);
    if (param.is_multi_peer == 0)
    {
        // [Pre-Assert確認_正常系] - 次に、thread_recv_disconnect_service_all_paths() が 1 回呼び出されること。
        EXPECT_CALL(mock_porter, thread_recv_disconnect_service_all_paths(&ctx)).Times(1);
        // [Pre-Assert確認_正常系] - 最後に、受信ウィンドウの potr_internal_window_init() が、受信容量の 1,376 を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_window_init(&ctx.recv_window, 0U, _, 1376U)).Times(1);
    }
    else
    {
        // [Pre-Assert確認_正常系] - 次に、thread_recv_disconnect_peer_all_paths() が 1 回呼び出されること。
        EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peer)).Times(1);
        // [Pre-Assert確認_正常系] - 最後に、固定の相手の potr_internal_peer_release_recv_state() が 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_peer_release_recv_state(&peer)).Times(1);
    }

    // Act
    thread_recv_fin_fire(&slot, 14U); // [手順] - 目標通番 14 を指定して thread_recv_fin_fire() を呼び出す。

    // Assert
    EXPECT_EQ(0, ctx.pending_fin); // [確認_正常系] - FIN の保留が解けること。
    if (param.is_multi_peer == 0)
    {
        EXPECT_EQ(0, ctx.recv_gap.pending);   // [確認_正常系] - 欠番の待機が解けること。
        EXPECT_EQ(0, ctx.peer_session_known); // [確認_正常系] - セッションが未知に戻ること。
    }
    else
    {
        EXPECT_EQ(nullptr, slot.peer); // [確認_正常系] - 後始末を終えた相手を、ビューから外すこと。
    }
}

INSTANTIATE_TEST_SUITE_P(Owners, threadRecvFinTest,
                         Values(FinOwnerParam{"unicast_raw", POTR_TYPE_UNICAST_RAW, 0},
                                FinOwnerParam{"unicast", POTR_TYPE_UNICAST, 0},
                                FinOwnerParam{"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP, 1}),
                         [](const TestParamInfo<FinOwnerParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 相手の FIN を処理する時点の、閉じる処理の状態です。 */
struct FinCloseParam
{
    const char *name;
    int is_waiting; /**< 自局の閉じる処理が FIN_ACK を待っている場合は 1。 */
    int _pad;
};

void PrintTo(const FinCloseParam &, std::ostream *);
void PrintTo(const FinCloseParam &p, std::ostream *os)
{
    *os << p.name;
}

} // namespace

class threadRecvFinTcpTest : public TestWithParam<FinCloseParam>
{
};

// TCP の FIN の発火が、閉じる処理が FIN_ACK を待っている間は接続の世代を記録し、待っていなければすべての経路を閉じることの確認
// potr-req: id=POTR-MULTIPATH-FUNC-018; uuid=131e9afe-45fe-4487-ad32-0aebb2841df3
TEST_P(threadRecvFinTcpTest, finishes_every_connection_of_closed_session)
{
    // Arrange
    const FinCloseParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};

    // [状態] - 世代 5 と 7 の 2 経路を持つ、param の状態の TCP のサービスを用意する。
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 2;
    ctx.tcp_conn_generation[0] = 5U;
    ctx.tcp_conn_generation[1] = 7U;
    ctx.tcp_close_waiting_ack = param.is_waiting;
    slot.ctx = &ctx;
    slot.recv_window = &ctx.recv_window;
    slot.recv_gap = &ctx.recv_gap;
    slot.pending_fin = &ctx.pending_fin;
    slot.fin_target_seq = &ctx.fin_target_seq;
    slot.last_recv_at = &ctx.last_recv_at;

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - potr_internal_tcp_conn_request_close_all() が、待っていない場合だけ 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_conn_request_close_all(&ctx)).Times((param.is_waiting != 0) ? 0 : 1);

    // Act
    thread_recv_fin_fire(&slot, 14U); // [手順] - 目標通番 14 を指定して thread_recv_fin_fire() を呼び出す。

    // Assert
    // [確認_正常系 回数=PARAM] - 待っている場合だけ、経路 0 の世代 5 を記録すること。
    EXPECT_EQ((param.is_waiting != 0) ? 5U : 0U, ctx.tcp_finished_generation[0]);

    // [確認_正常系 回数=PARAM] - 待っている場合だけ、経路 1 の世代 7 を記録すること。
    EXPECT_EQ((param.is_waiting != 0) ? 7U : 0U, ctx.tcp_finished_generation[1]);
}

INSTANTIATE_TEST_SUITE_P(Closes, threadRecvFinTcpTest,
                         Values(FinCloseParam{"waiting_for_fin_ack", 1, 0}, FinCloseParam{"not_closing", 0, 0}),
                         [](const TestParamInfo<FinCloseParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 接続で DATA を捨てたかどうかと、閉じる処理の状態の組です。 */
struct FinDroppedParam
{
    const char *name;
    int is_dropped;  /**< 受け取った DATA を通知キューへ入れずに捨てた記録がある場合は 1。 */
    int fatal_error; /**< サービスを続けられない異常の結果コード。異常がない場合は POTR_OK。 */
    int is_waiting;  /**< 自局の閉じる処理が FIN_ACK を待っている場合は 1。 */
    int _pad;
};

void PrintTo(const FinDroppedParam &, std::ostream *);
void PrintTo(const FinDroppedParam &p, std::ostream *os)
{
    *os << p.name;
}

} // namespace

class threadRecvFinDroppedTest : public TestWithParam<FinDroppedParam>
{
};

// 受け取った DATA を捨てた接続と、サービスを続けられない異常の後では、相手の FIN に FIN_ACK を返さず、WARNING を出力して、すべての経路を閉じることの確認
TEST_P(threadRecvFinDroppedTest, fin_ack_is_withheld_when_data_was_dropped)
{
    // Arrange
    const FinDroppedParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    const int is_withheld = (param.is_dropped != 0 || param.fatal_error != POTR_OK) ? 1 : 0;
    const int is_closed_here = (is_withheld != 0 || param.is_waiting == 0) ? 1 : 0;

    // [状態] - 1 経路を持つ、param の状態の TCP のサービスを用意する。
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 1;
    ctx.tcp_recv_data_dropped = param.is_dropped;
    cplat_atomic_store_i32(&ctx.fatal_error, param.fatal_error, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.tcp_close_waiting_ack = param.is_waiting;
    slot.ctx = &ctx;
    slot.recv_window = &ctx.recv_window;
    slot.recv_gap = &ctx.recv_gap;
    slot.pending_fin = &ctx.pending_fin;
    slot.fin_target_seq = &ctx.fin_target_seq;
    slot.last_recv_at = &ctx.last_recv_at;

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - FIN_ACK の送信が、捨てた DATA も異常もない場合だけ 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_tcp_send_control_packet() から POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_control_packet(&ctx, _))
        .Times((is_withheld != 0) ? 0 : 1)
        .WillRepeatedly(Return(POTR_OK));
    // [Pre-Assert確認_正常系 回数=PARAM] - ほかの出力を、任意の回数行うこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    // [Pre-Assert確認_異常系 回数=PARAM] - 捨てた DATA か異常がある場合だけ、理由を示す WARNING を 1 回出力すること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                                   HasSubstr("FIN_ACK withheld because received data was dropped")))
        .Times(is_withheld);
    // [Pre-Assert確認_正常系 回数=PARAM] - 捨てた DATA か異常がある場合と、自局の閉じる処理が待っていない場合に、すべての経路を閉じること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_conn_request_close_all(&ctx))
        .Times((is_closed_here != 0) ? AtLeast(1) : Exactly(0));

    // Act
    thread_recv_fin_fire(&slot, 14U); // [手順] - 目標通番 14 を指定して thread_recv_fin_fire() を呼び出す。

    // Assert
    // [確認_正常系 回数=PARAM] - 相手の FIN を受けた記録が 1 であること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.tcp_peer_fin_received, CPLAT_MEMORY_ORDER_ACQUIRE));
}

INSTANTIATE_TEST_SUITE_P(Drops, threadRecvFinDroppedTest,
                         Values(FinDroppedParam{"kept_and_not_closing", 0, POTR_OK, 0, 0},
                                FinDroppedParam{"kept_and_waiting", 0, POTR_OK, 1, 0},
                                FinDroppedParam{"dropped_and_not_closing", 1, POTR_OK, 0, 0},
                                FinDroppedParam{"dropped_and_waiting", 1, POTR_OK, 1, 0},
                                FinDroppedParam{"failed_and_not_closing", 0, POTR_ERR_OUT_OF_MEMORY, 0, 0},
                                FinDroppedParam{"failed_and_waiting", 0, POTR_ERR_OUT_OF_MEMORY, 1, 0}),
                         [](const TestParamInfo<FinDroppedParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 閉じる処理の状態と、受けた FIN_ACK の番号ごとの、届いたことを確かめる記録です。 */
struct FinAckParam
{
    const char *name;
    int is_waiting;
    uint32_t ack_num;
    int expected_received;
    int expected_unconfirmed;
};

void PrintTo(const FinAckParam &, std::ostream *);
void PrintTo(const FinAckParam &p, std::ostream *os)
{
    *os << p.name;
}

} // namespace

class threadRecvFinAckTest : public TestWithParam<FinAckParam>
{
};

// 閉じる処理が待っている FIN_ACK を受けた場合だけ、閉じる処理を起こす前に、届いたことを確かめる対象の記録を消すことの確認
TEST_P(threadRecvFinAckTest, expected_fin_ack_clears_unconfirmed_before_waking_close)
{
    // Arrange
    const FinAckParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int unconfirmed_at_signal = -1;
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_SENDER;
    ctx.tcp_has_unconfirmed = 1;                  // [状態] - 届いたことを確かめていないデータがあるものとする。
    ctx.tcp_close_waiting_ack = param.is_waiting; // [状態] - 閉じる処理が待っているかを param のとおりにする。
    ctx.tcp_close_wait_target_seq = 14U;          // [状態] - 閉じる処理が 14 番の FIN_ACK を待つものとする。
    // [状態] - cplat_condvar_signal() から、呼び出された時点の記録を残して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_signal(_))
        .WillByDefault(
            [&](cplat_condvar *)
            {
                unconfirmed_at_signal = ctx.tcp_has_unconfirmed;
                return CPLAT_OK;
            });

    // Pre-Assert

    // Act
    thread_recv_fin_on_ack(&ctx, param.ack_num); // [手順] - param.ack_num の FIN_ACK を渡す。

    // Assert
    // [確認_正常系 回数=PARAM] - FIN_ACK を受けた記録が param.expected_received であること。
    EXPECT_EQ(param.expected_received, ctx.tcp_close_ack_received);
    // [確認_正常系 回数=PARAM] - 届いたことを確かめる対象の記録が param.expected_unconfirmed であること。
    EXPECT_EQ(param.expected_unconfirmed, ctx.tcp_has_unconfirmed);
    // [確認_正常系 回数=PARAM] - 閉じる処理を起こした場合は、その時点で記録が消えていること。
    EXPECT_EQ((param.expected_received != 0) ? 0 : -1, unconfirmed_at_signal);
}

INSTANTIATE_TEST_SUITE_P(Acks, threadRecvFinAckTest,
                         Values(FinAckParam{"expected", 1, 14U, 1, 0}, FinAckParam{"other_number", 1, 13U, 0, 1},
                                FinAckParam{"not_waiting", 0, 14U, 0, 1}),
                         [](const TestParamInfo<FinAckParam> &param_info)
                         { return std::string(param_info.param.name); });
