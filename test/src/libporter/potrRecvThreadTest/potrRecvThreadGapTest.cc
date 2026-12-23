/**
 *******************************************************************************
 *  @file           potrRecvThreadGapTest.cc
 *  @brief          受信スレッドが、欠番を待つ期限を周回ごとに判定し、待つ間だけ受信待ちを短くすることを検証します (AC-10)。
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
#include <functional>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{

/** 1 対 1 と、相手ごとに受信の状態を持つ構成の組です。 */
struct GapLoopParam
{
    const char *name;
    potr_type type;
    int is_multi_peer;
};

void PrintTo(const GapLoopParam &, std::ostream *);
void PrintTo(const GapLoopParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", is_multi_peer: " << p.is_multi_peer;
}

} // namespace

class potrRecvThreadGapTest : public TestWithParam<GapLoopParam>
{
  protected:
    // [サブ手順 名前=potrRecvThreadGapTest.SetUp]
    void SetUp() override
    {
        const GapLoopParam &param = GetParam();
        ctx.service.type = param.type;
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.n_path = 1;
        ctx.is_multi_peer = param.is_multi_peer;
        ctx.peers = &peer;
        ctx.max_peers = 1;
        peer.active = 1;
        gap = (param.is_multi_peer != 0) ? &peer.recv_gap : &ctx.recv_gap;
        ctx.reorder_wait = cplat_timespan{0, 10000000};
        ctx.recv_payload_capacity = 64U;
        // [状態確認] - peers_mutex の delegate_real_cplat_local_lock_create() の戻り値が CPLAT_OK であること。
        ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.peers_mutex));
        // [状態] - 欠番を 10 ミリ秒だけ待つ、param の構成の受信者を用意する。監視の期限は無効とする。
        ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
            .WillByDefault(DoAll(SetArgPointee<0>(nullptr), SaveArg<1>(&entry), Return(CPLAT_OK)));
        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = now;
                    return CPLAT_OK;
                }); // [状態] - cplat_monotonic_time_now() から、テストが進める時刻を返すように既定動作を設定する。
        // [状態] - thread_recv_slot_init_ctx() と thread_recv_slot_init_peer() から、対象の状態を指すビューを返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_slot_init_ctx(_, _))
            .WillByDefault(
                [](thread_recv_slot *slot, potr_context *context)
                {
                    *slot = {};
                    slot->ctx = context;
                });
        // [状態] - thread_recv_slot_init_peer() で、スロットへコンテキストとピアを設定するように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_slot_init_peer(_, _, _))
            .WillByDefault(
                [](thread_recv_slot *slot, potr_context *context, potr_internal_peer_context *target)
                {
                    *slot = {};
                    slot->ctx = context;
                    slot->peer = target;
                });
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrRecvThreadGapTest.TearDown]
    void TearDown() override
    {
        delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrRecvThreadGapTest.runLoop]
    // 受信待ちのたびに on_wait を呼びながら、受信スレッドを同じスレッドで実行する。on_wait が 0 を返すと終える。
    void runLoop(const std::function<int(size_t)> &on_wait)
    {
        // [状態] - 受信待ちから、待つ時間を waits へ残し、受信可能な経路がない成功を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
            .WillByDefault(
                [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan timeout,
                    unsigned char *ready, cplat_error *)
                {
                    ready[0] = 0;
                    waits.push_back(timeout.tv_sec * 1000000000 + timeout.tv_nsec);
                    if (on_wait(waits.size()) == 0)
                    {
                        cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                    }
                    return CPLAT_OK;
                });
        // [状態確認] - potr_internal_comm_recv_thread_start() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx));
        ASSERT_NE(nullptr, entry); // [状態確認] - entry が nullptr 以外であること。
        entry(&ctx);               // [手順] - 受信スレッドを同期実行する。
    }
    // [サブ手順終了]

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    potr_internal_recv_gap *gap = nullptr;
    cplat_thread_fn entry = nullptr;
    cplat_monotonic_time now = {100, 0};
    std::vector<int64_t> waits;
};

// 欠番を待つ間だけ受信待ちを期限までに縮め、受信が続いて待ちが時間切れにならなくても、期限を判定することの確認
// [サブ手順参照 名前=potrRecvThreadGapTest.SetUp]
TEST_P(potrRecvThreadGapTest, waits_until_gap_deadline_only_while_pending)
{
    // Arrange
    int checks = 0;
    // [状態] - thread_recv_window_check_reorder_timeout() から、期限を過ぎていれば待機を解くように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_window_check_reorder_timeout(_))
        .WillByDefault(
            [&](thread_recv_slot *)
            {
                checks += gap->pending;
                if (now.tv_nsec >= gap->deadline.tv_nsec)
                {
                    gap->pending = 0;
                }
            });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrRecvThreadGapTest.runLoop]
    runLoop(
        [&](size_t count)
        {
            if (count == 1U)
            {
                gap->pending = 1;
                gap->deadline = cplat_monotonic_time{100, 10000000};
                now = cplat_monotonic_time{100, 3000000};
            } // [手順] - 1 回目の待ちの間に、期限が 7 ミリ秒後の欠番が見つかったものとする。
            else if (count == 2U)
            {
                now = cplat_monotonic_time{100, 9000000}; // [手順] - 2 回目の待ちの間に、別の受信で 6 ミリ秒だけ進む。
            }
            else if (count == 3U)
            {
                now = cplat_monotonic_time{100, 10000000}; // [手順] - 3 回目の待ちの間に、期限へ達する。
            }
            return (count < 4U) ? 1 : 0;
        });

    // Assert
    // [確認_正常系] - 受信待ちが、欠番のない間は 500 ミリ秒、待つ間は期限までの 7 と 1 ミリ秒、解けた後は 500 ミリ秒であること。
    EXPECT_EQ((std::vector<int64_t>{500000000, 7000000, 1000000, 500000000}), waits);
    // [確認_正常系] - 待つ間の期限の判定が、受信待ちの結果によらず 3 回行われること。
    EXPECT_EQ(3, checks);
}
// [サブ手順参照 名前=potrRecvThreadGapTest.TearDown]

// 期限を過ぎた欠番の判定が、監視の期限の判定より先に行われることの確認
// [サブ手順参照 名前=potrRecvThreadGapTest.SetUp]
TEST_P(potrRecvThreadGapTest, checks_gap_before_health_timeout)
{
    // Arrange
    std::vector<std::string> calls;
    gap->pending = 1; // [状態] - 欠番を待っている状態にする。
    // [状態] - 欠番の期限の判定で、"gap" を calls へ残すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_window_check_reorder_timeout(_))
        .WillByDefault([&](thread_recv_slot *) { calls.emplace_back("gap"); });
    // [状態] - サービスの監視の判定で、"health" を calls へ残すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_health_check_service(_))
        .WillByDefault([&](thread_recv_slot *) { calls.emplace_back("health"); });
    // [状態] - ピアの監視の判定で、"health" を calls へ残すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_health_check_peers(_))
        .WillByDefault([&](potr_context *) { calls.emplace_back("health"); });

    // Pre-Assert

    // Act
    runLoop([](size_t) { return 0; }); // [サブ手順参照 名前=potrRecvThreadGapTest.runLoop]

    // Assert
    // [確認_正常系] - 欠番の判定、監視の判定の順に、1 回ずつ呼び出されること。
    EXPECT_EQ((std::vector<std::string>{"gap", "health"}), calls);
}
// [サブ手順参照 名前=potrRecvThreadGapTest.TearDown]

// 待たない設定では、期限の判定を行わないことの確認
// [サブ手順参照 名前=potrRecvThreadGapTest.SetUp]
TEST_P(potrRecvThreadGapTest, does_not_check_without_wait)
{
    // Arrange
    ctx.reorder_wait = cplat_timespan{0, 0}; // [状態] - 欠番を待つ時間を 0 にする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - thread_recv_window_check_reorder_timeout() が呼び出されないこと。
    EXPECT_CALL(mock_porter, thread_recv_window_check_reorder_timeout(_)).Times(0);

    // Act
    runLoop([](size_t) { return 0; }); // [サブ手順参照 名前=potrRecvThreadGapTest.runLoop]

    // Assert
    EXPECT_EQ((std::vector<int64_t>{500000000}), waits); // [確認_正常系] - 受信待ちが 500 ミリ秒であること。
}
// [サブ手順参照 名前=potrRecvThreadGapTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Types, potrRecvThreadGapTest,
                         Values(GapLoopParam{"unicast_raw", POTR_TYPE_UNICAST_RAW, 0},
                                GapLoopParam{"unicast", POTR_TYPE_UNICAST, 0},
                                GapLoopParam{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1},
                                GapLoopParam{"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP, 1}),
                         [](const TestParamInfo<GapLoopParam> &param_info)
                         { return std::string(param_info.param.name); });
