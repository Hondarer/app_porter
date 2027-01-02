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

    /* 欠番の期限を待つ状態にする。RAW では欠番を待つ期限、再送を行う種別では再送を求める時刻を deadline とする。 */
    void start_wait(cplat_monotonic_time deadline)
    {
        if (is_raw_type(ctx.service.type) != 0)
        {
            gap->pending = 1;
            gap->deadline = deadline;
        }
        else
        {
            gap->request_phase = POTR_INTERNAL_REQUEST_PHASE_WAITING;
            gap->request_at = deadline;
            ctx.may_await_resend = 1;
        }
    }

    void end_wait()
    {
        gap->pending = 0;
        gap->request_phase = POTR_INTERNAL_REQUEST_PHASE_IDLE;
    }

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

    static constexpr int64_t kMs = 1000000;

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
                checks += potr_internal_recv_gap_has_deadline(gap);
                if (now.tv_nsec >= 10 * kMs)
                {
                    end_wait();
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
                start_wait(cplat_monotonic_time{100, 10 * kMs});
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
    start_wait(now); // [状態] - 欠番を待っている状態にする。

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

// 待っている欠番がなければ、受信待ちを縮めず、相手ごとに状態を持つ構成と RAW では期限の判定も行わないことの確認
// [サブ手順参照 名前=potrRecvThreadGapTest.SetUp]
TEST_P(potrRecvThreadGapTest, does_not_check_without_wait)
{
    // Arrange
    ctx.reorder_wait = cplat_timespan{0, 0}; // [状態] - 欠番を待つ時間を 0 にする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - thread_recv_window_check_reorder_timeout() が、相手ごとに状態を持つ構成と RAW では呼び出されず、再送を行う 1 対 1 では 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_window_check_reorder_timeout(_))
        .Times((GetParam().is_multi_peer != 0 || is_raw_type(ctx.service.type) != 0) ? 0 : 1);

    // Act
    runLoop([](size_t) { return 0; }); // [サブ手順参照 名前=potrRecvThreadGapTest.runLoop]

    // Assert
    EXPECT_EQ((std::vector<int64_t>{500000000}), waits); // [確認_正常系] - 受信待ちが 500 ミリ秒であること。
}
// [サブ手順参照 名前=potrRecvThreadGapTest.TearDown]

// 監視の期限の後に、届いているパケットを読み終えるのを待つ間だけ、受信待ちで待たないことの確認
// potr-req: id=POTR-HEALTH-FUNC-018; uuid=0b53c082-2a0f-48f7-94e6-8897ea09e3ef
TEST_P(potrRecvThreadGapTest, does_not_wait_while_reading_packets_after_health_timeout)
{
    // Arrange
    // [サブ手順参照 名前=potrRecvThreadGapTest.SetUp 回数=PARAM]
    int checks = 0;
    const auto check = [&]
    {
        checks++;
        ctx.is_awaiting_health_backlog = (checks == 2 || checks == 3) ? 1 : 0;
    };

    // [状態] - thread_recv_health_check_service() が、2 回目と 3 回目だけ、読み終えるのを待つ状態にするように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_health_check_service(_)).WillByDefault([&](thread_recv_slot *) { check(); });

    // [状態] - thread_recv_health_check_peers() にも、同じ既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_health_check_peers(_)).WillByDefault([&](potr_context *) { check(); });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrRecvThreadGapTest.runLoop 回数=PARAM]
    runLoop([](size_t count) { return (count < 4U) ? 1 : 0; });

    // Assert
    // [確認_正常系 回数=PARAM] - 受信待ちが、500、0、0、500 ミリ秒の順であること。
    EXPECT_EQ((std::vector<int64_t>{500000000, 0, 0, 500000000}), waits);
}
// [サブ手順参照 名前=potrRecvThreadGapTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(Types, potrRecvThreadGapTest,
                         Values(GapLoopParam{"unicast_raw", POTR_TYPE_UNICAST_RAW, 0},
                                GapLoopParam{"unicast", POTR_TYPE_UNICAST, 0},
                                GapLoopParam{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1},
                                GapLoopParam{"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP, 1}),
                         [](const TestParamInfo<GapLoopParam> &param_info)
                         { return std::string(param_info.param.name); });

/** 再送をする種別で、欠番を待つ時間を 0 とし、再送を待つ期限の扱いを確かめる土台です。 */
class potrRecvThreadResendWaitTest : public potrRecvThreadGapTest
{
};

// 欠番を待つ時間が 0 でも、再送を待つ間は、求め直す時刻、期限、期限の後の順に受信待ちを縮め、周回ごとに判定することの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(potrRecvThreadResendWaitTest, waits_until_retry_and_deadline_only_while_waiting)
{
    // Arrange
    // [サブ手順参照 名前=potrRecvThreadGapTest.SetUp 回数=PARAM]
    ctx.reorder_wait = cplat_timespan{0, 0}; // [状態] - 欠番を待つ時間を 0 とする。
    int checks = 0;

    // [状態] - thread_recv_window_check_resend_timeout() から、再送を待つ間に呼び出された回数を数え、4 回目で待つ状態を終えて 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_window_check_resend_timeout(_))
        .WillByDefault(
            [&](thread_recv_slot *)
            {
                checks += gap->resend_wait.is_waiting;
                if (checks < 4 || gap->resend_wait.is_waiting == 0)
                {
                    return 0;
                }
                gap->resend_wait.is_waiting = 0;
                gap->request_phase = POTR_INTERNAL_REQUEST_PHASE_IDLE;
                return 1;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - thread_recv_wake_udp_interrupt_ping() が、変化ありを指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_wake_udp_interrupt_ping(&ctx, 1)).Times(1);

    // Act
    // [サブ手順参照 名前=potrRecvThreadGapTest.runLoop 回数=PARAM]
    runLoop(
        [&](size_t count)
        {
            if (count == 1U)
            {
                gap->resend_wait.is_waiting = 1;
                ctx.may_await_resend = 1;
                gap->request_phase = POTR_INTERNAL_REQUEST_PHASE_REQUESTED;
                gap->request_retry_at = cplat_monotonic_time{100, 100000000};
                gap->resend_wait.deadline = cplat_monotonic_time{100, 150000000};
            } // [手順] - 1 回目の待ちの間に、100 ミリ秒後に求め直し、150 ミリ秒後を期限とする再送の待ちが始まったものとする。
            else if (count == 2U)
            {
                // [手順] - 2 回目の待ちの間に、求め直す時刻へ達し、次に求め直す時刻が期限より後になったものとする。
                now = cplat_monotonic_time{100, 100000000};
                gap->request_retry_at = cplat_monotonic_time{100, 200000000};
            }
            else if (count == 3U)
            {
                now = cplat_monotonic_time{100, 160000000}; // [手順] - 3 回目の待ちの間に、期限を過ぎる。
            }
            return (count < 5U) ? 1 : 0;
        });

    // Assert
    // [確認_正常系 回数=PARAM] - 受信待ちが、500、100、50、0、500 ミリ秒の順であること。
    EXPECT_EQ((std::vector<int64_t>{500000000, 100000000, 50000000, 0, 500000000}), waits);
    EXPECT_EQ(4, checks); // [確認_正常系 回数=PARAM] - 再送を待つ間の判定が 4 回であること。
}

// ソケットから読んだ量を記録し、ソケットが空になった時点で、期限の時点で届いていた分を読み終えたものとすることの確認
// potr-req: id=POTR-DELIVERY-FUNC-048; uuid=e18fa287-858a-4a8c-bb0d-5c178bdc8c4e
TEST_P(potrRecvThreadResendWaitTest, records_read_position_and_empty_socket)
{
    // Arrange
    // [サブ手順参照 名前=potrRecvThreadGapTest.SetUp 回数=PARAM]
    int wait_result = CPLAT_OK;
    int read_result = CPLAT_OK;
    unsigned char is_ready = 1U;
    std::vector<uint64_t> positions; /* 周回の終わりごとの、読み終えた位置 */
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(7);
    ctx.recv_backlog_end[0] = 1000U; // [状態] - 期限の時点で届いていた分を読み終える位置を、1000 バイトとする。

    // [状態] - cplat_socket_recvfrom() から、read_result と、解釈できない 100 バイトの受信を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_recvfrom(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket, void *, size_t, cplat_ipv4_endpoint *, size_t *size, cplat_error *)
            {
                *size = (read_result == CPLAT_OK) ? 100U : 0U;
                return read_result;
            });

    // [状態] - 受信待ちのたびに、直前の周回までに読み終えた位置を残し、次の周回の結果を決めるように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                positions.push_back(ctx.recv_backlog_read[0]);
                switch (positions.size())
                {
                case 2U:
                    is_ready = 0U; // [手順] - 2 回目の周回では、受信可能な経路がないものとする。
                    break;
                case 3U:
                    ctx.recv_backlog_end[0] = 2000U;
                    is_ready = 1U;
                    read_result = CPLAT_ERR_WOULD_BLOCK; // [手順] - 3 回目の周回では、読むデータがないものとする。
                    break;
                case 4U:
                    ctx.recv_backlog_end[0] = 3000U;
                    wait_result = CPLAT_ERR_TIMEOUT; // [手順] - 4 回目の周回では、受信待ちが時間切れになるものとする。
                    break;
                case 5U:
                    cplat_atomic_store_i32(&ctx.running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                    break;
                default:
                    break; // [手順] - 1 回目の周回では、100 バイトを受信する。
                }
                ready[0] = is_ready;
                return wait_result;
            });

    // Pre-Assert

    // Act
    // [手順] - 受信スレッドを起動し、同じスレッドで 5 周だけ実行する。
    // [状態確認] - potr_internal_comm_recv_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_comm_recv_thread_start(&ctx));
    ASSERT_NE(nullptr, entry); // [状態確認] - entry が nullptr 以外であること。
    entry(&ctx);

    // Assert
    // [確認_正常系 回数=PARAM] - 読み終えた位置が、受信で 100 進み、空の間は 1000、2000、3000 まで進むこと。
    EXPECT_EQ((std::vector<uint64_t>{0U, 100U, 1000U, 2000U, 3000U}), positions);
}

INSTANTIATE_TEST_SUITE_P(Types, potrRecvThreadResendWaitTest,
                         Values(GapLoopParam{"unicast", POTR_TYPE_UNICAST, 0},
                                GapLoopParam{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1}),
                         [](const TestParamInfo<GapLoopParam> &param_info)
                         { return std::string(param_info.param.name); });
