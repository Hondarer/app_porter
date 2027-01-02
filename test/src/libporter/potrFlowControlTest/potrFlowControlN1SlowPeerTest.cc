/**
 *******************************************************************************
 *  @file           potrFlowControlN1SlowPeerTest.cc
 *  @brief          N 対 1 サーバーで全体を妨げている遅いピアの記録・積算・切断対象判定を検証します。
 *
 *  potr_internal_flow_control_peer_mark_blocking()、potr_internal_flow_control_note_queue_full()、
 *  および potr_internal_flow_control_collect_slow_peers_locked() の動作を、単調増加時刻 now を
 *  制御して検証します。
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
#include <porter/porter_const.h>
#include <porter/potr_context.h>
#include <porter/potr_flow_control.h>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <algorithm>
#include <cassert>
using namespace testing;
static cplat_timespan flow_test_timespan_from_ms(int64_t milliseconds)
{
    cplat_timespan span = {0, 0};
    int ret = cplat_timespan_from_milliseconds(milliseconds, &span);
    if (ret != CPLAT_OK)
    {
        std::abort();
    }

    return span;
}

static cplat_monotonic_time flow_test_monotonic_from_ms(uint64_t milliseconds)
{
    return cplat_monotonic_time{static_cast<int64_t>(milliseconds / 1000U),
                                static_cast<int64_t>(milliseconds % 1000U) * 1000000};
}

static cplat_monotonic_time flow_test_monotonic_add_timespan(cplat_monotonic_time value, cplat_timespan span)
{
    cplat_monotonic_time result = {0, 0};
    int ret = cplat_monotonic_time_add_timespan(&value, &span, &result);
    assert(ret == CPLAT_OK);
    (void)ret;

    return result;
}

static cplat_monotonic_time flow_test_monotonic_add_ms(cplat_monotonic_time value, int64_t milliseconds)
{
    return flow_test_monotonic_add_timespan(value, flow_test_timespan_from_ms(milliseconds));
}

static uint64_t flow_test_monotonic_to_ms(cplat_monotonic_time value)
{
    return (uint64_t)(value.tv_sec * INT64_C(1000) + value.tv_nsec / INT64_C(1000000));
}

/* 未設定は 0 [ms] として返します (期待値の 0 は「予定なし」を表します)。 */
static uint64_t flow_test_optional_to_ms(potr_internal_optional_monotonic_time value)
{
    if (!potr_internal_optional_monotonic_time_is_set(&value))
    {
        return 0U;
    }

    return flow_test_monotonic_to_ms(value.value);
}

static potr_internal_optional_monotonic_time flow_test_optional_from_ms(uint64_t milliseconds)
{
    return potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(milliseconds));
}

static uint64_t flow_test_timespan_to_ms(cplat_timespan span)
{
    int64_t milliseconds = 0;
    int ret = cplat_timespan_to_milliseconds(&span, &milliseconds);
    assert(ret == CPLAT_OK);
    (void)ret;

    return (uint64_t)milliseconds;
}

static int64_t flow_test_timespan_to_nanoseconds(cplat_timespan span)
{
    int64_t nanoseconds = 0;
    int ret = cplat_timespan_to_nanoseconds(&span, &nanoseconds);
    assert(ret == CPLAT_OK);
    (void)ret;

    return nanoseconds;
}

static cplat_timespan flow_test_timespan_multiply(cplat_timespan span, uint32_t multiplier)
{
    int64_t milliseconds = (int64_t)flow_test_timespan_to_ms(span) * (int64_t)multiplier;
    return flow_test_timespan_from_ms(milliseconds);
}

static cplat_monotonic_time flow_test_monotonic_subtract_ms(cplat_monotonic_time value, int64_t milliseconds)
{
    cplat_timespan span = flow_test_timespan_from_ms(milliseconds);
    cplat_monotonic_time result = {0, 0};
    int ret = cplat_monotonic_time_subtract_timespan(&value, &span, &result);
    assert(ret == CPLAT_OK);
    (void)ret;

    return result;
}

namespace
{
const int kMaxPeers = 8;
const uint8_t kCapacity = (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY;
const uint8_t kTrace = (uint8_t)POTR_FLOW_CONTROL_REASON_TRACE;
} // namespace

class potrFlowControlN1SlowPeerTest : public Test
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx;
    potr_internal_peer_context peer_slots[kMaxPeers];
    cplat_monotonic_time now = flow_test_monotonic_from_ms(1000U);

    // [サブ手順 名前=potrFlowControlN1SlowPeerTest.SetUp]
    void SetUp() override
    {
        // [状態] - N:1 サーバー、猶予時間 200 [ms]、除外上限 1 台 / 10%、有効期限 10000 [ms] とする。
        memset(&ctx, 0, sizeof(ctx));
        memset(peer_slots, 0, sizeof(peer_slots));
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
        ctx.service.service_id = 1;
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.is_multi_peer = 1;
        ctx.peers = peer_slots;
        ctx.max_peers = kMaxPeers;
        ctx.flow_control_config.grace = flow_test_timespan_from_ms(200);
        ctx.flow_control_config.excluded_receiver_count = 1U;
        ctx.flow_control_config.excluded_receiver_percent = 10U;
        ctx.flow_control_config.request_interval = flow_test_timespan_from_ms(200);
        ctx.flow_control_config.request_lifetime = flow_test_timespan_from_ms(10000);
        cplat_local_lock_create(&ctx.peers_mutex);

        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = now;
                    return CPLAT_OK;
                }); // [状態] - 現在時刻を now で制御する。

        ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, _))
            .WillByDefault(
                [this](const potr_context *, potr_peer_id id) -> potr_internal_peer_context *
                {
                    for (int i = 0; i < kMaxPeers; i++)
                    {
                        if (peer_slots[i].active && peer_slots[i].peer_id == id)
                        {
                            return &peer_slots[i];
                        }
                    }
                    return nullptr;
                }); // [状態] - peer_slots からアクティブなピアを検索する。
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrFlowControlN1SlowPeerTest.TearDown]
    void TearDown() override
    {
        for (int i = 0; i < kMaxPeers; i++)
        {
            if (peer_slots[i].send_window_mutex != nullptr)
            {
                cplat_local_lock_dispose(peer_slots[i].send_window_mutex);
                peer_slots[i].send_window_mutex = nullptr;
            }
        }

        if (ctx.peers_mutex != nullptr)
        {
            cplat_local_lock_dispose(ctx.peers_mutex);
            ctx.peers_mutex = nullptr;
        }
    }
    // [サブ手順終了]

    potr_internal_peer_context *add_peer(int slot_idx, potr_peer_id peer_id)
    {
        potr_internal_peer_context *p = &peer_slots[slot_idx];
        memset(p, 0, sizeof(*p));
        p->peer_id = peer_id;
        p->active = 1;
        cplat_atomic_store_i32(&p->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
        p->flow_send_limit = POTR_FLOW_SEND_LIMIT_UNLIMITED;
        cplat_local_lock_create(&p->send_window_mutex);
        ctx.n_peers++;

        return p;
    }

    void set_peer_stopping(potr_internal_peer_context *p, bool stopping)
    {
        (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());

        if (stopping)
        {
            potr_internal_optional_monotonic_time_set(&p->flow_request_expire_at,
                                                      flow_test_monotonic_add_ms(now, 5000));
        }
        else
        {
            potr_internal_optional_monotonic_time_clear(&p->flow_request_expire_at);
        }

        potr_internal_flow_control_peer_sync(&ctx, p);
        cplat_local_lock_unlock(ctx.peers_mutex);
    }

    // ピアから、理由の組 reasons の抑制の要求を now に受けた状態にする。要求の期限は now の 5000 [ms] 後とする。
    void request_with_reasons(potr_internal_peer_context *p, int reasons)
    {
        set_peer_stopping(p, true);
        p->flow_request_reasons = (uint8_t)reasons;
    }

    // ピアを切断した場合と同じく、妨げの記録と数を戻してスロットを空ける。
    void release_peer(potr_internal_peer_context *p)
    {
        (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
        potr_internal_flow_control_peer_clear_blocking(&ctx, p);
        potr_internal_flow_control_peer_untrack(&ctx, p);
        cplat_local_lock_unlock(ctx.peers_mutex);
        cplat_local_lock_dispose(p->send_window_mutex);
        p->send_window_mutex = nullptr;
        p->active = 0;
        ctx.n_peers--;
    }

    size_t collect_slow(std::vector<potr_peer_id> &out_peers, std::vector<cplat_timespan> &out_accum,
                        potr_internal_optional_monotonic_time *next_check)
    {
        potr_peer_id buf[POTR_FLOW_SLOW_PEER_BATCH_MAX] = {};
        cplat_timespan accum[POTR_FLOW_SLOW_PEER_BATCH_MAX] = {};
        (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
        size_t n = potr_internal_flow_control_collect_slow_peers_locked(&ctx, now, buf, accum,
                                                                        POTR_FLOW_SLOW_PEER_BATCH_MAX, next_check);
        cplat_local_lock_unlock(ctx.peers_mutex);
        out_peers.assign(buf, buf + n);
        out_accum.assign(accum, accum + n);

        return n;
    }
};

// 妨げの記録がないピアは、止める状態が猶予時間を超えて続いても切断対象にならないことの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, unblocked_slow_peer_is_never_collected)
{
    // Arrange
    potr_internal_peer_context *p1 = add_peer(0, 10U);
    add_peer(1, 20U);
    set_peer_stopping(p1, true);

    // [状態] - 接続中 2 ピアのうちピア 10 を止める状態にする。妨げは記録しない。
    std::vector<potr_peer_id> slow_peers;
    std::vector<cplat_timespan> slow_accum;
    potr_internal_optional_monotonic_time next_check =
        potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(999U));

    // Pre-Assert
    // Act
    // [手順] - 猶予時間 (200 [ms]) より長い 1000 [ms] 経過後に収集を呼ぶ。
    now = flow_test_monotonic_from_ms(2000U);
    size_t count = collect_slow(slow_peers, slow_accum, &next_check);

    // Assert
    EXPECT_EQ(0U, count); // [確認_正常系] - 妨げの記録がないため切断対象が 0 件であること。
    EXPECT_EQ(0U, flow_test_optional_to_ms(next_check)); // [確認_正常系] - 次回確認時刻が 0 (予定なし) であること。
    EXPECT_EQ(0, p1->flow_blocking);                     // [確認_正常系] - ピア 10 の妨げフラグが 0 のままであること。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 妨げが記録されたピアが止める状態を続けたとき、猶予時間未満では切断せず、達した時点で切断対象になることの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, accum_reaches_grace_and_collects_slow_peer)
{
    // Arrange
    potr_internal_peer_context *p1 = add_peer(0, 10U);
    add_peer(1, 20U);
    set_peer_stopping(p1, true);
    potr_internal_flow_control_peer_mark_blocking(&ctx, 10U, now);

    // [状態] - 接続中 2 ピアのうちピア 10 を止める状態にし、時刻 1000 で妨げを記録する。
    std::vector<potr_peer_id> slow_peers;
    std::vector<cplat_timespan> slow_accum;
    potr_internal_optional_monotonic_time next_check = potr_internal_optional_monotonic_time_none();

    // Pre-Assert
    // Act
    now = flow_test_monotonic_from_ms(1199U);
    size_t count_before = collect_slow(slow_peers, slow_accum, &next_check);

    // [手順] - 199 [ms] 経過後 (猶予時間 200 [ms] 未満) に収集を呼ぶ。
    uint64_t next_before = flow_test_optional_to_ms(next_check);

    // [手順] - 200 [ms] 経過後 (猶予時間ちょうど) に収集を呼ぶ。
    now = flow_test_monotonic_from_ms(1200U);
    size_t count_at_grace = collect_slow(slow_peers, slow_accum, &next_check);

    // Assert
    EXPECT_EQ(0U, count_before);   // [確認_正常系] - 猶予時間未満では切断対象が 0 件であること。
    EXPECT_EQ(1200U, next_before); // [確認_正常系] - 次回確認時刻が猶予時間到達時刻 1200 であること。
    ASSERT_EQ(1U, count_at_grace); // [確認_正常系] - 猶予時間到達で切断対象が 1 件になること。
    EXPECT_EQ(10U, slow_peers[0]); // [確認_正常系] - 切断対象がピア 10 であること。

    // [確認_正常系] - 報告される積算時間が 200 [ms] であること。
    EXPECT_EQ(200U, flow_test_timespan_to_ms(slow_accum[0]));
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 止める状態のピア数が除外上限を超えている間は切断せず猶予時間で上限保持し、上限以下に戻ると切断することの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, stopping_peers_exceeding_limit_suppresses_disconnect_and_clamps_accum)
{
    // Arrange
    potr_internal_peer_context *p1 = add_peer(0, 10U);
    potr_internal_peer_context *p2 = add_peer(1, 20U);
    add_peer(2, 30U);
    add_peer(3, 40U);

    // 接続 4 台、上限 1 台 (count=1, percent=10 -> max(1, 0) = 1)。
    set_peer_stopping(p1, true);
    set_peer_stopping(p2, true);
    potr_internal_flow_control_peer_mark_blocking(&ctx, 10U, now);
    potr_internal_flow_control_peer_mark_blocking(&ctx, 20U, now);

    // [状態] - 接続中 4 ピア (除外上限 1) でピア 10 と 20 の 2 台を止める状態にし、時刻 1000 で妨げを記録する。
    std::vector<potr_peer_id> slow_peers;
    std::vector<cplat_timespan> slow_accum;
    potr_internal_optional_monotonic_time next_check = potr_internal_optional_monotonic_time_none();

    // Pre-Assert
    // Act
    now = flow_test_monotonic_from_ms(1500U);
    size_t count_over_limit = collect_slow(slow_peers, slow_accum, &next_check);

    // [手順] - 500 [ms] 経過後 (同時停止 2 > 上限 1) に収集を呼ぶ。
    cplat_timespan clamped_accum = p1->flow_stall_accum;
    set_peer_stopping(p2, false);
    now = flow_test_monotonic_from_ms(1500U);
    size_t count_within_limit = collect_slow(slow_peers, slow_accum, &next_check);

    // [手順] - ピア 20 の止める状態を解き (同時停止 1 <= 上限 1)、同時刻で収集を呼ぶ。
    now = flow_test_monotonic_from_ms(1700U);

    // [手順] - 全体停止が終わった後の単独停止を 200 [ms] 積算する。
    size_t count_after_grace = collect_slow(slow_peers, slow_accum, &next_check);

    // Assert
    EXPECT_EQ(0U, count_over_limit); // [確認_正常系] - 同時停止数が上限を超えている間は切断対象が 0 件であること。

    // [確認_正常系] - 全体が遅い間は積算が増えず、0 のままであること。
    EXPECT_EQ(0, flow_test_timespan_to_nanoseconds(clamped_accum));
    EXPECT_EQ(0U, count_within_limit); // [確認_正常系] - 同時停止数が上限以下に戻った直後はまだ切断しないこと。
    ASSERT_EQ(1U, count_after_grace);  // [確認_正常系] - 単独停止の猶予時間で切断対象が 1 件になること。
    EXPECT_EQ(10U, slow_peers[0]);     // [確認_正常系] - 残った止める状態のピア 10 が切断対象になること。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 止める状態が解けると積算が経過時間と同じ速さで減り、0 に戻った時点で妨げの記録が消え、再度の妨げで記録し直されることの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, recovery_decays_accum_and_clears_blocking_at_zero)
{
    // Arrange
    potr_internal_peer_context *p1 = add_peer(0, 10U);
    add_peer(1, 20U);
    set_peer_stopping(p1, true);
    potr_internal_flow_control_peer_mark_blocking(&ctx, 10U, now);

    // [状態] - 接続中 2 ピアでピア 10 を止める状態にし、時刻 1000 で妨げを記録する。
    std::vector<potr_peer_id> slow_peers;
    std::vector<cplat_timespan> slow_accum;
    potr_internal_optional_monotonic_time next_check = potr_internal_optional_monotonic_time_none();

    // Pre-Assert
    // Act
    now = flow_test_monotonic_from_ms(1100U);
    (void)collect_slow(slow_peers, slow_accum, &next_check); // 100 [ms] 積算
    set_peer_stopping(p1, false);

    // [手順] - 時刻 1100 で解除を判定し、次の区間から減算する。
    (void)collect_slow(slow_peers, slow_accum, &next_check);
    now = flow_test_monotonic_from_ms(1150U);
    (void)collect_slow(slow_peers, slow_accum, &next_check); // 50 [ms] 減算 -> 残り 50 [ms]
    cplat_timespan mid_accum = p1->flow_stall_accum;
    int mid_blocking = p1->flow_blocking;
    now = flow_test_monotonic_from_ms(1200U);
    (void)collect_slow(slow_peers, slow_accum, &next_check); // さらに 50 [ms] 減算 -> 0 で妨げ記録消去
    cplat_timespan cleared_accum = p1->flow_stall_accum;
    int cleared_blocking = p1->flow_blocking;
    int32_t blocking_peers_after_clear = cplat_atomic_load_i32(&ctx.flow_blocking_peers, CPLAT_MEMORY_ORDER_ACQUIRE);

    // 妨げ記録が消えた後に再び止める状態になっても、妨げが再記録されるまでは積算しない。
    set_peer_stopping(p1, true);
    now = flow_test_monotonic_from_ms(2500U);
    size_t count_without_remark = collect_slow(slow_peers, slow_accum, &next_check);

    // 再度妨げを記録すると、その時点 (2500) から新しく積算が始まり、200 [ms] 後に切断対象になる。
    potr_internal_flow_control_peer_mark_blocking(&ctx, 10U, now);
    now = flow_test_monotonic_from_ms(2700U);
    size_t count_after_remark = collect_slow(slow_peers, slow_accum, &next_check);

    // Assert
    // [確認_正常系] - 50 [ms] 回復後に積算が 50 [ms] であること。
    EXPECT_EQ(flow_test_timespan_to_nanoseconds(flow_test_timespan_from_ms(50)),
              flow_test_timespan_to_nanoseconds(mid_accum));
    EXPECT_EQ(1, mid_blocking); // [確認_正常系] - 積算が残っている間は妨げの記録が維持されること。

    // [確認_正常系] - 合計 100 [ms] 回復後に積算が 0 に戻ること。
    EXPECT_EQ(0, flow_test_timespan_to_nanoseconds(cleared_accum));
    EXPECT_EQ(0, cleared_blocking);           // [確認_正常系] - 積算が 0 に戻った時点で妨げの記録が消えること。
    EXPECT_EQ(0, blocking_peers_after_clear); // [確認_正常系] - flow_blocking_peers が 0 に戻ること。

    // [確認_正常系] - 記録消去後に再停止しても、再度の妨げ記録までは切断対象にならないこと。
    EXPECT_EQ(0U, count_without_remark);
    ASSERT_EQ(1U, count_after_remark); // [確認_正常系] - count_after_remark が 1 であること。
    EXPECT_EQ(10U, slow_peers[0]);     // [確認_正常系] - 妨げを再記録すると、そこから猶予時間後に切断対象になること。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 送信キュー満杯の記録により、保留エントリを持つ止める状態のピアだけに妨げが記録され、猶予時間後に切断対象になることの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, queue_full_marks_deferred_stopping_peers_only)
{
    // Arrange
    potr_internal_peer_context *p1 = add_peer(0, 10U);
    potr_internal_peer_context *p2 = add_peer(1, 20U);
    potr_internal_peer_context *p3 = add_peer(2, 30U);
    ctx.flow_control_config.excluded_receiver_count = 2U;
    set_peer_stopping(p1, true);
    p1->flow_deferred_entries = 2;
    potr_internal_optional_monotonic_time_set(&p1->flow_deferred_since_at, flow_test_monotonic_from_ms(1000U));
    set_peer_stopping(p2, true);
    p2->flow_deferred_entries = 0; // 止める状態だが保留なし
    set_peer_stopping(p3, false);
    p3->flow_deferred_entries = 1; // 保留ありだが止める状態でない
    potr_internal_optional_monotonic_time_set(&p3->flow_deferred_since_at, flow_test_monotonic_from_ms(1000U));

    // [状態] - ピア 10 (停止・保留あり)、ピア 20 (停止・保留なし)、ピア 30 (非停止・保留あり) を用意する。
    std::vector<potr_peer_id> slow_peers;
    std::vector<cplat_timespan> slow_accum;
    potr_internal_optional_monotonic_time next_check = potr_internal_optional_monotonic_time_none();

    // Pre-Assert
    // Act
    potr_internal_flow_control_note_queue_full(&ctx, flow_test_optional_from_ms(1050U));

    // [手順] - 時刻 1050 で送信キュー満杯を記録する。
    now = flow_test_monotonic_from_ms(1150U);
    size_t count_mid = collect_slow(slow_peers, slow_accum, &next_check);

    // [手順] - 時刻 1150 (満杯から 100 [ms] 経過) に収集を呼ぶ。
    now = flow_test_monotonic_from_ms(1250U);

    // [手順] - 時刻 1250 (満杯から 200 [ms] 経過) に収集を呼ぶ。
    size_t count_grace = collect_slow(slow_peers, slow_accum, &next_check);

    // Assert
    EXPECT_EQ(0U, count_mid);        // [確認_正常系] - 100 [ms] 経過時点ではまだ切断対象でないこと。
    EXPECT_EQ(1, p1->flow_blocking); // [確認_正常系] - 停止かつ保留ありのピア 10 に妨げが記録されること。
    EXPECT_EQ(0, p2->flow_blocking); // [確認_正常系] - 保留なしのピア 20 には妨げが記録されないこと。
    EXPECT_EQ(0, p3->flow_blocking); // [確認_正常系] - 非停止のピア 30 には妨げが記録されないこと。
    ASSERT_EQ(1U, count_grace);      // [確認_正常系] - 満杯時刻 1050 から 200 [ms] 後の 1250 で切断対象になること。
    EXPECT_EQ(10U, slow_peers[0]);   // [確認_正常系] - 切断対象がピア 10 であること。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 除外上限が無効 (count=0, percent=0) の場合と接続ピアが 1 台だけの場合は切断対象にならないことの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, excluded_limit_disabled_or_single_peer_never_disconnects)
{
    // Arrange
    potr_internal_peer_context *p1 = add_peer(0, 10U);
    set_peer_stopping(p1, true);
    potr_internal_flow_control_peer_mark_blocking(&ctx, 10U, now);

    // [状態] - 接続中 1 ピアだけでピア 10 を止める状態にし、妨げを記録する。
    std::vector<potr_peer_id> slow_peers;
    std::vector<cplat_timespan> slow_accum;
    potr_internal_optional_monotonic_time next_check = potr_internal_optional_monotonic_time_none();

    // Pre-Assert
    // Act
    now = flow_test_monotonic_from_ms(1500U);
    size_t count_single = collect_slow(slow_peers, slow_accum, &next_check);

    // [手順] - 接続 1 台で 500 [ms] 経過後に収集を呼ぶ。
    add_peer(1, 20U);

    // [手順] - ピア 20 を追加して接続 2 台にしたうえで除外上限を両方 0 (無効) にして収集を呼ぶ。
    ctx.flow_control_config.excluded_receiver_count = 0U;
    ctx.flow_control_config.excluded_receiver_percent = 0U;
    now = flow_test_monotonic_from_ms(2000U);
    size_t count_disabled = collect_slow(slow_peers, slow_accum, &next_check);

    // Assert
    EXPECT_EQ(0U, count_single);   // [確認_正常系] - 接続 1 台では上限 0 のため切断対象にならないこと。
    EXPECT_EQ(0U, count_disabled); // [確認_正常系] - 除外上限が無効の場合は切断対象にならないこと。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// N:1 ピアで、解除で起きた判定でも直前に止めていた区間を加算し、全体が遅い間は既存の積算を経過時間だけ減らすことの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, short_stops_accumulate_on_release_and_all_slow_decays_accum)
{
    // Arrange
    potr_internal_peer_context *p1 = add_peer(0, 10U);
    potr_internal_peer_context *p2 = add_peer(1, 20U);
    add_peer(2, 30U);

    // 接続 3 台、除外上限 1 台。
    // [状態] - 接続 3 ピア (上限 1) でピア 10 に妨げを記録し、40 [ms] 停止・20 [ms] 送出を繰り返す。
    set_peer_stopping(p1, true);
    potr_internal_flow_control_peer_mark_blocking(&ctx, 10U, now);
    std::vector<potr_peer_id> slow_peers;
    std::vector<cplat_timespan> slow_accum;
    potr_internal_optional_monotonic_time next_check = potr_internal_optional_monotonic_time_none();
    cplat_timespan cycle_accum[5] = {};

    // Pre-Assert
    // Act
    for (uint64_t cycle = 0U; cycle < 5U; cycle++)
    {
        cplat_monotonic_time start = flow_test_monotonic_from_ms(1000U + cycle * 60U);

        if (cycle > 0U)
        {
            set_peer_stopping(p1, true);
            now = start;
            (void)collect_slow(slow_peers, slow_accum, &next_check);
        }

        set_peer_stopping(p1, false);
        now = flow_test_monotonic_add_ms(start, 40);
        (void)collect_slow(slow_peers, slow_accum, &next_check);
        now = flow_test_monotonic_add_ms(start, 60);
        (void)collect_slow(slow_peers, slow_accum, &next_check);
        cycle_accum[cycle] = p1->flow_stall_accum;
    }

    // 全体が遅い間 (同時停止 2 > 上限 1) は既存の積算 (100 [ms]) を経過時間だけ減らす。
    set_peer_stopping(p1, true);
    set_peer_stopping(p2, true);
    now = flow_test_monotonic_from_ms(1300U);
    (void)collect_slow(slow_peers, slow_accum, &next_check);
    now = flow_test_monotonic_from_ms(1340U);
    (void)collect_slow(slow_peers, slow_accum, &next_check);
    cplat_timespan accum_decayed = p1->flow_stall_accum;
    now = flow_test_monotonic_from_ms(1600U);
    size_t count_all_slow = collect_slow(slow_peers, slow_accum, &next_check);
    cplat_timespan accum_all_slow = p1->flow_stall_accum;

    // ピア 20 が回復し単独停止に戻った後、改めて 200 [ms] で猶予時間 (200 [ms]) に達する。
    // [手順] - 解除後の判定での停止区間加算を 5 周期確認し、全体停止による減算の後に単独停止で猶予時間へ到達させる。
    set_peer_stopping(p2, false);
    now = flow_test_monotonic_from_ms(1600U);
    (void)collect_slow(slow_peers, slow_accum, &next_check);
    now = flow_test_monotonic_from_ms(1799U);
    size_t count_before_grace = collect_slow(slow_peers, slow_accum, &next_check);
    now = flow_test_monotonic_from_ms(1800U);
    size_t count_at_grace = collect_slow(slow_peers, slow_accum, &next_check);

    // Assert
    for (size_t cycle = 0U; cycle < 5U; cycle++)
    {
        // [確認_正常系] - 解除で起きた判定でも直前の 40 [ms] を加算し、1 周期で 20 [ms] ずつ増えること。(確認 5 回)
        EXPECT_EQ(flow_test_timespan_to_nanoseconds(flow_test_timespan_from_ms((int64_t)(cycle + 1U) * (40 - 20))),
                  flow_test_timespan_to_nanoseconds(cycle_accum[cycle]));
    }

    EXPECT_EQ(0U, count_all_slow); // [確認_正常系] - 全体が遅い間は切断対象にならないこと。

    // [確認_正常系] - 全体が遅い間は、既存の積算が経過した 40 [ms] だけ減ること。
    EXPECT_EQ(flow_test_timespan_to_nanoseconds(flow_test_timespan_from_ms(60)),
              flow_test_timespan_to_nanoseconds(accum_decayed));

    // [確認_正常系] - 全体が遅い状態が続くと、積算が 0 になり、下回らないこと。
    EXPECT_EQ(0, flow_test_timespan_to_nanoseconds(accum_all_slow));
    EXPECT_EQ(0U, count_before_grace); // [確認_正常系] - 単独停止へ戻って 199 [ms] では切断対象にならないこと。
    ASSERT_EQ(1U, count_at_grace);     // [確認_正常系] - 単独停止へ戻って 200 [ms] で切断対象になること。
    EXPECT_EQ(10U, slow_peers[0]);     // [確認_正常系] - 切断対象がピア 10 であること。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 遅いピアとして切断したセッションは猶予時間の 10 倍の間拒否され (INFO は初回 1 回だけ)、期間経過後に受け入れられることの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, slow_peer_reject_within_duration_and_accept_after_expiry)
{
    // Arrange
    // [状態] - 猶予時間 200 [ms] (拒否期間 2000 [ms]) の N:1 サーバーとセッション (101, 1000.500) を用意する。
    const uint32_t session_id = 101U;
    const cplat_utc_time session_ts = {1000, 500};
    const cplat_timespan duration =
        flow_test_timespan_multiply(ctx.flow_control_config.grace, (uint32_t)POTR_FLOW_UNEXCLUDE_GRACE_MULTIPLIER);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());

    // [Pre-Assert確認_正常系] - 期間内のパケット破棄の INFO 出力がセッションごとに最初の 1 回だけであること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_INFO, nullptr,
                                                   HasSubstr("ignoring packets from disconnected slow peer")))
        .Times(1);

    // Act
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    potr_internal_flow_control_slow_peer_record_locked(&ctx, session_id, &session_ts,
                                                       flow_test_monotonic_from_ms(1000U));

    // [手順] - 時刻 1000 で遅いピアのセッションを記録する。
    int rejected_at_start = potr_internal_flow_control_slow_peer_rejected_locked(&ctx, session_id, &session_ts,
                                                                                 flow_test_monotonic_from_ms(1000U));
    int rejected_before_end = potr_internal_flow_control_slow_peer_rejected_locked(
        &ctx, session_id, &session_ts,
        flow_test_monotonic_subtract_ms(flow_test_monotonic_add_timespan(flow_test_monotonic_from_ms(1000U), duration),
                                        1));

    // [手順] - 記録直後と期間終了 1 [ms] 前に照合する。
    int rejected_at_expiry = potr_internal_flow_control_slow_peer_rejected_locked(
        &ctx, session_id, &session_ts, flow_test_monotonic_add_timespan(flow_test_monotonic_from_ms(1000U), duration));
    size_t count_after_expiry = ctx.flow_slow_rejected_count;

    // [手順] - 猶予時間の 10 倍 (2000 [ms]) 経過後に照合する。
    cplat_local_lock_unlock(ctx.peers_mutex);

    // Assert
    EXPECT_EQ(1, rejected_at_start);   // [確認_正常系] - 記録直後は拒否 (1) されること。
    EXPECT_EQ(1, rejected_before_end); // [確認_正常系] - 期間終了 1 [ms] 前も拒否 (1) されること。
    EXPECT_EQ(0, rejected_at_expiry);  // [確認_正常系] - 期間経過後は受け入れ (0) になること。
    EXPECT_EQ(0U, count_after_expiry); // [確認_正常系] - 期間が過ぎた記録が照合時に消去されること。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 別のセッション (セッション識別子または開始時刻が異なる) は拒否期間内でも受け入れられることの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, slow_peer_reject_allows_different_session_id_or_timestamp)
{
    // Arrange
    // [状態] - 切断したセッション (101, 1000.500) と、識別子または開始時刻が異なるセッションを用意する。
    const uint32_t session_id = 101U;
    const cplat_utc_time session_ts = {1000, 500};
    const cplat_utc_time diff_sec_ts = {1001, 500};
    const cplat_utc_time diff_nsec_ts = {1000, 501};

    // Pre-Assert
    // Act
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());

    // [手順] - 拒否期間内 (時刻 1500) に、別セッション 3 種と元のセッションを照合する。
    potr_internal_flow_control_slow_peer_record_locked(&ctx, session_id, &session_ts,
                                                       flow_test_monotonic_from_ms(1000U));
    int diff_id = potr_internal_flow_control_slow_peer_rejected_locked(&ctx, session_id + 1U, &session_ts,
                                                                       flow_test_monotonic_from_ms(1500U));
    int diff_sec = potr_internal_flow_control_slow_peer_rejected_locked(&ctx, session_id, &diff_sec_ts,
                                                                        flow_test_monotonic_from_ms(1500U));
    int diff_nsec = potr_internal_flow_control_slow_peer_rejected_locked(&ctx, session_id, &diff_nsec_ts,
                                                                         flow_test_monotonic_from_ms(1500U));
    int same_session = potr_internal_flow_control_slow_peer_rejected_locked(&ctx, session_id, &session_ts,
                                                                            flow_test_monotonic_from_ms(1500U));
    cplat_local_lock_unlock(ctx.peers_mutex);

    // Assert
    EXPECT_EQ(0, diff_id);      // [確認_正常系] - セッション識別子が異なる場合は受け入れ (0) になること。
    EXPECT_EQ(0, diff_sec);     // [確認_正常系] - 開始時刻の秒が異なる場合は受け入れ (0) になること。
    EXPECT_EQ(0, diff_nsec);    // [確認_正常系] - 開始時刻のナノ秒が異なる場合は受け入れ (0) になること。
    EXPECT_EQ(1, same_session); // [確認_正常系] - 元のセッション自体は引き続き拒否 (1) されること。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 受け入れ拒否記録の表が満杯の場合に、最も古い記録が上書きされることの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, slow_peer_reject_table_full_overwrites_oldest)
{
    // Arrange
    const cplat_utc_time base_ts = {2000, 0};
    std::vector<potr_internal_peer_context> connected(POTR_FLOW_SLOW_PEER_REJECT_MAX + 2U);

    for (auto &peer : connected)
    {
        peer.active = 1;
        cplat_atomic_store_i32(&peer.health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    }

    ctx.peers = connected.data();
    ctx.max_peers = (int)connected.size();
    ctx.flow_control_config.excluded_receiver_count = POTR_FLOW_SLOW_PEER_REJECT_MAX + 1U;

    // [状態] - 除外上限を物理上限より大きくし、128 件の物理上限による上書きを確認する。
    // [状態] - 拒否期間 (2000 [ms]) 内に POTR_FLOW_SLOW_PEER_REJECT_MAX + 1 件のセッションを記録する条件を用意する。
    // Pre-Assert
    // Act
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());

    for (uint32_t i = 0U; i < POTR_FLOW_SLOW_PEER_REJECT_MAX; i++)
    {
        potr_internal_flow_control_slow_peer_record_locked(&ctx, 1000U + i, &base_ts,
                                                           flow_test_monotonic_from_ms(1000U + i));
    }

    // [手順] - 時刻 1000 から 1 [ms] 刻みで表の上限までセッションを記録する。
    const uint32_t newest_id = 1000U + POTR_FLOW_SLOW_PEER_REJECT_MAX;
    const cplat_monotonic_time check_at = flow_test_monotonic_from_ms(1000U + POTR_FLOW_SLOW_PEER_REJECT_MAX);
    potr_internal_flow_control_slow_peer_record_locked(&ctx, newest_id, &base_ts, check_at);

    // [手順] - 満杯の状態でさらに 1 件記録し、最も古い記録 (1000) を上書きさせる。
    size_t count = ctx.flow_slow_rejected_count;
    int oldest_rejected = potr_internal_flow_control_slow_peer_rejected_locked(&ctx, 1000U, &base_ts, check_at);
    int second_rejected = potr_internal_flow_control_slow_peer_rejected_locked(&ctx, 1001U, &base_ts, check_at);
    int newest_rejected = potr_internal_flow_control_slow_peer_rejected_locked(&ctx, newest_id, &base_ts, check_at);
    cplat_local_lock_unlock(ctx.peers_mutex);

    // Assert
    // [確認_正常系] - 有効な記録数が表の上限のままであること。
    EXPECT_EQ((size_t)POTR_FLOW_SLOW_PEER_REJECT_MAX, count);
    EXPECT_EQ(0, oldest_rejected); // [確認_正常系] - 最も古い記録 (1000) が上書きされて受け入れ (0) になること。
    EXPECT_EQ(1, second_rejected); // [確認_正常系] - 2 番目に古い記録 (1001) は保持されて拒否 (1) されること。
    EXPECT_EQ(1, newest_rejected); // [確認_正常系] - 新しく追加した記録が保持されて拒否 (1) されること。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 期間経過後に受け入れたピアが再び遅い場合に、再び切断対象となり、再度記録されて拒否されることの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, slow_peer_reaccepted_and_slow_again_is_disconnected_and_rerecorded)
{
    // Arrange
    // [状態] - 接続中 2 ピアのうちピア 10 (セッション 555) を止める状態にし、時刻 1000 で妨げを記録する。
    const uint32_t session_id = 555U;
    const cplat_utc_time session_ts = {3000, 123};
    const cplat_timespan duration =
        flow_test_timespan_multiply(ctx.flow_control_config.grace, (uint32_t)POTR_FLOW_UNEXCLUDE_GRACE_MULTIPLIER);
    potr_internal_peer_context *p1 = add_peer(0, 10U);
    add_peer(1, 20U);
    p1->peer_session_id = session_id;
    p1->peer_session_ts = session_ts;
    p1->peer_session_known = 1;
    set_peer_stopping(p1, true);
    potr_internal_flow_control_peer_mark_blocking(&ctx, 10U, now);
    std::vector<potr_peer_id> slow_peers;
    std::vector<cplat_timespan> slow_accum;
    potr_internal_optional_monotonic_time next_check = potr_internal_optional_monotonic_time_none();

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());

    // [Pre-Assert確認_正常系] - 1 回目と 2 回目の拒否期間で、破棄の INFO 出力がそれぞれ 1 回ずつ出ること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_INFO, nullptr,
                                                   HasSubstr("ignoring packets from disconnected slow peer")))
        .Times(2);

    // Act
    // [手順] - 1 回目の切断と記録の後、期間内の拒否と期間経過後の受け入れを確認する。
    now = flow_test_monotonic_from_ms(1200U);
    size_t first_count = collect_slow(slow_peers, slow_accum, &next_check);
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    potr_internal_flow_control_slow_peer_record_locked(&ctx, p1->peer_session_id, &p1->peer_session_ts, now);
    potr_internal_flow_control_peer_clear_blocking(&ctx, p1);
    potr_internal_flow_control_peer_untrack(&ctx, p1);
    p1->active = 0;
    ctx.n_peers--;
    int first_rejected = potr_internal_flow_control_slow_peer_rejected_locked(&ctx, session_id, &session_ts,
                                                                              flow_test_monotonic_from_ms(1500U));
    int after_first_expiry = potr_internal_flow_control_slow_peer_rejected_locked(
        &ctx, session_id, &session_ts, flow_test_monotonic_add_timespan(flow_test_monotonic_from_ms(1200U), duration));
    cplat_local_lock_unlock(ctx.peers_mutex);

    // [手順] - 同じセッションを受け入れ直した後に再び遅くし、再度の切断・記録・期間内拒否・期間経過後受け入れを確認する。
    now = flow_test_monotonic_add_timespan(flow_test_monotonic_from_ms(1200U), duration);
    cplat_local_lock_dispose(p1->send_window_mutex);
    p1->send_window_mutex = nullptr;
    potr_internal_peer_context *p1_reconnected = add_peer(0, 11U);
    p1_reconnected->peer_session_id = session_id;
    p1_reconnected->peer_session_ts = session_ts;
    p1_reconnected->peer_session_known = 1;
    set_peer_stopping(p1_reconnected, true);
    potr_internal_flow_control_peer_mark_blocking(&ctx, 11U, now);
    now = flow_test_monotonic_add_ms(now, 200);
    size_t second_count = collect_slow(slow_peers, slow_accum, &next_check);
    potr_peer_id second_peer = (second_count > 0U) ? slow_peers[0] : POTR_PEER_NA;
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    potr_internal_flow_control_slow_peer_record_locked(&ctx, p1_reconnected->peer_session_id,
                                                       &p1_reconnected->peer_session_ts, now);
    int second_rejected = potr_internal_flow_control_slow_peer_rejected_locked(&ctx, session_id, &session_ts,
                                                                               flow_test_monotonic_add_ms(now, 100));
    int after_second_expiry = potr_internal_flow_control_slow_peer_rejected_locked(
        &ctx, session_id, &session_ts, flow_test_monotonic_add_timespan(now, duration));
    cplat_local_lock_unlock(ctx.peers_mutex);

    // Assert
    EXPECT_EQ(1U, first_count);        // [確認_正常系] - 1 回目の猶予時間到達で切断対象になること。
    EXPECT_EQ(1, first_rejected);      // [確認_正常系] - 1 回目の切断後の拒否期間内は拒否されること。
    EXPECT_EQ(0, after_first_expiry);  // [確認_正常系] - 1 回目の拒否期間経過後は受け入れられること。
    EXPECT_EQ(1U, second_count);       // [確認_正常系] - 再受け入れ後も遅い場合に再び切断対象になること。
    EXPECT_EQ(11U, second_peer);       // [確認_正常系] - 2 回目の切断対象が再接続したピア 11 であること。
    EXPECT_EQ(1, second_rejected);     // [確認_正常系] - 2 回目の切断後の拒否期間内は再び拒否されること。
    EXPECT_EQ(0, after_second_expiry); // [確認_正常系] - 2 回目の拒否期間経過後は再び受け入れられること。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 除外上限 1 件を超える拒否記録を追加すると、最古の記録だけを消すことの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, slow_peer_reject_retains_excluded_limit_1)
{
    // Arrange
    const cplat_utc_time ts = {2000, 0};
    ctx.flow_control_config.excluded_receiver_count = 1U;

    for (int i = 0; i < 2; i++)
    {
        add_peer(i, (potr_peer_id)(i + 1));
    }

    // [状態] - 接続中のピアを 2 台、除外する数の上限を 1 件にする。
    int retained[2] = {};

    // Pre-Assert
    // Act
    // [手順] - 同じ時刻に 2 件を順に記録し、各セッションを照合する。
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());

    for (uint32_t i = 0U; i < 2U; i++)
    {
        potr_internal_flow_control_slow_peer_record_locked(&ctx, i + 1U, &ts, flow_test_monotonic_from_ms(1000U));
    }

    for (uint32_t i = 0U; i < 2U; i++)
    {
        retained[i] =
            potr_internal_flow_control_slow_peer_rejected_locked(&ctx, i + 1U, &ts, flow_test_monotonic_from_ms(1000U));
    }

    cplat_local_lock_unlock(ctx.peers_mutex);

    // Assert
    EXPECT_EQ(1U, ctx.flow_slow_rejected_count); // [確認_正常系] - 保持数が除外上限と一致すること。
    EXPECT_EQ(0, retained[0]);                   // [確認_正常系] - 最初の記録を消すこと。

    for (size_t i = 1U; i < 2U; i++)
    {
        EXPECT_EQ(1, retained[i]); // [確認_正常系 回数=1] - 新しい記録を保持すること。
    }
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 除外上限 3 件を超える拒否記録を追加すると、最古の記録だけを消すことの確認
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, slow_peer_reject_retains_excluded_limit_3)
{
    // Arrange
    const cplat_utc_time ts = {2000, 0};
    ctx.flow_control_config.excluded_receiver_count = 3U;

    for (int i = 0; i < 4; i++)
    {
        add_peer(i, (potr_peer_id)(i + 1));
    }

    // [状態] - 接続中のピアを 4 台、除外する数の上限を 3 件にする。
    int retained[4] = {};

    // Pre-Assert
    // Act
    // [手順] - 同じ時刻に 4 件を順に記録し、各セッションを照合する。
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());

    for (uint32_t i = 0U; i < 4U; i++)
    {
        potr_internal_flow_control_slow_peer_record_locked(&ctx, i + 1U, &ts, flow_test_monotonic_from_ms(1000U));
    }

    for (uint32_t i = 0U; i < 4U; i++)
    {
        retained[i] =
            potr_internal_flow_control_slow_peer_rejected_locked(&ctx, i + 1U, &ts, flow_test_monotonic_from_ms(1000U));
    }

    cplat_local_lock_unlock(ctx.peers_mutex);

    // Assert
    EXPECT_EQ(3U, ctx.flow_slow_rejected_count); // [確認_正常系] - 保持数が除外上限と一致すること。
    EXPECT_EQ(0, retained[0]);                   // [確認_正常系] - 最初の記録を消すこと。

    for (size_t i = 1U; i < 4U; i++)
    {
        EXPECT_EQ(1, retained[i]); // [確認_正常系 回数=3] - 新しい記録を保持すること。
    }
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 理由が通信記録だけの要求で止まっている間は、送出上限に達していても積算を据え置いて切断せず、理由に容量が加わると積算を再開することの確認
// potr-req: id=POTR-TRACE-FUNC-057; uuid=9b22636c-f5eb-410f-b8c6-f6c10b2610b6
TEST_F(potrFlowControlN1SlowPeerTest, trace_only_request_holds_accum_and_never_disconnects)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
    const int limit_reached[2] = {0, 1};

    // [状態] - 接続中 2 ピアで、ピア 10 が送出上限に達していない場合と達している場合の 2 条件を用意する。
    size_t count_held[2] = {};
    size_t count_at_grace_held[2] = {};
    size_t count_released[2] = {};
    int blocking_held[2] = {};
    cplat_timespan accum_before[2] = {};
    cplat_timespan accum_held[2] = {};
    cplat_timespan accum_resumed[2] = {};
    std::vector<potr_peer_id> slow_peers;
    std::vector<cplat_timespan> slow_accum;
    potr_internal_optional_monotonic_time next_check = potr_internal_optional_monotonic_time_none();
    add_peer(1, 20U);

    // Pre-Assert
    // Act
    for (size_t i = 0U; i < 2U; i++)
    {
        const uint64_t base_ms = 1000U + i * 100000U;
        now = flow_test_monotonic_from_ms(base_ms);
        potr_internal_peer_context *p1 = add_peer(0, 10U);

        if (limit_reached[i] != 0)
        {
            p1->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 5U;
            p1->flow_limit_received_at = now;
            p1->send_window.next_seq = 5U;
        }

        request_with_reasons(p1, kCapacity);
        potr_internal_flow_control_peer_mark_blocking(&ctx, 10U, now);
        now = flow_test_monotonic_from_ms(base_ms + 100U);
        (void)collect_slow(slow_peers, slow_accum, &next_check);
        request_with_reasons(p1, kTrace);
        (void)collect_slow(slow_peers, slow_accum, &next_check);
        accum_before[i] = p1->flow_stall_accum;

        // [手順] - 容量の要求で 100 [ms] 積算した後、理由を通信記録だけに変える。
        now = flow_test_monotonic_from_ms(base_ms + 1100U);
        request_with_reasons(p1, kTrace);
        count_held[i] = collect_slow(slow_peers, slow_accum, &next_check);
        accum_held[i] = p1->flow_stall_accum;
        blocking_held[i] = p1->flow_blocking;

        // [手順] - 通信記録だけの要求を 1000 [ms] (猶予時間 200 [ms] の 5 倍) 続ける。
        request_with_reasons(p1, kCapacity | kTrace);
        (void)collect_slow(slow_peers, slow_accum, &next_check);
        now = flow_test_monotonic_from_ms(base_ms + 1199U);
        (void)collect_slow(slow_peers, slow_accum, &next_check);
        accum_resumed[i] = p1->flow_stall_accum;

        // [手順] - 理由に容量を加えて 99 [ms] 続ける。
        now = flow_test_monotonic_from_ms(base_ms + 1200U);
        request_with_reasons(p1, kTrace);
        count_at_grace_held[i] = collect_slow(slow_peers, slow_accum, &next_check);

        // [手順] - 積算が猶予時間に達した時点で、理由を通信記録だけに戻す。
        request_with_reasons(p1, kCapacity);
        count_released[i] = collect_slow(slow_peers, slow_accum, &next_check);

        // [手順] - 同じ時刻に、理由を容量だけに変える。
        release_peer(p1);
    }

    // Assert
    for (size_t i = 0U; i < 2U; i++)
    {
        // [確認_正常系] - 容量の要求の間に 100 [ms] 積算すること。(確認 2 回)
        EXPECT_EQ(100U, flow_test_timespan_to_ms(accum_before[i]));
        EXPECT_EQ(0U, count_held[i]); // [確認_正常系] - 通信記録だけの要求の間は切断対象にならないこと。(確認 2 回)

        // [確認_正常系] - 通信記録だけの要求の間は、積算を加算も減算もしないこと。(確認 2 回)
        EXPECT_EQ(100U, flow_test_timespan_to_ms(accum_held[i]));
        EXPECT_EQ(1, blocking_held[i]); // [確認_正常系] - 妨げの記録を保つこと。(確認 2 回)

        // [確認_正常系] - 理由に容量が加わると、積算を再開すること。(確認 2 回)
        EXPECT_EQ(199U, flow_test_timespan_to_ms(accum_resumed[i]));

        // [確認_正常系] - 積算が猶予時間に達していても、理由が通信記録だけなら切断対象にならないこと。(確認 2 回)
        EXPECT_EQ(0U, count_at_grace_held[i]);
        EXPECT_EQ(1U, count_released[i]); // [確認_正常系] - 理由が容量になると切断対象になること。(確認 2 回)
    }
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 理由が通信記録だけの要求で止まっているピアを「全体が遅い間」の判定の数に含めず、ほかの遅いピアを猶予時間で切断対象にすることの確認
// potr-req: id=POTR-TRACE-FUNC-057; uuid=9b22636c-f5eb-410f-b8c6-f6c10b2610b6
TEST_F(potrFlowControlN1SlowPeerTest, trace_only_peers_are_not_counted_as_all_slow)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
    potr_internal_peer_context *p1 = add_peer(0, 10U);

    // [状態] - 接続中 4 ピア (除外上限 1) で、ピア 10 は容量、ピア 20 と 30 は通信記録だけを理由に止まり、ピア 30 は送出上限にも達している状態にする。
    potr_internal_peer_context *p2 = add_peer(1, 20U);
    potr_internal_peer_context *p3 = add_peer(2, 30U);
    add_peer(3, 40U);
    std::vector<potr_peer_id> slow_peers;
    std::vector<cplat_timespan> slow_accum;
    potr_internal_optional_monotonic_time next_check = potr_internal_optional_monotonic_time_none();
    p3->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 5U;
    p3->flow_limit_received_at = now;
    p3->send_window.next_seq = 5U;
    request_with_reasons(p1, kCapacity);
    request_with_reasons(p2, kTrace);
    request_with_reasons(p3, kTrace);
    potr_internal_flow_control_peer_mark_blocking(&ctx, 10U, now);

    // Pre-Assert
    // Act
    now = flow_test_monotonic_from_ms(1199U);
    size_t count_before = collect_slow(slow_peers, slow_accum, &next_check);
    uint64_t next_before = flow_test_optional_to_ms(next_check);

    // [手順] - 199 [ms] 経過後 (猶予時間 200 [ms] 未満) に収集を呼ぶ。
    now = flow_test_monotonic_from_ms(1200U);

    // [手順] - 200 [ms] 経過後 (猶予時間ちょうど) に収集を呼ぶ。
    size_t count_at_grace = collect_slow(slow_peers, slow_accum, &next_check);

    // Assert
    EXPECT_EQ(0U, count_before);   // [確認_正常系] - 猶予時間未満では切断対象が 0 件であること。
    EXPECT_EQ(1200U, next_before); // [確認_正常系] - 次回確認時刻が猶予時間到達時刻 1200 であること。
    ASSERT_EQ(1U, count_at_grace); // [確認_正常系] - 猶予時間に達した時点で切断対象が 1 件になること。
    EXPECT_EQ(10U, slow_peers[0]); // [確認_正常系] - 切断対象がピア 10 であること。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 理由に容量を含む要求では、通信記録の理由が加わっていても、従来と同じ時間で切断対象になることの確認
// potr-req: id=POTR-TRACE-FUNC-058; uuid=04acb995-fe4b-4be0-9b9d-afc181294cff
TEST_F(potrFlowControlN1SlowPeerTest, request_including_capacity_accumulates_and_disconnects)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
    potr_internal_peer_context *p1 = add_peer(0, 10U);

    // [状態] - 接続中 2 ピアのうちピア 10 が、容量と通信記録の両方を理由に止まり、時刻 1000 で妨げを記録する。
    add_peer(1, 20U);
    std::vector<potr_peer_id> slow_peers;
    std::vector<cplat_timespan> slow_accum;
    potr_internal_optional_monotonic_time next_check = potr_internal_optional_monotonic_time_none();
    request_with_reasons(p1, kCapacity | kTrace);
    potr_internal_flow_control_peer_mark_blocking(&ctx, 10U, now);

    // Pre-Assert
    // Act
    now = flow_test_monotonic_from_ms(1199U);

    // [手順] - 猶予時間 200 [ms] の直前と、ちょうどの時刻に収集を呼ぶ。
    size_t count_before = collect_slow(slow_peers, slow_accum, &next_check);
    now = flow_test_monotonic_from_ms(1200U);
    size_t count_at_grace = collect_slow(slow_peers, slow_accum, &next_check);

    // Assert
    EXPECT_EQ(0U, count_before);   // [確認_正常系] - 猶予時間未満では切断対象が 0 件であること。
    ASSERT_EQ(1U, count_at_grace); // [確認_正常系] - 猶予時間に達した時点で切断対象が 1 件になること。
    EXPECT_EQ(10U, slow_peers[0]); // [確認_正常系] - 切断対象がピア 10 であること。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]

// 一定の周期で止まるピアが、待つ割合が 50% を超えると切断対象になり、50% 以下では切断対象にならないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-029; uuid=1a04327b-6e31-4d63-92d7-1c2b1c73edca
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.SetUp]
TEST_F(potrFlowControlN1SlowPeerTest, stopping_ratio_over_half_disconnects_and_under_half_does_not)
{
    // Arrange
    // [状態] - 止まらないピア 2 個と、100 [ms] のうち 60、50、40 [ms] 止まるピアを順に用意する。猶予時間は 200 [ms]。
    const uint64_t stop_ms[3] = {60U, 50U, 40U};
    size_t disconnect_cycle[3] = {};
    int64_t max_accum_ms[3] = {};
    std::vector<potr_peer_id> slow_peers;
    std::vector<cplat_timespan> slow_accum;
    potr_internal_optional_monotonic_time next_check = potr_internal_optional_monotonic_time_none();
    add_peer(3, 90U);
    add_peer(4, 91U);

    // Pre-Assert
    // Act
    // [手順] - 止まる区間と止まらない区間を最大 200 周期繰り返し、区間の境で切断対象を収集する。
    for (size_t i = 0U; i < 3U; i++)
    {
        const potr_peer_id peer_id = (potr_peer_id)(10U + i);
        potr_internal_peer_context *peer = add_peer(0, peer_id);
        const cplat_monotonic_time base = flow_test_monotonic_from_ms(1000U + (uint64_t)i * 100000U);

        for (size_t cycle = 0U; cycle < 200U && disconnect_cycle[i] == 0U; cycle++)
        {
            now = flow_test_monotonic_add_ms(base, (int64_t)(cycle * 100U));
            set_peer_stopping(peer, true);
            potr_internal_flow_control_peer_mark_blocking(&ctx, peer_id, now);
            size_t collected = collect_slow(slow_peers, slow_accum, &next_check);
            now = flow_test_monotonic_add_ms(base, (int64_t)(cycle * 100U + stop_ms[i]));
            collected += collect_slow(slow_peers, slow_accum, &next_check);
            max_accum_ms[i] = (std::max)(max_accum_ms[i], (int64_t)flow_test_timespan_to_ms(peer->flow_stall_accum));
            set_peer_stopping(peer, false);
            collected += collect_slow(slow_peers, slow_accum, &next_check);
            disconnect_cycle[i] = (collected != 0U) ? cycle + 1U : 0U;
        }

        release_peer(peer);
    }

    // Assert
    // [確認_正常系] - 60% では、1 周期に 20 [ms] ずつ積算が増え、8 周期目の 7 × 20 + 60 = 200 [ms] で切断対象になること。
    EXPECT_EQ(8U, disconnect_cycle[0]);
    EXPECT_EQ(0U, disconnect_cycle[1]); // [確認_正常系] - 50% では、200 周期の間に切断対象にならないこと。
    EXPECT_EQ(0U, disconnect_cycle[2]); // [確認_正常系] - 40% では、200 周期の間に切断対象にならないこと。
    EXPECT_EQ(50, max_accum_ms[1]);     // [確認_正常系] - 50% では、積算が 1 回の停止時間の 50 [ms] を超えないこと。
    EXPECT_EQ(40, max_accum_ms[2]);     // [確認_正常系] - 40% では、積算が 1 回の停止時間の 40 [ms] を超えないこと。
}
// [サブ手順参照 名前=potrFlowControlN1SlowPeerTest.TearDown]
