#ifndef PORTER_TEST_TCP_PEER_H
#define PORTER_TEST_TCP_PEER_H

#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <porter/porter_const.h>
#include <porter/protocol/packet.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

/*
 * 受信役 (TCP の待ち受け側) を演じる相手。porter の受信側と異なり、読むかどうかと、PING を送る時点を試験が決める。
 * 経路 i は 127.0.0.(i+1) で待ち受ける。
 */
class porter_test_tcp_peer
{
  public:
    porter_test_tcp_peer(uint16_t port, int64_t service_id) : service_id_{service_id}, port_{port} {}

    porter_test_tcp_peer(const porter_test_tcp_peer &) = delete;
    porter_test_tcp_peer &operator=(const porter_test_tcp_peer &) = delete;

    ~porter_test_tcp_peer()
    {
        stop();
    }

    /* 経路 path で待ち受けを始める。 */
    bool start_listening(int path)
    {
        cplat_ipv4_endpoint endpoint = {};
        const std::string address = "127.0.0." + std::to_string(path + 1);

        endpoint.port = cplat_hton16(port_[0]);

        return cplat_ipv4_parse(address.c_str(), &endpoint.address) == CPLAT_OK &&
               cplat_socket_open(CPLAT_SOCKET_TCP, &listener_[path], nullptr) == CPLAT_OK &&
               cplat_socket_set_reuse_address(listener_[path], 1, nullptr) == CPLAT_OK &&
               cplat_socket_bind(listener_[path], &endpoint, nullptr) == CPLAT_OK &&
               cplat_socket_listen(listener_[path], 1, nullptr) == CPLAT_OK;
    }

    /* 経路 path の接続を受け付け、送信側が最初に書く PING が届くまで待つ。 */
    bool accept_connection(int path)
    {
        return cplat_socket_wait_readable(listener_[path], cplat_timespan{10, 0}, nullptr) == CPLAT_OK &&
               cplat_socket_accept(listener_[path], nullptr, &conn_[path], nullptr) == CPLAT_OK &&
               cplat_socket_wait_readable(conn_[path], cplat_timespan{10, 0}, nullptr) == CPLAT_OK;
    }

    /* 全経路が正常であることを載せた PING を、経路 path へ書く。 */
    bool send_ping(int path)
    {
        return send_frame(path, POTR_FLAG_PING, nullptr, bytes(POTR_MAX_PATH, POTR_PING_STATE_NORMAL));
    }

    /* 送出上限を使わない受信側として、「上限なし」の通知を経路 path へ書く。通知がない間、送信側は初期の幅で送信を止める。 */
    bool send_unlimited(int path)
    {
        bytes payload(POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE, 0);
        payload[POTR_FLOW_CTRL_OFF_STATE] = POTR_FLOW_CONTROL_STATE_UNLIMITED;

        return send_frame(path, POTR_FLAG_FLOW_CONTROL, nullptr, payload);
    }

    /* 経路 path を読み続け、読むたびに PING を書き、FIN へ FIN_ACK を返すスレッドを始める。 */
    void start_reading(int path)
    {
        readers_.emplace_back(&porter_test_tcp_peer::read_loop, this, path);
    }

    /* 経路 path を、送信側が接続を閉じるまで読み捨てる。start_reading() を始めた経路には使わない。 */
    bool read_until_closed(int path)
    {
        bytes chunk(65536);
        size_t received = 1U;

        while (received > 0U)
        {
            if (cplat_socket_wait_readable(conn_[path], cplat_timespan{10, 0}, nullptr) != CPLAT_OK)
            {
                return false;
            }

            if (cplat_socket_recv(conn_[path], chunk.data(), chunk.size(), &received, nullptr) != CPLAT_OK)
            {
                return true; /* 送信側が未送信のデータを残して閉じた場合は、切断のエラーになる。 */
            }
        }

        return true;
    }

    /* 読むスレッドを終え、接続と待ち受けを閉じる。相手の書き込みの待機も解ける。 */
    void stop()
    {
        stopping_.store(1);

        for (cplat_socket conn : conn_)
        {
            if (conn != CPLAT_INVALID_SOCKET)
            {
                cplat_socket_shutdown(conn);
            }
        }

        for (std::thread &reader : readers_)
        {
            reader.join();
        }

        readers_.clear();

        for (cplat_socket *sock : {&conn_[0], &conn_[1], &listener_[0], &listener_[1]})
        {
            if (*sock != CPLAT_INVALID_SOCKET)
            {
                cplat_socket_close(*sock);
                *sock = CPLAT_INVALID_SOCKET;
            }
        }
    }

  private:
    using bytes = std::vector<uint8_t>;

    bool send_frame(int path, uint16_t flags, const uint8_t *ack_num, const bytes &payload)
    {
        bytes frame(POTR_PACKET_HEADER_SIZE, 0);
        const uint32_t version = cplat_hton32(POTR_PROTOCOL_VERSION);
        const uint32_t session = cplat_hton32(77U);
        const uint16_t wire_flags = cplat_hton16(flags);
        const uint16_t wire_size = cplat_hton16(static_cast<uint16_t>(payload.size()));

        for (size_t i = 0U; i < POTR_PKT_SIZE_SERVICE_ID; ++i)
        {
            const size_t shift = 8U * (POTR_PKT_SIZE_SERVICE_ID - 1U - i);
            frame[POTR_PKT_OFF_SERVICE_ID + i] =
                static_cast<uint8_t>((static_cast<uint64_t>(service_id_) >> shift) & 0xFFU);
        }

        memcpy(&frame[POTR_PKT_OFF_SESSION_ID], &session, sizeof(session));
        memcpy(&frame[POTR_PKT_OFF_FLAGS], &wire_flags, sizeof(wire_flags));
        memcpy(&frame[POTR_PKT_OFF_PAYLOAD_SIZE], &wire_size, sizeof(wire_size));
        memcpy(&frame[POTR_PKT_OFF_PROTOCOL_VERSION], &version, sizeof(version));

        if (ack_num != nullptr)
        {
            memcpy(&frame[POTR_PKT_OFF_ACK_NUM], ack_num, POTR_PKT_SIZE_ACK_NUM);
        }

        frame.insert(frame.end(), payload.begin(), payload.end());

        return cplat_socket_send_all(conn_[path], frame.data(), frame.size(), nullptr) == CPLAT_OK;
    }

    void read_loop(int path)
    {
        bytes chunk(65536);
        bytes pending;

        while (stopping_.load() == 0)
        {
            size_t received = 0U;
            size_t offset = 0U;

            if (cplat_socket_wait_readable(conn_[path], cplat_timespan{0, 1000000}, nullptr) == CPLAT_OK)
            {
                if (cplat_socket_recv(conn_[path], chunk.data(), chunk.size(), &received, nullptr) != CPLAT_OK ||
                    received == 0U)
                {
                    return;
                }

                pending.insert(pending.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(received));
            }

            while (pending.size() - offset >= POTR_PACKET_HEADER_SIZE)
            {
                const uint8_t *frame = pending.data() + offset;
                uint16_t flags;
                uint16_t payload_size;

                memcpy(&flags, frame + POTR_PKT_OFF_FLAGS, sizeof(flags));
                memcpy(&payload_size, frame + POTR_PKT_OFF_PAYLOAD_SIZE, sizeof(payload_size));
                const size_t frame_size = POTR_PACKET_HEADER_SIZE + cplat_ntoh16(payload_size);
                if (pending.size() - offset < frame_size)
                {
                    break;
                }

                if ((cplat_ntoh16(flags) & POTR_FLAG_FIN) != 0U &&
                    !send_frame(path, POTR_FLAG_FIN_ACK, frame + POTR_PKT_OFF_ACK_NUM, bytes()))
                {
                    return;
                }

                offset += frame_size;
            }

            pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(offset));

            if (!send_ping(path))
            {
                return;
            }
        }
    }

    int64_t service_id_;

    /* uint16_t のメンバーは構造体の詰め物の警告になるため、配列で持つ (要素は 1 個)。 */
    std::vector<uint16_t> port_;
    cplat_socket listener_[2] = {CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET};
    cplat_socket conn_[2] = {CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET};
    std::vector<std::thread> readers_;
    std::atomic<int64_t> stopping_{0}; /* 構造体の詰め物の警告を避けるため、8 バイトで持つ (1: 終了の要求あり)。 */
};

#endif /* PORTER_TEST_TCP_PEER_H */
