#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include "thread_recv_window.inject.h"

// 期限を計算できない場合に待機せず欠番処理へ進むことの確認
TEST(threadRecvWindowTest, arithmetic_failure_clears_pending_and_handles_gap_immediately)
{
    // Arrange
    NiceMock<Mock_cplat> mock;
    potr_context ctx = {};
    ctx.reorder_wait = cplat_timespan{0, 100000000};
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    ctx.recv_gap.pending = 1;
    ctx.recv_gap.nack_num = 10U;
    ctx.recv_gap.deadline = cplat_monotonic_time{42, 43};
    slot.recv_gap = &ctx.recv_gap; // [状態] - 別の欠番の待機状態を用意する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_monotonic_time_now() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_monotonic_time_now() から、1 秒を設定して CPLAT_OK を返す。
    EXPECT_CALL(mock, cplat_monotonic_time_now(_))
        .WillOnce(DoAll(SetArgPointee<0>(cplat_monotonic_time{1, 0}), Return(CPLAT_OK)));

    // [Pre-Assert確認_異常系] - 新しい欠番の期限を 1 回計算すること。
    // [Pre-Assert手順] - 表現範囲外を返す。
    EXPECT_CALL(mock, cplat_monotonic_time_add_timespan(_, _, _)).WillOnce(Return(CPLAT_ERR_OUT_OF_RANGE));

    // Act
    int actual = test_reorder_gap_ready(&slot, 11); // [手順] - 欠番が変わった際の期限計算失敗を処理する。

    // Assert
    EXPECT_EQ(1, actual);               // [確認_異常系] - 即時処理を指示すること。
    EXPECT_EQ(0, ctx.recv_gap.pending); // [確認_異常系] - 待機を解除すること。
}
