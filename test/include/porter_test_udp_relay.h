#ifndef PORTER_TEST_UDP_RELAY_H
#define PORTER_TEST_UDP_RELAY_H

#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>
#include <utility>
#include <vector>

/*
 * 1 経路の UDP の中継役。127.0.0.1 の 4 個のポートを使い、2 局のデータグラムを互いに渡す。
 * 局 A からは中継役が局 B に、局 B からは中継役が局 A に見える。渡すかどうかは、データグラムごとに試験が決める。
 *
 *   局 A (ports[0]) <-> 中継役 (ports[1] | ports[2]) <-> 局 B (ports[3])
 */
class porter_test_udp_relay
{
  public:
    /* データグラムを渡す向き。 */
    enum direction
    {
        a_to_b = 0,
        b_to_a = 1
    };

    /* データグラムを渡す場合は true、捨てる場合は false を返す関数。中継のスレッドから呼ぶ。 */
    using filter = std::function<bool(direction, const uint8_t *, size_t)>;

    explicit porter_test_udp_relay(std::vector<uint16_t> ports) : ports_(std::move(ports)) {}

    porter_test_udp_relay(const porter_test_udp_relay &) = delete;
    porter_test_udp_relay &operator=(const porter_test_udp_relay &) = delete;

    ~porter_test_udp_relay()
    {
        stop();
    }

    /* 中継を始める。開始できた場合は true を返す。 */
    bool start(filter pass)
    {
        pass_ = std::move(pass);

        if (ports_.size() != 4U || !open_socket(ports_[1], sockets_[0]) || !open_socket(ports_[2], sockets_[1]))
        {
            return false;
        }

        stopping_.store(0);
        worker_ = std::thread(&porter_test_udp_relay::serve, this);

        return true;
    }

    /* 中継をやめる。戻った後は、データグラムを渡さない。 */
    void stop()
    {
        stopping_.store(1);

        if (worker_.joinable())
        {
            worker_.join();
        }

        for (cplat_socket &socket : sockets_)
        {
            if (socket != CPLAT_INVALID_SOCKET)
            {
                cplat_socket_close(socket);
                socket = CPLAT_INVALID_SOCKET;
            }
        }
    }

  private:
    static cplat_ipv4_endpoint local_endpoint(uint16_t port)
    {
        cplat_ipv4_endpoint endpoint = {};

        endpoint.address = cplat_hton32(0x7F000001U);
        endpoint.port = cplat_hton16(port);

        return endpoint;
    }

    static bool open_socket(uint16_t port, cplat_socket &socket)
    {
        const cplat_ipv4_endpoint endpoint = local_endpoint(port);

        return cplat_socket_open(CPLAT_SOCKET_UDP, &socket, nullptr) == CPLAT_OK &&
               cplat_socket_bind(socket, &endpoint, nullptr) == CPLAT_OK &&
               cplat_socket_set_nonblocking(socket, 1, nullptr) == CPLAT_OK;
    }

    void serve()
    {
        /* 局 A からのデータグラムは局 B へ、局 B からのデータグラムは局 A へ渡す。 */
        const cplat_ipv4_endpoint destinations[2] = {local_endpoint(ports_[3]), local_endpoint(ports_[0])};
        std::vector<uint8_t> buffer(65536U);

        while (stopping_.load() == 0)
        {
            unsigned char ready[2] = {0U, 0U};

            if (cplat_socket_wait_readable_multi(sockets_, 2U, cplat_timespan{0, 10000000}, ready, nullptr) != CPLAT_OK)
            {
                continue;
            }

            for (int i = 0; i < 2; i++)
            {
                size_t received = 0U;
                size_t sent = 0U;

                if (ready[i] == 0U || cplat_socket_recvfrom(sockets_[i], buffer.data(), buffer.size(), nullptr,
                                                            &received, nullptr) != CPLAT_OK)
                {
                    continue;
                }

                if (pass_(static_cast<direction>(i), buffer.data(), received))
                {
                    /* 渡せなかったデータグラムは、失われたものとして扱う。 */
                    (void)cplat_socket_sendto(sockets_[1 - i], buffer.data(), received, &destinations[i], &sent,
                                              nullptr);
                }
            }
        }
    }

    std::vector<uint16_t> ports_;
    filter pass_;
    std::thread worker_;
    cplat_socket sockets_[2] = {CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET};
    std::atomic<int64_t> stopping_{0};
};

#endif /* PORTER_TEST_UDP_RELAY_H */
