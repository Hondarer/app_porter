#ifndef PORTER_TEST_HELPER_H
#define PORTER_TEST_HELPER_H

#include <cplat/base/platform.h>
#include <cplat/crt/path.h>
#include <cplat/crt/stdio.h>
#include <porter/porter_const.h>
#include <porter/porter_type.h>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

/**
 * ミリ秒の値と制御状態から、テスト用の時間設定を作る。
 * control が POTR_TIME_CONTROL_VALUE 以外の場合、milliseconds は参照されない。
 */
static inline potr_time_setting porter_test_time_setting_ms(uint64_t milliseconds,
                                                            potr_time_control control = POTR_TIME_CONTROL_VALUE)
{
    potr_time_setting setting = {};
    setting.value.tv_sec = static_cast<int64_t>(milliseconds / 1000U);
    setting.value.tv_nsec = static_cast<int64_t>((milliseconds % 1000U) * 1000000U);
    setting.control = control;

    return setting;
}

/**
 * potr_service_open() へ直接渡すグローバル設定の時間項目を、テストの基準の状態にする。
 * ヘルス チェックは無効、欠番待ちは即時、閉じるときの期限、フロー制御の時間、グループ鍵を替える周期は既定値とする。
 * 閉じるときの期限を 0 にすると、送信待ちのデータを捨てて POTR_ERR_TIMEOUT を返すため、0 にするテストは明示して上書きする。
 * ゼロ初期化は時間幅 0 の指定であり既定値の選択ではないため、直接構築するテストはこの関数で初期化してから
 * 必要な項目を上書きする。
 */
static inline void porter_test_init_global_time_settings(potr_global_config &global)
{
    global.udp_health_interval = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_DISABLED);
    global.udp_health_timeout = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_DISABLED);
    global.tcp_health_interval = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_DISABLED);
    global.tcp_health_timeout = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_DISABLED);
    global.close_timeout = porter_test_time_setting_ms(POTR_DEFAULT_CLOSE_TIMEOUT_MS);
    global.reorder_timeout = porter_test_time_setting_ms(0U);
    global.flow_control_request_interval = porter_test_time_setting_ms(POTR_DEFAULT_FLOW_CONTROL_REQUEST_INTERVAL_MS);
    global.flow_control_request_lifetime = porter_test_time_setting_ms(POTR_DEFAULT_FLOW_CONTROL_REQUEST_LIFETIME_MS);
    global.flow_control_grace = porter_test_time_setting_ms(POTR_DEFAULT_FLOW_CONTROL_GRACE_MS);
    global.group_key_renew_interval = porter_test_time_setting_ms(POTR_DEFAULT_GROUP_KEY_RENEW_INTERVAL_MS);
}

/**
 * potr_service_open() へ直接渡すサービス定義の時間項目を、テストの基準の状態にする。
 * ヘルス チェック、グループの回復判定、フロー制御、グループ鍵の更新はグローバル設定を継承し、パッキング待ちは即時、
 * 自動再接続は無効、TCP の接続待ちは OS の既定動作とする。必要な項目は呼び出し元で上書きする。
 */
static inline void porter_test_init_service_time_settings(potr_service_def &service)
{
    service.pack_wait = porter_test_time_setting_ms(0U);
    service.group_failback = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_INHERIT);
    service.health_interval = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_INHERIT);
    service.health_timeout = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_INHERIT);
    service.reconnect_interval = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_DISABLED);
    service.connect_timeout = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_OS_DEFAULT);
    service.flow_control_request_interval = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_INHERIT);
    service.flow_control_request_lifetime = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_INHERIT);
    service.flow_control_grace = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_INHERIT);
    service.group_key_renew_interval = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_INHERIT);
}

/**
 * テスト用 porter サービス定義を一時ファイルに書き出すビルダー。
 * デストラクターで一時ファイルを削除する。
 *
 * 使用例:
 *   PorterConfigBuilder cfg;
 *   std::string config_path = cfg.addUnicastService(10, 19010).build();
 */
class PorterConfigBuilder
{
  public:
    PorterConfigBuilder() = default;

    PorterConfigBuilder &setUdpHealthInterval(const std::string &value)
    {
        udp_health_interval_ = value;
        return *this;
    }

    PorterConfigBuilder &setUdpHealthTimeout(const std::string &value)
    {
        udp_health_timeout_ = value;
        return *this;
    }

    PorterConfigBuilder &setTcpHealthInterval(const std::string &value)
    {
        tcp_health_interval_ = value;
        return *this;
    }

    PorterConfigBuilder &setTcpHealthTimeout(const std::string &value)
    {
        tcp_health_timeout_ = value;
        return *this;
    }

    PorterConfigBuilder &setTcpCloseTimeout(const std::string &value)
    {
        close_timeout_ = value;
        return *this;
    }

    PorterConfigBuilder &addUnicastService(int64_t id, int port, const std::string &host = "127.0.0.1",
                                           const std::string &key = "")
    {
        return addService(id, "unicast", port, host, key, false, 0);
    }

    PorterConfigBuilder &addUnicastRawService(int64_t id, int port, const std::string &host = "127.0.0.1",
                                              const std::string &key = "")
    {
        return addService(id, "unicast_raw", port, host, key, false, 0);
    }

    PorterConfigBuilder &addUnicastBidirService(int64_t id, int port, const std::string &host = "127.0.0.1",
                                                const std::string &key = "")
    {
        return addService(id, "unicast_bidir", port, host, key, false, 0);
    }

    PorterConfigBuilder &addUnicastBidirN1Service(int64_t id, int port, int max_peers,
                                                  const std::string &bind_addr = "127.0.0.1",
                                                  const std::string &key = "")
    {
        return addService(id, "unicast_bidir_n1", port, bind_addr, key, false, max_peers);
    }

    PorterConfigBuilder &addTcpBidirService(int64_t id, int port, const std::string &host = "127.0.0.1",
                                            const std::string &key = "")
    {
        return addService(id, "tcp_bidir", port, host, key, true, 0);
    }

    /* 1 経路の GROUP (unicast_raw_group) のサービスを加える。members は、メンバー ID と、固定アドレスまたは CIDR の組。 */
    PorterConfigBuilder &addUnicastRawGroupService(int64_t id, int port,
                                                   const std::vector<std::pair<uint32_t, std::string>> &members)
    {
        std::string entry = "\"" + std::to_string(id) +
                            "\":{\"type\":\"unicast_raw_group\",\"port\":" + std::to_string(port) + ",\"members\":{";

        for (size_t i = 0; i < members.size(); i++)
        {
            entry += std::string(i == 0 ? "" : ",") + "\"" + std::to_string(members[i].first) + "\":{\"addr1\":\"" +
                     members[i].second + "\"}";
        }

        services_.push_back(entry + "}}");

        return *this;
    }

    /**
     * 一時ファイルを書き出し、そのパスを返す。
     * 2 回目以降の呼び出しでは既存ファイルを上書きする。
     */
    std::string build()
    {
        FILE *f = nullptr;

        if (tmp_path_.empty())
        {
            std::vector<char> path(PLATFORM_LONG_PATH_UTF8_SIZE, '\0');
            f = cplat_fopen_temp("ptr", "w", path.data(), path.size(), nullptr);
            if (f != nullptr)
            {
                tmp_path_ = path.data();
            }
        }
        else
        {
            f = cplat_fopen(tmp_path_.c_str(), "w", nullptr);
        }

        if (f == nullptr)
        {
            return "";
        }

        cplat_fprintf(f, "// テスト用の共通設定\n{\"global\":{\"window_size\":16,\"max_payload\":1400,");
        cplat_fprintf(f, "\"udp_health_interval\":\"%s\",", udp_health_interval_.c_str());
        cplat_fprintf(f, "\"udp_health_timeout\":\"%s\",", udp_health_timeout_.c_str());
        cplat_fprintf(f, "\"tcp_health_interval\":\"%s\",", tcp_health_interval_.c_str());
        cplat_fprintf(f, "\"tcp_health_timeout\":\"%s\",", tcp_health_timeout_.c_str());
        cplat_fprintf(f, "\"close_timeout\":\"%s\"},\"services\":{", close_timeout_.c_str());

        for (size_t i = 0; i < services_.size(); i++)
        {
            cplat_fprintf(f, "%s%s", i == 0 ? "" : ",", services_[i].c_str());
        }

        cplat_fprintf(f, "}}\n");
        fclose(f);

        return tmp_path_;
    }

    ~PorterConfigBuilder()
    {
        if (!tmp_path_.empty())
        {
            (void)cplat_remove(tmp_path_.c_str(), nullptr); // 後始末のため、戻り値は明示的に破棄する。
        }
    }

    /* コピー禁止 */
    PorterConfigBuilder(const PorterConfigBuilder &) = delete;
    PorterConfigBuilder &operator=(const PorterConfigBuilder &) = delete;

  private:
    std::string udp_health_interval_ = "1s";
    std::string udp_health_timeout_ = "10s";
    std::string tcp_health_interval_ = "1s";
    std::string tcp_health_timeout_ = "10s";
    PorterConfigBuilder &addService(int64_t id, const std::string &type, int port, const std::string &host,
                                    const std::string &key, bool tcp, int max_peers)
    {
        std::string entry = "\"" + std::to_string(id) + "\":{\"type\":\"" + type +
                            "\",\"dst_port\":" + std::to_string(port) + ",\"dst_addr1\":\"" + host + "\"";

        if (!tcp && max_peers == 0)
        {
            entry += ",\"src_addr1\":\"" + host + "\"";
        }

        if (max_peers > 0)
        {
            entry += ",\"max_peers\":" + std::to_string(max_peers);
        }

        if (!key.empty())
        {
            entry += ",\"encrypt_key\":\"" + key + "\"";
        }

        services_.push_back(entry + "}");

        return *this;
    }
    std::vector<std::string> services_;
    std::string tmp_path_;
    std::string close_timeout_ = "10s";
};

#endif /* PORTER_TEST_HELPER_H */
