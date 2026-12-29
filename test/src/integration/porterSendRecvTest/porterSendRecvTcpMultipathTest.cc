#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include "../../../include/porter_test_tcp_multipath.h"
#include <porter.h>
#include <cplat/compress/compress.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <mutex>

/* 処理の途中に割り込むテストは、porterSendRecvFaultTest にある。 */
class porterSendRecvTcpMultipathTest : public porter_test_tcp_multipath
{
};

// 復号・展開したフラグメントを複数経路で順序どおりに結合することの確認
// [サブ手順参照 名前=porter_test_tcp_multipath.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, encrypted_compressed_fragments)
{
    // Arrange
    // [サブ手順参照 名前=porter_test_tcp_multipath.open_receiver]
    ASSERT_NO_FATAL_FAILURE(open_receiver(true)); // [状態確認] - open_receiver() の中で致命的な失敗が起きないこと。
    bytes expected(4096);
    uint32_t seed = 42;

    for (size_t i = 0; i < 2048; ++i)
    {
        seed = seed * 1664525U + 1013904223U;
        expected[i] = static_cast<uint8_t>(seed >> 24);
    }

    memcpy(expected.data() + 2048, expected.data(), 2048);
    bytes compressed(8192);
    size_t compressed_size = compressed.size();

    // [状態確認] - cplat_compress() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_compress(compressed.data(), &compressed_size, expected.data(), expected.size()));
    compressed.resize(compressed_size);
    ASSERT_GT(compressed_size, 400U); // [状態確認] - compressed_size が 400U より大きいこと。

    // [状態確認] - compressed_size が expected.size() の戻り値より小さいこと。
    ASSERT_LT(compressed_size, expected.size());

    // Pre-Assert
    // Act
    uint32_t seq = 1;

    for (size_t offset = 0; offset < compressed_size; offset += 400)
    {
        size_t end = (std::min)(compressed_size, offset + 400);
        uint16_t flags = POTR_FLAG_COMPRESSED;

        if (end < compressed_size)
        {
            flags = static_cast<uint16_t>(flags | POTR_FLAG_MORE_FRAG);
        }

        if (offset != 0U)
        {
            flags = static_cast<uint16_t>(flags | POTR_FLAG_CONTINUATION);
        }

        // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
        send_packet(static_cast<int>(seq % 2), data_packet(seq,
                                                           bytes(compressed.begin() + static_cast<ptrdiff_t>(offset),
                                                                 compressed.begin() + static_cast<ptrdiff_t>(end)),
                                                           true, flags));
        ++seq;
    }

    // Assert
    // [確認_正常系] - s_received.size() の戻り値が 2 になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(wait_for([] { return s_received.size() == 2; }));
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(expected, s_received[1]); // [確認_正常系] - s_received[1] が expected と一致すること。
}
// [サブ手順参照 名前=porter_test_tcp_multipath.TearDown]

// 圧縮した返信が、コールバック中の展開済みデータを変更しないことの確認
// [サブ手順参照 名前=porter_test_tcp_multipath.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, encrypted_compressed_reply_preserves_callback_data)
{
    // Arrange
    // [サブ手順参照 名前=porter_test_tcp_multipath.open_receiver]
    // [状態確認] - open_receiver() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(open_receiver(true, true));
    bytes expected(400, 'Q');
    bytes compressed(1024);
    size_t compressed_size = compressed.size();

    // [状態確認] - cplat_compress() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_compress(compressed.data(), &compressed_size, expected.data(), expected.size()));
    compressed.resize(compressed_size);

    // Pre-Assert
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_reply_handle = handle;
    }

    // Act
    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    // [手順] - 復号・展開後のコールバックから圧縮返信させるパケットを指定して send_packet() を呼び出す。
    send_packet(0, data_packet(1, compressed, true, POTR_FLAG_COMPRESSED));

    // Assert
    // [確認_正常系] - s_received.size() の戻り値が 2 になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(wait_for([] { return s_received.size() == 2; }));
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(POTR_OK, s_reply_result); // [確認_正常系] - potr_service_send() の戻り値が POTR_OK であること。

    // [確認_正常系] - s_payload_stable が true であること。(返信の前後で受信データが変化しないことの確認)
    EXPECT_TRUE(s_payload_stable);
    EXPECT_EQ(expected, s_received[1]); // [確認_正常系] - s_received[1] が expected と一致すること。
}
// [サブ手順参照 名前=porter_test_tcp_multipath.TearDown]

// DATA より先に両経路の暗号化 PING だけで同一セッションを採用できることの確認
// [サブ手順参照 名前=porter_test_tcp_multipath.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, bootstrap_both_paths_before_data)
{
    // Arrange
    // Pre-Assert
    // Act
    // [手順] - 両経路を PING で確立した後に DATA を送信する設定を指定して open_receiver() を呼び出す。
    // [確認_正常系] - open_receiver() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(
        // [サブ手順参照 名前=porter_test_tcp_multipath.open_receiver]
        open_receiver(true, true, false));

    // Assert
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(3U, s_live_paths); // [確認_正常系] - s_live_paths が 3U であること。(両経路の接続を維持したことの確認)

    // [確認_正常系] - s_disconnects が 0U であること。(同一セッションの経路を切断しないことの確認)
    EXPECT_EQ(0U, s_disconnects);
}
// [サブ手順参照 名前=porter_test_tcp_multipath.TearDown]

// 部分再接続をまたいで DATA の順序と FIN の完了条件を維持することの確認
// [サブ手順参照 名前=porter_test_tcp_multipath.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, reconnect_path_and_finish_in_order)
{
    // Arrange
    // [サブ手順参照 名前=porter_test_tcp_multipath.open_receiver]
    // [状態確認] - open_receiver() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(open_receiver(false, true));
    bytes first(40, 'A');
    bytes second(60, 'B');

    // [状態確認] - s_live_paths が 3 になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(wait_for([] { return s_live_paths == 3; }));

    // Pre-Assert
    // Act
    cplat_socket_close(sockets[0]);
    sockets[0] = CPLAT_INVALID_SOCKET;
    bool actual_ret_disconnected = wait_for(
        []
        {
            return s_live_paths == 2;
        }); // [手順] - 一方の経路が切断したことを判定する条件を指定して wait_for() を呼び出す。

    // [確認_正常系] - s_live_paths が 2 になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_disconnected);

    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    // [手順] - 一方の経路を切断した状態で残存経路の DATA を指定して send_packet() を呼び出す。
    send_packet(1, data_packet(1, first, false));
    bool actual_ret_received = wait_for(
        []
        {
            return s_received.size() == 2;
        }); // [手順] - 残存経路の DATA が配信されたことを判定する条件を指定して wait_for() を呼び出す。

    // [確認_正常系] - s_received.size() の戻り値が 2 になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_received);
    cplat_ipv4_endpoint endpoint = {};

    // [手順] - 再接続先の IPv4 アドレスを指定して cplat_ipv4_parse() を呼び出す。
    int actual_ret_parse = cplat_ipv4_parse("127.0.0.1", &endpoint.address);
    ASSERT_EQ(CPLAT_OK, actual_ret_parse); // [状態確認] - cplat_ipv4_parse() の戻り値が CPLAT_OK であること。
    endpoint.port = cplat_hton16(test_ports[0]);

    // [手順] - 再接続用の TCP ソケットを作成するため、CPLAT_SOCKET_TCP を指定して cplat_socket_open() を呼び出す。
    int actual_ret_open = cplat_socket_open(CPLAT_SOCKET_TCP, &sockets[0], nullptr);
    ASSERT_EQ(CPLAT_OK, actual_ret_open); // [状態確認] - cplat_socket_open() の戻り値が CPLAT_OK であること。

    // [手順] - 再接続先を指定して cplat_socket_connect() を呼び出す。
    int actual_ret_connect = cplat_socket_connect(sockets[0], &endpoint, nullptr);
    ASSERT_EQ(CPLAT_OK, actual_ret_connect); // [状態確認] - cplat_socket_connect() の戻り値が CPLAT_OK であること。

    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    // [サブ手順参照 名前=porter_test_tcp_multipath.packet]
    send_packet(0, packet(2, POTR_FLAG_PING, bytes(POTR_MAX_PATH, 1), false));
    bool actual_ret_reconnected = wait_for(
        []
        {
            return s_live_paths == 3;
        }); // [手順] - 両経路が再接続したことを判定する条件を指定して wait_for() を呼び出す。
    ASSERT_TRUE(actual_ret_reconnected); // [確認_正常系] - 再接続後の wait_for() の戻り値が true であること。

    // [サブ手順参照 名前=porter_test_tcp_multipath.packet]
    bytes fin = packet(0, POTR_FLAG_FIN | POTR_FLAG_FIN_TARGET_VALID, {}, false);
    put(fin, 24, 3, 4); // ack_num (オフセット 24..27) に FIN の対象通番を書く。

    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    // [手順] - 最後の DATA より先に FIN を受信させるため、FIN を指定して send_packet() を呼び出す。
    send_packet(1, fin);
    s_expected_close_ret = POTR_OK;

    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    send_packet(0, data_packet(2, second, false));

    // Assert
    // [確認_正常系] - s_received.size() の戻り値が 3 かつ s_disconnects が 1 になるまで待つ wait_for() の戻り値が true であること。(最終 DATA の配信後に切断したことの確認)
    ASSERT_TRUE(wait_for([] { return s_received.size() == 3 && s_disconnects == 1; }));
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(first, s_received[1]);  // [確認_正常系] - s_received[1] が first と一致すること。
    EXPECT_EQ(second, s_received[2]); // [確認_正常系] - s_received[2] が second と一致すること。
}
// [サブ手順参照 名前=porter_test_tcp_multipath.TearDown]

// TCP の残存経路で保持 DATA を送り直しても重複配信やストリーム切断を起こさないことの確認
// [サブ手順参照 名前=porter_test_tcp_multipath.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, retained_window_replay_on_remaining_path_preserves_stream)
{
    // Arrange
    // [サブ手順参照 名前=porter_test_tcp_multipath.open_receiver]
    open_receiver(false, false, true);
    const bytes first = {'a'};
    const bytes second = {'b'};
    const bytes third = {'c'};

    // Pre-Assert
    // Act
    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    // [サブ手順参照 名前=porter_test_tcp_multipath.packet]
    send_packet(0, data_packet(1, first, false));
    bool actual_ret_first = wait_for([] { return s_received.size() == 2; });

    // [手順] - 旧グループ相当の経路で通番 1 の配信を待つ。
    ASSERT_TRUE(actual_ret_first); // [状態確認] - 旧経路の DATA を配信できること。
    cplat_socket_shutdown(sockets[0]);

    // [手順] - 旧経路を切断し、通番 2 は旧経路へ書き込まない。
    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    // [サブ手順参照 名前=porter_test_tcp_multipath.packet]
    send_packet(1, data_packet(0, bytes{'s'}, false));

    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    // [サブ手順参照 名前=porter_test_tcp_multipath.packet]
    send_packet(1, data_packet(1, first, false));

    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    // [サブ手順参照 名前=porter_test_tcp_multipath.packet]
    send_packet(1, data_packet(2, second, false));

    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    // [サブ手順参照 名前=porter_test_tcp_multipath.packet]
    send_packet(1, data_packet(3, third, false));

    // [手順] - 新グループ相当の経路で直近 3 通番を送り直した後、新しい通番 3 を書き込む。
    bool actual_ret_replayed = wait_for([] { return s_received.size() == 4; });

    // [手順] - 残存経路からの配信完了を待つ。
    // Assert
    ASSERT_TRUE(actual_ret_replayed); // [確認_正常系] - 保持範囲内の欠番を補って配信を続けること。
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(first, s_received[1]);  // [確認_正常系] - 受信済み通番を二重に配信しないこと。
    EXPECT_EQ(second, s_received[2]); // [確認_正常系] - 欠けた通番を順番どおりに配信すること。
    EXPECT_EQ(third, s_received[3]);  // [確認_正常系] - 新しい DATA をその後に配信すること。
    EXPECT_EQ(0U, s_disconnects);     // [確認_正常系] - ストリーム全体を論理切断しないこと。
}
// [サブ手順参照 名前=porter_test_tcp_multipath.TearDown]
