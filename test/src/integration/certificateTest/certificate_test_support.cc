#include "certificate_test_support.h"
#include <cstring>
#include <thread>

void PrintTo(const certificate_case &value, std::ostream *output)
{
    *output << "type: " << (int)value.type << ", trust: " << value.trust;
}

std::vector<certificate_case> certificate_cases()
{
    std::vector<certificate_case> cases;

    for (potr_type type : {POTR_TYPE_UNICAST_BIDIR, POTR_TYPE_UNICAST_BIDIR_N1, POTR_TYPE_TCP, POTR_TYPE_TCP_BIDIR,
                           POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST, POTR_TYPE_UNICAST_RAW, POTR_TYPE_MULTICAST_RAW})
    {
        for (int trust : {0, 1, 2})
        {
            cases.push_back({type, trust});
        }
    }

    return cases;
}

std::atomic<unsigned> delivered{0U};
std::atomic<potr_peer_id> connected_peer{POTR_PEER_NA};

void receive_data(int64_t, potr_peer_id peer, potr_event event, const void *data, size_t size)
{
    if (event == POTR_EVENT_CONNECTED)
    {
        connected_peer.store(peer);
    }

    if (event == POTR_EVENT_DATA && size == 4U && std::memcmp(data, "cert", 4U) == 0)
    {
        delivered.fetch_add(1U);
    }
}

potr_global_config global_configuration()
{
    potr_global_config global{};
    porter_test_init_global_time_settings(global);
    global.window_size = 16U;
    global.max_payload = 1400U;
    global.max_message_size = 65536U;
    global.send_queue_depth = 16U;
    global.udp_health_interval = porter_test_time_setting_ms(500U);
    global.udp_health_timeout = porter_test_time_setting_ms(10000U);
    global.tcp_health_interval = porter_test_time_setting_ms(100U);
    global.tcp_health_timeout = porter_test_time_setting_ms(10000U);
    global.close_timeout = porter_test_time_setting_ms(10000U);

    return global;
}

bool send_until_delivered(potr_context *handle, unsigned target, std::chrono::milliseconds duration)
{
    auto deadline = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < deadline)
    {
        (void)potr_service_send(handle, POTR_PEER_NA, "cert", 4U, 0, nullptr);

        if (delivered.load() >= target)
        {
            return true;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    return delivered.load() >= target;
}
