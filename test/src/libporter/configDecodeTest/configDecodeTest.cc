/**
 *******************************************************************************
 *  @file           configDecodeTest.cc
 *  @brief          設定 JSON の段階 2 (ルート・ID・重複キー) と段階 3 (全キー項目・種別/認証対応) の単体テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/11/24
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/macro.h>
#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>

#include <cJSON_JSONC.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <porter/protocol/config_check.h>
#include <porter/protocol/config_decode.h>
#include <porter/protocol/config_schema.h>
#include <porter/protocol/config_time.h>

#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{
struct decode_issue
{
    potr_config_issue_kind kind;
    int has_service_id;
    int64_t service_id;
    std::string key_path;
    std::string message;
    std::string expected;
};

struct decode_capture
{
    std::vector<decode_issue> issues;
    std::vector<int64_t> services;
    std::vector<potr_config_service_info> infos;
    std::vector<std::string> auth_key_paths;
    std::vector<std::string> auth_paths;
};

void on_decode_issue(const potr_config_issue *issue, void *user_data)
{
    auto *cap = static_cast<decode_capture *>(user_data);
    decode_issue item = {};
    item.kind = issue->kind;
    item.has_service_id = issue->has_service_id;
    item.service_id = issue->service_id;
    item.key_path = issue->key_path != nullptr ? issue->key_path : "";
    item.message = issue->message != nullptr ? issue->message : "";
    item.expected = issue->expected != nullptr ? issue->expected : "";
    cap->issues.push_back(item);
}

void on_decode_service(const potr_config_service_info *service, void *user_data)
{
    auto *cap = static_cast<decode_capture *>(user_data);
    cap->services.push_back(service->service_id);
    cap->infos.push_back(*service);
}

void on_decode_auth(const potr_config_file_ref *ref, void *user_data)
{
    auto *cap = static_cast<decode_capture *>(user_data);
    cap->auth_key_paths.emplace_back(ref->key_path != nullptr ? ref->key_path : "");
    cap->auth_paths.emplace_back(ref->path != nullptr ? ref->path : "");
}

cJSON *parse_jsonc(const std::string &text)
{
    cjson_app_jsonc_status status = CJSON_APP_JSONC_OK;
    size_t err_off = 0U;
    cJSON *root = cjson_app_cJSON_ParseJSONCWithLengthOpts(text.data(), text.size(), &status, &err_off);
    EXPECT_EQ(CJSON_APP_JSONC_OK, status);

    return root;
}

bool has_issue(const decode_capture &cap, potr_config_issue_kind kind, const std::string &path)
{
    for (const auto &it : cap.issues)
    {
        if (it.kind == kind && it.key_path == path)
        {
            return true;
        }
    }

    return false;
}

const decode_issue *find_issue(const decode_capture &cap, potr_config_issue_kind kind, const std::string &path)
{
    for (const auto &it : cap.issues)
    {
        if (it.kind == kind && it.key_path == path)
        {
            return &it;
        }
    }

    return nullptr;
}
} // namespace

// ルート非オブジェクト、未知/重複キー、global/services 型誤り、不正 ID、重複 ID 時のサービス本文スキップ確認
TEST(configDecodeTest, validatesStage2RootStructureCanonicalIdsAndDuplicates)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;

    // 1) ルート非オブジェクト
    cJSON *arr_root = parse_jsonc("[]");
    ASSERT_NE(nullptr, arr_root); // [状態確認] - arr_root が nullptr 以外であること。
    decode_capture cap1;
    potr_internal_config_reporter r1 = {};
    potr_internal_config_reporter_init(&r1, "root.jsonc", on_decode_issue, &cap1, 0);
    potr_internal_config_id_list ids1 = {};
    int ret1 = potr_internal_config_decode_root(arr_root, &r1, &ids1);
    cjson_app_cJSON_Delete(arr_root);

    // 2) ルートの未知キー、重複キー、不正 ID、非オブジェクト サービス、重複 ID
    const std::string bad_root_json = "{"
                                      "\"unknown_root\":1,"
                                      "\"global\":{},"
                                      "\"global\":{},"
                                      "\"services\":{"
                                      "  \"010\":{\"type\":\"unicast\"},"
                                      "  \"+1\":{\"type\":\"unicast\"},"
                                      "  \" 1\":{\"type\":\"unicast\"},"
                                      "  \"-0\":{\"type\":\"unicast\"},"
                                      "  \"9223372036854775808\":{\"type\":\"unicast\"},"
                                      "  \"1001\":123,"
                                      "  \"2002\":{\"bad_dup\":1,\"bad_dup\":2},"
                                      "  \"2002\":{\"unknown_inner\":1}"
                                      "}"
                                      "}";
    cJSON *bad_root = parse_jsonc(bad_root_json);
    ASSERT_NE(nullptr, bad_root); // [状態確認] - bad_root が nullptr 以外であること。
    decode_capture cap2;
    potr_internal_config_reporter r2 = {};
    potr_internal_config_reporter_init(&r2, "badroot.jsonc", on_decode_issue, &cap2, 0);
    int ret2 = potr_internal_config_decode_validate_all(bad_root, POTR_CONFIG_ROLE_ALL, on_decode_service,
                                                        on_decode_auth, &cap2, &r2);
    cjson_app_cJSON_Delete(bad_root);

    // 3) 正規の境界 ID (-9223372036854775808, 0, 9223372036854775807)
    const std::string min_max_json = "{\"services\":{"
                                     "\"-9223372036854775808\":{\"type\":\"unicast_bidir_n1\",\"dst_port\":5001},"
                                     "\"0\":{\"type\":\"unicast_bidir_n1\",\"dst_port\":5002},"
                                     "\"9223372036854775807\":{\"type\":\"unicast_bidir_n1\",\"dst_port\":5003}"
                                     "}}";
    cJSON *ok_root = parse_jsonc(min_max_json);
    ASSERT_NE(nullptr, ok_root); // [状態確認] - ok_root が nullptr 以外であること。
    decode_capture cap3;
    potr_internal_config_reporter r3 = {};
    potr_internal_config_reporter_init(&r3, "ok.jsonc", on_decode_issue, &cap3, 0);
    potr_internal_config_id_list ids3 = {};
    int ret3_root = potr_internal_config_decode_root(ok_root, &r3, &ids3);
    int ret3_all = potr_internal_config_decode_validate_all(ok_root, POTR_CONFIG_ROLE_ALL, on_decode_service,
                                                            on_decode_auth, &cap3, &r3);
    cjson_app_cJSON_Delete(ok_root);

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret1); // [確認_異常系] - ルート配列が拒否されること。

    // [確認_異常系] - cap1、POTR_CONFIG_ISSUE_TYPE_MISMATCH、"" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap1, POTR_CONFIG_ISSUE_TYPE_MISMATCH, ""));

    // [確認_異常系] - ルートに誤りのある設定に対する potr_internal_config_decode_validate_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret2);
    EXPECT_TRUE(cap2.services.empty()); // [確認_異常系] - ルート誤り時に on_service が呼ばれないこと。

    // [確認_異常系] - cap2、POTR_CONFIG_ISSUE_UNKNOWN_KEY、"/unknown_root" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap2, POTR_CONFIG_ISSUE_UNKNOWN_KEY, "/unknown_root"));

    // [確認_異常系] - cap2、POTR_CONFIG_ISSUE_DUPLICATE_KEY、"/global" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap2, POTR_CONFIG_ISSUE_DUPLICATE_KEY, "/global"));

    // [確認_異常系] - cap2、POTR_CONFIG_ISSUE_INVALID_SERVICE_ID、"/services/010" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap2, POTR_CONFIG_ISSUE_INVALID_SERVICE_ID, "/services/010"));

    // [確認_異常系] - cap2、POTR_CONFIG_ISSUE_INVALID_SERVICE_ID、"/services/+1" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap2, POTR_CONFIG_ISSUE_INVALID_SERVICE_ID, "/services/+1"));

    // [確認_異常系] - cap2、POTR_CONFIG_ISSUE_INVALID_SERVICE_ID、"/services/ 1" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap2, POTR_CONFIG_ISSUE_INVALID_SERVICE_ID, "/services/ 1"));

    // [確認_異常系] - cap2、POTR_CONFIG_ISSUE_INVALID_SERVICE_ID、"/services/-0" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap2, POTR_CONFIG_ISSUE_INVALID_SERVICE_ID, "/services/-0"));

    // [確認_異常系] - cap2、POTR_CONFIG_ISSUE_INVALID_SERVICE_ID、"/services/9223372036854775808" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap2, POTR_CONFIG_ISSUE_INVALID_SERVICE_ID, "/services/9223372036854775808"));
    const decode_issue *non_obj = find_issue(cap2, POTR_CONFIG_ISSUE_TYPE_MISMATCH, "/services/1001");
    ASSERT_NE(nullptr, non_obj);           // [確認_異常系] - non_obj が nullptr 以外であること。
    EXPECT_EQ(1, non_obj->has_service_id); // [確認_異常系] - non_obj->has_service_id が 1 であること。

    // [確認_異常系] - non_obj->service_id が 1001 であること。(正規 ID を持つ非オブジェクト サービスが has_service_id=1 で報告されることの確認)
    EXPECT_EQ(1001, non_obj->service_id);
    const decode_issue *dup_id = find_issue(cap2, POTR_CONFIG_ISSUE_DUPLICATE_KEY, "/services/2002");
    ASSERT_NE(nullptr, dup_id);           // [確認_異常系] - dup_id が nullptr 以外であること。
    EXPECT_EQ(1, dup_id->has_service_id); // [確認_異常系] - dup_id->has_service_id が 1 であること。
    EXPECT_EQ(2002, dup_id->service_id);  // [確認_異常系] - dup_id->service_id が 2002 であること。

    // [確認_異常系] - cap2、POTR_CONFIG_ISSUE_UNKNOWN_KEY、"/services/2002/unknown_inner" を指定した has_issue() の戻り値が false であること。(重複 ID 2002 の本文が検査されないことの確認)
    EXPECT_FALSE(has_issue(cap2, POTR_CONFIG_ISSUE_UNKNOWN_KEY, "/services/2002/unknown_inner"));

    // [確認_正常系] - 正規の境界 ID の設定に対する potr_internal_config_decode_root() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret3_root);

    // [確認_正常系] - 正規の境界 ID の設定に対する potr_internal_config_decode_validate_all() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret3_all);
    ASSERT_EQ(3U, ids3.count);         // [確認_正常系] - ids3.count が 3 であること。
    EXPECT_EQ(INT64_MIN, ids3.ids[0]); // [確認_正常系] - ids3.ids[0] が INT64_MIN であること。
    EXPECT_EQ(0, ids3.ids[1]);         // [確認_正常系] - ids3.ids[1] が 0 であること。
    EXPECT_EQ(INT64_MAX, ids3.ids[2]); // [確認_正常系] - ids3.ids[2] が INT64_MAX であること。

    // [確認_正常系] - cap3.services.size() の戻り値が 3 であること。(境界値 INT64_MIN、0、INT64_MAX がファイル順で返ることの確認)
    EXPECT_EQ(cap3.services.size(), 3U);
    cplat_free(ids3.ids);
}

// 時間文字列の十進数変換がナノ秒単位で正確であり、不正値で出力を変更しないことの確認
TEST(configDecodeTest, parsesExactTimespanConfigLiterals)
{
    cplat_timespan value = {17, 23};

    // [確認_正常系] - "1.000000001s" を指定した potr_internal_config_parse_timespan() の戻り値が POTR_INTERNAL_CONFIG_TIME_PARSE_OK であること。
    EXPECT_EQ(POTR_INTERNAL_CONFIG_TIME_PARSE_OK, potr_internal_config_parse_timespan("1.000000001s", &value));
    EXPECT_EQ(1, value.tv_sec);  // [確認_正常系] - "1.000000001s" を変換した後の value.tv_sec が 1 であること。
    EXPECT_EQ(1, value.tv_nsec); // [確認_正常系] - "1.000000001s" を変換した後の value.tv_nsec が 1 であること。

    // [確認_正常系] - "1.234567ms" を指定した potr_internal_config_parse_timespan() の戻り値が POTR_INTERNAL_CONFIG_TIME_PARSE_OK であること。
    EXPECT_EQ(POTR_INTERNAL_CONFIG_TIME_PARSE_OK, potr_internal_config_parse_timespan("1.234567ms", &value));
    EXPECT_EQ(0, value.tv_sec); // [確認_正常系] - "1.234567ms" を変換した後の value.tv_sec が 0 であること。

    // [確認_正常系] - "1.234567ms" を変換した後の value.tv_nsec が 1234567 であること。
    EXPECT_EQ(1234567, value.tv_nsec);

    // [確認_正常系] - "1.234us" を指定した potr_internal_config_parse_timespan() の戻り値が POTR_INTERNAL_CONFIG_TIME_PARSE_OK であること。
    EXPECT_EQ(POTR_INTERNAL_CONFIG_TIME_PARSE_OK, potr_internal_config_parse_timespan("1.234us", &value));
    EXPECT_EQ(0, value.tv_sec);     // [確認_正常系] - "1.234us" を変換した後の value.tv_sec が 0 であること。
    EXPECT_EQ(1234, value.tv_nsec); // [確認_正常系] - "1.234us" を変換した後の value.tv_nsec が 1234 であること。

    // [確認_正常系] - "1001ns" を指定した potr_internal_config_parse_timespan() の戻り値が POTR_INTERNAL_CONFIG_TIME_PARSE_OK であること。
    EXPECT_EQ(POTR_INTERNAL_CONFIG_TIME_PARSE_OK, potr_internal_config_parse_timespan("1001ns", &value));
    EXPECT_EQ(0, value.tv_sec);     // [確認_正常系] - "1001ns" を変換した後の value.tv_sec が 0 であること。
    EXPECT_EQ(1001, value.tv_nsec); // [確認_正常系] - "1001ns" を変換した後の value.tv_nsec が 1001 であること。

    // [確認_正常系] - "18446744073709551616ns" を指定した potr_internal_config_parse_timespan() の戻り値が POTR_INTERNAL_CONFIG_TIME_PARSE_OK であること。
    EXPECT_EQ(POTR_INTERNAL_CONFIG_TIME_PARSE_OK,
              potr_internal_config_parse_timespan("18446744073709551616ns", &value));

    // [確認_正常系] - "18446744073709551616ns" を変換した後の value.tv_sec が 18446744073 であること。
    EXPECT_EQ(18446744073LL, value.tv_sec);

    // [確認_正常系] - "18446744073709551616ns" を変換した後の value.tv_nsec が 709551616 であること。
    EXPECT_EQ(709551616, value.tv_nsec);

    // [確認_正常系] - "9223372036854775807.000000001s" を指定した potr_internal_config_parse_timespan() の戻り値が POTR_INTERNAL_CONFIG_TIME_PARSE_OK であること。
    EXPECT_EQ(POTR_INTERNAL_CONFIG_TIME_PARSE_OK,
              potr_internal_config_parse_timespan("9223372036854775807.000000001s", &value));

    // [確認_正常系] - "9223372036854775807.000000001s" を変換した後の value.tv_sec が INT64_MAX であること。
    EXPECT_EQ(INT64_MAX, value.tv_sec);

    // [確認_正常系] - "9223372036854775807.000000001s" を変換した後の value.tv_nsec が 1 であること。
    EXPECT_EQ(1, value.tv_nsec);

    // [確認_正常系] - "0.000000000000000000000000000000s" を指定した potr_internal_config_parse_timespan() の戻り値が POTR_INTERNAL_CONFIG_TIME_PARSE_OK であること。
    EXPECT_EQ(POTR_INTERNAL_CONFIG_TIME_PARSE_OK,
              potr_internal_config_parse_timespan("0.000000000000000000000000000000s", &value));

    // [確認_正常系] - "0.000000000000000000000000000000s" を変換した後の value.tv_sec が 0 であること。
    EXPECT_EQ(0, value.tv_sec);

    // [確認_正常系] - "0.000000000000000000000000000000s" を変換した後の value.tv_nsec が 0 であること。
    EXPECT_EQ(0, value.tv_nsec);

    // [確認_正常系] - "infinity" を指定した potr_internal_config_parse_timespan() の戻り値が POTR_INTERNAL_CONFIG_TIME_PARSE_OK であること。
    EXPECT_EQ(POTR_INTERNAL_CONFIG_TIME_PARSE_OK, potr_internal_config_parse_timespan("infinity", &value));
    EXPECT_EQ(0, value.tv_sec);   // [確認_正常系] - "infinity" を変換した後の value.tv_sec が 0 であること。
    EXPECT_EQ(-1, value.tv_nsec); // [確認_正常系] - "infinity" を変換した後の value.tv_nsec が -1 であること。
}

TEST(configDecodeTest, rejectsInvalidTimespanConfigLiteralsWithoutChangingOutput)
{
    const char *invalid_values[] = {"",
                                    "1",
                                    ".5s",
                                    "1.s",
                                    "1.2.3s",
                                    "1e3s",
                                    " 1s",
                                    "1s ",
                                    "-1s",
                                    "1.0000000001s",
                                    "1.0000000000001ms",
                                    "1.1ns",
                                    "9223372036854775808s",
                                    "999999999999999999999999999999999999999999999999999999999999s"};
    size_t i;

    for (i = 0U; i < CPLAT_COUNTOF(invalid_values); i++)
    {
        cplat_timespan value = {29, 31};
        potr_internal_config_time_parse_result expected = POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID;
        potr_internal_config_time_parse_result actual;

        if (strcmp(invalid_values[i], "9223372036854775808s") == 0 ||
            (invalid_values[i][0] == '9' && strlen(invalid_values[i]) > 30U))
        {
            expected = POTR_INTERNAL_CONFIG_TIME_PARSE_OUT_OF_RANGE;
        }

        actual = potr_internal_config_parse_timespan(invalid_values[i], &value);

        // [確認_異常系 回数=14] - actual が expected と一致すること。(不正値は INVALID、範囲外は OUT_OF_RANGE として拒否することの確認)
        EXPECT_EQ(expected, actual) << invalid_values[i];

        // [確認_異常系 回数=14] - 不正値の変換後も value.tv_sec が 29 のままであること。(出力を変更しないことの確認)
        EXPECT_EQ(29, value.tv_sec) << invalid_values[i];

        // [確認_異常系 回数=14] - 不正値の変換後も value.tv_nsec が 31 のままであること。(出力を変更しないことの確認)
        EXPECT_EQ(31, value.tv_nsec) << invalid_values[i];
    }

    cplat_timespan value = {37, 41};

    // [確認_異常系] - nullptr を指定した potr_internal_config_parse_timespan() の戻り値が POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID であること。
    EXPECT_EQ(POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID, potr_internal_config_parse_timespan(nullptr, &value));

    // [確認_異常系] - "1s" と nullptr の出力先を指定した potr_internal_config_parse_timespan() の戻り値が POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID であること。
    EXPECT_EQ(POTR_INTERNAL_CONFIG_TIME_PARSE_INVALID, potr_internal_config_parse_timespan("1s", nullptr));

    // [確認_異常系] - 不正値の変換後も value.tv_sec が 37 のままであること。(出力を変更しないことの確認)
    EXPECT_EQ(37, value.tv_sec);

    // [確認_異常系] - 不正値の変換後も value.tv_nsec が 41 のままであること。(出力を変更しないことの確認)
    EXPECT_EQ(41, value.tv_nsec);
}

namespace
{

/** 設定ファイルの reorder_timeout の書き方と、構造体へ保存される内容の組です。 */
struct ReorderTimeoutTextParam
{
    const char *name;
    const char *member; /**< global に書く要素。省略は空。 */
    int64_t expected_ns;
    potr_time_control expected_control;
    int expected_ret;
};

void PrintTo(const ReorderTimeoutTextParam &, std::ostream *);
void PrintTo(const ReorderTimeoutTextParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", expected_control: " << static_cast<int>(p.expected_control)
        << ", expected_ret: " << p.expected_ret;
}

} // namespace

class configDecodeReorderTimeoutTest : public TestWithParam<ReorderTimeoutTextParam>
{
};

// 設定ファイルの reorder_timeout が、省略と "inherit" では種別ごとの既定値を表し、"0s" と値では指定した時間になることの確認 (AC-10)
TEST_P(configDecodeReorderTimeoutTest, distinguishes_omission_from_zero)
{
    // Arrange
    const ReorderTimeoutTextParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    const std::string json = std::string("{\"global\":{") + param.member +
                             "},\"services\":{\"1001\":{\"type\":\"unicast_raw\",\"src_addr1\":\"127.0.0.1\","
                             "\"dst_addr1\":\"127.0.0.1\",\"dst_port\":5001}}}";
    cJSON *root = parse_jsonc(json);
    ASSERT_NE(nullptr, root); // [状態確認] - root が nullptr 以外であること。
    potr_global_config global = {};
    potr_internal_config_service service = {};
    decode_capture cap;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "reorder.jsonc", on_decode_issue, &cap, 0);

    // Pre-Assert

    // Act
    // [手順] - reorder_timeout を param.member の書き方で指定した設定をデコードする。
    int ret =
        potr_internal_config_decode_target_service(root, 1001, POTR_CONFIG_ROLE_ALL, 0U, &global, &service, &reporter);
    cjson_app_cJSON_Delete(root);

    // Assert
    EXPECT_EQ(param.expected_ret, ret); // [確認_正常系] - 戻り値が param.expected_ret であること。

    if (param.expected_ret == POTR_OK)
    {
        // [確認_正常系] - global.reorder_timeout.control が param.expected_control であること。
        EXPECT_EQ(param.expected_control, global.reorder_timeout.control);

        // [確認_正常系] - global.reorder_timeout.value が param.expected_ns ナノ秒であること。
        EXPECT_EQ(param.expected_ns,
                  global.reorder_timeout.value.tv_sec * 1000000000 + global.reorder_timeout.value.tv_nsec);
    }
}

INSTANTIATE_TEST_SUITE_P(
    Texts, configDecodeReorderTimeoutTest,
    Values(ReorderTimeoutTextParam{"omitted", "", 0, POTR_TIME_CONTROL_INHERIT, POTR_OK},
           ReorderTimeoutTextParam{"inherit", "\"reorder_timeout\":\"inherit\"", 0, POTR_TIME_CONTROL_INHERIT, POTR_OK},
           ReorderTimeoutTextParam{"zero", "\"reorder_timeout\":\"0s\"", 0, POTR_TIME_CONTROL_VALUE, POTR_OK},
           ReorderTimeoutTextParam{"value", "\"reorder_timeout\":\"25ms\"", 25000000, POTR_TIME_CONTROL_VALUE, POTR_OK},
           ReorderTimeoutTextParam{"disabled", "\"reorder_timeout\":\"disabled\"", 0, POTR_TIME_CONTROL_VALUE,
                                   POTR_ERR_INVALID_CONFIG}),
    [](const TestParamInfo<ReorderTimeoutTextParam> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** 設定ファイルの group_key_renew_interval の書き方と、実効の周期または誤りの組です。 */
struct GroupKeyRenewTextParam
{
    const char *name;
    const char *global_item;  /**< global に書く要素。省略は空。 */
    const char *service_item; /**< サービスに書く要素。先頭にコンマを付ける。省略は空。 */
    const char *type;         /**< 通信種別の設定名。 */
    const char *key_path;     /**< 誤りを報告する位置。誤りを期待しない場合は nullptr。 */
    int64_t expected_sec;     /**< 実効の周期 [秒]。control が POTR_TIME_CONTROL_VALUE の場合だけ使う。 */
    potr_time_control expected_control;
    int uses_certificate; /**< 証明書方式なら 1、事前共有鍵方式なら 0。 */
};

void PrintTo(const GroupKeyRenewTextParam &, std::ostream *);
void PrintTo(const GroupKeyRenewTextParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", expected_sec: " << p.expected_sec
        << ", expected_control: " << static_cast<int>(p.expected_control);
}

} // namespace

class configDecodeGroupKeyRenewTest : public TestWithParam<GroupKeyRenewTextParam>
{
};

// AC-02: 設定ファイルの group_key_renew_interval の既定値、値、継承、無効と、値の誤りと対象外の場所を拒むことの確認
// potr-req: id=POTR-CONFIG-FUNC-024; uuid=f3dbe17e-9f48-47cb-8f2d-dbe03b68a706
TEST_P(configDecodeGroupKeyRenewTest, resolves_or_rejects_the_interval)
{
    // Arrange
    const GroupKeyRenewTextParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    const std::string auth = (param.uses_certificate != 0)
                                 ? ",\"auth\":\"cert\",\"cert_file\":\"cert.pem\",\"key_file\":\"key.pem\","
                                   "\"ca_file\":\"ca.pem\",\"peer_names\":[\"porter.test\"]"
                                 : "";
    std::string address = ",\"dst_addr1\":\"127.0.0.1\"";

    if (std::string(param.type).find("multicast") != std::string::npos)
    {
        address = ",\"multicast_group\":\"239.0.0.1\"";
    }
    else if (std::string(param.type).find("broadcast") != std::string::npos)
    {
        address = ",\"broadcast_addr\":\"127.255.255.255\"";
    }

    // [状態] - param の書き方で周期を指定した設定を用意する。
    cJSON *root =
        parse_jsonc(std::string("{\"global\":{") + param.global_item + "},\"services\":{\"1001\":{\"type\":\"" +
                    param.type + "\",\"src_addr1\":\"127.0.0.1\",\"src_port\":5002,\"dst_port\":5001" + address + auth +
                    param.service_item + "}}}");
    ASSERT_NE(nullptr, root); // [状態確認] - root が nullptr 以外であること。
    potr_global_config global = {};
    potr_internal_config_service service = {};
    decode_capture cap;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "renew.jsonc", on_decode_issue, &cap, 0);

    // Pre-Assert

    // Act
    // [手順] - 設定をデコードし、実効の周期を求める。
    const int ret =
        potr_internal_config_decode_target_service(root, 1001, POTR_CONFIG_ROLE_ALL, 0U, &global, &service, &reporter);
    const potr_time_setting interval =
        potr_internal_config_resolve_group_key_renew_interval(&service.definition, &global);
    cjson_app_cJSON_Delete(root);

    // Assert
    // [確認_正常系 回数=PARAM] - 誤りを期待しない場合だけ、戻り値が POTR_OK であること。
    EXPECT_EQ((param.key_path == nullptr) ? POTR_OK : POTR_ERR_INVALID_CONFIG, ret);

    // [確認_正常系 回数=PARAM] - 誤りの数が、誤りを期待しない場合は 0、期待する場合は 1 であること。
    ASSERT_EQ((param.key_path == nullptr) ? 0U : 1U, cap.issues.size());

    if (param.key_path != nullptr)
    {
        EXPECT_EQ(param.key_path, cap.issues[0].key_path); // [確認_異常系] - 誤りの位置が param.key_path であること。
    }
    else
    {
        // [確認_正常系] - 実効の周期の制御が param.expected_control であること。
        EXPECT_EQ(param.expected_control, interval.control);

        // [確認_正常系] - 値を使う場合の実効の周期が param.expected_sec 秒であること。
        EXPECT_EQ(param.expected_sec, (interval.control == POTR_TIME_CONTROL_VALUE) ? interval.value.tv_sec : 0);
        potr_internal_config_service_dispose(&service);
    }
}

INSTANTIATE_TEST_SUITE_P(
    Texts, configDecodeGroupKeyRenewTest,
    Values(GroupKeyRenewTextParam{"omitted", "", "", "multicast", nullptr, 3600, POTR_TIME_CONTROL_VALUE, 1},
           GroupKeyRenewTextParam{"global_value", "\"group_key_renew_interval\":\"1800s\"", "", "broadcast", nullptr,
                                  1800, POTR_TIME_CONTROL_VALUE, 1},
           GroupKeyRenewTextParam{"global_disabled", "\"group_key_renew_interval\":\"disabled\"", "", "multicast_raw",
                                  nullptr, 0, POTR_TIME_CONTROL_DISABLED, 1},
           GroupKeyRenewTextParam{"service_value", "\"group_key_renew_interval\":\"1800s\"",
                                  ",\"group_key_renew_interval\":\"45s\"", "broadcast_raw", nullptr, 45,
                                  POTR_TIME_CONTROL_VALUE, 1},
           GroupKeyRenewTextParam{"service_disabled", "", ",\"group_key_renew_interval\":\"disabled\"", "multicast",
                                  nullptr, 0, POTR_TIME_CONTROL_DISABLED, 1},
           GroupKeyRenewTextParam{"service_inherit", "\"group_key_renew_interval\":\"1800s\"",
                                  ",\"group_key_renew_interval\":\"inherit\"", "multicast", nullptr, 1800,
                                  POTR_TIME_CONTROL_VALUE, 1},
           GroupKeyRenewTextParam{"global_zero", "\"group_key_renew_interval\":\"0s\"", "", "multicast",
                                  "/global/group_key_renew_interval", 0, POTR_TIME_CONTROL_VALUE, 1},
           GroupKeyRenewTextParam{"global_infinity", "\"group_key_renew_interval\":\"infinity\"", "", "multicast",
                                  "/global/group_key_renew_interval", 0, POTR_TIME_CONTROL_VALUE, 1},
           GroupKeyRenewTextParam{"global_inherit", "\"group_key_renew_interval\":\"inherit\"", "", "multicast",
                                  "/global/group_key_renew_interval", 0, POTR_TIME_CONTROL_VALUE, 1},
           GroupKeyRenewTextParam{"service_zero", "", ",\"group_key_renew_interval\":\"0s\"", "multicast",
                                  "/services/1001/group_key_renew_interval", 0, POTR_TIME_CONTROL_VALUE, 1},
           GroupKeyRenewTextParam{"service_infinity", "", ",\"group_key_renew_interval\":\"infinity\"", "multicast",
                                  "/services/1001/group_key_renew_interval", 0, POTR_TIME_CONTROL_VALUE, 1},
           GroupKeyRenewTextParam{"not_one_to_many", "", ",\"group_key_renew_interval\":\"45s\"", "unicast",
                                  "/services/1001/group_key_renew_interval", 0, POTR_TIME_CONTROL_VALUE, 1},
           GroupKeyRenewTextParam{"not_certificate", "", ",\"group_key_renew_interval\":\"45s\"", "multicast",
                                  "/services/1001/group_key_renew_interval", 0, POTR_TIME_CONTROL_VALUE, 0}),
    [](const TestParamInfo<GroupKeyRenewTextParam> &param_info) { return std::string(param_info.param.name); });

// global と service の時間設定制御文字列と正確な時間幅が構造体へ保存されることの確認
TEST(configDecodeTest, decodesTimeControlsAndExactValues)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const std::string json = "{"
                             "\"global\":{"
                             "  \"udp_health_interval\":\"1ns\","
                             "  \"udp_health_timeout\":\"disabled\","
                             "  \"tcp_health_interval\":\"1s\","
                             "  \"tcp_health_timeout\":\"disabled\","
                             "  \"close_timeout\":\"0ns\","
                             "  \"reorder_timeout\":\"1.5s\","
                             "  \"flow_control_request_interval\":\"10ms\","
                             "  \"flow_control_request_lifetime\":\"20ms\","
                             "  \"flow_control_grace\":\"30ms\""
                             "},"
                             "\"services\":{"
                             "  \"1001\":{"
                             "    \"type\":\"tcp\","
                             "    \"src_addr1\":\"127.0.0.1\","
                             "    \"dst_addr1\":\"127.0.0.1\","
                             "    \"dst_port\":5001,"
                             "    \"pack_wait\":\"0ns\","
                             "    \"health_interval\":\"disabled\","
                             "    \"health_timeout\":\"disabled\","
                             "    \"reconnect_interval\":\"disabled\","
                             "    \"connect_timeout\":\"os-default\","
                             "    \"group_failback\":\"inherit\""
                             "  }"
                             "}"
                             "}";
    cJSON *root = parse_jsonc(json);
    ASSERT_NE(nullptr, root); // [状態確認] - root が nullptr 以外であること。
    potr_global_config global = {};
    potr_internal_config_service service = {};
    decode_capture cap;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "time.jsonc", on_decode_issue, &cap, 0);

    // Pre-Assert

    // Act
    // [手順] - "disabled"、"inherit"、"os-default" と ns/ms/s の値を持つ設定をデコードする。
    int ret =
        potr_internal_config_decode_target_service(root, 1001, POTR_CONFIG_ROLE_ALL, 0U, &global, &service, &reporter);
    cjson_app_cJSON_Delete(root);

    // Assert
    // [確認_正常系] - potr_internal_config_decode_target_service() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret);

    // [確認_正常系] - global.udp_health_interval.control が POTR_TIME_CONTROL_VALUE であること。
    EXPECT_EQ(POTR_TIME_CONTROL_VALUE, global.udp_health_interval.control);

    // [確認_正常系] - global.udp_health_interval.value.tv_sec が 0 であること。
    EXPECT_EQ(0, global.udp_health_interval.value.tv_sec);

    // [確認_正常系] - global.udp_health_interval.value.tv_nsec が 1 であること。
    EXPECT_EQ(1, global.udp_health_interval.value.tv_nsec);

    // [確認_正常系] - global.udp_health_timeout.control が POTR_TIME_CONTROL_DISABLED であること。
    EXPECT_EQ(POTR_TIME_CONTROL_DISABLED, global.udp_health_timeout.control);

    // [確認_正常系] - global.reorder_timeout.control が POTR_TIME_CONTROL_VALUE であること。
    EXPECT_EQ(POTR_TIME_CONTROL_VALUE, global.reorder_timeout.control);

    // [確認_正常系] - global.reorder_timeout.value.tv_sec が 1 であること。
    EXPECT_EQ(1, global.reorder_timeout.value.tv_sec);

    // [確認_正常系] - global.reorder_timeout.value.tv_nsec が 500000000 であること。
    EXPECT_EQ(500000000, global.reorder_timeout.value.tv_nsec);

    // [確認_正常系] - service.definition.health_interval.control が POTR_TIME_CONTROL_DISABLED であること。
    EXPECT_EQ(POTR_TIME_CONTROL_DISABLED, service.definition.health_interval.control);

    // [確認_正常系] - service.definition.health_timeout.control が POTR_TIME_CONTROL_DISABLED であること。
    EXPECT_EQ(POTR_TIME_CONTROL_DISABLED, service.definition.health_timeout.control);

    // [確認_正常系] - service.definition.reconnect_interval.control が POTR_TIME_CONTROL_DISABLED であること。
    EXPECT_EQ(POTR_TIME_CONTROL_DISABLED, service.definition.reconnect_interval.control);

    // [確認_正常系] - service.definition.connect_timeout.control が POTR_TIME_CONTROL_OS_DEFAULT であること。
    EXPECT_EQ(POTR_TIME_CONTROL_OS_DEFAULT, service.definition.connect_timeout.control);

    // [確認_正常系] - service.definition.group_failback.control が POTR_TIME_CONTROL_INHERIT であること。
    EXPECT_EQ(POTR_TIME_CONTROL_INHERIT, service.definition.group_failback.control);

    // [確認_正常系] - cap.issues.empty() の戻り値が true であること。(各制御値と ns 精度の時間幅が保存され、誤りが報告されないことの確認)
    EXPECT_TRUE(cap.issues.empty());
    potr_internal_config_service_dispose(&service);
}

// なくした項目名を global とサービスのどちらに書いても、未知のキーの設定エラーになることの確認
TEST(configDecodeTest, removedKeysAreReportedAsUnknown)
{
    // Arrange
    // [状態] - なくした 2 つの項目と、前の名前の tcp_close_timeout を用意する。
    NiceMock<Mock_cplat> mock_cplat;
    const std::string values[3] = {"\"flow_control_monitored_receiver_count\":4", "\"flow_control_feedback_percent\":5",
                                   "\"tcp_close_timeout\":\"5s\""};
    const std::string names[3] = {"flow_control_monitored_receiver_count", "flow_control_feedback_percent",
                                  "tcp_close_timeout"};
    int ret_global[3] = {};
    int ret_service[3] = {};
    bool unknown_global[3] = {};
    bool unknown_service[3] = {};

    // Pre-Assert

    // Act
    // [手順] - 3 つの項目を、global とサービスのそれぞれに 1 つずつ書いた設定を検証する。
    for (size_t i = 0U; i < 3U; i++)
    {
        const std::string service =
            "\"type\":\"multicast\",\"multicast_group\":\"239.0.0.1\",\"src_addr1\":\"127.0.0.1\","
            "\"dst_port\":5001";
        cJSON *root_global = parse_jsonc("{\"global\":{" + values[i] + "},\"services\":{\"1\":{" + service + "}}}");
        cJSON *root_service = parse_jsonc("{\"services\":{\"1\":{" + service + "," + values[i] + "}}}");
        decode_capture cap_global;
        decode_capture cap_service;
        potr_internal_config_reporter reporter_global = {};
        potr_internal_config_reporter reporter_service = {};
        potr_internal_config_reporter_init(&reporter_global, "g.jsonc", on_decode_issue, &cap_global, 0);
        potr_internal_config_reporter_init(&reporter_service, "s.jsonc", on_decode_issue, &cap_service, 0);
        ret_global[i] = potr_internal_config_decode_validate_all(root_global, POTR_CONFIG_ROLE_ALL, nullptr, nullptr,
                                                                 &cap_global, &reporter_global);
        ret_service[i] = potr_internal_config_decode_validate_all(root_service, POTR_CONFIG_ROLE_ALL, nullptr, nullptr,
                                                                  &cap_service, &reporter_service);
        unknown_global[i] = has_issue(cap_global, POTR_CONFIG_ISSUE_UNKNOWN_KEY, "/global/" + names[i]);
        unknown_service[i] = has_issue(cap_service, POTR_CONFIG_ISSUE_UNKNOWN_KEY, "/services/1/" + names[i]);
        cjson_app_cJSON_Delete(root_global);
        cjson_app_cJSON_Delete(root_service);
    }

    // Assert
    for (size_t i = 0U; i < 3U; i++)
    {
        SCOPED_TRACE(names[i]);

        // [確認_異常系 回数=3] - global に書いた場合に POTR_ERR_INVALID_CONFIG であること。
        EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret_global[i]);
        EXPECT_TRUE(unknown_global[i]); // [確認_異常系 回数=3] - global の未知のキーとして報告すること。

        // [確認_異常系 回数=3] - サービスに書いた場合に POTR_ERR_INVALID_CONFIG であること。
        EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret_service[i]);
        EXPECT_TRUE(unknown_service[i]); // [確認_異常系 回数=3] - サービスの未知のキーとして報告すること。
    }
}

// Q062 の契約どおり health_timeout、connect_timeout、group_failback の 0s が拒否されることの確認
TEST(configDecodeTest, rejectsZeroTimeoutAndGroupFailbackValues)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const std::string global_json = "{\"global\":{\"udp_health_timeout\":\"0s\"}}";
    const std::string service_json =
        "{\"services\":{\"1001\":{"
        "\"type\":\"tcp\",\"src_addr1\":\"127.0.0.1\",\"dst_addr1\":\"127.0.0.1\",\"dst_port\":5001,"
        "\"health_timeout\":\"0s\",\"connect_timeout\":\"0s\",\"group_failback\":\"0s\"}}}";

    // [手順] - global/service の timeout と failback に "0s" を指定して設定検査を行う。
    cJSON *global_root = parse_jsonc(global_json);
    decode_capture global_cap;
    potr_internal_config_reporter global_reporter = {};
    potr_internal_config_reporter_init(&global_reporter, "global-zero.jsonc", on_decode_issue, &global_cap, 0);
    int global_ret = potr_internal_config_decode_validate_all(global_root, POTR_CONFIG_ROLE_ALL, nullptr, nullptr,
                                                              &global_cap, &global_reporter);
    cjson_app_cJSON_Delete(global_root);

    cJSON *service_root = parse_jsonc(service_json);
    decode_capture service_cap;
    potr_internal_config_reporter service_reporter = {};
    potr_internal_config_reporter_init(&service_reporter, "service-zero.jsonc", on_decode_issue, &service_cap, 0);
    int service_ret = potr_internal_config_decode_validate_all(service_root, POTR_CONFIG_ROLE_ALL, nullptr, nullptr,
                                                               &service_cap, &service_reporter);
    cjson_app_cJSON_Delete(service_root);

    // Assert
    // [確認_異常系] - global の 0s を指定した potr_internal_config_decode_validate_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, global_ret);

    // [確認_異常系] - global_cap、POTR_CONFIG_ISSUE_OUT_OF_RANGE、"/global/udp_health_timeout" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(global_cap, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/udp_health_timeout"));

    // [確認_異常系] - service の 0s を指定した potr_internal_config_decode_validate_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, service_ret);

    // [確認_異常系] - service_cap、POTR_CONFIG_ISSUE_OUT_OF_RANGE、"/services/1001/health_timeout" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(service_cap, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/services/1001/health_timeout"));

    // [確認_異常系] - service_cap、POTR_CONFIG_ISSUE_OUT_OF_RANGE、"/services/1001/connect_timeout" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(service_cap, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/services/1001/connect_timeout"));

    // [確認_異常系] - service_cap、POTR_CONFIG_ISSUE_OUT_OF_RANGE、"/services/1001/group_failback" を指定した has_issue() の戻り値が true であること。(4 項目の 0s が OUT_OF_RANGE として拒否されることの確認)
    EXPECT_TRUE(has_issue(service_cap, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/services/1001/group_failback"));
}

// 設定ファイルで、GROUP の監視の期限が間隔以下の設定を拒否することの確認 (AC-03)
TEST(configDecodeTest, rejectsGroupHealthTimeoutNotLongerThanInterval)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const std::string head = "{\"services\":{\"1001\":{\"type\":\"unicast_raw_group\",\"port\":5001,"
                             "\"members\":{\"1\":{\"addr1\":\"127.0.1.1\"},\"2\":{\"addr1\":\"127.0.1.2\"}},"
                             "\"health_interval\":\"3s\",\"health_timeout\":\"";
    cJSON *equal_root = parse_jsonc(head + "3s\"}}}");
    cJSON *longer_root = parse_jsonc(head + "3.001s\"}}}");
    ASSERT_NE(nullptr, equal_root);  // [状態確認] - equal_root が nullptr 以外であること。
    ASSERT_NE(nullptr, longer_root); // [状態確認] - longer_root が nullptr 以外であること。

    // [状態] - 間隔 3s に対し、期限が 3s と 3.001s の unicast_raw_group の設定を用意する。
    decode_capture equal_cap;
    decode_capture longer_cap;
    potr_internal_config_reporter equal_reporter = {};
    potr_internal_config_reporter longer_reporter = {};
    potr_internal_config_reporter_init(&equal_reporter, "equal.jsonc", on_decode_issue, &equal_cap, 0);
    potr_internal_config_reporter_init(&longer_reporter, "longer.jsonc", on_decode_issue, &longer_cap, 0);

    // Pre-Assert

    // Act
    // [手順] - 期限が 3s の設定で potr_internal_config_decode_validate_all() を呼び出す。
    int equal_ret = potr_internal_config_decode_validate_all(equal_root, POTR_CONFIG_ROLE_ALL, nullptr, nullptr,
                                                             &equal_cap, &equal_reporter);

    // [手順] - 期限が 3.001s の設定で potr_internal_config_decode_validate_all() を呼び出す。
    int longer_ret = potr_internal_config_decode_validate_all(longer_root, POTR_CONFIG_ROLE_ALL, nullptr, nullptr,
                                                              &longer_cap, &longer_reporter);
    cjson_app_cJSON_Delete(equal_root);
    cjson_app_cJSON_Delete(longer_root);

    // Assert
    // [確認_異常系] - 期限が 3s の potr_internal_config_decode_validate_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, equal_ret);

    // [確認_異常系] - equal_cap、POTR_CONFIG_ISSUE_CONSTRAINT、"/services/1001/health_timeout" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(equal_cap, POTR_CONFIG_ISSUE_CONSTRAINT, "/services/1001/health_timeout"));

    // [確認_正常系] - 期限が 3.001s の potr_internal_config_decode_validate_all() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, longer_ret);

    // [確認_正常系] - longer_cap.issues.empty() の戻り値が true であること。
    EXPECT_TRUE(longer_cap.issues.empty());
}

namespace
{

/** GROUP のサービスの設定項目と、報告される誤りの組です。 */
struct GroupKeysParam
{
    const char *name;
    const char *type;
    const char *keys;     /**< members のほかに、サービスのオブジェクトへ書く項目。 */
    const char *key_path; /**< 誤りを報告する項目。受け付ける設定では空文字列。 */
    potr_config_issue_kind kind;
    int _pad;
};

void PrintTo(const GroupKeysParam &, std::ostream *);
void PrintTo(const GroupKeysParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: \"" << p.type << "\", keys: \"" << p.keys << "\", key_path: \""
        << p.key_path << "\", kind: " << static_cast<int>(p.kind);
}

} // namespace

class configDecodeGroupKeysTest : public TestWithParam<GroupKeysParam>
{
};

// 設定ファイルで、GROUP の旧ポート項目、共通のポートの欠落、無効な監視の間隔と期限、未実装の GROUP 名を拒否することの確認 (AC-02、AC-03)
TEST_P(configDecodeGroupKeysTest, reports_group_specific_errors)
{
    // Arrange
    const GroupKeysParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    const std::string text = std::string("{\"services\":{\"1001\":{\"type\":\"") + param.type + "\"," + param.keys +
                             "\"members\":{\"1\":{\"addr1\":\"127.0.1.1\"},\"2\":{\"addr1\":\"127.0.1.2\"}}}}}";
    cJSON *root = parse_jsonc(text); // [状態] - param の種別と項目を持つサービス 1001 の設定を用意する。
    ASSERT_NE(nullptr, root);        // [状態確認] - root が nullptr 以外であること。
    decode_capture cap;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "group.jsonc", on_decode_issue, &cap, 0);
    const std::string key_path = param.key_path;
    int expected_ret = POTR_OK;

    if (!key_path.empty())
    {
        expected_ret = POTR_ERR_INVALID_CONFIG;
    }

    // Pre-Assert

    // Act
    // [手順] - 全役割を指定して potr_internal_config_decode_validate_all() を呼び出す。
    int ret = potr_internal_config_decode_validate_all(root, POTR_CONFIG_ROLE_ALL, nullptr, nullptr, &cap, &reporter);
    cjson_app_cJSON_Delete(root);

    // Assert
    // [確認_正常系 回数=PARAM] - potr_internal_config_decode_validate_all() の戻り値が expected_ret であること。
    EXPECT_EQ(expected_ret, ret);

    // [確認_正常系 回数=PARAM] - cap.issues.empty() の戻り値が、key_path.empty() の戻り値と一致すること。
    EXPECT_EQ(key_path.empty(), cap.issues.empty());

    // [確認_正常系 回数=PARAM] - param.kind と、サービス 1001 の key_path を指定した has_issue() の戻り値が、受け付ける設定では false、拒否する設定では true であること。
    EXPECT_EQ(!key_path.empty(), has_issue(cap, param.kind, "/services/1001" + key_path));
}

INSTANTIATE_TEST_SUITE_P(
    Keys, configDecodeGroupKeysTest,
    Values(GroupKeysParam{"accepted", "unicast_raw_group", "\"port\":5001,", "", POTR_CONFIG_ISSUE_SYNTAX, 0},
           GroupKeysParam{"dst_port", "unicast_raw_group", "\"port\":5001,\"dst_port\":5001,", "/dst_port",
                          POTR_CONFIG_ISSUE_NOT_APPLICABLE, 0},
           GroupKeysParam{"src_port", "unicast_raw_group", "\"port\":5001,\"src_port\":5001,", "/src_port",
                          POTR_CONFIG_ISSUE_NOT_APPLICABLE, 0},
           GroupKeysParam{"no_port", "unicast_raw_group", "", "/port", POTR_CONFIG_ISSUE_MISSING, 0},
           GroupKeysParam{"zero_port", "unicast_raw_group", "\"port\":0,", "/port", POTR_CONFIG_ISSUE_OUT_OF_RANGE, 0},
           GroupKeysParam{"disabled_interval", "unicast_raw_group", "\"port\":5001,\"health_interval\":\"disabled\",",
                          "/health_interval", POTR_CONFIG_ISSUE_CONSTRAINT, 0},
           GroupKeysParam{"disabled_timeout", "unicast_raw_group", "\"port\":5001,\"health_timeout\":\"disabled\",",
                          "/health_timeout", POTR_CONFIG_ISSUE_CONSTRAINT, 0},
           GroupKeysParam{"multicast_raw_group", "multicast_raw_group", "\"port\":5001,", "/type",
                          POTR_CONFIG_ISSUE_INVALID_VALUE, 0},
           GroupKeysParam{"broadcast_raw_group", "broadcast_raw_group", "\"port\":5001,", "/type",
                          POTR_CONFIG_ISSUE_INVALID_VALUE, 0},
           GroupKeysParam{"unicast_group", "unicast_group", "\"port\":5001,", "/type", POTR_CONFIG_ISSUE_INVALID_VALUE,
                          0},
           GroupKeysParam{"multicast_group", "multicast_group", "\"port\":5001,", "/type",
                          POTR_CONFIG_ISSUE_INVALID_VALUE, 0},
           GroupKeysParam{"broadcast_group", "broadcast_group", "\"port\":5001,", "/type",
                          POTR_CONFIG_ISSUE_INVALID_VALUE, 0},
           GroupKeysParam{"tcp_group", "tcp_group", "\"port\":5001,", "/type", POTR_CONFIG_ISSUE_INVALID_VALUE, 0}),
    [](const TestParamInfo<GroupKeysParam> &param_info) { return std::string(param_info.param.name); });

// TCP health timeout が INT_MAX [ms] を超えても JSON 設定から読み込めることの確認
TEST(configDecodeTest, acceptsTcpHealthTimeoutAboveIntMaxMilliseconds)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    const std::string config_json = "{\"global\":{\"tcp_health_timeout\":\"2147483.648s\"},"
                                    "\"services\":{\"1001\":{\"type\":\"tcp\",\"src_addr1\":\"127.0.0.1\","
                                    "\"dst_addr1\":\"127.0.0.1\",\"dst_port\":5001}}}";
    cJSON *root = parse_jsonc(config_json);
    ASSERT_NE(nullptr, root); // [状態確認] - root が nullptr 以外であること。

    potr_global_config global = {};
    potr_internal_config_service service = {};
    decode_capture cap;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "long-time.jsonc", on_decode_issue, &cap, 0);

    // Act
    int ret =
        potr_internal_config_decode_target_service(root, 1001, POTR_CONFIG_ROLE_ALL, 0U, &global, &service, &reporter);
    cjson_app_cJSON_Delete(root);

    // Assert
    // [確認_正常系] - potr_internal_config_decode_target_service() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret);

    // [確認_正常系] - global.tcp_health_timeout.value.tv_sec が 2147483 であること。
    EXPECT_EQ(INT64_C(2147483), global.tcp_health_timeout.value.tv_sec);

    // [確認_正常系] - global.tcp_health_timeout.value.tv_nsec が 648000000 であること。
    EXPECT_EQ(INT64_C(648000000), global.tcp_health_timeout.value.tv_nsec);

    // [確認_正常系] - cap.issues.empty() の戻り値が true であること。(2,147,483,648 [ms] の tcp_health_timeout が正確に保存され、エラーにならないことの確認)
    EXPECT_TRUE(cap.issues.empty());
    potr_internal_config_service_dispose(&service);
}

// すべての global 23 キーに対して型不一致・不正文字列・値域外・"-1"・重複・未知キーを検査することの確認
TEST(configDecodeTest, validatesAllGlobalKeysAndTimeStringEdgeCases)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    size_t gcount = 0U;
    const potr_internal_config_field_spec *gtab = potr_internal_config_schema_global_table(&gcount);
    ASSERT_NE(nullptr, gtab); // [状態確認] - gtab が nullptr 以外であること。
    ASSERT_EQ(23U, gcount);   // [状態確認] - gcount が 23 であること。

    // 1) 全 23 global キーに対して、無効文字列・型不一致・値域外の値を順に確認
    for (size_t i = 0U; i < gcount; i++)
    {
        const potr_internal_config_field_spec *spec = &gtab[i];
        std::string key_path = std::string("/global/") + spec->name;
        std::string js = std::string("{\"global\":{\"") + spec->name + "\":";

        cJSON *root_bool = parse_jsonc(js + "true}}");
        decode_capture cap_bool;
        potr_internal_config_reporter r_bool = {};
        potr_internal_config_reporter_init(&r_bool, "g.jsonc", on_decode_issue, &cap_bool, 0);
        int ret_bool = potr_internal_config_decode_validate_all(root_bool, POTR_CONFIG_ROLE_ALL, nullptr, nullptr,
                                                                &cap_bool, &r_bool);
        cjson_app_cJSON_Delete(root_bool);

        // [確認_異常系 回数=23] - 真偽値を指定した potr_internal_config_decode_validate_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
        EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret_bool);

        // [確認_異常系 回数=23] - 真偽値で TYPE_MISMATCH が返ること。
        EXPECT_TRUE(has_issue(cap_bool, POTR_CONFIG_ISSUE_TYPE_MISMATCH, key_path));

        cJSON *root_str = parse_jsonc(js + "\"-0\"}}");
        decode_capture cap_str;
        potr_internal_config_reporter r_str = {};
        potr_internal_config_reporter_init(&r_str, "g.jsonc", on_decode_issue, &cap_str, 0);
        int ret_str = potr_internal_config_decode_validate_all(root_str, POTR_CONFIG_ROLE_ALL, nullptr, nullptr,
                                                               &cap_str, &r_str);
        cjson_app_cJSON_Delete(root_str);

        // [確認_異常系 回数=23] - "-0" を指定した potr_internal_config_decode_validate_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
        EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret_str);

        // [確認_異常系 回数=23] - 文字列 "-0" が INVALID_VALUE として拒否されること。
        EXPECT_TRUE(has_issue(cap_str, POTR_CONFIG_ISSUE_INVALID_VALUE, key_path));

        // 送信の速度だけは 64 ビットのため、上限を 1 超える値を使う。ほかの項目は、専用値の表現である 4294967295 を使う。
        const std::string over = (spec->kind == POTR_CONFIG_VAL_SEND_RATE) ? "1000000000001" : "4294967295";
        cJSON *root_dis = parse_jsonc(js + over + "}}");
        decode_capture cap_dis;
        potr_internal_config_reporter r_dis = {};
        potr_internal_config_reporter_init(&r_dis, "g.jsonc", on_decode_issue, &cap_dis, 0);
        int ret_dis = potr_internal_config_decode_validate_all(root_dis, POTR_CONFIG_ROLE_ALL, nullptr, nullptr,
                                                               &cap_dis, &r_dis);
        cjson_app_cJSON_Delete(root_dis);

        // [確認_異常系 回数=23] - over を指定した potr_internal_config_decode_validate_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
        EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret_dis);

        // [確認_異常系 回数=23] - 時間項目は数値型として拒否し、整数項目は over を範囲外として拒否すること。
        EXPECT_TRUE(has_issue(cap_dis,
                              spec->kind == POTR_CONFIG_VAL_TIME ? POTR_CONFIG_ISSUE_TYPE_MISMATCH
                                                                 : POTR_CONFIG_ISSUE_OUT_OF_RANGE,
                              key_path));
    }

    // 2) 時間幅文字列と整数項目の数値表記、旧キー・重複の検査
    const std::string edge_json = "{"
                                  "\"global\":{"
                                  "  \"udp_health_interval\": \"1ns\","
                                  "  \"reorder_timeout\": \"100ms\","
                                  "  \"tcp_health_interval\": \"150ms\","
                                  "  \"flow_control_excluded_receiver_count\": \"-1\","
                                  "  \"flow_control_excluded_receiver_percent\": -1,"
                                  "  \"flow_control_receive_buffer_percent\": \"-1\","
                                  "  \"udp_receive_buffer_size\": -1,"
                                  "  \"window_size\": \"64\","
                                  "  \"max_payload\": \"+1400\""
                                  "}"
                                  "}";
    cJSON *ok_edge = parse_jsonc(edge_json);
    decode_capture cap_edge;
    potr_internal_config_reporter r_edge = {};
    potr_internal_config_reporter_init(&r_edge, "edge.jsonc", on_decode_issue, &cap_edge, 0);
    int ret_edge =
        potr_internal_config_decode_validate_all(ok_edge, POTR_CONFIG_ROLE_ALL, nullptr, nullptr, &cap_edge, &r_edge);
    cjson_app_cJSON_Delete(ok_edge);
    EXPECT_EQ(POTR_OK, ret_edge); // [確認_正常系] - 時間幅文字列、許可された "-1"、数値文字列が受理されること。

    const std::string bad_edge_json = "{"
                                      "\"global\":{"
                                      "  \"window_size\": 1.5,"
                                      "  \"max_payload\": 1e-1,"
                                      "  \"send_queue_depth\": 1.5e-2,"
                                      "  \"udp_health_timeout\": \"-x\","
                                      "  \"flow_control_capacity\": \"-1\","
                                      "  \"flow_control_legacy\": 10,"
                                      "  \"reorder_timeout\": \"10ms\","
                                      "  \"reorder_timeout\": true"
                                      "}"
                                      "}";
    cJSON *bad_edge = parse_jsonc(bad_edge_json);
    decode_capture cap_bad;
    potr_internal_config_reporter r_bad = {};
    potr_internal_config_reporter_init(&r_bad, "badedge.jsonc", on_decode_issue, &cap_bad, 0);
    int ret_bad =
        potr_internal_config_decode_validate_all(bad_edge, POTR_CONFIG_ROLE_ALL, nullptr, nullptr, &cap_bad, &r_bad);
    cjson_app_cJSON_Delete(bad_edge);

    // [確認_異常系] - 不正な設定に対する potr_internal_config_decode_validate_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret_bad);

    // [確認_異常系] - cap_bad、POTR_CONFIG_ISSUE_TYPE_MISMATCH、"/global/window_size" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap_bad, POTR_CONFIG_ISSUE_TYPE_MISMATCH, "/global/window_size"));

    // [確認_異常系] - cap_bad、POTR_CONFIG_ISSUE_TYPE_MISMATCH、"/global/max_payload" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap_bad, POTR_CONFIG_ISSUE_TYPE_MISMATCH, "/global/max_payload"));

    // [確認_異常系] - cap_bad、POTR_CONFIG_ISSUE_TYPE_MISMATCH、"/global/send_queue_depth" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap_bad, POTR_CONFIG_ISSUE_TYPE_MISMATCH, "/global/send_queue_depth"));

    // [確認_異常系] - cap_bad、POTR_CONFIG_ISSUE_INVALID_VALUE、"/global/udp_health_timeout" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap_bad, POTR_CONFIG_ISSUE_INVALID_VALUE, "/global/udp_health_timeout"));

    // [確認_異常系] - cap_bad、POTR_CONFIG_ISSUE_OUT_OF_RANGE、"/global/flow_control_capacity" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap_bad, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/flow_control_capacity"));

    // [確認_異常系] - cap_bad、POTR_CONFIG_ISSUE_UNKNOWN_KEY、"/global/flow_control_legacy" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap_bad, POTR_CONFIG_ISSUE_UNKNOWN_KEY, "/global/flow_control_legacy"));

    // [確認_異常系] - 2 回目以降の重複キーは型検査せず DUPLICATE_KEY のみを報告すること。
    EXPECT_TRUE(has_issue(cap_bad, POTR_CONFIG_ISSUE_DUPLICATE_KEY, "/global/reorder_timeout"));

    // [確認_異常系] - cap_bad、POTR_CONFIG_ISSUE_TYPE_MISMATCH、"/global/reorder_timeout" を指定した has_issue() の戻り値が false であること。
    EXPECT_FALSE(has_issue(cap_bad, POTR_CONFIG_ISSUE_TYPE_MISMATCH, "/global/reorder_timeout"));
}

// 整数の項目の数値の文字列で、下限より小さい値、上限より大きい値、uint32_t を超える値を範囲外、数値でない文字列を不正な値として報告することの確認
TEST(configDecodeTest, reportsIntegerStringsOutOfRangeAndInvalid)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;

    // [状態] - 整数の項目に、下限より 1 小さい値 (window_size は 2 以上)、上限より 1 大きい値 (max_payload は 65411 以下)、
    //          uint32_t を超える値、数値の後に文字が続く値を、文字列で指定した設定を用意する。
    const std::string json = "{"
                             "\"global\":{"
                             "  \"window_size\": \"1\","
                             "  \"max_payload\": \"65412\","
                             "  \"send_queue_depth\": \"4294967296\","
                             "  \"max_message_size\": \"12x\""
                             "}"
                             "}";
    cJSON *root = parse_jsonc(json);
    ASSERT_NE(nullptr, root); // [状態確認] - 設定を JSON として解釈できること。
    decode_capture cap;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "range.jsonc", on_decode_issue, &cap, 0);

    // Pre-Assert

    // Act
    // [手順] - 用意した設定を指定して potr_internal_config_decode_validate_all() を呼び出す。
    int ret = potr_internal_config_decode_validate_all(root, POTR_CONFIG_ROLE_ALL, nullptr, nullptr, &cap, &reporter);
    cjson_app_cJSON_Delete(root);

    // Assert
    // [確認_異常系] - potr_internal_config_decode_validate_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);

    // [確認_異常系] - 下限より 1 小さい "1" が、"/global/window_size" の OUT_OF_RANGE として報告されること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/window_size"));

    // [確認_異常系] - 上限より 1 大きい "65412" が、"/global/max_payload" の OUT_OF_RANGE として報告されること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/max_payload"));

    // [確認_異常系] - uint32_t を超える "4294967296" が、"/global/send_queue_depth" の OUT_OF_RANGE として報告されること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/send_queue_depth"));

    // [確認_異常系] - "12x" が、"/global/max_message_size" の INVALID_VALUE として報告されること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_INVALID_VALUE, "/global/max_message_size"));

    // [確認_異常系] - "12x" が、"/global/max_message_size" の OUT_OF_RANGE としては報告されないこと。
    EXPECT_FALSE(has_issue(cap, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/max_message_size"));
}

// サービス 36 固定キーと経路キー、通信種別×項目適用表、認証方式、encrypt_key 秘匿、文字列長 63/64 境界の確認
TEST(configDecodeTest, validatesServiceKeysTypeMatrixAuthAndKeySecrecy)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    std::string addr63(63U, '1'); // 表示長さ境界用 (IP 表記としては 63 byte)
    std::string str63(63U, 'a');
    std::string str64(64U, 'b');

    // 1) tcp_bidir に不適合なキー・64 byte 超過・RAW の path_group・経路キー誤り・空文字・秘密鍵非漏洩
    const std::string secret_phrase = "super-secret-passphrase-never-leak";
    const std::string svc_err_json = "{"
                                     "\"services\":{"
                                     "\"1001\":{"
                                     "  \"type\":\"tcp_bidir\","
                                     "  \"dst_addr1\":\"127.0.0.1\","
                                     "  \"dst_port\":5001,"
                                     "  \"ttl\":1,"
                                     "  \"broadcast_addr\":\"255.255.255.255\","
                                     "  \"max_peers\":10,"
                                     "  \"udp_receive_buffer_size\":4096,"
                                     "  \"flow_control_excluded_receiver_count\":1,"
                                     "  \"flow_control_receive_buffer_percent\":50,"
                                     "  \"src_addr1\":\"" +
                                     str64 +
                                     "\","
                                     "  \"src_addr01\":\"127.0.0.1\","
                                     "  \"src_addr9\":\"127.0.0.1\","
                                     "  \"path_group2\":2,"
                                     "  \"encrypt_key\":\"" +
                                     secret_phrase +
                                     "\","
                                     "  \"cert_file\":\"c.pem\","
                                     "  \"unknown_svc\":1"
                                     "},"
                                     "\"1002\":{"
                                     "  \"type\":\"unicast_raw\","
                                     "  \"src_addr1\":\"127.0.0.1\","
                                     "  \"dst_addr1\":\"127.0.0.1\","
                                     "  \"dst_port\":5002,"
                                     "  \"path_group1\":1,"
                                     "  \"group_failback\":\"100ms\","
                                     "  \"flow_control_capacity\":1024,"
                                     "  \"encrypt_key\":\"\""
                                     "},"
                                     "\"1003\":{"
                                     "  \"type\":\"unicast\","
                                     "  \"src_addr1\":\"127.0.0.1\","
                                     "  \"dst_addr1\":\"127.0.0.1\","
                                     "  \"dst_port\":5003,"
                                     "  \"auth\":\"cert\","
                                     "  \"encrypt_key\":\"abc\","
                                     "  \"crl_file\":\"crl.pem\","
                                     "  \"peer_names\":[\"peer1\"],"
                                     "  \"pinned_certs\":[\"pin.pem\"]"
                                     "}"
                                     "}"
                                     "}";
    cJSON *root = parse_jsonc(svc_err_json);
    ASSERT_NE(nullptr, root); // [状態確認] - root が nullptr 以外であること。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_passphrase_to_key() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_passphrase_to_key() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_passphrase_to_key(_, _, _)).WillOnce(Return(CPLAT_ERR_UNKNOWN));

    // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());

    // [Pre-Assert確認_異常系] - トレース出力にパスフレーズの値が含まれないこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, HasSubstr(secret_phrase))).Times(0);

    // Act
    decode_capture cap;
    potr_internal_config_reporter r = {};
    potr_internal_config_reporter_init(&r, "svc.jsonc", on_decode_issue, &cap, 1);
    int ret = potr_internal_config_decode_validate_all(root, POTR_CONFIG_ROLE_ALL, on_decode_service, on_decode_auth,
                                                       &cap, &r);
    cjson_app_cJSON_Delete(root);

    // Assert
    // [確認_異常系] - service 設定の誤りに対する potr_internal_config_decode_validate_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1001/ttl" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1001/ttl"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1001/broadcast_addr" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1001/broadcast_addr"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1001/max_peers" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1001/max_peers"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1001/udp_receive_buffer_size" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1001/udp_receive_buffer_size"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1001/flow_control_excluded_receiver_count" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(
        has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1001/flow_control_excluded_receiver_count"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1001/flow_control_receive_buffer_percent" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1001/flow_control_receive_buffer_percent"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1001/cert_file" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1001/cert_file"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_OUT_OF_RANGE、"/services/1001/src_addr1" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/services/1001/src_addr1"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_UNKNOWN_KEY、"/services/1001/src_addr01" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_UNKNOWN_KEY, "/services/1001/src_addr01"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_OUT_OF_RANGE、"/services/1001/src_addr9" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/services/1001/src_addr9"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_INVALID_VALUE、"/services/1001/path_group2" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_INVALID_VALUE, "/services/1001/path_group2"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_KEY_DERIVATION、"/services/1001/encrypt_key" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_KEY_DERIVATION, "/services/1001/encrypt_key"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_UNKNOWN_KEY、"/services/1001/unknown_svc" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_UNKNOWN_KEY, "/services/1001/unknown_svc"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1002/path_group1" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1002/path_group1"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1002/group_failback" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1002/group_failback"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1002/flow_control_capacity" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1002/flow_control_capacity"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_INVALID_VALUE、"/services/1002/encrypt_key" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_INVALID_VALUE, "/services/1002/encrypt_key"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1003/encrypt_key" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1003/encrypt_key"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1003/crl_file" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1003/crl_file"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_NOT_APPLICABLE、"/services/1003/peer_names" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/services/1003/peer_names"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_MISSING、"/services/1003/cert_file" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_MISSING, "/services/1003/cert_file"));

    // [確認_異常系] - cap、POTR_CONFIG_ISSUE_MISSING、"/services/1003/key_file" を指定した has_issue() の戻り値が true であること。
    EXPECT_TRUE(has_issue(cap, POTR_CONFIG_ISSUE_MISSING, "/services/1003/key_file"));

    for (const auto &it : cap.issues)
    {
        // [確認_異常系] - secret_phrase を探した it.message.find() の戻り値が std::string::npos であること。
        EXPECT_EQ(std::string::npos, it.message.find(secret_phrase));

        // [確認_異常系] - コールバックの文字列に encrypt_key の値が含まれないこと。
        EXPECT_EQ(std::string::npos, it.expected.find(secret_phrase));
    }

    ASSERT_EQ(1U, cap.auth_paths.size());    // [確認_異常系] - cap.auth_paths.size() の戻り値が 1 であること。
    EXPECT_EQ("pin.pem", cap.auth_paths[0]); // [確認_異常系] - cap.auth_paths[0] が "pin.pem" であること。

    // [確認_正常系] - 誤りのある項目は除外し、有効な pinned_certs/0 のみが on_auth_file へ渡ること。
    EXPECT_EQ("/services/1003/pinned_certs/0", cap.auth_key_paths[0]);

    // 2) 全 36 service 固定キーに対する型誤り・63 byte 長さ受理の確認
    size_t scount = 0U;
    const potr_internal_config_field_spec *stab = potr_internal_config_schema_service_table(&scount);
    ASSERT_EQ(36U, scount); // [確認_正常系] - scount が 36 であること。

    for (size_t i = 0U; i < scount; i++)
    {
        const potr_internal_config_field_spec *spec = &stab[i];
        if (spec->kind == POTR_CONFIG_VAL_U8 || spec->kind == POTR_CONFIG_VAL_U16 ||
            spec->kind == POTR_CONFIG_VAL_U32 || spec->kind == POTR_CONFIG_VAL_TIME ||
            spec->kind == POTR_CONFIG_VAL_SEND_RATE)
        {
            // [状態] - 証明書方式だけの項目では、項目の型を調べる前に対象外の誤りにならないように、証明書方式を指定する。
            const std::string auth = (spec->auth_req == POTR_CONFIG_AUTH_CERT_ONLY) ? "\"auth\":\"cert\",\"" : "\"";
            std::string js = std::string("{\"services\":{\"1\":{") + auth + spec->name + "\":true}}}";
            cJSON *r_type = parse_jsonc(js);
            decode_capture cap_t;
            potr_internal_config_reporter rep_t = {};
            potr_internal_config_reporter_init(&rep_t, "s.jsonc", on_decode_issue, &cap_t, 0);

            // [確認_異常系 回数=24] - service の固定キーに真偽値を指定した potr_internal_config_decode_validate_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
            EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_config_decode_validate_all(
                                                   r_type, POTR_CONFIG_ROLE_ALL, nullptr, nullptr, &cap_t, &rep_t));

            // [確認_異常系 回数=24] - cap_t、POTR_CONFIG_ISSUE_TYPE_MISMATCH、std::string("/services/1/") と spec->name の連結 を指定した has_issue() の戻り値が true であること。
            EXPECT_TRUE(has_issue(cap_t, POTR_CONFIG_ISSUE_TYPE_MISMATCH, std::string("/services/1/") + spec->name));
            cjson_app_cJSON_Delete(r_type);
        }
    }

    const std::string len63_json = "{\"services\":{\"1\":{\"type\":\"unicast\",\"src_addr1\":\"" + str63 +
                                   "\",\"dst_addr1\":\"" + str63 + "\",\"dst_port\":5001}}}";
    cJSON *r63 = parse_jsonc(len63_json);
    potr_global_config g63 = {};
    potr_internal_config_service s63 = {};
    decode_capture cap63;
    potr_internal_config_reporter rep63 = {};
    potr_internal_config_reporter_init(&rep63, "len63.jsonc", on_decode_issue, &cap63, 0);
    int ret63 = potr_internal_config_decode_target_service(r63, 1, POTR_CONFIG_ROLE_ALL, 0U, &g63, &s63, &rep63);
    potr_internal_config_service_dispose(&s63);
    cjson_app_cJSON_Delete(r63);
    EXPECT_EQ(POTR_OK, ret63); // [確認_正常系] - 63 byte のアドレス文字列は境界値として受理されること。
}

namespace
{

/** 送信の速さの制限の 2 項目を含む設定と、期待する結果です。 */
struct SendRateParam
{
    const char *name;
    potr_type type;
    int n_paths;
    const char *global_items;
    const char *service_items;
    potr_config_issue_kind kind;
    int pad;
    const char *key_path; /* 誤りを期待しない場合は nullptr */
    const char *expected_range;
    uint64_t rate;
    uint32_t burst_size;
    uint32_t pad2;
};

void PrintTo(const SendRateParam &, std::ostream *);
void PrintTo(const SendRateParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", paths: " << p.n_paths
        << ", global: " << p.global_items << ", service: " << p.service_items
        << ", issue: " << ((p.key_path != nullptr) ? p.key_path : "(none)") << ", rate: " << p.rate
        << ", burst: " << p.burst_size;
}

/** サービス 1 件の設定ファイルを組み立てます。service_items は、先頭に "," を付けて渡します。 */
std::string send_rate_json(const SendRateParam &param)
{
    std::string service;

    switch (param.type)
    {
    case POTR_TYPE_UNICAST_RAW:
        service = "\"type\":\"unicast_raw\",\"dst_port\":5001";
        break;
    case POTR_TYPE_MULTICAST_RAW:
        service = "\"type\":\"multicast_raw\",\"dst_port\":5001,\"multicast_group\":\"239.0.0.1\"";
        break;
    case POTR_TYPE_BROADCAST_RAW:
        service = "\"type\":\"broadcast_raw\",\"dst_port\":5001";
        break;
    case POTR_TYPE_UNICAST_RAW_GROUP:
        service = "\"type\":\"unicast_raw_group\",\"port\":5001,\"members\":{\"1\":{\"addr1\":\"127.0.0.1\"},"
                  "\"2\":{\"addr1\":\"127.0.0.2\"}}";
        break;
    case POTR_TYPE_UNICAST_BIDIR_N1:
        service = "\"type\":\"unicast_bidir_n1\",\"dst_port\":5001";
        break;
    case POTR_TYPE_TCP:
        service = "\"type\":\"tcp\",\"dst_port\":5001";
        break;
    case POTR_TYPE_MULTICAST:
    case POTR_TYPE_BROADCAST:
    case POTR_TYPE_UNICAST:
    case POTR_TYPE_UNICAST_BIDIR:
    case POTR_TYPE_TCP_BIDIR:
    default:
        service = "\"type\":\"unicast\",\"dst_port\":5001";
        break;
    }

    for (int i = 1; i <= param.n_paths; i++)
    {
        const std::string number = std::to_string(i);
        const std::string address = "\":\"127.0.0." + number + "\"";

        if (param.type != POTR_TYPE_UNICAST_BIDIR_N1 && param.type != POTR_TYPE_UNICAST_RAW_GROUP)
        {
            service += ",\"src_addr" + number + address;
        }

        if (param.type != POTR_TYPE_BROADCAST_RAW && param.type != POTR_TYPE_UNICAST_RAW_GROUP)
        {
            service += ",\"dst_addr" + number + address;
        }
    }

    return std::string("{\"global\":{") + param.global_items + "},\"services\":{\"1001\":{" + service +
           param.service_items + "}}}";
}

} // namespace

class configDecodeSendRateTest : public TestWithParam<SendRateParam>
{
};

// 送信の速さの制限の 2 項目を、global とサービスの値を合わせて検査し、使われる値をサービスの内容として通知することの確認
// potr-req: id=POTR-CONFIG-FUNC-010; uuid=55040fb2-42be-4138-a99d-77956c89f197
// potr-req: id=POTR-CONFIG-FUNC-023; uuid=5c0d8c6d-0916-4b19-86bf-c98dafb8a2cd
TEST_P(configDecodeSendRateTest, checks_and_notifies_effective_values)
{
    // Arrange
    const SendRateParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    decode_capture cap;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "rate.jsonc", on_decode_issue, &cap, 0);

    // [状態] - param.global_items と param.service_items を書いた設定を用意する。
    cJSON *root = parse_jsonc(send_rate_json(param));

    // Pre-Assert

    // Act
    // [手順] - サービスの通知を受け取るコールバックを指定して potr_internal_config_decode_validate_all() を呼び出す。
    const int actual_ret = potr_internal_config_decode_validate_all(root, POTR_CONFIG_ROLE_ALL, on_decode_service,
                                                                    nullptr, &cap, &reporter);

    // Assert
    // [確認_正常系] - 誤りを期待しない場合だけ POTR_OK を返すこと。
    EXPECT_EQ((param.key_path == nullptr) ? POTR_OK : POTR_ERR_INVALID_CONFIG, actual_ret);

    // [確認_正常系] - 報告した誤りの数が、誤りを期待しない場合は 0、期待する場合は 1 であること。
    ASSERT_EQ((param.key_path == nullptr) ? 0U : 1U, cap.issues.size());

    if (param.key_path != nullptr)
    {
        // [確認_異常系] - cap.issues[0].kind が param.kind と一致すること。
        EXPECT_EQ(param.kind, cap.issues[0].kind);

        // [確認_異常系] - cap.issues[0].key_path が param.key_path と一致すること。
        EXPECT_EQ(param.key_path, cap.issues[0].key_path);

        // [確認_異常系] - cap.issues[0].expected が param.expected_range と一致すること。
        EXPECT_EQ(param.expected_range, cap.issues[0].expected);
    }

    ASSERT_EQ(1U, cap.infos.size());          // [確認_正常系] - cap.infos.size() の戻り値が 1 であること。
    EXPECT_EQ(1001, cap.infos[0].service_id); // [確認_正常系] - cap.infos[0].service_id が 1001 であること。

    // [確認_正常系] - cap.infos[0].send_rate_limit が param.rate と一致すること。
    EXPECT_EQ(param.rate, cap.infos[0].send_rate_limit);

    // [確認_正常系] - cap.infos[0].send_burst_size が param.burst_size と一致すること。
    EXPECT_EQ(param.burst_size, cap.infos[0].send_burst_size);

    // Cleanup
    cjson_app_cJSON_Delete(root);
}

namespace
{

/** 誤りを期待しない組を作ります。 */
SendRateParam send_rate_ok(const char *name, potr_type type, int n_paths, const char *global_items,
                           const char *service_items, uint64_t rate, uint32_t burst_size)
{
    return SendRateParam{name, type,    n_paths, global_items, service_items, POTR_CONFIG_ISSUE_SYNTAX,
                         0,    nullptr, "",      rate,         burst_size,    0U};
}

/** 誤りを 1 件期待する組を作ります。使われる値は、どちらも 0 を期待します。 */
SendRateParam send_rate_ng(const char *name, potr_type type, int n_paths, const char *global_items,
                           const char *service_items, potr_config_issue_kind kind, const char *key_path,
                           const char *expected_range)
{
    return SendRateParam{name, type, n_paths, global_items, service_items, kind, 0, key_path, expected_range,
                         0U,   0U,   0U};
}

#define RATE_G             "\"send_rate_limit\":100000000"
#define BURST_G            "\"send_burst_size\":250000"
#define SERVICE_RATE_PATH  "/services/1001/send_rate_limit"
#define SERVICE_BURST_PATH "/services/1001/send_burst_size"
#define GLOBAL_RATE_RANGE  "0..1000000000000"
#define SERVICE_RATE_RANGE "-1 or 0..1000000000000"
#define BURST_RANGE        "0..4294967294"

} // namespace

INSTANTIATE_TEST_SUITE_P(
    Effective, configDecodeSendRateTest,
    Values(send_rate_ok("omitted", POTR_TYPE_UNICAST, 1, "", "", 0U, 0U),
           send_rate_ok("global_values", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G, "", 100000000U, 250000U),
           send_rate_ok("zero_inherits_global", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G,
                        ",\"send_rate_limit\":0,\"send_burst_size\":0", 100000000U, 250000U),
           send_rate_ok("service_overrides_both", POTR_TYPE_TCP, 1, RATE_G "," BURST_G,
                        ",\"send_rate_limit\":64000,\"send_burst_size\":3000", 64000U, 3000U),
           send_rate_ok("service_overrides_rate_only", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G,
                        ",\"send_rate_limit\":64000", 64000U, 250000U),
           send_rate_ok("service_overrides_burst_only", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G,
                        ",\"send_burst_size\":3000", 100000000U, 3000U),
           send_rate_ok("service_minus_one_removes_limit", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G,
                        ",\"send_rate_limit\":-1", 0U, 0U),
           send_rate_ok("numeric_strings", POTR_TYPE_UNICAST, 1, "",
                        ",\"send_rate_limit\":\"100000000\",\"send_burst_size\":\"3000\"", 100000000U, 3000U),
           send_rate_ok("minus_one_string", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G, ",\"send_rate_limit\":\"-1\"", 0U,
                        0U),
           send_rate_ok("maximum_values", POTR_TYPE_UNICAST, 1, "",
                        ",\"send_rate_limit\":1000000000000,\"send_burst_size\":4294967294", 1000000000000U,
                        4294967294U),
           send_rate_ok("burst_without_rate_is_ignored", POTR_TYPE_UNICAST, 1, "", ",\"send_burst_size\":1", 0U, 0U),
           send_rate_ok("minimum_burst_of_one_path", POTR_TYPE_UNICAST, 1, RATE_G, ",\"send_burst_size\":1472",
                        100000000U, 1472U),
           send_rate_ok("minimum_burst_is_same_with_encryption", POTR_TYPE_UNICAST, 1, RATE_G,
                        ",\"send_burst_size\":1472,\"encrypt_key\":\"passphrase\"", 100000000U, 1472U),
           send_rate_ok("minimum_burst_of_two_paths", POTR_TYPE_UNICAST, 2, RATE_G, ",\"send_burst_size\":2944",
                        100000000U, 2944U),
           send_rate_ok("minimum_burst_of_eight_server_paths", POTR_TYPE_UNICAST_BIDIR_N1, 8, RATE_G,
                        ",\"send_burst_size\":11776", 100000000U, 11776U),
           send_rate_ok("minimum_burst_without_address", POTR_TYPE_UNICAST_BIDIR_N1, 0, RATE_G,
                        ",\"send_burst_size\":1472", 100000000U, 1472U),
           send_rate_ok("minimum_burst_follows_max_payload", POTR_TYPE_UNICAST, 1, RATE_G ",\"max_payload\":1000",
                        ",\"send_burst_size\":1096", 100000000U, 1096U),
           send_rate_ok("raw_ignores_global", POTR_TYPE_UNICAST_RAW, 1, RATE_G, "", 0U, 0U),
           send_rate_ok("raw_group_ignores_global", POTR_TYPE_UNICAST_RAW_GROUP, 1, RATE_G, "", 0U, 0U)),
    [](const TestParamInfo<SendRateParam> &param_info) { return std::string(param_info.param.name); });

INSTANTIATE_TEST_SUITE_P(
    Invalid, configDecodeSendRateTest,
    Values(send_rate_ng("global_rate_minus_one", POTR_TYPE_UNICAST, 1, "\"send_rate_limit\":-1," BURST_G, "",
                        POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/send_rate_limit", GLOBAL_RATE_RANGE),
           send_rate_ng("global_rate_over_maximum", POTR_TYPE_UNICAST, 1, "\"send_rate_limit\":1000000000001," BURST_G,
                        "", POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/send_rate_limit", GLOBAL_RATE_RANGE),
           send_rate_ng("global_burst_minus_one", POTR_TYPE_UNICAST, 1, RATE_G ",\"send_burst_size\":-1", "",
                        POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/send_burst_size", BURST_RANGE),
           send_rate_ng("service_rate_minus_two", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G, ",\"send_rate_limit\":-2",
                        POTR_CONFIG_ISSUE_OUT_OF_RANGE, SERVICE_RATE_PATH, SERVICE_RATE_RANGE),
           send_rate_ng("service_rate_over_maximum", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G,
                        ",\"send_rate_limit\":1000000000001", POTR_CONFIG_ISSUE_OUT_OF_RANGE, SERVICE_RATE_PATH,
                        SERVICE_RATE_RANGE),
           send_rate_ng("service_rate_is_dedicated_value", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G,
                        ",\"send_rate_limit\":18446744073709551615", POTR_CONFIG_ISSUE_OUT_OF_RANGE, SERVICE_RATE_PATH,
                        SERVICE_RATE_RANGE),
           send_rate_ng("service_rate_string_over_64_bits", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G,
                        ",\"send_rate_limit\":\"99999999999999999999\"", POTR_CONFIG_ISSUE_OUT_OF_RANGE,
                        SERVICE_RATE_PATH, SERVICE_RATE_RANGE),
           send_rate_ng("service_rate_fraction", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G, ",\"send_rate_limit\":1.5",
                        POTR_CONFIG_ISSUE_TYPE_MISMATCH, SERVICE_RATE_PATH, SERVICE_RATE_RANGE),
           send_rate_ng("service_rate_with_unit", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G,
                        ",\"send_rate_limit\":\"100M\"", POTR_CONFIG_ISSUE_INVALID_VALUE, SERVICE_RATE_PATH,
                        SERVICE_RATE_RANGE),
           send_rate_ng("service_burst_minus_one", POTR_TYPE_UNICAST, 1, RATE_G "," BURST_G, ",\"send_burst_size\":-1",
                        POTR_CONFIG_ISSUE_OUT_OF_RANGE, SERVICE_BURST_PATH, BURST_RANGE),
           send_rate_ng("burst_is_missing", POTR_TYPE_UNICAST, 1, RATE_G, "", POTR_CONFIG_ISSUE_MISSING,
                        SERVICE_BURST_PATH, "1..4294967294"),
           send_rate_ng("burst_below_one_path", POTR_TYPE_UNICAST, 1, RATE_G, ",\"send_burst_size\":1471",
                        POTR_CONFIG_ISSUE_CONSTRAINT, SERVICE_BURST_PATH, "1472..4294967294"),
           send_rate_ng("burst_below_one_path_without_address", POTR_TYPE_UNICAST_BIDIR_N1, 0, RATE_G,
                        ",\"send_burst_size\":1471", POTR_CONFIG_ISSUE_CONSTRAINT, SERVICE_BURST_PATH,
                        "1472..4294967294"),
           send_rate_ng("burst_below_two_paths", POTR_TYPE_UNICAST, 2, RATE_G, ",\"send_burst_size\":2943",
                        POTR_CONFIG_ISSUE_CONSTRAINT, SERVICE_BURST_PATH, "2944..4294967294"),
           send_rate_ng("raw_rejects_service_rate", POTR_TYPE_UNICAST_RAW, 1, "", ",\"send_rate_limit\":0",
                        POTR_CONFIG_ISSUE_NOT_APPLICABLE, SERVICE_RATE_PATH, ""),
           send_rate_ng("multicast_raw_rejects_service_burst", POTR_TYPE_MULTICAST_RAW, 1, "",
                        ",\"send_burst_size\":3000", POTR_CONFIG_ISSUE_NOT_APPLICABLE, SERVICE_BURST_PATH, ""),
           send_rate_ng("broadcast_raw_rejects_service_rate", POTR_TYPE_BROADCAST_RAW, 1, "", ",\"send_rate_limit\":-1",
                        POTR_CONFIG_ISSUE_NOT_APPLICABLE, SERVICE_RATE_PATH, ""),
           send_rate_ng("raw_group_rejects_service_burst", POTR_TYPE_UNICAST_RAW_GROUP, 1, "",
                        ",\"send_burst_size\":3000", POTR_CONFIG_ISSUE_NOT_APPLICABLE, SERVICE_BURST_PATH, ""),
           SendRateParam{"duplicate_key_uses_first_value", POTR_TYPE_UNICAST, 1, RATE_G,
                         ",\"send_burst_size\":3000,\"send_burst_size\":4000", POTR_CONFIG_ISSUE_DUPLICATE_KEY, 0,
                         SERVICE_BURST_PATH, "", 100000000U, 3000U, 0U}),
    [](const TestParamInfo<SendRateParam> &param_info) { return std::string(param_info.param.name); });

// 通信種別が決まらないサービスでは、送信の速さの制限で使われる値を 0 として通知することの確認
// potr-req: id=POTR-CONFIG-FUNC-010; uuid=55040fb2-42be-4138-a99d-77956c89f197
TEST(configDecodeTest, unknownServiceTypeNotifiesNoSendRate)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    decode_capture cap;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "type.jsonc", on_decode_issue, &cap, 0);

    // [状態] - global に 2 項目を書き、サービスの type に未知の名前を書いた設定を用意する。
    cJSON *root = parse_jsonc("{\"global\":{" RATE_G "," BURST_G "},"
                              "\"services\":{\"1001\":{\"type\":\"unknown\",\"dst_port\":5001}}}");

    // Pre-Assert

    // Act
    // [手順] - サービスの通知を受け取るコールバックを指定して potr_internal_config_decode_validate_all() を呼び出す。
    const int actual_ret = potr_internal_config_decode_validate_all(root, POTR_CONFIG_ROLE_ALL, on_decode_service,
                                                                    nullptr, &cap, &reporter);

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, actual_ret); // [確認_異常系] - 戻り値が POTR_ERR_INVALID_CONFIG であること。
    ASSERT_EQ(1U, cap.infos.size());                // [確認_正常系] - cap.infos.size() の戻り値が 1 であること。
    EXPECT_EQ(1001, cap.infos[0].service_id);       // [確認_正常系] - cap.infos[0].service_id が 1001 であること。
    EXPECT_EQ(0U, cap.infos[0].send_rate_limit);    // [確認_正常系] - cap.infos[0].send_rate_limit が 0 であること。
    EXPECT_EQ(0U, cap.infos[0].send_burst_size);    // [確認_正常系] - cap.infos[0].send_burst_size が 0 であること。

    // Cleanup
    cjson_app_cJSON_Delete(root);
}
