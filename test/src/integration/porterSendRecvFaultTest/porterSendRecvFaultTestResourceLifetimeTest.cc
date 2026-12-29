#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_tcp_pair.h>
#include <porter_test_tcp_peer.h>
#include <porter_test_trace.h>
#include <cplat/crt/string.h>
#include <cplat/net/socket.h>
#include <cplat/sync/sync.h>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <ostream>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

namespace
{
/* 最初の PING の書き込みを止める段階。 */
enum class ping_hold : size_t
{
    off,       /* 止めない。 */
    requested, /* 次の書き込みを止める。 */
    held       /* 書き込みを止めている。 */
};

/* libporter が cplat で生成した同期資源とスレッドの記録。mutex で保護する。 */
struct resource_probe
{
    std::mutex mutex;
    std::condition_variable changed;
    std::set<const void *> live;      /* 記録中に生成し、まだ破棄していない資源。 */
    size_t tracking = 0U;             /* 生成と破棄を記録しているか (1: 記録中)。 */
    size_t created = 0U;              /* 記録を始めてから生成を求められた回数。 */
    size_t fail_at = 0U;              /* 生成を失敗させる回 (1 始まり)。0 は失敗させない。 */
    size_t unexpected_disposals = 0U; /* 記録にない資源を破棄した回数 (二重の破棄を含む)。 */
    size_t threads_created = 0U;      /* 生成に成功したスレッドの数。 */
    size_t thread_attempts = 0U;      /* watch_threads() の後に、スレッドの生成を求められた回数。 */
    size_t thread_failures = 0U;      /* watch_threads() の後に、スレッドの生成を失敗させた回数。 */
    size_t fail_threads_from = 0U;    /* スレッドの生成を失敗させ始める回 (1 始まり)。0 は失敗させない。 */
    size_t fail_threads_count = 0U;   /* スレッドの生成を続けて失敗させる回数。 */
    ping_hold hold = ping_hold::off;
};

resource_probe s_probe;

/* 生成を失敗させる回なら true を返す。 */
bool count_creation()
{
    std::lock_guard<std::mutex> lock(s_probe.mutex);

    if (s_probe.tracking == 0U)
    {
        return false;
    }

    s_probe.created++;

    return s_probe.created == s_probe.fail_at;
}

/* スレッドの生成の回数を数え直し、from 回目から count 回だけ失敗させる。from が 0 の場合は失敗させない。 */
void watch_threads(size_t from, size_t count)
{
    std::lock_guard<std::mutex> lock(s_probe.mutex);
    s_probe.thread_attempts = 0U;
    s_probe.thread_failures = 0U;
    s_probe.fail_threads_from = from;
    s_probe.fail_threads_count = count;
}

size_t thread_attempts()
{
    std::lock_guard<std::mutex> lock(s_probe.mutex);
    return s_probe.thread_attempts;
}

/* スレッドの生成の失敗が count 回に達するまで待つ。 */
bool wait_for_thread_failures(size_t count)
{
    std::unique_lock<std::mutex> lock(s_probe.mutex);
    return s_probe.changed.wait_for(lock, std::chrono::seconds(10),
                                    [count] { return s_probe.thread_failures >= count; });
}

/* スレッドの生成を失敗させる回なら true を返す。 */
bool count_thread_creation()
{
    std::lock_guard<std::mutex> lock(s_probe.mutex);
    s_probe.thread_attempts++;

    if (s_probe.fail_threads_from == 0U || s_probe.thread_attempts < s_probe.fail_threads_from ||
        s_probe.thread_failures >= s_probe.fail_threads_count)
    {
        return false;
    }

    s_probe.thread_failures++;
    s_probe.changed.notify_all();

    return true;
}

void remember(const void *resource)
{
    std::lock_guard<std::mutex> lock(s_probe.mutex);

    if (s_probe.tracking != 0U)
    {
        s_probe.live.insert(resource);
    }
}

void forget(const void *resource)
{
    std::lock_guard<std::mutex> lock(s_probe.mutex);

    if (s_probe.tracking != 0U && resource != nullptr && s_probe.live.erase(resource) == 0U)
    {
        s_probe.unexpected_disposals++;
    }
}

void start_tracking(size_t fail_at)
{
    std::lock_guard<std::mutex> lock(s_probe.mutex);
    s_probe.live.clear();
    s_probe.created = 0U;
    s_probe.fail_at = fail_at;
    s_probe.unexpected_disposals = 0U;
    s_probe.tracking = 1U;
}

void stop_tracking(size_t *remaining, size_t *unexpected_disposals)
{
    std::lock_guard<std::mutex> lock(s_probe.mutex);
    s_probe.tracking = 0U;
    *remaining = s_probe.live.size();
    *unexpected_disposals = s_probe.unexpected_disposals;
}

void ignore_event(int64_t, potr_peer_id, potr_event, const void *, size_t) {}

/* 同期資源を生成し、記録する。失敗させる回では、実関数を呼ばずに失敗を返す。 */
template <typename Resource> int create_resource(int (*create)(Resource **), Resource **out)
{
    if (count_creation())
    {
        return CPLAT_ERR_UNKNOWN;
    }

    const int ret = create(out);
    if (ret == CPLAT_OK)
    {
        remember(*out);
    }

    return ret;
}

int create_thread(cplat_thread **thread, cplat_thread_fn func, void *arg)
{
    if (count_creation() || count_thread_creation())
    {
        return CPLAT_ERR_UNKNOWN;
    }

    const int ret = delegate_real_cplat_thread_create(thread, func, arg);
    if (ret == CPLAT_OK)
    {
        remember(*thread);
        std::lock_guard<std::mutex> lock(s_probe.mutex);
        s_probe.threads_created++;
        s_probe.changed.notify_all();
    }

    return ret;
}

/* 止める指定がある場合は、書き込みの前で、別のスレッドが生成されるまで待つ。 */
int send_after_hold(cplat_socket_watch *watch, const void *buf, size_t size, size_t *sent_out, cplat_error *detail_out)
{
    {
        std::unique_lock<std::mutex> lock(s_probe.mutex);

        if (s_probe.hold == ping_hold::requested)
        {
            const size_t threads_before = s_probe.threads_created;
            s_probe.hold = ping_hold::held;
            s_probe.changed.notify_all();
            (void)s_probe.changed.wait_for(lock, std::chrono::seconds(10),
                                           [threads_before] { return s_probe.threads_created != threads_before; });
            s_probe.hold = ping_hold::off;
        }
    }

    return delegate_real_cplat_socket_watch_send(watch, buf, size, sent_out, detail_out);
}

// [サブ手順 名前=porterSendRecvFaultTestResourceLifetimeTest.PrepareProbe]
void prepare_probe(NiceMock<Mock_cplat> &mock_cplat)
{
    // [状態] - cplat_local_lock_create() から、指定した回だけ CPLAT_ERR_UNKNOWN を返し、それ以外は実関数の結果を記録して返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_create(_))
        .WillByDefault([](cplat_local_lock **mtx)
                       { return create_resource(delegate_real_cplat_local_lock_create, mtx); });

    // [状態] - cplat_condvar_create() から、cplat_local_lock_create() と同じ規則で結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_create(_))
        .WillByDefault([](cplat_condvar **cv) { return create_resource(delegate_real_cplat_condvar_create, cv); });

    // [状態] - cplat_thread_create() から、指定した回だけ CPLAT_ERR_UNKNOWN を返し、それ以外は実関数の結果を記録して返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _)).WillByDefault(create_thread);

    // [状態] - cplat_local_lock_dispose() が、破棄を記録して実関数を呼び出すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_dispose(_))
        .WillByDefault(
            [](cplat_local_lock *mtx)
            {
                forget(mtx);
                delegate_real_cplat_local_lock_dispose(mtx);
            });

    // [状態] - cplat_condvar_dispose() が、破棄を記録して実関数を呼び出すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_dispose(_))
        .WillByDefault(
            [](cplat_condvar *cv)
            {
                forget(cv);
                delegate_real_cplat_condvar_dispose(cv);
            });

    // [状態] - cplat_thread_join() が、破棄を記録して実関数の結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_join(_, _))
        .WillByDefault(
            [](cplat_thread *thread, cplat_timespan timeout)
            {
                forget(thread);
                return delegate_real_cplat_thread_join(thread, timeout);
            });

    // [状態] - cplat_socket_watch_send() から、指定した書き込みを別のスレッドが生成されるまで止め、実関数の結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_send(_, _, _, _, _)).WillByDefault(send_after_hold);
}
// [サブ手順終了]

struct open_case
{
    const char *name;
    potr_type type;
    potr_role role;
};

void PrintTo(const open_case &, std::ostream *);
void PrintTo(const open_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", role: " << static_cast<int>(p.role);
}

constexpr int64_t lifetime_service_id = 7321;

/* 開く処理が作る資源の数より大きい、試行の回数の上限。 */
constexpr size_t open_attempt_limit = 200U;

potr_global_config make_lifetime_global()
{
    potr_global_config global = {};
    porter_test_init_global_time_settings(global);
    global.window_size = 16U;
    global.max_payload = 1400U;
    global.max_message_size = 65535U;
    global.send_queue_depth = 64U;
    global.udp_health_interval = porter_test_time_setting_ms(1000U);
    global.udp_health_timeout = porter_test_time_setting_ms(10000U);
    global.tcp_health_interval = porter_test_time_setting_ms(1000U);
    global.tcp_health_timeout = porter_test_time_setting_ms(10000U);

    return global;
}

bool is_tcp_case(potr_type type)
{
    return type == POTR_TYPE_TCP || type == POTR_TYPE_TCP_BIDIR;
}

/* 2 経路の宛先 (127.0.0.1 と 127.0.0.2) と送信元を設定する。 */
void set_two_tcp_paths(potr_service_def &service)
{
    cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");
    cplat_strcpy(service.src_addr[1], sizeof(service.src_addr[1]), "127.0.0.1");
    cplat_strcpy(service.dst_addr[1], sizeof(service.dst_addr[1]), "127.0.0.2");
}
} // namespace

class porterSendRecvFaultTestOpenFailureTest : public TestWithParam<open_case>
{
};

// サービスを開く処理が作る同期資源とスレッドのどれの生成に失敗しても、作った資源をすべて 1 回ずつ破棄することの確認
TEST_P(porterSendRecvFaultTestOpenFailureTest, failed_open_releases_every_resource)
{
    // Arrange
    const open_case param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;

    // [サブ手順参照 名前=porterSendRecvFaultTestResourceLifetimeTest.PrepareProbe 回数=PARAM]
    prepare_probe(mock_cplat);
    std::vector<uint16_t> ports;
    potr_member_def members[2] = {};
    potr_global_config global = make_lifetime_global();
    potr_service_def service = {};
    potr_recv_fn callback = ignore_event;
    potr_context *handle = nullptr;
    uint32_t member_id = 0U;

    // [状態] - 待ち受けに使うポートを allocateTestPorts() で 1 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(1U, ports));
    porter_test_init_service_time_settings(service);
    service.service_id = lifetime_service_id;
    service.type = param.type;

    if (param.type == POTR_TYPE_UNICAST_RAW_GROUP)
    {
        members[0].member_id = 1U;
        members[0].addr[0] = "127.0.0.1";
        members[1].member_id = 2U;
        members[1].addr[0] = "127.0.0.2";
        service.port = ports[0];
        service.members = members;
        service.member_count = 2U;
        member_id = 1U;
    }
    else
    {
        service.dst_port = ports[0];
        cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");

        if (param.type != POTR_TYPE_UNICAST_BIDIR_N1)
        {
            cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
        }
    }

    if (is_tcp_case(param.type))
    {
        set_two_tcp_paths(service);
    }

    if (param.role == POTR_ROLE_SENDER && param.type != POTR_TYPE_UNICAST_BIDIR && param.type != POTR_TYPE_TCP_BIDIR)
    {
        callback = nullptr;
    }

    const auto open_service = [&]
    {
        return potr_service_open(&global, &service, param.role, member_id, nullptr, 0U, nullptr, 0U, callback, &handle,
                                 nullptr);
    };

    // [状態] - プロセスで 1 回だけ作る資源を記録に含めないため、同じサービスを 1 回開いて閉じておく。
    // [状態確認] - 1 回目の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, open_service());

    // [状態確認] - 1 回目の potr_service_close() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_close(handle));
    size_t failed_opens = 0U;
    size_t leaked = 0U;
    size_t unexpected_disposals = 0U;
    size_t remaining_after_close = 0U;
    int opened = 0;
    int close_ret = POTR_ERR_UNKNOWN;

    // Pre-Assert

    // Act
    for (size_t fail_at = 1U; fail_at <= open_attempt_limit && opened == 0; ++fail_at)
    {
        size_t remaining = 0U;
        size_t unexpected = 0U;

        start_tracking(fail_at);
        handle = nullptr;

        if (open_service() == POTR_OK) // [手順] - 1 回目、2 回目、… の生成を順に失敗させて、サービスを開く。
        {
            opened = 1;
            close_ret = potr_service_close(handle); // [手順] - 失敗させる回が生成の数を超えて開けたサービスを閉じる。
        }

        stop_tracking(&remaining, &unexpected);
        unexpected_disposals += unexpected;

        if (opened != 0)
        {
            remaining_after_close = remaining;
        }
        else
        {
            failed_opens++;
            leaked += remaining;
        }
    }

    // Assert
    // [確認_正常系 回数=PARAM] - opened が 1 であること。(生成の失敗をすべての箇所で起こしたことの確認)
    EXPECT_EQ(1, opened);
    EXPECT_GT(failed_opens, 0U); // [確認_異常系 回数=PARAM] - failed_opens が 0 より大きいこと。

    // [確認_異常系 回数=PARAM] - leaked が 0 であること。(開く処理の失敗で、破棄していない資源がないことの確認)
    EXPECT_EQ(0U, leaked);

    // [確認_異常系 回数=PARAM] - unexpected_disposals が 0 であること。(二重の破棄がないことの確認)
    EXPECT_EQ(0U, unexpected_disposals);
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系 回数=PARAM] - potr_service_close() の戻り値が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - remaining_after_close が 2 であること。(閉じた後に、公開済みのハンドルを識別する排他と条件変数だけが残ることの確認)
    EXPECT_EQ(2U, remaining_after_close);
}

INSTANTIATE_TEST_SUITE_P(, porterSendRecvFaultTestOpenFailureTest,
                         Values(open_case{"unicast_sender", POTR_TYPE_UNICAST, POTR_ROLE_SENDER},
                                open_case{"unicast_receiver", POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER},
                                open_case{"unicast_raw_sender", POTR_TYPE_UNICAST_RAW, POTR_ROLE_SENDER},
                                open_case{"unicast_raw_receiver", POTR_TYPE_UNICAST_RAW, POTR_ROLE_RECEIVER},
                                open_case{"unicast_bidir_sender", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_SENDER},
                                open_case{"unicast_bidir_receiver", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_RECEIVER},
                                open_case{"unicast_bidir_n1_server", POTR_TYPE_UNICAST_BIDIR_N1, POTR_ROLE_RECEIVER},
                                open_case{"unicast_raw_group_member", POTR_TYPE_UNICAST_RAW_GROUP, POTR_ROLE_MEMBER},
                                open_case{"tcp_sender", POTR_TYPE_TCP, POTR_ROLE_SENDER},
                                open_case{"tcp_receiver", POTR_TYPE_TCP, POTR_ROLE_RECEIVER},
                                open_case{"tcp_bidir_sender", POTR_TYPE_TCP_BIDIR, POTR_ROLE_SENDER},
                                open_case{"tcp_bidir_receiver", POTR_TYPE_TCP_BIDIR, POTR_ROLE_RECEIVER}),
                         [](const TestParamInfo<open_case> &param_info) { return std::string(param_info.param.name); });

class porterSendRecvFaultTestStartOrderTest : public TestWithParam<open_case>
{
};

// 経路 1 が最初の PING を書いている間に、経路 0 がつながってスレッドが起動しても、送信と close が成功することの確認
TEST_P(porterSendRecvFaultTestStartOrderTest, ping_during_other_path_start_keeps_locks_valid)
{
    // Arrange
    const open_case param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;

    // [サブ手順参照 名前=porterSendRecvFaultTestResourceLifetimeTest.PrepareProbe 回数=PARAM]
    prepare_probe(mock_cplat);
    std::vector<uint16_t> ports;
    potr_global_config global = make_lifetime_global();
    potr_service_def service = {};
    potr_recv_fn callback = nullptr;
    potr_context *handle = nullptr;

    // [状態] - 待ち受けに使うポートを allocateTestPorts() で 1 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(1U, ports));
    porter_test_tcp_peer peer(ports[0], lifetime_service_id);
    porter_test_init_service_time_settings(service);
    global.tcp_close_timeout = porter_test_time_setting_ms(10000U);
    service.service_id = lifetime_service_id;
    service.type = param.type;
    service.dst_port = ports[0];
    set_two_tcp_paths(service);

    /* 経路 0 の待ち受けは後から始めるため、それまでの接続の失敗を短い間隔でやり直す。 */
    service.connect_timeout = porter_test_time_setting_ms(200U);
    service.reconnect_interval = porter_test_time_setting_ms(10U);

    if (param.type == POTR_TYPE_TCP_BIDIR)
    {
        callback = ignore_event;
    }

    // [状態] - 相手の待ち受けを、経路 1 だけ始める。
    // [状態確認] - 経路 1 を指定した peer.start_listening() の戻り値が true であること。
    ASSERT_TRUE(peer.start_listening(1));

    {
        std::lock_guard<std::mutex> lock(s_probe.mutex);
        s_probe.hold = ping_hold::requested; // [状態] - 次の書き込みを、別のスレッドが生成されるまで止める。
    }

    // [状態] - 2 経路の送信役を開く。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, param.role, 0U, nullptr, 0U, nullptr, 0U, callback, &handle,
                                         nullptr));
    int send_ret = POTR_ERR_UNKNOWN;
    bool held = false;

    // Pre-Assert

    // Act
    {
        std::unique_lock<std::mutex> lock(s_probe.mutex);
        held = s_probe.changed.wait_for(lock, std::chrono::seconds(10), [] { return s_probe.hold == ping_hold::held; });
    } // [手順] - 経路 1 の最初の PING の書き込みが止まるまで待つ。

    const bool connected = peer.start_listening(0) && peer.accept_connection(0) && peer.accept_connection(1) &&
                           peer.send_unlimited(0) && peer.send_ping(0) &&
                           peer.send_ping(1); // [手順] - 経路 0 の待ち受けを始めて、両方の経路をつなぐ。
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (connected && send_ret != POTR_OK && std::chrono::steady_clock::now() < limit)
    {
        send_ret = potr_service_send(handle, POTR_PEER_NA, "x", 1U, 0, nullptr); // [手順] - 成功するまで送信する。
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    peer.start_reading(0);
    peer.start_reading(1);
    const int close_ret = potr_service_close(handle); // [手順] - 送信役を閉じる。

    // Assert
    // [確認_正常系 回数=PARAM] - held が true であること。(経路 1 の書き込みの途中で経路 0 をつないだことの確認)
    EXPECT_TRUE(held);
    EXPECT_TRUE(connected);        // [確認_正常系 回数=PARAM] - connected が true であること。
    EXPECT_EQ(POTR_OK, send_ret);  // [確認_正常系 回数=PARAM] - potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系 回数=PARAM] - potr_service_close() の戻り値が POTR_OK であること。
}

INSTANTIATE_TEST_SUITE_P(, porterSendRecvFaultTestStartOrderTest,
                         Values(open_case{"tcp", POTR_TYPE_TCP, POTR_ROLE_SENDER},
                                open_case{"tcp_bidir", POTR_TYPE_TCP_BIDIR, POTR_ROLE_SENDER}),
                         [](const TestParamInfo<open_case> &param_info) { return std::string(param_info.param.name); });

struct start_failure_case
{
    const char *name;
    potr_type type;
    int first_path; /* 先につなぐ経路の番号。 */
};

/* 送信役より後に閉じる受信役の、close の戻り値。tcp_bidir の受信役は、送ったデータが届いたことを確かめられない。 */
static int expected_receiver_close_ret(potr_type type)
{
    return type == POTR_TYPE_TCP_BIDIR ? POTR_ERR_DISCONNECTED : POTR_OK;
}

void PrintTo(const start_failure_case &, std::ostream *);
void PrintTo(const start_failure_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", first_path: " << p.first_path;
}

class porterSendRecvFaultTestPathStartFailureTest : public TestWithParam<start_failure_case>
{
};

// 1 つの経路だけをつなぎ、接続の後に作るスレッドのどれの生成に失敗しても、接続をやり直してデータを送れることの確認
TEST_P(porterSendRecvFaultTestPathStartFailureTest, connection_recovers_from_every_thread_failure)
{
    // Arrange
    const start_failure_case param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;

    // [サブ手順参照 名前=porterSendRecvFaultTestResourceLifetimeTest.PrepareProbe 回数=PARAM]
    prepare_probe(mock_cplat);
    std::vector<uint16_t> ports;

    // [状態] - 中継役と受信役の待ち受けに使うポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));

    // [状態] - プロセスで 1 回だけ作る資源を記録に含めないため、受信役と送信役を 1 回開いて閉じておく。
    // [状態確認] - porter_test_tcp_pair の open() の戻り値が true であること。
    ASSERT_TRUE(porter_test_tcp_pair(param.type, ports[0], ports[1]).open());
    size_t threads_per_connection = 0U;
    size_t recovered = 0U;
    size_t succeeded_closes = 0U;
    size_t unexpected_disposals = 0U;
    size_t leaked = 0U;

    // Pre-Assert

    // Act
    for (size_t fail_at = 0U; fail_at <= threads_per_connection; ++fail_at)
    {
        size_t remaining = 0U;
        size_t unexpected = 0U;
        const int64_t expected_connections = (fail_at == 0U) ? 1 : 2;

        start_tracking(0U);

        {
            porter_test_tcp_pair pair(param.type, ports[0], ports[1]);

            // [手順] - 0 回目は失敗させず、以後は接続の後の 1 個目、2 個目、… のスレッドの生成を失敗させて、経路をつなぐ。
            const bool opened = pair.open();
            watch_threads(fail_at, 1U);
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            bool connected = opened && pair.relay().start(param.first_path);
            while (connected && pair.relay().accepted(param.first_path) < expected_connections)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                connected = std::chrono::steady_clock::now() < limit;
            }

            // [手順] - 接続がやり直された後に、メッセージを送って閉じる。
            if (connected && pair.wait_until_deliverable() && pair.exchange(20U))
            {
                recovered++;
            }

            if (pair.close_sender() == POTR_OK && pair.close_receiver() == expected_receiver_close_ret(param.type))
            {
                succeeded_closes++;
            }

            if (fail_at == 0U)
            {
                threads_per_connection = thread_attempts();
            }

            watch_threads(0U, 0U);
        }

        stop_tracking(&remaining, &unexpected);
        unexpected_disposals += unexpected;
        leaked += (remaining > 4U) ? remaining - 4U : 0U;
    }

    // Assert
    // [確認_正常系 回数=PARAM] - threads_per_connection が 4 以上であること。(接続の後のスレッドの生成を数えられたことの確認)
    EXPECT_GE(threads_per_connection, 4U);

    // [確認_正常系 回数=PARAM] - recovered が threads_per_connection + 1 と一致すること。(毎回、全メッセージが届いたことの確認)
    EXPECT_EQ(threads_per_connection + 1U, recovered);

    // [確認_正常系 回数=PARAM] - succeeded_closes が threads_per_connection + 1 と一致すること。(毎回、送信役の close が成功し、受信役の close が種別ごとの期待どおりの値を返したことの確認)
    EXPECT_EQ(threads_per_connection + 1U, succeeded_closes);

    // [確認_正常系 回数=PARAM] - unexpected_disposals が 0 であること。(資源とスレッドを二重に回収していないことの確認)
    EXPECT_EQ(0U, unexpected_disposals);

    // [確認_正常系 回数=PARAM] - leaked が 0 であること。(2 つのハンドルを識別する排他と条件変数のほかに、回収していない資源がないことの確認)
    EXPECT_EQ(0U, leaked);
}

// 先につながった経路で通信している間に、もう一方の経路の起動が失敗し続けても、全メッセージが順に届くことの確認
TEST_P(porterSendRecvFaultTestPathStartFailureTest, other_path_failure_does_not_stop_sending)
{
    // Arrange
    const start_failure_case param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;

    // [サブ手順参照 名前=porterSendRecvFaultTestResourceLifetimeTest.PrepareProbe 回数=PARAM]
    prepare_probe(mock_cplat);
    const int other_path = 1 - param.first_path;
    std::vector<uint16_t> ports;

    // [状態] - 中継役と受信役の待ち受けに使うポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));
    porter_test_tcp_pair pair(param.type, ports[0], ports[1]);

    // [状態] - 2 経路の受信役と送信役を開く。
    // [状態確認] - pair.open() の戻り値が true であること。
    ASSERT_TRUE(pair.open());

    // Pre-Assert

    // Act
    const bool first_delivered = pair.relay().start(param.first_path) && pair.wait_until_deliverable() &&
                                 pair.exchange(20U); // [手順] - 先の経路をつなぎ、メッセージを送る。
    watch_threads(1U, SIZE_MAX);

    // [手順] - スレッドの生成をすべて失敗させて、もう一方の経路を 4 回つなぐ。
    const bool failed = first_delivered && pair.relay().start(other_path) && wait_for_thread_failures(4U);

    // [手順] - 失敗が続いている間に、メッセージを送る。
    const bool delivered_during_failure = failed && pair.exchange(20U);
    watch_threads(0U, 0U);

    // [手順] - 失敗をやめ、もう一方の経路が DATA を運び始めるまで送る。
    const bool delivered_after_recovery = delivered_during_failure && pair.exchange_until_carried(other_path);
    const int sender_close_ret = pair.close_sender();     // [手順] - 送信役を閉じる。
    const int receiver_close_ret = pair.close_receiver(); // [手順] - 受信役を閉じる。

    // Assert
    EXPECT_TRUE(first_delivered); // [確認_正常系 回数=PARAM] - 先の経路だけで、全メッセージが順に届いていること。
    EXPECT_TRUE(failed);          // [確認_正常系 回数=PARAM] - もう一方の経路の起動の失敗を、4 回起こせていること。

    // [確認_正常系 回数=PARAM] - 失敗が続いている間も、全メッセージが順に届いていること。
    EXPECT_TRUE(delivered_during_failure);

    // [確認_正常系 回数=PARAM] - 失敗をやめた後に、もう一方の経路も DATA を運んでいること。
    EXPECT_TRUE(delivered_after_recovery);

    // [確認_正常系 回数=PARAM] - 送信役の potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, sender_close_ret);

    // [確認_正常系 回数=PARAM] - 受信役の potr_service_close() の戻り値が、tcp では POTR_OK、tcp_bidir では POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(expected_receiver_close_ret(param.type), receiver_close_ret);
}

INSTANTIATE_TEST_SUITE_P(, porterSendRecvFaultTestPathStartFailureTest,
                         Values(start_failure_case{"tcp_first", POTR_TYPE_TCP, 0},
                                start_failure_case{"tcp_second", POTR_TYPE_TCP, 1},
                                start_failure_case{"tcp_bidir_first", POTR_TYPE_TCP_BIDIR, 0},
                                start_failure_case{"tcp_bidir_second", POTR_TYPE_TCP_BIDIR, 1}),
                         [](const TestParamInfo<start_failure_case> &param_info)
                         { return std::string(param_info.param.name); });
