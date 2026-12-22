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
#include <porter/thread/potr_connected_threads.h>
#include <porter/thread/potr_health_thread.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <ostream>
#include <string.h>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

struct ConnectedThreadsCallState
{
    int send_start_calls;
    int recv_start_calls;
    int tcp_send_ping_calls;
    int health_start_calls;
    int request_close_calls;
    int join_recv_calls;
    int stop_health_calls;
    int release_conn_calls;
    int set_ping_state_calls;
    int last_set_ping_path;
    int last_set_ping_state;
    int send_start_result;
    int recv_start_result;
    int ping_state_at_recv_start;
    int tcp_send_ping_result;
    int health_start_result;
    uint64_t last_request_close_gen;
    uint64_t last_release_conn_gen;
};

static ConnectedThreadsCallState s_calls;
static std::vector<std::string> s_order;
static std::mutex
    s_ping_mutex; /* 2 つのスレッドから同時に呼ばれる potr_internal_tcp_send_ping_now() の記録を保護する。 */

/* 起動済みの送信スレッドを表すハンドル。中身は参照しない。 */
static int s_send_thread_token;

static cplat_thread *fake_send_thread()
{
    return reinterpret_cast<cplat_thread *>(&s_send_thread_token);
}

static int fake_send_start(potr_context *ctx)
{
    s_calls.send_start_calls++;
    s_order.push_back("send_start");
    if (s_calls.send_start_result == POTR_OK)
    {
        ctx->send_thread = fake_send_thread();
    }
    return s_calls.send_start_result;
}

static int fake_recv_start(potr_context *ctx, int path_idx)
{
    s_calls.recv_start_calls++;
    s_order.push_back("recv_start");
    s_calls.ping_state_at_recv_start =
        (int)cplat_atomic_load_u8(&ctx->path_ping_state[path_idx], CPLAT_MEMORY_ORDER_RELAXED);
    if (s_calls.recv_start_result == POTR_OK)
    {
        cplat_atomic_store_i32(&ctx->running[path_idx], 1, CPLAT_MEMORY_ORDER_RELAXED);
    }
    return s_calls.recv_start_result;
}

int potr_internal_tcp_send_ping_now(potr_context *ctx, int path_idx)
{
    (void)ctx;
    (void)path_idx;
    std::lock_guard<std::mutex> lock(s_ping_mutex);
    s_calls.tcp_send_ping_calls++;
    s_order.push_back("tcp_send_ping");
    return s_calls.tcp_send_ping_result;
}

static int fake_health_start(potr_context *ctx, int path_idx)
{
    (void)ctx;
    (void)path_idx;
    s_calls.health_start_calls++;
    s_order.push_back("health_start");
    return s_calls.health_start_result;
}

static void fake_request_close(potr_context *ctx, int path_idx, uint64_t generation)
{
    s_calls.request_close_calls++;
    s_calls.last_request_close_gen = generation;
    s_order.push_back("request_close");
    cplat_atomic_store_i32(&ctx->running[path_idx], 0, CPLAT_MEMORY_ORDER_RELAXED);
}

static void fake_join_recv(potr_context *ctx, int path_idx)
{
    (void)ctx;
    (void)path_idx;
    s_calls.join_recv_calls++;
    s_order.push_back("join_recv");
}

static void fake_stop_health(potr_context *ctx, int path_idx)
{
    (void)ctx;
    (void)path_idx;
    s_calls.stop_health_calls++;
    s_order.push_back("stop_health");
}

static void fake_release_conn(potr_context *ctx, int path_idx, uint64_t generation)
{
    s_calls.release_conn_calls++;
    s_calls.last_release_conn_gen = generation;
    s_order.push_back("release_conn");
    ctx->tcp_conn_fd[path_idx] = CPLAT_INVALID_SOCKET;
}

static void fake_set_path_ping_state(potr_context *ctx, int path_idx, potr_ping_state next_state)
{
    s_calls.set_ping_state_calls++;
    s_calls.last_set_ping_path = path_idx;
    s_calls.last_set_ping_state = (int)next_state;
    cplat_atomic_store_u8(&ctx->path_ping_state[path_idx], (uint8_t)next_state, CPLAT_MEMORY_ORDER_RELAXED);
}

class potrConnectedThreadsTest : public Test
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;

    // [サブ手順 名前=potrConnectedThreadsTest.SetUp]
    void SetUp() override
    {
        // [状態] - cplat_tracer_writef_at() から、トレースを出力せずに 0 を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).WillByDefault(Return(0));
        memset(&ctx, 0, sizeof(ctx));
        memset(&s_calls, 0, sizeof(s_calls));
        s_order.clear();

        ctx.service.service_id = 42;
        ctx.service.type = POTR_TYPE_TCP_BIDIR;
        ctx.role = POTR_ROLE_SENDER;
        ctx.tcp_conn_fd[0] = 123;
        ctx.tcp_conn_fd[1] = 456;

        s_calls.send_start_result = POTR_OK;
        s_calls.recv_start_result = POTR_OK;
        s_calls.tcp_send_ping_result = POTR_OK;
        s_calls.health_start_result = POTR_OK;

        // [状態] - 送信スレッドの起動の要否を判定する tcp_state_mutex を用意する。
        // [状態確認] - delegate_real_cplat_local_lock_create() の戻り値が CPLAT_OK であること。
        ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.tcp_state_mutex));
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrConnectedThreadsTest.TearDown]
    void TearDown() override
    {
        delegate_real_cplat_local_lock_dispose(ctx.tcp_state_mutex);
    }
    // [サブ手順終了]

    potr_internal_connected_threads_ops make_ops()
    {
        potr_internal_connected_threads_ops ops = {fake_send_start,    fake_recv_start,         fake_health_start,
                                                   fake_request_close, fake_join_recv,          fake_stop_health,
                                                   fake_release_conn,  fake_set_path_ping_state};
        return ops;
    }

    potr_context ctx;
};

// send 開始失敗時に、未起動の recv/health を回収せず対象世代を解放することの確認
// [サブ手順参照 名前=potrConnectedThreadsTest.SetUp]
TEST_F(potrConnectedThreadsTest, send_failure_releases_conn_without_stopping_unstarted_threads)
{
    potr_internal_connected_threads_ops ops = make_ops();
    s_calls.send_start_result = POTR_ERR_OUT_OF_MEMORY;

    int actual_ret = potr_internal_start_connected_threads(&ctx, 0, 11U, &ops);

    // [確認_異常系] - potr_internal_start_connected_threads() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, actual_ret);
    EXPECT_EQ(1, s_calls.send_start_calls);         // [確認_異常系] - s_calls.send_start_calls が 1 であること。
    EXPECT_EQ(0, s_calls.recv_start_calls);         // [確認_異常系] - s_calls.recv_start_calls が 0 であること。
    EXPECT_EQ(1, s_calls.request_close_calls);      // [確認_異常系] - s_calls.request_close_calls が 1 であること。
    EXPECT_EQ(0, s_calls.join_recv_calls);          // [確認_異常系] - s_calls.join_recv_calls が 0 であること。
    EXPECT_EQ(0, s_calls.stop_health_calls);        // [確認_異常系] - s_calls.stop_health_calls が 0 であること。
    EXPECT_EQ(1, s_calls.release_conn_calls);       // [確認_異常系] - s_calls.release_conn_calls が 1 であること。
    EXPECT_EQ(11U, s_calls.last_request_close_gen); // [確認_異常系] - s_calls.last_request_close_gen が 11 であること。
    EXPECT_EQ(11U, s_calls.last_release_conn_gen);  // [確認_異常系] - s_calls.last_release_conn_gen が 11 であること。
    // [確認_異常系] - ctx.tcp_conn_fd[0] が CPLAT_INVALID_SOCKET であること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.tcp_conn_fd[0]);
}
// [サブ手順参照 名前=potrConnectedThreadsTest.TearDown]

// recv 開始失敗時に、対象世代を解放し、この呼び出しで開始した send スレッドは残すことの確認
// [サブ手順参照 名前=potrConnectedThreadsTest.SetUp]
TEST_F(potrConnectedThreadsTest, recv_failure_keeps_send_thread_started_by_this_call)
{
    potr_internal_connected_threads_ops ops = make_ops();
    s_calls.recv_start_result = POTR_ERR_IO;

    int actual_ret = potr_internal_start_connected_threads(&ctx, 0, 12U, &ops);

    // [確認_異常系] - potr_internal_start_connected_threads() の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, actual_ret);
    EXPECT_EQ(1, s_calls.send_start_calls);    // [確認_異常系] - s_calls.send_start_calls が 1 であること。
    EXPECT_EQ(1, s_calls.recv_start_calls);    // [確認_異常系] - s_calls.recv_start_calls が 1 であること。
    EXPECT_EQ(fake_send_thread(),
              ctx.send_thread);                // [確認_異常系] - ctx.send_thread が起動したスレッドのままであること。
    EXPECT_EQ(1, s_calls.request_close_calls); // [確認_異常系] - s_calls.request_close_calls が 1 であること。
    EXPECT_EQ(0, s_calls.join_recv_calls);     // [確認_異常系] - s_calls.join_recv_calls が 0 であること。
    EXPECT_EQ(0, s_calls.stop_health_calls);   // [確認_異常系] - s_calls.stop_health_calls が 0 であること。
    EXPECT_EQ(1, s_calls.release_conn_calls);  // [確認_異常系] - s_calls.release_conn_calls が 1 であること。
    // [確認_異常系] - ctx.tcp_conn_fd[0] が CPLAT_INVALID_SOCKET であること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.tcp_conn_fd[0]);
}
// [サブ手順参照 名前=potrConnectedThreadsTest.TearDown]

// recv 開始失敗時に、既存の send スレッドが残ることの確認
// [サブ手順参照 名前=potrConnectedThreadsTest.SetUp]
TEST_F(potrConnectedThreadsTest, recv_failure_keeps_preexisting_send_thread_running)
{
    potr_internal_connected_threads_ops ops = make_ops();
    ctx.send_thread = fake_send_thread();
    s_calls.recv_start_result = POTR_ERR_IO;

    int actual_ret = potr_internal_start_connected_threads(&ctx, 0, 13U, &ops);

    // [確認_異常系] - potr_internal_start_connected_threads() の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, actual_ret);
    EXPECT_EQ(0, s_calls.send_start_calls);    // [確認_異常系] - s_calls.send_start_calls が 0 であること。
    EXPECT_EQ(1, s_calls.recv_start_calls);    // [確認_異常系] - s_calls.recv_start_calls が 1 であること。
    EXPECT_EQ(1, s_calls.request_close_calls); // [確認_異常系] - s_calls.request_close_calls が 1 であること。
    EXPECT_EQ(1, s_calls.release_conn_calls);  // [確認_異常系] - s_calls.release_conn_calls が 1 であること。
}
// [サブ手順参照 名前=potrConnectedThreadsTest.TearDown]

// bootstrap ping 失敗時に request_close -> join_recv -> release_conn の順で回収し、send スレッドは残すことの確認
// [サブ手順参照 名前=potrConnectedThreadsTest.SetUp]
TEST_F(potrConnectedThreadsTest, bootstrap_ping_failure_rolls_back_in_order)
{
    potr_internal_connected_threads_ops ops = make_ops();
    s_calls.tcp_send_ping_result = POTR_ERR_DISCONNECTED;

    int actual_ret = potr_internal_start_connected_threads(&ctx, 0, 14U, &ops);

    // [確認_異常系] - potr_internal_start_connected_threads() の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret);
    EXPECT_EQ(1, s_calls.request_close_calls); // [確認_異常系] - s_calls.request_close_calls が 1 であること。
    EXPECT_EQ(1, s_calls.join_recv_calls);     // [確認_異常系] - s_calls.join_recv_calls が 1 であること。
    EXPECT_EQ(0, s_calls.stop_health_calls);   // [確認_異常系] - s_calls.stop_health_calls が 0 であること。
    EXPECT_EQ(1, s_calls.release_conn_calls);  // [確認_異常系] - s_calls.release_conn_calls が 1 であること。
    // [確認_異常系] - 起動と巻き戻しの呼び出しの順序が、起動の 3 件、request_close、join_recv、release_conn であること。
    EXPECT_EQ((std::vector<std::string>{"send_start", "recv_start", "tcp_send_ping", "request_close", "join_recv",
                                        "release_conn"}),
              s_order);
    EXPECT_EQ(fake_send_thread(),
              ctx.send_thread); // [確認_異常系] - ctx.send_thread が起動したスレッドのままであること。
    // [確認_異常系] - cplat_atomic_load_i32() の戻り値が 0 であること。(ctx.running[0] が停止状態になったことの確認)
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.running[0], CPLAT_MEMORY_ORDER_RELAXED));
    // [確認_異常系] - ctx.tcp_conn_fd[0] が CPLAT_INVALID_SOCKET であること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.tcp_conn_fd[0]);
}
// [サブ手順参照 名前=potrConnectedThreadsTest.TearDown]

// health スレッド開始失敗時に recv スレッドをロールバックし、新規 send スレッドは残すことの確認
// [サブ手順参照 名前=potrConnectedThreadsTest.SetUp]
TEST_F(potrConnectedThreadsTest, health_failure_rolls_back_recv_and_keeps_new_send_thread)
{
    potr_internal_connected_threads_ops ops = make_ops();
    s_calls.health_start_result = POTR_ERR_OUT_OF_MEMORY;

    int actual_ret = potr_internal_start_connected_threads(&ctx, 0, 15U, &ops);

    // [確認_異常系] - potr_internal_start_connected_threads() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, actual_ret);
    EXPECT_EQ(1, s_calls.send_start_calls);    // [確認_異常系] - s_calls.send_start_calls が 1 であること。
    EXPECT_EQ(1, s_calls.recv_start_calls);    // [確認_異常系] - s_calls.recv_start_calls が 1 であること。
    EXPECT_EQ(1, s_calls.tcp_send_ping_calls); // [確認_異常系] - s_calls.tcp_send_ping_calls が 1 であること。
    EXPECT_EQ(1, s_calls.health_start_calls);  // [確認_異常系] - s_calls.health_start_calls が 1 であること。
    EXPECT_EQ(1, s_calls.request_close_calls); // [確認_異常系] - s_calls.request_close_calls が 1 であること。
    EXPECT_EQ(1, s_calls.join_recv_calls);     // [確認_異常系] - s_calls.join_recv_calls が 1 であること。
    EXPECT_EQ(0, s_calls.stop_health_calls);   // [確認_異常系] - s_calls.stop_health_calls が 0 であること。
    EXPECT_EQ(fake_send_thread(),
              ctx.send_thread);                // [確認_異常系] - ctx.send_thread が起動したスレッドのままであること。
    EXPECT_EQ(1, s_calls.release_conn_calls);  // [確認_異常系] - s_calls.release_conn_calls が 1 であること。
    // [確認_異常系] - ctx.tcp_conn_fd[0] が CPLAT_INVALID_SOCKET であること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.tcp_conn_fd[0]);
}
// [サブ手順参照 名前=potrConnectedThreadsTest.TearDown]

// health スレッド開始失敗時に、既存の send スレッドが残ることの確認
// [サブ手順参照 名前=potrConnectedThreadsTest.SetUp]
TEST_F(potrConnectedThreadsTest, health_failure_keeps_preexisting_send_thread_running)
{
    potr_internal_connected_threads_ops ops = make_ops();
    ctx.send_thread = fake_send_thread();
    s_calls.health_start_result = POTR_ERR_OUT_OF_MEMORY;

    int actual_ret = potr_internal_start_connected_threads(&ctx, 0, 16U, &ops);

    // [確認_異常系] - potr_internal_start_connected_threads() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, actual_ret);
    EXPECT_EQ(0, s_calls.send_start_calls);    // [確認_異常系] - s_calls.send_start_calls が 0 であること。
    EXPECT_EQ(1, s_calls.request_close_calls); // [確認_異常系] - s_calls.request_close_calls が 1 であること。
    EXPECT_EQ(1, s_calls.join_recv_calls);     // [確認_異常系] - s_calls.join_recv_calls が 1 であること。
    EXPECT_EQ(1, s_calls.release_conn_calls);  // [確認_異常系] - s_calls.release_conn_calls が 1 であること。
}
// [サブ手順参照 名前=potrConnectedThreadsTest.TearDown]

// 全段成功時に ping 状態が設定され、ロールバックが発生しないことの確認
// [サブ手順参照 名前=potrConnectedThreadsTest.SetUp]
TEST_F(potrConnectedThreadsTest, success_sets_ping_state_without_rollback)
{
    potr_internal_connected_threads_ops ops = make_ops();

    int actual_ret = potr_internal_start_connected_threads(&ctx, 0, 18U, &ops);

    // [確認_正常系] - potr_internal_start_connected_threads() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
    EXPECT_EQ(1, s_calls.send_start_calls);    // [確認_正常系] - s_calls.send_start_calls が 1 であること。
    EXPECT_EQ(1, s_calls.recv_start_calls);    // [確認_正常系] - s_calls.recv_start_calls が 1 であること。
    EXPECT_EQ(1, s_calls.tcp_send_ping_calls); // [確認_正常系] - s_calls.tcp_send_ping_calls が 1 であること。
    EXPECT_EQ(1, s_calls.health_start_calls);  // [確認_正常系] - s_calls.health_start_calls が 1 であること。
    EXPECT_EQ(0, s_calls.request_close_calls); // [確認_正常系] - s_calls.request_close_calls が 0 であること。
    EXPECT_EQ(0, s_calls.join_recv_calls);     // [確認_正常系] - s_calls.join_recv_calls が 0 であること。
    EXPECT_EQ(0, s_calls.release_conn_calls);  // [確認_正常系] - s_calls.release_conn_calls が 0 であること。
    // [確認_正常系] - s_calls.last_set_ping_state が POTR_PING_STATE_UNDEFINED であること。
    EXPECT_EQ((int)POTR_PING_STATE_UNDEFINED, s_calls.last_set_ping_state);
}
// [サブ手順参照 名前=potrConnectedThreadsTest.TearDown]

// recv スレッド起動前に ping 状態が初期化され、起動後の受信結果を上書きしないことの確認
// [サブ手順参照 名前=potrConnectedThreadsTest.SetUp]
TEST_F(potrConnectedThreadsTest, ping_state_is_reset_before_recv_start)
{
    potr_internal_connected_threads_ops ops = make_ops();
    cplat_atomic_store_u8(&ctx.path_ping_state[1], POTR_PING_STATE_NORMAL, CPLAT_MEMORY_ORDER_RELAXED);
    s_calls.ping_state_at_recv_start = -1;

    int actual_ret = potr_internal_start_connected_threads(&ctx, 1, 19U, &ops);

    // [確認_正常系] - potr_internal_start_connected_threads() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
    EXPECT_EQ(1, s_calls.set_ping_state_calls); // [確認_正常系] - s_calls.set_ping_state_calls が 1 であること。
    // [確認_正常系] - s_calls.ping_state_at_recv_start が POTR_PING_STATE_UNDEFINED であること。
    EXPECT_EQ((int)POTR_PING_STATE_UNDEFINED, s_calls.ping_state_at_recv_start);
}
// [サブ手順参照 名前=potrConnectedThreadsTest.TearDown]

// 中断して終了した send スレッドのハンドルが残っている場合に、起動し直さないことの確認
// [サブ手順参照 名前=potrConnectedThreadsTest.SetUp]
TEST_F(potrConnectedThreadsTest, terminated_send_thread_is_not_restarted)
{
    // Arrange
    potr_internal_connected_threads_ops ops = make_ops();
    ctx.send_thread = fake_send_thread(); // [状態] - 終了待ちの済んでいない send スレッドのハンドルを設定する。
    cplat_atomic_store_i32(&ctx.send_thread_running, 0,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - send スレッドの実行フラグを停止にする。

    // Pre-Assert

    // Act
    int actual_ret =
        potr_internal_start_connected_threads(&ctx, 0, 20U, &ops); // [手順] - 経路 0 のスレッドを起動する。

    // Assert
    // [確認_正常系] - potr_internal_start_connected_threads() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
    EXPECT_EQ(0, s_calls.send_start_calls); // [確認_正常系] - s_calls.send_start_calls が 0 であること。
    EXPECT_EQ(1, s_calls.recv_start_calls); // [確認_正常系] - s_calls.recv_start_calls が 1 であること。
}
// [サブ手順参照 名前=potrConnectedThreadsTest.TearDown]

// DATA を送らない側 (tcp の受信役) では、send スレッドを起動しないことの確認
// [サブ手順参照 名前=potrConnectedThreadsTest.SetUp]
TEST_F(potrConnectedThreadsTest, tcp_receiver_does_not_start_send_thread)
{
    // Arrange
    potr_internal_connected_threads_ops ops = make_ops();
    ctx.service.type = POTR_TYPE_TCP; // [状態] - 通信種別を POTR_TYPE_TCP にする。
    ctx.role = POTR_ROLE_RECEIVER;    // [状態] - 役割を POTR_ROLE_RECEIVER にする。

    // Pre-Assert

    // Act
    int actual_ret =
        potr_internal_start_connected_threads(&ctx, 0, 21U, &ops); // [手順] - 経路 0 のスレッドを起動する。

    // Assert
    // [確認_正常系] - potr_internal_start_connected_threads() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
    EXPECT_EQ(0, s_calls.send_start_calls); // [確認_正常系] - s_calls.send_start_calls が 0 であること。
    EXPECT_EQ(1, s_calls.recv_start_calls); // [確認_正常系] - s_calls.recv_start_calls が 1 であること。
}
// [サブ手順参照 名前=potrConnectedThreadsTest.TearDown]

struct ConnectOrderCase
{
    const char *name;
    potr_type type;
    potr_role role;
    int first_path;
    int second_path;
};

void PrintTo(const ConnectOrderCase &, std::ostream *);
void PrintTo(const ConnectOrderCase &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", role: " << static_cast<int>(p.role)
        << ", first_path: " << p.first_path << ", second_path: " << p.second_path;
}

class potrConnectedThreadsOrderTest : public potrConnectedThreadsTest, public WithParamInterface<ConnectOrderCase>
{
};

// どの経路からつながっても、最初の経路だけが send スレッドを起動することの確認
// [サブ手順参照 名前=potrConnectedThreadsTest.SetUp 回数=PARAM]
TEST_P(potrConnectedThreadsOrderTest, only_first_path_starts_send_thread)
{
    // Arrange
    const ConnectOrderCase param = GetParam();
    potr_internal_connected_threads_ops ops = make_ops();
    ctx.service.type = param.type; // [状態] - 通信種別を param.type にする。
    ctx.role = param.role;         // [状態] - 役割を param.role にする。

    // Pre-Assert

    // Act
    int actual_first = potr_internal_start_connected_threads(&ctx, param.first_path, 31U,
                                                             &ops); // [手順] - 最初の経路のスレッドを起動する。
    int actual_calls_after_first = s_calls.send_start_calls;
    int actual_second = potr_internal_start_connected_threads(&ctx, param.second_path, 32U,
                                                              &ops); // [手順] - 次の経路のスレッドを起動する。

    // Assert
    // [確認_正常系 回数=PARAM] - 最初の経路の potr_internal_start_connected_threads() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_first);
    // [確認_正常系 回数=PARAM] - 最初の経路の起動の後に、send スレッドの起動の回数が 1 であること。
    EXPECT_EQ(1, actual_calls_after_first);
    // [確認_正常系 回数=PARAM] - 次の経路の potr_internal_start_connected_threads() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_second);
    EXPECT_EQ(1,
              s_calls.send_start_calls); // [確認_正常系 回数=PARAM] - s_calls.send_start_calls が 1 のままであること。
    EXPECT_EQ(2, s_calls.recv_start_calls); // [確認_正常系 回数=PARAM] - s_calls.recv_start_calls が 2 であること。
}
// [サブ手順参照 名前=potrConnectedThreadsTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(
    , potrConnectedThreadsOrderTest,
    Values(ConnectOrderCase{"tcp_sender_path0_first", POTR_TYPE_TCP, POTR_ROLE_SENDER, 0, 1},
           ConnectOrderCase{"tcp_sender_path1_first", POTR_TYPE_TCP, POTR_ROLE_SENDER, 1, 0},
           ConnectOrderCase{"tcp_bidir_sender_path1_first", POTR_TYPE_TCP_BIDIR, POTR_ROLE_SENDER, 1, 0},
           ConnectOrderCase{"tcp_bidir_receiver_path1_first", POTR_TYPE_TCP_BIDIR, POTR_ROLE_RECEIVER, 1, 0}),
    [](const TestParamInfo<ConnectOrderCase> &param_info) { return std::string(param_info.param.name); });

/* 2 つの経路の send スレッドの起動を重ねるための制御。mutex で保護する。 */
struct SendStartOverlap
{
    std::mutex mutex;
    std::condition_variable changed;
    int64_t entered = 0;      /* send スレッドの起動の処理に入った回数。 */
    int64_t first_result = 0; /* 1 回目の起動の結果コード。 */
};

static SendStartOverlap s_overlap;

/*
 * 1 回目の起動の処理を、もう一方の経路が起動の処理に入るまで止める。
 * 起動の要否の判定と起動が一度に行われていれば、もう一方の経路は入れないため、一定の時間で先へ進む。
 */
static int overlapping_send_start(potr_context *ctx)
{
    std::unique_lock<std::mutex> lock(s_overlap.mutex);
    const int64_t order = ++s_overlap.entered;

    s_overlap.changed.notify_all();
    if (order == 1)
    {
        (void)s_overlap.changed.wait_for(lock, std::chrono::milliseconds(300), [] { return s_overlap.entered > 1; });
        if (s_overlap.first_result != POTR_OK)
        {
            return static_cast<int>(s_overlap.first_result);
        }
    }
    ctx->send_thread = fake_send_thread();
    return POTR_OK;
}

static int overlapping_path_start(potr_context *, int)
{
    return POTR_OK;
}

static void overlapping_conn_close(potr_context *, int, uint64_t) {}

static void overlapping_thread_stop(potr_context *, int) {}

static void overlapping_set_path_ping_state(potr_context *, int, potr_ping_state) {}

struct OverlapCase
{
    const char *name;
    int first_result;
    int expected_starts;
};

void PrintTo(const OverlapCase &, std::ostream *);
void PrintTo(const OverlapCase &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", first_result: " << p.first_result << ", expected_starts: " << p.expected_starts;
}

class potrConnectedThreadsOverlapTest : public potrConnectedThreadsTest, public WithParamInterface<OverlapCase>
{
};

// 2 つの経路がほぼ同時につながっても send スレッドの起動が重ならず、1 回目が失敗した場合だけ、もう一方の経路が起動することの確認
// [サブ手順参照 名前=potrConnectedThreadsTest.SetUp 回数=PARAM]
TEST_P(potrConnectedThreadsOverlapTest, send_thread_start_is_serialized)
{
    // Arrange
    const OverlapCase param = GetParam();
    const potr_internal_connected_threads_ops ops = {
        overlapping_send_start,  overlapping_path_start,  overlapping_path_start, overlapping_conn_close,
        overlapping_thread_stop, overlapping_thread_stop, overlapping_conn_close, overlapping_set_path_ping_state};
    int actual_first = POTR_ERR_UNKNOWN;
    int actual_second = POTR_ERR_UNKNOWN;
    {
        std::lock_guard<std::mutex> lock(s_overlap.mutex);
        s_overlap.entered = 0;
        s_overlap.first_result = param.first_result; // [状態] - 1 回目の起動の結果を param.first_result にする。
    }

    // Pre-Assert

    // Act
    std::thread first([&] { actual_first = potr_internal_start_connected_threads(&ctx, 1, 41U, &ops); });
    {
        std::unique_lock<std::mutex> lock(s_overlap.mutex);
        (void)s_overlap.changed.wait_for(lock, std::chrono::seconds(10), [] { return s_overlap.entered > 0; });
    } // [手順] - 別のスレッドで経路 1 のスレッドを起動し、send スレッドの起動の処理に入るまで待つ。
    actual_second = potr_internal_start_connected_threads(&ctx, 0, 42U,
                                                          &ops); // [手順] - その間に、経路 0 のスレッドを起動する。
    first.join();

    // Assert
    // [確認_正常系 回数=PARAM] - send スレッドの起動の回数が param.expected_starts であること。
    EXPECT_EQ(param.expected_starts, static_cast<int>(s_overlap.entered));
    // [確認_正常系 回数=PARAM] - 経路 1 の potr_internal_start_connected_threads() の戻り値が param.first_result であること。
    EXPECT_EQ(param.first_result, actual_first);
    // [確認_正常系 回数=PARAM] - 経路 0 の potr_internal_start_connected_threads() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_second);
    EXPECT_EQ(fake_send_thread(), ctx.send_thread); // [確認_正常系 回数=PARAM] - send スレッドが残っていること。
}
// [サブ手順参照 名前=potrConnectedThreadsTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(, potrConnectedThreadsOverlapTest,
                         Values(OverlapCase{"first_start_succeeds", POTR_OK, 1},
                                OverlapCase{"first_start_fails", POTR_ERR_UNKNOWN, 2}),
                         [](const TestParamInfo<OverlapCase> &param_info)
                         { return std::string(param_info.param.name); });
