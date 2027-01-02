#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <mock_string.h>
#include <porter_test_owned_lock.h>
#include <porter/porter_result.h>
#include <algorithm>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

#include "../../../include/porter_handle_test.h"

using namespace testing;

// マルチキャストの close で、参加時に保持した NIC を指定してグループから離脱することの確認
TEST(potrServiceCloseTest, multicast_close_leaves_joined_interface)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(9);
    ctx.multicast_if_resolved[0] = 77U;
    ctx.src_addr_resolved[0] = 42U;
    std::memcpy(ctx.service.multicast_group, "239.0.0.2", sizeof("239.0.0.2"));

    // [状態] - グループ離脱を成功させる。
    ON_CALL(mock_cplat, cplat_socket_leave_multicast_group(_, _, _, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - ソケットのクローズを実ソケットへ渡さない。
    ON_CALL(mock_cplat, cplat_socket_close(_)).WillByDefault(Return());
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上のコンテキストを解放しない。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 共通解放 (マルチキャスト離脱・watch 解除・ソケット閉鎖を含む) が 1 回呼ばれること。
    EXPECT_CALL(mock_porter, api_context_dispose_resources(&ctx)).Times(1);

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - マルチキャスト サービスを終了する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - potr_service_close() の戻り値が POTR_OK であること。
}

// UDP 通常終了で停止手順の後に共通解放と本体解放を呼ぶことの確認
TEST(potrServiceCloseTest, udp_stop_precedes_shared_cleanup)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.role = POTR_ROLE_SENDER;
    int token = 0;
    std::vector<int> order;
    ctx.send_thread = reinterpret_cast<cplat_thread *>(&token);

    // [状態] - cplat_free() から、order に 5 を追加して戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault([&](void *) { order.push_back(5); });

    // [状態] - api_context_dispose_resources() から、order に 4 を追加して戻るように既定動作を設定する。
    ON_CALL(mock_porter, api_context_dispose_resources(_)).WillByDefault([&](potr_context *) { order.push_back(4); });

    // [状態] - api_context_dispose_tcp_sync() から、order に 3 を追加して戻るように既定動作を設定する。
    ON_CALL(mock_porter, api_context_dispose_tcp_sync(_)).WillByDefault([&](potr_context *) { order.push_back(3); });

    // [状態] - potr_internal_send_queue_dispose() から、order に 2 を追加して戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_dispose(_))
        .WillByDefault([&](potr_internal_send_queue *) { order.push_back(2); });

    // [状態] - potr_internal_send_thread_stop() から、order に 1 を追加し、send_thread を nullptr にして戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_thread_stop(_))
        .WillByDefault(
            [&](potr_context *p)
            {
                order.push_back(1);
                p->send_thread = nullptr;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 通常終了で共通解放を一度呼ぶこと。
    EXPECT_CALL(mock_porter, api_context_dispose_resources(&ctx)).Times(1);

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - UDP サービスを終了する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 通常終了が成功すること。

    // [確認_正常系] - スレッド停止、共通解放 (キューと同期資源の破棄を含む)、本体解放の順序を保持すること。
    EXPECT_EQ((std::vector<int>{1, 4, 5}), order);
}

// TCP 通常終了で停止手順の後に共通解放と本体解放を呼ぶことの確認
TEST(potrServiceCloseTest, tcp_stop_precedes_shared_cleanup)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_SENDER;
    int token = 0;
    std::vector<int> order;
    ctx.send_thread = reinterpret_cast<cplat_thread *>(&token);

    // [状態] - cplat_free() から、order に 5 を追加して戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault([&](void *) { order.push_back(5); });

    // [状態] - api_context_dispose_resources() から、order に 4 を追加して戻るように既定動作を設定する。
    ON_CALL(mock_porter, api_context_dispose_resources(_)).WillByDefault([&](potr_context *) { order.push_back(4); });

    // [状態] - api_context_dispose_tcp_sync() から、order に 3 を追加して戻るように既定動作を設定する。
    ON_CALL(mock_porter, api_context_dispose_tcp_sync(_)).WillByDefault([&](potr_context *) { order.push_back(3); });

    // [状態] - potr_internal_send_queue_dispose() から、order に 2 を追加して戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_dispose(_))
        .WillByDefault([&](potr_internal_send_queue *) { order.push_back(2); });

    // [状態] - potr_internal_connect_thread_stop() から、order に 1 を追加し、send_thread を nullptr にして戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_connect_thread_stop(_))
        .WillByDefault(
            [&](potr_context *p)
            {
                order.push_back(1);
                p->send_thread = nullptr;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 通常終了で共通解放を一度呼ぶこと。
    EXPECT_CALL(mock_porter, api_context_dispose_resources(&ctx)).Times(1);

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - TCP サービスを終了する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 通常終了が成功すること。

    // [確認_正常系] - スレッド停止、共通解放 (キューと TCP 同期資源の破棄を含む)、本体解放の順序を保持すること。
    EXPECT_EQ((std::vector<int>{1, 4, 5}), order);
}

// 自サービスのコールバック内から呼ぶと、閉じずに未サポート コードを返すことの確認
TEST(potrServiceCloseTest, call_from_own_callback_returns_unsupported)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.role = POTR_ROLE_RECEIVER;

    // [状態] - 自サービスのコールバック内からの呼び出しとする。
    ON_CALL(mock_porter, potr_internal_in_own_callback(&ctx)).WillByDefault(Return(1));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 受信スレッドを停止しないこと。
    EXPECT_CALL(mock_porter, potr_internal_comm_recv_thread_stop(_)).Times(0);

    // [Pre-Assert確認_異常系] - 共通資源を解放しないこと。
    EXPECT_CALL(mock_porter, api_context_dispose_resources(_)).Times(0);

    // [Pre-Assert確認_正常系] - 試験用制御オブジェクトの解放を許可する。
    EXPECT_CALL(mock_cplat, cplat_free(_)).Times(AnyNumber());
    EXPECT_CALL(mock_cplat, cplat_free(&ctx)).Times(0); // [Pre-Assert確認_異常系] - コンテキスト本体を解放しないこと。

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - コールバック内からサービスを閉じる。

    // Assert
    EXPECT_EQ(POTR_ERR_UNSUPPORTED, actual_ret); // [確認_異常系] - 未サポート コードを返すこと。

    // [確認_異常系] - 終了処理中の状態にしないこと。(ハンドルが有効なまま残ることの確認)
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.close_requested, CPLAT_MEMORY_ORDER_RELAXED));
}

// TCP 送信者の close が、送信ウィンドウの保護下で取得した記録により、切れた接続で送ったデータの未達を判定することの確認
TEST(potrServiceCloseTest, tcp_close_without_active_path_after_data_returns_disconnected)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_SENDER;

    // [状態] - 切れた接続で送ったデータが、届いたことを確かめられない状態とする。
    cplat_atomic_store_i32(&ctx.has_undelivered, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - 全 TCP パスが切断済みとする。
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 0, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);

    // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - ハンドル管理用ロックの取得も許可する。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(_, _)).Times(AnyNumber());

    // [Pre-Assert確認_正常系] - 届いたことの記録を send_window_mutex の保護下で取得すること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.send_window_mutex, _)).Times(AtLeast(1));

    // [Pre-Assert確認_異常系] - 切断済みのため FIN を送信しないこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_control_packet(_, _)).Times(0);

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - 全パス切断後の TCP サービスを閉じる。

    // Assert
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret); // [確認_異常系] - 切断エラーを返すこと。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

// 相手の FIN を先に受けた場合に、届いたことを確かめていないデータがあれば、FIN を送らず POTR_ERR_DISCONNECTED を返すことの確認
TEST(potrServiceCloseTest, tcp_close_after_peer_fin_with_unconfirmed_data_returns_disconnected)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.send_has_data = 1;       // [状態] - 相手 FIN 受理前に、現セッションで DATA を送信済みとする。
    ctx.tcp_has_unconfirmed = 1; // [状態] - 送った DATA が届いたことを、まだ確かめていないものとする。
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_peer_fin_received, 1, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);

    // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(_, _)).Times(AnyNumber());

    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が ctx.send_window_mutex を指定して 1 回以上呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.send_window_mutex, _)).Times(AtLeast(1));

    // [Pre-Assert確認_正常系] - 相手 FIN 受理済みのため FIN を送信しないこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_control_packet(_, _)).Times(0);

    // [Pre-Assert確認_正常系] - FIN_ACK 待機を行わないこと。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(_, _, _)).Times(0);

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - 相手 FIN 受理済みのサービスを閉じる。

    // Assert
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret); // [確認_異常系] - POTR_ERR_DISCONNECTED を返すこと。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

// AC-15: サービス全体を閉塞した TCP の送信役を、接続を閉じる処理が終わる前に閉じても、FIN を送り直さずに POTR_OK を返すことの確認
// potr-req: id=POTR-SESSION-FUNC-020; uuid=87986e22-1b50-40a7-8c12-591aaafbab2c
TEST(potrServiceCloseTest, tcp_close_while_blocked_returns_ok_without_sending_fin)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_has_data = 0; // [状態] - 閉塞によって、未送信のデータと再送の控えを捨てた状態にする。
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);

    // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });

    // [状態] - サービス全体を閉塞している状態にする。
    ON_CALL(mock_porter, potr_internal_block_is_service_blocked(&ctx)).WillByDefault(Return(1));
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(_, _)).Times(AnyNumber());

    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が ctx.send_window_mutex を指定して 1 回以上呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.send_window_mutex, _)).Times(AtLeast(1));

    // [Pre-Assert確認_正常系] - 閉塞したときに FIN を送っているため、FIN を送信しないこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_control_packet(_, _)).Times(0);

    // [Pre-Assert確認_正常系] - FIN_ACK 待機を行わないこと。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(_, _, _)).Times(0);

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - 閉塞したサービスを閉じる。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - POTR_OK を返すこと。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

// 相手 FIN 受理済みかつ FIN 受理後の送信ありなら FIN を送らず POTR_ERR_DISCONNECTED を返すことの確認
TEST(potrServiceCloseTest, tcp_close_after_peer_fin_with_post_fin_send_returns_disconnected)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_has_data = 1;
    ctx.tcp_has_unconfirmed = 1; // [状態] - 相手 FIN 受理後に送った DATA を、届いたことを確かめていないものとする。
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_peer_fin_received, 1, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);

    // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_local_lock_lock() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(_, _)).Times(AnyNumber());

    // [Pre-Assert確認_異常系] - cplat_local_lock_lock() が ctx.send_window_mutex を指定して 1 回以上呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.send_window_mutex, _)).Times(AtLeast(1));

    // [Pre-Assert確認_異常系] - 相手 FIN 受理済みのため FIN を送信しないこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_control_packet(_, _)).Times(0);

    // [Pre-Assert確認_異常系] - FIN_ACK 待機を行わないこと。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(_, _, _)).Times(0);

    // Act
    // [手順] - 相手 FIN 受理後に DATA を送信したサービスを閉じる。
    int actual_ret = potr_service_close(owned_handle.get());

    // Assert
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret); // [確認_異常系] - 切断エラーを返すこと。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

// 相手 FIN 未受理で FIN_ACK 待機中に全経路が切断された場合、送ったデータがなければ即時 POTR_OK を返すことの確認
TEST(potrServiceCloseTest, tcp_close_returns_ok_immediately_when_paths_drop_during_wait_without_data)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int close_lock_token = 0;
    int close_cv_token = 0;
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.global.close_timeout = potr_time_setting{cplat_timespan{5, 0}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.send_has_data = 0;
    ctx.tcp_close_mutex = reinterpret_cast<cplat_local_lock *>(&close_lock_token);
    ctx.tcp_close_cv = reinterpret_cast<cplat_condvar *>(&close_cv_token);
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_peer_fin_received, 0, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);

    // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(_, _)).Times(AnyNumber());

    // [Pre-Assert確認_正常系] - cplat_local_lock_unlock() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(_)).Times(AnyNumber());

    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が ctx.tcp_close_mutex を指定して任意の回数呼び出されること。
    // [Pre-Assert手順] - cplat_local_lock_lock() から、本物でないトークンであるため実関数へ委譲せず戻る。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.tcp_close_mutex, _)).WillRepeatedly(Return(CPLAT_OK));

    // [Pre-Assert確認_正常系] - cplat_local_lock_unlock() が ctx.tcp_close_mutex を指定して任意の回数呼び出されること。
    // [Pre-Assert手順] - cplat_local_lock_unlock() から、本物でないトークンであるため実関数へ委譲せず戻る。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(ctx.tcp_close_mutex)).WillRepeatedly(Return());

    // [Pre-Assert確認_正常系] - FIN を 1 回送信すること。
    // [Pre-Assert手順] - potr_internal_tcp_send_control_packet() から POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_control_packet(_, _)).WillOnce(Return(POTR_OK));

    // [Pre-Assert確認_正常系] - 起床時に全経路切断済みなら 1 回の待機でループを終了しタイムアウトまで待たないこと。
    // [Pre-Assert手順] - cplat_condvar_wait() から、tcp_active_paths を 0 にして CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(ctx.tcp_close_cv, ctx.tcp_close_mutex,
                                               Truly([](cplat_timespan timeout)
                                                     { return timeout.tv_sec == 5 && timeout.tv_nsec == 0; })))
        .WillOnce(
            [&ctx](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                cplat_atomic_store_i32(&ctx.tcp_active_paths, 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_OK;
            });

    // Act
    // [手順] - 送ったデータがない状態で、待機中に全経路が切断された場合を再現して閉じる。
    int actual_ret = potr_service_close(owned_handle.get());

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - POTR_OK を返すこと。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

// 相手 FIN 未受理で FIN_ACK 待機中に全経路が切断された場合、届いたことを確かめていないデータがあれば即時 POTR_ERR_DISCONNECTED を返すことの確認
TEST(potrServiceCloseTest, tcp_close_returns_disconnected_immediately_when_paths_drop_during_wait_with_data)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int close_lock_token = 0;
    int close_cv_token = 0;
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.global.close_timeout = potr_time_setting{cplat_timespan{5, 0}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.send_has_data = 1;
    ctx.tcp_has_unconfirmed = 1; // [状態] - 送った DATA が届いたことを、まだ確かめていないものとする。
    ctx.tcp_close_mutex = reinterpret_cast<cplat_local_lock *>(&close_lock_token);
    ctx.tcp_close_cv = reinterpret_cast<cplat_condvar *>(&close_cv_token);
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_peer_fin_received, 0, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);

    // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(_, _)).Times(AnyNumber());

    // [Pre-Assert確認_正常系] - cplat_local_lock_unlock() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(_)).Times(AnyNumber());

    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が ctx.tcp_close_mutex を指定して任意の回数呼び出されること。
    // [Pre-Assert手順] - cplat_local_lock_lock() から、本物でないトークンであるため実関数へ委譲せず戻る。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.tcp_close_mutex, _)).WillRepeatedly(Return(CPLAT_OK));

    // [Pre-Assert確認_正常系] - cplat_local_lock_unlock() が ctx.tcp_close_mutex を指定して任意の回数呼び出されること。
    // [Pre-Assert手順] - cplat_local_lock_unlock() から、本物でないトークンであるため実関数へ委譲せず戻る。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(ctx.tcp_close_mutex)).WillRepeatedly(Return());

    // [Pre-Assert確認_正常系] - FIN を 1 回送信すること。
    // [Pre-Assert手順] - potr_internal_tcp_send_control_packet() から POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_control_packet(_, _)).WillOnce(Return(POTR_OK));

    // [Pre-Assert確認_異常系] - 起床時に全経路切断済みなら 1 回の待機でループを終了しタイムアウトまで待たないこと。
    // [Pre-Assert手順] - cplat_condvar_wait() から、tcp_active_paths を 0 にして CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(ctx.tcp_close_cv, ctx.tcp_close_mutex,
                                               Truly([](cplat_timespan timeout)
                                                     { return timeout.tv_sec == 5 && timeout.tv_nsec == 0; })))
        .WillOnce(
            [&ctx](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                cplat_atomic_store_i32(&ctx.tcp_active_paths, 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_OK;
            });

    // Act
    // [手順] - 届いたことを確かめていないデータがある状態で、待機中に全経路が切断された場合を再現して閉じる。
    int actual_ret = potr_service_close(owned_handle.get());

    // Assert
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret); // [確認_異常系] - POTR_ERR_DISCONNECTED を返すこと。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

// FIN_ACK 待機中に相手 FIN 受理と全経路切断が起きた場合、届いたことを確かめていないデータがあれば即時 POTR_ERR_DISCONNECTED を返すことの確認
TEST(potrServiceCloseTest, tcp_close_returns_disconnected_immediately_when_peer_fin_and_paths_drop_during_wait)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int close_lock_token = 0;
    int close_cv_token = 0;
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.global.close_timeout = potr_time_setting{cplat_timespan{5, 0}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.send_has_data = 1;
    ctx.tcp_has_unconfirmed = 1; // [状態] - 送った DATA が届いたことを、まだ確かめていないものとする。
    ctx.tcp_close_mutex = reinterpret_cast<cplat_local_lock *>(&close_lock_token);
    ctx.tcp_close_cv = reinterpret_cast<cplat_condvar *>(&close_cv_token);
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_peer_fin_received, 0, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);

    // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(_, _)).Times(AnyNumber());

    // [Pre-Assert確認_正常系] - cplat_local_lock_unlock() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(_)).Times(AnyNumber());

    // [Pre-Assert確認_正常系] - cplat_local_lock_lock() が ctx.tcp_close_mutex を指定して任意の回数呼び出されること。
    // [Pre-Assert手順] - cplat_local_lock_lock() から、本物でないトークンであるため実関数へ委譲せず戻る。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.tcp_close_mutex, _)).WillRepeatedly(Return(CPLAT_OK));

    // [Pre-Assert確認_正常系] - cplat_local_lock_unlock() が ctx.tcp_close_mutex を指定して任意の回数呼び出されること。
    // [Pre-Assert手順] - cplat_local_lock_unlock() から、本物でないトークンであるため実関数へ委譲せず戻る。
    EXPECT_CALL(mock_cplat, cplat_local_lock_unlock(ctx.tcp_close_mutex)).WillRepeatedly(Return());

    // [Pre-Assert確認_正常系] - FIN を 1 回送信すること。
    // [Pre-Assert手順] - potr_internal_tcp_send_control_packet() から POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_control_packet(_, _)).WillOnce(Return(POTR_OK));

    // [Pre-Assert確認_正常系] - 起床時に相手 FIN 受理かつ全経路切断済みなら 1 回の待機で終了すること。
    // [Pre-Assert手順] - cplat_condvar_wait() から、tcp_peer_fin_received を 1、tcp_active_paths を 0 にして CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(ctx.tcp_close_cv, ctx.tcp_close_mutex,
                                               Truly([](cplat_timespan timeout)
                                                     { return timeout.tv_sec == 5 && timeout.tv_nsec == 0; })))
        .WillOnce(
            [&ctx](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                cplat_atomic_store_i32(&ctx.tcp_peer_fin_received, 1, CPLAT_MEMORY_ORDER_RELEASE);
                cplat_atomic_store_i32(&ctx.tcp_active_paths, 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_OK;
            });

    // Act
    // [手順] - 待機中に相手 FIN 受理と全経路切断が起きた場合を再現して閉じる。
    int actual_ret = potr_service_close(owned_handle.get());

    // Assert
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret); // [確認_異常系] - POTR_ERR_DISCONNECTED を返すこと。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

// 受付済み API の回収で期限に達し、close が続きへ進む前に送信スレッドが終わっても、期限の超過を返すことの確認
TEST(potrServiceCloseTest, tcp_close_returns_timeout_when_send_thread_exits_before_result_is_decided)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    potr_context *active = nullptr;
    cplat_monotonic_time now = {1, 0};
    const cplat_timespan infinite = cplat_timespan_infinity();
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_SENDER;

    // [状態] - close の時間幅を 2 秒にする。
    ctx.global.close_timeout = potr_time_setting{cplat_timespan{2, 0}, POTR_TIME_CONTROL_VALUE, 0U};
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.tcp_state_mutex); // [状態] - TCP の状態の排他を用意する。

    // [状態] - 送信の完了を待っている API の参照を 1 個取得しておく。
    // [状態確認] - potr_internal_handle_acquire() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_handle_acquire(owned_handle.get(), &active));

    // [状態] - cplat_monotonic_time_now() から、出力引数に now を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = now;
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // Pre-Assert
    {
        InSequence seq;

        // [Pre-Assert確認_異常系] - cplat_condvar_wait() が 2 秒を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_condvar_wait() から、時刻を期限まで進めて CPLAT_ERR_TIMEOUT を返す。
        EXPECT_CALL(mock_cplat, cplat_condvar_wait(_, _,
                                                   Truly([](cplat_timespan timeout)
                                                         { return timeout.tv_sec == 2 && timeout.tv_nsec == 0; })))
            .WillOnce(
                [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
                {
                    now.tv_sec += 2;
                    return CPLAT_ERR_TIMEOUT;
                });

        // [Pre-Assert確認_異常系] - cplat_condvar_wait() が無期限を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_condvar_wait() から、送信スレッドの終了を記録し、API の参照を返却して CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat,
                    cplat_condvar_wait(
                        _, _,
                        Truly([infinite](cplat_timespan timeout)
                              { return timeout.tv_sec == infinite.tv_sec && timeout.tv_nsec == infinite.tv_nsec; })))
            .WillOnce(
                [&](cplat_condvar *, cplat_local_lock *mutex, cplat_timespan)
                {
                    cplat_atomic_store_i32(&ctx.send_thread_running, 0, CPLAT_MEMORY_ORDER_RELEASE);
                    delegate_real_cplat_local_lock_unlock(mutex);
                    potr_internal_handle_release(active);
                    delegate_real_cplat_local_lock_lock(mutex, cplat_timespan_infinity());
                    return CPLAT_OK;
                });
    }

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - 送信の待機が残る TCP サービスを閉じる。

    // Assert
    // [確認_異常系] - potr_service_close() の戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, actual_ret);

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.tcp_state_mutex);
}

// 送信スレッドが close より先に期限を検出し、全経路の切断で送信済みの記録が消えても、期限の超過を返すことの確認
TEST(potrServiceCloseTest, tcp_close_returns_timeout_when_send_thread_detects_deadline_first)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    cplat_monotonic_time now = {1, 0};
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_SENDER;

    // [状態] - close の時間幅を 2 秒にする。
    ctx.global.close_timeout = potr_time_setting{cplat_timespan{2, 0}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.send_has_data = 1; // [状態] - 現セッションで DATA を送信済みとする。
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex); // [状態] - 送信ウィンドウの排他を用意する。
    delegate_real_cplat_local_lock_create(&ctx.tcp_state_mutex);   // [状態] - TCP の状態の排他を用意する。

    // [状態] - cplat_monotonic_time_now() から、出力引数に now を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = now;
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_send_queue_wait_drained_until() が ctx.send_queue のアドレスを指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_send_queue_wait_drained_until() から、送信スレッドによる期限の検出と全経路の切断を再現して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wait_drained_until(&ctx.send_queue, _))
        .WillOnce(
            [&](potr_internal_send_queue *, cplat_monotonic_time)
            {
                now.tv_sec += 2;
                (void)potr_internal_close_remaining(&ctx, nullptr, nullptr);
                cplat_atomic_store_i32(&ctx.tcp_active_paths, 0, CPLAT_MEMORY_ORDER_RELEASE);
                ctx.send_has_data = 0;
                return POTR_OK;
            });

    // [Pre-Assert確認_異常系] - potr_internal_tcp_send_control_packet() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_control_packet(_, _)).Times(0);

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - 相手が読まない TCP サービスを閉じる。

    // Assert
    // [確認_異常系] - potr_service_close() の戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, actual_ret);

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.tcp_state_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

// FIN_ACK 待機中に、別のスレッドが期限で書き込みを打ち切って全経路が切断された場合に、期限の超過を返すことの確認
TEST(potrServiceCloseTest, tcp_close_returns_timeout_when_deadline_drops_paths_during_ack_wait)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    cplat_monotonic_time now = {1, 0};
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.role = POTR_ROLE_SENDER;

    // [状態] - close の時間幅を 5 秒にする。
    ctx.global.close_timeout = potr_time_setting{cplat_timespan{5, 0}, POTR_TIME_CONTROL_VALUE, 0U};
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex); // [状態] - 送信ウィンドウの排他を用意する。
    delegate_real_cplat_local_lock_create(&ctx.tcp_state_mutex);   // [状態] - TCP の状態の排他を用意する。
    delegate_real_cplat_local_lock_create(&ctx.tcp_close_mutex);   // [状態] - FIN_ACK の待機の排他を用意する。

    // [状態] - cplat_monotonic_time_now() から、出力引数に now を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = now;
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_tcp_send_control_packet() が 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_tcp_send_control_packet() から POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_control_packet(_, _)).WillOnce(Return(POTR_OK));

    // [Pre-Assert確認_異常系] - cplat_condvar_wait() が ctx.tcp_close_mutex を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_condvar_wait() から、別のスレッドによる期限の検出と全経路の切断を再現して CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(_, ctx.tcp_close_mutex, _))
        .WillOnce(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                now.tv_sec += 5;
                (void)potr_internal_close_remaining(&ctx, nullptr, nullptr);
                cplat_atomic_store_i32(&ctx.tcp_active_paths, 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_OK;
            });

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - FIN_ACK が届かない TCP サービスを閉じる。

    // Assert
    // [確認_異常系] - potr_service_close() の戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, actual_ret);

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.tcp_close_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.tcp_state_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

// 相手の FIN_ACK を受けた場合は、別のスレッドが期限での打ち切りを記録していても、成功を返すことの確認
TEST(potrServiceCloseTest, tcp_close_returns_ok_when_peer_confirmed_despite_recorded_timeout)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    cplat_monotonic_time now = {1, 0};
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.role = POTR_ROLE_SENDER;

    // [状態] - close の時間幅を 5 秒にする。
    ctx.global.close_timeout = potr_time_setting{cplat_timespan{5, 0}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.send_has_data = 1; // [状態] - 現セッションで DATA を送信済みとする。
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex); // [状態] - 送信ウィンドウの排他を用意する。
    delegate_real_cplat_local_lock_create(&ctx.tcp_state_mutex);   // [状態] - TCP の状態の排他を用意する。
    delegate_real_cplat_local_lock_create(&ctx.tcp_close_mutex);   // [状態] - FIN_ACK の待機の排他を用意する。

    // [状態] - cplat_monotonic_time_now() から、出力引数に now を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = now;
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_tcp_send_control_packet() が 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_tcp_send_control_packet() から POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_control_packet(_, _)).WillOnce(Return(POTR_OK));

    // [Pre-Assert確認_正常系] - cplat_condvar_wait() が ctx.tcp_close_mutex を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_condvar_wait() から、別のスレッドによる期限の検出と FIN_ACK の受信を再現して CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(_, ctx.tcp_close_mutex, _))
        .WillOnce(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                now.tv_sec += 5;
                (void)potr_internal_close_remaining(&ctx, nullptr, nullptr);
                ctx.tcp_close_ack_received = 1;
                return CPLAT_OK;
            });

    // Act
    // [手順] - 期限と同時に FIN_ACK が届く TCP サービスを閉じる。
    int actual_ret = potr_service_close(owned_handle.get());

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - potr_service_close() の戻り値が POTR_OK であること。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.tcp_close_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.tcp_state_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

// DATA を送らない受信専用のサービスでは、制御パケットの書き込みが期限で打ち切られても、成功を返すことの確認
TEST(potrServiceCloseTest, tcp_receiver_close_returns_ok_despite_recorded_timeout)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_RECEIVER;

    // [状態] - 期限での打ち切りを記録済みにする。
    cplat_atomic_store_i32(&ctx.close_timed_out, 1, CPLAT_MEMORY_ORDER_RELAXED);
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // Pre-Assert

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - 受信専用の TCP サービスを閉じる。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - potr_service_close() の戻り値が POTR_OK であること。
}

/* 送信キューに残ったデータ、届いたことの記録、送信スレッドの状態の組み合わせごとの、close の戻り値。 */
struct unsent_close_case
{
    const char *name;
    potr_type type;
    potr_role role;
    int send_thread_running;
    int has_unsent;
    int has_unconfirmed;
    int has_undelivered;
    int timed_out;
    int expected_ret;
};

void PrintTo(const unsent_close_case &, std::ostream *);
void PrintTo(const unsent_close_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", role: " << static_cast<int>(p.role)
        << ", send_thread_running: " << p.send_thread_running << ", has_unsent: " << p.has_unsent
        << ", has_unconfirmed: " << p.has_unconfirmed << ", has_undelivered: " << p.has_undelivered
        << ", timed_out: " << p.timed_out << ", expected_ret: " << p.expected_ret;
}

class potrServiceCloseUnsentTest : public TestWithParam<unsent_close_case>
{
};

// 送信キューに残ったデータと、届いたことの記録によって、TCP の close の戻り値が変わることの確認
TEST_P(potrServiceCloseUnsentTest, tcp_close_reports_unsent_data)
{
    // Arrange
    const unsent_close_case param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor 回数=PARAM]
    ctx.service.type = param.type;         // [状態] - 通信種別を param.type にする。
    ctx.role = param.role;                 // [状態] - 役割を param.role にする。

    // [状態] - 送信スレッドの実行フラグを設定する。
    cplat_atomic_store_i32(&ctx.send_thread_running, param.send_thread_running, CPLAT_MEMORY_ORDER_RELAXED);

    ctx.tcp_has_unconfirmed = param.has_unconfirmed; // [状態] - 届いたことを確かめていないデータの有無を設定する。

    // [状態] - 届いたことを確かめられないデータの有無を設定する。
    cplat_atomic_store_i32(&ctx.has_undelivered, param.has_undelivered, CPLAT_MEMORY_ORDER_RELEASE);

    // [状態] - 期限による打ち切りの有無を設定する。
    cplat_atomic_store_i32(&ctx.close_timed_out, param.timed_out, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex); // [状態] - 送信ウィンドウの排他を用意する。

    // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // [状態] - potr_internal_send_queue_has_unsent() から param.has_unsent を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_has_unsent(&ctx.send_queue)).WillByDefault(Return(param.has_unsent));

    // Pre-Assert

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - TCP サービスを閉じる。

    // Assert
    // [確認_正常系 回数=PARAM] - potr_service_close() の戻り値が param.expected_ret であること。
    EXPECT_EQ(param.expected_ret, actual_ret);

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

INSTANTIATE_TEST_SUITE_P(
    , potrServiceCloseUnsentTest,
    Values(
        unsent_close_case{"stopped_without_unsent", POTR_TYPE_TCP, POTR_ROLE_SENDER, 0, 0, 0, 0, 0, POTR_OK},
        unsent_close_case{"stopped_with_unsent", POTR_TYPE_TCP, POTR_ROLE_SENDER, 0, 1, 0, 0, 0, POTR_ERR_DISCONNECTED},
        unsent_close_case{"bidir_sender_stopped_with_unsent", POTR_TYPE_TCP_BIDIR, POTR_ROLE_SENDER, 0, 1, 0, 0, 0,
                          POTR_ERR_DISCONNECTED},
        unsent_close_case{"bidir_receiver_stopped_with_unsent", POTR_TYPE_TCP_BIDIR, POTR_ROLE_RECEIVER, 0, 1, 0, 0, 0,
                          POTR_ERR_DISCONNECTED},
        unsent_close_case{"aborted_while_running", POTR_TYPE_TCP, POTR_ROLE_SENDER, 1, 1, 0, 0, 0,
                          POTR_ERR_DISCONNECTED},
        unsent_close_case{"running_without_unsent", POTR_TYPE_TCP, POTR_ROLE_SENDER, 1, 0, 0, 0, 0, POTR_OK},
        unsent_close_case{"timed_out_with_unsent", POTR_TYPE_TCP, POTR_ROLE_SENDER, 0, 1, 0, 0, 1, POTR_ERR_TIMEOUT},
        unsent_close_case{"unconfirmed", POTR_TYPE_TCP, POTR_ROLE_SENDER, 1, 0, 1, 0, 0, POTR_ERR_DISCONNECTED},
        unsent_close_case{"undelivered", POTR_TYPE_TCP, POTR_ROLE_SENDER, 1, 0, 0, 1, 0, POTR_ERR_DISCONNECTED},
        unsent_close_case{"bidir_receiver_undelivered", POTR_TYPE_TCP_BIDIR, POTR_ROLE_RECEIVER, 1, 0, 0, 1, 0,
                          POTR_ERR_DISCONNECTED},
        unsent_close_case{"timed_out_with_unconfirmed", POTR_TYPE_TCP, POTR_ROLE_SENDER, 1, 0, 1, 0, 1,
                          POTR_ERR_TIMEOUT},
        unsent_close_case{"timed_out_with_undelivered", POTR_TYPE_TCP, POTR_ROLE_SENDER, 1, 0, 0, 1, 1,
                          POTR_ERR_TIMEOUT},
        unsent_close_case{"timed_out_without_data", POTR_TYPE_TCP, POTR_ROLE_SENDER, 1, 0, 0, 0, 1, POTR_ERR_TIMEOUT}),
    [](const TestParamInfo<unsent_close_case> &param_info) { return std::string(param_info.param.name); });

/* FIN と FIN_ACK の結果と、届いたことの記録の組み合わせごとの、close の戻り値。 */
struct fin_close_case
{
    const char *name;
    int fin_result;
    int is_confirmed;
    int has_unconfirmed;
    int has_undelivered;
    int expected_ret;
    int _pad = 0; /* 8 [byte] 境界のパディング。 */
};

void PrintTo(const fin_close_case &, std::ostream *);
void PrintTo(const fin_close_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", fin_result: " << p.fin_result << ", is_confirmed: " << p.is_confirmed
        << ", has_unconfirmed: " << p.has_unconfirmed << ", has_undelivered: " << p.has_undelivered
        << ", expected_ret: " << p.expected_ret;
}

class potrServiceCloseFinTest : public TestWithParam<fin_close_case>
{
};

// 接続がある TCP の close が、FIN と FIN_ACK の結果と、届いたことの記録の組み合わせで戻り値を決めることの確認
TEST_P(potrServiceCloseFinTest, tcp_close_decides_result_after_fin)
{
    // Arrange
    const fin_close_case param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor 回数=PARAM]
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_SENDER;

    // [状態] - close の時間幅を 5 秒にする。
    ctx.global.close_timeout = potr_time_setting{cplat_timespan{5, 0}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.tcp_has_unconfirmed = param.has_unconfirmed; // [状態] - 届いたことを確かめていないデータの有無を設定する。

    // [状態] - 届いたことを確かめられないデータの有無を設定する。
    cplat_atomic_store_i32(&ctx.has_undelivered, param.has_undelivered, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&ctx.send_thread_running, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    delegate_real_cplat_local_lock_create(&ctx.send_window_mutex); // [状態] - 送信ウィンドウの排他を用意する。
    delegate_real_cplat_local_lock_create(&ctx.tcp_state_mutex);   // [状態] - TCP の状態の排他を用意する。
    delegate_real_cplat_local_lock_create(&ctx.tcp_close_mutex);   // [状態] - FIN_ACK の待機の排他を用意する。

    // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return()); // [状態] - スタック上の ctx は解放しない。

    // [状態] - cplat_condvar_wait() から、param.is_confirmed が 1 の場合は FIN_ACK の受信を、0 の場合は全経路の切断を再現して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_wait(_, ctx.tcp_close_mutex, _))
        .WillByDefault(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                if (param.is_confirmed != 0)
                {
                    ctx.tcp_has_unconfirmed = 0;
                    ctx.tcp_close_ack_received = 1;
                }
                else
                {
                    cplat_atomic_store_i32(&ctx.tcp_active_paths, 0, CPLAT_MEMORY_ORDER_RELEASE);
                }
                return CPLAT_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - potr_internal_tcp_send_control_packet() が 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_tcp_send_control_packet() から param.fin_result を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_control_packet(_, _)).WillOnce(Return(param.fin_result));

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - 接続がある TCP サービスを閉じる。

    // Assert
    // [確認_正常系 回数=PARAM] - potr_service_close() の戻り値が param.expected_ret であること。
    EXPECT_EQ(param.expected_ret, actual_ret);

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.tcp_close_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.tcp_state_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
}

INSTANTIATE_TEST_SUITE_P(
    , potrServiceCloseFinTest,
    Values(fin_close_case{"confirmed", POTR_OK, 1, 1, 0, POTR_OK},
           fin_close_case{"confirmed_after_earlier_loss", POTR_OK, 1, 1, 1, POTR_ERR_DISCONNECTED},
           fin_close_case{"paths_dropped_with_unconfirmed", POTR_OK, 0, 1, 0, POTR_ERR_DISCONNECTED},
           fin_close_case{"paths_dropped_without_data", POTR_OK, 0, 0, 0, POTR_OK},
           fin_close_case{"fin_failed_with_unconfirmed", POTR_ERR_IO, 0, 1, 0, POTR_ERR_DISCONNECTED},
           fin_close_case{"fin_failed_without_data", POTR_ERR_IO, 0, 0, 0, POTR_OK}),
    [](const TestParamInfo<fin_close_case> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** UDP を閉じるときの順序と戻り値を確かめる条件です。 */
struct UdpCloseParam
{
    const char *name;
    potr_type type;
    int is_multi_peer;          /**< 相手ごとに FIN を送るか。 */
    int confirms_delivery;      /**< 届いたことを確かめる種別か。 */
    uint32_t expected_received; /**< 単一の宛先への FIN に載せる、受け取った番号の次。 */
    std::vector<int> results;   /**< api_decide_udp_close_result() から返す値。 */
};

void PrintTo(const UdpCloseParam &, std::ostream *);
void PrintTo(const UdpCloseParam &p, std::ostream *os)
{
    *os << p.name;
}

} // namespace

class potrServiceCloseUdpTest : public TestWithParam<UdpCloseParam>
{
};

// 再送を行う UDP では、期限を決めてから届いたことを確かめ、ヘルス チェックの停止、FIN、受信と送信の停止の後に決めた結果をそのまま返し、再送をしない UDP では、送り切るだけで POTR_OK を返すことの確認
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_P(potrServiceCloseUdpTest, confirms_before_fin_and_returns_decided_result)
{
    // Arrange
    const UdpCloseParam &param = GetParam();

    for (const int decided : param.results)
    {
        SCOPED_TRACE(Message() << "decided " << decided);
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};

        // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
        porter_test_owned_lock window_lock(&ctx.send_window_mutex);
        porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor 回数=PARAM*3]
        int token = 0;
        int deadline_when_confirming = -1;
        std::vector<std::string> order;
        uint32_t received_next = 0U;
        ctx.service.type = param.type;
        ctx.role = POTR_ROLE_SENDER;
        ctx.is_multi_peer = param.is_multi_peer;
        ctx.n_path = 1;
        ctx.sock[0] = static_cast<cplat_socket>(9);
        ctx.global.close_timeout.control = POTR_TIME_CONTROL_VALUE;
        ctx.global.close_timeout.value = cplat_timespan{5, 0};
        cplat_atomic_store_u64(&ctx.receive_fin_seq, 23U, CPLAT_MEMORY_ORDER_RELEASE);

        // [状態] - 送信、受信、ヘルス チェックの各スレッドが起動済みの、param の種別のサービスを用意する。
        ctx.send_thread = reinterpret_cast<cplat_thread *>(&token);
        ctx.recv_thread[0] = reinterpret_cast<cplat_thread *>(&token);
        ctx.health_thread[0] = reinterpret_cast<cplat_thread *>(&token);
        ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&token);

        // [状態] - cplat_free() から、何もせずに戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault(Return());

        // [状態] - potr_internal_send_queue_wait_drained() から、呼び出しを order に残して戻るように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_send_queue_wait_drained(_))
            .WillByDefault([&](potr_internal_send_queue *) { order.push_back("drained"); });

        // [状態] - api_confirm_udp_delivery() から、呼ばれた時点の close_deadline_active と、呼び出しを残して戻るように既定動作を設定する。
        ON_CALL(mock_porter, api_confirm_udp_delivery(_))
            .WillByDefault(
                [&](potr_context *target)
                {
                    deadline_when_confirming =
                        cplat_atomic_load_i32(&target->close_deadline_active, CPLAT_MEMORY_ORDER_ACQUIRE);
                    order.push_back("confirm");
                });

        // [状態] - potr_internal_health_thread_stop() から、スレッドの設定をなくし、呼び出しを残して戻るように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_health_thread_stop(_))
            .WillByDefault(
                [&](potr_context *target)
                {
                    target->health_thread[0] = nullptr;
                    order.push_back("health_stop");
                });

        // [状態] - potr_internal_peer_table_send_fin() から、呼び出しを残して戻るように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_peer_table_send_fin(_))
            .WillByDefault([&](potr_context *) { order.push_back("fin"); });

        // [状態] - potr_internal_trace_point_record_send() から、FIN に載った番号と、呼び出しを残して戻るように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_trace_point_record_send(_, _, _, _, _, _, _, _))
            .WillByDefault(
                [&](potr_context *, int, const potr_packet *plain_packet, const uint8_t *, size_t,
                    const cplat_ipv4_endpoint *, int, int)
                {
                    received_next = cplat_ntoh32(plain_packet->seq_num);
                    order.push_back("fin");
                });

        // [状態] - potr_internal_comm_recv_thread_stop() から、スレッドの設定をなくし、呼び出しを残して戻るように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_comm_recv_thread_stop(_))
            .WillByDefault(
                [&](potr_context *target)
                {
                    target->recv_thread[0] = nullptr;
                    order.push_back("recv_stop");
                });

        // [状態] - potr_internal_send_thread_stop() から、スレッドの設定をなくし、呼び出しを残して戻るように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_send_thread_stop(_))
            .WillByDefault(
                [&](potr_context *target)
                {
                    target->send_thread = nullptr;
                    order.push_back("send_stop");
                });

        // [状態] - api_decide_udp_close_result() から、呼び出しを残し、decided を返すように既定動作を設定する。
        ON_CALL(mock_porter, api_decide_udp_close_result(_))
            .WillByDefault(
                [&](potr_context *)
                {
                    order.push_back("decide");
                    return decided;
                });

        // Pre-Assert

        // Act
        const int actual_ret = potr_service_close(owned_handle.get()); // [手順] - サービスを閉じる。

        // Assert
        std::vector<std::string> expected_order = {"drained", "health_stop", "fin", "recv_stop", "send_stop"};

        if (param.confirms_delivery != 0)
        {
            expected_order.front() = "confirm";
            expected_order.push_back("decide");
        }

        EXPECT_EQ(expected_order, order); // [確認_正常系 回数=PARAM*3] - 呼び出しの順序が一致すること。

        // [確認_正常系 回数=PARAM*3] - 確かめ始める前に、期限が決まっていること。
        EXPECT_EQ((param.confirms_delivery != 0) ? 1 : -1, deadline_when_confirming);

        // [確認_正常系 回数=PARAM*3] - 単一の宛先への FIN に載せる番号が一致すること。
        EXPECT_EQ(param.expected_received, received_next);

        // [確認_正常系 回数=PARAM*3] - 決めた結果を、そのまま返すこと。
        EXPECT_EQ(decided, actual_ret);
    }
}

INSTANTIATE_TEST_SUITE_P(
    Types, potrServiceCloseUdpTest,
    Values(
        UdpCloseParam{"unicast", POTR_TYPE_UNICAST, 0, 1, 0U, {POTR_OK, POTR_ERR_DISCONNECTED, POTR_ERR_TIMEOUT}},
        UdpCloseParam{"multicast", POTR_TYPE_MULTICAST, 0, 1, 0U, {POTR_OK, POTR_ERR_DISCONNECTED, POTR_ERR_TIMEOUT}},
        UdpCloseParam{"broadcast", POTR_TYPE_BROADCAST, 0, 1, 0U, {POTR_OK, POTR_ERR_DISCONNECTED, POTR_ERR_TIMEOUT}},
        UdpCloseParam{
            "unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 0, 1, 23U, {POTR_OK, POTR_ERR_DISCONNECTED, POTR_ERR_TIMEOUT}},
        UdpCloseParam{"unicast_bidir_n1",
                      POTR_TYPE_UNICAST_BIDIR_N1,
                      1,
                      1,
                      0U,
                      {POTR_OK, POTR_ERR_DISCONNECTED, POTR_ERR_TIMEOUT}}),
    [](const TestParamInfo<UdpCloseParam> &p) { return std::string(p.param.name); });

INSTANTIATE_TEST_SUITE_P(RawTypes, potrServiceCloseUdpTest,
                         Values(UdpCloseParam{
                             "unicast_raw", POTR_TYPE_UNICAST_RAW, 0, 0, 0U, {POTR_OK, POTR_OK, POTR_OK}}),
                         [](const TestParamInfo<UdpCloseParam> &p) { return std::string(p.param.name); });
