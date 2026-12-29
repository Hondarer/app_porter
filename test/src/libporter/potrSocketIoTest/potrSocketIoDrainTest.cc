#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{
constexpr cplat_socket conn_socket = static_cast<cplat_socket>(20);

cplat_monotonic_time monotonic_ms(int64_t milliseconds)
{
    return cplat_monotonic_time{milliseconds / 1000, (milliseconds % 1000) * 1000000};
}

int64_t timespan_ms(cplat_timespan value)
{
    return value.tv_sec * 1000 + value.tv_nsec / 1000000;
}
} // namespace

/** 1 経路の TCP の接続を 1 つ持つサービスです。 */
class potrSocketIoDrainFixture : public Test
{
  protected:
    // [サブ手順 名前=potrSocketIoDrainFixture.SetUp]
    void SetUp() override
    {
        std::memset(&ctx, 0, sizeof(ctx));

        for (size_t i = 0U; i < POTR_MAX_PATH; i++)
        {
            ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        }

        ctx.n_path = 1; // [状態] - 世代 7 の接続を持つ、1 経路の TCP のサービスを用意する。
        ctx.tcp_conn_fd[0] = conn_socket;
        ctx.tcp_conn_watch[0] = watch;
        ctx.tcp_conn_cancel[0] = cancel;
        ctx.tcp_conn_generation[0] = 7U;
        ctx.tcp_send_mutex[0] = reinterpret_cast<cplat_local_lock *>(&tokens[2]);
        ctx.tcp_lifecycle_mutex[0] = reinterpret_cast<cplat_local_lock *>(&tokens[3]);
        ctx.global.tcp_close_timeout.control = POTR_TIME_CONTROL_VALUE;

        // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_lock(_, _)).WillByDefault(Return(CPLAT_OK));

        // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());

        // [状態] - cplat_socket_watch_detach() から戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_detach(_)).WillByDefault(Return());

        // [状態] - cplat_socket_close() から戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_close(_)).WillByDefault(Return());

        // [状態] - cplat_socket_wait_cancel_dispose() から戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_wait_cancel_dispose(_)).WillByDefault(Return());
    }
    // [サブ手順終了]

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx;
    int tokens[4] = {};
    cplat_socket_watch *watch = reinterpret_cast<cplat_socket_watch *>(&tokens[0]);
    cplat_socket_wait_cancel *cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&tokens[1]);
};

namespace
{
/** 相手が閉じるまで読む設定と、解放したときの扱いの組です。 */
struct handover_case
{
    const char *name;
    int64_t is_enabled;      /* 設定するか */
    int64_t is_disabled;     /* 設定した後に取り消すか */
    uint64_t generation;     /* 解放する時点の接続の世代 (設定する時点は 7) */
    int64_t expected_handed; /* ソケットを閉じずに引き継ぐか */
};

void PrintTo(const handover_case &, std::ostream *);
void PrintTo(const handover_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", is_enabled: " << p.is_enabled << ", is_disabled: " << p.is_disabled
        << ", generation: " << p.generation << ", expected_handed: " << p.expected_handed;
}
} // namespace

class potrSocketIoHandoverTest : public potrSocketIoDrainFixture, public WithParamInterface<handover_case>
{
};

// 相手が閉じるまで読むように設定した世代の接続だけを、解放の時点で閉じずに引き継ぐことの確認
// [サブ手順参照 名前=potrSocketIoDrainFixture.SetUp 回数=PARAM]
TEST_P(potrSocketIoHandoverTest, release_hands_over_only_marked_generation)
{
    // Arrange
    const handover_case param = GetParam();
    const int expected_closed = (param.expected_handed != 0) ? 0 : 1;

    if (param.is_enabled != 0)
    {
        potr_internal_tcp_conn_set_drain_all(&ctx, 1); // [状態] - param が指定する場合は、公開中の接続を設定する。
    }

    if (param.is_disabled != 0)
    {
        potr_internal_tcp_conn_set_drain_all(&ctx, 0); // [状態] - param が指定する場合は、設定を取り消す。
    }

    ctx.tcp_conn_generation[0] = param.generation; // [状態] - 接続の世代を param.generation にする。

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - 引き継がない場合だけ、cplat_socket_watch_detach() が watch を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_watch_detach(watch)).Times(expected_closed);

    // [Pre-Assert確認_正常系 回数=PARAM] - 引き継がない場合だけ、cplat_socket_close() が 20 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(conn_socket)).Times(expected_closed);

    // [Pre-Assert確認_正常系 回数=PARAM] - cplat_socket_wait_cancel_dispose() が cancel を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_wait_cancel_dispose(cancel)).Times(1);

    // Act
    potr_internal_tcp_conn_release(&ctx, 0, param.generation); // [手順] - 世代 param.generation の接続を解放する。

    // Assert
    // [確認_正常系 回数=PARAM] - 接続の公開が解除されること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.tcp_conn_fd[0]);

    // [確認_正常系 回数=PARAM] - 引き継ぐ場合だけ、登録が tcp_drain_watch[0] に残ること。
    EXPECT_EQ((param.expected_handed != 0) ? watch : nullptr, ctx.tcp_drain_watch[0]);

    if (param.expected_handed != 0)
    {
        // [確認_正常系 回数=1] - 引き継ぐ場合は、ソケットが tcp_drain_fd[0] に残ること。
        EXPECT_EQ(conn_socket, ctx.tcp_drain_fd[0]);
    }
}

INSTANTIATE_TEST_SUITE_P(, potrSocketIoHandoverTest,
                         Values(handover_case{"marked", 1, 0, 7U, 1}, handover_case{"not_marked", 0, 0, 7U, 0},
                                handover_case{"mark_cleared", 1, 1, 7U, 0},
                                handover_case{"newer_generation", 1, 0, 8U, 0}),
                         [](const TestParamInfo<handover_case> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{
/** 読むのを終える理由です。 */
enum class drain_end : int64_t
{
    peer_closes,  /* 相手が閉じる */
    peer_closed,  /* 読み始める前に、データが届き、相手が閉じている。受信の知らせは残っていない */
    recv_fails,   /* 受信が失敗する */
    wait_fails,   /* 受信の待機が失敗する */
    time_passes,  /* 何も届かずに時間が過ぎる */
    own_deadline, /* 待つ間に、自局の閉じる処理が 150 [ms] 後の期限を公開する */
    blocked,      /* 待つ間に、経路を閉塞する */
    fatal_error,  /* 待つ間に、サービスを続けられない異常が起きる */
    clock_fails   /* 時刻を取得できない */
};

/** 読むのを終える理由と、それまでの待機の組です。 */
struct drain_case
{
    const char *name;
    drain_end end;
    int64_t timeout_ms;                  /* tcp_close_timeout [ms] */
    int64_t expected_receives;           /* 受信する回数 */
    std::vector<int64_t> expected_waits; /* 受信の待機に指定する時間 [ms] */
};

void PrintTo(const drain_case &, std::ostream *);
void PrintTo(const drain_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", timeout_ms: " << p.timeout_ms << ", expected_receives: " << p.expected_receives;
}
} // namespace

class potrSocketIoDrainTest : public potrSocketIoDrainFixture, public WithParamInterface<drain_case>
{
  protected:
    /* 受信の待機の代わりに、待機の時間を記録し、param の理由を起こす。 */
    int wait_readable(cplat_timespan timeout)
    {
        waits.push_back(timespan_ms(timeout));

        /* 打ち切りの判定が働かない場合に、テストが終わらなくなるのを防ぐため、10 回で打ち切る。 */
        if (GetParam().end == drain_end::wait_fails || waits.size() >= 10U)
        {
            return CPLAT_ERR_UNKNOWN;
        }

        if (GetParam().end == drain_end::peer_closes)
        {
            return CPLAT_OK;
        }

        if (GetParam().end == drain_end::own_deadline && waits.size() == 1U)
        {
            ctx.tcp_close_deadline_at = monotonic_ms(now_ms + 150);
            cplat_atomic_store_i32(&ctx.tcp_close_deadline_active, 1, CPLAT_MEMORY_ORDER_RELEASE);
        }

        if (GetParam().end == drain_end::blocked)
        {
            blocked_paths = 1U;
        }

        if (GetParam().end == drain_end::fatal_error)
        {
            cplat_atomic_store_i32(&ctx.fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        }

        now_ms += timespan_ms(timeout);

        return CPLAT_ERR_TIMEOUT;
    }

    /*
     * 受信の代わりに、param の理由に合わせた結果を返す。相手が閉じる場合は、データ、WOULD_BLOCK、相手が閉じたことの順、
     * 読み始める前に閉じている場合は、データ、相手が閉じたことの順、ほかの場合は、常に WOULD_BLOCK とする。
     */
    int receive(size_t *received)
    {
        receives++;
        *received = 0U;

        if (GetParam().end == drain_end::recv_fails)
        {
            return CPLAT_ERR_UNKNOWN;
        }

        if (GetParam().end != drain_end::peer_closes && GetParam().end != drain_end::peer_closed)
        {
            return CPLAT_ERR_WOULD_BLOCK;
        }

        if (receives == 1)
        {
            *received = 3U;
        }

        return (GetParam().end == drain_end::peer_closes && receives == 2) ? CPLAT_ERR_WOULD_BLOCK : CPLAT_OK;
    }

    std::vector<int64_t> waits;
    int64_t now_ms = 2000;
    int64_t receives = 0;
    uint32_t blocked_paths = 0U;
    int _pad = 0;
};

// 引き継いだソケットを、読めるデータがない場合だけ待ちながら、相手が閉じるまで読み、期限、閉塞、異常、受信の失敗では待たずに、登録の解除、ソケットを閉じる処理の順に行うことの確認
// [サブ手順参照 名前=potrSocketIoDrainFixture.SetUp 回数=PARAM]
TEST_P(potrSocketIoDrainTest, drain_reads_until_end_and_closes)
{
    // Arrange
    const drain_case param = GetParam();

    // [状態] - tcp_close_timeout を param.timeout_ms にする。
    ctx.global.tcp_close_timeout.value = cplat_timespan{param.timeout_ms / 1000, (param.timeout_ms % 1000) * 1000000};
    ctx.tcp_drain_fd[0] = conn_socket;
    ctx.tcp_drain_watch[0] = watch; // [状態] - 解放した接続のソケット 20 を引き継いでいるものとする。

    // [状態] - cplat_monotonic_time_now() から、now_ms の時刻、または失敗を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = monotonic_ms(now_ms);
                return (param.end == drain_end::clock_fails) ? CPLAT_ERR_UNKNOWN : CPLAT_OK;
            });

    // [状態] - cplat_socket_watch_wait_readable_multi() から、wait_readable() の結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _))
        .WillByDefault([&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan timeout,
                           unsigned char *, cplat_error *) { return wait_readable(timeout); });

    // [状態] - cplat_socket_recv() から、receive() の結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_recv(_, _, _, _, _))
        .WillByDefault([&](cplat_socket, void *, size_t, size_t *received, cplat_error *)
                       { return receive(received); });

    // [状態] - potr_internal_block_service_paths() から blocked_paths を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_block_service_paths(_))
        .WillByDefault([&](const potr_context *) { return blocked_paths; });

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - ロックを取得しないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(_, _)).Times(0);

    {
        InSequence sequence;

        // [Pre-Assert確認_正常系 回数=PARAM] - cplat_socket_watch_detach() が watch を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_detach(watch)).Times(1);

        // [Pre-Assert確認_正常系 回数=PARAM] - 続けて、cplat_socket_close() が 20 を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_cplat, cplat_socket_close(conn_socket)).Times(1);
    }

    // Act
    potr_internal_tcp_conn_drain(&ctx, 0); // [手順] - 経路 0 の引き継いだソケットを読んで閉じる。

    // Assert
    // [確認_正常系 回数=PARAM] - 受信の待機に指定した時間の並びが param.expected_waits であること。
    EXPECT_EQ(param.expected_waits, waits);

    // [確認_正常系 回数=PARAM] - 受信する回数が param.expected_receives であること。
    EXPECT_EQ(param.expected_receives, receives);

    // [確認_正常系 回数=PARAM] - 引き継いだ登録の記録が消えること。
    EXPECT_EQ(nullptr, ctx.tcp_drain_watch[0]);

    // [確認_正常系 回数=PARAM] - 閉じる処理の期限による打ち切りを記録しないこと。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.tcp_close_timed_out, CPLAT_MEMORY_ORDER_ACQUIRE));
}

INSTANTIATE_TEST_SUITE_P(, potrSocketIoDrainTest,
                         Values(drain_case{"peer_closes", drain_end::peer_closes, 5000, 3, {100}},
                                drain_case{"peer_already_closed", drain_end::peer_closed, 5000, 2, {}},
                                drain_case{"recv_fails", drain_end::recv_fails, 5000, 1, {}},
                                drain_case{"wait_fails", drain_end::wait_fails, 5000, 1, {100}},
                                drain_case{"timeout_passes", drain_end::time_passes, 250, 3, {100, 100, 50}},
                                drain_case{"timeout_is_zero", drain_end::time_passes, 0, 0, {}},
                                drain_case{"own_close_deadline", drain_end::own_deadline, 5000, 2, {100, 50}},
                                drain_case{"path_blocked", drain_end::blocked, 5000, 1, {100}},
                                drain_case{"fatal_error", drain_end::fatal_error, 5000, 1, {100}},
                                drain_case{"clock_fails", drain_end::clock_fails, 5000, 0, {}}),
                         [](const TestParamInfo<drain_case> &param_info)
                         { return std::string(param_info.param.name); });

// 引き継いだソケットがない経路では、何も待たず、何も閉じないことの確認
// [サブ手順参照 名前=potrSocketIoDrainFixture.SetUp]
TEST_F(potrSocketIoDrainFixture, drain_without_handed_over_socket_does_nothing)
{
    // Arrange

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_watch_wait_readable_multi() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, _, _, _, _, _)).Times(0);

    // [Pre-Assert確認_正常系] - cplat_socket_watch_detach() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_watch_detach(_)).Times(0);

    // [Pre-Assert確認_正常系] - cplat_socket_close() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_close(_)).Times(0);

    // Act
    potr_internal_tcp_conn_drain(&ctx, 0); // [手順] - 経路 0 を指定して呼び出す。

    // Assert
    EXPECT_EQ(conn_socket, ctx.tcp_conn_fd[0]); // [確認_正常系] - 公開中の接続が変わらないこと。
}
