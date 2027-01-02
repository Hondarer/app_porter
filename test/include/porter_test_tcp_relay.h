#ifndef PORTER_TEST_TCP_RELAY_H
#define PORTER_TEST_TCP_RELAY_H

#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

/*
 * 2 経路の TCP の中継役。経路 i の接続を 127.0.0.(i+1) で受け、127.0.0.(i+11) で待ち受ける受信役へ中継する。
 * 経路をつなぐ時点と切る時点を試験が決める。待ち受けを始めていない経路は、送信役からつながらない。
 */
class porter_test_tcp_relay
{
  public:
    porter_test_tcp_relay(uint16_t front_port, uint16_t back_port) : ports_{front_port, back_port} {}

    porter_test_tcp_relay(const porter_test_tcp_relay &) = delete;
    porter_test_tcp_relay &operator=(const porter_test_tcp_relay &) = delete;

    ~porter_test_tcp_relay()
    {
        cut(0);
        cut(1);
    }

    /* 送信役の宛先に設定する、経路 path のアドレス。 */
    static std::string front_address(int path)
    {
        return "127.0.0." + std::to_string(path + 1);
    }

    /* 受信役の待ち受けに設定する、経路 path のアドレス。 */
    static std::string back_address(int path)
    {
        return "127.0.0." + std::to_string(path + 11);
    }

    /* 経路 path の待ち受けと中継を始める。 */
    bool start(int path)
    {
        relay_path &target = paths_[path];
        cplat_socket &listener = listeners_[path];
        cplat_ipv4_endpoint endpoint = {};

        endpoint.port = cplat_hton16(ports_[0]);

        if (cplat_ipv4_parse(front_address(path).c_str(), &endpoint.address) != CPLAT_OK ||
            cplat_socket_open(CPLAT_SOCKET_TCP, &listener, nullptr) != CPLAT_OK ||
            cplat_socket_set_reuse_address(listener, 1, nullptr) != CPLAT_OK ||
            cplat_socket_bind(listener, &endpoint, nullptr) != CPLAT_OK ||
            cplat_socket_listen(listener, 1, nullptr) != CPLAT_OK)
        {
            return false;
        }

        target.stopping.store(0);
        target.hold_requested.store(0);
        target.worker = std::thread(&porter_test_tcp_relay::serve, this, path);

        return true;
    }

    /* 経路 path の接続と待ち受けを閉じる。戻った後は、送信役からつながらない。 */
    void cut(int path)
    {
        relay_path &target = paths_[path];

        target.stopping.store(1);

        if (target.worker.joinable())
        {
            target.worker.join();
        }

        close_socket(listeners_[path]);
    }

    /*
     * 経路 path で、送信役から受信役への転送を止める。接続と、逆の向きの転送は続ける。
     * 戻った後に送信役が送ったデータは、受信役へ届かない。止めた状態は、cut() で切り、start() でつなぎ直すまで続く。
     * 中継中の接続がない場合は false を返す。
     */
    bool hold(int path)
    {
        relay_path &target = paths_[path];
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);

        target.hold_requested.store(1);

        while (target.holding.load() == 0)
        {
            if (std::chrono::steady_clock::now() >= limit)
            {
                return false;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        return true;
    }

    /* 経路 path で、送信役の接続を受け付けた回数。 */
    int64_t accepted(int path) const
    {
        return paths_[path].accepted.load();
    }

    /* 経路 path で、送信役から受信役へ中継したバイト数。 */
    int64_t forwarded(int path) const
    {
        return paths_[path].forwarded.load();
    }

    /* 経路 path で、受信役から送信役へ中継したバイト数。 */
    int64_t returned(int path) const
    {
        return paths_[path].returned.load();
    }

  private:
    struct relay_path
    {
        std::thread worker;

        /* 構造体の詰め物の警告を避けるため、いずれも 8 バイトで持つ。 */
        std::atomic<int64_t> stopping{0};       /* 終了の要求 (1: あり)。 */
        std::atomic<int64_t> hold_requested{0}; /* 送信役から受信役への転送を止める要求 (1: あり)。 */
        std::atomic<int64_t> holding{0};        /* 転送を止めているか (1: 止めている)。中継のスレッドだけが変える。 */
        std::atomic<int64_t> accepted{0};
        std::atomic<int64_t> forwarded{0};
        std::atomic<int64_t> returned{0};
    };

    static void close_socket(cplat_socket &sock)
    {
        if (sock != CPLAT_INVALID_SOCKET)
        {
            cplat_socket_close(sock);
            sock = CPLAT_INVALID_SOCKET;
        }
    }

    /* 終了を求められるまで、1 本ずつ接続を受け付けて中継する。 */
    void serve(int path)
    {
        relay_path &target = paths_[path];

        while (target.stopping.load() == 0)
        {
            cplat_socket front = CPLAT_INVALID_SOCKET;
            cplat_socket back = CPLAT_INVALID_SOCKET;
            cplat_ipv4_endpoint endpoint = {};

            if (cplat_socket_wait_readable(listeners_[path], cplat_timespan{0, 10000000}, nullptr) != CPLAT_OK ||
                cplat_socket_accept(listeners_[path], nullptr, &front, nullptr) != CPLAT_OK)
            {
                continue;
            }

            endpoint.port = cplat_hton16(ports_[1]);

            if (cplat_ipv4_parse(back_address(path).c_str(), &endpoint.address) == CPLAT_OK &&
                cplat_socket_open(CPLAT_SOCKET_TCP, &back, nullptr) == CPLAT_OK &&
                cplat_socket_connect(back, &endpoint, nullptr) == CPLAT_OK)
            {
                (void)cplat_socket_set_nodelay(front, 1, nullptr);
                (void)cplat_socket_set_nodelay(back, 1, nullptr);
                target.accepted.fetch_add(1);
                forward_until_closed(target, front, back);
                target.holding.store(0);
            }

            close_socket(front);
            close_socket(back);
        }
    }

    /* どちらかの端が閉じるか、終了を求められるまで、両方の向きを中継する。 */
    static void forward_until_closed(relay_path &target, cplat_socket front, cplat_socket back)
    {
        const cplat_socket socks[2] = {front, back};
        std::vector<uint8_t> chunk(65536);

        while (target.stopping.load() == 0)
        {
            unsigned char ready[2] = {0U, 0U};

            /* 止めている間は、送信役の側のソケット (先頭) を読まない。読まないデータは、送信役の送信を詰まらせる。 */
            const int first = target.hold_requested.load() != 0 ? 1 : 0;

            target.holding.store(first);

            if (cplat_socket_wait_readable_multi(&socks[first], static_cast<size_t>(2 - first),
                                                 cplat_timespan{0, 10000000}, &ready[first], nullptr) != CPLAT_OK)
            {
                continue;
            }

            for (int from = first; from < 2; ++from)
            {
                size_t received = 0U;

                if (ready[from] == 0U)
                {
                    continue;
                }

                if (cplat_socket_recv(socks[from], chunk.data(), chunk.size(), &received, nullptr) != CPLAT_OK ||
                    received == 0U ||
                    cplat_socket_send_all(socks[1 - from], chunk.data(), received, nullptr) != CPLAT_OK)
                {
                    return;
                }

                if (from == 0)
                {
                    target.forwarded.fetch_add(static_cast<int64_t>(received));
                }
                else
                {
                    target.returned.fetch_add(static_cast<int64_t>(received));
                }
            }
        }
    }

    /* uint16_t のメンバーは構造体の詰め物の警告になるため、配列で持つ (要素は送信役側と受信役側の 2 個)。 */
    std::vector<uint16_t> ports_;
    cplat_socket listeners_[2] = {CPLAT_INVALID_SOCKET, CPLAT_INVALID_SOCKET};
    relay_path paths_[2];
};

#endif /* PORTER_TEST_TCP_RELAY_H */
