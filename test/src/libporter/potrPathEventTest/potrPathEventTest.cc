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
#include <porter/potr_path_event.h>

#include <string.h>
#include <thread>

using namespace testing;

struct CapturedEvent
{
    potr_peer_id peer_id;
    potr_event event;
    uint32_t _pad;
    size_t size;
    int path_states[POTR_MAX_PATH];
};

static CapturedEvent s_events[8];
static int s_event_count;

// [サブ手順 名前=potrPathEventTest.capture_callback]
static void capture_callback(int64_t service_id, potr_peer_id peer_id, potr_event event, const void *data, size_t size)
{
    CapturedEvent *entry = &s_events[s_event_count++];

    EXPECT_EQ(42, service_id); // [確認_正常系] - callback に渡す service_id が 42 であること。
    entry->peer_id = peer_id;
    entry->event = event;
    entry->size = size;
    memset(entry->path_states, 0, sizeof(entry->path_states));

    if ((event == POTR_EVENT_PATH_CONNECTED || event == POTR_EVENT_PATH_DISCONNECTED) && data != nullptr)
    {
        memcpy(entry->path_states, data, sizeof(entry->path_states));
    }
}
// [サブ手順終了]

class potrPathEventTest : public Test
{
  protected:
    // [サブ手順 名前=potrPathEventTest.SetUp]
    void SetUp() override
    {
        memset(&ctx, 0, sizeof(ctx));
        memset(&peer, 0, sizeof(peer));
        memset(s_events, 0, sizeof(s_events));
        s_event_count = 0;

        ctx.service.service_id = 42;
        ctx.callback = capture_callback;
        peer.peer_id = 7;
    }
    // [サブ手順終了]

    potr_context ctx;
    potr_internal_peer_context peer;
};

// service 接続時に path 状態を同期してイベントを準備し、
// callback 発行時に各 path の PATH_CONNECTED が CONNECTED より先に通知されることの確認
// [サブ手順参照 名前=potrPathEventTest.SetUp]
TEST_F(potrPathEventTest, service_connect_emits_paths_before_connected)
{
    // Arrange
    potr_internal_prepared_path_events prepared;
    int next_states[POTR_MAX_PATH] = {1, 0, 1, 0}; // [状態] - path 0 と 2 が接続へ遷移する次状態を用意する。

    // Pre-Assert

    // Act
    // [手順] - 接続へ遷移する次状態を指定して potr_internal_sync_service_path_state_locked() を呼び出す。
    potr_internal_sync_service_path_state_locked(&ctx, next_states, &prepared);

    // Assert
    EXPECT_EQ(2, prepared.changed_count);    // [確認_正常系] - prepared.changed_count が 2 であること。
    EXPECT_EQ(0, prepared.changed_paths[0]); // [確認_正常系] - prepared.changed_paths[0] が 0 であること。

    // [確認_正常系] - prepared.changed_events[0] が POTR_EVENT_PATH_CONNECTED であること。
    EXPECT_EQ(POTR_EVENT_PATH_CONNECTED, prepared.changed_events[0]);
    EXPECT_EQ(2, prepared.changed_paths[1]); // [確認_正常系] - prepared.changed_paths[1] が 2 であること。

    // [確認_正常系] - prepared.changed_events[1] が POTR_EVENT_PATH_CONNECTED であること。
    EXPECT_EQ(POTR_EVENT_PATH_CONNECTED, prepared.changed_events[1]);

    // [確認_正常系] - prepared.session_event が POTR_EVENT_CONNECTED であること。
    EXPECT_EQ(POTR_EVENT_CONNECTED, prepared.session_event);

    // [確認_正常系] - ctx.health_alive を読み取った cplat_atomic_load_i32() の戻り値が 1 であること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(1, ctx.path_logical_alive[0]); // [確認_正常系] - ctx.path_logical_alive[0] が 1 であること。
    EXPECT_EQ(1, ctx.path_logical_alive[2]); // [確認_正常系] - ctx.path_logical_alive[2] が 1 であること。

    // Act_2
    // [手順] - 準備済みイベントを指定して potr_internal_emit_service_path_events_locked() を呼び出す。
    potr_internal_emit_service_path_events_locked(&ctx, &prepared);

    // Assert_2
    EXPECT_EQ(3, s_event_count);                  // [確認_正常系] - s_event_count が 3 であること。
    EXPECT_EQ(POTR_PEER_NA, s_events[0].peer_id); // [確認_正常系] - s_events[0].peer_id が POTR_PEER_NA であること。

    // [確認_正常系] - s_events[0].event が POTR_EVENT_PATH_CONNECTED であること。
    EXPECT_EQ(POTR_EVENT_PATH_CONNECTED, s_events[0].event);
    EXPECT_EQ(0U, s_events[0].size);          // [確認_正常系] - s_events[0].size が 0U であること。
    EXPECT_EQ(1, s_events[0].path_states[0]); // [確認_正常系] - s_events[0].path_states[0] が 1 であること。
    EXPECT_EQ(1, s_events[0].path_states[2]); // [確認_正常系] - s_events[0].path_states[2] が 1 であること。

    // [確認_正常系] - s_events[1].event が POTR_EVENT_PATH_CONNECTED であること。
    EXPECT_EQ(POTR_EVENT_PATH_CONNECTED, s_events[1].event);
    EXPECT_EQ(2U, s_events[1].size);          // [確認_正常系] - s_events[1].size が 2U であること。
    EXPECT_EQ(1, s_events[1].path_states[0]); // [確認_正常系] - s_events[1].path_states[0] が 1 であること。
    EXPECT_EQ(1, s_events[1].path_states[2]); // [確認_正常系] - s_events[1].path_states[2] が 1 であること。

    // [確認_正常系] - s_events[2].event が POTR_EVENT_CONNECTED であること。
    EXPECT_EQ(POTR_EVENT_CONNECTED, s_events[2].event);
}

static const potr_context *s_probe_ctx;
static int s_probe_same_thread;
static int s_probe_other_thread;

// [サブ手順 名前=potrPathEventTest.probe_callback]
static void probe_callback(int64_t service_id, potr_peer_id peer_id, potr_event event, const void *data, size_t size)
{
    (void)service_id;
    (void)peer_id;
    (void)event;
    (void)data;
    (void)size;
    s_probe_same_thread = potr_internal_in_own_callback(s_probe_ctx);

    // [手順] - コールバックを実行中のスレッドで potr_internal_in_own_callback() を呼び出す。
    std::thread other([] { s_probe_other_thread = potr_internal_in_own_callback(s_probe_ctx); });

    // [手順] - 別のスレッドで potr_internal_in_own_callback() を呼び出す。
    other.join();
}
// [サブ手順終了]

// コールバック実行中のスレッドだけが、そのコンテキストのコールバック内と判定されることの確認
// [サブ手順参照 名前=potrPathEventTest.SetUp]
TEST_F(potrPathEventTest, in_own_callback_is_true_only_on_callback_thread)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_context other_ctx;
    memset(&other_ctx, 0, sizeof(other_ctx));
    ctx.callback = probe_callback; // [状態] - 判定結果を記録するコールバックを設定する。
    s_probe_ctx = &ctx;
    s_probe_same_thread = -1;
    s_probe_other_thread = -1;

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrPathEventTest.probe_callback]
    // [手順] - potr_internal_callback_emit_locked() でコールバックを発火する。
    potr_internal_callback_emit_locked(&ctx, POTR_PEER_NA, POTR_EVENT_CONNECTED, nullptr, 0);

    // Assert
    EXPECT_EQ(1, s_probe_same_thread);  // [確認_正常系] - コールバック実行中のスレッドでは 1 であること。
    EXPECT_EQ(0, s_probe_other_thread); // [確認_正常系] - 別のスレッドでは 0 であること。
    EXPECT_EQ(0, potr_internal_in_own_callback(&ctx)); // [確認_正常系] - コールバック復帰後は 0 であること。

    // [確認_正常系] - コールバックを発火していないコンテキストでは 0 であること。
    EXPECT_EQ(0, potr_internal_in_own_callback(&other_ctx));
    EXPECT_EQ(0, potr_internal_in_own_callback(nullptr)); // [確認_異常系] - NULL では 0 であること。
}

// peer 切断時に全 path 状態を同期して切断イベントを準備し、
// callback 発行時に全 path の PATH_DISCONNECTED が DISCONNECTED より先に通知されることの確認
// [サブ手順参照 名前=potrPathEventTest.SetUp]
TEST_F(potrPathEventTest, peer_disconnect_emits_all_paths_before_disconnected)
{
    // Arrange
    potr_internal_prepared_path_events prepared;
    int next_states[POTR_MAX_PATH] = {0, 0, 0, 0}; // [状態] - 全 path が切断へ遷移する次状態を用意する。

    cplat_atomic_store_i32(&peer.health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    peer.path_logical_alive[1] = 1;
    peer.path_logical_alive[3] = 1; // [状態] - peer 7 を path 1 と 3 が接続済みの状態とする。

    // Pre-Assert

    // Act
    // [手順] - 切断へ遷移する次状態を指定して potr_internal_sync_peer_path_state_locked() を呼び出す。
    potr_internal_sync_peer_path_state_locked(&peer, next_states, &prepared);

    // Assert
    EXPECT_EQ(2, prepared.changed_count);    // [確認_正常系] - prepared.changed_count が 2 であること。
    EXPECT_EQ(1, prepared.changed_paths[0]); // [確認_正常系] - prepared.changed_paths[0] が 1 であること。

    // [確認_正常系] - prepared.changed_events[0] が POTR_EVENT_PATH_DISCONNECTED であること。
    EXPECT_EQ(POTR_EVENT_PATH_DISCONNECTED, prepared.changed_events[0]);
    EXPECT_EQ(3, prepared.changed_paths[1]); // [確認_正常系] - prepared.changed_paths[1] が 3 であること。

    // [確認_正常系] - prepared.changed_events[1] が POTR_EVENT_PATH_DISCONNECTED であること。
    EXPECT_EQ(POTR_EVENT_PATH_DISCONNECTED, prepared.changed_events[1]);

    // [確認_正常系] - prepared.session_event が POTR_EVENT_DISCONNECTED であること。
    EXPECT_EQ(POTR_EVENT_DISCONNECTED, prepared.session_event);

    // [確認_正常系] - peer.health_alive を読み取った cplat_atomic_load_i32() の戻り値が 0 であること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&peer.health_alive, CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(0, peer.path_logical_alive[1]); // [確認_正常系] - peer.path_logical_alive[1] が 0 であること。
    EXPECT_EQ(0, peer.path_logical_alive[3]); // [確認_正常系] - peer.path_logical_alive[3] が 0 であること。

    // Act_2
    // [サブ手順参照 名前=potrPathEventTest.capture_callback 回数=3]
    // [手順] - 準備済みイベントを指定して potr_internal_emit_peer_path_events_locked() を呼び出す。
    potr_internal_emit_peer_path_events_locked(&ctx, &peer, &prepared);

    // Assert_2
    EXPECT_EQ(3, s_event_count);                     // [確認_正常系] - s_event_count が 3 であること。
    EXPECT_EQ((potr_peer_id)7, s_events[0].peer_id); // [確認_正常系] - s_events[0].peer_id が 7 であること。

    // [確認_正常系] - s_events[0].event が POTR_EVENT_PATH_DISCONNECTED であること。
    EXPECT_EQ(POTR_EVENT_PATH_DISCONNECTED, s_events[0].event);
    EXPECT_EQ(1U, s_events[0].size); // [確認_正常系] - s_events[0].size が 1U であること。

    // [確認_正常系] - s_events[1].event が POTR_EVENT_PATH_DISCONNECTED であること。
    EXPECT_EQ(POTR_EVENT_PATH_DISCONNECTED, s_events[1].event);
    EXPECT_EQ(3U, s_events[1].size); // [確認_正常系] - s_events[1].size が 3U であること。

    // [確認_正常系] - s_events[2].event が POTR_EVENT_DISCONNECTED であること。
    EXPECT_EQ(POTR_EVENT_DISCONNECTED, s_events[2].event);
    EXPECT_EQ((potr_peer_id)7, s_events[2].peer_id); // [確認_正常系] - s_events[2].peer_id が 7 であること。
}

// 全経路を切断へ同期した直後に再度全 0 で同期しても、DISCONNECTED を二重に発行しないことの確認
// [サブ手順参照 名前=potrPathEventTest.SetUp]
TEST_F(potrPathEventTest, service_disconnect_repeated_zero_sync_does_not_emit_duplicate)
{
    // Arrange
    potr_internal_prepared_path_events first_prepared;
    potr_internal_prepared_path_events second_prepared;
    int next_states[POTR_MAX_PATH] = {0, 0, 0, 0}; // [状態] - 全経路を切断する次状態を用意する。

    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.path_logical_alive[0] = 1; // [状態] - 経路 0 のみ接続済みのサービスを用意する。

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrPathEventTest.capture_callback 回数=2]
    potr_internal_sync_service_path_state_locked(&ctx, next_states, &first_prepared);

    // [手順] - 経路同期での全経路切断に続けて、全経路切断の同期をもう一度実行する。
    potr_internal_emit_service_path_events_locked(&ctx, &first_prepared);
    potr_internal_sync_service_path_state_locked(&ctx, next_states, &second_prepared);
    potr_internal_emit_service_path_events_locked(&ctx, &second_prepared);

    // Assert
    EXPECT_EQ(1, first_prepared.changed_count); // [確認_正常系] - 1 回目の同期で経路変化が 1 件記録されること。

    // [確認_正常系] - 1 回目の同期でセッション切断イベントが記録されること。
    EXPECT_EQ(POTR_EVENT_DISCONNECTED, first_prepared.session_event);
    EXPECT_EQ(0, second_prepared.changed_count); // [確認_正常系] - 2 回目の同期で経路変化が 0 件であること。
    EXPECT_EQ(0, second_prepared.session_event); // [確認_正常系] - 2 回目の同期でセッション イベントが 0 であること。

    // [確認_正常系] - 発行された通知の総数が PATH_DISCONNECTED と DISCONNECTED の 2 件だけであること。
    EXPECT_EQ(2, s_event_count);

    // [確認_正常系] - 1 件目の通知が POTR_EVENT_PATH_DISCONNECTED であること。
    EXPECT_EQ(POTR_EVENT_PATH_DISCONNECTED, s_events[0].event);

    // [確認_正常系] - 2 件目の通知が POTR_EVENT_DISCONNECTED であること。
    EXPECT_EQ(POTR_EVENT_DISCONNECTED, s_events[1].event);
}

// サービス全体が切断になったときだけ、送信の速さの制限の残量を待っている送信スレッドを起こすことの確認
// potr-req: id=POTR-DELIVERY-FUNC-010; uuid=9c2e3912-5eb9-4657-989f-b3d5717f0f7d
TEST_F(potrPathEventTest, service_disconnect_wakes_send_thread)
{
    // Arrange
    // [サブ手順参照 名前=potrPathEventTest.SetUp]
    NiceMock<Mock_porter> mock_porter;
    potr_internal_prepared_path_events prepared = {};
    int woken = 0;
    int next_states[POTR_MAX_PATH] = {1, 1}; // [状態] - 2 経路を接続した状態から始める。

    // [状態] - potr_internal_send_queue_wake_flow() の呼び出しの回数を woken に数えるように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_wake_flow(&ctx.send_queue))
        .WillByDefault([&woken](potr_internal_send_queue *) { woken++; });

    // Pre-Assert

    // Act
    potr_internal_sync_service_path_state_locked(&ctx, next_states, &prepared); // [手順] - 2 経路を接続する。
    next_states[0] = 0;
    potr_internal_sync_service_path_state_locked(&ctx, next_states, &prepared); // [手順] - 経路 0 だけを切断する。
    const int woken_by_path = woken;
    next_states[1] = 0;
    potr_internal_sync_service_path_state_locked(&ctx, next_states, &prepared); // [手順] - 経路 1 も切断する。

    // Assert
    EXPECT_EQ(0, woken_by_path); // [確認_正常系] - 一部の経路の切断では、起こさないこと。
    EXPECT_EQ(1, woken);         // [確認_正常系] - すべての経路が切断されたときに、1 回だけ起こすこと。
}
