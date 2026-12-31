/**
 *******************************************************************************
 *  @file           porter_test_tcp_multipath.h
 *  @brief          テストが 2 経路の TCP の送信側を演じ、受信役へ組み立てたパケットを送る fixture です。
 *  @author         Tetsuo Honda
 *  @date           2026/12/29
 *  @version        1.0.0
 *
 *  サブ手順の定義を含むため、テストのソースからは相対パスで取り込みます。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef PORTER_TEST_TCP_MULTIPATH_H
#define PORTER_TEST_TCP_MULTIPATH_H

#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_trace.h>
#include <porter/protocol/packet.h>
#include <cplat/clock/timespan.h>
#include <cplat/compress/compress.h>
#include <cplat/crt/string.h>
#include <cplat/crypto/crypto.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <vector>

/*
 * 2 経路 (127.0.0.1 と 127.0.0.2) で待ち受ける受信役を開き、テストがつないだソケットからパケットを書く。
 * 受信のコールバックは文脈を受け取らないため、記録と指定は静的なメンバーに持ち、s_mutex で保護する。
 */
class porter_test_tcp_multipath : public testing::Test
{
  protected:
    using bytes = std::vector<uint8_t>;

    static constexpr size_t header_size = offsetof(potr_packet, payload);

    static inline std::mutex s_mutex;
    static inline std::condition_variable s_cv;
    static inline bool s_release = false;       /* 止めている処理を進めるか。 */
    static inline bool s_hold_callback = false; /* 2 個目の DATA のコールバックを、s_release まで止めるか。 */
    static inline bool s_callback_held = false;
    static inline bool s_payload_stable = true;           /* コールバックの間、受信データが変わらなかったか。 */
    static inline potr_context *s_reply_handle = nullptr; /* 2 個目の DATA のコールバックから、圧縮して返信する宛先。 */
    static inline int s_reply_result = POTR_OK;
    static inline unsigned s_live_paths = 0U; /* つながっている経路のビット。 */
    static inline unsigned s_disconnects = 0U;
    static inline std::vector<bytes> s_received;
    static inline int s_expected_close_ret = POTR_OK;

    potr_context *handle = nullptr;
    cplat_socket sockets[2] = {CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET};

    // 払い出したポート (要素は 1 個)。uint16_t のメンバーは構造体の詰め物の警告になるため、配列で持つ。
    std::vector<uint16_t> test_ports;

    static bool wait_for(const std::function<bool()> &condition)
    {
        std::unique_lock<std::mutex> lock(s_mutex);
        return s_cv.wait_for(lock, std::chrono::seconds(10), condition);
    }

    static void put(bytes &out, size_t offset, uint64_t value, size_t width)
    {
        for (size_t i = 0; i < width; ++i)
        {
            out[offset + width - i - 1] = static_cast<uint8_t>(value & 255U);
            value >>= 8;
        }
    }

    // [サブ手順 名前=porter_test_tcp_multipath.packet]
    static bytes packet(uint32_t seq, uint16_t flags, const bytes &payload, bool encrypted)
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
            wire_flags = static_cast<uint16_t>(wire_flags | POTR_FLAG_ENCRYPTED);
            wire_size += POTR_CRYPTO_TAG_SIZE;
        }

        put(out, 28, wire_flags, 2);
        put(out, 30, wire_size, 2);
        put(out, 36, POTR_PROTOCOL_VERSION, 4);

        if (encrypted)
        {
            static const uint8_t label[21] = {'p', 'o', 'r', 't', 'e', 'r', '-', 'p', 's', 'k', '-',
                                              's', 'e', 's', 's', 'i', 'o', 'n', '-', 'v', '8'};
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

    static bytes data_packet(uint32_t seq, const bytes &payload, bool encrypted, uint16_t flags = 0)
    {
        bytes elem(POTR_PAYLOAD_ELEM_HDR_SIZE, 0);
        put(elem, 0, flags, 2);
        put(elem, 2, payload.size(), 4);
        elem.insert(elem.end(), payload.begin(), payload.end());

        return packet(seq, POTR_FLAG_DATA, elem, encrypted);
    }

    static void receive(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
    {
        std::unique_lock<std::mutex> lock(s_mutex);

        if (event == POTR_EVENT_DATA)
        {
            const auto *ptr = static_cast<const uint8_t *>(data);
            bytes before(ptr, ptr + size);

            if (s_reply_handle != nullptr && s_received.size() == 1)
            {
                bytes reply(400, 'R');
                s_reply_result = potr_service_send(s_reply_handle, POTR_PEER_NA, reply.data(), reply.size(),
                                                   POTR_SEND_COMPRESS, nullptr);
                s_payload_stable = before == bytes(ptr, ptr + size);
            }

            if (s_hold_callback && s_received.size() == 1)
            {
                s_callback_held = true;
                s_cv.notify_all();
                s_cv.wait_for(lock, std::chrono::seconds(10), [] { return s_release; });
                s_payload_stable = before == bytes(ptr, ptr + size);
            }

            s_received.push_back(before);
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

    // [サブ手順 名前=porter_test_tcp_multipath.SetUp]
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
        s_release = s_hold_callback = s_callback_held = false;
        s_payload_stable = true;
        s_reply_handle = nullptr;
        s_reply_result = POTR_OK;
        s_live_paths = s_disconnects = 0U;
        s_received.clear();
    }
    // [サブ手順終了]

    // [サブ手順 名前=porter_test_tcp_multipath.open_receiver]
    void open_receiver(bool crypto = false, bool bidirectional = false, bool seed_first_path = true)
    {
        potr_global_config global = {};
        porter_test_init_global_time_settings(global);
        global.close_timeout = porter_test_time_setting_ms(0U); /* 相手を演じる側は FIN に応答しないため、待たない。 */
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

            /* close_timeout の値が 0 かつ相手 FIN 未受理のため、FIN_ACK 待機は POTR_ERR_TIMEOUT となる。 */
            s_expected_close_ret = POTR_ERR_TIMEOUT;
        }

        service.dst_port = test_ports[0];
        service.encrypt_enabled = crypto;
        cplat_strcpy(service.src_addr[0], sizeof(service.src_addr[0]), "127.0.0.1");
        cplat_strcpy(service.src_addr[1], sizeof(service.src_addr[1]), "127.0.0.1");
        cplat_strcpy(service.dst_addr[0], sizeof(service.dst_addr[0]), "127.0.0.1");
        cplat_strcpy(service.dst_addr[1], sizeof(service.dst_addr[1]), "127.0.0.2");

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

            // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
            // [サブ手順参照 名前=porter_test_tcp_multipath.packet]
            send_packet(i, packet(0, POTR_FLAG_PING, bytes(POTR_MAX_PATH, 1), crypto));

            if (i == 0 && seed_first_path)
            {
                // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
                send_packet(0, data_packet(0, bytes{'s'}, crypto));

                // [状態確認] - s_received.size() の戻り値が 1 になるまで待つ wait_for() の戻り値が true であること。
                ASSERT_TRUE(wait_for([] { return s_received.size() == 1; }));
            }
        }

        // PING に対する応答の受信で、両経路の開始を待ちます。
        // [状態確認] - cplat_socket_wait_readable() の戻り値が CPLAT_OK であること。
        ASSERT_EQ(CPLAT_OK, cplat_socket_wait_readable(sockets[1], cplat_timespan{10, 0}, nullptr));

        // 応答 PING は accept スレッドの bootstrap 送信でも発生するため、読み取り可能なだけでは
        // 受信スレッドが先読み PING を処理し終えた証拠になりません。両経路の PATH_CONNECTED を
        // 待ち、各経路の受信スレッドが次のヘッダー読み取りへ進んだことを確認します。
        // [状態確認] - s_live_paths が 3 になるまで待つ wait_for() の戻り値が true であること。
        ASSERT_TRUE(wait_for([] { return s_live_paths == 3; }));

        if (!seed_first_path)
        {
            // [サブ手順参照 名前=porter_test_tcp_multipath.send_packet]
            send_packet(0, data_packet(0, bytes{'s'}, crypto));

            // [状態確認] - s_received.size() の戻り値が 1 になるまで待つ wait_for() の戻り値が true であること。
            ASSERT_TRUE(wait_for([] { return s_received.size() == 1; }));
        }
    }
    // [サブ手順終了]

    // [サブ手順 名前=porter_test_tcp_multipath.send_packet]
    void send_packet(int path, const bytes &wire)
    {
        // [状態確認] - cplat_socket_send_all() の戻り値が CPLAT_OK であること。
        ASSERT_EQ(CPLAT_OK, cplat_socket_send_all(sockets[path], wire.data(), wire.size(), nullptr));
    }
    // [サブ手順終了]

    // [サブ手順 名前=porter_test_tcp_multipath.TearDown]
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

#endif /* PORTER_TEST_TCP_MULTIPATH_H */
