#ifndef CERTIFICATE_TEST_SUPPORT_H
#define CERTIFICATE_TEST_SUPPORT_H

#include <cplat/base/platform.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <cplat/crt/string.h>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <ostream>
#include <string>
#include <vector>

// certificateTest/ の各テスト ファイルが共有する補助です。
// certificate_configuration は __FILE__ から証明書のディレクトリを求めるため、このヘッダーは
// テスト ファイルと同じディレクトリに置きます。

struct certificate_case
{
    potr_type type;
    int trust;
};

void PrintTo(const certificate_case &value, std::ostream *output);
std::vector<certificate_case> certificate_cases();

extern std::atomic<unsigned> delivered;
extern std::atomic<potr_peer_id> connected_peer;

void receive_data(int64_t, potr_peer_id peer, potr_event event, const void *data, size_t size);

struct service_handle
{
    potr_context *value = nullptr;
    ~service_handle()
    {
        if (value != nullptr)
        {
            (void)potr_service_close(value);
        }
    }
};

struct certificate_configuration
{
    std::string certificate;
    std::string key;
    std::string authority;
    std::string pin;
    std::array<const char *, 1> pins{};
    std::array<const char *, 2> names{"porter.test", "urn:porter:peer"};
    potr_service_def definition{};

    certificate_configuration(potr_type type, int mode, const char *identity, const char *other, uint16_t dst_port,
                              uint16_t src_port)
    {
        auto source_directory = std::filesystem::path(__FILE__).parent_path();
        if (source_directory.empty())
        {
            source_directory = std::filesystem::current_path();
        }

        auto directory = source_directory.parent_path().parent_path() / "libporter" / "potrAuthTest" / "data";
        certificate = (directory / (std::string(identity) + ".pem")).string();
        key = (directory / (std::string(identity) + "-key.pem")).string();
        authority = (directory / "ca.pem").string();
        pin = (directory / (std::string(other) + ".pem")).string();
        definition.auth = POTR_AUTH_CERT;
        definition.type = type;
        definition.service_id = 9361;
        definition.dst_port = dst_port;
        definition.src_port = src_port;
        definition.ttl = 1U;
        definition.max_peers = 4U;
        porter_test_init_service_time_settings(definition);
        definition.reconnect_interval = porter_test_time_setting_ms(100U);
        definition.connect_timeout = porter_test_time_setting_ms(1000U);
        cplat_strcpy(definition.src_addr[0], sizeof(definition.src_addr[0]), "127.0.0.1");
        cplat_strcpy(definition.dst_addr[0], sizeof(definition.dst_addr[0]), "127.0.0.1");
        cplat_strcpy(definition.multicast_group, sizeof(definition.multicast_group), "239.255.86.72");
        definition.cert_file = certificate.c_str();
        definition.key_file = key.c_str();

        if (mode != 1)
        {
            definition.ca_file = authority.c_str();
            definition.peer_names = names.data();
            definition.peer_name_count = names.size();
        }

        if (mode != 0)
        {
            pins[0] = pin.c_str();
            definition.pinned_certs = pins.data();
            definition.pinned_cert_count = pins.size();
        }
    }
};

potr_global_config global_configuration();
bool send_until_delivered(potr_context *handle, unsigned target, std::chrono::milliseconds duration);

#endif /* CERTIFICATE_TEST_SUPPORT_H */
