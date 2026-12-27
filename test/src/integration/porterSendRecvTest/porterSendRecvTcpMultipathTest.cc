#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter/protocol/packet.h>
#include <cplat/clock/timespan.h>
#include <cplat/net/socket.h>
#include <cplat/net/byteorder.h>
#include <cplat/compress/compress.h>
#include <cplat/crypto/crypto.h>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <vector>
#include <cstring>
#include <algorithm>
#include <functional>

#if defined(PLATFORM_LINUX)
    #include <dlfcn.h>

namespace
{
using bytes = std::vector<uint8_t>;
std::mutex s_mutex;
std::condition_variable s_cv;
bool s_hold_header = false;
bool s_header_held = false;
bool s_release = false;
bool s_hold_callback = false;
bool s_callback_held = false;
bool s_payload_stable = true;
potr_context *s_reply_handle = nullptr;
int s_reply_result = POTR_OK;
unsigned s_paths = 0;
unsigned s_live_paths = 0;
unsigned s_disconnects = 0;
unsigned s_headers = 0;
unsigned s_decompressions = 0;
std::vector<bytes> s_received;
constexpr size_t header_size = offsetof(potr_packet, payload);
uint32_t s_held_seq = 1;
int s_expected_close_ret = POTR_OK;

bool wait_for(const std::function<bool()> &condition)
{
    std::unique_lock<std::mutex> lock(s_mutex);
    return s_cv.wait_for(lock, std::chrono::seconds(5), condition);
}

void put(bytes &out, size_t offset, uint64_t value, size_t width)
{
    for (size_t i = 0; i < width; ++i)
    {
        out[offset + width - i - 1] = static_cast<uint8_t>(value & 255U);
        value >>= 8;
    }
}

// [サブ手順 名前=porterSendRecvTcpMultipathTest.packet]
bytes packet(uint32_t seq, uint16_t flags, const bytes &payload, bool encrypted)
{
    static uint64_t next_counter = 0;
    bytes out(header_size, 0);
    put(out, 48, next_counter++, 8);
    put(out, 0, 7123, 8);
    put(out, 8, 1000, 8);
    put(out, 16, 123, 4);
    put(out, 20, seq, 4);
    uint16_t wire_flags = flags;
    size_t wire_size = payload.size();
    if (encrypted)
    {
        wire_flags |= POTR_FLAG_ENCRYPTED;
        wire_size += POTR_CRYPTO_TAG_SIZE;
    }
    put(out, 28, wire_flags, 2);
    put(out, 30, wire_size, 2);
    put(out, 36, POTR_PROTOCOL_VERSION, 4);
    if (encrypted)
    {
        static const uint8_t label[21] = {'p', 'o', 'r', 't', 'e', 'r', '-', 'p', 's', 'k', '-',
                                          's', 'e', 's', 's', 'i', 'o', 'n', '-', 'v', '7'};
        uint8_t info[78] = {};
        uint8_t nonce[POTR_CRYPTO_NONCE_SIZE] = {};
        uint8_t psk[POTR_CRYPTO_KEY_SIZE] = {};
        uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
        const uint64_t counter = next_counter - 1U;
        const uint64_t generation = counter >> POTR_KEY_GENERATION_SHIFT;
        memcpy(info + 0, label, sizeof(label));
        info[21] = static_cast<uint8_t>((POTR_PROTOCOL_VERSION >> 24) & 0xFFU);
        info[22] = static_cast<uint8_t>((POTR_PROTOCOL_VERSION >> 16) & 0xFFU);
        info[23] = static_cast<uint8_t>((POTR_PROTOCOL_VERSION >> 8) & 0xFFU);
        info[24] = static_cast<uint8_t>(POTR_PROTOCOL_VERSION & 0xFFU);
        memcpy(info + 25, out.data() + 0, 8);
        memcpy(info + 33, out.data() + 40, 4);
        memcpy(info + 37, out.data() + 8, 8);
        memcpy(info + 45, out.data() + 88, 8);
        memcpy(info + 53, out.data() + 16, 4);
        info[57] = 1U;
        for (size_t i = 0; i < 8; ++i)
        {
            info[70 + 7 - i] = static_cast<uint8_t>((generation >> (i * 8)) & 0xFFU);
        }
        // [状態確認] - cplat_hkdf_sha256() の戻り値が CPLAT_OK であること。
        EXPECT_EQ(CPLAT_OK, cplat_hkdf_sha256(key, sizeof(key), psk, sizeof(psk), nullptr, 0U, info, sizeof(info)));
        memcpy(nonce, out.data() + 16, 4);
        memcpy(nonce + 4, out.data() + 48, 8);
        bytes cipher(payload.size() + POTR_CRYPTO_TAG_SIZE);
        size_t len = cipher.size();
        // [状態確認] - cplat_crypto_encrypt() の戻り値が CPLAT_OK であること。
        EXPECT_EQ(CPLAT_OK, cplat_crypto_encrypt(cipher.data(), &len, payload.data(), payload.size(), key, nonce,
                                                 out.data(), header_size));
        out.insert(out.end(), cipher.begin(), cipher.end());
    }
    else
    {
        out.insert(out.end(), payload.begin(), payload.end());
    }
    return out;
}
// [サブ手順終了]

bytes data_packet(uint32_t seq, const bytes &payload, bool encrypted, uint16_t flags = 0)
{
    bytes elem(POTR_PAYLOAD_ELEM_HDR_SIZE, 0);
    put(elem, 0, flags, 2);
    put(elem, 2, payload.size(), 4);
    elem.insert(elem.end(), payload.begin(), payload.end());
    return packet(seq, POTR_FLAG_DATA, elem, encrypted);
}

void receive(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
{
    std::unique_lock<std::mutex> lock(s_mutex);
    if (event == POTR_EVENT_DATA)
    {
        const auto *ptr = static_cast<const uint8_t *>(data);
        bytes before(ptr, ptr + size);
        if (s_reply_handle != nullptr && s_received.size() == 1)
        {
            bytes reply(400, 'R');
            s_reply_result =
                potr_service_send(s_reply_handle, POTR_PEER_NA, reply.data(), reply.size(), POTR_SEND_COMPRESS, nullptr);
            s_payload_stable = before == bytes(ptr, ptr + size);
        }
        if (s_hold_callback && s_received.size() == 1)
        {
            s_callback_held = true;
            s_cv.notify_all();
            s_cv.wait_for(lock, std::chrono::seconds(5), [] { return s_release; });
            s_payload_stable = before == bytes(ptr, ptr + size);
        }
        s_received.push_back(before);
    }
    if (event == POTR_EVENT_CONNECTED || event == POTR_EVENT_PATH_CONNECTED)
    {
        ++s_paths;
    }
    if (event == POTR_EVENT_PATH_CONNECTED || event == POTR_EVENT_PATH_DISCONNECTED)
    {
        const auto *states = static_cast<const int *>(data);
        s_live_paths = static_cast<unsigned>(states[0] != 0) | (static_cast<unsigned>(states[1] != 0) << 1);
    }
    if (event == POTR_EVENT_DISCONNECTED)
    {
        ++s_disconnects;
    }
    s_cv.notify_all();
}
} // namespace

/* 実ソケットの読み取り完了後に停止し、解析前の上書きを再現します。
 * 受信側はヘッダーの先頭部分 (版の欄まで) を先に読むため、その読み取りで DATA の通番を判定します。
 * Linux の動的シンボル解決を使用するため、この試験だけ Linux を対象とします。 */
extern "C" int CPLAT_API cplat_socket_recv(cplat_socket sock, void *buf, size_t size, size_t *received_out,
                                           cplat_error *detail)
{
    using recv_fn = int(CPLAT_API *)(cplat_socket, void *, size_t, size_t *, cplat_error *);
    static auto real_recv = reinterpret_cast<recv_fn>(dlsym(RTLD_NEXT, "cplat_socket_recv"));
    int ret = real_recv(sock, buf, size, received_out, detail);
    if (ret == CPLAT_OK && size == POTR_PACKET_VERSION_PREFIX_SIZE && received_out != nullptr &&
        *received_out == POTR_PACKET_VERSION_PREFIX_SIZE)
    {
        auto *p = static_cast<uint8_t *>(buf);
        if (p[6] == 0x1b && p[7] == 0xd3 && (p[29] & POTR_FLAG_DATA))
        {
            std::unique_lock<std::mutex> lock(s_mutex);
            ++s_headers;
            if (s_hold_header && p[23] == s_held_seq)
            {
                s_header_held = true;
                s_cv.notify_all();
                s_cv.wait_for(lock, std::chrono::seconds(5), [] { return s_release; });
            }
            s_cv.notify_all();
        }
    }
    return ret;
}

extern "C" int cplat_decompress(uint8_t *dest, size_t *dest_size, const uint8_t *src, size_t src_size)
{
    using decompress_fn = int (*)(uint8_t *, size_t *, const uint8_t *, size_t);
    static auto real_decompress = reinterpret_cast<decompress_fn>(dlsym(RTLD_NEXT, "cplat_decompress"));
    int ret = real_decompress(dest, dest_size, src, src_size);
    std::lock_guard<std::mutex> lock(s_mutex);
    ++s_decompressions;
    s_cv.notify_all();
    return ret;
}

class porterSendRecvTcpMultipathTest : public Test
{
  protected:
    potr_context *handle = nullptr;
    cplat_socket sockets[2] = {CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET};
    // 払い出したポート (要素は 1 個)。uint16_t のメンバーは構造体の詰め物の警告になるため、配列で持つ。
    std::vector<uint16_t> test_ports;

    // [サブ手順 名前=porterSendRecvTcpMultipathTest.SetUp]
    void SetUp() override
    {
        // [状態] - 待ち受けに使うポートを allocateTestPorts() で 1 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(1U, test_ports));
        // [状態] - porter のトレーサーの標準エラー出力を ERROR で開始する。
        // [状態確認] - porter_test_start_error_trace() の戻り値が true であること。
        ASSERT_TRUE(porter_test_start_error_trace());
        std::lock_guard<std::mutex> lock(s_mutex);
        s_expected_close_ret = POTR_OK;
        s_hold_header = s_header_held = s_release = s_hold_callback = s_callback_held = false;
        s_payload_stable = true;
        s_reply_handle = nullptr;
        s_reply_result = POTR_OK;
        s_held_seq = 1;
        s_paths = s_headers = 0;
        s_live_paths = s_disconnects = 0;
        s_decompressions = 0;
        s_received.clear();
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterSendRecvTcpMultipathTest.open_receiver]
    void open_receiver(bool crypto = false, bool bidirectional = false, bool seed_first_path = true)
    {
        potr_global_config global = {};
        porter_test_init_global_time_settings(global);
        global.window_size = 16;
        global.max_payload = 512;
        global.max_message_size = 8192;
        global.send_queue_depth = 16;
        potr_service_def service = {};
        porter_test_init_service_time_settings(service);
        service.service_id = 7123;
        service.type = POTR_TYPE_TCP;
        if (bidirectional)
        {
            service.type = POTR_TYPE_TCP_BIDIR;
            /* tcp_close_timeout の値が 0 かつ相手 FIN 未受理のため、FIN_ACK 待機は POTR_ERR_TIMEOUT となる。 */
            s_expected_close_ret = POTR_ERR_TIMEOUT;
        }
        service.dst_port = test_ports[0];
        service.encrypt_enabled = crypto;
        strcpy(service.src_addr[0], "127.0.0.1");
        strcpy(service.src_addr[1], "127.0.0.1");
        strcpy(service.dst_addr[0], "127.0.0.1");
        strcpy(service.dst_addr[1], "127.0.0.2");
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U,
                                             receive, &handle, nullptr));
        for (int i = 0; i < 2; ++i)
        {
            cplat_ipv4_endpoint endpoint = {};
            // [状態確認] - cplat_ipv4_parse() の戻り値が CPLAT_OK であること。
            ASSERT_EQ(CPLAT_OK, cplat_ipv4_parse(service.dst_addr[i], &endpoint.address));
            endpoint.port = cplat_hton16(service.dst_port);
            // [状態確認] - cplat_socket_open() の戻り値が CPLAT_OK であること。
            ASSERT_EQ(CPLAT_OK, cplat_socket_open(CPLAT_SOCKET_TCP, &sockets[i], nullptr));
            // [状態確認] - cplat_socket_connect() の戻り値が CPLAT_OK であること。
            ASSERT_EQ(CPLAT_OK, cplat_socket_connect(sockets[i], &endpoint, nullptr));
            // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
            // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.packet]
            send_packet(i, packet(0, POTR_FLAG_PING, bytes(POTR_MAX_PATH, 1), crypto));
            if (i == 0 && seed_first_path)
            {
                // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
                send_packet(0, data_packet(0, bytes{'s'}, crypto));
                // [状態確認] - s_received.size() の戻り値が 1 になるまで待つ wait_for() の戻り値が true であること。
                ASSERT_TRUE(wait_for([] { return s_received.size() == 1; }));
            }
        }
        // PING に対する応答の受信で、両経路の開始を待ちます。
        // [状態確認] - cplat_socket_wait_readable() の戻り値が CPLAT_OK であること。
        ASSERT_EQ(CPLAT_OK, cplat_socket_wait_readable(sockets[1], cplat_timespan{5, 0}, nullptr));
        // 応答 PING は accept スレッドの bootstrap 送信でも発生するため、読み取り可能なだけでは
        // 受信スレッドが先読み PING を処理し終えた証拠になりません。両経路の PATH_CONNECTED を
        // 待ち、各経路の受信スレッドが次のヘッダー読み取りへ進んだことを確認します。
        // [状態確認] - s_live_paths が 3 になるまで待つ wait_for() の戻り値が true であること。
        ASSERT_TRUE(wait_for([] { return s_live_paths == 3; }));
        if (!seed_first_path)
        {
            // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
            send_packet(0, data_packet(0, bytes{'s'}, crypto));
            // [状態確認] - s_received.size() の戻り値が 1 になるまで待つ wait_for() の戻り値が true であること。
            ASSERT_TRUE(wait_for([] { return s_received.size() == 1; }));
        }
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterSendRecvTcpMultipathTest.send_packet]
    void send_packet(int path, const bytes &wire)
    {
        // [状態確認] - cplat_socket_send_all() の戻り値が CPLAT_OK であること。
        ASSERT_EQ(CPLAT_OK, cplat_socket_send_all(sockets[path], wire.data(), wire.size(), nullptr));
    }
    // [サブ手順終了]

    // [サブ手順 名前=porterSendRecvTcpMultipathTest.TearDown]
    void TearDown() override
    {
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_release = true;
            s_cv.notify_all();
        }
        if (handle != nullptr)
        {
            // [状態確認] - potr_service_close() の戻り値が期待値と一致すること。
            EXPECT_EQ(s_expected_close_ret, potr_service_close(handle));
        }
        for (auto socket : sockets)
        {
            cplat_socket_close(socket);
        }
    }
    // [サブ手順終了]
};

// 一方のヘッダー読み取り停止中に、他方の受信が内容を上書きしないことの確認
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, interleaved_headers_preserve_packets)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.open_receiver]
    ASSERT_NO_FATAL_FAILURE(open_receiver()); // [状態確認] - open_receiver() の中で致命的な失敗が起きないこと。
    bytes first(50, 'A');
    bytes second(90, 'B');
    // Pre-Assert
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_hold_header = true;
    }
    // Act
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
    // [手順] - 第 1 経路をヘッダー読み取り直後に停止させるパケットを指定して send_packet() を呼び出す。
    send_packet(0, data_packet(1, first, false));
    bool actual_ret_header = wait_for(
        []
        {
            return s_header_held;
        }); // [手順] - ヘッダー読み取りが停止したことを判定する条件を指定して wait_for() を呼び出す。
    // [状態確認] - s_header_held が true になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_header);
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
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
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.TearDown]

// 復号・展開したフラグメントを複数経路で順序どおりに結合することの確認
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, encrypted_compressed_fragments)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.open_receiver]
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
    size_t length = compressed.size();
    // [状態確認] - cplat_compress() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_compress(compressed.data(), &length, expected.data(), expected.size()));
    compressed.resize(length);
    ASSERT_GT(length, 400U);            // [状態確認] - length が 400U より大きいこと。
    ASSERT_LT(length, expected.size()); // [状態確認] - length が expected.size() の戻り値より小さいこと。
    // Pre-Assert
    // Act
    uint32_t seq = 1;
    for (size_t offset = 0; offset < length; offset += 400)
    {
        size_t end = std::min(length, offset + 400);
        uint16_t flags = POTR_FLAG_COMPRESSED;
        if (end < length)
        {
            flags |= POTR_FLAG_MORE_FRAG;
        }
        if (offset != 0U)
        {
            flags |= POTR_FLAG_CONTINUATION;
        }
        // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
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
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.TearDown]

// 他経路の読み取り待機が、到着済み DATA の処理を停止させないことの確認
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, blocked_path_does_not_stop_other_path)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.open_receiver]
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
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
    send_packet(0, data_packet(2, second, false));
    bool actual_ret_header = wait_for(
        []
        {
            return s_header_held;
        }); // [手順] - ヘッダー読み取りが停止したことを判定する条件を指定して wait_for() を呼び出す。
    // [状態確認] - s_header_held が true になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_header);
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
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
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.TearDown]

// 圧縮した返信が、コールバック中の展開済みデータを変更しないことの確認
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, encrypted_compressed_reply_preserves_callback_data)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.open_receiver]
    // [状態確認] - open_receiver() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(open_receiver(true, true));
    bytes expected(400, 'Q');
    bytes compressed(1024);
    size_t length = compressed.size();
    // [状態確認] - cplat_compress() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_compress(compressed.data(), &length, expected.data(), expected.size()));
    compressed.resize(length);
    // Pre-Assert
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_reply_handle = handle;
    }
    // Act
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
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
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.TearDown]

// 配信中に別経路から受信しても、展開済みデータの寿命と順序を維持することの確認
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, callback_lifetime_across_paths)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.open_receiver]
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
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
    send_packet(0, data_packet(1, first_compressed, true, POTR_FLAG_COMPRESSED));
    bool actual_ret_callback = wait_for(
        []
        {
            return s_callback_held;
        }); // [手順] - 最初の DATA コールバックが停止したことを判定する条件を指定して wait_for() を呼び出す。
    // [状態確認] - s_callback_held が true になるまで待つ wait_for() の戻り値が true であること。
    ASSERT_TRUE(actual_ret_callback);
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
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
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.TearDown]

// DATA より先に両経路の暗号化 PING だけで同一セッションを採用できることの確認
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, bootstrap_both_paths_before_data)
{
    // Arrange
    // Pre-Assert
    // Act
    // [手順] - 両経路を PING で確立した後に DATA を送信する設定を指定して open_receiver() を呼び出す。
    // [確認_正常系] - open_receiver() の中で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(
        // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.open_receiver]
        open_receiver(true, true, false));
    // Assert
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(3U, s_live_paths); // [確認_正常系] - s_live_paths が 3U であること。(両経路の接続を維持したことの確認)
    // [確認_正常系] - s_disconnects が 0U であること。(同一セッションの経路を切断しないことの確認)
    EXPECT_EQ(0U, s_disconnects);
}
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.TearDown]

// 部分再接続をまたいで DATA の順序と FIN の完了条件を維持することの確認
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, reconnect_path_and_finish_in_order)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.open_receiver]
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
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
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
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.packet]
    send_packet(0, packet(2, POTR_FLAG_PING, bytes(POTR_MAX_PATH, 1), false));
    bool actual_ret_reconnected = wait_for(
        []
        {
            return s_live_paths == 3;
        }); // [手順] - 両経路が再接続したことを判定する条件を指定して wait_for() を呼び出す。
    ASSERT_TRUE(actual_ret_reconnected); // [確認_正常系] - 再接続後の wait_for() の戻り値が true であること。
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.packet]
    bytes fin = packet(0, POTR_FLAG_FIN | POTR_FLAG_FIN_TARGET_VALID, {}, false);
    put(fin, 24, 3, 4); // ack_num (オフセット 24..27) に FIN の対象通番を書く。
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
    // [手順] - 最後の DATA より先に FIN を受信させるため、FIN を指定して send_packet() を呼び出す。
    send_packet(1, fin);
    s_expected_close_ret = POTR_OK;
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
    send_packet(0, data_packet(2, second, false));
    // Assert
    // [確認_正常系] - s_received.size() の戻り値が 3 かつ s_disconnects が 1 になるまで待つ wait_for() の戻り値が true であること。(最終 DATA の配信後に切断したことの確認)
    ASSERT_TRUE(wait_for([] { return s_received.size() == 3 && s_disconnects == 1; }));
    std::lock_guard<std::mutex> lock(s_mutex);
    EXPECT_EQ(first, s_received[1]);  // [確認_正常系] - s_received[1] が first と一致すること。
    EXPECT_EQ(second, s_received[2]); // [確認_正常系] - s_received[2] が second と一致すること。
}
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.TearDown]

// TCP の残存経路で保持 DATA を送り直しても重複配信やストリーム切断を起こさないことの確認
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.SetUp]
TEST_F(porterSendRecvTcpMultipathTest, retained_window_replay_on_remaining_path_preserves_stream)
{
    // Arrange
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.open_receiver]
    open_receiver(false, false, true);
    const bytes first = {'a'};
    const bytes second = {'b'};
    const bytes third = {'c'};
    // Pre-Assert
    // Act
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.packet]
    send_packet(0, data_packet(1, first, false));
    bool actual_ret_first = wait_for([] { return s_received.size() == 2; });
    // [手順] - 旧グループ相当の経路で通番 1 の配信を待つ。
    ASSERT_TRUE(actual_ret_first); // [状態確認] - 旧経路の DATA を配信できること。
    cplat_socket_shutdown(sockets[0]);
    // [手順] - 旧経路を切断し、通番 2 は旧経路へ書き込まない。
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.packet]
    send_packet(1, data_packet(0, bytes{'s'}, false));
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.packet]
    send_packet(1, data_packet(1, first, false));
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.packet]
    send_packet(1, data_packet(2, second, false));
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.send_packet]
    // [サブ手順参照 名前=porterSendRecvTcpMultipathTest.packet]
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
// [サブ手順参照 名前=porterSendRecvTcpMultipathTest.TearDown]
#endif
