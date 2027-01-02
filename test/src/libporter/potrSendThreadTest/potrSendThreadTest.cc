#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <mock_string.h>
#include <porter_test_owned_lock.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <cplat/net/byteorder.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

using namespace testing;

// send の開始と停止が、サービスの所有する送信ウィンドウのロックを生成も破棄もせず、ポインターを変えないことの確認
TEST(potrSendThreadTest, start_and_stop_keep_window_lock)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int thread_token = 0;
    int lock_token = 0;
    auto *window_lock = reinterpret_cast<cplat_local_lock *>(&lock_token);
    ctx.send_window_mutex = window_lock; // [状態] - サービスが生成済みのロックを設定する。

    // [状態] - cplat_thread_create() から、スレッド関数を実行せずにハンドルを出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn, void *)
            {
                *out = reinterpret_cast<cplat_thread *>(&thread_token);
                return CPLAT_OK;
            });

    // [状態] - cplat_thread_join() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_join(_, _)).WillByDefault(Return(CPLAT_OK));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_local_lock_create() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_create(_)).Times(0);

    // [Pre-Assert確認_正常系] - cplat_local_lock_dispose() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_dispose(_)).Times(0);

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。
    auto *lock_after_start = ctx.send_window_mutex;
    potr_internal_send_thread_stop(&ctx); // [手順] - send を停止する。

    // Assert
    // [確認_正常系] - potr_internal_send_thread_start() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, actual_ret);

    // [確認_正常系] - lock_after_start が window_lock と一致すること。
    EXPECT_EQ(window_lock, lock_after_start);

    // [確認_正常系] - ctx.send_window_mutex が window_lock と一致すること。
    EXPECT_EQ(window_lock, ctx.send_window_mutex);
}

// send の thread 生成失敗時に稼働状態を戻し、サービスの所有する送信ウィンドウのロックを残すことの確認
TEST(potrSendThreadTest, thread_failure_rolls_back)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int lock_token = 0;
    auto *window_lock = reinterpret_cast<cplat_local_lock *>(&lock_token);
    ctx.send_window_mutex = window_lock; // [状態] - サービスが生成済みのロックを設定する。

    // [状態] - 生成処理を失敗させる。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _)).WillByDefault(Return(CPLAT_ERR_UNKNOWN));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_local_lock_dispose() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_dispose(_)).Times(0);

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。

    // Assert
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual_ret); // [確認_異常系] - 生成失敗を返すこと。

    // [確認_異常系] - ctx.send_window_mutex が window_lock と一致すること。
    EXPECT_EQ(window_lock, ctx.send_window_mutex);

    // [確認_異常系] - 稼働状態を 0 に戻すこと。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.send_thread_running, CPLAT_MEMORY_ORDER_RELAXED));
}

// send の稼働終了後も一度だけ join することの確認
TEST(potrSendThreadTest, stop_joins_finished_thread_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int token = 0;
    ctx.send_thread = reinterpret_cast<cplat_thread *>(&token);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 生成済み send を 1 回だけ join すること。
    // [Pre-Assert手順] - join 成功を返す。
    EXPECT_CALL(mock_cplat, cplat_thread_join(ctx.send_thread, _)).WillOnce(Return(CPLAT_OK));

    // Act
    potr_internal_send_thread_stop(&ctx); // [手順] - send を停止する。
    potr_internal_send_thread_stop(&ctx); // [手順] - 停止済み send を再度停止する。

    // Assert
    EXPECT_EQ(nullptr, ctx.send_thread); // [確認_正常系] - ハンドルを NULL にすること。
}

// N:1 で取り出し後にピアが解放された場合、送信せずに取り出した件数分を完了させることの確認
TEST(potrSendThreadTest, n1_peer_freed_before_flush_drops_entries)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    ctx.is_multi_peer = 1;               // [状態] - N:1 モードとする。
    ctx.global.max_payload = 1400U;      // [状態] - 最大ペイロード長を設定する。
    ctx.send_wire_buf = wire_buf.data(); // [状態] - 送信 wire 組立バッファーを設定する。
    delegate_real_cplat_local_lock_create(&ctx.peers_mutex);
    peer.active = 1;
    peer.peer_id = 5U;
    elem.peer_id = 5U;
    elem.flags = 0U;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;

    // [状態] - 追加のエントリはないものとする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - 1 回目はピア 5 宛のエントリを返し、以降は停止を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - 存在確認と送信直前の再検索で、ピアを 2 回検索すること。
    // [Pre-Assert手順] - 存在確認ではピアを返し、再検索では解放済みとして NULL を返す。
    EXPECT_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 5U)).WillOnce(Return(&peer)).WillOnce(Return(nullptr));

    // [Pre-Assert確認_正常系] - 解放済みピアへのパケットを構築しないこと。
    EXPECT_CALL(mock_porter, potr_internal_packet_build_packed(_, _, _, _, _, _)).Times(0);

    // [Pre-Assert確認_異常系] - 取り出した 1 件を、POTR_ERR_DISCONNECTED の失敗として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED)).Times(1);

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。
    potr_internal_send_thread_stop(&ctx);                   // [手順] - send を停止して終了を待つ。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);      // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(nullptr, ctx.send_thread); // [確認_正常系] - 送信スレッドが終了していること。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
}

// N:1 で宛先のピアが抑制中の場合、取り出したエントリを送出せずに保留することの確認
TEST(potrSendThreadTest, n1_suppressed_peer_entry_is_deferred_without_sending)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    ctx.is_multi_peer = 1;               // [状態] - N:1 モードとする。
    ctx.global.max_payload = 1400U;      // [状態] - 最大ペイロード長を設定する。
    ctx.send_wire_buf = wire_buf.data(); // [状態] - 送信 wire 組立バッファーを設定する。
    delegate_real_cplat_local_lock_create(&ctx.peers_mutex);
    peer.active = 1;
    peer.peer_id = 5U;
    elem.peer_id = 5U;
    elem.flags = 0U;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - 抑制の要求または送出上限を保持しているピアが 1 つあるものとする。
    // [状態] - ピア 5 がフロー制御で抑制中であるものとする。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 5U, _, _, _)).WillByDefault(Return(1));

    // [状態] - 保留中の再確認では、追加のエントリはないものとする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek_timed(_, _, _)).WillByDefault(Return(POTR_ERR_TIMEOUT));

    // [状態] - ピア 5 を検索できるようにする。
    ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 5U)).WillByDefault(Return(&peer));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - 1 回目はピア 5 宛のエントリを返し、以降は停止を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - 抑制中のピア宛のパケットを構築しないこと。
    EXPECT_CALL(mock_porter, potr_internal_packet_build_packed(_, _, _, _, _, _)).Times(0);

    // [Pre-Assert確認_正常系] - 取り出した 1 件を保留として通知すること。
    // [Pre-Assert手順] - potr_internal_send_queue_defer() から、保留したエントリの番号 7 を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_defer(&ctx.send_queue)).WillOnce(Return(7U));

    // [Pre-Assert確認_正常系] - 送出していないエントリを完了として通知しないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(0);

    // [Pre-Assert確認_異常系] - 終了時に残った番号 7 の保留を、送出せずに POTR_ERR_CANCELED で完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_deferred(&ctx.send_queue, 7U, POTR_ERR_CANCELED))
        .Times(1);

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。

    while (peer.flow_deferred_entries == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信スレッドがエントリを保留するまで待つ。

    int32_t total_while_deferred = cplat_atomic_load_i32(&ctx.flow_deferred_total, CPLAT_MEMORY_ORDER_ACQUIRE);
    potr_internal_send_thread_stop(&ctx); // [手順] - send を停止して終了を待つ。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);           // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(1, peer.flow_deferred_entries); // [確認_正常系] - ピア 5 宛の保留が 1 件と記録されていること。
    EXPECT_EQ(1, total_while_deferred);       // [確認_正常系] - 保留の総数が、保留の時点で 1 に増えていること。

    // [確認_正常系] - 終了時に保留を破棄した後、保留の総数が 0 へ戻ること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.flow_deferred_total, CPLAT_MEMORY_ORDER_ACQUIRE));
    EXPECT_EQ(nullptr, ctx.flow_deferred_head); // [確認_正常系] - 終了時に保留のリストが空になっていること。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
}

// N:1 で保留したエントリが、宛先のピアの抑制の解除後に取り出されて完了することの確認
TEST(potrSendThreadTest, n1_deferred_entry_is_released_after_peer_resumes)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    cplat_atomic_i32 suppressed;
    cplat_atomic_i32 released;
    cplat_atomic_store_i32(&suppressed, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&released, 0, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.is_multi_peer = 1;               // [状態] - N:1 モードとする。
    ctx.global.max_payload = 1400U;      // [状態] - 最大ペイロード長を設定する。
    ctx.send_wire_buf = wire_buf.data(); // [状態] - 送信 wire 組立バッファーを設定する。
    delegate_real_cplat_local_lock_create(&ctx.peers_mutex);
    peer.active = 1;
    peer.peer_id = 5U;
    elem.peer_id = 5U;
    elem.flags = 0U;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;
    cplat_atomic_store_i32(&ctx.flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - 抑制の要求または送出上限を保持しているピアが 1 つあるものとする。
    // [状態] - ピア 5 の抑制の状態を、テストから切り替えられるようにする (最初は抑制中)。
    ON_CALL(mock_porter, potr_internal_flow_control_peer_state(&ctx, 5U, _, _, _))
        .WillByDefault([&](potr_context *, potr_peer_id, cplat_monotonic_time, int *, uint32_t *)
                       { return (int)cplat_atomic_load_i32(&suppressed, CPLAT_MEMORY_ORDER_ACQUIRE); });

    // [状態] - 保留中の再確認では、追加のエントリはないものとする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek_timed(_, _, _)).WillByDefault(Return(POTR_ERR_TIMEOUT));

    // [状態] - 保留の解放の通知を、テストから検出できるようにする。
    ON_CALL(mock_porter, potr_internal_send_queue_complete_deferred(&ctx.send_queue, _, _))
        .WillByDefault([&](potr_internal_send_queue *, uint64_t, int)
                       { cplat_atomic_store_i32(&released, 1, CPLAT_MEMORY_ORDER_RELEASE); });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - 1 回目はピア 5 宛のエントリを返し、以降は停止を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - potr_internal_peer_find_by_id() が ctx のアドレス、5 を指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - 保留の記録ではピアを返し、送出の時点では切断済みとして NULL を返す。
    EXPECT_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 5U))
        .WillOnce(Return(&peer))
        .WillRepeatedly(Return(nullptr));

    // [Pre-Assert確認_正常系] - 取り出した 1 件を保留として通知すること。
    // [Pre-Assert手順] - potr_internal_send_queue_defer() から、保留したエントリの番号 7 を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_defer(&ctx.send_queue)).WillOnce(Return(7U));

    // [Pre-Assert確認_異常系] - 抑制の解除後に、切断済みのピア宛ての番号 7 の保留を、POTR_ERR_DISCONNECTED で完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_deferred(&ctx.send_queue, 7U, POTR_ERR_DISCONNECTED))
        .Times(1);

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。

    while (peer.flow_deferred_entries == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信スレッドがエントリを保留するまで待つ。

    int released_while_suppressed = (int)cplat_atomic_load_i32(&released, CPLAT_MEMORY_ORDER_ACQUIRE);
    cplat_atomic_store_i32(&suppressed, 0, CPLAT_MEMORY_ORDER_RELEASE); // [手順] - ピア 5 の抑制を解除する。

    while (cplat_atomic_load_i32(&released, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信スレッドが保留を解放するまで待つ。

    potr_internal_send_thread_stop(&ctx); // [手順] - send を停止して終了を待つ。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(0, released_while_suppressed); // [確認_正常系] - 抑制中は保留が解放されていないこと。

    // [確認_正常系] - 保留を送出の時点で破棄した後、保留の総数が 0 へ戻ること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.flow_deferred_total, CPLAT_MEMORY_ORDER_ACQUIRE));
    EXPECT_EQ(nullptr, ctx.flow_deferred_head); // [確認_正常系] - 保留のリストが空になっていること。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
}

// 1:1 で相手が抑制を要求している間は DATA の送出を待ち、解除後に送出して完了することの確認
TEST(potrSendThreadTest, suppressed_sender_waits_until_resume_before_sending)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    cplat_atomic_i32 completed;
    cplat_atomic_store_i32(&completed, 0, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.service.type = POTR_TYPE_UNICAST; // [状態] - 片方向 unicast の送信者とする。
    ctx.role = POTR_ROLE_SENDER;
    ctx.global.max_payload = 1400U;      // [状態] - 最大ペイロード長を設定する。
    ctx.send_wire_buf = wire_buf.data(); // [状態] - 送信 wire 組立バッファーを設定する。
    elem.peer_id = POTR_PEER_NA;
    elem.flags = 0U;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;

    // [状態] - 追加のエントリはないものとする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));
    cplat_atomic_store_i32(&ctx.flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - 受信者の管理表に抑制の要求が残っている可能性がある状態にする。
    ctx.delivery.confirmed_seq = 1U; // [状態] - 送った DATA が、送った時点で相手に届いたものとする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - 1 回目はエントリを返し、以降は停止を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    {
        InSequence sequence;

        // [Pre-Assert確認_正常系] - potr_internal_flow_control_suppressed() が ctx のアドレスを指定して 2 回呼び出されること。
        // [Pre-Assert手順] - 抑制の判定の 1 回目と 2 回目は、抑制中を返す。
        EXPECT_CALL(mock_porter, potr_internal_flow_control_suppressed(&ctx, _, _, _))
            .Times(2)
            .WillRepeatedly(DoAll(SetArgPointee<2>(cplat_timespan{0, 1000000}), Return(1)));

        // [Pre-Assert確認_正常系] - potr_internal_flow_control_suppressed() が ctx のアドレスを指定して 1 回呼び出されること。
        // [Pre-Assert手順] - 抑制の判定の 3 回目は、抑制なしを返す。
        EXPECT_CALL(mock_porter, potr_internal_flow_control_suppressed(&ctx, _, _, _)).WillOnce(Return(0));

        // [Pre-Assert確認_正常系] - 抑制の解除の後に、取り出した 1 件の完了を 1 回通知すること。
        // [Pre-Assert手順] - potr_internal_send_queue_complete() から、completed を 1 にして戻る。
        EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue))
            .WillOnce([&](potr_internal_send_queue *)
                      { cplat_atomic_store_i32(&completed, 1, CPLAT_MEMORY_ORDER_RELEASE); });
    }

    EXPECT_CALL(mock_porter,
                potr_internal_send_queue_wait_flow(
                    &ctx.send_queue, _,
                    Truly([](cplat_timespan timeout) { return timeout.tv_sec == 0 && timeout.tv_nsec == 1000000; })))
        .Times(2); // [Pre-Assert確認_正常系] - 抑制中の 2 回、判定が返した待機時間 (1 ms) で状態の変化を待つこと。

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。

    while (cplat_atomic_load_i32(&completed, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信スレッドが、取り出した 1 件を完了させるまで待つ。

    potr_internal_send_thread_stop(&ctx); // [手順] - send を停止して終了を待つ。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);      // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(nullptr, ctx.send_thread); // [確認_正常系] - 送信スレッドが終了していること。
}

// 自局の記録による抑制の間、DATA を送出せずに待ち、待つ間も相手の判定を毎回行い、確かめ直しを 10 [ms] 以内に抑えることの確認
// potr-req: id=POTR-TRACE-FUNC-039; uuid=f48c5688-db77-4528-8493-f82bdf623cb2
TEST(potrSendThreadTest, trace_suppression_holds_data_and_keeps_judging_receivers)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    int waits = 0;
    std::atomic<int> suppressing(1);
    std::atomic<int> completed(0);
    std::vector<std::string> order;         // 送信スレッドだけが追加し、終了を待ってから参照する。
    ctx.service.type = POTR_TYPE_MULTICAST; // [状態] - multicast の送信者とする。
    ctx.role = POTR_ROLE_SENDER;
    ctx.global.max_payload = 1400U;      // [状態] - 最大ペイロード長を設定する。
    ctx.send_wire_buf = wire_buf.data(); // [状態] - 送信 wire 組立バッファーを設定する。
    elem.peer_id = POTR_PEER_NA;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - 相手からの要求も送出上限もなく、相手の判定を省ける状態で、通信記録を使う。
    // [状態] - 追加のエントリはないものとする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));
    ON_CALL(mock_porter, potr_internal_trace_recorder_is_suppressing(ctx.trace_recorder))
        .WillByDefault([&suppressing](const potr_internal_trace_recorder *)
                       { return suppressing.load(); }); // [状態] - 記録による抑制の状態を suppressing で制御する。
    ON_CALL(mock_porter, potr_internal_trace_recorder_poll(ctx.trace_recorder))
        .WillByDefault([&order](potr_internal_trace_recorder *)
                       { order.push_back("poll"); }); // [状態] - 停滞の確認の順を記録する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - 1 回目はエントリを返し、以降は停止を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - 相手の判定が、待つたびと再開の時点の計 4 回呼び出されること。
    // [Pre-Assert手順] - 1 回目は抑制なし、2 回目は待機時間 50 [ms] の抑制、3 回目は待機時間 1 [ms] の抑制、4 回目は抑制なしを返す。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_suppressed(&ctx, _, _, _))
        .WillOnce(
            [&order](potr_context *, cplat_monotonic_time, cplat_timespan *, uint32_t *)
            {
                order.push_back("judge");
                return 0;
            })
        .WillOnce(
            [&order](potr_context *, cplat_monotonic_time, cplat_timespan *wait, uint32_t *)
            {
                order.push_back("judge");
                *wait = cplat_timespan{0, 50000000};
                return 1;
            })
        .WillOnce(
            [&order](potr_context *, cplat_monotonic_time, cplat_timespan *wait, uint32_t *)
            {
                order.push_back("judge");
                *wait = cplat_timespan{0, 1000000};
                return 1;
            })
        .WillOnce(
            [&order](potr_context *, cplat_monotonic_time, cplat_timespan *, uint32_t *)
            {
                order.push_back("judge");
                return 0;
            });

    // [Pre-Assert確認_正常系] - 状態の変化の待ちが 3 回呼び出されること。
    // [Pre-Assert手順] - 待ち時間を記録し、3 回目の後に記録による抑制を解除する。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wait_flow(&ctx.send_queue, _, _))
        .Times(3)
        .WillRepeatedly(
            [&](potr_internal_send_queue *, uint64_t *, cplat_timespan timeout)
            {
                order.push_back("wait " + std::to_string(timeout.tv_nsec / 1000000));
                if (++waits == 3)
                {
                    suppressing = 0;
                }
            });

    // [Pre-Assert確認_正常系] - 取り出した 1 件の完了を 1 回通知すること。
    // [Pre-Assert手順] - potr_internal_send_queue_complete() から、completed を 1 にして戻る。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue))
        .WillOnce(
            [&](potr_internal_send_queue *)
            {
                order.push_back("sent");
                completed = 1;
            });

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (completed.load() == 0 && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信スレッドが、取り出した 1 件を完了させるまで待つ (最長 10 秒)。

    potr_internal_send_thread_stop(&ctx); // [手順] - send を停止して終了を待つ。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。

    // [確認_正常系] - 毎回、相手の判定の後に停滞を確かめ、待ち時間が 10 [ms]、10 [ms]、1 [ms] であり、解除の後に送出すること。
    EXPECT_EQ((std::vector<std::string>{"judge", "poll", "wait 10", "judge", "poll", "wait 10", "judge", "poll",
                                        "wait 1", "judge", "sent"}),
              order);
}

// 送信スレッドが書き出しの停滞を検出した場合に、待たずに DATA を送出することの確認
// potr-req: id=POTR-TRACE-QUAL-002; uuid=2dcaf726-de2b-4d39-b02d-60269cd4d98c
TEST(potrSendThreadTest, trace_stall_detected_by_sender_releases_data)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    std::atomic<int> suppressing(1);
    std::atomic<int> completed(0);
    ctx.service.type = POTR_TYPE_UNICAST; // [状態] - 片方向 unicast の送信者とする。
    ctx.role = POTR_ROLE_SENDER;
    ctx.global.max_payload = 1400U;      // [状態] - 最大ペイロード長を設定する。
    ctx.send_wire_buf = wire_buf.data(); // [状態] - 送信 wire 組立バッファーを設定する。
    elem.peer_id = POTR_PEER_NA;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx); // [状態] - 通信記録を使う。

    // [状態] - 追加のエントリはないものとする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));
    ON_CALL(mock_porter, potr_internal_trace_recorder_is_suppressing(ctx.trace_recorder))
        .WillByDefault([&suppressing](const potr_internal_trace_recorder *)
                       { return suppressing.load(); }); // [状態] - 記録による抑制の状態を suppressing で制御する。
    ctx.delivery.confirmed_seq = 1U;                    // [状態] - 送った DATA が、送った時点で相手に届いたものとする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - 1 回目はエントリを返し、以降は停止を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - 停滞の確認が 1 回呼び出されること。
    // [Pre-Assert手順] - 停滞を検出したものとして、抑制を解除する。
    EXPECT_CALL(mock_porter, potr_internal_trace_recorder_poll(ctx.trace_recorder))
        .WillOnce([&suppressing](potr_internal_trace_recorder *) { suppressing = 0; });

    // [Pre-Assert確認_正常系] - 状態の変化を待たないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wait_flow(_, _, _)).Times(0);

    // [Pre-Assert確認_正常系] - 取り出した 1 件の完了を 1 回通知すること。
    // [Pre-Assert手順] - potr_internal_send_queue_complete() から、completed を 1 にして戻る。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue))
        .WillOnce([&completed](potr_internal_send_queue *) { completed = 1; });

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (completed.load() == 0 && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信スレッドが、取り出した 1 件を完了させるまで待つ (最長 10 秒)。

    potr_internal_send_thread_stop(&ctx); // [手順] - send を停止して終了を待つ。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。
}

// N:1 で、自局の記録による抑制の間は送信キューから取り出さず、取り出しを待つ間に抑制が始まった場合も解除まで送出しないことの確認
// potr-req: id=POTR-TRACE-FUNC-039; uuid=f48c5688-db77-4528-8493-f82bdf623cb2
TEST(potrSendThreadTest, n1_trace_suppression_holds_every_peer)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    std::atomic<int> suppressing(1);
    int waits = 0;
    std::vector<std::string> order;      // 送信スレッドだけが追加し、終了を待ってから参照する。
    ctx.is_multi_peer = 1;               // [状態] - N:1 モードとする。
    ctx.global.max_payload = 1400U;      // [状態] - 最大ペイロード長を設定する。
    ctx.send_wire_buf = wire_buf.data(); // [状態] - 送信 wire 組立バッファーを設定する。
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx); // [状態] - 通信記録を使う。
    delegate_real_cplat_local_lock_create(&ctx.peers_mutex);
    peer.active = 1;
    peer.peer_id = 5U;
    elem.peer_id = 5U;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;

    // [状態] - 追加のエントリはないものとする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));
    ON_CALL(mock_porter, potr_internal_trace_recorder_is_suppressing(ctx.trace_recorder))
        .WillByDefault([&suppressing](const potr_internal_trace_recorder *)
                       { return suppressing.load(); }); // [状態] - 記録による抑制の状態を suppressing で制御する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 状態の変化の待ちが、取り出しの前に 2 回、取り出しの後に 1 回呼び出されること。
    // [Pre-Assert手順] - 待ち時間を記録し、2 回目と 3 回目の後に記録による抑制を解除する。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wait_flow(&ctx.send_queue, _, _))
        .Times(3)
        .WillRepeatedly(
            [&](potr_internal_send_queue *, uint64_t *, cplat_timespan timeout)
            {
                order.push_back("wait " + std::to_string(timeout.tv_nsec / 1000000));
                if (++waits >= 2)
                {
                    suppressing = 0;
                }
            });

    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - 1 回目は、待つ間に記録による抑制が始まったものとしてピア 5 宛のエントリを返し、以降は停止を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(
            [&](potr_internal_send_queue *, potr_internal_payload_elem *out, cplat_atomic_i32 *)
            {
                order.push_back("pop");
                *out = elem;
                suppressing = 1;
                return POTR_OK;
            })
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - 送出の処理の存在確認と再検索で、ピアを 2 回検索すること。
    // [Pre-Assert手順] - 存在確認ではピアを返し、再検索では解放済みとして NULL を返す。
    EXPECT_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 5U))
        .WillOnce(
            [&](const potr_context *, potr_peer_id)
            {
                order.push_back("send");
                return &peer;
            })
        .WillOnce(Return(nullptr));

    // [Pre-Assert確認_正常系] - 自局の記録による抑制では、エントリを保留しないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_defer(_)).Times(0);

    // [Pre-Assert確認_異常系] - 取り出した 1 件を、送出の処理で POTR_ERR_DISCONNECTED の失敗として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED)).Times(1);

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。

    // [状態確認] - 送信スレッドの終了を待つ cplat_thread_join() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_thread_join(ctx.send_thread, cplat_timespan_infinity()));

    // [手順] - 停止を返した送信スレッドの終了を待つ。
    ctx.send_thread = nullptr;

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。

    // [確認_正常系] - 解除まで取り出さず、取り出した後に始まった抑制でも、解除まで送出の処理へ進まないこと。
    EXPECT_EQ((std::vector<std::string>{"wait 10", "wait 10", "pop", "wait 10", "send"}), order);

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
}

// 自局の記録による抑制が続いていても、1 対 1 と N:1 の送信スレッドが、停止の要求で終了することの確認
TEST(potrSendThreadTest, stop_ends_sender_while_trace_is_suppressing)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context single = {};
    potr_context multi = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&single.send_window_mutex);
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    std::atomic<int> single_waits(0);
    std::atomic<int> multi_waits(0);
    single.service.type = POTR_TYPE_UNICAST;
    single.role = POTR_ROLE_SENDER;
    single.global.max_payload = 1400U;
    single.send_wire_buf = wire_buf.data();
    single.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&single);
    multi.is_multi_peer = 1;
    multi.global.max_payload = 1400U;
    multi.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&multi);

    // [状態] - 通信記録を使う、片方向 unicast の送信者と N:1 のサーバーを用意する。
    elem.peer_id = POTR_PEER_NA;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;

    // [状態] - 追加のエントリはないものとする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));

    // [状態] - 記録による抑制が続くものとする。
    ON_CALL(mock_porter, potr_internal_trace_recorder_is_suppressing(_)).WillByDefault(Return(1));

    // [状態] - 状態の変化の待ちから、回数を数えて 1 [ms] 後に戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_wait_flow(&single.send_queue, _, _))
        .WillByDefault(
            [&single_waits](potr_internal_send_queue *, uint64_t *, cplat_timespan)
            {
                single_waits++;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            });

    // [状態] - N:1 のサーバーの状態の変化の待ちも、同じように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_wait_flow(&multi.send_queue, _, _))
        .WillByDefault(
            [&multi_waits](potr_internal_send_queue *, uint64_t *, cplat_timespan)
            {
                multi_waits++;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            });
    single.delivery.confirmed_seq = 1U; // [状態] - 送った DATA が、送った時点で相手に届いたものとする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 片方向 unicast の potr_internal_send_queue_pop() が 1 回以上呼び出されること。
    // [Pre-Assert手順] - 1 回目はエントリを返し、以降は停止を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&single.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - N:1 の potr_internal_send_queue_pop() が、停止を要求した後にだけ呼び出されること。
    // [Pre-Assert手順] - 停止を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&multi.send_queue, _, _))
        .WillRepeatedly(
            [&multi](potr_internal_send_queue *, potr_internal_payload_elem *, cplat_atomic_i32 *)
            {
                EXPECT_EQ(0, cplat_atomic_load_i32(&multi.send_thread_running, CPLAT_MEMORY_ORDER_ACQUIRE));
                return POTR_ERR_CANCELED;
            });

    // Act
    // [手順] - 2 つのサービスの send を開始する。
    int ret_single = potr_internal_send_thread_start(&single);
    int ret_multi = potr_internal_send_thread_start(&multi);

    // [手順] - どちらの送信スレッドも、抑制の解除を 2 回以上待つまで待つ (最長 10 秒)。
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while ((single_waits.load() < 2 || multi_waits.load() < 2) && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    const int single_waits_before_stop = single_waits.load();
    const int multi_waits_before_stop = multi_waits.load();

    // [手順] - 2 つのサービスの send を停止して終了を待つ。
    potr_internal_send_thread_stop(&single);
    potr_internal_send_thread_stop(&multi);

    // Assert
    EXPECT_EQ(POTR_OK, ret_single);         // [確認_正常系] - 片方向 unicast の開始に成功すること。
    EXPECT_EQ(POTR_OK, ret_multi);          // [確認_正常系] - N:1 の開始に成功すること。
    EXPECT_GE(single_waits_before_stop, 2); // [確認_正常系] - 片方向 unicast が、停止の前に抑制の解除を待っていること。
    EXPECT_GE(multi_waits_before_stop, 2);  // [確認_正常系] - N:1 が、停止の前に抑制の解除を待っていること。
    EXPECT_EQ(nullptr, single.send_thread); // [確認_正常系] - 片方向 unicast の送信スレッドが終了していること。
    EXPECT_EQ(nullptr, multi.send_thread);  // [確認_正常系] - N:1 の送信スレッドが終了していること。
}

// N:1 で、抑制の要求または送出上限を保持しているピアがなく保留もない場合に、ピアの抑制の判定を行わずに送出へ進むことの確認
TEST(potrSendThreadTest, n1_idle_peers_skip_flow_control_check)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    ctx.is_multi_peer = 1;               // [状態] - N:1 モードとする。
    ctx.global.max_payload = 1400U;      // [状態] - 最大ペイロード長を設定する。
    ctx.send_wire_buf = wire_buf.data(); // [状態] - 送信 wire 組立バッファーを設定する。
    delegate_real_cplat_local_lock_create(&ctx.peers_mutex);
    peer.active = 1;
    peer.peer_id = 5U;
    elem.peer_id = 5U;
    elem.flags = 0U;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;

    // [状態] - flow_tracked_peers と flow_deferred_head は 0 のまま (フロー制御パケットを受けていない) とする。
    // [状態] - 追加のエントリはないものとする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - 1 回目はピア 5 宛のエントリを返し、以降は停止を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - 送出の処理の存在確認と再検索だけで、ピアを 2 回検索すること。
    // [Pre-Assert手順] - 存在確認ではピアを返し、再検索では解放済みとして NULL を返す。
    EXPECT_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 5U)).WillOnce(Return(&peer)).WillOnce(Return(nullptr));

    // [Pre-Assert確認_正常系] - ピアの抑制の判定を呼び出さないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_peer_state(_, _, _, _, _)).Times(0);

    // [Pre-Assert確認_正常系] - エントリを保留しないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_defer(_)).Times(0);

    // [Pre-Assert確認_異常系] - 取り出した 1 件を、送出の処理で POTR_ERR_DISCONNECTED の失敗として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED)).Times(1);

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。
    potr_internal_send_thread_stop(&ctx);                   // [手順] - send を停止して終了を待つ。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。

    // [確認_正常系] - 保留の総数が 0 のままであること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.flow_deferred_total, CPLAT_MEMORY_ORDER_ACQUIRE));

    // Cleanup
    delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
}

// 1:1 の片方向 UDP で、受信者の管理表に要求が残っている可能性がない場合に、抑制の判定を行わずに送出することの確認
TEST(potrSendThreadTest, oneway_idle_sender_skips_flow_control_check)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    cplat_atomic_i32 completed;
    cplat_atomic_store_i32(&completed, 0, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.service.type = POTR_TYPE_UNICAST; // [状態] - 片方向 unicast の送信者とする。
    ctx.role = POTR_ROLE_SENDER;
    ctx.global.max_payload = 1400U;      // [状態] - 最大ペイロード長を設定する。
    ctx.send_wire_buf = wire_buf.data(); // [状態] - 送信 wire 組立バッファーを設定する。
    elem.peer_id = POTR_PEER_NA;
    elem.flags = 0U;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - flow_request_pending は 0、上限なし (通知済み) の状態とする。
    // [状態] - 追加のエントリはないものとする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));
    ctx.delivery.confirmed_seq = 1U; // [状態] - 送った DATA が、送った時点で相手に届いたものとする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - 1 回目はエントリを返し、以降は停止を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - 抑制の判定を呼び出さないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_suppressed(_, _, _, _)).Times(0);

    // [Pre-Assert確認_正常系] - 抑制の解除を待たないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wait_flow(_, _, _)).Times(0);

    // [Pre-Assert確認_正常系] - 取り出した 1 件の完了を 1 回通知すること。
    // [Pre-Assert手順] - potr_internal_send_queue_complete() から、completed を 1 にして戻る。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue))
        .WillOnce([&](potr_internal_send_queue *)
                  { cplat_atomic_store_i32(&completed, 1, CPLAT_MEMORY_ORDER_RELEASE); });

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。

    while (cplat_atomic_load_i32(&completed, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } // [手順] - 送信スレッドが、取り出した 1 件を完了させるまで待つ。

    potr_internal_send_thread_stop(&ctx); // [手順] - send を停止して終了を待つ。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);      // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(nullptr, ctx.send_thread); // [確認_正常系] - 送信スレッドが終了していること。
}

// unicast_bidir で DATA 送出時に POTR_FLAG_SEND_LIMIT と ack_num へ送出上限を相乗りさせることの確認
TEST(potrSendThreadTest, unicast_bidir_piggybacks_send_limit_on_data)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    std::vector<uint8_t> crypto_buf(POTR_PACKET_HEADER_SIZE + 1400U + POTR_CRYPTO_TAG_SIZE);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    potr_packet captured = {};
    int flow_token = 0;
    cplat_atomic_i32 completed;
    cplat_atomic_store_i32(&completed, 0, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.n_path = 1;
    ctx.sock[0] = (cplat_socket)5;
    ctx.global.max_payload = 1400U;
    ctx.send_wire_buf = wire_buf.data();
    ctx.crypto_buf = crypto_buf.data();
    ctx.crypto_buf_size = crypto_buf.size();
    ctx.flow_control = reinterpret_cast<struct potr_internal_flow_control *>(&flow_token);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELAXED);
    elem.peer_id = POTR_PEER_NA;
    elem.flags = 0U;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;

    // [状態] - unicast_bidir で flow_control を非 NULL にし、相乗り対象の構成にする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));
    ctx.delivery.confirmed_seq = 1U; // [状態] - 送った DATA が、送った時点で相手に届いたものとする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - potr_internal_send_queue_pop() から、1 回目は elem を設定して POTR_OK を返し、以降は POTR_ERR_CANCELED を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - 送出上限の相乗り関数を 1 回呼び出し、123 を受け取ること。
    // [Pre-Assert手順] - potr_internal_flow_control_piggyback_limit() から、送出上限に 123 を設定して 1 を返す。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_piggyback_limit(&ctx, POTR_PEER_NA, _))
        .WillOnce(DoAll(SetArgPointee<2>(123U), Return(1)));

    // [Pre-Assert確認_正常系] - DATA 送出の成功後に相乗り上限を記録すること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_piggyback_complete(&ctx, POTR_PEER_NA, 123U, 1)).Times(1);

    // [Pre-Assert確認_正常系] - 送出された DATA パケットを解析できること。
    // [Pre-Assert手順] - potr_internal_udp_sendto() から、送出パケットを解析して captured に格納し、POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, _, _, _, _))
        .WillOnce(
            [&](potr_context *, int, const void *buf, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&captured, buf, size));
                return POTR_OK;
            });

    // [Pre-Assert確認_正常系] - potr_internal_send_queue_complete() が ctx.send_queue のアドレスを指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_send_queue_complete() から、completed を 1 にして戻る。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue))
        .WillOnce([&](potr_internal_send_queue *)
                  { cplat_atomic_store_i32(&completed, 1, CPLAT_MEMORY_ORDER_RELEASE); });

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - 送信スレッドを開始する。

    while (cplat_atomic_load_i32(&completed, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    potr_internal_send_thread_stop(&ctx); // [手順] - 送信スレッドを停止する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。

    // [確認_正常系] - DATA フラグと POTR_FLAG_SEND_LIMIT の両方が立つこと。
    EXPECT_EQ((uint16_t)(POTR_FLAG_DATA | POTR_FLAG_SEND_LIMIT), captured.flags);
    EXPECT_EQ(123U, captured.ack_num); // [確認_正常系] - ack_num に送出上限 123 が載ること。
}

// unicast_bidir_n1 サーバーで DATA 送出時にピアごとの送出上限を相乗りさせることの確認
TEST(potrSendThreadTest, unicast_bidir_n1_piggybacks_send_limit_on_data)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    std::vector<uint8_t> crypto_buf(POTR_PACKET_HEADER_SIZE + 1400U + POTR_CRYPTO_TAG_SIZE);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    potr_packet captured = {};
    int flow_token = 0;
    cplat_atomic_i32 completed;
    cplat_atomic_store_i32(&completed, 0, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    ctx.n_path = 1;
    ctx.sock[0] = (cplat_socket)6;
    ctx.global.max_payload = 1400U;
    ctx.send_wire_buf = wire_buf.data();
    ctx.crypto_buf = crypto_buf.data();
    ctx.crypto_buf_size = crypto_buf.size();
    ctx.flow_control = reinterpret_cast<struct potr_internal_flow_control *>(&flow_token);
    delegate_real_cplat_local_lock_create(&ctx.peers_mutex);
    delegate_real_cplat_local_lock_create(&peer.send_window_mutex);
    peer.active = 1;
    peer.peer_id = 5U;
    peer.dest_addr[0].address = 0x0100007FU;
    peer.dest_addr[0].port = cplat_hton16(9000);
    elem.peer_id = 5U;
    elem.flags = 0U;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;

    // [状態] - N:1 サーバーのピア 5 宛 DATA 送出で相乗り対象にする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - potr_internal_send_queue_pop() から、1 回目は elem を設定して POTR_OK を返し、以降は POTR_ERR_CANCELED を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - potr_internal_peer_find_by_id() が ctx のアドレス、5 を指定して 任意の回数呼び出されること。
    // [Pre-Assert手順] - potr_internal_peer_find_by_id() から peer のアドレスを返す。
    EXPECT_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 5U)).WillRepeatedly(Return(&peer));

    // [Pre-Assert確認_正常系] - ピア 5 の送出上限 456 を取得すること。
    // [Pre-Assert手順] - potr_internal_flow_control_piggyback_limit() から、送出上限に 456 を設定して 1 を返す。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_piggyback_limit(&ctx, 5U, _))
        .WillOnce(DoAll(SetArgPointee<2>(456U), Return(1)));

    // [Pre-Assert確認_正常系] - DATA 送出の成功後に相乗り上限を記録すること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_piggyback_complete(&ctx, 5U, 456U, 1)).Times(1);

    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が ctx のアドレス、0 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_udp_sendto() から、送出パケットを解析して captured に格納し、POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, _, _, _, _))
        .WillOnce(
            [&](potr_context *, int, const void *buf, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&captured, buf, size));
                return POTR_OK;
            });

    // [Pre-Assert確認_正常系] - potr_internal_send_queue_complete() が ctx.send_queue のアドレスを指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_send_queue_complete() から、completed を 1 にして戻る。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue))
        .WillOnce([&](potr_internal_send_queue *)
                  { cplat_atomic_store_i32(&completed, 1, CPLAT_MEMORY_ORDER_RELEASE); });

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - 送信スレッドを開始する。

    while (cplat_atomic_load_i32(&completed, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    potr_internal_send_thread_stop(&ctx); // [手順] - 送信スレッドを停止する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。

    // [確認_正常系] - DATA フラグと POTR_FLAG_SEND_LIMIT の両方が立つこと。
    EXPECT_EQ((uint16_t)(POTR_FLAG_DATA | POTR_FLAG_SEND_LIMIT), captured.flags);
    EXPECT_EQ(456U, captured.ack_num); // [確認_正常系] - ack_num に送出上限 456 が載ること。

    // Cleanup
    delegate_real_cplat_local_lock_dispose(peer.send_window_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
}

// 片方向 unicast では flow_control があっても相乗り関数を呼ばず POTR_FLAG_SEND_LIMIT を立てないことの確認
TEST(potrSendThreadTest, oneway_unicast_does_not_piggyback_send_limit)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    std::vector<uint8_t> crypto_buf(POTR_PACKET_HEADER_SIZE + 1400U + POTR_CRYPTO_TAG_SIZE);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    potr_packet captured = {};
    int flow_token = 0;
    cplat_atomic_i32 completed;
    cplat_atomic_store_i32(&completed, 0, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.role = POTR_ROLE_SENDER;
    ctx.n_path = 1;
    ctx.sock[0] = (cplat_socket)5;
    ctx.global.max_payload = 1400U;
    ctx.send_wire_buf = wire_buf.data();
    ctx.crypto_buf = crypto_buf.data();
    ctx.crypto_buf_size = crypto_buf.size();
    ctx.flow_control = reinterpret_cast<struct potr_internal_flow_control *>(&flow_token);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELAXED);
    elem.peer_id = POTR_PEER_NA;
    elem.flags = 0U;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;

    // [状態] - potr_internal_send_queue_peek() から POTR_ERR_EMPTY を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));
    ctx.delivery.confirmed_seq = 1U; // [状態] - 送った DATA が、送った時点で相手に届いたものとする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - potr_internal_send_queue_pop() から、1 回目は elem を設定して POTR_OK を返し、以降は POTR_ERR_CANCELED を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - 片方向 unicast では相乗り関数を呼び出さないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_piggyback_limit(_, _, _)).Times(0);

    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が ctx のアドレス、0 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_udp_sendto() から、送出パケットを解析して captured に格納し、POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, _, _, _, _))
        .WillOnce(
            [&](potr_context *, int, const void *buf, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&captured, buf, size));
                return POTR_OK;
            });

    // [Pre-Assert確認_正常系] - potr_internal_send_queue_complete() が ctx.send_queue のアドレスを指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_send_queue_complete() から、completed を 1 にして戻る。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue))
        .WillOnce([&](potr_internal_send_queue *)
                  { cplat_atomic_store_i32(&completed, 1, CPLAT_MEMORY_ORDER_RELEASE); });

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - 送信スレッドを開始する。

    while (cplat_atomic_load_i32(&completed, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    potr_internal_send_thread_stop(&ctx); // [手順] - 送信スレッドを停止する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);            // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(POTR_FLAG_DATA, captured.flags); // [確認_正常系] - POTR_FLAG_SEND_LIMIT が立たないこと。
    EXPECT_EQ(0U, captured.ack_num);           // [確認_正常系] - ack_num が 0 であること。
}

namespace
{

/** 片方向 UDP の通信種別ごとに、DATA の送信時刻を記録するかの組です。 */
struct DataSendTimeParam
{
    const char *name;
    potr_type type;
    int records;
};

void PrintTo(const DataSendTimeParam &, std::ostream *);
void PrintTo(const DataSendTimeParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", records: " << p.records;
}

} // namespace

class potrSendThreadDataSendTimeTest : public TestWithParam<DataSendTimeParam>
{
};

// 片方向 UDP の送信者が、DATA の送信中の PING を抑える RAW の 3 種だけ、DATA の送信時刻を記録することの確認
// どの種別でも、DATA の送信でヘルス スレッドを起こさない。
TEST_P(potrSendThreadDataSendTimeTest, only_raw_types_record_data_send_time)
{
    // Arrange
    const DataSendTimeParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    std::vector<uint8_t> crypto_buf(POTR_PACKET_HEADER_SIZE + 1400U + POTR_CRYPTO_TAG_SIZE);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    ctx.service.type = param.type;
    ctx.role = POTR_ROLE_SENDER;
    ctx.n_path = 1;
    ctx.sock[0] = (cplat_socket)5;
    ctx.health_interval = potr_time_setting{cplat_timespan{0, 100000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.global.max_payload = 1400U;
    ctx.send_wire_buf = wire_buf.data();
    ctx.crypto_buf = crypto_buf.data();
    ctx.crypto_buf_size = crypto_buf.size();
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態] - PING 間隔 100 ms の、param.type の送信者を用意する。
    elem.peer_id = POTR_PEER_NA;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;

    // [状態] - 追加のエントリはないものとする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));

    // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 234 [ms] の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 234000000};
                return CPLAT_OK;
            });

    ctx.delivery.confirmed_seq = 1U; // [状態] - 送った DATA が、送った時点で相手に届いたものとする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - 1 回目は DATA エントリを返し、以降は停止を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - DATA を 1 回送出すること。
    // [Pre-Assert手順] - DATA の送出成功を返す。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, _, _, _, _)).WillOnce(Return(POTR_OK));

    // [Pre-Assert確認_正常系] - ヘルス スレッドの起床を要求しないこと。
    EXPECT_CALL(mock_porter, potr_internal_health_thread_wake(_)).Times(0);

    // [Pre-Assert確認_正常系] - 取り出した DATA エントリを成功として 1 回完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(1);

    // [Pre-Assert確認_正常系] - 送出した時刻 (1 秒 234 [ms]) の記録が、param.records 回であること。
    EXPECT_CALL(mock_porter,
                potr_internal_health_send_data_record(
                    &ctx, 0, Truly([](cplat_monotonic_time at) { return at.tv_sec == 1 && at.tv_nsec == 234000000; })))
        .Times(param.records);

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - 送信スレッドを開始する。
    potr_internal_send_thread_stop(&ctx);                   // [手順] - 送信スレッドを停止して終了を待つ。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。
}

INSTANTIATE_TEST_SUITE_P(Types, potrSendThreadDataSendTimeTest,
                         Values(DataSendTimeParam{"unicast", POTR_TYPE_UNICAST, 0},
                                DataSendTimeParam{"multicast", POTR_TYPE_MULTICAST, 0},
                                DataSendTimeParam{"broadcast", POTR_TYPE_BROADCAST, 0},
                                DataSendTimeParam{"unicast_raw", POTR_TYPE_UNICAST_RAW, 1},
                                DataSendTimeParam{"multicast_raw", POTR_TYPE_MULTICAST_RAW, 1},
                                DataSendTimeParam{"broadcast_raw", POTR_TYPE_BROADCAST_RAW, 1}),
                         [](const TestParamInfo<DataSendTimeParam> &param_info)
                         { return std::string(param_info.param.name); });

// DATA の送出失敗では相乗りの通知時刻を更新しないことの確認
TEST(potrSendThreadTest, failed_data_send_does_not_record_piggyback)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
    std::vector<uint8_t> crypto_buf(POTR_PACKET_HEADER_SIZE + 1400U + POTR_CRYPTO_TAG_SIZE);
    uint8_t payload[4] = {1U, 2U, 3U, 4U};
    potr_internal_payload_elem elem = {};
    potr_packet captured = {};
    int flow_token = 0;
    cplat_atomic_i32 completed;
    cplat_atomic_store_i32(&completed, 0, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.n_path = 1;
    ctx.sock[0] = (cplat_socket)5;
    ctx.global.max_payload = 1400U;
    ctx.send_wire_buf = wire_buf.data();
    ctx.crypto_buf = crypto_buf.data();
    ctx.crypto_buf_size = crypto_buf.size();
    ctx.flow_control = reinterpret_cast<struct potr_internal_flow_control *>(&flow_token);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELAXED);
    elem.peer_id = POTR_PEER_NA;
    elem.flags = 0U;
    elem.payload_size = (uint16_t)sizeof(payload);
    elem.payload = payload;

    // [状態] - unicast_bidir で flow_control を非 NULL にし、相乗り対象の構成にする。
    ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));
    ctx.delivery.confirmed_seq = 1U; // [状態] - 送った DATA が、送った時点で相手に届いたものとする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
    // [Pre-Assert手順] - potr_internal_send_queue_pop() から、1 回目は elem を設定して POTR_OK を返し、以降は POTR_ERR_CANCELED を返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
        .WillRepeatedly(Return(POTR_ERR_CANCELED));

    // [Pre-Assert確認_正常系] - 送出上限の相乗り関数を 1 回呼び出し、123 を受け取ること。
    // [Pre-Assert手順] - potr_internal_flow_control_piggyback_limit() から、送出上限に 123 を設定して 1 を返す。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_piggyback_limit(&ctx, POTR_PEER_NA, _))
        .WillOnce(DoAll(SetArgPointee<2>(123U), Return(1)));

    // [Pre-Assert確認_正常系] - DATA 送出に失敗した場合は通知を記録せず予約を解除すること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_piggyback_complete(&ctx, POTR_PEER_NA, 123U, 0)).Times(1);

    // [Pre-Assert確認_正常系] - 送出された DATA パケットを解析できること。
    // [Pre-Assert手順] - potr_internal_udp_sendto() から、送出パケットを解析して captured に格納し、POTR_ERR_IO を返す。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, _, _, _, _))
        .WillOnce(
            [&](potr_context *, int, const void *buf, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&captured, buf, size));
                return POTR_ERR_IO;
            });

    // [Pre-Assert確認_正常系] - potr_internal_send_queue_complete() が ctx.send_queue のアドレスを指定して 1 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_send_queue_complete() から、completed を 1 にして戻る。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue))
        .WillOnce([&](potr_internal_send_queue *)
                  { cplat_atomic_store_i32(&completed, 1, CPLAT_MEMORY_ORDER_RELEASE); });

    // Act
    int actual_ret = potr_internal_send_thread_start(&ctx); // [手順] - 送信スレッドを開始する。

    while (cplat_atomic_load_i32(&completed, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    potr_internal_send_thread_stop(&ctx); // [手順] - 送信スレッドを停止する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。

    // [確認_正常系] - DATA フラグと POTR_FLAG_SEND_LIMIT の両方が立つこと。
    EXPECT_EQ((uint16_t)(POTR_FLAG_DATA | POTR_FLAG_SEND_LIMIT), captured.flags);
    EXPECT_EQ(123U, captured.ack_num); // [確認_正常系] - ack_num に送出上限 123 が載ること。
}

// 1:1 と N:1 で全経路の DATA 送信が失敗しても、last_valid_data_send_at は変えず、flow_last_data_send_at は更新し、時計取得失敗時は前回値を保つことの確認
TEST(potrSendThreadTest, all_path_send_failure_updates_flow_last_send_only_and_preserves_on_clock_failure)
{
    // 1:1 ケース (時計成功 -> flow_last_data_send_at 更新、last_valid_data_send_at 不変)
    {
        // Arrange
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};

        // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
        porter_test_owned_lock window_lock(&ctx.send_window_mutex);
        std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
        std::vector<uint8_t> crypto_buf(POTR_PACKET_HEADER_SIZE + 1400U + POTR_CRYPTO_TAG_SIZE);
        uint8_t payload[4] = {1U, 2U, 3U, 4U};
        potr_internal_payload_elem elem = {};
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
        ctx.role = POTR_ROLE_SENDER;
        ctx.n_path = 1;
        ctx.sock[0] = (cplat_socket)5;
        ctx.global.max_payload = 1400U;
        ctx.send_wire_buf = wire_buf.data();
        ctx.crypto_buf = crypto_buf.data();
        ctx.crypto_buf_size = crypto_buf.size();
        ctx.health_send_state[0].last_valid_data_send_at = cplat_monotonic_time{0, 100000000};
        ctx.health_send_state[0].has_last_valid_data_send = 1;
        potr_internal_optional_monotonic_time_set(&ctx.flow_last_data_send_at, cplat_monotonic_time{0, 200000000});
        cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELAXED);
        elem.peer_id = POTR_PEER_NA;
        elem.payload_size = (uint16_t)sizeof(payload);
        elem.payload = payload;

        // [状態] - potr_internal_send_queue_peek() から POTR_ERR_EMPTY を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));

        // [状態] - cplat_monotonic_time_now() から、出力引数に 0 秒 999 [ms] の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [](cplat_monotonic_time *out)
                {
                    *out = cplat_monotonic_time{0, 999000000};
                    return CPLAT_OK;
                });
        ctx.delivery.confirmed_seq = 1U; // [状態] - 送った DATA が、送った時点で相手に届いたものとする。

        // Pre-Assert
        // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
        // [Pre-Assert手順] - potr_internal_send_queue_pop() から、1 回目は elem を設定して POTR_OK を返し、以降は POTR_ERR_CANCELED を返す。
        EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
            .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
            .WillRepeatedly(Return(POTR_ERR_CANCELED));

        // [Pre-Assert確認_異常系] - potr_internal_udp_sendto() が ctx のアドレス、0 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - potr_internal_udp_sendto() から POTR_ERR_IO を返す。
        EXPECT_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, _, _, _, _)).WillOnce(Return(POTR_ERR_IO));

        // [Pre-Assert確認_異常系] - potr_internal_send_queue_complete() が ctx.send_queue のアドレスを指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(1);

        // Act
        // [確認_正常系] - potr_internal_send_thread_start() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_thread_start(&ctx));
        potr_internal_send_thread_stop(&ctx);

        // Assert
        // [確認_異常系] - ctx.health_send_state[0].last_valid_data_send_at.tv_sec が 0 であること。(送信失敗で DATA の送信時刻を更新しないことの確認)
        EXPECT_EQ(0, ctx.health_send_state[0].last_valid_data_send_at.tv_sec);

        // [確認_異常系] - ctx.health_send_state[0].last_valid_data_send_at.tv_nsec が 100000000 であること。
        EXPECT_EQ(100000000, ctx.health_send_state[0].last_valid_data_send_at.tv_nsec);

        // [確認_正常系] - ctx.flow_last_data_send_at.value.tv_sec が 0 であること。
        EXPECT_EQ(0, ctx.flow_last_data_send_at.value.tv_sec);

        // [確認_正常系] - ctx.flow_last_data_send_at.value.tv_nsec が 999000000 であること。(送信失敗でも最終送信時刻を更新することの確認)
        EXPECT_EQ(999000000, ctx.flow_last_data_send_at.value.tv_nsec);
    }

    // N:1 ケース (時計成功で peer.flow_last_data_send_at 更新、時計失敗で前回値保持)
    {
        // Arrange_2
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        potr_internal_peer_context peer = {};
        std::vector<uint8_t> wire_buf(POTR_PACKET_HEADER_SIZE + 1400U);
        std::vector<uint8_t> crypto_buf(POTR_PACKET_HEADER_SIZE + 1400U + POTR_CRYPTO_TAG_SIZE);
        uint8_t payload[4] = {1U, 2U, 3U, 4U};
        potr_internal_payload_elem elem = {};
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
        ctx.is_multi_peer = 1;
        ctx.n_path = 1;
        ctx.sock[0] = (cplat_socket)6;
        ctx.global.max_payload = 1400U;
        ctx.send_wire_buf = wire_buf.data();
        ctx.crypto_buf = crypto_buf.data();
        ctx.crypto_buf_size = crypto_buf.size();
        delegate_real_cplat_local_lock_create(&ctx.peers_mutex);
        delegate_real_cplat_local_lock_create(&peer.send_window_mutex);
        peer.active = 1;
        peer.peer_id = 5U;
        peer.dest_addr[0].address = 0x0100007FU;
        peer.dest_addr[0].port = cplat_hton16(9000);
        potr_internal_optional_monotonic_time_set(&peer.flow_last_data_send_at, cplat_monotonic_time{0, 300000000});
        elem.peer_id = 5U;
        elem.payload_size = (uint16_t)sizeof(payload);
        elem.payload = payload;

        // [状態] - potr_internal_send_queue_peek() から POTR_ERR_EMPTY を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));

        // [状態] - potr_internal_peer_find_by_id() から peer のアドレスを返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_peer_find_by_id(&ctx, 5U)).WillByDefault(Return(&peer));

        // Pre-Assert_2
        // [Pre-Assert確認_異常系] - cplat_monotonic_time_now() が 2 回以上呼び出されること。
        // [Pre-Assert手順] - cplat_monotonic_time_now() から、1 回目は CPLAT_ERR_UNKNOWN を返し、2 回目は出力引数に 0 秒 888 [ms] の時刻を設定して CPLAT_OK を返し、以降は CPLAT_ERR_UNKNOWN を返す。
        EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillOnce(Return(CPLAT_ERR_UNKNOWN))
            .WillOnce(
                [](cplat_monotonic_time *out)
                {
                    *out = cplat_monotonic_time{0, 888000000};
                    return CPLAT_OK;
                })
            .WillRepeatedly(Return(CPLAT_ERR_UNKNOWN));

        // [Pre-Assert確認_異常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 2 回以上呼び出されること。
        // [Pre-Assert手順] - potr_internal_send_queue_pop() から、1 回目と 2 回目は elem を設定して POTR_OK を返し、以降は POTR_ERR_CANCELED を返す。
        EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
            .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
            .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
            .WillRepeatedly(Return(POTR_ERR_CANCELED));

        // [Pre-Assert確認_異常系] - potr_internal_udp_sendto() が ctx のアドレス、0 を指定して 2 回呼び出されること。
        // [Pre-Assert手順] - potr_internal_udp_sendto() から POTR_ERR_IO を返す。
        EXPECT_CALL(mock_porter, potr_internal_udp_sendto(&ctx, 0, _, _, _, _))
            .Times(2)
            .WillRepeatedly(Return(POTR_ERR_IO));

        // [Pre-Assert確認_異常系] - potr_internal_send_queue_complete() が ctx.send_queue のアドレスを指定して 2 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(2);

        // Act_2
        // [確認_正常系] - potr_internal_send_thread_start() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_thread_start(&ctx));
        potr_internal_send_thread_stop(&ctx);

        // Assert_2
        // [確認_異常系] - peer.flow_last_data_send_at.value.tv_sec が 0 であること。
        EXPECT_EQ(0, peer.flow_last_data_send_at.value.tv_sec);

        // [確認_異常系] - peer.flow_last_data_send_at.value.tv_nsec が 888000000 であること。(時計の取得失敗では前回の値を保持することの確認)
        EXPECT_EQ(888000000, peer.flow_last_data_send_at.value.tv_nsec);

        // Cleanup
        delegate_real_cplat_local_lock_dispose(peer.send_window_mutex);
        delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
    }
}
