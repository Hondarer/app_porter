#ifndef POTR_AUTH_TEST_SUPPORT_H
#define POTR_AUTH_TEST_SUPPORT_H

#include <testfw.h>
#include <porter/porter_result.h>
#include <porter/security/potr_auth.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <string>

namespace
{
const char *const k_peer_names[] = {"porter.test", "urn:porter:peer"};

std::string data_path(const std::string &name)
{
    return (std::filesystem::path(__FILE__).parent_path() / "data" / name).string();
}

struct auth_configuration
{
    std::string certificate;
    std::string key;
    std::string authority = data_path("ca.pem");
    std::string pinned;
    const char *pin_paths[1] = {};
    potr_internal_auth_config config = {};

    auth_configuration(const char *identity, int mode, const char *peer_identity)
    {
        certificate = data_path(std::string(identity) + ".pem");
        key = data_path(std::string(identity) + "-key.pem");
        pinned = data_path(std::string(peer_identity) + ".pem");
        config.cert_file = certificate.c_str();
        config.key_file = key.c_str();

        if (mode != 1)
        {
            config.ca_file = authority.c_str();
            config.peer_names = k_peer_names;
            config.peer_name_count = 2;
        }

        if (mode != 0)
        {
            pin_paths[0] = pinned.c_str();
            config.pinned_certs = pin_paths;
            config.pinned_cert_count = 1;
        }
    }
};

struct exchange_report
{
    size_t largest_output = 0;
    size_t delivered = 0;
    int result = POTR_OK;
    potr_internal_auth_state client_state = POTR_INTERNAL_AUTH_STATE_IN_PROGRESS;
    potr_internal_auth_state server_state = POTR_INTERNAL_AUTH_STATE_IN_PROGRESS;
    int padding = 0;
};

struct auth_pair
{
    potr_internal_auth_credentials *client_credentials = nullptr;
    potr_internal_auth_credentials *server_credentials = nullptr;
    potr_internal_auth_session *client = nullptr;
    potr_internal_auth_session *server = nullptr;
    exchange_report report;

    // [サブ手順 名前=auth_pair.open]
    int open(const potr_internal_auth_config &client_config, const potr_internal_auth_config &server_config,
             potr_internal_auth_transport transport, size_t maximum = 512)
    {
        // [状態] - 両端の認証情報を読み込み、クライアントとサーバーの session を生成する。
        int actual_ret = potr_internal_auth_credentials_create(&client_config, transport, &client_credentials);
        if (actual_ret == POTR_OK)
        {
            actual_ret = potr_internal_auth_credentials_create(&server_config, transport, &server_credentials);
        }

        if (actual_ret == POTR_OK)
        {
            actual_ret =
                potr_internal_auth_session_create(client_credentials, POTR_INTERNAL_AUTH_ROLE_CLIENT, maximum, &client);
        }

        if (actual_ret == POTR_OK)
        {
            actual_ret =
                potr_internal_auth_session_create(server_credentials, POTR_INTERNAL_AUTH_ROLE_SERVER, maximum, &server);
        }

        return actual_ret;
    }

    // [サブ手順終了]

    // [サブ手順 名前=auth_pair.exchange]
    void transfer(potr_internal_auth_session *from, potr_internal_auth_session *to, potr_internal_auth_state &state)
    {
        std::array<uint8_t, 65536> output = {};

        for (size_t message = 0; message < 1000; ++message)
        {
            size_t output_size = 0;
            report.result = potr_internal_auth_session_take_output(from, output.data(), output.size(), &output_size);
            if (report.result != POTR_OK || output_size == 0)
            {
                return;
            }

            // windows.h の関数形式マクロ max に展開されないよう、関数名を括弧で囲む。
            report.largest_output = (std::max)(report.largest_output, output_size);
            ++report.delivered;
            report.result = potr_internal_auth_session_receive(to, output.data(), output_size, &state);
            if (report.result != POTR_OK || state == POTR_INTERNAL_AUTH_STATE_FAILED)
            {
                return;
            }
        }

        report.result = POTR_ERR_FULL;
    }

    void exchange()
    {
        // [手順] - 出力がなくなるまで相手に渡し、両端の確立または失敗まで相互認証を進める。
        report.result = potr_internal_auth_session_receive(client, nullptr, 0, &report.client_state);
        if (report.result != POTR_OK)
        {
            return;
        }

        for (size_t round = 0; round < 100; ++round)
        {
            size_t previous = report.delivered;
            transfer(client, server, report.server_state);

            if (report.result != POTR_OK || report.server_state == POTR_INTERNAL_AUTH_STATE_FAILED)
            {
                return;
            }

            transfer(server, client, report.client_state);

            if (report.result != POTR_OK || report.client_state == POTR_INTERNAL_AUTH_STATE_FAILED ||
                previous == report.delivered ||
                (report.client_state == POTR_INTERNAL_AUTH_STATE_ESTABLISHED &&
                 report.server_state == POTR_INTERNAL_AUTH_STATE_ESTABLISHED))
            {
                return;
            }
        }

        report.result = POTR_ERR_TIMEOUT;
    }

    // [サブ手順終了]

    // [サブ手順 名前=auth_pair.cleanup]
    ~auth_pair()
    {
        // Cleanup: session が借用する credentials より先に session を解放する。
        potr_internal_auth_session_dispose(client);
        potr_internal_auth_session_dispose(server);
        potr_internal_auth_credentials_dispose(client_credentials);
        potr_internal_auth_credentials_dispose(server_credentials);
    }
    // [サブ手順終了]
};
} // namespace

#endif /* POTR_AUTH_TEST_SUPPORT_H */
