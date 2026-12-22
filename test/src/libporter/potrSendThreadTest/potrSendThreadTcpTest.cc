#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <mock_string.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <cplat/net/byteorder.h>
#include <algorithm>
#include <chrono>
#include <thread>
#include <cstring>
#include <deque>
#include <vector>

using namespace testing;

class potrSendThreadTcpTest : public Test
{
  protected:
    // [サブ手順 名前=potrSendThreadTcpTest.SetUp]
    void SetUp() override
    {
        memset(&ctx, 0, sizeof(ctx));
        wire_buf.assign(POTR_PACKET_HEADER_SIZE + 1400U, 0U);
        ctx.service.type = POTR_TYPE_TCP_BIDIR; // [状態] - TCP_BIDIR とする。
        ctx.global.max_payload = 1400U;         // [状態] - 最大ペイロード長を設定する。
        sealed_buf.assign(POTR_PACKET_HEADER_SIZE + 1400U + POTR_CRYPTO_TAG_SIZE, 0U);
        ctx.crypto_buf = sealed_buf.data();
        ctx.crypto_buf_size = sealed_buf.size();
        ctx.send_wire_buf = wire_buf.data(); // [状態] - 送信 wire 組立バッファーを設定する。
        ctx.n_path = 1;                      // [状態] - path 数を 1 とする。
        ctx.tcp_conn_fd[0] = conn_fd;        // [状態] - path 0 を接続済みとする。
        cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
        delegate_real_cplat_local_lock_create(&ctx.tcp_send_mutex[0]);
        // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
        delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);
        elem.peer_id = POTR_PEER_NA;
        elem.flags = 0U;
        elem.payload_size = (uint16_t)sizeof(payload);
        elem.payload = payload;
        ON_CALL(mock_porter, potr_internal_window_send_push(&ctx.send_window, _))
            .WillByDefault(
                [](potr_internal_window *window, const potr_packet *)
                {
                    window->next_seq++;
                    return POTR_OK;
                }); // [状態] - DATA 保持時に送信通番を進める。
        ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _))
            .WillByDefault(Return(POTR_ERR_EMPTY)); // [状態] - 追加のエントリはないものとする。
        // [状態] - potr_internal_send_queue_pop() から POTR_ERR_CANCELED を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
            .WillByDefault(Return(POTR_ERR_CANCELED));
        ON_CALL(mock_porter, potr_internal_tcp_check_writable(&ctx, 0))
            .WillByDefault(Return(POTR_OK)); // [状態] - 送信バッファーに空きがあるものとする。
        ON_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _))
            .WillByDefault(Return(POTR_OK)); // [状態] - 書き込みは成功するものとする。
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrSendThreadTcpTest.TearDown]
    void TearDown() override
    {
        delegate_real_cplat_local_lock_dispose(ctx.tcp_send_mutex[0]);
        delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrSendThreadTcpTest.runOneEntry]
    int runOneEntry()
    {
        // [Pre-Assert確認_正常系] - potr_internal_send_queue_pop() が ctx.send_queue のアドレスを指定して 1 回以上呼び出されること。
        // [Pre-Assert手順] - 1 回目はエントリを 1 件返し、以降は停止を返す。
        EXPECT_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
            .WillOnce(DoAll(SetArgPointee<1>(elem), Return(POTR_OK)))
            .WillRepeatedly(Return(POTR_ERR_CANCELED));
        int ret = potr_internal_send_thread_start(&ctx); // [手順] - send を開始する。
        potr_internal_send_thread_stop(&ctx);            // [手順] - send を停止して終了を待つ。
        return ret;
    }
    // [サブ手順終了]

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx;
    std::vector<uint8_t> wire_buf;
    std::vector<uint8_t> sealed_buf;
    uint8_t payload[8] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    potr_internal_payload_elem elem = {};
    const cplat_socket conn_fd = (cplat_socket)7;
};

// TCP の DATA の前に、同じ path へ未通知の経路状態を書き込むことの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, announces_path_state_before_data)
{
    // Arrange

    // Pre-Assert
    {
        InSequence seq;
        // [Pre-Assert確認_正常系] - DATA の前に path 0 の経路状態の通知を 1 回呼び出すこと。
        // [Pre-Assert手順] - 通知の成功を返す。
        EXPECT_CALL(mock_porter, potr_internal_tcp_announce_ping_state_locked(&ctx, 0)).WillOnce(Return(POTR_OK));
        // [Pre-Assert確認_正常系] - 通知の後に DATA を 1 回書き込むこと。
        // [Pre-Assert手順] - 書き込みの成功を返す。
        EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _)).WillOnce(Return(POTR_OK));
    }
    // [Pre-Assert確認_正常系] - 取り出した 1 件を成功として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(1);
    // [Pre-Assert確認_正常系] - 送信失敗として完了させないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(_, _)).Times(0);

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(1U, ctx.send_window.next_seq); // [確認_正常系] - 書き込んだ DATA の通番を消費すること。
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

// TCP の唯一の path の送信バッファーに空きがない場合も、DATA を捨てずに書き込むことの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, full_single_path_writes_instead_of_dropping)
{
    // Arrange
    ON_CALL(mock_porter, potr_internal_tcp_check_writable(&ctx, 0))
        .WillByDefault(Return(POTR_ERR_TIMEOUT)); // [状態] - 送信バッファーに空きがないものとする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 空きを待って DATA を 1 回書き込むこと。
    // [Pre-Assert手順] - 書き込みの成功を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _)).WillOnce(Return(POTR_OK));
    // [Pre-Assert確認_正常系] - 取り出した 1 件を成功として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(1);

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(1U, ctx.send_window.next_seq); // [確認_正常系] - 書き込んだ DATA の通番を消費すること。
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

// TCP の書き込みに失敗した場合、path を停止し、取り出した件数分を送信失敗として完了させることの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, write_failure_completes_entries_as_failed)
{
    // Arrange

    // Pre-Assert
    // [Pre-Assert確認_異常系] - DATA の書き込みを 1 回試みること。
    // [Pre-Assert手順] - 書き込みの失敗を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _)).WillOnce(Return(POTR_ERR_IO));
    // [Pre-Assert確認_異常系] - 取り出した 1 件を POTR_ERR_DISCONNECTED の送信失敗として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED)).Times(1);
    // [Pre-Assert確認_異常系] - 成功として完了させないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(_)).Times(0);

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(0U, ctx.send_window.next_seq); // [確認_異常系] - 書き込めなかった DATA の通番を消費しないこと。
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

// 経路状態の通知に失敗した場合、DATA を書き込まずに path を停止することの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, announce_failure_stops_path_without_data)
{
    // Arrange

    // Pre-Assert
    // [Pre-Assert確認_異常系] - path 0 の経路状態の通知を 1 回呼び出すこと。
    // [Pre-Assert手順] - 通知の失敗を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_announce_ping_state_locked(&ctx, 0)).WillOnce(Return(POTR_ERR_IO));
    // [Pre-Assert確認_異常系] - DATA を書き込まないこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(_, _, _, _, _, _)).Times(0);
    // [Pre-Assert確認_異常系] - 通知できなかった path へ閉じる要求を発行すること。
    EXPECT_CALL(mock_porter, potr_internal_tcp_conn_request_close(&ctx, 0, 0U)).Times(1);
    // [Pre-Assert確認_異常系] - 取り出した 1 件を POTR_ERR_DISCONNECTED の送信失敗として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED)).Times(1);

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(0U, ctx.send_window.next_seq); // [確認_異常系] - 書き込めなかった DATA の通番を消費しないこと。
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

// 送信バッファー警告抑止カウンターが 0 から 0 になることの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, suppress_counter_zero_stays_zero)
{
    // Arrange
    ctx.buf_full_suppress_cnt[0] = 0; // [状態] - 送信前の抑止カウンターを設定する。

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);             // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(0, ctx.buf_full_suppress_cnt[0]); // [確認_正常系] - 送信後の抑止カウンターが 0 であること。
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

// 送信バッファー警告抑止カウンターが POTR_TCP_BUF_FULL_SUPPRESS_COUNT - 1 から POTR_TCP_BUF_FULL_SUPPRESS_COUNT になることの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, suppress_counter_below_limit_reaches_limit)
{
    // Arrange
    ctx.buf_full_suppress_cnt[0] = POTR_TCP_BUF_FULL_SUPPRESS_COUNT - 1; // [状態] - 送信前の抑止カウンターを設定する。

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。
    // [確認_正常系] - 送信後の抑止カウンターが POTR_TCP_BUF_FULL_SUPPRESS_COUNT であること。
    EXPECT_EQ(POTR_TCP_BUF_FULL_SUPPRESS_COUNT, ctx.buf_full_suppress_cnt[0]);
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

// 送信バッファー警告抑止カウンターが POTR_TCP_BUF_FULL_SUPPRESS_COUNT から 0 になることの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, suppress_counter_exceeding_limit_resets)
{
    // Arrange
    ctx.buf_full_suppress_cnt[0] = POTR_TCP_BUF_FULL_SUPPRESS_COUNT; // [状態] - 送信前の抑止カウンターを設定する。

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);             // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(0, ctx.buf_full_suppress_cnt[0]); // [確認_正常系] - 送信後の抑止カウンターが 0 であること。
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

// 暗号化時にパッキング平文を認証タグ分の上限内に保つことの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, encrypted_packet_packing_reserves_tag_capacity)
{
    // Arrange
    std::vector<uint8_t> first_payload(POTR_DEFAULT_MAX_PAYLOAD - POTR_CRYPTO_TAG_SIZE - POTR_PAYLOAD_ELEM_HDR_SIZE,
                                       1U);
    uint8_t next_payload = 2U;
    potr_internal_payload_elem next_elem = {};
    size_t encrypted_plaintext_len = 0U;
    ctx.global.max_payload = POTR_DEFAULT_MAX_PAYLOAD;
    ctx.service.encrypt_enabled = 1; // [状態] - パケットを暗号化する。
    elem.payload_size = static_cast<uint16_t>(first_payload.size());
    elem.payload = first_payload.data();
    next_elem.peer_id = POTR_PEER_NA;
    next_elem.flags = 0U;
    next_elem.payload_size = 1U;
    next_elem.payload = &next_payload;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 追加エレメントを 1 回確認すること。
    // [Pre-Assert手順] - 認証タグ分の上限を超える追加エレメントを返す。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_peek(&ctx.send_queue, _))
        .WillOnce(DoAll(SetArgPointee<1>(next_elem), Return(POTR_OK)));
    // [Pre-Assert確認_正常系] - 72 [byte]の AAD を指定して暗号化が 1 回呼ばれること。
    // [Pre-Assert手順] - 暗号化する平文長を記録して実際の暗号化へ委譲する。
    EXPECT_CALL(mock_cplat, cplat_crypto_encrypt(_, _, _, _, _, _, _, POTR_PACKET_HEADER_SIZE))
        .WillOnce(
            [&](uint8_t *out, size_t *dst_size, const uint8_t *in, size_t src_size, const uint8_t *key,
                const uint8_t *nonce, const uint8_t *aad, size_t aad_size)
            {
                encrypted_plaintext_len = src_size;
                return delegate_real_cplat_crypto_encrypt(out, dst_size, in, src_size, key, nonce, aad, aad_size);
            });
    // [Pre-Assert確認_正常系] - 上限を超える追加エレメントを取り出さないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_try_pop(&ctx.send_queue, _)).Times(0);

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - パケットの送信処理が成功すること。
    // [確認_正常系] - 暗号化する平文長が最大ペイロードから認証タグ長を引いた値であること。
    EXPECT_EQ(POTR_DEFAULT_MAX_PAYLOAD - POTR_CRYPTO_TAG_SIZE, encrypted_plaintext_len);
    // [確認_正常系] - 暗号化する平文長が最大ペイロードから認証タグ長を引いた値を超えないこと。
    EXPECT_LE(encrypted_plaintext_len, POTR_DEFAULT_MAX_PAYLOAD - POTR_CRYPTO_TAG_SIZE);
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

// TCP の DATA 書き込み成功時に tcp_peer_fin_received == 1 なら tcp_sent_after_peer_fin が 1 になることの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, data_write_after_peer_fin_sets_sent_after_peer_fin)
{
    // Arrange
    cplat_atomic_store_i32(&ctx.tcp_peer_fin_received, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_sent_after_peer_fin, 0, CPLAT_MEMORY_ORDER_RELAXED);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - DATA の書き込みを 1 回行うこと。
    // [Pre-Assert手順] - potr_internal_tcp_send_all_locked() から POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _)).WillOnce(Return(POTR_OK));

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。
    // [確認_正常系] - 相手 FIN 受理後の送信フラグが 1 になること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.tcp_sent_after_peer_fin, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

// TCP の DATA 書き込み成功時に tcp_peer_fin_received == 0 なら tcp_sent_after_peer_fin が 0 のままであることの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, data_write_before_peer_fin_keeps_sent_after_peer_fin_zero)
{
    // Arrange
    cplat_atomic_store_i32(&ctx.tcp_peer_fin_received, 0, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_sent_after_peer_fin, 0, CPLAT_MEMORY_ORDER_RELAXED);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - DATA の書き込みを 1 回行うこと。
    // [Pre-Assert手順] - potr_internal_tcp_send_all_locked() から POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _)).WillOnce(Return(POTR_OK));

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。
    // [確認_正常系] - 相手 FIN 未受理のため送信フラグが 0 のままであること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.tcp_sent_after_peer_fin, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

// TCP の DATA 書き込み失敗時は tcp_peer_fin_received == 1 でも tcp_sent_after_peer_fin が 0 のままであることの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, data_write_failure_keeps_sent_after_peer_fin_zero)
{
    // Arrange
    cplat_atomic_store_i32(&ctx.tcp_peer_fin_received, 1, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_i32(&ctx.tcp_sent_after_peer_fin, 0, CPLAT_MEMORY_ORDER_RELAXED);

    // Pre-Assert
    // [Pre-Assert確認_異常系] - DATA の書き込みに失敗すること。
    // [Pre-Assert手順] - potr_internal_tcp_send_all_locked() から POTR_ERR_IO を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _)).WillOnce(Return(POTR_ERR_IO));

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 開始に成功すること。
    // [確認_異常系] - 書き込み失敗時は送信フラグが 0 のままであること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.tcp_sent_after_peer_fin, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

// TCP で、相手から抑制の要求も送出上限も受けていない場合に、抑制の判定を行わずに送出し、止まった時刻を 0 へ戻すことの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, idle_sender_skips_flow_control_check)
{
    // Arrange
    potr_internal_optional_monotonic_time_set(&ctx.flow_limit_stalled_at, cplat_monotonic_time{0, INT64_C(777000000)});
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELAXED);
    // [状態] - 要求の期限は未設定、送出上限は「上限なし (通知済み)」、止まった時刻が残っている状態にする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 抑制の判定を呼び出さないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_suppressed(_, _, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - DATA を 1 回書き込むこと。
    // [Pre-Assert手順] - 書き込みの成功を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _)).WillOnce(Return(POTR_OK));
    // [Pre-Assert確認_正常系] - 取り出した 1 件を成功として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(&ctx.send_queue)).Times(1);

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(1U, ctx.send_window.next_seq); // [確認_正常系] - 書き込んだ DATA の通番を消費すること。
    // [確認_正常系] - 止まった時刻を未設定へ戻すこと。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&ctx.flow_limit_stalled_at));
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]
