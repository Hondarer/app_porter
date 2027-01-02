#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <mock_string.h>
#include <porter/porter_result.h>
#include <algorithm>
#include <cstring>
#include <vector>
#include <map>

using namespace testing;

// 共通解放が N:1 のコンテキスト資源を回収し、解放前に指定領域を消去することの確認
TEST(apiContextCleanupTest, clears_owned_buffers_and_key_before_free)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.global.max_payload = 64;
    ctx.global.max_message_size = 64;
    ctx.compress_buf_size = 64;
    ctx.crypto_buf_size = 64;
    ctx.recv_payload_capacity = 80; // [状態] - 受信用の領域の大きさを、送信用の 64 と異なる 80 にする。
    ctx.is_multi_peer = 1;
    memset(ctx.service.encrypt_key, 0x5a, sizeof(ctx.service.encrypt_key));
    std::vector<void *> owned;
    ctx.frag_buf = (uint8_t *)malloc(64);
    ctx.crypto_buf = (uint8_t *)malloc(64);
    ctx.recv_buf = (uint8_t *)malloc(POTR_PACKET_HEADER_SIZE + 80 + 1);
    ctx.recv_compress_buf = (uint8_t *)malloc(64);
    ctx.recv_crypto_buf = (uint8_t *)malloc(80);
    owned = {ctx.frag_buf, ctx.crypto_buf, ctx.recv_buf, ctx.recv_compress_buf, ctx.recv_crypto_buf};

    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_recv_buf[i] = (uint8_t *)malloc(POTR_PACKET_HEADER_SIZE + 80);
        owned.push_back(ctx.tcp_recv_buf[i]);
    }

    std::map<void *, size_t> sizes;

    for (void *p : owned)
    {
        sizes[p] = 64;
    }

    sizes[ctx.recv_buf] = POTR_PACKET_HEADER_SIZE + 80 + 1;
    sizes[ctx.recv_crypto_buf] = 80;

    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        sizes[ctx.tcp_recv_buf[i]] = POTR_PACKET_HEADER_SIZE + 80;
    }

    for (const auto &entry : sizes)
    {
        memset(entry.first, 0x5a, entry.second);
    }

    size_t freed = 0;
    bool all_zero = true;
    ON_CALL(mock_cplat, cplat_free(_))
        .WillByDefault(
            [&](void *p)
            {
                if (p != nullptr)
                {
                    const auto *bytes = static_cast<const unsigned char *>(p);
                    all_zero =
                        all_zero && std::all_of(bytes, bytes + sizes.at(p), [](unsigned char b) { return b == 0; });
                    freed++;
                    free(p);
                }
            }); // [状態] - 解放前の内容と解放回数を記録する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - N:1 でもコンテキストの送信ウィンドウを 1 回破棄すること。
    EXPECT_CALL(mock_porter, potr_internal_window_dispose(&ctx.send_window)).Times(1);

    // [Pre-Assert確認_正常系] - N:1 でもコンテキストの受信ウィンドウを 1 回破棄すること。
    EXPECT_CALL(mock_porter, potr_internal_window_dispose(&ctx.recv_window)).Times(1);

    // [Pre-Assert確認_正常系] - 送信の速さの制限の残量を 1 回破棄すること。
    EXPECT_CALL(mock_porter, potr_internal_send_limiter_dispose(&ctx.send_limiter)).Times(1);

    // Act
    api_context_dispose_resources(&ctx); // [手順] - 停止済みコンテキストの資源を解放する。

    // Assert
    EXPECT_EQ(owned.size(), freed); // [確認_正常系] - 所有した全バッファーを一度ずつ解放すること。
    EXPECT_TRUE(all_zero);          // [確認_正常系] - 全バッファーの内容を解放前に消去すること。
    EXPECT_TRUE(std::all_of(std::begin(ctx.service.encrypt_key), std::end(ctx.service.encrypt_key),
                            [](uint8_t b) { return b == 0; })); // [確認_正常系] - コンテキスト内の鍵を消去すること。
    EXPECT_EQ(nullptr, ctx.frag_buf); // [確認_正常系] - 解放したバッファーを NULL にすること。
}

// 部分初期化の TCP 同期資源を一度だけ破棄し、未生成の資源を破棄しないことの確認
TEST(apiContextCleanupTest, partial_tcp_sync_disposal_is_repeatable)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_context ctx = {};
    int lock_token = 0;
    int cv_token = 0;
    ctx.health_mutex[2] = reinterpret_cast<cplat_local_lock *>(&lock_token);
    ctx.health_wakeup[2] = reinterpret_cast<cplat_condvar *>(&cv_token);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 生成済みの health ロックだけを 1 回破棄すること。
    // [Pre-Assert手順] - テスト用ハンドルの実解放を抑止する。
    EXPECT_CALL(mock_cplat, cplat_local_lock_dispose(ctx.health_mutex[2])).WillOnce(Return());

    // [Pre-Assert確認_正常系] - 生成済みの health 条件変数だけを 1 回破棄すること。
    // [Pre-Assert手順] - テスト用ハンドルの実解放を抑止する。
    EXPECT_CALL(mock_cplat, cplat_condvar_dispose(ctx.health_wakeup[2])).WillOnce(Return());

    // [Pre-Assert確認_正常系] - 未生成のロックを破棄しないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_dispose(nullptr)).Times(0);

    // [Pre-Assert確認_正常系] - 未生成の条件変数を破棄しないこと。
    EXPECT_CALL(mock_cplat, cplat_condvar_dispose(nullptr)).Times(0);

    // Act
    api_context_dispose_tcp_sync(&ctx); // [手順] - 部分初期化した同期資源を破棄する。
    api_context_dispose_tcp_sync(&ctx); // [手順] - 解放済み状態で再度破棄を呼ぶ。

    // Assert
    EXPECT_EQ(nullptr, ctx.health_mutex[2]);  // [確認_正常系] - ロックを未生成状態へ戻すこと。
    EXPECT_EQ(nullptr, ctx.health_wakeup[2]); // [確認_正常系] - 条件変数を未生成状態へ戻すこと。
}

// 送信ウィンドウのロックを、ウィンドウの破棄と合わせて一度だけ破棄し、未生成の状態へ戻すことの確認
TEST(apiContextCleanupTest, disposes_send_window_lock_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int lock_token = 0;

    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }

    // [状態] - 送信ウィンドウのロックだけを生成済みにする。
    ctx.send_window_mutex = reinterpret_cast<cplat_local_lock *>(&lock_token);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_local_lock_dispose() が ctx.send_window_mutex を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_local_lock_dispose() から、テスト用ハンドルを解放せずに戻る。
    EXPECT_CALL(mock_cplat, cplat_local_lock_dispose(ctx.send_window_mutex)).WillOnce(Return());

    // Act
    api_context_dispose_resources(&ctx); // [手順] - 停止済みコンテキストの資源を解放する。
    api_context_dispose_resources(&ctx); // [手順] - 再度解放を呼ぶ。

    // Assert
    EXPECT_EQ(nullptr, ctx.send_window_mutex); // [確認_正常系] - ctx.send_window_mutex が nullptr であること。
}

// 残存ソケットとピア資源を一度だけ回収し、解放済み状態へ戻すことの確認
TEST(apiContextCleanupTest, closes_remaining_sockets_and_disposes_peer_table)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }

    ctx.sock[0] = (cplat_socket)100;
    ctx.tcp_conn_fd[1] = (cplat_socket)101;
    ctx.tcp_listen_sock[2] = (cplat_socket)102;
    int token = 0;
    ctx.peers = reinterpret_cast<potr_internal_peer_context *>(&token);

    // [状態] - potr_internal_peer_table_dispose() から、渡されたコンテキストの peers を nullptr にして戻るように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_table_dispose(_))
        .WillByDefault([](potr_context *p) { p->peers = nullptr; });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 残存 UDP ソケットを一度閉じること。
    // [Pre-Assert手順] - テスト用ソケットを実際には閉じない。
    EXPECT_CALL(mock_cplat, cplat_socket_close((cplat_socket)100)).WillOnce(Return());

    // [Pre-Assert確認_正常系] - 残存 TCP 接続を一度閉じること。
    // [Pre-Assert手順] - テスト用ソケットを実際には閉じない。
    EXPECT_CALL(mock_cplat, cplat_socket_close((cplat_socket)101)).WillOnce(Return());

    // [Pre-Assert確認_正常系] - 残存 listen ソケットを一度閉じること。
    // [Pre-Assert手順] - テスト用ソケットを実際には閉じない。
    EXPECT_CALL(mock_cplat, cplat_socket_close((cplat_socket)102)).WillOnce(Return());

    // [Pre-Assert確認_正常系] - ピアテーブルの破棄を一度委譲すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_table_dispose(&ctx)).Times(1);

    // Act
    api_context_dispose_resources(&ctx); // [手順] - 残存資源を回収する。
    api_context_dispose_resources(&ctx); // [手順] - 再度解放を呼ぶ。

    // Assert
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.sock[0]);            // [確認_正常系] - UDP ソケットを INVALID にすること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.tcp_conn_fd[1]);     // [確認_正常系] - TCP 接続を INVALID にすること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.tcp_listen_sock[2]); // [確認_正常系] - listen ソケットを INVALID にすること。
    EXPECT_EQ(nullptr, ctx.peers);                           // [確認_正常系] - ピアテーブルを NULL にすること。
}

// 返送元セッションごとのリプレイ記録を停止後に一度ずつ解放することの確認
TEST(apiContextCleanupTest, frees_return_source_replay_records_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    auto *first = static_cast<potr_internal_receiver *>(calloc(1, sizeof(potr_internal_receiver)));
    auto *second = static_cast<potr_internal_receiver *>(calloc(1, sizeof(potr_internal_receiver)));
    ASSERT_NE(nullptr, first);  // [状態確認] - 先頭の記録を確保できること。
    ASSERT_NE(nullptr, second); // [状態確認] - 後続の記録を確保できること。

    // [状態] - 2 セッションの記録を持つ停止済みコンテキストを用意する。
    first->next = second;
    ctx.receivers = first;

    for (size_t i = 0; i < POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 未確保の送信バッファーを各破棄で 1 回ずつ解放へ渡すこと。
    EXPECT_CALL(mock_cplat, cplat_free(nullptr)).Times(2);

    // [Pre-Assert確認_正常系] - 先頭の記録を 1 回だけ解放すること。
    // [Pre-Assert手順] - 確保した記録を解放する。
    EXPECT_CALL(mock_cplat, cplat_free(first)).Times(1).WillOnce(delegate_real_cplat_free);

    // [Pre-Assert確認_正常系] - 後続の記録を 1 回だけ解放すること。
    // [Pre-Assert手順] - 確保した記録を解放する。
    EXPECT_CALL(mock_cplat, cplat_free(second)).Times(1).WillOnce(delegate_real_cplat_free);

    // Act
    // [手順] - 共通資源の破棄を 2 回呼び出す。
    api_context_dispose_resources(&ctx);
    api_context_dispose_resources(&ctx);

    // Assert
    EXPECT_EQ(nullptr, ctx.receivers); // [確認_正常系] - 所有する記録が残らないこと。
}

// UDP の送出が拒まれている宛先の状態を、経路ごとに一度ずつ解放することの確認
TEST(apiContextCleanupTest, frees_udp_send_refusals_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    for (size_t i = 0; i < POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
        ctx.udp_send_refusals[i].entries =
            static_cast<potr_internal_udp_send_refusal *>(calloc(1, sizeof(potr_internal_udp_send_refusal)));
        ctx.udp_send_refusals[i].count = 1U;
        ctx.udp_send_refusals[i].capacity = 1U;

        // [状態確認] - すべての経路に、拒まれている宛先の状態を 1 件ずつ確保できること。
        ASSERT_NE(nullptr, ctx.udp_send_refusals[i].entries);
    }

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 未確保の送信バッファーを各破棄で 1 回ずつ解放へ渡すこと。
    EXPECT_CALL(mock_cplat, cplat_free(nullptr)).Times(2);

    for (const potr_internal_udp_send_refusals &refusals : ctx.udp_send_refusals)
    {
        // [Pre-Assert確認_正常系] - 経路ごとの状態を 1 回だけ解放すること。
        // [Pre-Assert手順] - 確保した状態を解放する。
        EXPECT_CALL(mock_cplat, cplat_free(refusals.entries)).Times(1).WillOnce(delegate_real_cplat_free);
    }

    // Act
    // [手順] - 共通資源の破棄を 2 回呼び出す。
    api_context_dispose_resources(&ctx);
    api_context_dispose_resources(&ctx);

    // Assert
    for (const potr_internal_udp_send_refusals &refusals : ctx.udp_send_refusals)
    {
        EXPECT_EQ(nullptr, refusals.entries); // [確認_正常系] - 解放した状態を指さないこと。
        EXPECT_EQ(0U, refusals.count);        // [確認_正常系] - 件数が 0 に戻ること。
        EXPECT_EQ(0U, refusals.capacity);     // [確認_正常系] - 確保した数が 0 に戻ること。
    }
}

// マルチキャスト離脱 -> watch 解除 -> ソケット閉鎖 -> cancel/同期資源破棄の順序の確認
TEST(apiContextCleanupTest, multicast_leave_detach_close_and_cancel_dispose_order)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }

    int watch_tok = 0;
    int cancel_tok = 0;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(9);
    ctx.udp_watch[0] = reinterpret_cast<cplat_socket_watch *>(&watch_tok);
    ctx.recv_cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_tok);
    ctx.multicast_if_resolved[0] = 77U;
    std::memcpy(ctx.service.multicast_group, "239.0.0.2", sizeof("239.0.0.2"));

    // Pre-Assert
    {
        InSequence seq;

        // [Pre-Assert確認_正常系] - cplat_socket_leave_multicast_group() が 9、77U、nullptr を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_leave_multicast_group() から CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_leave_multicast_group(static_cast<cplat_socket>(9), _, 77U, nullptr))
            .WillOnce(Return(CPLAT_OK));

        // [Pre-Assert確認_正常系] - cplat_socket_watch_detach() が ctx.udp_watch[0] を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_watch_detach() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_detach(ctx.udp_watch[0])).WillOnce(Return());

        // [Pre-Assert確認_正常系] - cplat_socket_close() が 9 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_close() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(9))).WillOnce(Return());

        // [Pre-Assert確認_正常系] - cplat_socket_wait_cancel_dispose() が ctx.recv_cancel を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_wait_cancel_dispose() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_wait_cancel_dispose(ctx.recv_cancel)).WillOnce(Return());
    }

    // Act
    api_context_dispose_resources(&ctx);

    // Assert
    EXPECT_EQ(nullptr, ctx.udp_watch[0]);         // [確認_正常系] - ctx.udp_watch[0] が nullptr であること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.sock[0]); // [確認_正常系] - ctx.sock[0] が CPLAT_INVALID_SOCKET であること。
    EXPECT_EQ(nullptr, ctx.recv_cancel);          // [確認_正常系] - ctx.recv_cancel が nullptr であること。
}
