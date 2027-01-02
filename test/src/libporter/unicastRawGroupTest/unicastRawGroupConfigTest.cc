/**
 *******************************************************************************
 *  @file           unicastRawGroupConfigTest.cc
 *  @brief          unicast_raw_group を開くときの、設定ファイル、自局の判定、必須の項目、bind するアドレスの結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/24
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include "unicast_raw_group_test_support.h"

#include <cplat/crt/stdio.h>

#include <cstdio>
#include <filesystem>

namespace
{

/** 作業ディレクトリに設定ファイルを作り、破棄するときに削除します。 */
class ConfigFile
{
  public:
    std::string path;

    ConfigFile(const std::string &name, const std::string &text) : path("tmp_" + name + ".json")
    {
        FILE *file = cplat_fopen(path.c_str(), "wb", nullptr);

        if (file == nullptr)
        {
            path.clear();
            return;
        }

        if (fwrite(text.data(), 1U, text.size(), file) != text.size())
        {
            path.clear();
        }

        fclose(file);
    }
    ~ConfigFile()
    {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }
    ConfigFile(const ConfigFile &) = delete;
    ConfigFile &operator=(const ConfigFile &) = delete;
};

/** 自局のアドレスの一覧を、addresses の内容に差し替えます。 */
void setLocalAddresses(Mock_cplat &mock, const std::vector<std::string> &addresses)
{
    ON_CALL(mock, cplat_net_local_ipv4_addresses(_, _, _))
        .WillByDefault(
            [addresses](uint32_t *out, size_t capacity, size_t *count)
            {
                *count = addresses.size();
                if (out == nullptr)
                {
                    return CPLAT_OK;
                }
                if (capacity < addresses.size())
                {
                    return CPLAT_ERR_BUFFER_TOO_SMALL;
                }
                for (size_t i = 0U; i < addresses.size(); i++)
                {
                    if (cplat_ipv4_parse(addresses[i].c_str(), &out[i]) != CPLAT_OK)
                    {
                        return CPLAT_ERR_INVALID_ARGUMENT;
                    }
                }
                return CPLAT_OK;
            });
}

/** 自局のアドレスの一覧と、期待する自局の判定の結果です。 */
struct ResolveParam
{
    const char *name;
    std::vector<std::string> addresses;
    int expected_ret;
    uint32_t expected_id; /**< 判定に失敗する場合は、呼び出しの前の値の 77。 */
};

void PrintTo(const ResolveParam &, std::ostream *);
void PrintTo(const ResolveParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", addresses:";

    for (const std::string &address : p.addresses)
    {
        *os << " " << address;
    }

    *os << ", expected_ret: " << p.expected_ret << ", expected_id: " << p.expected_id;
}

} // namespace

class unicastRawGroupConfigTest : public unicastRawGroupTest
{
};

class unicastRawGroupConfigResolveTest : public unicastRawGroupTest, public WithParamInterface<ResolveParam>
{
};

// AC-04: 設定例のサービス 1001 で、自局のアドレスが一致するメンバーが 1 件の場合だけ、2 種の自動判定 API が同じ ID を返すことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp 回数=PARAM]
TEST_P(unicastRawGroupConfigResolveTest, resolves_only_unique_member)
{
    // Arrange
    const ResolveParam &param = GetParam();

    // [状態] - 固定のメンバー 1 と 2、範囲のメンバー 3 が、それぞれ 2 経路を持つサービス 1001 の設定ファイルを用意する。
    ConfigFile config(std::string("resolve_") + param.name,
                      "{\"services\":{\"1001\":{\"type\":\"unicast_raw_group\",\"port\":12345,\"max_peers\":32,"
                      "\"health_interval\":\"3s\",\"members\":{"
                      "\"1\":{\"addr1\":\"192.0.2.1\",\"addr2\":\"198.51.100.1\"},"
                      "\"2\":{\"addr1\":\"192.0.2.2\",\"addr2\":\"198.51.100.2\"},"
                      "\"3\":{\"addr1\":\"192.0.2.128/25\",\"addr2\":\"198.51.100.128/25\"}}}}}");
    ASSERT_FALSE(config.path.empty()); // [状態確認] - config.path.empty() の戻り値が false であること。
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "192.0.2.1";
    members[0].addr[1] = "198.51.100.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "192.0.2.2";
    members[1].addr[1] = "198.51.100.2";
    members[2].member_id = 3U;
    members[2].addr[0] = "192.0.2.128/25";
    members[2].addr[1] = "198.51.100.128/25";
    potr_service_def service = makeBaseGroupService(12345U, members, 3U); // [状態] - 同じ名簿のサービス定義を用意する。
    uint32_t from_config = 77U;
    uint32_t from_service = 77U;
    setLocalAddresses(mock_cplat, param.addresses); // [状態] - 自局のアドレスの一覧を param.addresses にする。

    // Pre-Assert

    // Act
    // [手順] - 設定ファイルとサービス ID 1001 を指定して potr_member_id_resolve_from_config() を呼び出す。
    const int config_ret = potr_member_id_resolve_from_config(config.path.c_str(), 1001, &from_config);

    // [手順] - サービス定義を指定して potr_member_id_resolve() を呼び出す。
    const int service_ret = potr_member_id_resolve(&service, &from_service);

    // Assert
    // [確認_正常系 回数=PARAM] - config_ret が param.expected_ret であること。
    EXPECT_EQ(param.expected_ret, config_ret);

    // [確認_正常系 回数=PARAM] - from_config が param.expected_id であること。
    EXPECT_EQ(param.expected_id, from_config);

    // [確認_正常系 回数=PARAM] - service_ret が config_ret と一致すること。
    EXPECT_EQ(config_ret, service_ret);

    // [確認_正常系 回数=PARAM] - from_service が from_config と一致すること。
    EXPECT_EQ(from_config, from_service);
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(
    Addresses, unicastRawGroupConfigResolveTest,
    Values(ResolveParam{"none", {"127.0.0.1", "203.0.113.10"}, POTR_ERR_NOT_FOUND, 77U},
           ResolveParam{"fixed", {"127.0.0.1", "192.0.2.1"}, POTR_OK, 1U},
           ResolveParam{"fixed_on_two_paths", {"192.0.2.2", "198.51.100.2"}, POTR_OK, 2U},
           ResolveParam{"range_on_second_path", {"127.0.0.1", "198.51.100.200"}, POTR_OK, 3U},
           ResolveParam{"two_members", {"192.0.2.1", "192.0.2.200"}, POTR_ERR_INVALID_CONFIG, 77U}),
    [](const TestParamInfo<ResolveParam> &param_info) { return std::string(param_info.param.name); });

// AC-03、AC-04: 自局の判定が重複する設定ファイルでも、ID を明示すれば開いて双方向に送受信でき、役割、ID、コールバックが欠けた open を拒否することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupConfigTest, opens_from_config_with_explicit_member_id)
{
    // Arrange
    const uint16_t port = allocPort();

    // [状態] - 1 台に同居する固定のメンバー 1 と 2 を持つサービス 4101 の設定ファイルを用意する。
    ConfigFile config("open",
                      "{\"global\":{\"udp_health_interval\":\"100ms\",\"udp_health_timeout\":\"5s\"},"
                      "\"services\":{\"4101\":{\"type\":\"unicast_raw_group\",\"port\":" +
                          std::to_string(port) +
                          ",\"members\":{\"1\":{\"addr1\":\"127.0.11.1\"},\"2\":{\"addr1\":\"127.0.12.1\"}}}}}");
    ASSERT_FALSE(config.path.empty()); // [状態確認] - config.path.empty() の戻り値が false であること。
    const char *path = config.path.c_str();
    uint32_t resolved = 0U;
    potr_context *ha = nullptr;
    potr_context *hb = nullptr;
    potr_context *rejected = nullptr;
    std::vector<int> rejected_rets;

    // Pre-Assert

    // Act
    // [手順] - potr_member_id_resolve_from_config() を呼び出す。
    const int resolve_ret = potr_member_id_resolve_from_config(path, kServiceId, &resolved);

    // [手順] - 送信役、受信役、メンバー ID 0、コールバックなしのそれぞれを指定して potr_service_open_from_config() を呼び出す。
    rejected_rets.push_back(potr_service_open_from_config(path, kServiceId, POTR_ROLE_SENDER, 1U, nullptr, 0U, nullptr,
                                                          0U, kCallbacks[2], &rejected));
    rejected_rets.push_back(potr_service_open_from_config(path, kServiceId, POTR_ROLE_RECEIVER, 1U, nullptr, 0U,
                                                          nullptr, 0U, kCallbacks[2], &rejected));
    rejected_rets.push_back(potr_service_open_from_config(path, kServiceId, POTR_ROLE_MEMBER, 0U, nullptr, 0U, nullptr,
                                                          0U, kCallbacks[2], &rejected));
    rejected_rets.push_back(potr_service_open_from_config(path, kServiceId, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr,
                                                          0U, nullptr, &rejected));

    // [手順] - メンバー ID 1 と 2 を明示して potr_service_open_from_config() を呼び出す。
    // [確認_正常系] - メンバー ID 1 の potr_service_open_from_config() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open_from_config(path, kServiceId, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U,
                                                     kCallbacks[0], &ha));

    // [確認_正常系] - メンバー ID 2 の potr_service_open_from_config() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open_from_config(path, kServiceId, POTR_ROLE_MEMBER, 2U, nullptr, 0U, nullptr, 0U,
                                                     kCallbacks[1], &hb));

    // [手順] - 双方から全員へ potr_service_send() を呼び出す。
    const int from_a = potr_service_send(ha, POTR_PEER_ALL, "fromA", 5U, POTR_SEND_BLOCKING, nullptr);
    const int from_b = potr_service_send(hb, POTR_PEER_ALL, "fromB", 5U, POTR_SEND_BLOCKING, nullptr);

    // Assert
    // [確認_異常系] - resolve_ret が POTR_ERR_INVALID_CONFIG であること。(2 つのメンバーに一致したことの確認)
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, resolve_ret);

    // [確認_異常系] - rejected_rets の 4 件が、すべて POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(std::vector<int>(4U, POTR_ERR_INVALID_ARGUMENT), rejected_rets);
    EXPECT_EQ(nullptr, rejected); // [確認_異常系] - rejected が nullptr であること。
    EXPECT_EQ(POTR_OK, from_a);   // [確認_正常系] - from_a が POTR_OK であること。
    EXPECT_EQ(POTR_OK, from_b);   // [確認_正常系] - from_b が POTR_OK であること。

    // [確認_正常系] - "fromA" を待つ logs[1].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[1].waitForData("fromA"));

    // [確認_正常系] - "fromB" を待つ logs[0].waitForData() の戻り値が true であること。
    EXPECT_TRUE(logs[0].waitForData("fromB"));

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));

    // [確認_正常系] - hb を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hb));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-03: 構造体の直接指定で、GROUP の必須の項目の欠落、旧ポート項目、無効な監視の間隔と期限を、開く時点で拒否することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupConfigTest, open_rejects_incomplete_definitions)
{
    // Arrange
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    const potr_global_config g = makeGlobal();
    const potr_service_def valid = makeBaseGroupService(allocPort(), members, 2U);
    std::vector<potr_service_def> definitions(5U, valid);
    definitions[0].dst_port = valid.port;
    definitions[1].src_port = valid.port;
    definitions[2].port = 0U;
    definitions[3].health_interval = makeDisabled();

    // [状態] - 旧ポート項目の宛先、送信元、ポート 0、無効な監視の間隔、無効な監視の期限を 1 つずつ含む定義を用意する。
    definitions[4].health_timeout = makeDisabled();
    potr_context *handle = nullptr;
    std::vector<int> definition_rets;
    std::vector<int> argument_rets;

    // Pre-Assert

    // Act
    for (const potr_service_def &definition : definitions)
    {
        // [手順] - 誤りを 1 つ含む定義を指定して potr_service_open() を呼び出す。
        definition_rets.push_back(potr_service_open(&g, &definition, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U,
                                                    kCallbacks[0], &handle, nullptr));
    }

    // [手順] - 正しい定義に、送信役、受信役、メンバー ID 0、コールバックなしを指定して potr_service_open() を呼び出す。
    argument_rets.push_back(
        potr_service_open(&g, &valid, POTR_ROLE_SENDER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &handle, nullptr));
    argument_rets.push_back(potr_service_open(&g, &valid, POTR_ROLE_RECEIVER, 1U, nullptr, 0U, nullptr, 0U,
                                              kCallbacks[0], &handle, nullptr));
    argument_rets.push_back(
        potr_service_open(&g, &valid, POTR_ROLE_MEMBER, 0U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &handle, nullptr));
    argument_rets.push_back(
        potr_service_open(&g, &valid, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, nullptr, &handle, nullptr));

    // Assert
    // [確認_異常系] - definition_rets の 5 件が、すべて POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(std::vector<int>(5U, POTR_ERR_INVALID_CONFIG), definition_rets);

    // [確認_異常系] - argument_rets の 4 件が、すべて POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(std::vector<int>(4U, POTR_ERR_INVALID_ARGUMENT), argument_rets);
    EXPECT_EQ(nullptr, handle); // [確認_異常系] - handle が nullptr であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-04: 1 経路で範囲に入る自局のアドレスを 2 つ持つ局が、bind するアドレスを渡せば開け、そのアドレスで通信することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupConfigTest, two_local_addresses_in_range_need_bind_address)
{
    // Arrange
    // [状態] - 範囲 127.0.31.0/24 に入る自局のアドレスを 2 つ持つ状態にする。
    setLocalAddresses(mock_cplat, {"127.0.0.1", "127.0.11.1", "127.0.31.1", "127.0.31.2"});
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 3U;
    members[1].addr[0] = "127.0.31.0/24";
    const potr_global_config g = makeGlobal(100, 10000, 50);
    const potr_service_def s = makeBaseGroupService(allocPort(), members, 2U);
    const char *bind_second[1] = {"127.0.31.2"};
    potr_context *ha = nullptr;
    potr_context *hr = nullptr;
    potr_peer_id second = POTR_PEER_NA;
    potr_peer_id first = POTR_PEER_NA;

    // [状態] - 固定のメンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    // Pre-Assert

    // Act
    // [手順] - bind するアドレスを渡さずに、範囲のメンバー 3 を指定して potr_service_open() を呼び出す。
    const int without_ret =
        potr_service_open(&g, &s, POTR_ROLE_MEMBER, 3U, nullptr, 0U, nullptr, 0U, kCallbacks[1], &hr, nullptr);

    // [手順] - bind するアドレスに 127.0.31.2 を渡して、範囲のメンバー 3 を指定して potr_service_open() を呼び出す。
    // [確認_正常系] - bind するアドレスを渡した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 3U, bind_second, 1U, nullptr, 0U, kCallbacks[1], &hr,
                                         nullptr));

    // [手順] - 範囲の端局から全員へ potr_service_send() を呼び出す。
    const int send_ret = potr_service_send(hr, POTR_PEER_ALL, "range", 5U, POTR_SEND_BLOCKING, nullptr);
    const bool arrived = logs[0].waitForData("range");

    // [手順] - 自局のアドレス 2 つのそれぞれを指定して potr_peer_find_by_address() を呼び出す。
    const int second_ret = potr_peer_find_by_address(ha, "127.0.31.2", &second);
    const int first_ret = potr_peer_find_by_address(ha, "127.0.31.1", &first);

    // Assert
    // [確認_異常系] - without_ret が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, without_ret);
    EXPECT_EQ(POTR_OK, send_ret); // [確認_正常系] - send_ret が POTR_OK であること。
    EXPECT_TRUE(arrived);         // [確認_正常系] - arrived が true であること。

    // [確認_正常系] - second_ret が POTR_OK であること。(渡したアドレスから送ったことの確認)
    EXPECT_EQ(POTR_OK, second_ret);

    // [確認_正常系] - first_ret が POTR_ERR_NOT_FOUND であること。(渡していないアドレスを使わないことの確認)
    EXPECT_EQ(POTR_ERR_NOT_FOUND, first_ret);

    // [確認_正常系] - hr を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hr));

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-29: 開いたサービスの認証の失敗の基準が、範囲を含む名簿の局の数から決まることの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupConfigTest, auth_failure_threshold_follows_roster)
{
    // Arrange
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    members[2].member_id = 3U;
    members[2].addr[0] = "127.0.0.128/25";
    const potr_global_config g = makeGlobal();

    // [状態] - 固定の 2 局と 128 個のアドレスの範囲を持ち、事前共有鍵で暗号化するサービス定義を用意する。
    potr_service_def s = makeBaseGroupService(allocPort(), members, 3U);
    applyPsk(s);
    potr_context *ha = nullptr;
    uint64_t threshold = 0U;

    // Pre-Assert

    // Act
    // [手順] - メンバー 1 を指定して potr_service_open() を呼び出す。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    {
        ContextAccess access(ha);
        ASSERT_NE(nullptr, access.ctx); // [状態確認] - access.ctx が nullptr 以外であること。
        threshold = access.ctx->auth_failures.threshold;
    }

    // Assert
    // [確認_正常系] - threshold が 2^44 であること。(130 局を 256 に切り上げ、2^52 を割った値であることの確認)
    EXPECT_EQ(UINT64_C(1) << 44, threshold);

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]
