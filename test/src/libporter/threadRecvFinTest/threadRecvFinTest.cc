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
