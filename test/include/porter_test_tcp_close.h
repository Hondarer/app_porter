/**
 *******************************************************************************
 *  @file           porter_test_tcp_close.h
 *  @brief          相手が読まない接続や、送信の途中で TCP の送信役を閉じるテストの補助です。
 *  @author         Tetsuo Honda
 *  @date           2026/12/29
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef PORTER_TEST_TCP_CLOSE_H
#define PORTER_TEST_TCP_CLOSE_H

#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_tcp_peer.h>
#include <cplat/crt/string.h>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

constexpr int64_t porter_test_close_service_id = 7311;
constexpr size_t porter_test_close_message_size = 1000U;

/* close が戻らないと判断するまでの時間 [s]。成功の判定では、この時間を待たない。 */
constexpr int porter_test_close_hang_seconds = 20;

struct porter_test_close_case
{
    const char *name;
    potr_type type;
    int paths;
};

inline void PrintTo(const porter_test_close_case &, std::ostream *);
inline void PrintTo(const porter_test_close_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", paths: " << p.paths;
}

/*
 * close とその前後の送信のスレッドが使う値。close が戻らない場合はスレッドを切り離すため、共有して寿命を保つ。
 * 準備の失敗などで試験が close を始めなかったサービスは、破棄の時点で閉じる。
 */
struct porter_test_close_state
{
    potr_context *handle = nullptr;
    std::promise<int> closed;
    std::atomic<int> accepted{0};
    std::atomic<int> close_started{0};

    porter_test_close_state() = default;
    porter_test_close_state(const porter_test_close_state &) = delete;
    porter_test_close_state &operator=(const porter_test_close_state &) = delete;

    ~porter_test_close_state()
    {
        if (handle != nullptr && close_started.load() == 0)
        {
            (void)potr_service_close(handle);
        }
    }
};

inline void porter_test_ignore_event(int64_t, potr_peer_id, potr_event, const void *, size_t) {}

/* 条件が成り立つまで、間を置いて確かめる。成り立たないまま 10 秒たった場合は false を返す。 */
inline bool porter_test_poll_until(const std::function<bool()> &condition)
{
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);

    while (!condition())
    {
        if (std::chrono::steady_clock::now() >= limit)
        {
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    return true;
}

inline int porter_test_send_message(potr_context *handle, int flags)
{
    static const std::vector<uint8_t> message(porter_test_close_message_size, 's');
    return potr_service_send(handle, POTR_PEER_NA, message.data(), message.size(), flags, nullptr);
}

/* 相手が読まない接続で、送信スレッドが書き込みの待機に入り、送信キューの満杯が 100 [ms] 続くまで送信する。 */
inline bool porter_test_fill_send_queue(potr_context *handle)
{
    auto full_since = std::chrono::steady_clock::now();

    return porter_test_poll_until(
        [&]
        {
            int send_ret = porter_test_send_message(handle, 0);
            while (send_ret == POTR_OK)
            {
                full_since = std::chrono::steady_clock::now();
                send_ret = porter_test_send_message(handle, 0);
            }
            return send_ret == POTR_ERR_FULL &&
                   std::chrono::steady_clock::now() - full_since > std::chrono::milliseconds(100);
        });
}

/* 送信役を開き、相手と全経路をつないで、送信できる状態にする。 */
inline bool porter_test_open_connected_sender(const porter_test_close_case &param, uint16_t port,
                                              uint32_t close_timeout_ms, porter_test_tcp_peer &peer,
                                              potr_context **handle)
{
    potr_global_config global = {};
    potr_service_def service = {};
    potr_recv_fn callback = nullptr;

    porter_test_init_global_time_settings(global);
    global.window_size = 16U;
    global.max_payload = 1400U;
    global.max_message_size = 65535U;
    global.send_queue_depth = 64U;
    global.tcp_close_timeout = porter_test_time_setting_ms(close_timeout_ms);
    porter_test_init_service_time_settings(service);
    service.service_id = porter_test_close_service_id;
    service.type = param.type;
    service.dst_port = port;

    /* 経路 1 の待ち受けは経路 0 の接続の後に始めるため、それまでの接続の失敗を短い間隔でやり直す。 */
    service.connect_timeout = porter_test_time_setting_ms(200U);
    service.reconnect_interval = porter_test_time_setting_ms(10U);

    for (int i = 0; i < param.paths; ++i)
    {
        const std::string address = "127.0.0." + std::to_string(i + 1);
        cplat_strcpy(service.src_addr[i], sizeof(service.src_addr[i]), "127.0.0.1");
        cplat_strcpy(service.dst_addr[i], sizeof(service.dst_addr[i]), address.c_str());
    }

    if (param.type == POTR_TYPE_TCP_BIDIR)
    {
        callback = porter_test_ignore_event;
    }

    if (!peer.start_listening(0) ||
        potr_service_open(&global, &service, POTR_ROLE_SENDER, 0U, nullptr, 0U, nullptr, 0U, callback, handle,
                          nullptr) != POTR_OK ||
        !peer.accept_connection(0))
    {
        return false;
    }

    for (int i = 1; i < param.paths; ++i)
    {
        if (!peer.start_listening(i) || !peer.accept_connection(i))
        {
            return false;
        }
    }

    if (!peer.send_unlimited(0))
    {
        return false;
    }

    for (int i = 0; i < param.paths; ++i)
    {
        if (!peer.send_ping(i))
        {
            return false;
        }
    }

    return porter_test_poll_until([handle] { return porter_test_send_message(*handle, 0) == POTR_OK; });
}

/*
 * 別のスレッドで閉じ、戻り値を *ret に格納して true を返す。
 * 時間内に戻らない場合は、相手の接続を切って待機を解き、それでも戻らなければスレッドを切り離して false を返す。
 */
inline bool porter_test_close_or_give_up(const std::shared_ptr<porter_test_close_state> &state,
                                         porter_test_tcp_peer &peer, int *ret)
{
    std::future<int> closed = state->closed.get_future();
    state->close_started.store(1);
    std::thread closer([state] { state->closed.set_value(potr_service_close(state->handle)); });
    const bool in_time =
        closed.wait_for(std::chrono::seconds(porter_test_close_hang_seconds)) == std::future_status::ready;

    if (!in_time)
    {
        peer.stop();

        if (closed.wait_for(std::chrono::seconds(10)) != std::future_status::ready)
        {
            closer.detach();
            return false;
        }
    }

    closer.join();
    *ret = closed.get();

    return in_time;
}

#endif /* PORTER_TEST_TCP_CLOSE_H */
