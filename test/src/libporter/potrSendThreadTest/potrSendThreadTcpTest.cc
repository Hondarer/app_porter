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
#include <ostream>
#include <string>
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

        // [状態] - 追加のエントリはないものとする。
        ON_CALL(mock_porter, potr_internal_send_queue_peek(_, _)).WillByDefault(Return(POTR_ERR_EMPTY));

        // [状態] - potr_internal_send_queue_pop() から POTR_ERR_CANCELED を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_send_queue_pop(&ctx.send_queue, _, _))
            .WillByDefault(Return(POTR_ERR_CANCELED));

        // [状態] - 送信バッファーに空きがあるものとする。
        ON_CALL(mock_porter, potr_internal_tcp_check_writable(&ctx, 0)).WillByDefault(Return(POTR_OK));

        // [状態] - 書き込みは成功するものとする。
        ON_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _)).WillByDefault(Return(POTR_OK));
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
    // [状態] - 送信バッファーに空きがないものとする。
    ON_CALL(mock_porter, potr_internal_tcp_check_writable(&ctx, 0)).WillByDefault(Return(POTR_ERR_TIMEOUT));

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

/* 閉じる期限を先に検出した側と、書き込みの結果ごとの、完了の理由。 */
struct close_deadline_case
{
    const char *name;
    int timed_out;     /* 1: 送信スレッドの書き込みが、期限で打ち切った */
    int queue_failure; /* 送信キューの中断の理由 */
    int expected_result;
    int _pad;
};

void PrintTo(const close_deadline_case &, std::ostream *);
void PrintTo(const close_deadline_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", timed_out: " << p.timed_out << ", queue_failure: " << p.queue_failure
        << ", expected_result: " << p.expected_result;
}

class potrSendThreadTcpCloseDeadlineTest : public potrSendThreadTcpTest, public WithParamInterface<close_deadline_case>
{
};

// 閉じる期限で書き込みを打ち切ったデータを、期限を検出した順にかかわらず、中断として完了させることの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp 回数=PARAM]
TEST_P(potrSendThreadTcpCloseDeadlineTest, write_stopped_by_deadline_completes_as_canceled)
{
    // Arrange
    const close_deadline_case param = GetParam();
    int queue_failure = POTR_OK;

    // [状態] - potr_internal_send_queue_get_failure() から queue_failure を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_get_failure(&ctx.send_queue))
        .WillByDefault(ReturnPointee(&queue_failure));

    // Pre-Assert
    // [Pre-Assert確認_異常系 回数=PARAM] - DATA の書き込みを 1 回試みること。
    // [Pre-Assert手順] - 期限で打ち切った記録を param.timed_out、中断の理由を param.queue_failure にして、期限の超過を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _))
        .WillOnce(
            [&]
            {
                cplat_atomic_store_i32(&ctx.close_timed_out, param.timed_out, CPLAT_MEMORY_ORDER_RELEASE);
                queue_failure = param.queue_failure;
                return POTR_ERR_TIMEOUT;
            });

    // [Pre-Assert確認_異常系 回数=PARAM] - 取り出した 1 件を、param.expected_result の送信失敗として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, param.expected_result)).Times(1);

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry 回数=PARAM]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系 回数=PARAM] - 開始に成功すること。
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(, potrSendThreadTcpCloseDeadlineTest,
                         Values(close_deadline_case{"writer_detects_first", 1, POTR_OK, POTR_ERR_CANCELED, 0},
                                close_deadline_case{"close_detects_first", 0, POTR_ERR_CANCELED, POTR_ERR_CANCELED, 0},
                                close_deadline_case{"not_deadline", 0, POTR_OK, POTR_ERR_DISCONNECTED, 0}),
                         [](const TestParamInfo<close_deadline_case> &param_info)
                         { return std::string(param_info.param.name); });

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

// TCP で、相手から抑制の要求も送出上限も受けていない場合に、抑制の判定を行わずに送出し、止まった時刻を 0 へ戻すことの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, idle_sender_skips_flow_control_check)
{
    // Arrange
    // [状態] - 要求の期限は未設定、送出上限は「上限なし (通知済み)」、止まった時刻が残っている状態にする。
    potr_internal_optional_monotonic_time_set(&ctx.flow_limit_stalled_at, cplat_monotonic_time{0, INT64_C(777000000)});
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELAXED);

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

// 切れた接続に登録したエントリを、次の接続へ書かずに、切断の失敗として完了させることの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, entry_of_ended_connection_is_discarded_without_writing)
{
    // Arrange
    elem.peer_drop_epoch = 3U; // [状態] - 世代 3 の間に登録したエントリとする。

    // [状態] - potr_internal_send_queue_is_current() から、世代 4 だけを現在の世代とする値を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_is_current(&ctx.send_queue, _))
        .WillByDefault([](potr_internal_send_queue *, uint64_t epoch) { return (epoch == 4U) ? 1 : 0; });

    // [状態] - potr_internal_send_queue_discard_reason() から POTR_ERR_DISCONNECTED を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_discard_reason(&ctx.send_queue, 3U))
        .WillByDefault(Return(POTR_ERR_DISCONNECTED));

    // [状態] - potr_internal_send_queue_inspect_inflight() から、待ち合わせを指定しない送信のエントリとする値を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_inspect_inflight(&ctx.send_queue, 1U, _, _))
        .WillByDefault(DoAll(SetArgPointee<2>(1), SetArgPointee<3>(1)));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 次の接続へ書き込まないこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(_, _, _, _, _, _)).Times(0);

    // [Pre-Assert確認_異常系] - 取り出した 1 件を POTR_ERR_DISCONNECTED の送信失敗として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_DISCONNECTED)).Times(1);

    // [Pre-Assert確認_異常系] - 成功として完了させないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete(_)).Times(0);

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(0U, ctx.send_window.next_seq); // [確認_異常系] - 捨てた DATA の通番を消費しないこと。
    EXPECT_EQ(0, ctx.tcp_has_unconfirmed);   // [確認_正常系] - 届いたことを確かめる対象として記録しないこと。

    // [確認_異常系] - 届いたことを確かめられないデータとして記録すること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

// 閉じる期限で送信キューを中断した後に取り出したエントリを、書き込まずに中断として完了させ、未達を記録することの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp]
TEST_F(potrSendThreadTcpTest, entry_after_queue_abort_is_discarded_without_writing)
{
    // Arrange
    // [状態] - potr_internal_send_queue_get_failure() から POTR_ERR_CANCELED を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_get_failure(&ctx.send_queue))
        .WillByDefault(Return(POTR_ERR_CANCELED));

    // [状態] - potr_internal_send_queue_inspect_inflight() から、待ち合わせを指定しない送信のエントリとする値を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_inspect_inflight(&ctx.send_queue, 1U, _, _))
        .WillByDefault(DoAll(SetArgPointee<2>(1), SetArgPointee<3>(1)));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 書き込みを試みないこと。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(_, _, _, _, _, _)).Times(0);

    // [Pre-Assert確認_異常系] - 取り出した 1 件を POTR_ERR_CANCELED の送信失敗として完了させること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_complete_failed(&ctx.send_queue, POTR_ERR_CANCELED)).Times(1);

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系] - 開始に成功すること。
    EXPECT_EQ(0U, ctx.send_window.next_seq); // [確認_異常系] - 捨てた DATA の通番を消費しないこと。

    // [確認_異常系] - 届いたことを確かめられないデータとして記録すること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown]

/* 完了させるエントリの種類と書き込みの結果ごとの、届いたことを確かめる対象と、確かめられないデータの記録。 */
struct delivery_record_case
{
    const char *name;
    int has_accepted_end;
    int has_unnotified;
    int write_result;
    int is_connection_ended;
    int expected_unconfirmed;
    int expected_undelivered;
};

void PrintTo(const delivery_record_case &, std::ostream *);
void PrintTo(const delivery_record_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", has_accepted_end: " << p.has_accepted_end
        << ", has_unnotified: " << p.has_unnotified << ", write_result: " << p.write_result
        << ", is_connection_ended: " << p.is_connection_ended << ", expected_unconfirmed: " << p.expected_unconfirmed
        << ", expected_undelivered: " << p.expected_undelivered;
}

class potrSendThreadTcpRecordTest : public potrSendThreadTcpTest, public WithParamInterface<delivery_record_case>
{
};

// 送信スレッドが、完了させるエントリの種類と書き込みの結果に応じて、届いたことを確かめる対象と、確かめられないデータを記録することの確認
// [サブ手順参照 名前=potrSendThreadTcpTest.SetUp 回数=PARAM]
TEST_P(potrSendThreadTcpRecordTest, completion_records_delivery_state)
{
    // Arrange
    const delivery_record_case param = GetParam();
    ctx.tcp_connection_number = 5U; // [状態] - 接続の番号を 5 とする。

    // [状態] - potr_internal_tcp_send_all_locked() から param.write_result を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _))
        .WillByDefault(Return(param.write_result));

    // [状態] - potr_internal_send_queue_inspect_inflight() から param の種類を返し、param.is_connection_ended が 1 の場合は、書いた後に接続が終わったものとして接続の番号を進めるように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_inspect_inflight(&ctx.send_queue, 1U, _, _))
        .WillByDefault(
            [&](potr_internal_send_queue *, size_t, int *has_accepted_end, int *has_unnotified)
            {
                *has_accepted_end = param.has_accepted_end;
                *has_unnotified = param.has_unnotified;
                if (param.is_connection_ended != 0)
                {
                    ctx.tcp_connection_number++;
                }
            });

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=potrSendThreadTcpTest.runOneEntry 回数=PARAM]
    int actual_ret = runOneEntry();

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系 回数=PARAM] - 開始に成功すること。

    // [確認_正常系 回数=PARAM] - 届いたことを確かめる対象の記録が param.expected_unconfirmed であること。
    EXPECT_EQ(param.expected_unconfirmed, ctx.tcp_has_unconfirmed);

    // [確認_正常系 回数=PARAM] - 届いたことを確かめられないデータの記録が param.expected_undelivered であること。
    EXPECT_EQ(param.expected_undelivered, cplat_atomic_load_i32(&ctx.has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=potrSendThreadTcpTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(, potrSendThreadTcpRecordTest,
                         Values(delivery_record_case{"nonblocking_written", 1, 1, POTR_OK, 0, 1, 0},
                                delivery_record_case{"blocking_written", 1, 0, POTR_OK, 0, 1, 0},
                                delivery_record_case{"middle_fragment_written", 0, 1, POTR_OK, 0, 0, 0},
                                delivery_record_case{"connection_ended_after_nonblocking_write", 1, 1, POTR_OK, 1, 0,
                                                     1},
                                delivery_record_case{"connection_ended_after_blocking_write", 1, 0, POTR_OK, 1, 0, 1},
                                delivery_record_case{"nonblocking_failed", 1, 1, POTR_ERR_IO, 0, 0, 1},
                                delivery_record_case{"blocking_failed", 1, 0, POTR_ERR_IO, 0, 0, 0}),
                         [](const TestParamInfo<delivery_record_case> &param_info)
                         { return std::string(param_info.param.name); });
