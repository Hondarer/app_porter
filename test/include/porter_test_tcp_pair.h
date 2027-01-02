#ifndef PORTER_TEST_TCP_PAIR_H
#define PORTER_TEST_TCP_PAIR_H

#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_tcp_relay.h>
#include <cplat/crt/string.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

/*
 * 2 経路の TCP で、中継役 (porter_test_tcp_relay) を挟んでつなぐ、porter の送信役と受信役。
 * tcp では送信役から受信役へ、tcp_bidir では両方の向きへ、番号を付けたメッセージを送り、届いた順と個数を確かめる。
 * 受信のコールバックはプロセスで共有するため、同時に使えるのは 1 組だけである。
 */
class porter_test_tcp_pair
{
  public:
    porter_test_tcp_pair(potr_type type, uint16_t front_port, uint16_t back_port)
        : relay_(front_port, back_port), ports_{front_port, back_port},
          bidirectional_{type == POTR_TYPE_TCP_BIDIR ? 1 : 0}
    {
        for (message_log *log : {&at_receiver(), &at_sender()})
        {
            std::lock_guard<std::mutex> lock(log->mutex);
            log->numbers.clear();
            log->probes = 0U;
            log->disconnects = 0U;
        }
    }

    porter_test_tcp_pair(const porter_test_tcp_pair &) = delete;
    porter_test_tcp_pair &operator=(const porter_test_tcp_pair &) = delete;

    ~porter_test_tcp_pair()
    {
        (void)close_sender();
        (void)close_receiver();
    }

    porter_test_tcp_relay &relay()
    {
        return relay_;
    }

    /* 受信役の max_message_size を設定する。open() の前に呼ぶ。設定しない場合は、送信役と同じ 65535 とする。 */
    void set_receiver_max_message_size(uint32_t size)
    {
        receiver_max_message_size_ = size;
    }

    /* 受信役と送信役を、2 経路で開く。中継役が待ち受けを始めるまで、どの経路もつながらない。 */
    bool open()
    {
        potr_global_config global = {};
        potr_service_def service = {};
        potr_recv_fn sender_callback = nullptr;

        porter_test_init_global_time_settings(global);
        global.window_size = 16U;
        global.max_payload = 1400U;
        global.max_message_size = 65535U;
        global.send_queue_depth = 64U;
        global.tcp_health_interval = porter_test_time_setting_ms(100U);
        global.tcp_health_timeout = porter_test_time_setting_ms(10000U);
        global.close_timeout = porter_test_time_setting_ms(30000U);
        porter_test_init_service_time_settings(service);
        service.service_id = 7331;
        service.type = bidirectional_ != 0 ? POTR_TYPE_TCP_BIDIR : POTR_TYPE_TCP;
        service.dst_port = ports_[1];

        for (int i = 0; i < 2; ++i)
        {
            cplat_strcpy(service.dst_addr[i], sizeof(service.dst_addr[i]),
                         porter_test_tcp_relay::back_address(i).c_str());
        }

        global.max_message_size = static_cast<uint32_t>(receiver_max_message_size_);

        if (potr_service_open(&global, &service, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U, on_receiver_event,
                              &receiver_, nullptr) != POTR_OK)
        {
            return false;
        }

        global.max_message_size = 65535U;

        /* 中継役の待ち受けは試験の途中で始めるため、それまでの接続の失敗を短い間隔でやり直す。 */
        service.connect_timeout = porter_test_time_setting_ms(200U);
        service.reconnect_interval = porter_test_time_setting_ms(10U);
        service.dst_port = ports_[0];

        for (int i = 0; i < 2; ++i)
        {
            cplat_strcpy(service.src_addr[i], sizeof(service.src_addr[i]), "127.0.0.1");
            cplat_strcpy(service.dst_addr[i], sizeof(service.dst_addr[i]),
                         porter_test_tcp_relay::front_address(i).c_str());
        }

        if (bidirectional_ != 0)
        {
            sender_callback = on_sender_event;
        }

        return potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, sender_callback,
                                 &sender_, nullptr) == POTR_OK;
    }

    /*
     * 送る向きのそれぞれで、これから送るメッセージが届く状態になるまで待つ。
     * 接続の前と切断の直後に送ったメッセージは失われることがあるため、番号のない確認用のメッセージで確かめる。
     */
    bool wait_until_deliverable()
    {
        return probe(sender_, at_receiver()) && (bidirectional_ == 0 || probe(receiver_, at_sender()));
    }

    /* 送る向きのそれぞれで、count 個のメッセージを送り、それまでに送ったすべてが順に 1 回ずつ届くまで待つ。 */
    bool exchange(uint32_t count)
    {
        return send_numbers(sender_, at_receiver(), count) &&
               (bidirectional_ == 0 || send_numbers(receiver_, at_sender(), count));
    }

    /* 送る向きのそれぞれで、経路 path が DATA を運び始めるまで、メッセージの送信と確認を繰り返す。 */
    bool exchange_until_carried(int path)
    {
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        const int64_t forwarded = relay_.forwarded(path) + carried_bytes;
        const int64_t returned = relay_.returned(path) + carried_bytes;

        while (relay_.forwarded(path) < forwarded || (bidirectional_ != 0 && relay_.returned(path) < returned))
        {
            if (!exchange(1U) || std::chrono::steady_clock::now() >= limit)
            {
                return false;
            }
        }

        return true;
    }

    /* 送信役から、番号 number のメッセージを 1 個送る。size を既定から変えたメッセージは、届いても記録しない。 */
    int send_from_sender(uint32_t number, int flags, size_t size = message_size)
    {
        return send_number(sender_, number, flags, size);
    }

    /* 送信役から、番号 first から count 個のメッセージを、待ち合わせありで送る。すべて成功した場合に true を返す。 */
    bool send_all_from_sender(uint32_t first, uint32_t count)
    {
        for (uint32_t i = 0U; i < count; ++i)
        {
            if (send_from_sender(first + i, static_cast<int>(POTR_SEND_BLOCKING)) != POTR_OK)
            {
                return false;
            }
        }

        return true;
    }

    /* 番号 number のメッセージが受信役に届くまで待つ。 */
    bool wait_until_received(uint32_t number)
    {
        message_log &log = at_receiver();
        std::unique_lock<std::mutex> lock(log.mutex);

        return log.changed.wait_for(
            lock, std::chrono::seconds(10),
            [&] { return std::find(log.numbers.begin(), log.numbers.end(), number) != log.numbers.end(); });
    }

    /* 受信役に届いたメッセージの番号。 */
    std::vector<uint32_t> received_numbers()
    {
        std::lock_guard<std::mutex> lock(at_receiver().mutex);
        return at_receiver().numbers;
    }

    /* tcp_bidir の送信役のコールバックに、切断が通知されるまで待つ。監視の期限 (10 秒) で切断される場合もあるため、期限より長く待つ。 */
    bool wait_until_sender_disconnected()
    {
        message_log &log = at_sender();
        std::unique_lock<std::mutex> lock(log.mutex);

        return log.changed.wait_for(lock, std::chrono::seconds(20), [&] { return log.disconnects != 0U; });
    }

    int close_sender()
    {
        return close_handle(sender_);
    }

    int close_receiver()
    {
        return close_handle(receiver_);
    }

  private:
    /* 片方の端で受け取ったメッセージの記録。mutex で保護する。 */
    struct message_log
    {
        std::mutex mutex;
        std::condition_variable changed;
        std::vector<uint32_t> numbers;
        size_t probes = 0U;      /* 確認用のメッセージを受け取った個数。 */
        size_t disconnects = 0U; /* 切断の通知を受け取った回数。 */
    };

    static constexpr size_t message_size = 1000U;
    static constexpr uint32_t probe_number = UINT32_MAX;

    /* 経路が DATA を運んだと判断する、中継したバイト数。同じ間に中継する PING の合計より十分に大きくする。 */
    static constexpr int64_t carried_bytes = 20 * static_cast<int64_t>(message_size);

    static message_log &at_receiver()
    {
        static message_log log;
        return log;
    }

    static message_log &at_sender()
    {
        static message_log log;
        return log;
    }

    static void record(message_log &log, potr_event event, const void *data, size_t size)
    {
        uint32_t number;

        if (event == POTR_EVENT_DISCONNECTED)
        {
            std::lock_guard<std::mutex> lock(log.mutex);
            log.disconnects++;
            log.changed.notify_all();
            return;
        }

        if (event != POTR_EVENT_DATA || size != message_size)
        {
            return;
        }

        memcpy(&number, data, sizeof(number));
        std::lock_guard<std::mutex> lock(log.mutex);

        if (number == probe_number)
        {
            log.probes++;
        }
        else
        {
            log.numbers.push_back(number);
        }

        log.changed.notify_all();
    }

    static void on_receiver_event(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
    {
        record(at_receiver(), event, data, size);
    }

    static void on_sender_event(int64_t, potr_peer_id, potr_event event, const void *data, size_t size)
    {
        record(at_sender(), event, data, size);
    }

    static int send_number(potr_context *handle, uint32_t number, int flags, size_t size = message_size)
    {
        std::vector<uint8_t> message(size, 'n');
        memcpy(message.data(), &number, sizeof(number));

        return potr_service_send(handle, POTR_PEER_NA, message.data(), message.size(), flags, nullptr);
    }

    static bool probe(potr_context *handle, message_log &log)
    {
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        std::unique_lock<std::mutex> lock(log.mutex);
        const size_t before = log.probes;

        while (log.probes == before)
        {
            if (std::chrono::steady_clock::now() >= limit)
            {
                return false;
            }

            lock.unlock();
            (void)send_number(handle, probe_number, 0);
            lock.lock();
            (void)log.changed.wait_for(lock, std::chrono::milliseconds(20), [&] { return log.probes != before; });
        }

        return true;
    }

    /* 待ち合わせなしとありを交互に使って count 個を送り、届くまで待つ。送信キューの満杯の間は送り直す。 */
    static bool send_numbers(potr_context *handle, message_log &log, uint32_t count)
    {
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        std::vector<uint32_t> expected;
        size_t first;

        {
            std::lock_guard<std::mutex> lock(log.mutex);
            first = log.numbers.size();
        }

        for (uint32_t number = 0U; number < first; ++number)
        {
            expected.push_back(number);
        }

        for (uint32_t number = static_cast<uint32_t>(first); number < first + count; ++number)
        {
            const int flags = (number % 2U == 0U) ? 0 : static_cast<int>(POTR_SEND_BLOCKING);
            int ret = send_number(handle, number, flags);

            while (ret == POTR_ERR_FULL && std::chrono::steady_clock::now() < limit)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                ret = send_number(handle, number, flags);
            }

            if (ret != POTR_OK)
            {
                return false;
            }

            expected.push_back(number);
        }

        std::unique_lock<std::mutex> lock(log.mutex);
        (void)log.changed.wait_until(lock, limit, [&] { return log.numbers.size() >= expected.size(); });

        return log.numbers == expected;
    }

    static int close_handle(potr_context *&handle)
    {
        if (handle == nullptr)
        {
            return POTR_ERR_INVALID_HANDLE;
        }

        const int ret = potr_service_close(handle);
        handle = nullptr;

        return ret;
    }

    porter_test_tcp_relay relay_;
    std::vector<uint16_t> ports_; /* 要素は、送信役の宛先と、受信役の待ち受けの 2 個。 */
    potr_context *sender_ = nullptr;
    potr_context *receiver_ = nullptr;
    size_t receiver_max_message_size_ = 65535U;
    int64_t bidirectional_; /* 構造体の詰め物の警告を避けるため、8 バイトで持つ (1: tcp_bidir、0: tcp)。 */
};

#endif /* PORTER_TEST_TCP_PAIR_H */
