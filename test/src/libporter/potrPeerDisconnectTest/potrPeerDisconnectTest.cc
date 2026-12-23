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

#if defined(PLATFORM_LINUX)
    #include <pthread.h>
#endif /* PLATFORM_LINUX */
#include <string.h>

using namespace testing;

/* コールバック キャプチャ */
struct CallbackCapture
{
    struct Entry
    {
        int64_t service_id;
        potr_peer_id peer_id;
        potr_event event;
        uint32_t _pad;
        size_t size;
        int path_states[POTR_MAX_PATH];
    } entries[8];
    size_t count;
};

static CallbackCapture s_cb;

static void mock_callback(int64_t service_id, potr_peer_id peer_id, potr_event event, const void *data, size_t size)
{
    CallbackCapture::Entry *entry = &s_cb.entries[s_cb.count++];

    entry->service_id = service_id;
    entry->peer_id = peer_id;
    entry->event = event;
    entry->size = size;
    memset(entry->path_states, 0, sizeof(entry->path_states));
    if ((event == POTR_EVENT_PATH_CONNECTED || event == POTR_EVENT_PATH_DISCONNECTED) && data != nullptr)
    {
        memcpy(entry->path_states, data, sizeof(entry->path_states));
    }
}

class potrPeerDisconnectTest : public Test
{
  protected:
    // [サブ手順 名前=potrPeerDisconnectTest.SetUp]
    void SetUp() override
    {
        memset(&ctx, 0, sizeof(ctx));
        // [状態確認] - potr_internal_handle_prepare() が成功すること。
        ASSERT_EQ(POTR_OK, potr_internal_handle_prepare(&ctx));
        handle = potr_internal_handle_public(&ctx);
        cplat_local_lock_create(&ctx.peers_mutex);
        cplat_local_lock_create(&ctx.callback_mutex);
        ctx.service.service_id = 42;

        memset(&peer_ctx, 0, sizeof(peer_ctx));
        peer_ctx.peer_id = 1;

        memset(&s_cb, 0, sizeof(s_cb));

        resetTraceLevel();
        setTraceLevel("cplat_tracer_writef_at", TRACE_INFO);
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrPeerDisconnectTest.TearDown]
    void TearDown() override
    {
        potr_internal_handle_discard(&ctx);
        cplat_local_lock_dispose(ctx.peers_mutex);
        cplat_local_lock_dispose(ctx.callback_mutex);
    }
    // [サブ手順終了]

    potr_context *handle = nullptr;
    potr_context ctx;
    potr_internal_peer_context peer_ctx; /* potr_internal_peer_find_by_id が返す実体 */
};

/* ---------- 異常系 ---------- */

// ハンドルが NULL の場合に POTR_ERR_INVALID_ARGUMENT を返すことの確認
// [サブ手順参照 名前=potrPeerDisconnectTest.SetUp]
TEST_F(potrPeerDisconnectTest, handle_null)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;

    // Pre-Assert
    EXPECT_CALL(mock_log, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, nullptr,
                                                 AllOf(HasSubstr("potr_peer_disconnect.c"),
                                                       HasSubstr("handle is NULL"))))
        .Times(
            1); // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が CPLAT_TRACE_LEVEL_ERROR、nullptr、"potr_peer_disconnect.c" を含み "handle is NULL" を含む文字列を指定して 1 回呼び出されること。

    // Act
    int actual_ret =
        potr_peer_disconnect(nullptr, 1); // [手順] - handle に nullptr を指定して potr_peer_disconnect() を呼び出す。

    // Assert
    // [確認_異常系] - handle が nullptr の場合に potr_peer_disconnect() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, actual_ret);
}
// [サブ手順参照 名前=potrPeerDisconnectTest.TearDown]

// peer_id に POTR_PEER_NA を指定した場合に POTR_ERR_INVALID_ARGUMENT を返すことの確認
// [サブ手順参照 名前=potrPeerDisconnectTest.SetUp]
TEST_F(potrPeerDisconnectTest, peer_id_na)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;

    // Pre-Assert
    EXPECT_CALL(mock_log, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, nullptr,
                                                 AllOf(HasSubstr("potr_peer_disconnect.c"),
                                                       HasSubstr("invalid peer_id"))))
        .Times(
            1); // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が CPLAT_TRACE_LEVEL_ERROR、nullptr、"potr_peer_disconnect.c" を含み "invalid peer_id" を含む文字列を指定して 1 回呼び出されること。

    // Act
    int actual_ret = potr_peer_disconnect(
        handle, POTR_PEER_NA); // [手順] - peer_id に POTR_PEER_NA を指定して potr_peer_disconnect() を呼び出す。

    // Assert
    // [確認_異常系] - peer_id に POTR_PEER_NA を指定した場合に potr_peer_disconnect() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, actual_ret);
}
// [サブ手順参照 名前=potrPeerDisconnectTest.TearDown]

// peer_id に POTR_PEER_ALL を指定した場合に POTR_ERR_INVALID_ARGUMENT を返すことの確認
// [サブ手順参照 名前=potrPeerDisconnectTest.SetUp]
TEST_F(potrPeerDisconnectTest, peer_id_all)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;

    // Pre-Assert
    EXPECT_CALL(mock_log, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, nullptr,
                                                 AllOf(HasSubstr("potr_peer_disconnect.c"),
                                                       HasSubstr("invalid peer_id"))))
        .Times(
            1); // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が CPLAT_TRACE_LEVEL_ERROR、nullptr、"potr_peer_disconnect.c" を含み "invalid peer_id" を含む文字列を指定して 1 回呼び出されること。

    // Act
    int actual_ret = potr_peer_disconnect(
        handle, POTR_PEER_ALL); // [手順] - peer_id に POTR_PEER_ALL を指定して potr_peer_disconnect() を呼び出す。

    // Assert
    // [確認_異常系] - peer_id に POTR_PEER_ALL を指定した場合に potr_peer_disconnect() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, actual_ret);
}
// [サブ手順参照 名前=potrPeerDisconnectTest.TearDown]

// N:1 モードでない場合に POTR_ERR_UNSUPPORTED を返すことの確認
// [サブ手順参照 名前=potrPeerDisconnectTest.SetUp]
TEST_F(potrPeerDisconnectTest, not_multi_peer)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    ctx.is_multi_peer = 0; // [状態] - N:1 モードでない (is_multi_peer=0) に設定する。

    // Pre-Assert
    EXPECT_CALL(mock_log, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, nullptr,
                                                 AllOf(HasSubstr("potr_peer_disconnect.c"),
                                                       HasSubstr("not in N:1 mode"))))
        .Times(
            1); // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が CPLAT_TRACE_LEVEL_ERROR、nullptr、"potr_peer_disconnect.c" を含み "not in N:1 mode" を含む文字列を指定して 1 回呼び出されること。

    // Act
    int actual_ret =
        potr_peer_disconnect(handle, 1); // [手順] - is_multi_peer=0 の状態で potr_peer_disconnect() を呼び出す。

    // Assert
    // [確認_異常系] - N:1 モードでない場合に potr_peer_disconnect() の戻り値が POTR_ERR_UNSUPPORTED であること。
    EXPECT_EQ(POTR_ERR_UNSUPPORTED, actual_ret);
}
// [サブ手順参照 名前=potrPeerDisconnectTest.TearDown]

// 指定した peer_id のピアが存在しない場合に POTR_ERR_NOT_FOUND を返すことの確認
// [サブ手順参照 名前=potrPeerDisconnectTest.SetUp]
TEST_F(potrPeerDisconnectTest, peer_not_found)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    ctx.is_multi_peer = 1; // [状態] - N:1 モードに設定する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_peer_find_by_id() が &ctx、99 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_peer_find_by_id() から nullptr を返す。
    EXPECT_CALL(mock_peer_table, potr_internal_peer_find_by_id(&ctx, (potr_peer_id)99)).WillOnce(Return(nullptr));

    EXPECT_CALL(mock_log, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, nullptr,
                                                 AllOf(HasSubstr("potr_peer_disconnect.c"),
                                                       HasSubstr("not found"))))
        .Times(
            1); // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が CPLAT_TRACE_LEVEL_ERROR、nullptr、"potr_peer_disconnect.c" を含み "not found" を含む文字列を指定して 1 回呼び出されること。

    // Act
    int actual_ret = potr_peer_disconnect(
        handle, 99); // [手順] - 存在しない peer_id に 99 を指定して potr_peer_disconnect() を呼び出す。

    // Assert
    // [確認_異常系] - 指定した peer_id が存在しない場合に potr_peer_disconnect() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, actual_ret);
}
// [サブ手順参照 名前=potrPeerDisconnectTest.TearDown]

// unicast_raw_group の個別切断が POTR_ERR_UNSUPPORTED を返し、相手の状態を変えないことの確認 (AC-11)
// [サブ手順参照 名前=potrPeerDisconnectTest.SetUp]
TEST_F(potrPeerDisconnectTest, raw_group_is_unsupported_and_keeps_peer)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    ctx.is_multi_peer = 1; // [状態] - 通信種別を unicast_raw_group にする。
    ctx.callback = mock_callback;
    peer_ctx.active = 1;
    peer_ctx.is_fixed = 1;
    peer_ctx.peer_session_known = 1;
    peer_ctx.send_drop_epoch = 3U;
    cplat_atomic_store_i32(&peer_ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    // [状態] - 接続中の固定の相手 (peer_id 1) を用意する。
    ON_CALL(mock_peer_table, potr_internal_peer_find_by_id(&ctx, (potr_peer_id)1))
        .WillByDefault(Return(
            &peer_ctx)); // [状態] - &ctx、1 を指定した potr_internal_peer_find_by_id() から &peer_ctx を返すように既定動作を設定する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_group_send_fin_to_peer() が呼び出されないこと。
    EXPECT_CALL(mock_peer_table, potr_internal_group_send_fin_to_peer(_, _)).Times(0);
    // [Pre-Assert確認_異常系] - potr_internal_group_mark_fixed_released() が呼び出されないこと。
    EXPECT_CALL(mock_peer_table, potr_internal_group_mark_fixed_released(_, _, _, _)).Times(0);
    // [Pre-Assert確認_異常系] - potr_internal_peer_release_recv_state() が呼び出されないこと。
    EXPECT_CALL(mock_peer_table, potr_internal_peer_release_recv_state(_)).Times(0);
    // [Pre-Assert確認_異常系] - potr_internal_peer_free() が呼び出されないこと。
    EXPECT_CALL(mock_peer_table, potr_internal_peer_free(_, _)).Times(0);

    // Act
    int actual_ret =
        potr_peer_disconnect(handle, 1); // [手順] - 接続中の相手を指定して potr_peer_disconnect() を呼び出す。

    // Assert
    // [確認_異常系] - potr_peer_disconnect() の戻り値が POTR_ERR_UNSUPPORTED であること。
    EXPECT_EQ(POTR_ERR_UNSUPPORTED, actual_ret);
    // [確認_異常系] - peer_ctx.send_drop_epoch が 3 であること。(未送信のデータを捨てないことの確認)
    EXPECT_EQ(3U, peer_ctx.send_drop_epoch);
    // [確認_異常系] - peer_ctx.health_alive が 1 であること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&peer_ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(0U, s_cb.count); // [確認_異常系] - s_cb.count が 0 であること。(切断を通知しないことの確認)
}
// [サブ手順参照 名前=potrPeerDisconnectTest.TearDown]

/* ---------- 正常系 ---------- */

// ピアが存在し health_alive=1 の場合に切断処理とコールバック発火が行われることの確認
// [サブ手順参照 名前=potrPeerDisconnectTest.SetUp]
TEST_F(potrPeerDisconnectTest, normal_with_callback)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    ctx.is_multi_peer = 1;        // [状態] - N:1 モードに設定する。
    ctx.callback = mock_callback; // [状態] - 受信コールバックを設定する。
    cplat_atomic_store_i32(&peer_ctx.health_alive, 1,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - ピアを疎通済み状態 (health_alive=1) に設定する。
    peer_ctx.path_logical_alive[0] = 1;
    peer_ctx.path_logical_alive[2] = 1;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_peer_find_by_id() が &ctx、1 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_peer_find_by_id() から、ピア コンテキストを返す。
    EXPECT_CALL(mock_peer_table, potr_internal_peer_find_by_id(&ctx, (potr_peer_id)1)).WillOnce(Return(&peer_ctx));

    EXPECT_CALL(mock_log, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_INFO, nullptr,
                                                 AllOf(HasSubstr("potr_peer_disconnect.c"),
                                                       HasSubstr("disconnecting"))))
        .Times(
            1); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が CPLAT_TRACE_LEVEL_INFO、nullptr、"potr_peer_disconnect.c" を含み "disconnecting" を含む文字列を指定して 1 回呼び出されること。

    EXPECT_CALL(mock_peer_table, potr_internal_peer_send_fin(&ctx, &peer_ctx))
        .Times(
            1); // [Pre-Assert確認_正常系] - potr_internal_peer_send_fin() が &ctx、&peer_ctx を指定して 1 回呼び出されること。

    EXPECT_CALL(mock_peer_table, potr_internal_peer_free(&ctx, &peer_ctx))
        .Times(
            1); // [Pre-Assert確認_正常系] - potr_internal_peer_free() が &ctx、&peer_ctx を指定して 1 回呼び出されること。

    // Act
    int actual_ret = potr_peer_disconnect(handle, 1); // [手順] - 正常な状態で potr_peer_disconnect() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - potr_peer_disconnect() の戻り値が POTR_OK であること。
    // [確認_正常系] - s_cb.count が 3 と一致すること。(PATH_DISCONNECTED が 2 件と DISCONNECTED が 1 件発火したことの確認)
    EXPECT_EQ(static_cast<size_t>(3), s_cb.count);
    EXPECT_EQ(42, s_cb.entries[0].service_id); // [確認_正常系] - s_cb.entries[0].service_id が 42 であること。
    // [確認_正常系] - s_cb.entries[0].peer_id が 1 と一致すること。
    EXPECT_EQ((potr_peer_id)1, s_cb.entries[0].peer_id);
    // [確認_正常系] - s_cb.entries[0].event が POTR_EVENT_PATH_DISCONNECTED であること。
    EXPECT_EQ(POTR_EVENT_PATH_DISCONNECTED, s_cb.entries[0].event);
    // [確認_正常系] - s_cb.entries[0].size が 0U であること。(PATH_DISCONNECTED の対象 path が 0 であることの確認)
    EXPECT_EQ(0U, s_cb.entries[0].size);
    // [確認_正常系] - s_cb.entries[0].path_states[0] が 0 であること。(通知された path 0 が切断であることの確認)
    EXPECT_EQ(0, s_cb.entries[0].path_states[0]);
    // [確認_正常系] - s_cb.entries[0].path_states[2] が 0 であること。(通知された path 2 が切断であることの確認)
    EXPECT_EQ(0, s_cb.entries[0].path_states[2]);
    EXPECT_EQ(42, s_cb.entries[1].service_id); // [確認_正常系] - s_cb.entries[1].service_id が 42 であること。
    // [確認_正常系] - s_cb.entries[1].peer_id が 1 と一致すること。
    EXPECT_EQ((potr_peer_id)1, s_cb.entries[1].peer_id);
    // [確認_正常系] - s_cb.entries[1].event が POTR_EVENT_PATH_DISCONNECTED であること。
    EXPECT_EQ(POTR_EVENT_PATH_DISCONNECTED, s_cb.entries[1].event);
    // [確認_正常系] - s_cb.entries[1].size が 2U であること。(PATH_DISCONNECTED の対象 path が 2 であることの確認)
    EXPECT_EQ(2U, s_cb.entries[1].size);
    // [確認_正常系] - s_cb.entries[1].path_states[0] が 0 であること。(通知された path 0 が切断であることの確認)
    EXPECT_EQ(0, s_cb.entries[1].path_states[0]);
    // [確認_正常系] - s_cb.entries[1].path_states[2] が 0 であること。(通知された path 2 が切断であることの確認)
    EXPECT_EQ(0, s_cb.entries[1].path_states[2]);
    EXPECT_EQ(42, s_cb.entries[2].service_id); // [確認_正常系] - s_cb.entries[2].service_id が 42 であること。
    // [確認_正常系] - s_cb.entries[2].peer_id が 1 と一致すること。
    EXPECT_EQ((potr_peer_id)1, s_cb.entries[2].peer_id);
    // [確認_正常系] - s_cb.entries[2].event が POTR_EVENT_DISCONNECTED であること。
    EXPECT_EQ(POTR_EVENT_DISCONNECTED, s_cb.entries[2].event);
    // [確認_正常系] - s_cb.entries[2].size が 0U であること。(DISCONNECTED が path を伴わないことの確認)
    EXPECT_EQ(0U, s_cb.entries[2].size);
    // [確認_正常系] - peer_ctx.health_alive を読み込んだ cplat_atomic_load_i32() の戻り値が 0 であること。(切断後に health_alive がクリアされたことの確認)
    EXPECT_EQ(0, cplat_atomic_load_i32(&peer_ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    // [確認_正常系] - peer_ctx.path_logical_alive[0] が 0 であること。(切断後の path 0 の論理状態が切断であることの確認)
    EXPECT_EQ(0, peer_ctx.path_logical_alive[0]);
    // [確認_正常系] - peer_ctx.path_logical_alive[2] が 0 であること。(切断後の path 2 の論理状態が切断であることの確認)
    EXPECT_EQ(0, peer_ctx.path_logical_alive[2]);
}
// [サブ手順参照 名前=potrPeerDisconnectTest.TearDown]

// コールバック内の切断も通常のピア検証へ進むことの確認
// [サブ手順参照 名前=potrPeerDisconnectTest.SetUp]
TEST_F(potrPeerDisconnectTest, own_callback_uses_normal_peer_validation)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    ctx.is_multi_peer = 1; // [状態] - N:1 モードとする。
    // [状態] - 自サービスのコールバック内として応答する。
    ON_CALL(mock_peer_table, potr_internal_in_own_callback(&ctx)).WillByDefault(Return(1));
    // [状態] - 指定ピアは切断済みとする。
    ON_CALL(mock_peer_table, potr_internal_peer_find_by_id(&ctx, 1U)).WillByDefault(Return(nullptr));
    // Pre-Assert
    // Act
    int ret = potr_peer_disconnect(handle, 1U); // [手順] - コールバック内から切断する。
    // Assert
    EXPECT_EQ(POTR_ERR_NOT_FOUND, ret); // [確認_異常系] - 再入拒否ではなくピアの不在を返すこと。
}
// [サブ手順参照 名前=potrPeerDisconnectTest.TearDown]
/* ---------- 正常系 (切断済みピア) ---------- */

// ピアが存在し health_alive=0 の場合に切断処理のみ行われコールバックが発火しないことの確認
// [サブ手順参照 名前=potrPeerDisconnectTest.SetUp]
TEST_F(potrPeerDisconnectTest, normal_health_dead)
{
    // Arrange
    NiceMock<Mock_cplat> mock_log;
    NiceMock<Mock_porter> mock_peer_table;
    ctx.is_multi_peer = 1;        // [状態] - N:1 モードに設定する。
    ctx.callback = mock_callback; // [状態] - 受信コールバックを設定する。
    cplat_atomic_store_i32(&peer_ctx.health_alive, 0,
                           CPLAT_MEMORY_ORDER_RELAXED); // [状態] - ピアを切断済み状態 (health_alive=0) に設定する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_peer_find_by_id() が &ctx、1 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_peer_find_by_id() から、ピア コンテキストを返す。
    EXPECT_CALL(mock_peer_table, potr_internal_peer_find_by_id(&ctx, (potr_peer_id)1)).WillOnce(Return(&peer_ctx));

    EXPECT_CALL(mock_peer_table, potr_internal_peer_send_fin(&ctx, &peer_ctx))
        .Times(
            1); // [Pre-Assert確認_正常系] - potr_internal_peer_send_fin() が &ctx、&peer_ctx を指定して 1 回呼び出されること。

    EXPECT_CALL(mock_peer_table, potr_internal_peer_free(&ctx, &peer_ctx))
        .Times(
            1); // [Pre-Assert確認_正常系] - potr_internal_peer_free() が &ctx、&peer_ctx を指定して 1 回呼び出されること。

    // Act
    int actual_ret =
        potr_peer_disconnect(handle, 1); // [手順] - health_alive=0 の状態で potr_peer_disconnect() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - potr_peer_disconnect() の戻り値が POTR_OK であること。
    // [確認_正常系] - s_cb.count が 0 と一致すること。(health_alive が 0 のためコールバックが発火しないことの確認)
    EXPECT_EQ(static_cast<size_t>(0), s_cb.count);
}
// [サブ手順参照 名前=potrPeerDisconnectTest.TearDown]
