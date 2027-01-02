/**
 *******************************************************************************
 *  @file           configSchemaTest.cc
 *  @brief          設定スキーマ表・経路キー解析・種別変換・既定値初期化の単体テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/11/24
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>

#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/protocol/config_schema.h>

#include <cstddef>
#include <utility>
#include <vector>

using namespace testing;

// global 既知キー表 (23 項目) と service 固定キー表 (36 項目) の検索網羅性の確認
TEST(configSchemaTest, findsAllGlobalAndServiceSchemaEntries)
{
    // Arrange
    size_t gcount = 0U;
    size_t scount = 0U;
    const potr_internal_config_field_spec *gtab = potr_internal_config_schema_global_table(&gcount);
    const potr_internal_config_field_spec *stab = potr_internal_config_schema_service_table(&scount);

    // Pre-Assert

    // Act
    // [手順] - 両スキーマ表の取得と、未知キー・経路キー・NULL 検索を行う。
    const potr_internal_config_field_spec *g_unknown = potr_internal_config_schema_find_global("unknown_g");
    const potr_internal_config_field_spec *g_null = potr_internal_config_schema_find_global(nullptr);
    const potr_internal_config_field_spec *s_path = potr_internal_config_schema_find_service("src_addr1");
    const potr_internal_config_field_spec *s_null = potr_internal_config_schema_find_service(nullptr);

    // Assert
    ASSERT_NE(nullptr, gtab);                            // [確認_正常系] - global 表が非 NULL であること。
    ASSERT_EQ((size_t)POTR_CONFIG_GFIELD_COUNT, gcount); // [確認_正常系] - global が 23 項目であること。
    ASSERT_NE(nullptr, stab);                            // [確認_正常系] - service 表が非 NULL であること。
    ASSERT_EQ((size_t)POTR_CONFIG_SFIELD_COUNT, scount); // [確認_正常系] - service が 36 項目であること。

    for (size_t i = 0U; i < gcount; i++)
    {
        EXPECT_EQ(i, gtab[i].id); // [確認_正常系 回数=23] - gtab[i].id が i と一致すること。

        // [確認_正常系 回数=23] - potr_internal_config_schema_find_global() の戻り値が &gtab[i] と一致すること。
        EXPECT_EQ(&gtab[i], potr_internal_config_schema_find_global(gtab[i].name));
    }

    for (size_t i = 0U; i < scount; i++)
    {
        EXPECT_EQ(i, stab[i].id); // [確認_正常系 回数=36] - stab[i].id が i と一致すること。

        // [確認_正常系 回数=36] - potr_internal_config_schema_find_service() の戻り値が &stab[i] と一致すること。
        EXPECT_EQ(&stab[i], potr_internal_config_schema_find_service(stab[i].name));
    }

    EXPECT_EQ(nullptr, g_unknown); // [確認_異常系] - global の未知キーは NULL であること。
    EXPECT_EQ(nullptr, g_null);    // [確認_異常系] - global の NULL 検索は NULL であること。
    EXPECT_EQ(nullptr, s_path);    // [確認_異常系] - 経路キーは固定キー検索で NULL であること。
    EXPECT_EQ(nullptr, s_null);    // [確認_異常系] - service の NULL 検索は NULL であること。
}

// 経路キー名 (src_addrN / dst_addrN / path_groupN) が 1..8 厳格判定と非数字・先頭ゼロ拒否を満たすことの確認
TEST(configSchemaTest, parsesPathKeysStrictly)
{
    // Arrange
    potr_internal_config_path_key_kind kind = (potr_internal_config_path_key_kind)0;
    size_t idx = 99U;

    // Pre-Assert

    // Act & Assert
    for (size_t n = 1U; n <= 8U; n++)
    {
        std::string s_key = "src_addr" + std::to_string(n);
        std::string d_key = "dst_addr" + std::to_string(n);
        std::string p_key = "path_group" + std::to_string(n);

        // [確認_正常系 回数=8] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_internal_config_schema_parse_path_key(s_key.c_str(), &kind, &idx));

        // [確認_正常系 回数=8] - kind が POTR_CONFIG_PATH_SRC_ADDR であること。
        EXPECT_EQ(POTR_CONFIG_PATH_SRC_ADDR, kind);
        EXPECT_EQ(n - 1U, idx); // [確認_正常系 回数=8] - idx が n - 1U と一致すること。

        // [確認_正常系 回数=8] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_internal_config_schema_parse_path_key(d_key.c_str(), &kind, &idx));

        // [確認_正常系 回数=8] - kind が POTR_CONFIG_PATH_DST_ADDR であること。
        EXPECT_EQ(POTR_CONFIG_PATH_DST_ADDR, kind);
        EXPECT_EQ(n - 1U, idx); // [確認_正常系 回数=8] - idx が n - 1U と一致すること。

        // [確認_正常系 回数=8] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_internal_config_schema_parse_path_key(p_key.c_str(), &kind, &idx));
        EXPECT_EQ(POTR_CONFIG_PATH_GROUP, kind); // [確認_正常系 回数=8] - kind が POTR_CONFIG_PATH_GROUP であること。
        EXPECT_EQ(n - 1U, idx);                  // [確認_正常系 回数=8] - idx が n - 1U と一致すること。
    }

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_config_schema_parse_path_key("src_addr0", &kind, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_config_schema_parse_path_key("src_addr9", &kind, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_config_schema_parse_path_key("dst_addr10", &kind, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_config_schema_parse_path_key("path_group0", &kind, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_config_schema_parse_path_key("path_group9", &kind, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_internal_config_schema_parse_path_key("src_addr01", &kind, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_internal_config_schema_parse_path_key("src_addr", &kind, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_internal_config_schema_parse_path_key("src_addr1a", &kind, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_internal_config_schema_parse_path_key("src_addr-1", &kind, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_internal_config_schema_parse_path_key("unknown_key", &kind, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_internal_config_schema_parse_path_key("", &kind, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, potr_internal_config_schema_parse_path_key(nullptr, &kind, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, potr_internal_config_schema_parse_path_key("src_addr1", nullptr, &idx));

    // [確認_異常系] - potr_internal_config_schema_parse_path_key() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, potr_internal_config_schema_parse_path_key("src_addr1", &kind, nullptr));
}

// 通信種別変換・種別ごとの項目/経路適用マトリクス・既定値初期化の整合性確認
TEST(configSchemaTest, checksTypeConversionApplicabilityAndDefaults)
{
    // Arrange
    potr_global_config global;
    potr_service_def service;

    // Pre-Assert

    // Act
    // [手順] - NULL 許容と既定値初期化、通信種別変換・適用判定を呼び出す。
    potr_internal_config_global_init_defaults(nullptr);
    potr_internal_config_service_init_defaults(nullptr, 1);
    potr_internal_config_global_init_defaults(&global);
    potr_internal_config_service_init_defaults(&service, 42);

    // Assert
    // [確認_正常系] - potr_internal_config_type_from_string() の戻り値が POTR_TYPE_UNICAST であること。
    EXPECT_EQ(POTR_TYPE_UNICAST, potr_internal_config_type_from_string("unicast"));

    // [確認_正常系] - potr_internal_config_type_from_string() の戻り値が POTR_TYPE_TCP_BIDIR であること。
    EXPECT_EQ(POTR_TYPE_TCP_BIDIR, potr_internal_config_type_from_string("tcp_bidir"));

    // [確認_正常系] - potr_internal_config_type_from_string() の戻り値が 0 であること。
    EXPECT_EQ((potr_type)0, potr_internal_config_type_from_string("UNICAST"));

    // [確認_正常系] - potr_internal_config_type_from_string() の戻り値が 0 であること。
    EXPECT_EQ((potr_type)0, potr_internal_config_type_from_string(nullptr));

    // [確認_正常系] - potr_internal_config_path_key_is_applicable() の戻り値が 0 であること。
    EXPECT_EQ(0, potr_internal_config_path_key_is_applicable(POTR_CONFIG_PATH_SRC_ADDR, POTR_TYPE_UNICAST_BIDIR_N1));

    // [確認_正常系] - potr_internal_config_path_key_is_applicable() の戻り値が 1 であること。
    EXPECT_EQ(1, potr_internal_config_path_key_is_applicable(POTR_CONFIG_PATH_DST_ADDR, POTR_TYPE_UNICAST_BIDIR_N1));

    // [確認_正常系] - potr_internal_config_path_key_is_applicable() の戻り値が 0 であること。
    EXPECT_EQ(0, potr_internal_config_path_key_is_applicable(POTR_CONFIG_PATH_DST_ADDR, POTR_TYPE_BROADCAST));

    // [確認_正常系] - potr_internal_config_path_key_is_applicable() の戻り値が 0 であること。
    EXPECT_EQ(0, potr_internal_config_path_key_is_applicable(POTR_CONFIG_PATH_GROUP, POTR_TYPE_UNICAST_RAW));

    // [確認_正常系] - potr_internal_config_path_key_is_applicable() の戻り値が 0 であること。
    EXPECT_EQ(0, potr_internal_config_path_key_is_applicable(POTR_CONFIG_PATH_GROUP, POTR_TYPE_MULTICAST_RAW));

    // [確認_正常系] - potr_internal_config_path_key_is_applicable() の戻り値が 0 であること。
    EXPECT_EQ(0, potr_internal_config_path_key_is_applicable(POTR_CONFIG_PATH_GROUP, POTR_TYPE_BROADCAST_RAW));

    // [確認_正常系] - potr_internal_config_path_key_is_applicable() の戻り値が 1 であること。
    EXPECT_EQ(1, potr_internal_config_path_key_is_applicable(POTR_CONFIG_PATH_GROUP, POTR_TYPE_TCP_BIDIR));

    // [確認_正常系] - potr_internal_config_type_is_applicable() の戻り値が 0 であること。
    EXPECT_EQ(0, potr_internal_config_type_is_applicable((potr_type)0, UINT32_MAX));
    int invalid_type = 99;

    // [確認_正常系] - 経路キー適用可否および範囲外通信種別が設計仕様の表と一致すること。
    EXPECT_EQ(0, potr_internal_config_type_is_applicable(static_cast<potr_type>(invalid_type), UINT32_MAX));

    EXPECT_EQ(256U, global.window_size);        // [確認_正常系] - global.window_size が 256U であること。
    EXPECT_EQ(1376U, global.max_payload);       // [確認_正常系] - global.max_payload が 1376U であること。
    EXPECT_EQ(65535U, global.max_message_size); // [確認_正常系] - global.max_message_size が 65535U であること。
    EXPECT_EQ(1024U, global.send_queue_depth);  // [確認_正常系] - global.send_queue_depth が 1024U であること。

    // [確認_正常系] - global.udp_receive_buffer_size が 4194304U であること。
    EXPECT_EQ(4194304U, global.udp_receive_buffer_size);
    EXPECT_EQ(42, service.service_id);   // [確認_正常系] - service.service_id が 42 であること。
    EXPECT_EQ(1U, service.ttl);          // [確認_正常系] - service.ttl が 1U であること。
    EXPECT_EQ(1024U, service.max_peers); // [確認_正常系] - service.max_peers が 1024U であること。

    // [確認_正常系] - service.reconnect_interval.control が POTR_TIME_CONTROL_VALUE であること。
    EXPECT_EQ(POTR_TIME_CONTROL_VALUE, service.reconnect_interval.control);

    // [確認_正常系] - service.reconnect_interval.value.tv_sec が 5 であること。
    EXPECT_EQ(5, service.reconnect_interval.value.tv_sec);

    // [確認_正常系] - service.reconnect_interval.value.tv_nsec が 0 であること。
    EXPECT_EQ(0, service.reconnect_interval.value.tv_nsec);

    // [確認_正常系] - service.connect_timeout.control が POTR_TIME_CONTROL_VALUE であること。
    EXPECT_EQ(POTR_TIME_CONTROL_VALUE, service.connect_timeout.control);

    // [確認_正常系] - service.connect_timeout.value.tv_sec が 10 であること。
    EXPECT_EQ(10, service.connect_timeout.value.tv_sec);

    // [確認_正常系] - service.connect_timeout.value.tv_nsec が 0 であること。
    EXPECT_EQ(0, service.connect_timeout.value.tv_nsec);

    // [確認_正常系] - global.udp_health_timeout.control が POTR_TIME_CONTROL_VALUE であること。
    EXPECT_EQ(POTR_TIME_CONTROL_VALUE, global.udp_health_timeout.control);

    // [確認_正常系] - global.udp_health_timeout.value.tv_sec が 10 であること。
    EXPECT_EQ(10, global.udp_health_timeout.value.tv_sec);

    // [確認_正常系] - global.tcp_health_timeout.control が POTR_TIME_CONTROL_VALUE であること。
    EXPECT_EQ(POTR_TIME_CONTROL_VALUE, global.tcp_health_timeout.control);

    // [確認_正常系] - global.tcp_health_timeout.value.tv_sec が 31 であること。
    EXPECT_EQ(31, global.tcp_health_timeout.value.tv_sec);

    // [確認_正常系] - global.close_timeout.control が POTR_TIME_CONTROL_VALUE であること。
    EXPECT_EQ(POTR_TIME_CONTROL_VALUE, global.close_timeout.control);

    // [確認_正常系] - global.close_timeout.value.tv_sec が 5 であること。
    EXPECT_EQ(5, global.close_timeout.value.tv_sec);

    // [確認_正常系] - global.close_timeout.value.tv_nsec が 0 であること。
    EXPECT_EQ(0, global.close_timeout.value.tv_nsec);

    // [確認_正常系] - global.reorder_timeout.control が POTR_TIME_CONTROL_INHERIT であること。(省略時は種別ごとの既定値を使うことの確認)
    EXPECT_EQ(POTR_TIME_CONTROL_INHERIT, global.reorder_timeout.control);

    // [確認_正常系] - service.health_interval.control が POTR_TIME_CONTROL_INHERIT であること。
    EXPECT_EQ(POTR_TIME_CONTROL_INHERIT, service.health_interval.control);

    // [確認_正常系] - service.health_timeout.control が POTR_TIME_CONTROL_INHERIT であること。
    EXPECT_EQ(POTR_TIME_CONTROL_INHERIT, service.health_timeout.control);

    // [確認_正常系] - service.group_failback.control が POTR_TIME_CONTROL_INHERIT であること。
    EXPECT_EQ(POTR_TIME_CONTROL_INHERIT, service.group_failback.control);

    // [確認_正常系] - global.group_key_renew_interval.value.tv_sec が 3600 であること。(省略時は 1 時間であることの確認)
    EXPECT_EQ(3600, global.group_key_renew_interval.value.tv_sec);

    // [確認_正常系] - service.group_key_renew_interval.control が POTR_TIME_CONTROL_INHERIT であること。
    EXPECT_EQ(POTR_TIME_CONTROL_INHERIT, service.group_key_renew_interval.control);
    EXPECT_EQ(POTR_AUTH_PSK, service.auth); // [確認_正常系] - service.auth が POTR_AUTH_PSK であること。
}

// 設定名のうち、実装済みの 11 種別だけを列挙値へ変換し、未実装の GROUP と綴りの違う名前を拒否することの確認 (AC-02)
TEST(configSchemaTest, accepts_only_implemented_type_names)
{
    // Arrange
    const std::vector<std::pair<const char *, potr_type>> implemented = {
        {"unicast_raw", POTR_TYPE_UNICAST_RAW},
        {"multicast_raw", POTR_TYPE_MULTICAST_RAW},
        {"broadcast_raw", POTR_TYPE_BROADCAST_RAW},
        {"unicast", POTR_TYPE_UNICAST},
        {"multicast", POTR_TYPE_MULTICAST},
        {"broadcast", POTR_TYPE_BROADCAST},
        {"unicast_bidir", POTR_TYPE_UNICAST_BIDIR},
        {"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1},
        {"tcp", POTR_TYPE_TCP},
        {"tcp_bidir", POTR_TYPE_TCP_BIDIR},
        {"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP}}; // [状態] - 実装済みの 11 種別の設定名と列挙値を用意する。

    // [状態] - 後続のフェーズで実装する GROUP の 6 種の設定名と、大文字の設定名を用意する。
    const std::vector<const char *> rejected = {"multicast_raw_group", "broadcast_raw_group", "unicast_group",
                                                "multicast_group",     "broadcast_group",     "tcp_group",
                                                "UNICAST_RAW_GROUP"};
    std::vector<potr_type> expected;
    std::vector<potr_type> converted;
    std::vector<potr_type> unknown;

    // Pre-Assert

    // Act
    for (const auto &entry : implemented)
    {
        expected.push_back(entry.second);

        // [手順] - 実装済みの設定名を指定して potr_internal_config_type_from_string() を呼び出す。
        converted.push_back(potr_internal_config_type_from_string(entry.first));
    }

    for (const char *name : rejected)
    {
        // [手順] - 未実装の設定名と大文字の設定名を指定して potr_internal_config_type_from_string() を呼び出す。
        unknown.push_back(potr_internal_config_type_from_string(name));
    }

    // Assert
    // [確認_正常系] - converted が expected と一致すること。(公開した列挙値へ変換することの確認)
    EXPECT_EQ(expected, converted);

    // [確認_正常系] - POTR_TYPE_UNICAST_RAW_GROUP が 11 であること。
    EXPECT_EQ(11, static_cast<int>(POTR_TYPE_UNICAST_RAW_GROUP));

    // [確認_異常系] - unknown のすべての要素が 0 であること。(未知の設定名として扱うことの確認)
    EXPECT_EQ(std::vector<potr_type>(rejected.size(), static_cast<potr_type>(0)), unknown);
}
