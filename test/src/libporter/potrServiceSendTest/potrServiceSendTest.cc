#include <cplat/base/macro.h>
#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/porter_spec.h>
#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/infra/potr_send_queue.h>

#if defined(PLATFORM_LINUX)
    #include <pthread.h>
#elif defined(PLATFORM_WINDOWS)
    #include <cplat/base/windows_sdk.h>
#endif /* PLATFORM_ */
#include <string.h>

#include <atomic>
#include <ostream>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

class potrServiceSendTest : public Test
{
  protected:
    // [サブ手順 名前=potrServiceSendTest.SetUp]
    void SetUp() override
    {
        memset(&ctx, 0, sizeof(ctx));
        // [状態確認] - potr_internal_handle_prepare() が成功すること。
        ASSERT_EQ(POTR_OK, potr_internal_handle_prepare(&ctx));
        handle = potr_internal_handle_public(&ctx);
        memset(peers, 0, sizeof(peers));

        ctx.service.service_id = 42;
        ctx.global.max_payload = 1400;
        ctx.global.max_message_size = 4096;
        cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);
        ctx.max_peers = (int)(CPLAT_COUNTOF(peers));
        ctx.peers = peers;

        // [状態確認] - potr_internal_send_queue_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_init(&ctx.send_queue, 8, 1400));
        cplat_local_lock_create(&ctx.peers_mutex);
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrServiceSendTest.TearDown]
    void TearDown() override
    {
        potr_internal_handle_discard(&ctx);
        cplat_local_lock_dispose(ctx.peers_mutex);
        potr_internal_send_queue_dispose(&ctx.send_queue);
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrServiceSendTest.popQueuedElem]
    potr_internal_payload_elem popQueuedElem()
    {
        potr_internal_payload_elem elem = {};
        // [状態確認] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&ctx.send_queue, &elem));
        return elem;
    }
    // [サブ手順終了]

    potr_context *handle = nullptr;
    potr_context ctx;
    potr_internal_peer_context peers[2];
};

// 終了処理中の送信が中止コードで拒否されることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, close_requested_returns_canceled)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "closing"; // [状態] - 送信ペイロードを "closing" とする。
    cplat_atomic_store_i32(&ctx.close_requested, 1,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - サービスの終了処理中とする。

    // Pre-Assert

    // Act
    int actual_ret =
        potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0,
                          nullptr); // [手順] - 終了処理中のサービスを指定して potr_service_send() を呼び出す。

    // Assert
    // [確認_異常系] - 終了処理中の potr_service_send() の戻り値が POTR_ERR_CANCELED であること。
    EXPECT_EQ(POTR_ERR_CANCELED, actual_ret);
    // [確認_異常系] - ctx.send_queue.count が 0U であること。(終了処理中の送信がキューに積まれないことの確認)
    EXPECT_EQ(0U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// N:1 モードで POTR_PEER_NA を指定すると引数不正になることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_peer_na_returns_invalid_argument)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "n1-invalid-peer"; // [状態] - 送信ペイロードを "n1-invalid-peer" とする。
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1; // [状態] - N:1 モードとする。

    // Pre-Assert

    // Act
    int actual_ret =
        potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0,
                          nullptr); // [手順] - peer_id に POTR_PEER_NA を指定して potr_service_send() を呼び出す。

    // Assert
    // [確認_異常系] - POTR_PEER_NA を指定した potr_service_send() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, actual_ret);
    // [確認_異常系] - ctx.send_queue.count が 0U であること。(引数不正のためキューに積まれないことの確認)
    EXPECT_EQ(0U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// N:1 モードで自サービスのコールバック内から送信を受け付けることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_call_from_own_callback_is_accepted)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "n1-in-callback"; // [状態] - 送信ペイロードを "n1-in-callback" とする。
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1; // [状態] - N:1 モードとする。
    peers[0].active = 1;
    peers[0].peer_id = 10;
    cplat_atomic_store_i32(&peers[0].health_alive, 1,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 接続済みの peer 10 を用意する。
    ON_CALL(mock_porter, potr_internal_in_own_callback(&ctx))
        .WillByDefault(Return(1)); // [状態] - 自サービスのコールバック内からの呼び出しとする。

    // [状態] - 接続済みピアを検索できるようにする。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 10U)).WillByDefault(Return(&peers[0]));

    // Pre-Assert

    // Act
    int actual_ret =
        potr_service_send(handle, 10U, payload, strlen(payload), 0,
                          nullptr); // [手順] - 接続済みの peer 10 を指定して potr_service_send() を呼び出す。

    // Assert
    // [確認_正常系] - コールバック内からの potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
    // [確認_正常系] - ctx.send_queue.count が 1U であること。(コールバック内からの送信がキューに積まれることの確認)
    EXPECT_EQ(1U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// N:1 以外では自サービスのコールバック内からでも送信できることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, non_n1_call_from_own_callback_is_accepted)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "reply-in-callback"; // [状態] - 送信ペイロードを "reply-in-callback" とする。
    ctx.service.type = POTR_TYPE_UNICAST;       // [状態] - 片方向 unicast とする。
    ON_CALL(mock_porter, potr_internal_in_own_callback(&ctx))
        .WillByDefault(Return(1)); // [状態] - 自サービスのコールバック内からの呼び出しとする。

    // Pre-Assert

    // Act
    int actual_ret =
        potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0,
                          nullptr); // [手順] - 片方向 unicast のサービスを指定して potr_service_send() を呼び出す。

    // Assert
    // [確認_正常系] - N:1 以外のコールバック内からの potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
    EXPECT_EQ(1U, ctx.send_queue.count); // [確認_正常系] - ctx.send_queue.count が 1U であること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// N:1 モードで存在しないピアを指定すると未検出コードになることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_unknown_peer_returns_not_found)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "n1-missing-peer"; // [状態] - 送信ペイロードを "n1-missing-peer" とする。
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1; // [状態] - N:1 モードとし、ピア テーブルは空のままとする。

    // Pre-Assert

    // Act
    int actual_ret = potr_service_send(handle, 123U, payload, strlen(payload), 0,
                                       nullptr); // [手順] - 未登録のピア ID を指定して potr_service_send() を呼び出す。

    // Assert
    // [確認_異常系] - 未登録の peer を指定した potr_service_send() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, actual_ret);
    // [確認_異常系] - ctx.send_queue.count が 0U であること。(未登録の peer への送信がキューに積まれないことの確認)
    EXPECT_EQ(0U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// TCP は物理パスが active でも論理接続前の送信が拒否されることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, tcp_requires_logical_connected_even_with_active_path)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "tcp-before-connected"; // [状態] - 送信ペイロードを "tcp-before-connected" とする。

    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(
        &ctx.health_alive, 0,
        CPLAT_MEMORY_ORDER_RELAXED); // [状態] - TCP_BIDIR で物理パスは active、論理接続 (health_alive) は未成立とする。

    // Pre-Assert

    // Act
    int actual_ret =
        potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0,
                          nullptr); // [手順] - 論理接続が未成立のサービスを指定して potr_service_send() を呼び出す。

    // Assert
    // [確認_異常系] - 論理接続前の TCP に対する potr_service_send() の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret);
    // [確認_異常系] - ctx.send_queue.count が 0U であること。(論理接続前の送信がキューに積まれないことの確認)
    EXPECT_EQ(0U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// N:1 の全 peer 送信で接続済み peer が 1 件もない場合に切断エラーとなることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, peer_all_returns_disconnected_when_no_connected_peers)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "n1-broadcast"; // [状態] - 送信ペイロードを "n1-broadcast" とする。

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 10;
    cplat_atomic_store_i32(
        &peers[0].health_alive, 0,
        CPLAT_MEMORY_ORDER_RELAXED); // [状態] - active だが未接続 (health_alive=0) の peer を 1 件だけ用意する。

    // Pre-Assert

    // Act
    int actual_ret =
        potr_service_send(handle, POTR_PEER_ALL, payload, strlen(payload), 0,
                          nullptr); // [手順] - peer_id に POTR_PEER_ALL を指定して potr_service_send() を呼び出す。

    // Assert
    // [確認_異常系] - 接続済み peer がない場合の potr_service_send() の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret);
    // [確認_異常系] - ctx.send_queue.count が 0U であること。(接続済み peer がないためキューに積まれないことの確認)
    EXPECT_EQ(0U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// N:1 の全 peer 送信が接続済み peer だけへ送信されることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, peer_all_sends_only_to_connected_peers)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "n1-connected-peer"; // [状態] - 送信ペイロードを "n1-connected-peer" とする。

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 10;
    cplat_atomic_store_i32(&peers[0].health_alive, 1,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 接続済み (health_alive=1) の peer 10 を用意する。
    peers[1].active = 1;
    peers[1].peer_id = 11;
    cplat_atomic_store_i32(&peers[1].health_alive, 0,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 未接続の peer 11 を用意する。

    // Pre-Assert

    // Act
    int actual_ret =
        potr_service_send(handle, POTR_PEER_ALL, payload, strlen(payload), 0,
                          nullptr); // [手順] - peer_id に POTR_PEER_ALL を指定して potr_service_send() を呼び出す。

    // Assert
    // [確認_正常系] - 接続済み peer がある場合の potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
    // [確認_正常系] - ctx.send_queue.count が 1U であること。(接続済み peer への送信だけが 1 件キューに積まれたことの確認)
    EXPECT_EQ(1U, ctx.send_queue.count);

    // Act_2
    // [サブ手順参照 名前=potrServiceSendTest.popQueuedElem]
    potr_internal_payload_elem elem = popQueuedElem();

    // Assert_2
    // [確認_正常系] - elem.peer_id が 10 と一致すること。(接続済みの peer 10 だけが宛先であることの確認)
    EXPECT_EQ((potr_peer_id)10, elem.peer_id);
    // [確認_正常系] - elem.payload_size が payload に対する strlen() の戻り値と一致すること。
    EXPECT_EQ(strlen(payload), (size_t)elem.payload_size);
    // [確認_正常系] - memcmp() の戻り値が 0 であること。(キューに積んだ内容が送信ペイロードと一致することの確認)
    EXPECT_EQ(0, memcmp(elem.payload, payload, strlen(payload)));
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// TCP のブロッキング送信で、送信スレッドが送信失敗として完了させた場合に失敗を返すことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, tcp_blocking_send_returns_recorded_send_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "tcp-send-failure"; // [状態] - 送信ペイロードを "tcp-send-failure" とする。
    potr_internal_payload_elem elem = {};
    int actual_ret = POTR_OK;

    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(
        &ctx.health_alive, 1,
        CPLAT_MEMORY_ORDER_RELAXED); // [状態] - TCP_BIDIR で物理パスと論理接続が成立しているものとする。

    // Pre-Assert

    // Act
    std::thread sender(
        [&]()
        {
            actual_ret = potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);
        }); // [手順] - 別スレッドで POTR_SEND_BLOCKING を指定して potr_service_send() を呼び出す。
    while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信スレッドの代わりに、登録された 1 件を取り出す。
    potr_internal_send_queue_complete_failed(
        &ctx.send_queue,
        POTR_ERR_DISCONNECTED); // [手順] - 取り出した 1 件を送信失敗として完了させる。
    sender.join();

    // Assert
    // [確認_異常系] - ブロッキング送信の potr_service_send() の戻り値が、記録した POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 片方向 unicast は接続状態がなくても送信できることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, unicast_sender_path_still_sends_without_connected_state)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "one-way-still-sendable"; // [状態] - 送信ペイロードを "one-way-still-sendable" とする。

    ctx.service.type = POTR_TYPE_UNICAST;
    cplat_atomic_store_i32(
        &ctx.health_alive, 0,
        CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 片方向 unicast で接続状態 (health_alive) は未成立とする。

    // Pre-Assert

    // Act
    int actual_ret =
        potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0,
                          nullptr); // [手順] - 片方向 unicast のサービスを指定して potr_service_send() を呼び出す。

    // Assert
    // [確認_正常系] - 接続状態がない片方向 unicast に対する potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
    // [確認_正常系] - ctx.send_queue.count が 1U であること。(接続状態がなくても送信が 1 件キューに積まれたことの確認)
    EXPECT_EQ(1U, ctx.send_queue.count);

    // Act_2
    // [サブ手順参照 名前=potrServiceSendTest.popQueuedElem]
    potr_internal_payload_elem elem = popQueuedElem();

    // Assert_2
    EXPECT_EQ(POTR_PEER_NA, elem.peer_id); // [確認_正常系] - elem.peer_id が POTR_PEER_NA であること。
    // [確認_正常系] - elem.payload_size が payload に対する strlen() の戻り値と一致すること。
    EXPECT_EQ(strlen(payload), (size_t)elem.payload_size);
    // [確認_正常系] - memcmp() の戻り値が 0 であること。(キューに積んだ内容が送信ペイロードと一致することの確認)
    EXPECT_EQ(0, memcmp(elem.payload, payload, strlen(payload)));
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 片方向 UDP の判定が type 1〜6 だけで真になることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, only_type_1_to_6_are_oneway_udp)
{
    // Arrange

    // Pre-Assert

    // Act
    // [手順] - 各 type を指定して is_oneway_udp_type() を呼び出す。
    int oneway_unicast_raw = is_oneway_udp_type(POTR_TYPE_UNICAST_RAW);
    int oneway_multicast_raw = is_oneway_udp_type(POTR_TYPE_MULTICAST_RAW);
    int oneway_broadcast_raw = is_oneway_udp_type(POTR_TYPE_BROADCAST_RAW);
    int oneway_unicast = is_oneway_udp_type(POTR_TYPE_UNICAST);
    int oneway_multicast = is_oneway_udp_type(POTR_TYPE_MULTICAST);
    int oneway_broadcast = is_oneway_udp_type(POTR_TYPE_BROADCAST);
    int oneway_unicast_bidir = is_oneway_udp_type(POTR_TYPE_UNICAST_BIDIR);
    int oneway_unicast_bidir_n1 = is_oneway_udp_type(POTR_TYPE_UNICAST_BIDIR_N1);
    int oneway_tcp = is_oneway_udp_type(POTR_TYPE_TCP);
    int oneway_tcp_bidir = is_oneway_udp_type(POTR_TYPE_TCP_BIDIR);

    // Assert
    // 片方向 UDP 系の type 1〜6 が is_oneway_udp_type で真と判定されること。
    // [確認_正常系] - POTR_TYPE_UNICAST_RAW に対する is_oneway_udp_type() の戻り値が true であること。
    EXPECT_TRUE(oneway_unicast_raw);
    // [確認_正常系] - POTR_TYPE_MULTICAST_RAW に対する is_oneway_udp_type() の戻り値が true であること。
    EXPECT_TRUE(oneway_multicast_raw);
    // [確認_正常系] - POTR_TYPE_BROADCAST_RAW に対する is_oneway_udp_type() の戻り値が true であること。
    EXPECT_TRUE(oneway_broadcast_raw);
    // [確認_正常系] - POTR_TYPE_UNICAST に対する is_oneway_udp_type() の戻り値が true であること。
    EXPECT_TRUE(oneway_unicast);
    // [確認_正常系] - POTR_TYPE_MULTICAST に対する is_oneway_udp_type() の戻り値が true であること。
    EXPECT_TRUE(oneway_multicast);
    // [確認_正常系] - POTR_TYPE_BROADCAST に対する is_oneway_udp_type() の戻り値が true であること。
    EXPECT_TRUE(oneway_broadcast);

    // 双方向系と TCP 系が is_oneway_udp_type で偽と判定されること。
    // [確認_正常系] - POTR_TYPE_UNICAST_BIDIR に対する is_oneway_udp_type() の戻り値が false であること。
    EXPECT_FALSE(oneway_unicast_bidir);
    // [確認_正常系] - POTR_TYPE_UNICAST_BIDIR_N1 に対する is_oneway_udp_type() の戻り値が false であること。
    EXPECT_FALSE(oneway_unicast_bidir_n1);
    // [確認_正常系] - POTR_TYPE_TCP に対する is_oneway_udp_type() の戻り値が false であること。
    EXPECT_FALSE(oneway_tcp);
    // [確認_正常系] - POTR_TYPE_TCP_BIDIR に対する is_oneway_udp_type() の戻り値が false であること。
    EXPECT_FALSE(oneway_tcp_bidir);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 接続直後の immediate health ping が type 1〜6 (片方向 UDP 系) だけで無効になることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, immediate_health_ping_is_disabled_only_for_type_1_to_6)
{
    // Arrange

    // Pre-Assert

    // Act
    // [手順] - 各 type を指定して type_uses_immediate_health_ping() を呼び出す。
    int immediate_unicast_raw = type_uses_immediate_health_ping(POTR_TYPE_UNICAST_RAW);
    int immediate_multicast_raw = type_uses_immediate_health_ping(POTR_TYPE_MULTICAST_RAW);
    int immediate_broadcast_raw = type_uses_immediate_health_ping(POTR_TYPE_BROADCAST_RAW);
    int immediate_unicast = type_uses_immediate_health_ping(POTR_TYPE_UNICAST);
    int immediate_multicast = type_uses_immediate_health_ping(POTR_TYPE_MULTICAST);
    int immediate_broadcast = type_uses_immediate_health_ping(POTR_TYPE_BROADCAST);
    int immediate_unicast_bidir = type_uses_immediate_health_ping(POTR_TYPE_UNICAST_BIDIR);
    int immediate_unicast_bidir_n1 = type_uses_immediate_health_ping(POTR_TYPE_UNICAST_BIDIR_N1);
    int immediate_tcp = type_uses_immediate_health_ping(POTR_TYPE_TCP);
    int immediate_tcp_bidir = type_uses_immediate_health_ping(POTR_TYPE_TCP_BIDIR);

    // Assert
    // 片方向 UDP 系の type 1〜6 が type_uses_immediate_health_ping で偽と判定されること。
    // [確認_正常系] - POTR_TYPE_UNICAST_RAW に対する type_uses_immediate_health_ping() の戻り値が false であること。
    EXPECT_FALSE(immediate_unicast_raw);
    // [確認_正常系] - POTR_TYPE_MULTICAST_RAW に対する type_uses_immediate_health_ping() の戻り値が false であること。
    EXPECT_FALSE(immediate_multicast_raw);
    // [確認_正常系] - POTR_TYPE_BROADCAST_RAW に対する type_uses_immediate_health_ping() の戻り値が false であること。
    EXPECT_FALSE(immediate_broadcast_raw);
    // [確認_正常系] - POTR_TYPE_UNICAST に対する type_uses_immediate_health_ping() の戻り値が false であること。
    EXPECT_FALSE(immediate_unicast);
    // [確認_正常系] - POTR_TYPE_MULTICAST に対する type_uses_immediate_health_ping() の戻り値が false であること。
    EXPECT_FALSE(immediate_multicast);
    // [確認_正常系] - POTR_TYPE_BROADCAST に対する type_uses_immediate_health_ping() の戻り値が false であること。
    EXPECT_FALSE(immediate_broadcast);

    // 双方向系と TCP 系が type_uses_immediate_health_ping で真と判定されること。
    // [確認_正常系] - POTR_TYPE_UNICAST_BIDIR に対する type_uses_immediate_health_ping() の戻り値が true であること。
    EXPECT_TRUE(immediate_unicast_bidir);
    // [確認_正常系] - POTR_TYPE_UNICAST_BIDIR_N1 に対する type_uses_immediate_health_ping() の戻り値が true であること。
    EXPECT_TRUE(immediate_unicast_bidir_n1);
    // [確認_正常系] - POTR_TYPE_TCP に対する type_uses_immediate_health_ping() の戻り値が true であること。
    EXPECT_TRUE(immediate_tcp);
    // [確認_正常系] - POTR_TYPE_TCP_BIDIR に対する type_uses_immediate_health_ping() の戻り値が true であること。
    EXPECT_TRUE(immediate_tcp_bidir);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 片方向の受信専用サービスからの送信を拒否することの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, receive_only_service_rejects_send)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_UNICAST;
    char data = 'r';
    // Pre-Assert
    // Act
    // [手順] - 受信専用ハンドルから送信する。
    int actual_ret = potr_service_send(handle, POTR_PEER_NA, &data, sizeof(data), 0, nullptr);
    // Assert
    EXPECT_EQ(POTR_ERR_UNSUPPORTED, actual_ret); // [確認_異常系] - 送信キューを使う前に未対応の操作を拒否すること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 境界サイズ (max_message_size) の非圧縮性データを COMPRESS 指定で送っても非圧縮へフォールバックし送信できることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, incompressible_boundary_message_falls_back_to_uncompressed)
{
    // Arrange
    // [状態] - compress_buf_size を max_message_size に一致させ、圧縮で小さくならない境界長 256 バイトの入力を用意する。
    NiceMock<Mock_cplat> mock_log;
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.global.max_message_size = 256;
    ctx.compress_buf_size = ctx.global.max_message_size;
    std::vector<uint8_t> data(ctx.global.max_message_size);
    uint32_t state = 0x12345678U;
    for (size_t i = 0; i < data.size(); i++)
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        data[i] = static_cast<uint8_t>(state & 0xFFU);
    }

    // Pre-Assert

    // Act
    // [手順] - POTR_SEND_COMPRESS 指定で送信し、送信キューへ積まれたエレメントを取り出す。
    int actual_ret = potr_service_send(handle, POTR_PEER_NA, data.data(), data.size(), POTR_SEND_COMPRESS, nullptr);
    potr_internal_payload_elem queued = popQueuedElem();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 圧縮先容量超過でも非圧縮フォールバックで送信成功すること。
    // [確認_正常系] - キューへ積まれたエレメントに POTR_FLAG_COMPRESSED が付かないこと。
    EXPECT_EQ(0U, static_cast<unsigned>(queued.flags & POTR_FLAG_COMPRESSED));
    // [確認_正常系] - キューへ積まれた長さが元のデータ長と一致すること。
    EXPECT_EQ(data.size(), static_cast<size_t>(queued.payload_size));
    // [確認_正常系] - キューへ積まれたデータが元の非圧縮データと一致すること。
    EXPECT_EQ(0, memcmp(queued.payload, data.data(), data.size()));
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// CPLAT_ERR_BUFFER_TOO_SMALL 以外の圧縮失敗では従来通り POTR_ERR_UNKNOWN を返しキューへ積まないことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, other_compress_error_returns_unknown_without_enqueue)
{
    // Arrange
    // [状態] - 圧縮時に CPLAT_ERR_UNKNOWN を返す条件を用意する。
    NiceMock<Mock_cplat> mock_cplat;
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.global.max_message_size = 256;
    ctx.compress_buf_size = ctx.global.max_message_size;
    std::vector<uint8_t> data(64, 0x5AU);
    potr_internal_payload_elem queued = {};

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_compress() が 1 回呼ばれること。
    // [Pre-Assert手順] - CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_compress(_, _, _, _)).Times(1).WillOnce(Return(CPLAT_ERR_UNKNOWN));

    // Act
    // [手順] - 圧縮エラー発生時の送信結果と送信キュー状態を確認する。
    int actual_ret = potr_service_send(handle, POTR_PEER_NA, data.data(), data.size(), POTR_SEND_COMPRESS, nullptr);
    int pop_ret = potr_internal_send_queue_try_pop(&ctx.send_queue, &queued);

    // Assert
    // [確認_異常系] - BUFFER_TOO_SMALL 以外の圧縮失敗は POTR_ERR_UNKNOWN を返すこと。
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual_ret);
    EXPECT_EQ(POTR_ERR_EMPTY, pop_ret); // [確認_異常系] - 送信キューにデータが積まれないこと。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 待ち合わせを指定しない送信が、送信キューに空きがない場合に待たずに容量不足を返すことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, nonblocking_send_returns_full_when_queue_has_no_space)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "queue-full"; // [状態] - 送信ペイロードを "queue-full" とする。
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_UNICAST;
    for (int i = 0; i < 8; i++)
    {
        // [状態確認] - 容量 8 の送信キューを満杯にする送信 (8 回) の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0, nullptr));
    }

    // Pre-Assert

    // Act
    int actual_ret = potr_service_send(
        handle, POTR_PEER_NA, payload, strlen(payload), 0,
        nullptr); // [手順] - 送信キューが満杯の状態で、待ち合わせを指定せずに potr_service_send() を呼び出す。

    // Assert
    // [確認_異常系] - 満杯時の potr_service_send() の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(POTR_ERR_FULL, actual_ret);
    // [確認_異常系] - ctx.send_queue.count が 8U のままであること。(受け付けなかったメッセージが登録されないことの確認)
    EXPECT_EQ(8U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 待ち合わせを指定しない送信が、全断片分の空きがない場合に断片を 1 つも登録しないことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, nonblocking_send_does_not_queue_part_of_fragmented_message)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "filler";         // [状態] - 空きを減らすための送信ペイロードを "filler" とする。
    std::vector<uint8_t> large(3000, 0x5AU); // [状態] - 3 断片になる 3000 バイトのメッセージを用意する。
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_UNICAST;
    for (int i = 0; i < 6; i++)
    {
        // [状態確認] - 容量 8 の送信キューの空きを 2 にする送信 (6 回) の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0, nullptr));
    }

    // Pre-Assert

    // Act
    int actual_ret = potr_service_send(
        handle, POTR_PEER_NA, large.data(), large.size(), 0,
        nullptr); // [手順] - 空きが 2 の状態で、3 断片になるメッセージを待ち合わせを指定せずに送信する。

    // Assert
    // [確認_異常系] - 空きが断片数に満たない場合の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(POTR_ERR_FULL, actual_ret);
    // [確認_異常系] - ctx.send_queue.count が 6U のままであること。(一部の断片だけが登録されないことの確認)
    EXPECT_EQ(6U, ctx.send_queue.count);

    // Act_2
    potr_internal_payload_elem elem = {};
    // [状態確認] - potr_internal_send_queue_try_pop() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&ctx.send_queue, &elem));
    potr_internal_send_queue_complete(&ctx.send_queue); // [手順] - 1 件を取り出して完了させ、空きを 3 にする。
    int actual_ret_2 =
        potr_service_send(handle, POTR_PEER_NA, large.data(), large.size(), 0,
                          nullptr); // [手順] - 空きが 3 の状態で、同じメッセージを待ち合わせを指定せずに送信する。

    // Assert_2
    EXPECT_EQ(POTR_OK, actual_ret_2); // [確認_正常系] - 全断片分の空きがある場合の戻り値が POTR_OK であること。
    // [確認_正常系] - ctx.send_queue.count が 8U であること。(3 断片がすべて登録されたことの確認)
    EXPECT_EQ(8U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 自局の上限が max_payload より小さい場合に、断片の長さと必要な空きの数を、自局の上限で決めることの確認
// potr-req: id=POTR-MESSAGE-FUNC-012; uuid=5d6763fb-df42-4e43-8ff3-bba3095805a1
TEST_F(potrServiceSendTest, fragments_are_sized_by_own_limit)
{
    // Arrange
    // [サブ手順参照 名前=potrServiceSendTest.SetUp]
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    std::vector<uint8_t> message(3000, 0x5AU);
    std::vector<int> actual_sizes;
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.service.encrypt_enabled = 1;
    // [状態] - 暗号化ありで、max_payload が 1,400、MTU から求めた上限が 500 の送信者を用意する。
    cplat_atomic_store_u32(&ctx.mtu_payload_limit, 500U, CPLAT_MEMORY_ORDER_RELEASE);

    // Pre-Assert

    // Act
    const int actual_ret =
        potr_service_send(handle, POTR_PEER_NA, message.data(), message.size(), 0,
                          nullptr); // [手順] - 3,000 バイトのメッセージを、待ち合わせを指定せずに送信する。
    while (ctx.send_queue.count > 0U)
    {
        // [サブ手順参照 名前=potrServiceSendTest.popQueuedElem]
        actual_sizes.push_back(popQueuedElem().payload_size); // [手順] - 登録された断片を、すべて取り出す。
    }

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 送信の戻り値が POTR_OK であること。
    // [確認_正常系] - 断片の長さが、500 からエレメントのヘッダーの 6 と認証タグの 16 を引いた 478 と、余りの 132 であること。
    EXPECT_EQ((std::vector<int>{478, 478, 478, 478, 478, 478, 132}), actual_sizes);

    // Act_2
    std::vector<uint8_t> large(4096, 0x5AU);
    const int actual_ret_2 = potr_service_send(
        handle, POTR_PEER_NA, large.data(), large.size(), 0,
        nullptr); // [手順] - 9 断片になる 4,096 バイトのメッセージを、容量 8 の送信キューへ、待ち合わせを指定せずに送信する。

    // Assert_2
    EXPECT_EQ(POTR_ERR_FULL,
              actual_ret_2); // [確認_異常系] - 空きが断片の数に満たないため、戻り値が POTR_ERR_FULL であること。
    // [確認_異常系] - 断片を 1 つも登録しないこと。
    EXPECT_EQ(0U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 待ち合わせを指定しない全 peer 宛の送信が、全 peer 分の空きがない場合にどの peer 宛も登録しないことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, nonblocking_peer_all_queues_no_peer_when_space_is_short)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "n1-all"; // [状態] - 送信ペイロードを "n1-all" とする。

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 10;
    cplat_atomic_store_i32(&peers[0].health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    peers[1].active = 1;
    peers[1].peer_id = 11;
    cplat_atomic_store_i32(&peers[1].health_alive, 1,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 接続済みの peer 10 と peer 11 を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_peer_find_by_id() が 10 を指定して任意の回数呼び出されること。
    // [Pre-Assert手順] - potr_internal_peer_find_by_id() から &peers[0] を返す。(peer 10 を検索できるようにする)
    EXPECT_CALL(mock_peer_table, potr_internal_peer_find_by_id(_, 10)).WillRepeatedly(Return(&peers[0]));

    // Arrange_2
    for (int i = 0; i < 7; i++)
    {
        // [状態確認] - 容量 8 の送信キューの空きを 1 にする送信 (7 回) の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_send(handle, 10, payload, strlen(payload), 0, nullptr));
    }

    // Pre-Assert_2

    // Act_2
    int actual_ret = potr_service_send(
        handle, POTR_PEER_ALL, payload, strlen(payload), 0,
        nullptr); // [手順] - 空きが 1 の状態で、2 つの peer 宛になる POTR_PEER_ALL の送信を待ち合わせを指定せずに呼び出す。

    // Assert
    // [確認_異常系] - 全 peer 分の空きがない場合の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(POTR_ERR_FULL, actual_ret);
    // [確認_異常系] - ctx.send_queue.count が 7U のままであること。(どの peer 宛も登録されないことの確認)
    EXPECT_EQ(7U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 待ち合わせを指定した送信が、送信キューに空きがない場合に空きを待って登録することの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, blocking_send_waits_for_space_when_queue_is_full)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "wait-space"; // [状態] - 送信ペイロードを "wait-space" とする。
    potr_internal_payload_elem elem = {};
    int actual_ret = POTR_ERR_UNKNOWN;
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_UNICAST;
    for (int i = 0; i < 8; i++)
    {
        // [状態確認] - 容量 8 の送信キューを満杯にする送信 (8 回) の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0, nullptr));
    }

    // Pre-Assert

    // Act
    std::thread sender(
        [&]()
        {
            actual_ret = potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);
        }); // [手順] - 別スレッドで POTR_SEND_BLOCKING を指定して potr_service_send() を呼び出す。
    // [手順] - 送信スレッドの代わりに、登録済みの 8 件と、空きを待って登録された 1 件を取り出して完了させる。
    for (int i = 0; i < 9; i++)
    {
        while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        potr_internal_send_queue_complete(&ctx.send_queue);
    }
    sender.join();

    // Assert
    // [確認_正常系] - 満杯時に待ち合わせを指定した potr_service_send() の戻り値が POTR_OK であること。(容量不足を返さず、空きを待って登録したことの確認)
    EXPECT_EQ(POTR_OK, actual_ret);
    EXPECT_EQ(0U, ctx.send_queue.count); // [確認_正常系] - ctx.send_queue.count が 0U であること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 記録による抑制の間、待ち合わせを指定しない送信が、送信キューに空きがあっても容量不足を返し、解除の後は受け付けることの確認
// potr-req: id=POTR-TRACE-FUNC-044; uuid=583c7d8e-2e5a-4a6a-831a-0d4380f49011
TEST_F(potrServiceSendTest, nonblocking_send_returns_full_while_trace_is_suppressing)
{
    // Arrange
    // [サブ手順参照 名前=potrServiceSendTest.SetUp]
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "trace-suppressed"; // [状態] - 送信ペイロードを "trace-suppressed" とする。
    int suppressing = 1;
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    peers[0].active = 1;
    peers[0].peer_id = 10;
    cplat_atomic_store_i32(&peers[0].health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    // [状態] - 通信記録を使うサービスと、接続済みの peer 10 を用意する。
    // [状態] - peer 10 を検索できるようにする。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, 10U)).WillByDefault(Return(&peers[0]));
    ON_CALL(mock_porter, potr_internal_trace_recorder_is_suppressing(ctx.trace_recorder))
        .WillByDefault([&suppressing](const potr_internal_trace_recorder *)
                       { return suppressing; }); // [状態] - 記録による抑制の状態を suppressing で制御する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 自局の記録による抑制を、ピアによる妨げとして記録しないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_peer_mark_blocking(_, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 自局の記録による抑制を、保留による送信キューの満杯として記録しないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_note_queue_full(_, _)).Times(0);

    // Act
    int ret_unicast = potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0,
                                        nullptr); // [手順] - 抑制中に、unicast のサービスで送信する。
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    int ret_peer = potr_service_send(handle, 10U, payload, strlen(payload), 0,
                                     nullptr); // [手順] - 抑制中に、N:1 のサービスで peer 10 へ送信する。
    int ret_all = potr_service_send(handle, POTR_PEER_ALL, payload, strlen(payload), 0,
                                    nullptr); // [手順] - 抑制中に、N:1 のサービスで全 peer へ送信する。
    size_t count_while_suppressing = ctx.send_queue.count;
    suppressing = 0; // [手順] - 抑制を解除する。
    int ret_after = potr_service_send(handle, 10U, payload, strlen(payload), 0,
                                      nullptr); // [手順] - 解除の後に、N:1 のサービスで peer 10 へ送信する。

    // Assert
    EXPECT_EQ(POTR_ERR_FULL, ret_unicast);  // [確認_異常系] - unicast の送信の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(POTR_ERR_FULL, ret_peer);     // [確認_異常系] - peer 10 への送信の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(POTR_ERR_FULL, ret_all);      // [確認_異常系] - 全 peer への送信の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(0U, count_while_suppressing); // [確認_異常系] - 抑制中は、送信キューへ 1 件も登録しないこと。
    EXPECT_EQ(POTR_OK, ret_after);          // [確認_正常系] - 解除の後の送信の戻り値が POTR_OK であること。
    EXPECT_EQ(1U, ctx.send_queue.count);    // [確認_正常系] - 解除の後の 1 件が登録されること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 記録による抑制の間、待ち合わせを指定した送信が、解除まで待ってから登録することの確認
// potr-req: id=POTR-TRACE-FUNC-044; uuid=583c7d8e-2e5a-4a6a-831a-0d4380f49011
TEST_F(potrServiceSendTest, blocking_send_waits_until_trace_suppression_is_released)
{
    // Arrange
    // [サブ手順参照 名前=potrServiceSendTest.SetUp]
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "trace-wait"; // [状態] - 送信ペイロードを "trace-wait" とする。
    potr_internal_payload_elem elem = {};
    int actual_ret = POTR_ERR_UNKNOWN;
    std::atomic<int> suppressing(1);
    std::atomic<int> polls(0);
    std::atomic<int> queued_while_suppressing(0);
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx); // [状態] - 通信記録を使う。
    ON_CALL(mock_porter, potr_internal_trace_recorder_is_suppressing(ctx.trace_recorder))
        .WillByDefault([&suppressing](const potr_internal_trace_recorder *)
                       { return suppressing.load(); }); // [状態] - 記録による抑制の状態を suppressing で制御する。
    // [状態] - potr_internal_trace_recorder_poll() から、送信キューへ登録済みかを記録し、3 回目で抑制を解除して戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_trace_recorder_poll(ctx.trace_recorder))
        .WillByDefault(
            [&](potr_internal_trace_recorder *)
            {
                if (ctx.send_queue.count != 0U)
                {
                    queued_while_suppressing = 1;
                }
                if (++polls == 3)
                {
                    suppressing = 0;
                }
            });

    // Pre-Assert

    // Act
    std::thread sender(
        [&]()
        {
            actual_ret = potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);
        }); // [手順] - 別スレッドで POTR_SEND_BLOCKING を指定して potr_service_send() を呼び出す。
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    int pop_ret = potr_internal_send_queue_try_pop(&ctx.send_queue, &elem);
    while (pop_ret != POTR_OK && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        pop_ret = potr_internal_send_queue_try_pop(&ctx.send_queue, &elem);
    } // [手順] - 送信スレッドの代わりに、抑制の解除後に登録された 1 件を取り出す (最長 10 秒)。
    if (pop_ret == POTR_OK)
    {
        potr_internal_send_queue_complete(&ctx.send_queue); // [手順] - 取り出した 1 件を完了させる。
    }
    sender.join();

    // Assert
    EXPECT_EQ(POTR_OK, pop_ret);    // [確認_正常系] - 抑制の解除の後に、送信キューへ登録されること。
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 抑制の解除を待った送信の戻り値が POTR_OK であること。
    // [確認_正常系] - 待つ間、確かめ直すたびに書き出しの停滞を確かめること (3 回目で解除)。
    EXPECT_EQ(3, polls.load());
    // [確認_正常系] - 抑制中に、送信キューへ登録しないこと。
    EXPECT_EQ(0, queued_while_suppressing.load());
    EXPECT_EQ(0U, ctx.send_queue.count); // [確認_正常系] - 登録した 1 件が完了していること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 記録による抑制を待つ送信が、送信スレッドの終了と、サービスの継続を妨げる異常で中断することの確認
TEST_F(potrServiceSendTest, blocking_send_is_interrupted_while_trace_is_suppressing)
{
    // Arrange
    // [サブ手順参照 名前=potrServiceSendTest.SetUp]
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "trace-interrupted"; // [状態] - 送信ペイロードを "trace-interrupted" とする。
    int stop_requested = 1;
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    // [状態] - 記録による抑制中とする。
    ON_CALL(mock_porter, potr_internal_trace_recorder_is_suppressing(ctx.trace_recorder)).WillByDefault(Return(1));
    // [状態] - potr_internal_trace_recorder_poll() から、stop_requested が 1 なら送信スレッドの終了を、0 なら異常を設定して戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_trace_recorder_poll(ctx.trace_recorder))
        .WillByDefault(
            [&](potr_internal_trace_recorder *)
            {
                if (stop_requested != 0)
                {
                    cplat_atomic_store_i32(&ctx.send_thread_running, 0, CPLAT_MEMORY_ORDER_RELEASE);
                }
                else
                {
                    cplat_atomic_store_i32(&ctx.fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
                }
            });

    // Pre-Assert

    // Act
    int ret_stopped = potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), POTR_SEND_BLOCKING,
                                        nullptr); // [手順] - 待つ間に送信スレッドが終了する送信を行う。
    stop_requested = 0;
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELEASE);
    int ret_fatal = potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), POTR_SEND_BLOCKING,
                                      nullptr); // [手順] - 待つ間にサービスの継続を妨げる異常が起きる送信を行う。

    // Assert
    EXPECT_EQ(POTR_ERR_CANCELED, ret_stopped); // [確認_異常系] - 送信スレッドの終了で POTR_ERR_CANCELED を返すこと。
    EXPECT_EQ(POTR_ERR_IO, ret_fatal);         // [確認_異常系] - 異常で、その原因コードを返すこと。
    EXPECT_EQ(0U, ctx.send_queue.count);       // [確認_異常系] - どちらの送信も、送信キューへ登録しないこと。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 送信 API だけが動いている場合にも、書き出しの停滞を検出して抑制が解け、送信を受け付けることの確認
// potr-req: id=POTR-TRACE-QUAL-002; uuid=2dcaf726-de2b-4d39-b02d-60269cd4d98c
TEST_F(potrServiceSendTest, send_detects_trace_stall_and_is_accepted)
{
    // Arrange
    // [サブ手順参照 名前=potrServiceSendTest.SetUp]
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "trace-stall"; // [状態] - 送信ペイロードを "trace-stall" とする。
    int suppressing = 1;
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    ON_CALL(mock_porter, potr_internal_trace_recorder_is_suppressing(ctx.trace_recorder))
        .WillByDefault([&suppressing](const potr_internal_trace_recorder *)
                       { return suppressing; }); // [状態] - 記録による抑制の状態を suppressing で制御する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 停滞の確認が 1 回呼び出されること (抑制していない 2 回目の送信では呼び出さない)。
    // [Pre-Assert手順] - 停滞を検出したものとして、抑制を解除する。
    EXPECT_CALL(mock_porter, potr_internal_trace_recorder_poll(ctx.trace_recorder))
        .WillOnce([&suppressing](potr_internal_trace_recorder *) { suppressing = 0; });

    // Act
    int ret_first = potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0,
                                      nullptr); // [手順] - 抑制中に、待ち合わせを指定せずに送信する。
    int ret_second = potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0,
                                       nullptr); // [手順] - 続けて、もう 1 回送信する。

    // Assert
    EXPECT_EQ(POTR_OK, ret_first);       // [確認_正常系] - 停滞を検出した送信の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret_second);      // [確認_正常系] - 抑制が解けた後の送信の戻り値が POTR_OK であること。
    EXPECT_EQ(2U, ctx.send_queue.count); // [確認_正常系] - 2 件とも登録されること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 待ち合わせを指定しない送信が、宛先のピアがフロー制御で抑制中の場合に、空きがあっても容量不足を返すことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_nonblocking_send_returns_full_when_peer_is_suppressed)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "n1-suppressed"; // [状態] - 送信ペイロードを "n1-suppressed" とする。

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 10;
    cplat_atomic_store_i32(&peers[0].health_alive, 1,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 接続済みの peer 10 を用意する。
    // [状態] - peer 10 を検索できるようにする。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, 10U)).WillByDefault(Return(&peers[0]));
    // [状態] - 抑制の要求または送出上限を保持しているピアが 1 つあるものとする。
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_flow_control_peer_state() が peer 10 を指定して 1 回呼ばれること。
    // [Pre-Assert手順] - peer 10 が抑制中であるとして 1 を返す。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 10U, _, _, _)).Times(1).WillOnce(Return(1));

    // Act
    int actual_ret =
        potr_service_send(handle, 10U, payload, strlen(payload), 0,
                          nullptr); // [手順] - 抑制中の peer 10 を指定して、待ち合わせを指定せずに送信する。

    // Assert
    // [確認_異常系] - 抑制中の peer 宛の potr_service_send() の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(POTR_ERR_FULL, actual_ret);
    // [確認_異常系] - ctx.send_queue.count が 0U であること。(送信キューに空きがあっても登録されないことの確認)
    EXPECT_EQ(0U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 待ち合わせを指定しない全 peer 宛の送信が、1 つの peer だけが抑制中でもどの peer 宛も登録しないことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_nonblocking_peer_all_queues_no_peer_when_one_peer_is_suppressed)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "n1-all-suppressed"; // [状態] - 送信ペイロードを "n1-all-suppressed" とする。

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 10;
    cplat_atomic_store_i32(&peers[0].health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    peers[1].active = 1;
    peers[1].peer_id = 11;
    cplat_atomic_store_i32(&peers[1].health_alive, 1,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 接続済みの peer 10 と peer 11 を用意する。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(_, 10U, _, _, _))
        .WillByDefault(Return(
            0)); // [状態] - 10U を指定した potr_internal_flow_control_peer_state() から 0 を返すように既定動作を設定する。
    // [状態] - peer 10 は抑制中でなく、peer 11 は抑制中とする。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(_, 11U, _, _, _)).WillByDefault(Return(1));
    // [状態] - 抑制の要求または送出上限を保持しているピアが 1 つあるものとする。
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // Pre-Assert

    // Act
    int actual_ret = potr_service_send(
        handle, POTR_PEER_ALL, payload, strlen(payload), 0,
        nullptr); // [手順] - 待ち合わせを指定せずに POTR_PEER_ALL を指定して potr_service_send() を呼び出す。

    // Assert
    // [確認_異常系] - 一部の peer が抑制中の POTR_PEER_ALL の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(POTR_ERR_FULL, actual_ret);
    // [確認_異常系] - ctx.send_queue.count が 0U であること。(抑制中でない peer 10 宛も登録されないことの確認)
    EXPECT_EQ(0U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 待ち合わせを指定した送信が、宛先のピアの抑制が解除されるまで待ってから登録することの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_blocking_send_waits_until_peer_suppression_is_released)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "n1-wait-release"; // [状態] - 送信ペイロードを "n1-wait-release" とする。
    potr_internal_payload_elem elem = {};
    int actual_ret = POTR_ERR_UNKNOWN;
    std::atomic<int> state_calls(0);
    std::atomic<int> queued_while_suppressed(0);

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 10;
    cplat_atomic_store_i32(&peers[0].health_alive, 1,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 接続済みの peer 10 を用意する。
    // [状態] - peer 10 を検索できるようにする。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, 10U)).WillByDefault(Return(&peers[0]));

    // [状態] - 抑制の要求または送出上限を保持しているピアが 1 つあり、送信スレッドが保留しているエントリはないものとする。
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_flow_control_peer_state() が 4 回呼ばれること。(登録前の確認が 4 回。保留の総数が 0 のため、完了後の確認は行わない)
    // [Pre-Assert手順] - 最初の 3 回は抑制中として 1 を、以降は 0 を返す。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 10U, _, _, _))
        .Times(4)
        .WillRepeatedly(
            [&](potr_context *, potr_peer_id, cplat_monotonic_time, int *, uint32_t *)
            {
                int n = ++state_calls;
                if (n <= 3)
                {
                    if (ctx.send_queue.count != 0U)
                    {
                        queued_while_suppressed = 1;
                    }
                    return 1;
                }
                return 0;
            });

    // Act
    std::thread sender(
        [&]()
        {
            actual_ret = potr_service_send(handle, 10U, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);
        }); // [手順] - 別スレッドで POTR_SEND_BLOCKING を指定して potr_service_send() を呼び出す。
    while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信スレッドの代わりに、抑制の解除後に登録された 1 件を取り出す。
    potr_internal_send_queue_complete(&ctx.send_queue); // [手順] - 取り出した 1 件を完了させる。
    sender.join();

    // Assert
    // [確認_正常系] - 抑制の解除を待った potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);
    // [確認_正常系] - 抑制中の確認 (3 回) の時点で、送信キューへ登録されていないこと。
    EXPECT_EQ(0, queued_while_suppressed.load());
    EXPECT_EQ((potr_peer_id)10, elem.peer_id); // [確認_正常系] - 取り出した elem.peer_id が 10 と一致すること。
    EXPECT_EQ(0U, ctx.send_queue.count);       // [確認_正常系] - ctx.send_queue.count が 0U であること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

namespace
{

/** 保留したエントリの完了の結果と、ブロッキング送信の戻り値の組です。 */
struct DeferredResultParam
{
    const char *name;
    int result;
    int _pad; /**< 8 [byte] アラインメント用の明示パディング。 */
};

void PrintTo(const DeferredResultParam &, std::ostream *);
void PrintTo(const DeferredResultParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", result: " << p.result;
}

} // namespace

class potrServiceSendDeferredTest : public potrServiceSendTest, public WithParamInterface<DeferredResultParam>
{
};

// 待ち合わせを指定した送信が、送信スレッドの保留したエントリの完了まで戻らず、その結果を返すことの確認 (AC-13)
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_P(potrServiceSendDeferredTest, n1_blocking_send_returns_result_of_deferred_entry)
{
    // Arrange
    const DeferredResultParam &param = GetParam();
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "n1-wait-deferred"; // [状態] - 送信ペイロードを "n1-wait-deferred" とする。
    potr_internal_payload_elem elem = {};
    int actual_ret = POTR_ERR_UNKNOWN;
    std::atomic<int> sender_done(0);
    std::atomic<int> state_calls(0);

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 10;
    cplat_atomic_store_i32(&peers[0].health_alive, 1,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 接続済みの peer 10 を用意する。
    // [状態] - peer 10 を検索できるようにする。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, 10U)).WillByDefault(Return(&peers[0]));
    // [状態] - &ctx、10U を指定した potr_internal_flow_control_peer_state() から、呼び出し回数を数えて抑制中 (1) を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 10U, _, _, _))
        .WillByDefault(
            [&](potr_context *, potr_peer_id, cplat_monotonic_time, int *, uint32_t *)
            {
                ++state_calls;
                return 1;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 指定したピア宛ての送信では、妨げを記録しないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_peer_mark_blocking(_, _, _)).Times(0);

    // Act
    std::thread sender(
        [&]()
        {
            actual_ret = potr_service_send(handle, 10U, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);
            sender_done = 1;
        }); // [手順] - 別スレッドで POTR_SEND_BLOCKING を指定して potr_service_send() を呼び出す。
    while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信スレッドの代わりに、登録された 1 件を取り出す。
    uint64_t ticket = potr_internal_send_queue_defer(&ctx.send_queue); // [手順] - 取り出した 1 件を保留する。
    // [手順] - 保留を確かめ直す間隔 (50 ミリ秒) より長く待つ。
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    int done_while_deferred = sender_done.load();
    // [手順] - 保留していた 1 件を、param.result で完了させる。
    potr_internal_send_queue_complete_deferred(&ctx.send_queue, ticket, param.result);
    sender.join();

    // Assert
    // [確認_正常系] - 保留が残っている間は、potr_service_send() が戻らないこと。
    EXPECT_EQ(0, done_while_deferred);
    EXPECT_EQ(param.result, actual_ret); // [確認_正常系] - potr_service_send() の戻り値が param.result であること。
    EXPECT_EQ(0, state_calls.load());    // [確認_正常系] - 妨げを記録しない送信では、抑制の状態を調べないこと。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Results, potrServiceSendDeferredTest,
                         Values(DeferredResultParam{"sent", POTR_OK, 0},
                                DeferredResultParam{"peer_disconnected", POTR_ERR_DISCONNECTED, 0},
                                DeferredResultParam{"send_thread_stopped", POTR_ERR_CANCELED, 0}),
                         [](const TestParamInfo<DeferredResultParam> &param_info)
                         { return std::string(param_info.param.name); });

// 全ピア宛の待ち合わせを指定した送信が、抑制中のピア宛ての保留で待つ間に、妨げを記録することの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_peer_all_blocking_marks_blocking_while_entry_is_deferred)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "n1-all-deferred"; // [状態] - 送信ペイロードを "n1-all-deferred" とする。
    potr_internal_payload_elem elem = {};
    int actual_ret = POTR_ERR_UNKNOWN;
    std::atomic<int> marks(0);

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 10;
    cplat_atomic_store_i32(&peers[0].health_alive, 1,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 接続済みの peer 10 を用意する。
    // [状態] - &ctx、10U を指定した potr_internal_flow_control_peer_state() から、抑制中を表す 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 10U, _, _, _)).WillByDefault(Return(1));
    // [状態] - &ctx、10U を指定した potr_internal_flow_control_peer_mark_blocking() から、marks に呼び出し回数を数えて戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_mark_blocking(&ctx, 10U, _))
        .WillByDefault([&](potr_context *, potr_peer_id, cplat_monotonic_time) { ++marks; });

    // Pre-Assert

    // Act
    std::thread sender(
        [&]()
        {
            actual_ret =
                potr_service_send(handle, POTR_PEER_ALL, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);
        });
    // [手順] - 別スレッドで、POTR_PEER_ALL と POTR_SEND_BLOCKING を指定して potr_service_send() を呼び出す。
    while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信スレッドの代わりに、登録された 1 件を取り出す。
    int marks_before_defer = marks.load();
    uint64_t ticket = potr_internal_send_queue_defer(&ctx.send_queue); // [手順] - 取り出した 1 件を保留する。
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (marks.load() == 0 && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 妨げが記録されるまで待つ。
    int marks_while_deferred = marks.load();
    potr_internal_send_queue_complete_deferred(&ctx.send_queue, ticket, POTR_OK); // [手順] - 保留を成功で完了させる。
    sender.join();

    // Assert
    EXPECT_EQ(0, marks_before_defer);   // [確認_正常系] - 保留の前は、妨げを記録しないこと。
    EXPECT_GE(marks_while_deferred, 1); // [確認_正常系] - 保留が残る間に、妨げを 1 回以上記録すること。
    EXPECT_EQ(POTR_OK, actual_ret);     // [確認_正常系] - potr_service_send() の戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 待ち合わせを指定した送信が、宛先のピアが抑制中のまま送信スレッドが停止した場合に中止コードを返すことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_blocking_send_returns_canceled_when_send_thread_stops_while_suppressed)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "n1-canceled"; // [状態] - 送信ペイロードを "n1-canceled" とする。
    int actual_ret = POTR_OK;
    std::atomic<int> state_calls(0);

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 10;
    cplat_atomic_store_i32(&peers[0].health_alive, 1,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 接続済みの peer 10 を用意する。
    // [状態] - peer 10 を検索できるようにする。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, 10U)).WillByDefault(Return(&peers[0]));
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 10U, _, _, _))
        .WillByDefault(
            [&](potr_context *, potr_peer_id, cplat_monotonic_time, int *, uint32_t *)
            {
                ++state_calls;
                return 1;
            }); // [状態] - peer 10 を常に抑制中とする。
    // [状態] - 抑制の要求または送出上限を保持しているピアが 1 つあるものとする。
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // Pre-Assert

    // Act
    std::thread sender(
        [&]()
        {
            actual_ret = potr_service_send(handle, 10U, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);
        }); // [手順] - 別スレッドで POTR_SEND_BLOCKING を指定して potr_service_send() を呼び出す。
    while (state_calls.load() < 1)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信が抑制中の確認に入るまで待つ。
    cplat_atomic_store_i32(&ctx.send_thread_running, 0,
                           CPLAT_MEMORY_ORDER_RELEASE); // [手順] - 送信スレッドが停止したものとする。
    sender.join();

    // Assert
    // [確認_異常系] - 送信スレッドの停止後の potr_service_send() の戻り値が POTR_ERR_CANCELED であること。
    EXPECT_EQ(POTR_ERR_CANCELED, actual_ret);
    // [確認_異常系] - ctx.send_queue.count が 0U であること。(抑制中のため登録されなかったことの確認)
    EXPECT_EQ(0U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// N:1 で、抑制の要求または送出上限を保持しているピアがなく、保留もない場合に、ピアの抑制の判定を行わずに登録することの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_send_skips_peer_state_when_no_peer_is_tracked)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "n1-idle"; // [状態] - 送信ペイロードを "n1-idle" とする。
    potr_internal_payload_elem elem = {};
    int actual_blocking_ret = POTR_ERR_UNKNOWN;

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 10;
    cplat_atomic_store_i32(&peers[0].health_alive, 1,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - 接続済みの peer 10 を用意する。
    // [状態] - peer 10 を検索できるようにする。flow_tracked_peers と flow_deferred_total は 0 のままとする。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, 10U)).WillByDefault(Return(&peers[0]));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_flow_control_peer_state() が呼ばれないこと。(登録前と完了後の確認を省くことの確認)
    EXPECT_CALL(mock_porter, potr_internal_flow_control_peer_state(_, _, _, _, _)).Times(0);

    // Act
    int actual_ret = potr_service_send(handle, 10U, payload, strlen(payload), 0,
                                       nullptr); // [手順] - peer 10 を指定して、待ち合わせを指定せずに送信する。
    std::thread sender(
        [&]()
        {
            actual_blocking_ret = potr_service_send(handle, 10U, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);
        }); // [手順] - 別スレッドで POTR_SEND_BLOCKING を指定して peer 10 宛に送信する。
    // [手順] - 送信スレッドの代わりに、登録された 2 件を取り出して完了させる。
    for (int i = 0; i < 2; i++)
    {
        while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        potr_internal_send_queue_complete(&ctx.send_queue);
    }
    sender.join();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 待ち合わせを指定しない送信の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_blocking_ret); // [確認_正常系] - 待ち合わせを指定した送信の戻り値が POTR_OK であること。
    EXPECT_EQ((potr_peer_id)10, elem.peer_id); // [確認_正常系] - 取り出した elem.peer_id が 10 と一致すること。
    EXPECT_EQ(0U, ctx.send_queue.count);       // [確認_正常系] - ctx.send_queue.count が 0U であること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// N:1 で、特定ピア宛の送信だけが止める状態で拒否された場合に妨げを記録せず、切断もしないことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_single_peer_suppressed_does_not_mark_blocking_or_disconnect)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "n1-single-suppressed"; // [状態] - 送信ペイロードを用意する。

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    peers[0].active = 1;
    peers[0].peer_id = 10U;
    cplat_atomic_store_i32(&peers[0].health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, 10U))
        .WillByDefault(Return(
            &peers
                [0])); // [状態] - 10U を指定した potr_internal_peer_find_by_id() から &peers[0] を返すように既定動作を設定する。
    // [状態] - ピア 10 が止める状態であるとする。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 10U, _, _, _)).WillByDefault(Return(1));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 特定ピア宛では妨げを記録しないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_peer_mark_blocking(_, _, _)).Times(0);
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(_, _))
        .Times(
            0); // [Pre-Assert確認_正常系] - thread_recv_disconnect_peer_all_paths() が呼び出されないこと。(送信 API スレッドからは切断しないことの確認)
    EXPECT_CALL(mock_porter, potr_internal_peer_free(_, _))
        .Times(
            0); // [Pre-Assert確認_正常系] - potr_internal_peer_free() が呼び出されないこと。(送信 API スレッドからは切断しないことの確認)

    // Act
    // [手順] - ピア 10 を指定して非ブロッキング送信する。
    int actual_ret = potr_service_send(handle, 10U, payload, strlen(payload), 0, nullptr);

    // Assert
    EXPECT_EQ(POTR_ERR_FULL, actual_ret); // [確認_正常系] - 戻り値が POTR_ERR_FULL であること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// N:1 で、全ピア宛 (POTR_PEER_ALL) の非ブロッキング送信が止める状態のピアで拒否された場合に妨げを記録し切断しないことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_peer_all_nonblocking_marks_blocking_without_disconnect)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "n1-all-nb"; // [状態] - 送信ペイロードを用意する。

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    peers[0].active = 1;
    peers[0].peer_id = 10U;
    cplat_atomic_store_i32(&peers[0].health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    peers[1].active = 1;
    peers[1].peer_id = 11U;
    cplat_atomic_store_i32(&peers[1].health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 10U, _, _, _))
        .WillByDefault(Return(
            0)); // [状態] - &ctx、10U を指定した potr_internal_flow_control_peer_state() から 0 を返すように既定動作を設定する。
    // [状態] - ピア 10 は送信可能、ピア 11 は止める状態とする。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 11U, _, _, _)).WillByDefault(Return(1));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 止める状態のピア 11 に対して妨げが 1 回記録されること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_peer_mark_blocking(&ctx, 11U, _)).Times(1);
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(_, _))
        .Times(
            0); // [Pre-Assert確認_正常系] - thread_recv_disconnect_peer_all_paths() が呼び出されないこと。(送信 API スレッドからは切断しないことの確認)
    EXPECT_CALL(mock_porter, potr_internal_peer_free(_, _))
        .Times(
            0); // [Pre-Assert確認_正常系] - potr_internal_peer_free() が呼び出されないこと。(送信 API スレッドからは切断しないことの確認)

    // Act
    // [手順] - POTR_PEER_ALL で非ブロッキング送信する。
    int actual_ret = potr_service_send(handle, POTR_PEER_ALL, payload, strlen(payload), 0, nullptr);

    // Assert
    EXPECT_EQ(POTR_ERR_FULL, actual_ret); // [確認_正常系] - 戻り値が POTR_ERR_FULL であること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// N:1 で、全ピア宛 (POTR_PEER_ALL) のブロッキング送信が止める状態のピアで待たされた場合に妨げを記録し、
// 切断は行わず、そのピアの切断後に待機から抜けて進むことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_peer_all_blocking_marks_blocking_and_proceeds_after_peer_disconnect)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "n1-all-blk"; // [状態] - 送信ペイロードを用意する。
    std::atomic<int> mark_calls{0};
    std::atomic<int> peer11_suppressed{1};
    potr_internal_payload_elem elem = {};
    int actual_ret = POTR_ERR_UNKNOWN;

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    peers[0].active = 1;
    peers[0].peer_id = 10U;
    cplat_atomic_store_i32(&peers[0].health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    peers[1].active = 1;
    peers[1].peer_id = 11U;
    cplat_atomic_store_i32(&peers[1].health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 10U, _, _, _))
        .WillByDefault(Return(
            0)); // [状態] - &ctx、10U を指定した potr_internal_flow_control_peer_state() から 0 を返すように既定動作を設定する。
    // [状態] - &ctx、11U を指定した potr_internal_flow_control_peer_state() から、deferred に 0 を設定して peer11_suppressed の値を返すように既定動作を設定する。
    // [状態] - ピア 11 が止める状態の間は待ち、切断後に 0 を返すようにする。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 11U, _, _, _))
        .WillByDefault(
            [&](potr_context *, potr_peer_id, cplat_monotonic_time, int *deferred, uint32_t *)
            {
                *deferred = 0;
                return peer11_suppressed.load();
            });
    // [状態] - &ctx、11U を指定した potr_internal_flow_control_peer_mark_blocking() から、mark_calls に呼び出し回数を数えるように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_mark_blocking(&ctx, 11U, _))
        .WillByDefault([&](potr_context *, potr_peer_id, cplat_monotonic_time) { mark_calls.fetch_add(1); });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 待たされたピア 11 に妨げが記録されること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_peer_mark_blocking(&ctx, 11U, _)).Times(AtLeast(1));
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(_, _))
        .Times(
            0); // [Pre-Assert確認_正常系] - thread_recv_disconnect_peer_all_paths() が呼び出されないこと。(送信 API スレッドからは切断しないことの確認)
    EXPECT_CALL(mock_porter, potr_internal_peer_free(_, _))
        .Times(
            0); // [Pre-Assert確認_正常系] - potr_internal_peer_free() が呼び出されないこと。(送信 API スレッドからは切断しないことの確認)

    // Act
    std::thread sender(
        [&]()
        {
            actual_ret =
                potr_service_send(handle, POTR_PEER_ALL, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);
        }); // [手順] - 別スレッドで POTR_PEER_ALL のブロッキング送信を開始する。
    // ピア 10 の登録分を先に完了させる。
    while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    potr_internal_send_queue_complete(&ctx.send_queue);
    // ピア 11 の妨げ記録が行われるまで待つ。
    while (mark_calls.load() < 1)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    // 別スレッド (受信スレッド相当) でピア 11 が切断されたものとし、flow_changed を起床させる。
    peer11_suppressed.store(0);
    potr_internal_send_queue_wake_flow(&ctx.send_queue);
    // ピア 11 宛の登録分を取り出して完了させる (送信スレッドでは切断済みピア宛は破棄される)。
    while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    potr_internal_send_queue_complete(&ctx.send_queue);
    sender.join();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - ピア 11 の切断後にブロッキング送信が完了すること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// N:1 で、送信キューが満杯で保留エントリがある状態で、非ブロッキング送信とブロッキング送信の両方が
// キュー満杯を記録し、切断は行わないことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_queue_full_with_deferred_notes_queue_full_for_nonblocking_and_blocking)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "n1-qfull"; // [状態] - 送信ペイロードを用意する。
    std::atomic<int> note_calls{0};
    potr_internal_payload_elem elem = {};
    int blocking_ret = POTR_ERR_UNKNOWN;

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    cplat_atomic_store_i32(&ctx.flow_deferred_total, 1, CPLAT_MEMORY_ORDER_RELEASE);
    peers[0].active = 1;
    peers[0].peer_id = 10U;
    cplat_atomic_store_i32(&peers[0].health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, 10U))
        .WillByDefault(Return(
            &peers
                [0])); // [状態] - 10U を指定した potr_internal_peer_find_by_id() から &peers[0] を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_note_queue_full(&ctx, _))
        .WillByDefault(
            [&](potr_context *, potr_internal_optional_monotonic_time)
            {
                note_calls.fetch_add(1);
            }); // [状態] - &ctx を指定した potr_internal_flow_control_note_queue_full() から、note_calls に呼び出し回数を数えて戻るように既定動作を設定する。

    // 送信キューを満杯にする。
    // [状態] - flow_deferred_total = 1 の状態で送信キューを満杯にする。
    for (size_t i = 0U; i < ctx.send_queue.depth; i++)
    {
        // [状態確認] - potr_internal_send_queue_push() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&ctx.send_queue, 20U, 0U, payload, (uint16_t)strlen(payload)));
    }

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 非ブロッキングとブロッキングで計 2 回以上、キュー満杯が記録されること。待機中は再確認ごとに記録する。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_note_queue_full(&ctx, _)).Times(AtLeast(2));
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(_, _))
        .Times(
            0); // [Pre-Assert確認_正常系] - thread_recv_disconnect_peer_all_paths() が呼び出されないこと。(送信 API スレッドからは切断しないことの確認)
    EXPECT_CALL(mock_porter, potr_internal_peer_free(_, _))
        .Times(
            0); // [Pre-Assert確認_正常系] - potr_internal_peer_free() が呼び出されないこと。(送信 API スレッドからは切断しないことの確認)

    // Act
    // [手順] - 満杯の状態で非ブロッキング送信し、POTR_ERR_FULL になることを確認する。
    int nb_ret = potr_service_send(handle, 10U, payload, strlen(payload), 0, nullptr);

    std::thread sender(
        [&]()
        {
            blocking_ret = potr_service_send(handle, 10U, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);
        }); // [手順] - 満杯の状態でブロッキング送信を開始する。
    while (note_calls.load() < 2)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    // 1 件取り出して完了させ (キューに空きを作り)、続けてブロッキング送信分も完了させる。
    for (size_t i = 0U; i < ctx.send_queue.depth + 1U; i++)
    {
        while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        potr_internal_send_queue_complete(&ctx.send_queue);
    }
    cplat_atomic_store_i32(&ctx.flow_deferred_total, 0, CPLAT_MEMORY_ORDER_RELEASE);
    sender.join();

    // Assert
    EXPECT_EQ(POTR_ERR_FULL, nb_ret); // [確認_正常系] - 非ブロッキング送信が POTR_ERR_FULL を返すこと。
    EXPECT_EQ(POTR_OK, blocking_ret); // [確認_正常系] - ブロッキング送信が空き後に POTR_OK で完了すること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 空き待ちを始めた後に保留へ移った場合も、キュー満杯の妨げを記録することの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, n1_queue_full_detects_deferred_after_wait_started)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "wait-then-defer";
    std::atomic<int> waits{0};
    std::atomic<int> notes{0};
    int actual_ret = POTR_ERR_UNKNOWN;
    potr_internal_payload_elem elem = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 10U;
    cplat_atomic_store_i32(&peers[0].health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, 10U))
        .WillByDefault(Return(
            &peers
                [0])); // [状態] - 10U を指定した potr_internal_peer_find_by_id() から &peers[0] を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_flow_control_note_queue_full(&ctx, _))
        .WillByDefault(
            [&](potr_context *, potr_internal_optional_monotonic_time)
            {
                notes.fetch_add(1);
            }); // [状態] - &ctx を指定した potr_internal_flow_control_note_queue_full() から、notes に呼び出し回数を数えて戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_wait(ctx.send_queue.flow_changed, _, _))
        .WillByDefault(
            [&](cplat_condvar *cv, cplat_local_lock *lock, cplat_timespan timeout)
            {
                waits.fetch_add(1);
                return delegate_real_cplat_condvar_wait(cv, lock, timeout);
            }); // [状態] - 実物の待機を使い、空き待ちへ入った回数を記録する。
    // [状態] - 保留が 0 の状態で送信キューの 8 枠を満杯にする。
    for (size_t i = 0U; i < ctx.send_queue.depth; i++)
    {
        // [状態確認] - 8 枠すべての登録に成功すること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&ctx.send_queue, 20U, 0U, payload, (uint16_t)strlen(payload)));
    }
    // Pre-Assert
    // Act
    std::thread sender(
        [&]() { actual_ret = potr_service_send(handle, 10U, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr); });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (waits.load() == 0 && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::yield();
    }
    int waits_before_defer = waits.load();
    int notes_before_defer = notes.load();
    int pop_ret = potr_internal_send_queue_try_pop(&ctx.send_queue, &elem);
    cplat_atomic_store_i32(&ctx.flow_deferred_total, 1, CPLAT_MEMORY_ORDER_RELEASE);
    (void)potr_internal_send_queue_defer(&ctx.send_queue);
    // [手順] - 空き待ち開始後に 1 件を保留へ移し、プールの全枠を占有したままにする。
    while (notes.load() == 0 && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::yield();
    }
    int notes_after_defer = notes.load();
    potr_internal_send_queue_abort(&ctx.send_queue, POTR_ERR_CANCELED);
    sender.join();
    // Assert
    EXPECT_GT(waits_before_defer, 0);         // [確認_正常系] - 保留を増やす前に空き待ちへ入っていること。
    EXPECT_EQ(0, notes_before_defer);         // [確認_正常系] - 保留がない間は妨げを記録しないこと。
    EXPECT_EQ(POTR_OK, pop_ret);              // [確認_正常系] - 保留へ移すエントリを取り出せること。
    EXPECT_GT(notes_after_defer, 0);          // [確認_正常系] - 待機開始後の保留も満杯の妨げとして記録すること。
    EXPECT_EQ(POTR_ERR_CANCELED, actual_ret); // [確認_正常系] - 終了要求で待機を解除できること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

namespace
{

/** 送信キューが満杯になった原因と、妨げを記録するかどうかの組です。 */
struct QueueFullParam
{
    const char *name;
    int is_limited; /* 送信の速さを制限するか */
    int n_deferred; /* 8 枠のうち、止まっているピア宛てに保留しているエントリの数 */
    int64_t expected_notes;
};

void PrintTo(const QueueFullParam &, std::ostream *);
void PrintTo(const QueueFullParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", is_limited: " << p.is_limited << ", n_deferred: " << p.n_deferred
        << ", expected_notes: " << p.expected_notes;
}

} // namespace

class potrServiceSendQueueFullTest : public potrServiceSendTest, public WithParamInterface<QueueFullParam>
{
};

// 送信の速さを制限する場合は、送れるエントリが残っている間、送信キューの満杯を、止まっているピアの妨げと数えないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-029; uuid=1a04327b-6e31-4d63-92d7-1c2b1c73edca
TEST_P(potrServiceSendQueueFullTest, full_queue_is_noted_only_when_caused_by_peer)
{
    // Arrange
    // [サブ手順参照 名前=potrServiceSendTest.SetUp 回数=PARAM]
    const QueueFullParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "full";
    int limiter_token = 0;
    potr_internal_payload_elem elem = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 10U;
    cplat_atomic_store_i32(&peers[0].health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    if (param.is_limited != 0)
    {
        ctx.send_limiter.mutex = reinterpret_cast<cplat_local_lock *>(&limiter_token);
    } // [状態] - 送信の速さを制限するかどうかを、param.is_limited とする。
    // [状態] - 10U を指定した potr_internal_peer_find_by_id() から &peers[0] を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, 10U)).WillByDefault(Return(&peers[0]));
    // [状態] - 送信キューの 8 枠を満杯にし、そのうち param.n_deferred 件を保留へ移す。
    for (size_t i = 0U; i < ctx.send_queue.depth; i++)
    {
        // [状態確認] - 8 枠すべての登録に成功すること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_push(&ctx.send_queue, 20U, 0U, payload, (uint16_t)strlen(payload)));
    }
    for (int i = 0; i < param.n_deferred; i++)
    {
        // [状態確認] - 保留へ移すエントリを取り出せること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_try_pop(&ctx.send_queue, &elem));
        (void)potr_internal_send_queue_defer(&ctx.send_queue);
    }
    cplat_atomic_store_i32(&ctx.flow_deferred_total, param.n_deferred, CPLAT_MEMORY_ORDER_RELEASE);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_flow_control_note_queue_full() が、&ctx を指定して param.expected_notes 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_note_queue_full(&ctx, _))
        .Times(static_cast<int>(param.expected_notes));

    // Act
    // [手順] - 止まっていないピア 10 宛てに、待ち合わせを指定せずに potr_service_send() を呼び出す。
    const int actual_ret = potr_service_send(handle, 10U, payload, strlen(payload), 0, nullptr);

    // Assert
    EXPECT_EQ(POTR_ERR_FULL, actual_ret); // [確認_正常系] - actual_ret が POTR_ERR_FULL であること。

    // Cleanup
    ctx.send_limiter.mutex = nullptr;
}

INSTANTIATE_TEST_SUITE_P(Causes, potrServiceSendQueueFullTest,
                         Values(QueueFullParam{"limited_with_sendable_entries", 1, 7, 0},
                                QueueFullParam{"limited_with_deferred_entries_only", 1, 8, 1},
                                QueueFullParam{"unlimited_with_sendable_entries", 0, 1, 1},
                                QueueFullParam{"limited_without_deferred_entries", 1, 0, 0}),
                         [](const TestParamInfo<QueueFullParam> &param_info)
                         { return std::string(param_info.param.name); });

// 片方向種別で POTR_PEER_NA と POTR_PEER_ALL 以外の peer_id を拒否し、results->total を 0 にすることの確認
TEST_F(potrServiceSendTest, oneway_rejects_specific_peer_id_and_sets_total_zero)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "abc";
    potr_send_result items[2] = {};
    potr_send_results results = {items, 2U, 99U};
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.role = POTR_ROLE_SENDER;

    // Pre-Assert

    // Act & Assert
    // [手順] - peer_id に 1 を指定して potr_service_send() を呼び出す。
    int bad_ret = potr_service_send(handle, 1U, payload, strlen(payload), 0, &results);
    // [確認_異常系] - peer_id に 1 を指定した potr_service_send() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, bad_ret);
    EXPECT_EQ(0U, results.total); // [確認_異常系] - results.total が 0 であること。

    potr_send_results bad_results = {nullptr, 1U, 5U};
    // [確認_異常系] - items が nullptr で capacity が 1 の results を指定した potr_service_send() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT,
              potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0, &bad_results));
    EXPECT_EQ(0U, bad_results.total); // [確認_異常系] - bad_results.total が 0 であること。

    results.total = 77U;
    // [確認_正常系] - peer_id に POTR_PEER_NA を指定した potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0, &results));
    // [確認_正常系] - results.total が 0 であること。(片方向種別では相手ごとの結果を返さないことの確認)
    EXPECT_EQ(0U, results.total);

    results.total = 77U;
    // [確認_正常系] - peer_id に POTR_PEER_ALL を指定した potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_send(handle, POTR_PEER_ALL, payload, strlen(payload), 0, &results));
    EXPECT_EQ(0U, results.total); // [確認_正常系] - results.total が 0 であること。
}

namespace
{

/** 宛先を指定できない片方向の通信種別です。 */
struct OnewayDestinationParam
{
    const char *name;
    potr_type type;
    int _pad;
};

void PrintTo(const OnewayDestinationParam &, std::ostream *);
void PrintTo(const OnewayDestinationParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type);
}

} // namespace

class potrServiceSendOnewayDestinationTest : public potrServiceSendTest,
                                             public WithParamInterface<OnewayDestinationParam>
{
};

// 片方向 7 種の送信役が、宛先の指定を POTR_PEER_NA と POTR_PEER_ALL だけ受け付け、受信役からの送信を拒否することの確認 (AC-02、AC-15)
// [サブ手順参照 名前=potrServiceSendTest.SetUp 回数=PARAM]
TEST_P(potrServiceSendOnewayDestinationTest, accepts_only_na_and_all)
{
    // Arrange
    const OnewayDestinationParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const potr_peer_id destinations[] = {POTR_PEER_NA, POTR_PEER_ALL, 1U, UINT64_MAX - 1U};
    std::vector<int> actual;
    std::atomic<int> stop{0};
    ctx.service.type = param.type;
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    // [状態] - param.type の送信役を、送信できる状態にする。
    std::thread drain(
        [&]
        {
            potr_internal_payload_elem elem = {};
            while (stop.load() == 0)
            {
                if (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) == POTR_OK)
                {
                    potr_internal_send_queue_complete(&ctx.send_queue);
                }
                else
                {
                    std::this_thread::yield();
                }
            }
        }); // [状態] - 送信キューに登録された要素を、成功で完了させ続けるスレッドを動かす。

    // Pre-Assert

    // Act
    for (const potr_peer_id destination : destinations)
    {
        // [手順] - POTR_PEER_NA、POTR_PEER_ALL、1、UINT64_MAX - 1 を順に指定して potr_service_send() を呼び出す。
        actual.push_back(potr_service_send(handle, destination, "x", 1U, POTR_SEND_BLOCKING, nullptr));
    }
    stop.store(1);
    drain.join();
    ctx.role = POTR_ROLE_RECEIVER;
    // [手順] - 受信役に替えて、POTR_PEER_NA を指定して potr_service_send() を呼び出す。
    const int receiver_ret = potr_service_send(handle, POTR_PEER_NA, "x", 1U, POTR_SEND_BLOCKING, nullptr);

    // Assert
    // [確認_正常系 回数=PARAM] - POTR_PEER_NA と POTR_PEER_ALL では POTR_OK、個別の値では POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(std::vector<int>({POTR_OK, POTR_OK, POTR_ERR_INVALID_ARGUMENT, POTR_ERR_INVALID_ARGUMENT}), actual);
    EXPECT_EQ(POTR_ERR_UNSUPPORTED,
              receiver_ret); // [確認_異常系 回数=PARAM] - receiver_ret が POTR_ERR_UNSUPPORTED であること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(Types, potrServiceSendOnewayDestinationTest,
                         Values(OnewayDestinationParam{"unicast_raw", POTR_TYPE_UNICAST_RAW, 0},
                                OnewayDestinationParam{"multicast_raw", POTR_TYPE_MULTICAST_RAW, 0},
                                OnewayDestinationParam{"broadcast_raw", POTR_TYPE_BROADCAST_RAW, 0},
                                OnewayDestinationParam{"unicast", POTR_TYPE_UNICAST, 0},
                                OnewayDestinationParam{"multicast", POTR_TYPE_MULTICAST, 0},
                                OnewayDestinationParam{"broadcast", POTR_TYPE_BROADCAST, 0},
                                OnewayDestinationParam{"tcp", POTR_TYPE_TCP, 0}),
                         [](const TestParamInfo<OnewayDestinationParam> &param_info)
                         { return std::string(param_info.param.name); });

// N:1 全員送信で一部失敗時に POTR_ERR_PARTIAL、全件数と容量までの結果を返すことの確認
TEST_F(potrServiceSendTest, multi_peer_broadcast_reports_partial_and_capacity)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    const char payload[] = "abc";
    potr_send_result items[1] = {};
    potr_send_results results = {items, 1U, 0U};

    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].peer_id = 100U;
    peers[1].active = 1;
    peers[1].peer_id = UINT64_C(0x100000002);
    cplat_atomic_store_i32(&peers[0].health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&peers[1].health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);

    // Pre-Assert

    // Act & Assert
    // 1 件目成功・2 件目失敗 (DISCONNECTED)
    {
        int ret = POTR_ERR_UNKNOWN;
        std::thread sender(
            [&]()
            {
                ret = potr_service_send(handle, POTR_PEER_ALL, payload, strlen(payload), POTR_SEND_BLOCKING, &results);
            });
        potr_internal_payload_elem elem = {};
        while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        potr_internal_send_queue_complete(&ctx.send_queue);
        while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED);
        sender.join();

        // [確認_異常系] - potr_service_send() の戻り値が POTR_ERR_PARTIAL であること。
        EXPECT_EQ(POTR_ERR_PARTIAL, ret);
        // [確認_異常系] - results.total が 2 であること。(結果の容量 1 を超えても全件数を返すことの確認)
        EXPECT_EQ(2U, results.total);
        EXPECT_EQ(100U, items[0].peer_id);   // [確認_異常系] - items[0].peer_id が 100 であること。
        EXPECT_EQ(POTR_OK, items[0].result); // [確認_異常系] - items[0].result が POTR_OK であること。
    }

    // 両方失敗なら最初の失敗コードを返し、64 ビット peer_id が切り詰められないこと
    {
        potr_send_result full_items[2] = {};
        potr_send_results full_results = {full_items, 2U, 0U};
        int ret = POTR_ERR_UNKNOWN;
        std::thread sender(
            [&]()
            {
                ret = potr_service_send(handle, POTR_PEER_ALL, payload, strlen(payload), POTR_SEND_BLOCKING,
                                        &full_results);
            });
        potr_internal_payload_elem elem = {};
        while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_IO);
        while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED);
        sender.join();

        // [確認_異常系] - potr_service_send() の戻り値が POTR_ERR_IO であること。(最初の失敗の戻り値を返すことの確認)
        EXPECT_EQ(POTR_ERR_IO, ret);
        EXPECT_EQ(2U, full_results.total);      // [確認_異常系] - full_results.total が 2 であること。
        EXPECT_EQ(100U, full_items[0].peer_id); // [確認_異常系] - full_items[0].peer_id が 100 であること。
        // [確認_異常系] - full_items[0].result が POTR_ERR_IO であること。
        EXPECT_EQ(POTR_ERR_IO, full_items[0].result);
        // [確認_異常系] - full_items[1].peer_id が 0x100000002 であること。(64 ビットの peer_id を切り詰めないことの確認)
        EXPECT_EQ(UINT64_C(0x100000002), full_items[1].peer_id);
        // [確認_異常系] - full_items[1].result が POTR_ERR_DISCONNECTED であること。
        EXPECT_EQ(POTR_ERR_DISCONNECTED, full_items[1].result);
    }
}

// 相手ごとに送る種別で、並行するブロッキング送信が、それぞれ自身のメッセージの結果を返すことの確認 (AC-13)
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, group_concurrent_blocking_sends_return_own_results)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "group"; // [状態] - 送信ペイロードを用意する。
    std::vector<potr_peer_id> popped;
    int actual_rets[2] = {POTR_ERR_UNKNOWN, POTR_ERR_UNKNOWN};
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].is_fixed = 1;
    peers[0].peer_id = 10U;
    peers[0].send_drop_epoch = 4U;
    peers[1].active = 1;
    peers[1].is_fixed = 1;
    peers[1].peer_id = 11U; // [状態] - 固定の相手 (peer_id 10 と 11) を用意し、peer 10 の破棄の世代を 4 とする。
    // [状態] - &ctx、10U を指定した potr_internal_peer_find_by_id() から &peers[0] を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 10U)).WillByDefault(Return(&peers[0]));
    // [状態] - &ctx、11U を指定した potr_internal_peer_find_by_id() から &peers[1] を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 11U)).WillByDefault(Return(&peers[1]));

    // Pre-Assert

    // Act
    std::thread sender10(
        [&]()
        { actual_rets[0] = potr_service_send(handle, 10U, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr); });
    std::thread sender11(
        [&]()
        { actual_rets[1] = potr_service_send(handle, 11U, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr); });
    // [手順] - 2 つの別スレッドで、peer_id 10 と 11 へ、potr_service_send() をブロッキングで呼び出す。
    // [手順] - 2 件とも登録されるまで待つ。
    for (;;)
    {
        cplat_local_lock_lock(ctx.send_queue.mutex, cplat_timespan_infinity());
        size_t count = ctx.send_queue.count;
        cplat_local_lock_unlock(ctx.send_queue.mutex);
        if (count >= 2U)
        {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    uint64_t epoch10 = 0U;
    // [手順] - 取り出した順に、peer 10 宛てを成功、peer 11 宛てを POTR_ERR_DISCONNECTED で完了させる。
    for (int i = 0; i < 2; i++)
    {
        potr_internal_payload_elem elem = popQueuedElem();
        popped.push_back(elem.peer_id);
        if (elem.peer_id == 10U)
        {
            epoch10 = elem.peer_drop_epoch;
            potr_internal_send_queue_complete(&ctx.send_queue);
        }
        else
        {
            potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED);
        }
    }
    sender10.join();
    sender11.join();

    // Assert
    EXPECT_THAT(popped,
                UnorderedElementsAre(10U, 11U)); // [確認_正常系] - 2 人の相手宛ての要素を 1 件ずつ取り出したこと。
    EXPECT_EQ(4U, epoch10);             // [確認_正常系] - peer 10 宛ての要素の世代が、登録したときの 4 であること。
    EXPECT_EQ(POTR_OK, actual_rets[0]); // [確認_正常系] - 送信できた peer 10 宛ての戻り値が POTR_OK であること。
    // [確認_異常系] - 送信できなかった peer 11 宛ての戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_rets[1]);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// GROUP で、送出を終えた後に相手の未送信の DATA を捨てても、送信の成功を返すことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, group_blocking_send_returns_ok_when_dropped_after_sent)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "group"; // [状態] - 送信ペイロードを用意する。
    int actual_ret = POTR_ERR_UNKNOWN;
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    ctx.is_multi_peer = 1;
    peers[0].active = 1;
    peers[0].is_fixed = 1;
    peers[0].peer_id = 10U;
    peers[0].send_drop_epoch = 4U; // [状態] - 破棄の世代が 4 の、固定の相手 (peer_id 10) を用意する。
    // [状態] - &ctx、10U を指定した potr_internal_peer_find_by_id() から &peers[0] を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 10U)).WillByDefault(Return(&peers[0]));

    // Pre-Assert

    // Act
    std::thread sender(
        [&]() { actual_ret = potr_service_send(handle, 10U, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr); });
    // [手順] - 別スレッドで、peer_id 10 を指定して potr_service_send() をブロッキングで呼び出す。
    potr_internal_payload_elem elem = {};
    while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1)); // [手順] - 登録された要素を取り出せるまで待つ。
    }
    cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    peers[0].send_drop_epoch++; // [手順] - 送出の後、完了の前に、相手の破棄の世代を進める (FIN の受信に当たる)。
    cplat_local_lock_unlock(ctx.peers_mutex);
    potr_internal_send_queue_complete(&ctx.send_queue); // [手順] - 取り出した要素を成功で完了させる。
    sender.join();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - potr_service_send() の戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

namespace
{

/** 分割したメッセージの断片のフラグを確かめる通信種別です。 */
struct FragmentFlagsParam
{
    const char *name;
    potr_type type;
    int is_multi_peer;
};

void PrintTo(const FragmentFlagsParam &, std::ostream *);
void PrintTo(const FragmentFlagsParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << p.type << ", is_multi_peer: " << p.is_multi_peer;
}

} // namespace

class potrServiceSendFragmentFlagsTest : public potrServiceSendTest, public WithParamInterface<FragmentFlagsParam>
{
};

// 分割したメッセージの 2 つ目以降の断片にだけ、続きの印を付けることの確認 (AC-31)
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_P(potrServiceSendFragmentFlagsTest, marks_second_and_later_fragments_as_continuation)
{
    // Arrange
    const FragmentFlagsParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const std::string message(3000U, 'm'); // [状態] - 3 個の断片に分かれる 3000 バイトのメッセージを用意する。
    const std::vector<uint16_t> expected_flags = {POTR_FLAG_MORE_FRAG, POTR_FLAG_MORE_FRAG | POTR_FLAG_CONTINUATION,
                                                  POTR_FLAG_CONTINUATION, 0U};
    std::vector<uint16_t> flags;
    potr_peer_id target = POTR_PEER_NA;
    int fragmented_ret = POTR_ERR_UNKNOWN;
    int single_ret = POTR_ERR_UNKNOWN;
    ctx.service.type = param.type;
    ctx.is_multi_peer = param.is_multi_peer; // [状態] - 通信種別を param.type にする。
    if (param.is_multi_peer != 0)
    {
        target = 10U;
        peers[0].active = 1;
        peers[0].is_fixed = 1;
        peers[0].peer_id = 10U;
        cplat_atomic_store_i32(&peers[0].health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    } // [状態] - 相手ごとに送る種別では、接続済みの peer 10 を用意する。
    // [状態] - &ctx、10U を指定した potr_internal_peer_find_by_id() から &peers[0] を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 10U)).WillByDefault(Return(&peers[0]));

    // Pre-Assert

    // Act
    std::thread sender(
        [&]()
        {
            fragmented_ret =
                potr_service_send(handle, target, message.data(), message.size(), POTR_SEND_BLOCKING, nullptr);
            single_ret = potr_service_send(handle, target, "s", 1U, POTR_SEND_BLOCKING, nullptr);
        });
    // [手順] - 別スレッドで、分割されるメッセージと分割されないメッセージを順に送る。
    while (flags.size() < expected_flags.size())
    {
        potr_internal_payload_elem elem = {};
        if (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) == POTR_OK)
        {
            flags.push_back(elem.flags);
            potr_internal_send_queue_complete(&ctx.send_queue);
        }
        else
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    } // [手順] - 登録された 4 個の要素を取り出し、フラグを残して完了させる。
    sender.join();

    // Assert
    // [確認_正常系] - 分割されるメッセージの potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, fragmented_ret);
    // [確認_正常系] - 分割されないメッセージの potr_service_send() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, single_ret);
    // [確認_正常系] - flags が expected_flags と一致すること。(続きの印が、分割したメッセージの 2 つ目以降だけに付くことの確認)
    EXPECT_EQ(expected_flags, flags);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Types, potrServiceSendFragmentFlagsTest,
                         Values(FragmentFlagsParam{"unicast_raw", POTR_TYPE_UNICAST_RAW, 0},
                                FragmentFlagsParam{"unicast", POTR_TYPE_UNICAST, 0},
                                FragmentFlagsParam{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1},
                                FragmentFlagsParam{"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP, 1}),
                         [](const TestParamInfo<FragmentFlagsParam> &param_info)
                         { return std::string(param_info.param.name); });

// TCP のブロッキング送信が、送り終えるのを待っている間に閉じる期限に達すると、中止コードを返すことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, tcp_blocking_send_returns_canceled_when_close_deadline_expires_during_completion_wait)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "tcp-completion-wait"; // [状態] - 送信ペイロードを "tcp-completion-wait" とする。
    potr_internal_payload_elem elem = {};
    int actual_ret = POTR_OK;

    // [状態] - TCP_BIDIR で物理パスと論理接続が成立しているものとする。
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // Pre-Assert

    // Act
    std::thread sender(
        [&]()
        {
            actual_ret = potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);
        }); // [手順] - 別スレッドで POTR_SEND_BLOCKING を指定して potr_service_send() を呼び出す。
    while (potr_internal_send_queue_try_pop(&ctx.send_queue, &elem) != POTR_OK)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 登録された 1 件を取り出し、送信スレッドが書き込みで止まった状態にする。
    // [手順] - 閉じる処理が期限で行うとおりに、送信キューを POTR_ERR_CANCELED で中断する。
    potr_internal_send_queue_abort(&ctx.send_queue, POTR_ERR_CANCELED);
    sender.join();

    // Assert
    // [確認_異常系] - 送り終えていないデータの potr_service_send() の戻り値が POTR_ERR_CANCELED であること。
    EXPECT_EQ(POTR_ERR_CANCELED, actual_ret);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// TCP のブロッキング送信が、送信キューの空きを待っている間に閉じる期限に達すると、中止コードを返すことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, tcp_blocking_send_returns_canceled_when_close_deadline_expires_during_space_wait)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "tcp-space-wait"; // [状態] - 送信ペイロードを "tcp-space-wait" とする。
    std::atomic<int> space_waits(0);
    int actual_ret = POTR_OK;

    // [状態] - TCP_BIDIR で物理パスと論理接続が成立しているものとする。
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    for (int i = 0; i < 8; i++)
    {
        // [状態] - 容量 8 の送信キューを満杯にする。
        // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), 0, nullptr));
    }
    // [状態] - cplat_condvar_wait() から、空きの待機の開始を記録し、実関数へ委譲するように既定動作を設定する。
    ON_CALL(mock_log, cplat_condvar_wait(ctx.send_queue.not_full, _, _))
        .WillByDefault(
            [&](cplat_condvar *cv, cplat_local_lock *mutex, cplat_timespan timeout)
            {
                space_waits.fetch_add(1);
                return delegate_real_cplat_condvar_wait(cv, mutex, timeout);
            });

    // Pre-Assert

    // Act
    std::thread sender(
        [&]()
        {
            actual_ret = potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);
        }); // [手順] - 別スレッドで POTR_SEND_BLOCKING を指定して potr_service_send() を呼び出す。
    while (space_waits.load() == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信が空きの待機に入るのを待つ。
    // [手順] - 閉じる処理が期限で行うとおりに、送信キューを POTR_ERR_CANCELED で中断する。
    potr_internal_send_queue_abort(&ctx.send_queue, POTR_ERR_CANCELED);
    sender.join();

    // Assert
    // [確認_異常系] - 登録を始めていない potr_service_send() の戻り値が POTR_ERR_CANCELED であること。
    EXPECT_EQ(POTR_ERR_CANCELED, actual_ret);
    // [確認_異常系] - ctx.send_queue.count が 8U であること。(中断した送信のデータが登録されないことの確認)
    EXPECT_EQ(8U, ctx.send_queue.count);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 証明書方式の鍵を確立していない間の送信が、待たずに切断を返し、データを登録しないことの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, tcp_send_returns_disconnected_during_key_establishment)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "tcp-key"; // [状態] - 送信ペイロードを "tcp-key" とする。
    // [状態] - 証明書方式の TCP で、経路はつながっているが、鍵を確立していないものとする。
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.service.auth = POTR_AUTH_CERT;
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_certificate_key() が 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_certificate_key() から POTR_ERR_DISCONNECTED を返す。
    EXPECT_CALL(mock_porter, potr_internal_certificate_key(_, _, _, _, _, _)).WillOnce(Return(POTR_ERR_DISCONNECTED));
    // [Pre-Assert確認_正常系] - 送信キューの完了と空きの待機に入らないこと。
    EXPECT_CALL(mock_log, cplat_condvar_wait(_, _, _)).Times(0);

    // Act
    // [手順] - POTR_SEND_BLOCKING を指定して potr_service_send() を呼び出す。
    const int actual_ret =
        potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), POTR_SEND_BLOCKING, nullptr);

    // Assert
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret); // [確認_異常系] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(0U, ctx.send_queue.count);          // [確認_異常系] - 送信キューにデータを登録しないこと。
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]

// 接続を確かめてから登録するまでに接続が切れたデータに、切れる前の接続の世代を付けることの確認
// [サブ手順参照 名前=potrServiceSendTest.SetUp]
TEST_F(potrServiceSendTest, tcp_send_keeps_epoch_read_before_connection_check)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_porter;
    const char payload[] = "tcp-epoch"; // [状態] - 送信ペイロードを "tcp-epoch" とする。
    std::vector<uint8_t> compress_area(ctx.global.max_message_size);
    // [状態] - TCP_BIDIR で物理パスと論理接続が成立しているものとする。
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.compress_buf_size = compress_area.size();
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 接続の確認と登録の間にある cplat_compress() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_compress() の中で接続を終わらせ、圧縮が有利でない結果を返す。
    EXPECT_CALL(mock_log, cplat_compress(_, _, _, _))
        .WillOnce(
            [&](uint8_t *, size_t *, const uint8_t *, size_t)
            {
                potr_internal_send_queue_end_connection(&ctx.send_queue);
                return CPLAT_ERR_BUFFER_TOO_SMALL;
            });

    // Act
    // [手順] - POTR_SEND_COMPRESS を指定して potr_service_send() を呼び出す。
    const int actual_ret =
        potr_service_send(handle, POTR_PEER_NA, payload, strlen(payload), POTR_SEND_COMPRESS, nullptr);
    const potr_internal_payload_elem elem = popQueuedElem(); // [サブ手順参照 名前=potrServiceSendTest.popQueuedElem]

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 戻り値が POTR_OK であること。
    // [確認_異常系] - 登録したデータの世代が、いまの世代と異なること。(送信スレッドが、次の接続へ送らずに捨てることの確認)
    EXPECT_NE(potr_internal_send_queue_drop_epoch(&ctx.send_queue), elem.peer_drop_epoch);
}
// [サブ手順参照 名前=potrServiceSendTest.TearDown]
