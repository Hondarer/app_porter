/**
 *******************************************************************************
 *  @file           traceBufferTest.cc
 *  @brief          未出力の通信記録の保持領域と、使用率による送出の抑制の単体テストです。
 *******************************************************************************
 */

#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>

#include <mock_cplat.h>
#include <porter/porter_result.h>
#include <porter/trace/trace_buffer.h>

#include <cstdint>
#include <cstring>
#include <vector>

using namespace testing;

namespace
{
cplat_monotonic_time at_ms(int64_t milliseconds)
{
    cplat_monotonic_time t;
    t.tv_sec = 100 + milliseconds / 1000;
    t.tv_nsec = (milliseconds % 1000) * 1000000;
    return t;
}

class TraceBufferTest : public Test
{
  protected:
    void TearDown() override
    {
        potr_internal_trace_buffer_dispose(&buffer);
    }

    /* 使用量が size バイト増える記録 (管理情報 8 バイトを含む) を、値 fill で埋めて 1 件積む。 */
    int push_sized(size_t size, int64_t now_ms, uint8_t fill = 0xA5U)
    {
        std::vector<uint8_t> data(size - POTR_TRACE_BUFFER_RECORD_OVERHEAD, fill);
        potr_internal_trace_buffer_part part;
        part.data = data.data();
        part.size = data.size();
        cplat_monotonic_time now = at_ms(now_ms);
        return potr_internal_trace_buffer_push(&buffer, &part, 1U, &now, &stalled);
    }

    void consume(uint64_t count, int64_t now_ms)
    {
        cplat_monotonic_time now = at_ms(now_ms);
        potr_internal_trace_buffer_consume(&buffer, count, &now);
    }

    size_t used()
    {
        size_t value = 0U;
        potr_internal_trace_buffer_get_state(&buffer, nullptr, &value, nullptr);
        return value;
    }

    int mode()
    {
        int value = -1;
        potr_internal_trace_buffer_get_state(&buffer, &value, nullptr, nullptr);
        return value;
    }

    uint64_t count()
    {
        uint64_t value = 0U;
        potr_internal_trace_buffer_get_state(&buffer, nullptr, nullptr, &value);
        return value;
    }

    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_trace_buffer buffer = {};
    int stalled = 0;
    int pad = 0; /* 明示的アラインメントです。 */
};
} // namespace

// 上限が 0 の場合と、引数が NULL の場合に、引数の誤りを返すことを確認する。
TEST_F(TraceBufferTest, Init_InvalidArgument)
{
    // Arrange

    // Pre-Assert

    // Act
    // [手順] - 上限に 0 を指定して potr_internal_trace_buffer_init() を呼び出す。
    int ret_zero = potr_internal_trace_buffer_init(&buffer, 0U, 1);
    // [手順] - buffer に nullptr を指定して potr_internal_trace_buffer_init() を呼び出す。
    int ret_null = potr_internal_trace_buffer_init(nullptr, 1000U, 1);

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT,
              ret_zero); // [確認_異常系] - 上限が 0 の場合に POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT,
              ret_null); // [確認_異常系] - buffer が nullptr の場合に POTR_ERR_INVALID_ARGUMENT であること。
}

// 記録を始めるまでは領域を確保せず、記録を受け付けないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-037; uuid=5cf65319-021d-4ddf-bb94-fc6214617ae7
TEST_F(TraceBufferTest, BeforeStart_IgnoresRecordsWithoutAllocation)
{
    // Arrange

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_malloc() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_malloc(_)).Times(0);
    // [Pre-Assert確認_正常系] - cplat_malloc_caller() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_malloc_caller(_, _, _, _)).Times(0);

    // Act
    // [手順] - 上限に 1000 バイトを指定して potr_internal_trace_buffer_init() を呼び出す。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    int result = push_sized(100U, 0); // [手順] - 記録を始めずに、100 バイトの記録を積む。

    // Assert
    EXPECT_EQ(POTR_TRACE_BUFFER_PUSH_IGNORED,
              result);     // [確認_正常系] - 戻り値が POTR_TRACE_BUFFER_PUSH_IGNORED であること。
    EXPECT_EQ(0U, used()); // [確認_正常系] - 使用量が 0 であること。
    // [確認_正常系] - 欠落として数えた件数が 0 であること。
    EXPECT_EQ(0U, potr_internal_trace_buffer_take_dropped(&buffer));
}

// 使用率が 80% に達した時点で抑制を始め、80% 未満では始めないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-039; uuid=f48c5688-db77-4528-8493-f82bdf623cb2
TEST_F(TraceBufferTest, Suppress_StartsAtEightyPercent)
{
    // Arrange
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));

    // Pre-Assert

    // Act
    for (int i = 0; i < 7; i++)
    {
        push_sized(100U, 0); // [手順] - 100 バイトの記録を 7 件積む (使用量 700)。
    }
    push_sized(99U, 0); // [手順] - 99 バイトの記録を 1 件積む (使用量 799、79.9%)。
    int suppressing_at_799 = potr_internal_trace_buffer_is_suppressing(&buffer);
    size_t used_at_799 = used();
    consume(1U, 0);      // [手順] - 最も古い 1 件を取り除く (使用量 699)。
    push_sized(101U, 0); // [手順] - 101 バイトの記録を 1 件積む (使用量 800、80%)。
    int suppressing_at_800 = potr_internal_trace_buffer_is_suppressing(&buffer);
    size_t used_at_800 = used();

    // Assert
    EXPECT_EQ(799U, used_at_799);     // [確認_正常系] - 1 回目の確認時の使用量が 799 であること。
    EXPECT_EQ(0, suppressing_at_799); // [確認_正常系] - 使用量 799 (80% 未満) では抑制していないこと。
    EXPECT_EQ(800U, used_at_800);     // [確認_正常系] - 2 回目の確認時の使用量が 800 であること。
    EXPECT_EQ(1, suppressing_at_800); // [確認_正常系] - 使用量 800 (80%) で抑制していること。
}

// 使用率が 50% を超える間は抑制を維持し、50% 以下で解除することを確認する。
// potr-req: id=POTR-TRACE-FUNC-040; uuid=c93cd3b4-373b-4890-81f4-b3e9fed42393
// potr-req: id=POTR-TRACE-FUNC-041; uuid=9df99205-34e5-4f19-8b83-76031973088b
TEST_F(TraceBufferTest, Suppress_KeptAboveFiftyPercentAndReleasedAtFifty)
{
    // Arrange
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    push_sized(99U, 0);                                                     // [状態] - 99 バイトの記録を 1 件積む。
    push_sized(100U, 0);                                                    // [状態] - 100 バイトの記録を 1 件積む。
    push_sized(101U, 0);                                                    // [状態] - 101 バイトの記録を 1 件積む。
    for (int i = 0; i < 5; i++)
    {
        push_sized(100U, 0); // [状態] - 100 バイトの記録を 5 件積む (使用量 800。抑制が始まる)。
    }

    // Pre-Assert
    ASSERT_EQ(1, potr_internal_trace_buffer_is_suppressing(&buffer)); // [Pre-Assert確認_正常系] - 抑制していること。

    // Act
    consume(1U, 0); // [手順] - 最も古い 1 件 (99 バイト) を取り除く (使用量 701)。
    int suppressing_at_701 = potr_internal_trace_buffer_is_suppressing(&buffer);
    consume(1U, 0); // [手順] - 次の 1 件 (100 バイト) を取り除く (使用量 601)。
    consume(1U, 0); // [手順] - 次の 1 件 (101 バイト) を取り除く (使用量 500、50%)。
    size_t used_at_release = used();
    int suppressing_at_500 = potr_internal_trace_buffer_is_suppressing(&buffer);
    push_sized(100U, 0); // [手順] - 100 バイトの記録を 2 件積む (使用量 700。50% を超え 80% 未満)。
    push_sized(100U, 0);
    int suppressing_at_700_after_release = potr_internal_trace_buffer_is_suppressing(&buffer);

    // Assert
    EXPECT_EQ(1, suppressing_at_701); // [確認_正常系] - 使用量 701 では、直前の抑制を維持していること。
    EXPECT_EQ(500U, used_at_release); // [確認_正常系] - 解除を確かめた時点の使用量が 500 であること。
    EXPECT_EQ(0, suppressing_at_500); // [確認_正常系] - 使用量 500 (50%) で抑制を解除していること。
    // [確認_正常系] - 解除の後に使用量が 700 へ戻っても、直前の状態 (抑制なし) を維持していること。
    EXPECT_EQ(0, suppressing_at_700_after_release);
}

// 使用量が 50% をわずかに超える間は、抑制を解除しないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-040; uuid=c93cd3b4-373b-4890-81f4-b3e9fed42393
TEST_F(TraceBufferTest, Suppress_NotReleasedJustAboveFiftyPercent)
{
    // Arrange
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    push_sized(299U, 0); // [状態] - 299 バイトと 501 バイトの記録を積む (使用量 800。抑制が始まる)。
    push_sized(501U, 0);

    // Pre-Assert

    // Act
    consume(1U, 0); // [手順] - 最も古い 1 件 (299 バイト) を取り除く (使用量 501、50.1%)。

    // Assert
    EXPECT_EQ(501U, used());                                          // [確認_正常系] - 使用量が 501 であること。
    EXPECT_EQ(1, potr_internal_trace_buffer_is_suppressing(&buffer)); // [確認_正常系] - 抑制を維持していること。
}

// 空きに収まらない記録を欠落として数え、保持している記録を捨てないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-042; uuid=2f8ab4a2-f128-4419-8765-eaabd05a9bb6
// potr-req: id=POTR-TRACE-FUNC-043; uuid=6a3d145b-f8bf-4e86-b0d3-b06b66c1c54e
TEST_F(TraceBufferTest, Overflow_CountsDropsAndKeepsStoredRecords)
{
    // Arrange
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    for (int i = 0; i < 9; i++)
    {
        push_sized(100U, 0); // [状態] - 100 バイトの記録を 9 件積む (使用量 900)。
    }

    // Pre-Assert

    // Act
    int result_over = push_sized(101U, 0);  // [手順] - 空き 100 バイトに対して、101 バイトの記録を積む。
    int result_over2 = push_sized(200U, 0); // [手順] - 200 バイトの記録を積む。
    int result_fit = push_sized(100U, 0);   // [手順] - 空きにちょうど収まる 100 バイトの記録を積む。

    // Assert
    EXPECT_EQ(POTR_TRACE_BUFFER_PUSH_DROPPED,
              result_over); // [確認_正常系] - 101 バイトの記録の戻り値が DROPPED であること。
    EXPECT_EQ(POTR_TRACE_BUFFER_PUSH_DROPPED,
              result_over2); // [確認_正常系] - 200 バイトの記録の戻り値が DROPPED であること。
    EXPECT_EQ(POTR_TRACE_BUFFER_PUSH_ACCEPTED,
              result_fit);    // [確認_正常系] - 100 バイトの記録の戻り値が ACCEPTED であること。
    EXPECT_EQ(10U, count());  // [確認_正常系] - 保持している記録が 10 件であること。
    EXPECT_EQ(1000U, used()); // [確認_正常系] - 使用量が 1000 であること。
    // [確認_正常系] - 欠落として数えた件数が 2 であること。
    EXPECT_EQ(2U, potr_internal_trace_buffer_take_dropped(&buffer));
    // [確認_正常系] - 取り出した後は、欠落として数えた件数が 0 に戻ること。
    EXPECT_EQ(0U, potr_internal_trace_buffer_take_dropped(&buffer));
}

// 抑制の対象でない通信種別 (RAW モード) では、抑制を始めず、あふれた記録を欠落として数えることを確認する。
// potr-req: id=POTR-TRACE-FUNC-046; uuid=804a174b-eba7-4fcd-a2f1-4171e69208cc
TEST_F(TraceBufferTest, NotSuppressCapable_NeverSuppressesAndCountsDrops)
{
    // Arrange
    // [状態] - 上限 1000 バイト、抑制の対象でない指定で初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 0));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));

    // Pre-Assert

    // Act
    for (int i = 0; i < 10; i++)
    {
        push_sized(100U, 0); // [手順] - 100 バイトの記録を 10 件積む (使用量 1000)。
    }
    int suppressing = potr_internal_trace_buffer_is_suppressing(&buffer);
    int result = push_sized(100U, 5000); // [手順] - 5 秒後に、100 バイトの記録を積む。

    // Assert
    EXPECT_EQ(0, suppressing); // [確認_正常系] - 使用率 100% でも抑制していないこと。
    EXPECT_EQ(POTR_TRACE_BUFFER_PUSH_DROPPED,
              result);     // [確認_正常系] - 空きに収まらない記録の戻り値が DROPPED であること。
    EXPECT_EQ(0, stalled); // [確認_正常系] - 停滞を検出していないこと。
    EXPECT_EQ(POTR_TRACE_BUFFER_MODE_ACCEPTING, mode()); // [確認_正常系] - 受付の状態が ACCEPTING のままであること。
    // [確認_正常系] - 欠落として数えた件数が 1 であること。
    EXPECT_EQ(1U, potr_internal_trace_buffer_take_dropped(&buffer));
}

// サービスを閉じる操作の開始後は、抑制を解除し、以後は抑制を始めず、あふれた記録を欠落として数えることを確認する。
// potr-req: id=POTR-TRACE-FUNC-045; uuid=9d32ec9a-3216-41c7-8bfb-367d12ccc9b2
TEST_F(TraceBufferTest, Closing_IgnoresSuppressionAndCountsDrops)
{
    // Arrange
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    for (int i = 0; i < 8; i++)
    {
        push_sized(100U, 0); // [状態] - 100 バイトの記録を 8 件積む (使用量 800。抑制が始まる)。
    }

    // Pre-Assert
    ASSERT_EQ(1, potr_internal_trace_buffer_is_suppressing(&buffer)); // [Pre-Assert確認_正常系] - 抑制していること。

    // Act
    potr_internal_trace_buffer_set_closing(&buffer); // [手順] - potr_internal_trace_buffer_set_closing() を呼び出す。
    int suppressing_after_closing = potr_internal_trace_buffer_is_suppressing(&buffer);
    push_sized(100U, 3000); // [手順] - 3 秒後に、100 バイトの記録を 2 件積む (使用量 1000)。
    int result_accept = push_sized(100U, 3000);
    int suppressing_at_full = potr_internal_trace_buffer_is_suppressing(&buffer);
    int result_over = push_sized(100U, 3000); // [手順] - さらに 100 バイトの記録を積む。

    // Assert
    EXPECT_EQ(0, suppressing_after_closing); // [確認_正常系] - 閉じる操作の開始で抑制を解除していること。
    EXPECT_EQ(POTR_TRACE_BUFFER_PUSH_ACCEPTED, result_accept); // [確認_正常系] - 空きに収まる記録を受け付けること。
    EXPECT_EQ(0, suppressing_at_full);                         // [確認_正常系] - 使用率 100% でも抑制を始めないこと。
    EXPECT_EQ(POTR_TRACE_BUFFER_PUSH_DROPPED,
              result_over);                              // [確認_正常系] - あふれた記録の戻り値が DROPPED であること。
    EXPECT_EQ(POTR_TRACE_BUFFER_MODE_ACCEPTING, mode()); // [確認_正常系] - 停滞として受付を止めていないこと。
    // [確認_正常系] - 欠落として数えた件数が 1 であること。
    EXPECT_EQ(1U, potr_internal_trace_buffer_take_dropped(&buffer));
}

// 抑制を始めてから 1 秒間出力が進まない場合に、記録の受付で停滞を検出し、受付を止めて抑制を解除することを確認する。
// potr-req: id=POTR-TRACE-FUNC-047; uuid=13933dcc-f7a1-467e-a5c5-5873e02ad5d9
// potr-req: id=POTR-TRACE-QUAL-002; uuid=2dcaf726-de2b-4d39-b02d-60269cd4d98c
TEST_F(TraceBufferTest, Stall_DetectedAtOneSecondByPush)
{
    // Arrange
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    for (int i = 0; i < 8; i++)
    {
        push_sized(100U, 0); // [状態] - 時刻 0 [ms] に 100 バイトの記録を 8 件積む (抑制が始まる)。
    }

    // Pre-Assert

    // Act
    int result_999 = push_sized(10U, 999); // [手順] - 時刻 999 [ms] に 10 バイトの記録を積む。
    int stalled_999 = stalled;
    int suppressing_999 = potr_internal_trace_buffer_is_suppressing(&buffer);
    int result_1000 = push_sized(10U, 1000); // [手順] - 時刻 1000 [ms] に 10 バイトの記録を積む。
    int stalled_1000 = stalled;
    int result_after = push_sized(10U, 1001); // [手順] - 時刻 1001 [ms] に 10 バイトの記録を積む。
    int stalled_after = stalled;

    // Assert
    EXPECT_EQ(POTR_TRACE_BUFFER_PUSH_ACCEPTED, result_999); // [確認_正常系] - 999 [ms] の記録を受け付けること。
    EXPECT_EQ(0, stalled_999);                              // [確認_正常系] - 999 [ms] では停滞を検出しないこと。
    EXPECT_EQ(1, suppressing_999);                          // [確認_正常系] - 999 [ms] では抑制を続けていること。
    EXPECT_EQ(POTR_TRACE_BUFFER_PUSH_DROPPED, result_1000); // [確認_正常系] - 1000 [ms] の記録を欠落として数えること。
    EXPECT_EQ(1, stalled_1000);                             // [確認_正常系] - 1000 [ms] で停滞を検出すること。
    EXPECT_EQ(POTR_TRACE_BUFFER_MODE_HALTED, mode());       // [確認_正常系] - 受付の状態が HALTED であること。
    // [確認_正常系] - 抑制を解除していること。
    EXPECT_EQ(0, potr_internal_trace_buffer_is_suppressing(&buffer));
    EXPECT_EQ(POTR_TRACE_BUFFER_PUSH_DROPPED,
              result_after);     // [確認_正常系] - 受付を止めた後の記録を欠落として数えること。
    EXPECT_EQ(0, stalled_after); // [確認_正常系] - 停滞の検出を 2 回伝えないこと。
    EXPECT_EQ(9U, count());      // [確認_正常系] - 受付済みの 9 件を保持していること。
    // [確認_正常系] - 欠落として数えた件数が 2 であること。
    EXPECT_EQ(2U, potr_internal_trace_buffer_take_dropped(&buffer));
}

// 通信スレッドの周期処理からの確認でも、1 秒の境界で停滞を検出することを確認する。
// potr-req: id=POTR-TRACE-FUNC-047; uuid=13933dcc-f7a1-467e-a5c5-5873e02ad5d9
// potr-req: id=POTR-TRACE-QUAL-002; uuid=2dcaf726-de2b-4d39-b02d-60269cd4d98c
TEST_F(TraceBufferTest, Stall_DetectedAtOneSecondByPoll)
{
    // Arrange
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    cplat_monotonic_time t_before = at_ms(5000);
    // [状態] - 抑制していない間に、5 秒後の時刻で potr_internal_trace_buffer_poll_stall() を呼び出しておく。
    int poll_not_suppressing = potr_internal_trace_buffer_poll_stall(&buffer, &t_before);
    for (int i = 0; i < 8; i++)
    {
        push_sized(100U, 10000); // [状態] - 時刻 10000 [ms] に 100 バイトの記録を 8 件積む (抑制が始まる)。
    }
    cplat_monotonic_time t_999 = at_ms(10999);
    cplat_monotonic_time t_1000 = at_ms(11000);

    // Pre-Assert

    // Act
    // [手順] - 抑制の開始から 999 [ms] 後の時刻で potr_internal_trace_buffer_poll_stall() を呼び出す。
    int poll_999 = potr_internal_trace_buffer_poll_stall(&buffer, &t_999);
    // [手順] - 抑制の開始から 1000 [ms] 後の時刻で potr_internal_trace_buffer_poll_stall() を呼び出す。
    int poll_1000 = potr_internal_trace_buffer_poll_stall(&buffer, &t_1000);
    // [手順] - 同じ時刻でもう一度 potr_internal_trace_buffer_poll_stall() を呼び出す。
    int poll_again = potr_internal_trace_buffer_poll_stall(&buffer, &t_1000);

    // Assert
    EXPECT_EQ(0, poll_not_suppressing);               // [確認_正常系] - 抑制していない間は 0 を返すこと。
    EXPECT_EQ(0, poll_999);                           // [確認_正常系] - 999 [ms] では 0 を返すこと。
    EXPECT_EQ(1, poll_1000);                          // [確認_正常系] - 1000 [ms] で 1 を返すこと。
    EXPECT_EQ(0, poll_again);                         // [確認_正常系] - 検出の後は 0 を返すこと。
    EXPECT_EQ(POTR_TRACE_BUFFER_MODE_HALTED, mode()); // [確認_正常系] - 受付の状態が HALTED であること。
    // [確認_正常系] - 抑制を解除していること。
    EXPECT_EQ(0, potr_internal_trace_buffer_is_suppressing(&buffer));
    EXPECT_EQ(8U, count()); // [確認_正常系] - 受付済みの 8 件を保持していること。
}

// 抑制中に出力が進んだ場合に、進捗があった時点から停滞時間を測り直すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-048; uuid=97845ca9-861a-4b0a-b8ac-0caf2cd25e98
TEST_F(TraceBufferTest, Stall_TimerRestartsOnProgress)
{
    // Arrange
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    for (int i = 0; i < 9; i++)
    {
        push_sized(100U, 0); // [状態] - 時刻 0 [ms] に 100 バイトの記録を 9 件積む (8 件目で抑制が始まる)。
    }
    cplat_monotonic_time t_1599 = at_ms(1599);
    cplat_monotonic_time t_1600 = at_ms(1600);

    // Pre-Assert

    // Act
    consume(1U, 600); // [手順] - 時刻 600 [ms] に 1 件を取り除く (使用量 800。抑制は続く)。
    int suppressing_after_progress = potr_internal_trace_buffer_is_suppressing(&buffer);
    // [手順] - 時刻 1599 [ms] (進捗から 999 [ms]) で potr_internal_trace_buffer_poll_stall() を呼び出す。
    int poll_1599 = potr_internal_trace_buffer_poll_stall(&buffer, &t_1599);
    // [手順] - 時刻 1600 [ms] (進捗から 1000 [ms]) で potr_internal_trace_buffer_poll_stall() を呼び出す。
    int poll_1600 = potr_internal_trace_buffer_poll_stall(&buffer, &t_1600);

    // Assert
    EXPECT_EQ(1, suppressing_after_progress); // [確認_正常系] - 進捗の後も抑制を続けていること。
    EXPECT_EQ(0, poll_1599); // [確認_正常系] - 抑制の開始から 1 秒を過ぎても、進捗から 999 [ms] では検出しないこと。
    EXPECT_EQ(1, poll_1600); // [確認_正常系] - 進捗から 1000 [ms] で検出すること。
}

// 停滞で受付を止めた後も、受付済みの記録を古い順に取り出せることを確認する。
// potr-req: id=POTR-TRACE-FUNC-049; uuid=97ae34f1-9f00-4095-8750-8443185e589b
TEST_F(TraceBufferTest, Halted_KeepsAcceptedRecordsReadable)
{
    // Arrange
    uint8_t out[1000];
    size_t bytes = 0U;
    uint64_t records = 0U;
    uint32_t generation = 0U;
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    for (int i = 0; i < 8; i++)
    {
        // [状態] - 時刻 0 [ms] に、値 1 から 8 で埋めた 100 バイトの記録を 8 件積む。
        push_sized(100U, 0, static_cast<uint8_t>(i + 1));
    }
    cplat_monotonic_time t_1000 = at_ms(1000);
    // [状態] - 時刻 1000 [ms] に停滞を検出させる。
    // [状態確認] - potr_internal_trace_buffer_poll_stall() の戻り値が 1 であること。
    ASSERT_EQ(1, potr_internal_trace_buffer_poll_stall(&buffer, &t_1000));

    // Pre-Assert

    // Act
    // [手順] - まとめる大きさ 1000 で potr_internal_trace_buffer_peek() を呼び出す。
    int ret = potr_internal_trace_buffer_peek(&buffer, out, sizeof(out), 1000U, &bytes, &records, &generation);
    consume(records, 2000); // [手順] - 取り出した件数を取り除く。

    // Assert
    EXPECT_EQ(POTR_OK, ret); // [確認_正常系] - potr_internal_trace_buffer_peek() の戻り値が POTR_OK であること。
    EXPECT_EQ(8U, records);  // [確認_正常系] - 8 件を取り出せること。
    EXPECT_EQ(736U, bytes);  // [確認_正常系] - 取り出した長さが 92 × 8 = 736 であること。
    EXPECT_EQ(1U, out[0]);   // [確認_正常系] - 先頭が最も古い記録 (値 1) であること。
    EXPECT_EQ(8U, out[735]); // [確認_正常系] - 末尾が最も新しい記録 (値 8) であること。
    EXPECT_EQ(0U, count());  // [確認_正常系] - 取り除いた後の件数が 0 であること。
    EXPECT_EQ(POTR_TRACE_BUFFER_MODE_HALTED,
              mode()); // [確認_正常系] - 取り除いた後も、受付の状態が HALTED のままであること。
}

// 停滞で受付を止めたことを、受付を終えた後も返し、次に受付を始めると返さなくなることを確認する。
// potr-req: id=POTR-TRACE-FUNC-049; uuid=97ae34f1-9f00-4095-8750-8443185e589b
TEST_F(TraceBufferTest, WasHalted_KeptAfterStopUntilNextStart)
{
    // Arrange
    // [状態] - 上限 1000 バイトで初期化し、記録を始める。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    push_sized(800U, 0); // [状態] - 時刻 0 [ms] に、使用率が 80% になる記録を積み、抑制を始めさせる。
    cplat_monotonic_time t_1000 = at_ms(1000);

    // Pre-Assert

    // Act
    int halted_before_stall = potr_internal_trace_buffer_was_halted(&buffer);
    // [手順] - 時刻 1000 [ms] に potr_internal_trace_buffer_poll_stall() を呼び出し、停滞を検出させる。
    int detected = potr_internal_trace_buffer_poll_stall(&buffer, &t_1000);
    int halted_after_stall = potr_internal_trace_buffer_was_halted(&buffer);
    potr_internal_trace_buffer_stop(&buffer); // [手順] - 受付を終える。
    int mode_after_stop = mode();
    int halted_after_stop = potr_internal_trace_buffer_was_halted(&buffer);
    int start_ret = potr_internal_trace_buffer_start(&buffer); // [手順] - 受付を始め直す。
    int halted_after_start = potr_internal_trace_buffer_was_halted(&buffer);

    // Assert
    EXPECT_EQ(0, halted_before_stall); // [確認_正常系] - 停滞の前は、戻り値が 0 であること。
    EXPECT_EQ(1, detected);            // [確認_正常系] - 停滞を検出すること。
    EXPECT_EQ(1, halted_after_stall);  // [確認_正常系] - 停滞の後は、戻り値が 1 であること。
    EXPECT_EQ(POTR_TRACE_BUFFER_MODE_OFF,
              mode_after_stop);      // [確認_正常系] - 受付を終えると、受付の状態が OFF になること。
    EXPECT_EQ(1, halted_after_stop); // [確認_正常系] - 受付を終えた後も、戻り値が 1 のままであること。
    EXPECT_EQ(POTR_OK, start_ret); // [確認_正常系] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    EXPECT_EQ(0, halted_after_start); // [確認_正常系] - 受付を始め直した後は、戻り値が 0 に戻ること。
}

// まとめる大きさの直前、一致、直後で、1 回に取り出す件数が正しいことを確認する。
TEST_F(TraceBufferTest, Peek_BatchesUpToSoftLimit)
{
    // Arrange
    uint8_t out[1000];
    size_t bytes = 0U;
    uint64_t records = 0U;
    uint32_t generation = 0U;
    // [状態] - 上限 4000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 4000U, 0));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    for (int i = 0; i < 5; i++)
    {
        push_sized(108U, 0); // [状態] - 内容が 100 バイトの記録を 5 件積む。
    }

    // Pre-Assert

    // Act
    // [手順] - まとめる大きさ 299 で potr_internal_trace_buffer_peek() を呼び出す。
    potr_internal_trace_buffer_peek(&buffer, out, sizeof(out), 299U, &bytes, &records, &generation);
    uint64_t records_299 = records;
    // [手順] - まとめる大きさ 300 で potr_internal_trace_buffer_peek() を呼び出す。
    potr_internal_trace_buffer_peek(&buffer, out, sizeof(out), 300U, &bytes, &records, &generation);
    uint64_t records_300 = records;
    size_t bytes_300 = bytes;
    // [手順] - まとめる大きさ 301 で potr_internal_trace_buffer_peek() を呼び出す。
    potr_internal_trace_buffer_peek(&buffer, out, sizeof(out), 301U, &bytes, &records, &generation);
    uint64_t records_301 = records;
    // [手順] - まとめる大きさ 50 (1 件より小さい) で potr_internal_trace_buffer_peek() を呼び出す。
    int ret_small = potr_internal_trace_buffer_peek(&buffer, out, sizeof(out), 50U, &bytes, &records, &generation);
    uint64_t records_small = records;
    // [手順] - 複製先の長さ 99 (1 件より小さい) で potr_internal_trace_buffer_peek() を呼び出す。
    int ret_full = potr_internal_trace_buffer_peek(&buffer, out, 99U, 1000U, &bytes, &records, &generation);

    // Assert
    EXPECT_EQ(2U, records_299);         // [確認_正常系] - まとめる大きさ 299 では 2 件であること。
    EXPECT_EQ(3U, records_300);         // [確認_正常系] - まとめる大きさ 300 では 3 件であること。
    EXPECT_EQ(300U, bytes_300);         // [確認_正常系] - まとめる大きさ 300 では 300 バイトであること。
    EXPECT_EQ(3U, records_301);         // [確認_正常系] - まとめる大きさ 301 では 3 件であること。
    EXPECT_EQ(POTR_OK, ret_small);      // [確認_正常系] - まとめる大きさを超える 1 件でも POTR_OK であること。
    EXPECT_EQ(1U, records_small);       // [確認_正常系] - まとめる大きさを超える 1 件を、単独で取り出すこと。
    EXPECT_EQ(POTR_ERR_FULL, ret_full); // [確認_異常系] - 複製先に 1 件が収まらない場合に POTR_ERR_FULL であること。
    EXPECT_EQ(100U, bytes);             // [確認_異常系] - 必要な長さとして 100 を返すこと。
    EXPECT_EQ(0U, records);             // [確認_異常系] - 取り出した件数が 0 であること。
    EXPECT_EQ(5U, count());             // [確認_正常系] - 取り出しでは記録を取り除かないこと。
}

// 設定の世代が変わる位置で、取り出しを区切ることを確認する。
// potr-req: id=POTR-TRACE-FUNC-067; uuid=5c379615-62a4-4947-a279-74d270853c8b
TEST_F(TraceBufferTest, Peek_SplitsAtGenerationBoundary)
{
    // Arrange
    uint8_t out[1000];
    size_t bytes = 0U;
    uint64_t records = 0U;
    uint32_t generation = 0U;
    // [状態] - 上限 4000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 4000U, 0));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    uint32_t generation_1 = potr_internal_trace_buffer_advance_generation(&buffer); // [状態] - 設定の世代を進める。
    push_sized(108U, 0, 1U); // [状態] - 値 1 で埋めた記録を 2 件積む。
    push_sized(108U, 0, 1U);
    uint32_t generation_2 =
        potr_internal_trace_buffer_advance_generation(&buffer); // [状態] - 設定の世代をもう一度進める。
    push_sized(108U, 0, 2U);                                    // [状態] - 値 2 で埋めた記録を 1 件積む。

    // Pre-Assert
    ASSERT_NE(generation_1, generation_2); // [Pre-Assert確認_正常系] - 2 つの世代の値が異なること。

    // Act
    // [手順] - potr_internal_trace_buffer_peek() を呼び出し、取り出した件数を取り除く。
    potr_internal_trace_buffer_peek(&buffer, out, sizeof(out), 1000U, &bytes, &records, &generation);
    uint64_t records_first = records;
    uint32_t generation_first = generation;
    uint8_t value_first = out[0];
    consume(records, 0);
    // [手順] - もう一度 potr_internal_trace_buffer_peek() を呼び出す。
    potr_internal_trace_buffer_peek(&buffer, out, sizeof(out), 1000U, &bytes, &records, &generation);

    // Assert
    EXPECT_EQ(2U, records_first);              // [確認_正常系] - 1 回目は、前の世代の 2 件だけであること。
    EXPECT_EQ(generation_1, generation_first); // [確認_正常系] - 1 回目の世代が、前の世代であること。
    EXPECT_EQ(1U, value_first);                // [確認_正常系] - 1 回目の内容が値 1 であること。
    EXPECT_EQ(1U, records);                    // [確認_正常系] - 2 回目は、後の世代の 1 件であること。
    EXPECT_EQ(generation_2, generation);       // [確認_正常系] - 2 回目の世代が、後の世代であること。
    EXPECT_EQ(2U, out[0]);                     // [確認_正常系] - 2 回目の内容が値 2 であること。
}

// 領域の末尾をまたぐ記録を、積んだ内容のまま取り出せることを確認する。
TEST_F(TraceBufferTest, Ring_WrapsAround)
{
    // Arrange
    uint8_t out[1000];
    size_t bytes = 0U;
    uint64_t records = 0U;
    uint32_t generation = 0U;
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 0));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    push_sized(600U, 0, 1U); // [状態] - 600 バイトの記録を積み、取り除く (先頭の位置が 600 になる)。
    consume(1U, 0);
    uint8_t part_a[300];
    uint8_t part_b[392];
    std::memset(part_a, 0x11, sizeof(part_a));
    std::memset(part_b, 0x22, sizeof(part_b));
    potr_internal_trace_buffer_part parts[2] = {{part_a, sizeof(part_a)}, {part_b, sizeof(part_b)}};
    cplat_monotonic_time now = at_ms(0);

    // Pre-Assert

    // Act
    // [手順] - 300 バイトと 392 バイトの 2 つの領域からなる記録 (使用量 700) を積む。位置 600 から始まり、末尾をまたぐ。
    int result = potr_internal_trace_buffer_push(&buffer, parts, 2U, &now, &stalled);
    // [手順] - potr_internal_trace_buffer_peek() を呼び出す。
    int ret = potr_internal_trace_buffer_peek(&buffer, out, sizeof(out), 1000U, &bytes, &records, &generation);

    // Assert
    EXPECT_EQ(POTR_TRACE_BUFFER_PUSH_ACCEPTED, result); // [確認_正常系] - 記録を受け付けること。
    EXPECT_EQ(POTR_OK, ret);    // [確認_正常系] - potr_internal_trace_buffer_peek() の戻り値が POTR_OK であること。
    EXPECT_EQ(692U, bytes);     // [確認_正常系] - 取り出した長さが 692 であること。
    EXPECT_EQ(0x11U, out[0]);   // [確認_正常系] - 先頭が 1 つ目の領域の値であること。
    EXPECT_EQ(0x11U, out[299]); // [確認_正常系] - 300 バイト目が 1 つ目の領域の値であること。
    EXPECT_EQ(0x22U, out[300]); // [確認_正常系] - 301 バイト目が 2 つ目の領域の値であること。
    EXPECT_EQ(0x22U, out[691]); // [確認_正常系] - 末尾が 2 つ目の領域の値であること。
}

// 保持している記録をすべて捨て、捨てた件数を返すことを確認する。
// potr-req: id=POTR-TRACE-FUNC-072; uuid=fd0704c9-01ff-4d4e-96f4-cb5ec85457e0
TEST_F(TraceBufferTest, DiscardAll_ReturnsCountAndReleasesSuppression)
{
    // Arrange
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    for (int i = 0; i < 8; i++)
    {
        push_sized(100U, 0); // [状態] - 100 バイトの記録を 8 件積む (抑制が始まる)。
    }

    // Pre-Assert

    // Act
    // [手順] - potr_internal_trace_buffer_discard_all() を呼び出す。
    uint64_t discarded = potr_internal_trace_buffer_discard_all(&buffer);

    // Assert
    EXPECT_EQ(8U, discarded); // [確認_正常系] - 捨てた件数が 8 であること。
    EXPECT_EQ(0U, used());    // [確認_正常系] - 使用量が 0 であること。
    EXPECT_EQ(0U, count());   // [確認_正常系] - 保持している件数が 0 であること。
    // [確認_正常系] - 抑制を解除していること。
    EXPECT_EQ(0, potr_internal_trace_buffer_is_suppressing(&buffer));
}

// 記録を止めると、新しい記録を受け付けず、欠落としても数えず、受付済みの記録を保持することを確認する。
// potr-req: id=POTR-TRACE-FUNC-070; uuid=a73ee268-26f2-4ceb-99fb-7ad283bd5ed4
TEST_F(TraceBufferTest, Stop_KeepsAcceptedRecordsAndIgnoresNewOnes)
{
    // Arrange
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態] - 記録を始める。
    // [状態確認] - potr_internal_trace_buffer_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_start(&buffer));
    for (int i = 0; i < 8; i++)
    {
        push_sized(100U, 0); // [状態] - 100 バイトの記録を 8 件積む (抑制が始まる)。
    }

    // Pre-Assert

    // Act
    potr_internal_trace_buffer_stop(&buffer); // [手順] - potr_internal_trace_buffer_stop() を呼び出す。
    int result = push_sized(100U, 0);         // [手順] - 100 バイトの記録を積む。

    // Assert
    EXPECT_EQ(POTR_TRACE_BUFFER_PUSH_IGNORED,
              result);      // [確認_正常系] - 戻り値が POTR_TRACE_BUFFER_PUSH_IGNORED であること。
    EXPECT_EQ(8U, count()); // [確認_正常系] - 受付済みの 8 件を保持していること。
    // [確認_正常系] - 抑制を解除していること。
    EXPECT_EQ(0, potr_internal_trace_buffer_is_suppressing(&buffer));
    // [確認_正常系] - 欠落として数えた件数が 0 であること。
    EXPECT_EQ(0U, potr_internal_trace_buffer_take_dropped(&buffer));
}

// 領域を確保できない場合に、記録を始めないことを確認する。
TEST_F(TraceBufferTest, Start_OutOfMemory)
{
    // Arrange
    // [状態] - 上限 1000 バイトで初期化する。
    // [状態確認] - potr_internal_trace_buffer_init() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_trace_buffer_init(&buffer, 1000U, 1));
    // [状態] - cplat_malloc() から nullptr を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_malloc(_)).WillByDefault(Return(nullptr));
    // [状態] - cplat_malloc_caller() から nullptr を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_malloc_caller(_, _, _, _)).WillByDefault(Return(nullptr));

    // Pre-Assert

    // Act
    int ret = potr_internal_trace_buffer_start(&buffer); // [手順] - potr_internal_trace_buffer_start() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, ret);        // [確認_異常系] - 戻り値が POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ(POTR_TRACE_BUFFER_MODE_OFF, mode()); // [確認_異常系] - 受付の状態が OFF のままであること。
}
