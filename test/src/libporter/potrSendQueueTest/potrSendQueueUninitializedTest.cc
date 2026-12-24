#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/infra/potr_send_queue.h>

#include <atomic>
#include <chrono>
#include <string.h>
#include <thread>

using namespace testing;

// 初期化していないキューに対する wake_flow が何もせずに戻ることの確認
TEST(potrSendQueueUninitializedTest, wake_flow_does_nothing_for_uninitialized_queue)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_send_queue uninit_q;
    memset(&uninit_q, 0,
           sizeof(uninit_q)); // [状態] - memset() で 0 にしただけで mutex が NULL の未初期化のキューを用意する。

    // Pre-Assert

    // Act
    potr_internal_send_queue_wake_flow(
        &uninit_q); // [手順] - 未初期化のキューを指定して potr_internal_send_queue_wake_flow() を呼び出す。

    // Assert
    EXPECT_EQ(0U, uninit_q.flow_generation); // [確認_正常系] - クラッシュせず、通知回数が 0 のままであること。
}

// 初期化していないキューに対する再送の要求が、何もせずに戻ることの確認
TEST(potrSendQueueUninitializedTest, request_resend_does_nothing_for_uninitialized_queue)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_send_queue uninitialized;
    memset(&uninitialized, 0, sizeof(uninitialized)); // [状態] - 0 で埋めただけの、未初期化のキューを用意する。

    // Pre-Assert

    // Act
    // [手順] - 未初期化のキューを指定して potr_internal_send_queue_request_resend() を呼び出す。
    potr_internal_send_queue_request_resend(&uninitialized);

    // Assert
    EXPECT_EQ(0, uninitialized.resend_requested); // [確認_正常系] - uninitialized.resend_requested が 0 であること。
    EXPECT_EQ(0U, uninitialized.flow_generation); // [確認_正常系] - uninitialized.flow_generation が 0 であること。
}
