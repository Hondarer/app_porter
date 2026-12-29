#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include "../../../include/porter_test_tcp_multipath.h"
#include <porter.h>
#include <cplat/compress/compress.h>
#include <cplat/net/socket.h>
#include <chrono>
#include <cstdint>
#include <mutex>

using namespace testing;

class porterSendRecvFaultTestTcpMultipathTest : public porter_test_tcp_multipath
{
  protected:
    /* 通番 s_held_seq の DATA のヘッダーを読んだ後に、s_release まで止めるか。 */
    static inline bool s_hold_header = false;
    static inline bool s_header_held = false;
    static inline uint32_t s_held_seq = 1U;
    static inline unsigned s_headers = 0U;        /* 読み取った DATA のヘッダーの数。 */
    static inline unsigned s_decompressions = 0U; /* 展開の回数。 */

    NiceMock<Mock_cplat> mock_cplat;

    /* 実ソケットの読み取り完了後に停止し、解析前の上書きを再現する。
     * 受信側はヘッダーの先頭部分 (版の欄まで) を先に読むため、その読み取りで DATA の通番を判定する。 */
    static int receive_and_hold(cplat_socket sock, void *buf, size_t size, size_t *received_out, cplat_error *detail)
    {
        const int ret = delegate_real_cplat_socket_recv(sock, buf, size, received_out, detail);
        if (ret == CPLAT_OK && size == POTR_PACKET_VERSION_PREFIX_SIZE && received_out != nullptr &&
            *received_out == POTR_PACKET_VERSION_PREFIX_SIZE)
        {
            const auto *p = static_cast<const uint8_t *>(buf);

            if (p[6] == 0x1b && p[7] == 0xd3 && (p[29] & POTR_FLAG_DATA) != 0U)
            {
                std::unique_lock<std::mutex> lock(s_mutex);
                ++s_headers;

                if (s_hold_header && static_cast<uint32_t>(p[23]) == s_held_seq)
                {
                    s_header_held = true;
                    s_cv.notify_all();
                    s_cv.wait_for(lock, std::chrono::seconds(10), [] { return s_release; });
                }

                s_cv.notify_all();
            }
        }

        return ret;
    }

    static int decompress_and_count(uint8_t *dest, size_t *dest_size, const uint8_t *src, size_t src_size)
    {
        const int ret = delegate_real_cplat_decompress(dest, dest_size, src, src_size);
        std::lock_guard<std::mutex> lock(s_mutex);
        ++s_decompressions;
        s_cv.notify_all();

        return ret;
    }

    // [サブ手順 名前=porterSendRecvFaultTestTcpMultipathTest.SetUp]
    void SetUp() override
    {
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_hold_header = s_header_held = false;
            s_held_seq = 1U;
            s_headers = s_decompressions = 0U;
        }

        // [状態] - cplat_socket_recv() から、実関数の結果を返すように既定動作を設定する。指定した通番の DATA のヘッダーを読んだ後は、解除まで停止させる。
        ON_CALL(mock_cplat, cplat_socket_recv(_, _, _, _, _)).WillByDefault(receive_and_hold);

        // [状態] - cplat_decompress() から、回数を数えて実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_decompress(_, _, _, _)).WillByDefault(decompress_and_count);
        porter_test_tcp_multipath::SetUp(); // [サブ手順参照 名前=porter_test_tcp_multipath.SetUp]
    }
    // [サブ手順終了]
};

// 一方のヘッダー読み取り停止中に、他方の受信が内容を上書きしないことの確認
// [サブ手順参照 名前=porterSendRecvFaultTestTcpMultipathTest.SetUp]
TEST_F(porterSendRecvFaultTestTcpMultipathTest, interleaved_headers_preserve_packets)
{
    // Arrange
    // [サブ手順参照 名前=porter_test_tcp_multipath.open_receiver]
    ASSERT_NO_FATAL_FAILURE(open_receiver()); // [状態確認] - open_receiver() の中で致命的な失敗が起きないこと。
    bytes first(50, 'A');
    bytes second(90, 'B');

    // Pre-Assert
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_hold_header = true;
    }

    // Act
    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    // [手順] - 第 1 経路をヘッダー読み取り直後に停止させるパケットを指定して send_packet() を呼び出す。
    send_packet(0, data_packet(1, first, false));
    bool actual_ret_header = wait_for(
        []
        {
            return s_header_held;
        }); // [手順] - ヘッダー読み取りが停止したことを判定する条件を指定して wait_for() を呼び出す。

    // [状態確認] - s_header_held が true になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_header);

    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    // [手順] - 第 1 経路とは異なる長さのパケットと第 2 経路を指定して send_packet() を呼び出す。
    send_packet(1, data_packet(2, second, false));
    bool actual_ret_headers = wait_for(
        []
        {
            return s_headers >= 3;
        }); // [手順] - 後続のヘッダーが読み取られたことを判定する条件を指定して wait_for() を呼び出す。

    // [状態確認] - s_headers が 3 以上になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_headers);

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_release = true;
        s_cv.notify_all();
    }

    // Assert
    // [確認_正常系] - s_received.size() の戻り値が 3 になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(wait_for([] { return s_received.size() == 3; }));
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(first, s_received[1]);  // [確認_正常系] - s_received[1] が first と一致すること。
    EXPECT_EQ(second, s_received[2]); // [確認_正常系] - s_received[2] が second と一致すること。
}
// [サブ手順参照 名前=porter_test_tcp_multipath.TearDown]

// 他経路の読み取り待機が、到着済み DATA の処理を停止させないことの確認
// [サブ手順参照 名前=porterSendRecvFaultTestTcpMultipathTest.SetUp]
TEST_F(porterSendRecvFaultTestTcpMultipathTest, blocked_path_does_not_stop_other_path)
{
    // Arrange
    // [サブ手順参照 名前=porter_test_tcp_multipath.open_receiver]
    ASSERT_NO_FATAL_FAILURE(open_receiver()); // [状態確認] - open_receiver() の中で致命的な失敗が起きないこと。
    bytes first(40, 'A');
    bytes second(60, 'B');

    // Pre-Assert
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_hold_header = true;
        s_held_seq = 2;
    }

    // Act
    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    send_packet(0, data_packet(2, second, false));
    bool actual_ret_header = wait_for(
        []
        {
            return s_header_held;
        }); // [手順] - ヘッダー読み取りが停止したことを判定する条件を指定して wait_for() を呼び出す。

    // [状態確認] - s_header_held が true になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_header);

    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    // [手順] - 他経路のヘッダー待機中に先行 DATA を指定して send_packet() を呼び出す。
    send_packet(1, data_packet(1, first, false));

    // Assert
    // [確認_正常系] - 待機経路を解除する前の wait_for() の戻り値が true であること。(先行 DATA が配信されたことの確認)
    ASSERT_TRUE(wait_for([] { return s_received.size() == 2; }));

    // Act_2
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_release = true;
        s_cv.notify_all();
    }

    // Assert_2
    // [確認_正常系] - s_received.size() の戻り値が 3 になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(wait_for([] { return s_received.size() == 3; }));
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(first, s_received[1]);  // [確認_正常系] - s_received[1] が first と一致すること。
    EXPECT_EQ(second, s_received[2]); // [確認_正常系] - s_received[2] が second と一致すること。
}
// [サブ手順参照 名前=porter_test_tcp_multipath.TearDown]

// 配信中に別経路から受信しても、展開済みデータの寿命と順序を維持することの確認
// [サブ手順参照 名前=porterSendRecvFaultTestTcpMultipathTest.SetUp]
TEST_F(porterSendRecvFaultTestTcpMultipathTest, callback_lifetime_across_paths)
{
    // Arrange
    // [サブ手順参照 名前=porter_test_tcp_multipath.open_receiver]
    ASSERT_NO_FATAL_FAILURE(open_receiver(true)); // [状態確認] - open_receiver() の中で致命的な失敗が起きないこと。
    bytes first(400, 'A');
    bytes second(400, 'B');
    bytes first_compressed(1024);
    bytes second_compressed(1024);
    size_t first_size = first_compressed.size();
    size_t second_size = second_compressed.size();

    // [状態確認] - first を圧縮する cplat_compress() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_compress(first_compressed.data(), &first_size, first.data(), first.size()));

    // [状態確認] - second を圧縮する cplat_compress() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_compress(second_compressed.data(), &second_size, second.data(), second.size()));
    first_compressed.resize(first_size);
    second_compressed.resize(second_size);

    // Pre-Assert
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_hold_callback = true;
    }

    // Act
    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    send_packet(0, data_packet(1, first_compressed, true, POTR_FLAG_COMPRESSED));
    bool actual_ret_callback = wait_for(
        []
        {
            return s_callback_held;
        }); // [手順] - 最初の DATA コールバックが停止したことを判定する条件を指定して wait_for() を呼び出す。

    // [状態確認] - s_callback_held が true になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_callback);

    // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
    send_packet(1, data_packet(2, second_compressed, true, POTR_FLAG_COMPRESSED));
    bool actual_ret_headers = wait_for(
        []
        {
            return s_headers >= 3;
        }); // [手順] - 別経路が後続ヘッダーを読み取ったことを判定する条件を指定して wait_for() を呼び出す。

    // [状態確認] - s_headers が 3 以上になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_headers);

    {
        std::unique_lock<std::mutex> lock(s_mutex);

        // 修正前は後続の展開が先行し、修正後はコールバック復帰まで待機します。
        s_cv.wait_for(lock, std::chrono::milliseconds(250), [] { return s_decompressions >= 2; });
        s_release = true;
        s_cv.notify_all();
    }

    // Assert
    // [確認_正常系] - s_received.size() の戻り値が 3 になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(wait_for([] { return s_received.size() == 3; }));
    std::lock_guard<std::mutex> lock(s_mutex);

    // [確認_正常系] - s_payload_stable が true であること。(コールバック中の受信内容を維持したことの確認)
    EXPECT_TRUE(s_payload_stable);
    EXPECT_EQ(first, s_received[1]);  // [確認_正常系] - s_received[1] が first と一致すること。
    EXPECT_EQ(second, s_received[2]); // [確認_正常系] - s_received[2] が second と一致すること。
}
// [サブ手順参照 名前=porter_test_tcp_multipath.TearDown]
