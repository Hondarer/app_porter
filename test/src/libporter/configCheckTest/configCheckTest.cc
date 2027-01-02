/**
 *******************************************************************************
 *  @file           configCheckTest.cc
 *  @brief          設定構造体の検証 (段階 4) と potr_internal_config_effective_ttl() の単体テストです。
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

#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/protocol/config_check.h>
#include <porter/protocol/config_member.h>
#include <porter/protocol/config_schema.h>

#include <climits>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{
struct check_issue
{
    potr_config_issue_kind kind;
    int has_service_id;
    int64_t service_id;
    std::string key_path;
    std::string message;
};

void collect_issue(const potr_config_issue *issue, void *user_data)
{
    auto *out = static_cast<std::vector<check_issue> *>(user_data);
    check_issue item = {};
    item.kind = issue->kind;
    item.has_service_id = issue->has_service_id;
    item.service_id = issue->service_id;
    item.key_path = issue->key_path != nullptr ? issue->key_path : "";
    item.message = issue->message != nullptr ? issue->message : "";
    out->push_back(item);
}

void init_valid_unicast(potr_global_config *g, potr_service_def *s)
{
    potr_internal_config_global_init_defaults(g);
    potr_internal_config_service_init_defaults(s, 1001);
    s->type = POTR_TYPE_UNICAST;
    s->dst_port = 5001U;
    std::memcpy(s->src_addr[0], "127.0.0.1", sizeof("127.0.0.1"));
    std::memcpy(s->dst_addr[0], "127.0.0.1", sizeof("127.0.0.1"));
}

void set_time_ms(potr_time_setting *setting, int64_t milliseconds, potr_time_control control = POTR_TIME_CONTROL_VALUE)
{
    setting->value.tv_sec = milliseconds / 1000;
    setting->value.tv_nsec = (milliseconds % 1000) * INT64_C(1000000);
    setting->control = control;
    setting->_pad = 0U;
}

bool has_issue_path(const std::vector<check_issue> &issues, potr_config_issue_kind kind, const std::string &path)
{
    for (const auto &it : issues)
    {
        if (it.kind == kind && it.key_path == path)
        {
            return true;
        }
    }

    return false;
}
} // namespace

// potr_internal_config_effective_ttl() が 0 を 1 に、1..255 をそのまま返すことの確認
TEST(configCheckTest, effectiveTtlConvertsZeroToDefaultOne)
{
    // Arrange & Act & Assert
    EXPECT_EQ(1U, potr_internal_config_effective_ttl(0U));     // [確認_正常系] - 0 が 1 になること。
    EXPECT_EQ(1U, potr_internal_config_effective_ttl(1U));     // [確認_正常系] - 1 が 1 になること。
    EXPECT_EQ(64U, potr_internal_config_effective_ttl(64U));   // [確認_正常系] - 64 がそのまま返ること。
    EXPECT_EQ(255U, potr_internal_config_effective_ttl(255U)); // [確認_正常系] - 255 がそのまま返ること。
}

// 構造体の固定長文字配列に NUL 終端がない場合に安全に値の誤りを報告することの確認
TEST(configCheckTest, detectsMissingNulTerminatorInCharArrays)
{
    // Arrange
    potr_global_config g;
    potr_service_def s;
    init_valid_unicast(&g, &s);
    std::memset(s.src_addr[0], 'a', POTR_ADDR_SIZE);
    std::memset(s.dst_addr[0], 'b', POTR_ADDR_SIZE);
    std::memset(s.multicast_group, 'c', POTR_ADDR_SIZE);
    std::memset(s.broadcast_addr, 'd', POTR_ADDR_SIZE);
    std::vector<check_issue> issues;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "struct", collect_issue, &issues, 0);

    // Pre-Assert

    // Act
    // [手順] - NUL 終端を欠く全固定長配列を持つサービス構造体を検証する。
    int ret =
        potr_internal_config_check_service(&g, &s, POTR_CONFIG_ROLE_ALL, 0U, 0, 0, nullptr, "", 1, 1001, &reporter);

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret); // [確認_異常系] - 戻り値が POTR_ERR_INVALID_CONFIG であること。

    // [確認_異常系] - src_addr1 の非 NUL 終端が報告されること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_INVALID_VALUE, "/src_addr1"));

    // [確認_異常系] - dst_addr1 の非 NUL 終端が報告されること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_INVALID_VALUE, "/dst_addr1"));

    // [確認_異常系] - multicast_group の非 NUL 終端が報告されること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_INVALID_VALUE, "/multicast_group"));

    // [確認_異常系] - broadcast_addr の非 NUL 終端が報告されること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_INVALID_VALUE, "/broadcast_addr"));
}

// global・フロー制御の値域・制約・役割依存条件と、複数誤りの一括報告の確認 (potrFlowControlResolveTest からの移行項目を含む)
TEST(configCheckTest, validatesAllFlowControlRangesConstraintsAndReportsAllErrors)
{
    // Arrange
    potr_global_config g;
    potr_service_def s;
    init_valid_unicast(&g, &s);
    g.window_size = 1U;
    g.max_payload = 1000U;
    g.max_message_size = 500U;
    g.flow_control_capacity = POTR_FLOW_CONTROL_DISABLED;
    g.flow_control_suppress_percent = 101U;
    set_time_ms(&g.flow_control_grace, 0, POTR_TIME_CONTROL_DISABLED);

    s.type = POTR_TYPE_MULTICAST;
    std::memcpy(s.multicast_group, "239.0.0.1", sizeof("239.0.0.1"));
    s.flow_control_suppress_percent = 50U;
    s.flow_control_resume_percent = 50U;
    set_time_ms(&s.flow_control_request_interval, 500);
    set_time_ms(&s.flow_control_request_lifetime, 500);
    s.flow_control_excluded_receiver_percent = 101U;
    s.flow_control_capacity = 20474U;
    g.udp_health_interval.control = POTR_TIME_CONTROL_DISABLED;
    std::vector<check_issue> issues;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "multi", collect_issue, &issues, 0);

    // Pre-Assert

    // Act
    // [手順] - global と service の複数の誤り (値域・DISABLED 不可・しきい値・周期/期限・余裕・1:N 受信間隔 0) を一括検証する。
    int ret = potr_internal_config_check_all(&g, &s, POTR_ROLE_RECEIVER, 0U, &reporter);

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret); // [確認_異常系] - 戻り値が POTR_ERR_INVALID_CONFIG であること。

    // [確認_異常系] - POTR_CONFIG_ISSUE_OUT_OF_RANGE と "/global/window_size" を指定した has_issue_path() の戻り値が true であること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/window_size"));

    // [確認_異常系] - POTR_CONFIG_ISSUE_CONSTRAINT と "/global/max_message_size" を指定した has_issue_path() の戻り値が true であること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_CONSTRAINT, "/global/max_message_size"));

    // [確認_異常系] - POTR_CONFIG_ISSUE_OUT_OF_RANGE と "/global/flow_control_capacity" を指定した has_issue_path() の戻り値が true であること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/flow_control_capacity"));

    // [確認_異常系] - POTR_CONFIG_ISSUE_OUT_OF_RANGE と "/global/flow_control_suppress_percent" を指定した has_issue_path() の戻り値が true であること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/flow_control_suppress_percent"));

    // [確認_異常系] - POTR_CONFIG_ISSUE_INVALID_VALUE と "/global/flow_control_grace" を指定した has_issue_path() の戻り値が true であること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_INVALID_VALUE, "/global/flow_control_grace"));

    // [確認_異常系] - POTR_CONFIG_ISSUE_OUT_OF_RANGE と "/flow_control_excluded_receiver_percent" を指定した has_issue_path() の戻り値が true であること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/flow_control_excluded_receiver_percent"));

    // [確認_異常系] - POTR_CONFIG_ISSUE_CONSTRAINT と "/flow_control_resume_percent" を指定した has_issue_path() の戻り値が true であること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_CONSTRAINT, "/flow_control_resume_percent"));

    // [確認_異常系] - POTR_CONFIG_ISSUE_CONSTRAINT と "/flow_control_request_lifetime" を指定した has_issue_path() の戻り値が true であること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_CONSTRAINT, "/flow_control_request_lifetime"));

    // [確認_異常系] - 打ち切らずにすべての独立した値域・制約・役割依存誤りが一括報告されること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_CONSTRAINT, "/health_interval"));
}

// AC-02: 構造体での直接指定でも、対象外の種別と認証の方式で指定した group_key_renew_interval と、0 の周期を拒むことの確認
// potr-req: id=POTR-CONFIG-FUNC-024; uuid=f3dbe17e-9f48-47cb-8f2d-dbe03b68a706
TEST(configCheckTest, rejectsGroupKeyRenewIntervalWhereItHasNoEffect)
{
    // Arrange
    struct renew_item
    {
        potr_time_control control;
        potr_auth auth;
        int64_t milliseconds;
        potr_type type;
        potr_config_issue_kind kind;
    };

    // [状態] - 対象外の種別での指定、事前共有鍵方式での指定と無効の指定、0 の周期を用意する。
    const renew_item items[] = {
        {POTR_TIME_CONTROL_VALUE, POTR_AUTH_CERT, 1000, POTR_TYPE_UNICAST, POTR_CONFIG_ISSUE_NOT_APPLICABLE},
        {POTR_TIME_CONTROL_VALUE, POTR_AUTH_PSK, 1000, POTR_TYPE_MULTICAST, POTR_CONFIG_ISSUE_NOT_APPLICABLE},
        {POTR_TIME_CONTROL_DISABLED, POTR_AUTH_PSK, 0, POTR_TYPE_MULTICAST, POTR_CONFIG_ISSUE_NOT_APPLICABLE},
        {POTR_TIME_CONTROL_VALUE, POTR_AUTH_CERT, 0, POTR_TYPE_MULTICAST, POTR_CONFIG_ISSUE_OUT_OF_RANGE}};

    // Pre-Assert

    for (const renew_item &item : items)
    {
        potr_global_config g;
        potr_service_def s;
        init_valid_unicast(&g, &s);
        s.type = item.type;
        s.auth = item.auth;

        if (item.type == POTR_TYPE_MULTICAST)
        {
            std::memcpy(s.multicast_group, "239.0.0.1", sizeof("239.0.0.1"));
        }

        std::vector<check_issue> without_issues;
        std::vector<check_issue> issues;
        potr_internal_config_reporter without_reporter = {};
        potr_internal_config_reporter reporter = {};
        potr_internal_config_reporter_init(&without_reporter, "struct", collect_issue, &without_issues, 0);
        potr_internal_config_reporter_init(&reporter, "struct", collect_issue, &issues, 0);

        // Act
        // [手順] - 継承のままの定義を検証し、続けて item の周期を指定した定義を検証する。
        (void)potr_internal_config_check_all(&g, &s, POTR_ROLE_SENDER, 0U, &without_reporter);
        set_time_ms(&s.group_key_renew_interval, item.milliseconds, item.control);
        const int ret = potr_internal_config_check_all(&g, &s, POTR_ROLE_SENDER, 0U, &reporter);

        // Assert
        EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret); // [確認_異常系 回数=4] - ret が POTR_ERR_INVALID_CONFIG であること。

        // [確認_異常系 回数=4] - 周期の指定で増えた誤りが 1 件であること。
        EXPECT_EQ(without_issues.size() + 1U, issues.size());

        // [確認_異常系 回数=4] - 増えた誤りが、group_key_renew_interval の item.kind の誤りであること。
        EXPECT_TRUE(has_issue_path(issues, item.kind, "/group_key_renew_interval"));
    }
}

// INT_MAX [ms] を超える有限時間幅を受理し、TCP 初回先読みの 3 倍が timespan 値域を超える場合だけ拒否することの確認
TEST(configCheckTest, acceptsTimespansAboveIntMaxAndChecksScaledTcpTimeoutRange)
{
    // Arrange
    struct wait_item
    {
        const char *path;
        void (*set)(potr_global_config *, potr_service_def *, int64_t);
    };
    const wait_item items[] = {
        {"/global/udp_health_timeout",
         [](potr_global_config *g, potr_service_def *, int64_t v) { set_time_ms(&g->udp_health_timeout, v); }},
        {"/global/tcp_health_interval",
         [](potr_global_config *g, potr_service_def *, int64_t v) { set_time_ms(&g->tcp_health_interval, v); }},
        {"/global/reorder_timeout",
         [](potr_global_config *g, potr_service_def *, int64_t v) { set_time_ms(&g->reorder_timeout, v); }},
        {"/pack_wait", [](potr_global_config *, potr_service_def *s, int64_t v) { set_time_ms(&s->pack_wait, v); }},
        {"/health_interval",
         [](potr_global_config *, potr_service_def *s, int64_t v) { set_time_ms(&s->health_interval, v); }},
        {"/health_timeout",
         [](potr_global_config *, potr_service_def *s, int64_t v) { set_time_ms(&s->health_timeout, v); }},
        {"/reconnect_interval",
         [](potr_global_config *, potr_service_def *s, int64_t v) { set_time_ms(&s->reconnect_interval, v); }},
        {"/connect_timeout",
         [](potr_global_config *, potr_service_def *s, int64_t v) { set_time_ms(&s->connect_timeout, v); }},
    };
    const int64_t above_int_max_ms = (int64_t)INT_MAX + 1;

    for (const auto &item : items)
    {
        potr_global_config g;
        potr_service_def s;
        init_valid_unicast(&g, &s);
        s.type = POTR_TYPE_TCP;
        item.set(&g, &s, above_int_max_ms);
        std::vector<check_issue> issues;
        potr_internal_config_reporter reporter = {};
        potr_internal_config_reporter_init(&reporter, "wait", collect_issue, &issues, 0);

        // Pre-Assert

        // Act
        // [手順] - INT_MAX [ms] を 1 [ms] 超える時間幅を各設定へ指定して検証する。
        int ret = potr_internal_config_check_all(&g, &s, POTR_ROLE_SENDER, 0U, &reporter);

        // Assert
        // [確認_正常系 回数=8] - potr_internal_config_check_all() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, ret) << item.path;

        // [確認_正常系 回数=8] - 各時間幅が INT_MAX [ms] を超えても設定検査で拒否されないこと。
        EXPECT_FALSE(has_issue_path(issues, POTR_CONFIG_ISSUE_OUT_OF_RANGE, item.path)) << item.path;
    }

    potr_global_config g;
    potr_service_def s;
    init_valid_unicast(&g, &s);
    s.type = POTR_TYPE_TCP;
    set_time_ms(&g.tcp_health_timeout, above_int_max_ms);
    std::vector<check_issue> issues;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "tcp-timeout", collect_issue, &issues, 0);

    // [確認_正常系] - tcp_health_timeout が INT_MAX [ms] を超えても、3 倍を timespan で表現できる範囲なら受理されること。
    EXPECT_EQ(POTR_OK, potr_internal_config_check_all(&g, &s, POTR_ROLE_RECEIVER, 0U, &reporter));

    g.tcp_health_timeout.control = POTR_TIME_CONTROL_VALUE;
    g.tcp_health_timeout.value.tv_sec = INT64_MAX / 3;
    g.tcp_health_timeout.value.tv_nsec = INT64_C(666666666);
    g.tcp_health_timeout._pad = 0U;
    issues.clear();

    // [確認_正常系] - 3 倍が有限 timespan の最大値以下になる境界値を受理すること。
    EXPECT_EQ(POTR_OK, potr_internal_config_check_all(&g, &s, POTR_ROLE_RECEIVER, 0U, &reporter));

    g.tcp_health_timeout.value.tv_nsec++;
    issues.clear();

    // [確認_異常系] - potr_internal_config_check_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_config_check_all(&g, &s, POTR_ROLE_RECEIVER, 0U, &reporter));

    // [確認_異常系] - 3 倍が有限 timespan の秒部上限を超える場合に拒否すること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/tcp_health_timeout"));
}

// 明示的 disabled と、Q062 で拒否する zero 時間幅が構造体検査でも区別されることの確認
TEST(configCheckTest, validatesTimeControlsAndRejectsZeroForSelectedFields)
{
    potr_global_config global;
    potr_service_def service;
    init_valid_unicast(&global, &service);
    service.type = POTR_TYPE_TCP;
    service.health_interval.control = POTR_TIME_CONTROL_DISABLED;
    service.health_timeout.control = POTR_TIME_CONTROL_DISABLED;

    std::vector<check_issue> issues;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "time-controls", collect_issue, &issues, 0);

    // [確認_正常系] - service health interval/timeout の明示的 disabled が受理されること。
    EXPECT_EQ(POTR_OK, potr_internal_config_check_all(&global, &service, POTR_ROLE_RECEIVER, 0U, &reporter));

    // [手順] - global/service health_timeout、connect_timeout、group_failback を VALUE の 0 にして検査する。
    set_time_ms(&global.udp_health_timeout, 0);
    set_time_ms(&service.health_timeout, 0);
    set_time_ms(&service.connect_timeout, 0);
    set_time_ms(&service.group_failback, 0);
    issues.clear();
    int ret = potr_internal_config_check_all(&global, &service, POTR_ROLE_RECEIVER, 0U, &reporter);

    // [確認_異常系] - potr_internal_config_check_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret);

    // [確認_異常系] - POTR_CONFIG_ISSUE_OUT_OF_RANGE と "/global/udp_health_timeout" を指定した has_issue_path() の戻り値が true であること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/global/udp_health_timeout"));

    // [確認_異常系] - POTR_CONFIG_ISSUE_OUT_OF_RANGE と "/health_timeout" を指定した has_issue_path() の戻り値が true であること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/health_timeout"));

    // [確認_異常系] - POTR_CONFIG_ISSUE_OUT_OF_RANGE と "/connect_timeout" を指定した has_issue_path() の戻り値が true であること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/connect_timeout"));

    // [確認_異常系] - 指定された四つの VALUE=0 は OUT_OF_RANGE として拒否されること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/group_failback"));
}

// 段階 3 で誤りが記録された項目を参照する段階 4 の制約 (余裕・しきい値など) が省略されることの確認
TEST(configCheckTest, skipsDerivedConstraintsWhenPrerequisiteFieldHadStage3Error)
{
    // Arrange
    potr_global_config g;
    potr_service_def s;
    init_valid_unicast(&g, &s);
    g.max_payload = 1000U;
    g.max_message_size = 500U;
    s.flow_control_capacity = 100U;
    s.flow_control_suppress_percent = 80U;
    s.flow_control_resume_percent = 90U;
    potr_internal_config_field_errors errs = {};
    errs.global_mask |= (1U << POTR_CONFIG_GFIELD_MAX_MESSAGE_SIZE);
    errs.service_mask |= (1ULL << POTR_CONFIG_SFIELD_FC_SUPPRESS_PERCENT);
    std::vector<check_issue> issues;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "json", collect_issue, &issues, 0);

    // Pre-Assert

    // Act
    // [手順] - 段階 3 誤りビットを設定した状態で段階 4 検証を実行する。
    int ret_g = potr_internal_config_check_global(&g, &errs, "/global", &reporter);
    int ret_s = potr_internal_config_check_service(&g, &s, POTR_CONFIG_ROLE_ALL, 0U, 1, 0, &errs, "/services/1001", 1,
                                                   1001, &reporter);

    // Assert
    EXPECT_EQ(POTR_OK, ret_g); // [確認_正常系] - 前提崩れの max_message_size >= max_payload 制約を重複報告しないこと。

    // [確認_正常系] - suppress_percent 誤り時に resume < suppress と余裕制約を重複報告しないこと。
    EXPECT_EQ(POTR_OK, ret_s);
    EXPECT_TRUE(issues.empty()); // [確認_正常系] - 追加誤りが 0 件であること。
}

// 全 8 経路の番号連続性・静的/動的 unicast_bidir・証明書片方向送信 src_port・RAW path_group >= 2 の検査確認
TEST(configCheckTest, validatesAll8PathsRolesCertOneWaySrcPortAndRawPathGroup)
{
    // Arrange
    potr_global_config g;
    potr_service_def s;

    // 1) 経路 3 のみに src_addr/dst_addr を入れた場合の番号飛び検査 (全 8 経路走査)
    init_valid_unicast(&g, &s);
    std::memcpy(s.src_addr[2], "127.0.0.2", sizeof("127.0.0.2"));
    std::memcpy(s.dst_addr[2], "127.0.0.2", sizeof("127.0.0.2"));
    std::vector<check_issue> gap_issues;
    potr_internal_config_reporter r_gap = {};
    potr_internal_config_reporter_init(&r_gap, "gap", collect_issue, &gap_issues, 0);
    int ret_gap = potr_internal_config_check_service(&g, &s, POTR_CONFIG_ROLE_ALL, 0U, 0, 0, nullptr, "", 1, 1, &r_gap);

    // 2) unicast_bidir: 送信側 dst_addr1 必須、動的受信側で path2 以降拒否
    init_valid_unicast(&g, &s);
    s.type = POTR_TYPE_UNICAST_BIDIR;
    s.src_addr[0][0] = '\0';
    s.dst_addr[0][0] = '\0';
    std::vector<check_issue> bidir_send_issues;
    potr_internal_config_reporter r_bs = {};
    potr_internal_config_reporter_init(&r_bs, "bs", collect_issue, &bidir_send_issues, 0);
    int ret_bs_sender =
        potr_internal_config_check_service(&g, &s, POTR_CONFIG_ROLE_SENDER, 0U, 0, 0, nullptr, "", 1, 2, &r_bs);
    std::vector<check_issue> bidir_recv_issues;
    potr_internal_config_reporter r_br = {};
    potr_internal_config_reporter_init(&r_br, "br", collect_issue, &bidir_recv_issues, 0);
    std::memcpy(s.dst_addr[1], "127.0.0.2", sizeof("127.0.0.2"));
    int ret_br_dyn_p2 =
        potr_internal_config_check_service(&g, &s, POTR_CONFIG_ROLE_RECEIVER, 0U, 0, 0, nullptr, "", 1, 2, &r_br);

    // 3) 証明書方式の片方向 UDP 送信側は src_port > 0 必須
    init_valid_unicast(&g, &s);
    s.auth = POTR_AUTH_CERT;
    s.cert_file = "c.pem";
    s.key_file = "k.pem";
    s.pinned_certs = reinterpret_cast<const char *const *>(&s.cert_file);
    s.pinned_cert_count = 1U;
    s.src_port = 0U;
    std::vector<check_issue> cert_issues;
    potr_internal_config_reporter r_cert = {};
    potr_internal_config_reporter_init(&r_cert, "cert", collect_issue, &cert_issues, 0);
    int ret_cert_sender =
        potr_internal_config_check_service(&g, &s, POTR_CONFIG_ROLE_SENDER, 0U, 0, 0, nullptr, "", 1, 3, &r_cert);
    int ret_cert_recv =
        potr_internal_config_check_service(&g, &s, POTR_CONFIG_ROLE_RECEIVER, 0U, 0, 0, nullptr, "", 1, 3, nullptr);

    // 4) RAW path_group >= 2 -> NOT_APPLICABLE
    init_valid_unicast(&g, &s);
    s.type = POTR_TYPE_UNICAST_RAW;
    s.path_group[0] = 2U;
    std::vector<check_issue> raw_issues;
    potr_internal_config_reporter r_raw = {};
    potr_internal_config_reporter_init(&r_raw, "raw", collect_issue, &raw_issues, 0);
    int ret_raw =
        potr_internal_config_check_service(&g, &s, POTR_CONFIG_ROLE_SENDER, 0U, 0, 0, nullptr, "", 1, 4, &r_raw);

    // Assert
    // [確認_異常系] - 番号飛びのサービス構造体に対する potr_internal_config_check_service() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret_gap);

    // [確認_異常系] - POTR_CONFIG_ISSUE_INVALID_VALUE と "/src_addr3" を指定した has_issue_path() の戻り値が true であること。
    EXPECT_TRUE(has_issue_path(gap_issues, POTR_CONFIG_ISSUE_INVALID_VALUE, "/src_addr3"));

    // [確認_異常系] - 全 8 経路の番号飛びが src_addr3 と dst_addr3 の両方で検出されること。
    EXPECT_TRUE(has_issue_path(gap_issues, POTR_CONFIG_ISSUE_INVALID_VALUE, "/dst_addr3"));

    // [確認_異常系] - unicast_bidir 送信側に対する potr_internal_config_check_service() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret_bs_sender);

    // [確認_異常系] - unicast_bidir 送信側の dst_addr1 欠落が CONSTRAINT として検出されること。
    EXPECT_TRUE(has_issue_path(bidir_send_issues, POTR_CONFIG_ISSUE_CONSTRAINT, "/dst_addr1"));

    // [確認_異常系] - 動的 unicast_bidir 受信側に対する potr_internal_config_check_service() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret_br_dyn_p2);

    // [確認_異常系] - 動的 unicast_bidir 受信側の経路 2 以降が CONSTRAINT として拒否されること。
    EXPECT_TRUE(has_issue_path(bidir_recv_issues, POTR_CONFIG_ISSUE_CONSTRAINT, "/dst_addr2"));

    // [確認_異常系] - 証明書方式の片方向送信側に対する potr_internal_config_check_service() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret_cert_sender);

    // [確認_異常系] - 証明書方式の片方向送信側で src_port == 0 が拒否されること。
    EXPECT_TRUE(has_issue_path(cert_issues, POTR_CONFIG_ISSUE_CONSTRAINT, "/src_port"));

    // [確認_正常系] - 同じ設定でも受信側のみの役割検査なら src_port == 0 が許可されること。
    EXPECT_EQ(POTR_OK, ret_cert_recv);

    // [確認_異常系] - RAW 構造体に対する potr_internal_config_check_service() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, ret_raw);

    // [確認_異常系] - RAW 構造体の path_group >= 2 が NOT_APPLICABLE として拒否されること。
    EXPECT_TRUE(has_issue_path(raw_issues, POTR_CONFIG_ISSUE_NOT_APPLICABLE, "/path_group1"));
}

// NULL 引数および不正役割に対して POTR_ERR_INVALID_ARGUMENT を返すことの確認
TEST(configCheckTest, returnsInvalidArgumentForNullOrBadRole)
{
    // Arrange
    potr_global_config g;
    potr_service_def s;
    init_valid_unicast(&g, &s);

    // Pre-Assert

    // Act & Assert
    // [確認_異常系] - global と reporter に nullptr を指定した potr_internal_config_check_global() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, potr_internal_config_check_global(nullptr, nullptr, "/global", nullptr));

    // [確認_異常系] - global に nullptr を指定した potr_internal_config_check_service() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, potr_internal_config_check_service(nullptr, &s, POTR_CONFIG_ROLE_ALL, 0U, 0, 0,
                                                                            nullptr, "", 0, 0, nullptr));

    // [確認_異常系] - service に nullptr を指定した potr_internal_config_check_service() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, potr_internal_config_check_service(&g, nullptr, POTR_CONFIG_ROLE_ALL, 0U, 0, 0,
                                                                            nullptr, "", 0, 0, nullptr));

    // [確認_異常系] - global に nullptr を指定した potr_internal_config_check_all() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, potr_internal_config_check_all(nullptr, &s, POTR_ROLE_SENDER, 0U, nullptr));

    // [確認_異常系] - service に nullptr を指定した potr_internal_config_check_all() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, potr_internal_config_check_all(&g, nullptr, POTR_ROLE_SENDER, 0U, nullptr));
    int invalid_role = 99;

    // [確認_異常系] - NULL 引数および未定義の役割で POTR_ERR_INVALID_ARGUMENT となること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT,
              potr_internal_config_check_all(&g, &s, static_cast<potr_role>(invalid_role), 0U, nullptr));
}

// CIDR 解析と包含判定および名簿の重なり許容・固定必須・上限検証の確認
TEST(configCheckTest, validatesRosterAndIpv4Ranges)
{
    // Arrange

    // Pre-Assert

    // Act & Assert
    potr_internal_ipv4_range range = {};

    // [確認_正常系] - "192.0.2.128/25" を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_ipv4_range_parse("192.0.2.128/25", &range));

    // [確認_正常系] - range.is_range が 1 であること。(範囲の指定として解釈したことの確認)
    EXPECT_EQ(1U, range.is_range);
    EXPECT_EQ(25U, range.prefix_len); // [確認_正常系] - range.prefix_len が 25 であること。

    uint32_t inside = 0U;
    uint32_t outside = 0U;

    // [状態] - 範囲に含まれるアドレス 192.0.2.200 を数値で用意する。
    // [状態確認] - cplat_ipv4_parse() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_ipv4_parse("192.0.2.200", &inside));

    // [状態] - 範囲に含まれないアドレス 192.0.2.1 を数値で用意する。
    // [状態確認] - cplat_ipv4_parse() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_ipv4_parse("192.0.2.1", &outside));

    // [確認_正常系] - 範囲内のアドレスに対する potr_internal_ipv4_range_contains() の戻り値が 1 であること。
    EXPECT_EQ(1, potr_internal_ipv4_range_contains(&range, inside));

    // [確認_正常系] - 範囲外のアドレスに対する potr_internal_ipv4_range_contains() の戻り値が 0 であること。
    EXPECT_EQ(0, potr_internal_ipv4_range_contains(&range, outside));

    // [確認_異常系] - "192.0.2.0/33" を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_ERR_INVALID_CONFIG であること。(プレフィックス長の上限 32 を超える指定を拒否することの確認)
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_ipv4_range_parse("192.0.2.0/33", &range));

    // [確認_異常系] - "192.0.2.0/08" を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_ERR_INVALID_CONFIG であること。(先頭に 0 が付くプレフィックス長を拒否することの確認)
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_ipv4_range_parse("192.0.2.0/08", &range));

    // [確認_異常系] - 空文字列を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_ipv4_range_parse("", &range));

    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "192.0.2.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "192.0.2.1";
    members[2].member_id = 3U;
    members[2].addr[0] = "192.0.2.0/24";
    potr_service_def s = {};
    s.members = members;
    s.member_count = 3U;

    // [確認_正常系] - アドレスが重なる名簿に対する potr_internal_roster_validate() の戻り値が POTR_OK であること。(アドレスの重なりを誤りとしないことの確認)
    EXPECT_EQ(POTR_OK, potr_internal_roster_validate(&s, 1U, 1, 1U));

    // [確認_異常系] - 自局を除く固定のメンバーが 2 局で、max_peers に 1 を指定した potr_internal_roster_validate() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_roster_validate(&s, 3U, 1, 1U));

    potr_member_def range_only[1] = {};
    range_only[0].member_id = 10U;
    range_only[0].addr[0] = "192.0.2.0/24";
    s.members = range_only;
    s.member_count = 1U;

    // [確認_異常系] - 範囲のメンバーだけの名簿に、固定のメンバーを必須と指定した potr_internal_roster_validate() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_roster_validate(&s, 0U, 1, 10U));

    // [確認_正常系] - 範囲のメンバーだけの名簿に、固定のメンバーを必須としない指定をした potr_internal_roster_validate() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_roster_validate(&s, 0U, 0, 10U));

    members[1].member_id = 1U;
    s.members = members;
    s.member_count = 2U;

    // [確認_異常系] - メンバー ID が重複する名簿に対する potr_internal_roster_validate() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_roster_validate(&s, 0U, 0, 10U));
    members[1].member_id = 0U;

    // [確認_異常系] - メンバー ID が 0 の要素を含む名簿に対する potr_internal_roster_validate() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_roster_validate(&s, 0U, 0, 10U));
}

// 自局アドレスの列挙結果が 0 件・1 件・2 件以上・失敗の場合の自動判定結果の確認
TEST(configCheckTest, resolvesLocalMemberIdUsingCplatEnumeration)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "192.0.2.1";
    members[0].addr[1] = "198.51.100.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "192.0.2.128/25";
    potr_service_def s = {};
    s.members = members;
    s.member_count = 2U;

    uint32_t addr1 = 0U;
    uint32_t addr1_p2 = 0U;
    uint32_t addr2 = 0U;
    uint32_t addr_other = 0U;

    // [状態] - メンバー 1 の経路 1 のアドレス 192.0.2.1 を数値で用意する。
    // [状態確認] - cplat_ipv4_parse() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_ipv4_parse("192.0.2.1", &addr1));

    // [状態] - メンバー 1 の経路 2 のアドレス 198.51.100.1 を数値で用意する。
    // [状態確認] - cplat_ipv4_parse() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_ipv4_parse("198.51.100.1", &addr1_p2));

    // [状態] - メンバー 2 の範囲に含まれるアドレス 192.0.2.200 を数値で用意する。
    // [状態確認] - cplat_ipv4_parse() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_ipv4_parse("192.0.2.200", &addr2));

    // [状態] - 名簿のどのメンバーにも一致しないアドレス 203.0.113.10 を数値で用意する。
    // [状態確認] - cplat_ipv4_parse() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_ipv4_parse("203.0.113.10", &addr_other));

    uint32_t resolved = 0U;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_net_local_ipv4_addresses() が 2 回呼び出されること。
    // [Pre-Assert手順] - cplat_net_local_ipv4_addresses() から、1 回目は件数 2 を、2 回目はメンバー 1 の 2 経路のアドレスを設定して CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _))
        .WillOnce(
            [](uint32_t *, size_t, size_t *count_out)
            {
                *count_out = 2U;
                return CPLAT_OK;
            })
        .WillOnce(
            [addr1, addr1_p2](uint32_t *out, size_t, size_t *count_out)
            {
                out[0] = addr1;
                out[1] = addr1_p2;
                *count_out = 2U;
                return CPLAT_OK;
            });

    // Act & Assert
    // [確認_正常系] - potr_internal_member_id_resolve() の戻り値が POTR_OK であること。(同じメンバーの 2 経路への一致を 1 件と数えることの確認)
    EXPECT_EQ(POTR_OK, potr_internal_member_id_resolve(&s, &resolved));
    EXPECT_EQ(1U, resolved); // [確認_正常系] - resolved が 1 であること。

    // Pre-Assert_2
    // [Pre-Assert確認_異常系] - cplat_net_local_ipv4_addresses() が 2 回呼び出されること。
    // [Pre-Assert手順] - cplat_net_local_ipv4_addresses() から、1 回目は件数 1 を、2 回目は名簿にないアドレスを設定して CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _))
        .WillOnce(
            [](uint32_t *, size_t, size_t *count_out)
            {
                *count_out = 1U;
                return CPLAT_OK;
            })
        .WillOnce(
            [addr_other](uint32_t *out, size_t, size_t *count_out)
            {
                out[0] = addr_other;
                *count_out = 1U;
                return CPLAT_OK;
            });

    // Act & Assert
    // [確認_異常系] - どのメンバーにも一致しない場合の potr_internal_member_id_resolve() の戻り値が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, potr_internal_member_id_resolve(&s, &resolved));

    // Pre-Assert_3
    // [Pre-Assert確認_異常系] - cplat_net_local_ipv4_addresses() が 2 回呼び出されること。
    // [Pre-Assert手順] - cplat_net_local_ipv4_addresses() から、1 回目は件数 2 を、2 回目はメンバー 1 とメンバー 2 のアドレスを設定して CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _))
        .WillOnce(
            [](uint32_t *, size_t, size_t *count_out)
            {
                *count_out = 2U;
                return CPLAT_OK;
            })
        .WillOnce(
            [addr1, addr2](uint32_t *out, size_t, size_t *count_out)
            {
                out[0] = addr1;
                out[1] = addr2;
                *count_out = 2U;
                return CPLAT_OK;
            });

    // Act & Assert
    // [確認_異常系] - 2 メンバーに一致した場合の potr_internal_member_id_resolve() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_member_id_resolve(&s, &resolved));

    // Pre-Assert_4
    // [Pre-Assert確認_異常系] - cplat_net_local_ipv4_addresses() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_net_local_ipv4_addresses() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _)).WillOnce(Return(CPLAT_ERR_UNKNOWN));

    // Act & Assert
    // [確認_異常系] - アドレスを列挙できない場合の potr_internal_member_id_resolve() の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, potr_internal_member_id_resolve(&s, &resolved));
}

// 非 GROUP 種別での role / member_id / callback / bind_addrs 検証の確認
TEST(configCheckTest, validatesRoleMemberCallbackAndBindAddrsForNonGroup)
{
    // Arrange
    potr_service_def s = {};
    s.type = POTR_TYPE_UNICAST;
    const char *bind_addrs[1] = {"127.0.0.1"};

    // Pre-Assert

    // Act & Assert
    // [確認_正常系] - POTR_ROLE_SENDER とメンバー ID 0 を指定した potr_internal_validate_role_member_callback() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_validate_role_member_callback(POTR_TYPE_UNICAST, POTR_ROLE_SENDER, 0U, nullptr));

    // [確認_異常系] - POTR_ROLE_SENDER とメンバー ID 1 を指定した potr_internal_validate_role_member_callback() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。(GROUP 以外の種別でメンバー ID を拒否することの確認)
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT,
              potr_internal_validate_role_member_callback(POTR_TYPE_UNICAST, POTR_ROLE_SENDER, 1U, nullptr));

    // [確認_異常系] - POTR_ROLE_MEMBER を指定した potr_internal_validate_role_member_callback() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。(GROUP 以外の種別でメンバーの役割を拒否することの確認)
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT,
              potr_internal_validate_role_member_callback(POTR_TYPE_UNICAST, POTR_ROLE_MEMBER, 1U, nullptr));

    // [確認_正常系] - bind_addrs に nullptr、要素数に 0 を指定した potr_internal_bind_addrs_validate() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_bind_addrs_validate(&s, 0U, nullptr, 0U));

    // [確認_異常系] - bind_addrs に nullptr、要素数に 1 を指定した potr_internal_bind_addrs_validate() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, potr_internal_bind_addrs_validate(&s, 0U, nullptr, 1U));

    // [確認_異常系] - bind_addrs に 1 個のアドレスを指定した potr_internal_bind_addrs_validate() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。(GROUP 以外の種別で bind アドレスを拒否することの確認)
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, potr_internal_bind_addrs_validate(&s, 0U, bind_addrs, 1U));
}

namespace
{

/** 種別ごとの、送信役のコールバックの扱いです。 */
struct SenderCallbackParam
{
    const char *name;
    potr_type type;
    int is_bidirectional_pair; /**< 送信役もコールバックを必要とする旧種別なら 1、片方向か N 対 1 なら 0。 */
};

void PrintTo(const SenderCallbackParam &, std::ostream *);
void PrintTo(const SenderCallbackParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type)
        << ", is_bidirectional_pair: " << p.is_bidirectional_pair;
}

void ignore_event(int64_t, potr_peer_id, potr_event, const void *, size_t) {}

} // namespace

class configCheckSenderCallbackTest : public TestWithParam<SenderCallbackParam>
{
};

// 片方向 7 種では送信役のコールバックの登録だけを拒否し、受信役ではコールバックの省略だけを拒否することの確認 (AC-02、AC-15)
TEST_P(configCheckSenderCallbackTest, sender_callback_is_accepted_only_for_bidirectional_pairs)
{
    // Arrange
    const SenderCallbackParam &param = GetParam();
    int expected_with = POTR_ERR_INVALID_ARGUMENT;
    int expected_without = POTR_OK;

    if (param.is_bidirectional_pair != 0)
    {
        expected_with = POTR_OK;
        expected_without = POTR_ERR_INVALID_ARGUMENT;
    } // [状態] - 送信役で期待する戻り値を、param.is_bidirectional_pair から決める。

    // Pre-Assert

    // Act
    // [手順] - 送信役と受信役のそれぞれで、コールバックの有無を変えて potr_internal_validate_role_member_callback() を呼び出す。
    const int sender_with = potr_internal_validate_role_member_callback(param.type, POTR_ROLE_SENDER, 0U, ignore_event);
    const int sender_without = potr_internal_validate_role_member_callback(param.type, POTR_ROLE_SENDER, 0U, nullptr);
    const int receiver_with =
        potr_internal_validate_role_member_callback(param.type, POTR_ROLE_RECEIVER, 0U, ignore_event);
    const int receiver_without =
        potr_internal_validate_role_member_callback(param.type, POTR_ROLE_RECEIVER, 0U, nullptr);

    // Assert
    EXPECT_EQ(expected_with, sender_with); // [確認_異常系 回数=PARAM] - sender_with が expected_with であること。

    // [確認_正常系 回数=PARAM] - sender_without が expected_without であること。
    EXPECT_EQ(expected_without, sender_without);
    EXPECT_EQ(POTR_OK, receiver_with); // [確認_正常系 回数=PARAM] - receiver_with が POTR_OK であること。

    // [確認_異常系 回数=PARAM] - receiver_without が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, receiver_without);
}

INSTANTIATE_TEST_SUITE_P(Types, configCheckSenderCallbackTest,
                         Values(SenderCallbackParam{"unicast_raw", POTR_TYPE_UNICAST_RAW, 0},
                                SenderCallbackParam{"multicast_raw", POTR_TYPE_MULTICAST_RAW, 0},
                                SenderCallbackParam{"broadcast_raw", POTR_TYPE_BROADCAST_RAW, 0},
                                SenderCallbackParam{"unicast", POTR_TYPE_UNICAST, 0},
                                SenderCallbackParam{"multicast", POTR_TYPE_MULTICAST, 0},
                                SenderCallbackParam{"broadcast", POTR_TYPE_BROADCAST, 0},
                                SenderCallbackParam{"tcp", POTR_TYPE_TCP, 0},
                                SenderCallbackParam{"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 1},
                                SenderCallbackParam{"tcp_bidir", POTR_TYPE_TCP_BIDIR, 1}),
                         [](const TestParamInfo<SenderCallbackParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** GROUP で指定する役割、メンバー ID、コールバックの組と、期待する戻り値です。 */
struct GroupRoleParam
{
    const char *name;
    potr_recv_fn callback;
    potr_role role;
    uint32_t member_id;
    int expected_ret;
    int _pad;
};

void PrintTo(const GroupRoleParam &, std::ostream *);
void PrintTo(const GroupRoleParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", role: " << static_cast<int>(p.role) << ", member_id: " << p.member_id
        << ", has_callback: " << (p.callback != nullptr) << ", expected_ret: " << p.expected_ret;
}

} // namespace

class configCheckGroupRoleTest : public TestWithParam<GroupRoleParam>
{
};

// GROUP では、メンバーの役割、0 以外のメンバー ID、コールバックがそろった場合だけ受け付けることの確認 (AC-03)
TEST_P(configCheckGroupRoleTest, requires_member_role_id_and_callback)
{
    // Arrange
    const GroupRoleParam &param = GetParam();

    // Pre-Assert

    // Act
    // [手順] - param の役割、メンバー ID、コールバックを指定して potr_internal_validate_role_member_callback() を呼び出す。
    const int ret = potr_internal_validate_role_member_callback(POTR_TYPE_UNICAST_RAW_GROUP, param.role,
                                                                param.member_id, param.callback);

    // Assert
    // [確認_正常系 回数=PARAM] - potr_internal_validate_role_member_callback() の戻り値が param.expected_ret であること。
    EXPECT_EQ(param.expected_ret, ret);
}

INSTANTIATE_TEST_SUITE_P(
    Roles, configCheckGroupRoleTest,
    Values(GroupRoleParam{"member", ignore_event, POTR_ROLE_MEMBER, 1U, POTR_OK, 0},
           GroupRoleParam{"largest_member_id", ignore_event, POTR_ROLE_MEMBER, UINT32_MAX, POTR_OK, 0},
           GroupRoleParam{"sender", ignore_event, POTR_ROLE_SENDER, 1U, POTR_ERR_INVALID_ARGUMENT, 0},
           GroupRoleParam{"receiver", ignore_event, POTR_ROLE_RECEIVER, 1U, POTR_ERR_INVALID_ARGUMENT, 0},
           GroupRoleParam{"no_member_id", ignore_event, POTR_ROLE_MEMBER, 0U, POTR_ERR_INVALID_ARGUMENT, 0},
           GroupRoleParam{"no_callback", nullptr, POTR_ROLE_MEMBER, 1U, POTR_ERR_INVALID_ARGUMENT, 0}),
    [](const TestParamInfo<GroupRoleParam> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** 構造体の直接指定で、GROUP の定義の 1 項目だけを変えた条件です。 */
struct GroupDefinitionParam
{
    const char *name;
    const char *key_path; /**< 誤りを報告する項目。受け付ける設定では空文字列。 */
    potr_config_issue_kind kind;
    int type; /**< 通信種別の値。 */
    uint16_t port;
    uint16_t dst_port;
    uint16_t src_port;
    uint16_t _pad;
    potr_time_control interval; /**< サービスの監視の間隔の指定。 */
    potr_time_control timeout;  /**< サービスの監視の期限の指定。 */
    potr_time_control global_interval;
    potr_time_control global_timeout;
};

void PrintTo(const GroupDefinitionParam &, std::ostream *);
void PrintTo(const GroupDefinitionParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << p.type << ", port: " << p.port << ", dst_port: " << p.dst_port
        << ", src_port: " << p.src_port << ", interval: " << static_cast<int>(p.interval)
        << ", timeout: " << static_cast<int>(p.timeout) << ", global_interval: " << static_cast<int>(p.global_interval)
        << ", global_timeout: " << static_cast<int>(p.global_timeout) << ", key_path: \"" << p.key_path << "\"";
}

} // namespace

class configCheckGroupDefinitionTest : public TestWithParam<GroupDefinitionParam>
{
};

// 構造体の直接指定で、GROUP の旧ポート項目、ポートの欠落、無効な監視の間隔と期限、未実装の種別の値を拒否することの確認 (AC-02、AC-03)
TEST_P(configCheckGroupDefinitionTest, rejects_group_definition_errors)
{
    // Arrange
    const GroupDefinitionParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    potr_global_config global = {};
    potr_service_def service = {};
    potr_member_def members[2] = {};
    std::vector<check_issue> issues;
    potr_internal_config_reporter reporter = {};
    const std::string key_path = param.key_path;
    int expected_ret = POTR_OK;

    potr_internal_config_global_init_defaults(&global);
    potr_internal_config_service_init_defaults(&service, 1001);
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.1.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.1.2";
    service.type = static_cast<potr_type>(param.type);
    service.port = param.port;
    service.dst_port = param.dst_port;
    service.src_port = param.src_port;
    service.members = members;
    service.member_count = 2U;
    set_time_ms(&global.udp_health_interval, 3000, param.global_interval);
    set_time_ms(&global.udp_health_timeout, 10000, param.global_timeout);
    set_time_ms(&service.health_interval, 3000, param.interval);
    set_time_ms(&service.health_timeout, 10000, param.timeout);
    potr_internal_config_reporter_init(&reporter, "(test)", collect_issue, &issues, 0);

    // [状態] - 固定局 2 件の GROUP のサービスに、param の種別、ポート、監視の間隔と期限の指定を設定する。
    if (!key_path.empty())
    {
        expected_ret = POTR_ERR_INVALID_CONFIG;
    }

    // Pre-Assert

    // Act
    // [手順] - メンバーの役割と自局の ID 1 を指定して potr_internal_config_check_all() を呼び出す。
    const int ret = potr_internal_config_check_all(&global, &service, POTR_ROLE_MEMBER, 1U, &reporter);

    // Assert
    // [確認_正常系 回数=PARAM] - potr_internal_config_check_all() の戻り値が expected_ret であること。
    EXPECT_EQ(expected_ret, ret);

    // [確認_正常系 回数=PARAM] - issues.empty() の戻り値が、key_path.empty() の戻り値と一致すること。
    EXPECT_EQ(key_path.empty(), issues.empty());

    // [確認_正常系 回数=PARAM] - param.kind と key_path を指定した has_issue_path() の戻り値が、受け付ける設定では false、拒否する設定では true であること。
    EXPECT_EQ(!key_path.empty(), has_issue_path(issues, param.kind, key_path));
}

INSTANTIATE_TEST_SUITE_P(
    Definitions, configCheckGroupDefinitionTest,
    Values(GroupDefinitionParam{"accepted", "", POTR_CONFIG_ISSUE_SYNTAX, 11, 5001U, 0U, 0U, 0U,
                                POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_VALUE,
                                POTR_TIME_CONTROL_VALUE},
           GroupDefinitionParam{"dst_port", "/dst_port", POTR_CONFIG_ISSUE_NOT_APPLICABLE, 11, 5001U, 5001U, 0U, 0U,
                                POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_VALUE,
                                POTR_TIME_CONTROL_VALUE},
           GroupDefinitionParam{"src_port", "/src_port", POTR_CONFIG_ISSUE_NOT_APPLICABLE, 11, 5001U, 0U, 5001U, 0U,
                                POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_VALUE,
                                POTR_TIME_CONTROL_VALUE},
           GroupDefinitionParam{"zero_port", "/port", POTR_CONFIG_ISSUE_MISSING, 11, 0U, 0U, 0U, 0U,
                                POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_VALUE,
                                POTR_TIME_CONTROL_VALUE},
           GroupDefinitionParam{"service_interval_disabled", "/health_interval", POTR_CONFIG_ISSUE_CONSTRAINT, 11,
                                5001U, 0U, 0U, 0U, POTR_TIME_CONTROL_DISABLED, POTR_TIME_CONTROL_INHERIT,
                                POTR_TIME_CONTROL_VALUE, POTR_TIME_CONTROL_VALUE},
           GroupDefinitionParam{"service_timeout_disabled", "/health_timeout", POTR_CONFIG_ISSUE_CONSTRAINT, 11, 5001U,
                                0U, 0U, 0U, POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_DISABLED,
                                POTR_TIME_CONTROL_VALUE, POTR_TIME_CONTROL_VALUE},
           GroupDefinitionParam{"inherited_interval_disabled", "/health_interval", POTR_CONFIG_ISSUE_CONSTRAINT, 11,
                                5001U, 0U, 0U, 0U, POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_INHERIT,
                                POTR_TIME_CONTROL_DISABLED, POTR_TIME_CONTROL_VALUE},
           GroupDefinitionParam{"inherited_timeout_disabled", "/health_timeout", POTR_CONFIG_ISSUE_CONSTRAINT, 11,
                                5001U, 0U, 0U, 0U, POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_INHERIT,
                                POTR_TIME_CONTROL_VALUE, POTR_TIME_CONTROL_DISABLED},
           GroupDefinitionParam{"unimplemented_type_12", "/type", POTR_CONFIG_ISSUE_INVALID_VALUE, 12, 5001U, 0U, 0U,
                                0U, POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_VALUE,
                                POTR_TIME_CONTROL_VALUE},
           GroupDefinitionParam{"unimplemented_type_17", "/type", POTR_CONFIG_ISSUE_INVALID_VALUE, 17, 5001U, 0U, 0U,
                                0U, POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_INHERIT, POTR_TIME_CONTROL_VALUE,
                                POTR_TIME_CONTROL_VALUE}),
    [](const TestParamInfo<GroupDefinitionParam> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** 名簿と、認証の失敗の基準を決める局の数の組です。 */
struct RosterStationParam
{
    const char *name;
    std::vector<std::vector<const char *>> members; /**< メンバーごとの、経路 1 からのアドレス。nullptr は経路なし。 */
    uint64_t expected_stations;
    uint64_t expected_threshold; /**< 局の数を 2 のべきに切り上げて 2^52 を割った値。0 は設定エラー。 */
};

void PrintTo(const RosterStationParam &, std::ostream *);
void PrintTo(const RosterStationParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", members: " << p.members.size() << ", expected_stations: " << p.expected_stations
        << ", expected_threshold: " << p.expected_threshold;
}

} // namespace

class configCheckRosterStationTest : public TestWithParam<RosterStationParam>
{
};

// GROUP の名簿の固定のメンバーの数と、範囲に含まれるアドレスの数の合計から、認証の失敗の基準を求めることの確認 (AC-29)
TEST_P(configCheckRosterStationTest, counts_fixed_members_and_range_addresses)
{
    // Arrange
    const RosterStationParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    potr_global_config global = {};
    potr_service_def service = {};
    std::vector<potr_member_def> members(param.members.size());
    std::vector<check_issue> issues;
    potr_internal_config_reporter reporter = {};
    uint64_t stations = 0U;
    uint64_t threshold = 0U;
    int expected_ret = POTR_OK;

    potr_internal_config_global_init_defaults(&global);
    potr_internal_config_service_init_defaults(&service, 1001);

    for (size_t i = 0U; i < members.size(); i++)
    {
        members[i].member_id = static_cast<uint32_t>(i + 1U);

        for (size_t path = 0U; path < param.members[i].size(); path++)
        {
            members[i].addr[path] = param.members[i][path];
        }
    }

    service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    service.port = 5001U;
    service.members = members.data();
    service.member_count = members.size();
    service.encrypt_enabled = 1; // [状態] - param の名簿を持ち、事前共有鍵で暗号化する GROUP のサービスを用意する。
    potr_internal_config_reporter_init(&reporter, "(test)", collect_issue, &issues, 0);

    if (param.expected_threshold == 0U)
    {
        expected_ret = POTR_ERR_INVALID_CONFIG;
    }

    // Pre-Assert

    // Act
    // [手順] - potr_internal_auth_failure_service_stations() を呼び出す。
    const int stations_ret = potr_internal_auth_failure_service_stations(&service, service.max_peers, &stations);

    // [手順] - 求めた局の数を指定して potr_internal_auth_failure_threshold() を呼び出す。
    const int threshold_ret = potr_internal_auth_failure_threshold(stations, &threshold);

    // [手順] - 自局の ID 1 を指定して potr_internal_config_check_all() を呼び出す。
    const int check_ret = potr_internal_config_check_all(&global, &service, POTR_ROLE_MEMBER, 1U, &reporter);

    // Assert
    EXPECT_EQ(POTR_OK, stations_ret); // [確認_正常系 回数=PARAM] - stations_ret が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - stations が param.expected_stations と一致すること。
    EXPECT_EQ(param.expected_stations, stations);
    EXPECT_EQ(expected_ret, threshold_ret); // [確認_正常系 回数=PARAM] - threshold_ret が expected_ret であること。

    // [確認_正常系 回数=PARAM] - threshold が param.expected_threshold と一致すること。
    EXPECT_EQ(param.expected_threshold, threshold);
    EXPECT_EQ(expected_ret, check_ret); // [確認_正常系 回数=PARAM] - check_ret が expected_ret であること。

    // [確認_正常系 回数=PARAM] - POTR_CONFIG_ISSUE_OUT_OF_RANGE と "/members" を指定した has_issue_path() の戻り値が、拒否する設定だけで true であること。
    EXPECT_EQ(param.expected_threshold == 0U, has_issue_path(issues, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/members"));
}

INSTANTIATE_TEST_SUITE_P(
    Rosters, configCheckRosterStationTest,
    Values(RosterStationParam{"one_fixed", {{"192.0.2.1"}}, 1U, UINT64_C(1) << 52},
           RosterStationParam{"two_fixed", {{"192.0.2.1"}, {"192.0.2.2"}}, 2U, UINT64_C(1) << 51},
           RosterStationParam{"three_fixed", {{"192.0.2.1"}, {"192.0.2.2"}, {"192.0.2.3"}}, 3U, UINT64_C(1) << 50},
           RosterStationParam{
               "design_example_1001",
               {{"192.0.2.1", "198.51.100.1"}, {"192.0.2.2", "198.51.100.2"}, {"192.0.2.128/25", "198.51.100.128/25"}},
               130U,
               UINT64_C(1) << 44},
           RosterStationParam{"larger_path_is_counted",
                              {{"192.0.2.1", "198.51.100.1"}, {"192.0.2.128/28", "198.51.100.128/26"}},
                              65U,
                              UINT64_C(1) << 45},
           RosterStationParam{"single_address_range", {{"192.0.2.1"}, {"192.0.2.9/32"}}, 2U, UINT64_C(1) << 51},
           RosterStationParam{"largest_accepted",
                              {{"192.0.2.1"},
                               {"192.0.2.2"},
                               {"10.0.0.0/17"},
                               {"10.0.128.0/18"},
                               {"10.0.192.0/19"},
                               {"10.0.224.0/20"},
                               {"10.0.240.0/21"},
                               {"10.0.248.0/22"},
                               {"10.0.252.0/23"},
                               {"10.0.254.0/24"},
                               {"10.0.255.0/25"},
                               {"10.0.255.128/26"},
                               {"10.0.255.192/27"},
                               {"10.0.255.224/28"},
                               {"10.0.255.240/29"},
                               {"10.0.255.248/30"},
                               {"10.0.255.252/31"}},
                              65536U,
                              UINT64_C(1) << 36},
           RosterStationParam{"one_over_limit", {{"192.0.2.1"}, {"10.0.0.0/16"}}, 65537U, 0U}),
    [](const TestParamInfo<RosterStationParam> &param_info) { return std::string(param_info.param.name); });

// 認証失敗の停止基準を算出する局数上限 (2^16 = 65,536) と基準下限 (2^36) の境界確認 (AC-29)
TEST(configCheckTest, validatesAuthFailureStationCountAndThresholdLimit)
{
    // Arrange
    uint64_t stations = 0U;
    uint64_t threshold = 0U;

    // Pre-Assert

    // Act & Assert
    // 1、2、2 のべきでない値 (3)、設定例 1001 (130 -> 256 -> 2^44)、上限 (65536 -> 2^36)、超過 (65537)
    // [確認_正常系] - 局数に 1 を指定した potr_internal_auth_failure_threshold() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_auth_failure_threshold(1U, &threshold));
    EXPECT_EQ(UINT64_C(1) << 52, threshold); // [確認_正常系] - threshold が 2^52 であること。

    // [確認_正常系] - 局数に 2 を指定した potr_internal_auth_failure_threshold() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_auth_failure_threshold(2U, &threshold));
    EXPECT_EQ(UINT64_C(1) << 51, threshold); // [確認_正常系] - threshold が 2^51 であること。

    // [確認_正常系] - 局数に 3 を指定した potr_internal_auth_failure_threshold() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_auth_failure_threshold(3U, &threshold));

    // [確認_正常系] - threshold が 2^50 であること。(2 のべきでない局数を 4 に切り上げることの確認)
    EXPECT_EQ(UINT64_C(1) << 50, threshold);

    // [確認_正常系] - 局数に 130 を指定した potr_internal_auth_failure_threshold() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_auth_failure_threshold(130U, &threshold));

    // [確認_正常系] - threshold が 2^44 であること。(局数を 256 に切り上げることの確認)
    EXPECT_EQ(UINT64_C(1) << 44, threshold);

    // [確認_正常系] - 局数に 65536 を指定した potr_internal_auth_failure_threshold() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_auth_failure_threshold(65536U, &threshold));

    // [確認_正常系] - threshold が 2^36 であること。(局数の上限で基準の下限になることの確認)
    EXPECT_EQ(UINT64_C(1) << 36, threshold);

    // [確認_異常系] - 局数に 65537 を指定した potr_internal_auth_failure_threshold() の戻り値が POTR_ERR_INVALID_CONFIG であること。(局数の上限 65536 を超える指定を拒否することの確認)
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_auth_failure_threshold(65537U, &threshold));

    // 種別ごとの局数計算: unicast=2, multicast=1 (補正なし), unicast_bidir_n1=max_peers+1
    potr_service_def s = {};
    s.type = POTR_TYPE_UNICAST;

    // [確認_正常系] - unicast に対する potr_internal_auth_failure_service_stations() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_auth_failure_service_stations(&s, 0U, &stations));
    EXPECT_EQ(2U, stations); // [確認_正常系] - stations が 2 であること。

    s.type = POTR_TYPE_MULTICAST;

    // [確認_正常系] - multicast に対する potr_internal_auth_failure_service_stations() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_auth_failure_service_stations(&s, 0U, &stations));
    EXPECT_EQ(1U, stations); // [確認_正常系] - stations が 1 であること。(受信者の数で補正しないことの確認)

    s.type = POTR_TYPE_UNICAST_BIDIR_N1;

    // [確認_正常系] - max_peers が 1024 の unicast_bidir_n1 に対する potr_internal_auth_failure_service_stations() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_auth_failure_service_stations(&s, 1024U, &stations));
    EXPECT_EQ(1025U, stations); // [確認_正常系] - stations が 1025 であること。(max_peers に 1 を加えることの確認)

    // [確認_正常系] - max_peers が 65535 の unicast_bidir_n1 に対する potr_internal_auth_failure_service_stations() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_auth_failure_service_stations(&s, 65535U, &stations));
    EXPECT_EQ(65536U, stations); // [確認_正常系] - stations が 65536 であること。

    // [確認_正常系] - max_peers が 65535 の場合の局数を指定した potr_internal_auth_failure_threshold() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_auth_failure_threshold(stations, &threshold));
    EXPECT_EQ(UINT64_C(1) << 36, threshold); // [確認_正常系] - threshold が 2^36 であること。

    // [確認_正常系] - max_peers が 65536 の unicast_bidir_n1 に対する potr_internal_auth_failure_service_stations() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_auth_failure_service_stations(&s, 65536U, &stations));
    EXPECT_EQ(65537U, stations); // [確認_正常系] - stations が 65537 であること。

    // [確認_異常系] - max_peers が 65536 の場合の局数を指定した potr_internal_auth_failure_threshold() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_auth_failure_threshold(stations, &threshold));

    // 設定検証で暗号化有効な unicast_bidir_n1 の max_peers=65536 を設定エラーにする
    potr_global_config global = {};
    potr_service_def n1 = {};
    potr_internal_config_global_init_defaults(&global);
    potr_internal_config_service_init_defaults(&n1, 1001);
    n1.type = POTR_TYPE_UNICAST_BIDIR_N1;
    n1.dst_port = 12345U;
    n1.encrypt_enabled = 1;
    n1.max_peers = 65535U;

    std::vector<check_issue> issues;
    potr_internal_config_reporter reporter = {};
    potr_internal_config_reporter_init(&reporter, "(test)", collect_issue, &issues, 0);

    // [確認_正常系] - 暗号化が有効で max_peers が 65535 の設定に対する potr_internal_config_check_all() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_config_check_all(&global, &n1, POTR_ROLE_RECEIVER, 0U, &reporter));
    EXPECT_TRUE(issues.empty()); // [確認_正常系] - issues が空であること。(誤りを報告しないことの確認)

    issues.clear();
    n1.max_peers = 65536U;

    // [確認_異常系] - 暗号化が有効で max_peers が 65536 の設定に対する potr_internal_config_check_all() の戻り値が POTR_ERR_INVALID_CONFIG であること。
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, potr_internal_config_check_all(&global, &n1, POTR_ROLE_RECEIVER, 0U, &reporter));

    // [確認_異常系] - issues に、"/max_peers" に対する POTR_CONFIG_ISSUE_OUT_OF_RANGE が含まれること。
    EXPECT_TRUE(has_issue_path(issues, POTR_CONFIG_ISSUE_OUT_OF_RANGE, "/max_peers"));

    // 平文 (encrypt_enabled=0) では認証失敗の計数がないためエラーにしない
    issues.clear();
    n1.encrypt_enabled = 0;

    // [確認_正常系] - 平文で max_peers が 65536 の設定に対する potr_internal_config_check_all() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_config_check_all(&global, &n1, POTR_ROLE_RECEIVER, 0U, &reporter));
    EXPECT_TRUE(issues.empty()); // [確認_正常系] - issues が空であること。(平文では局数の上限を適用しないことの確認)
}

namespace
{

/** max_peers と比べる固定の相手の数の、境界の条件です。 */
struct FixedPeerLimitParam
{
    const char *name;
    int has_range; /**< 範囲のメンバーを名簿に加えるなら 1。 */
    uint32_t self_member_id;
    uint32_t max_peers;
    int expected_ret;
};

void PrintTo(const FixedPeerLimitParam &, std::ostream *);
void PrintTo(const FixedPeerLimitParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", has_range: " << p.has_range << ", self_member_id: " << p.self_member_id
        << ", max_peers: " << p.max_peers << ", expected_ret: " << p.expected_ret;
}

} // namespace

class configCheckFixedPeerLimitTest : public TestWithParam<FixedPeerLimitParam>
{
};

// 固定のメンバー 3 局の名簿で、自局を除いた固定の相手の数だけを max_peers と比べることの確認
TEST_P(configCheckFixedPeerLimitTest, compares_only_fixed_peers_other_than_self)
{
    // Arrange
    // [状態] - 固定のメンバー 1 から 3 を持ち、param.has_range が 1 なら範囲のメンバー 4 を加えた名簿を用意する。
    const FixedPeerLimitParam &param = GetParam();
    potr_member_def members[4] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "192.0.2.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "192.0.2.2";
    members[2].member_id = 3U;
    members[2].addr[0] = "192.0.2.3";
    members[3].member_id = 4U;
    members[3].addr[0] = "192.0.2.128/25";
    potr_service_def service = {};
    service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    service.members = members;
    service.member_count = 3U;

    if (param.has_range != 0)
    {
        service.member_count = 4U;
    }

    // Pre-Assert

    // Act
    // [手順] - param の自局の ID と max_peers を指定して potr_internal_roster_validate() を呼び出す。
    int ret = potr_internal_roster_validate(&service, param.self_member_id, 1, param.max_peers);

    // Assert
    // [確認_正常系] - potr_internal_roster_validate() の戻り値が param.expected_ret であること。
    EXPECT_EQ(param.expected_ret, ret);
}

INSTANTIATE_TEST_SUITE_P(Boundaries, configCheckFixedPeerLimitTest,
                         Values(FixedPeerLimitParam{"unknown_self_fixed_only_equal", 0, 0U, 2U, POTR_OK},
                                FixedPeerLimitParam{"unknown_self_fixed_only_over", 0, 0U, 1U, POTR_ERR_INVALID_CONFIG},
                                FixedPeerLimitParam{"unknown_self_with_range_equal", 1, 0U, 3U, POTR_OK},
                                FixedPeerLimitParam{"unknown_self_with_range_over", 1, 0U, 2U, POTR_ERR_INVALID_CONFIG},
                                FixedPeerLimitParam{"fixed_self_equal", 1, 1U, 2U, POTR_OK},
                                FixedPeerLimitParam{"fixed_self_over", 1, 1U, 1U, POTR_ERR_INVALID_CONFIG},
                                FixedPeerLimitParam{"range_self_equal", 1, 4U, 3U, POTR_OK},
                                FixedPeerLimitParam{"range_self_over", 1, 4U, 2U, POTR_ERR_INVALID_CONFIG}),
                         [](const TestParamInfo<FixedPeerLimitParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 監視の間隔と期限の大小の条件です。0 はグローバル設定を使うことを表します。 */
struct HealthTimeoutOrderParam
{
    const char *name;
    int64_t global_interval_ns;
    int64_t global_timeout_ns;
    int64_t service_interval_ns;
    int64_t service_timeout_ns;
    potr_type type;
    int is_accepted; /**< 設定を受け付けるなら 1。 */
};

void PrintTo(const HealthTimeoutOrderParam &, std::ostream *);
void PrintTo(const HealthTimeoutOrderParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << p.type << ", global_interval_ns: " << p.global_interval_ns
        << ", global_timeout_ns: " << p.global_timeout_ns << ", service_interval_ns: " << p.service_interval_ns
        << ", service_timeout_ns: " << p.service_timeout_ns << ", is_accepted: " << p.is_accepted;
}

void set_time_ns_or_inherit(potr_time_setting *setting, int64_t nanoseconds)
{
    setting->value.tv_sec = nanoseconds / INT64_C(1000000000);
    setting->value.tv_nsec = nanoseconds % INT64_C(1000000000);
    setting->control = POTR_TIME_CONTROL_VALUE;
    setting->_pad = 0U;

    if (nanoseconds == 0)
    {
        setting->control = POTR_TIME_CONTROL_INHERIT;
    }
}

} // namespace

class configCheckHealthTimeoutOrderTest : public TestWithParam<HealthTimeoutOrderParam>
{
};

// 構造体の直接指定で、GROUP だけが監視の期限が間隔以下の設定を拒否することの確認 (AC-03)
TEST_P(configCheckHealthTimeoutOrderTest, group_requires_timeout_longer_than_interval)
{
    // Arrange
    const HealthTimeoutOrderParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    potr_global_config global = {};
    potr_service_def service = {};
    potr_member_def members[2] = {};
    std::vector<check_issue> issues;
    potr_internal_config_reporter reporter = {};
    size_t expected_issue_count = 0U;
    uint32_t self_member_id = 0U;
    potr_role role = POTR_ROLE_SENDER;
    int expected_ret = POTR_OK;

    // [状態] - param の種別のサービスに、param のグローバルとサービスの監視の間隔と期限を設定する。
    init_valid_unicast(&global, &service);

    if (param.type == POTR_TYPE_UNICAST_RAW_GROUP)
    {
        potr_internal_config_service_init_defaults(&service, 1001);
        service.type = POTR_TYPE_UNICAST_RAW_GROUP;
        members[0].member_id = 1U;
        members[0].addr[0] = "127.0.1.1";
        members[1].member_id = 2U;
        members[1].addr[0] = "127.0.1.2";
        service.port = 5001U;
        service.members = members;
        service.member_count = 2U;
        self_member_id = 1U;
        role = POTR_ROLE_MEMBER;
    }

    set_time_ns_or_inherit(&global.udp_health_interval, param.global_interval_ns);
    set_time_ns_or_inherit(&global.udp_health_timeout, param.global_timeout_ns);
    set_time_ns_or_inherit(&service.health_interval, param.service_interval_ns);
    set_time_ns_or_inherit(&service.health_timeout, param.service_timeout_ns);
    potr_internal_config_reporter_init(&reporter, "(test)", collect_issue, &issues, 0);

    if (param.is_accepted == 0)
    {
        expected_ret = POTR_ERR_INVALID_CONFIG;
        expected_issue_count = 1U;
    }

    // Pre-Assert

    // Act
    // [手順] - potr_internal_config_check_all() を呼び出す。
    int ret = potr_internal_config_check_all(&global, &service, role, self_member_id, &reporter);

    // Assert
    // [確認_正常系] - potr_internal_config_check_all() の戻り値が expected_ret であること。
    EXPECT_EQ(expected_ret, ret);

    // [確認_正常系] - issues.size() の戻り値が expected_issue_count であること。
    EXPECT_EQ(expected_issue_count, issues.size());

    // [確認_正常系] - POTR_CONFIG_ISSUE_CONSTRAINT と "/health_timeout" を指定した has_issue_path() の戻り値が、param.is_accepted が 0 かどうかと一致すること。
    EXPECT_EQ(param.is_accepted == 0, has_issue_path(issues, POTR_CONFIG_ISSUE_CONSTRAINT, "/health_timeout"));
}

INSTANTIATE_TEST_SUITE_P(
    Boundaries, configCheckHealthTimeoutOrderTest,
    Values(HealthTimeoutOrderParam{"group_equal", INT64_C(3000000000), INT64_C(10000000000), INT64_C(3000000000),
                                   INT64_C(3000000000), POTR_TYPE_UNICAST_RAW_GROUP, 0},
           HealthTimeoutOrderParam{"group_shorter_by_1ns", INT64_C(3000000000), INT64_C(10000000000),
                                   INT64_C(3000000000), INT64_C(2999999999), POTR_TYPE_UNICAST_RAW_GROUP, 0},
           HealthTimeoutOrderParam{"group_longer_by_1ns", INT64_C(3000000000), INT64_C(10000000000),
                                   INT64_C(3000000000), INT64_C(3000000001), POTR_TYPE_UNICAST_RAW_GROUP, 1},
           HealthTimeoutOrderParam{"group_inherits_equal_global", INT64_C(3000000000), INT64_C(3000000000), 0, 0,
                                   POTR_TYPE_UNICAST_RAW_GROUP, 0},
           HealthTimeoutOrderParam{"group_service_interval_reaches_global_timeout", INT64_C(3000000000),
                                   INT64_C(10000000000), INT64_C(10000000000), 0, POTR_TYPE_UNICAST_RAW_GROUP, 0},
           HealthTimeoutOrderParam{"group_service_timeout_exceeds_global_interval", INT64_C(3000000000),
                                   INT64_C(3000000000), 0, INT64_C(4000000000), POTR_TYPE_UNICAST_RAW_GROUP, 1},
           HealthTimeoutOrderParam{"oneway_equal", INT64_C(3000000000), INT64_C(10000000000), INT64_C(3000000000),
                                   INT64_C(3000000000), POTR_TYPE_UNICAST, 1}),
    [](const TestParamInfo<HealthTimeoutOrderParam> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** reorder_timeout の指定と通信種別から決まる、欠番を待つ時間の組です。 */
struct ReorderWaitParam
{
    const char *name;
    int64_t expected_ns;
    int64_t setting_ns;
    potr_time_control control;
    potr_type type;
};

void PrintTo(const ReorderWaitParam &, std::ostream *);
void PrintTo(const ReorderWaitParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type)
        << ", control: " << static_cast<int>(p.control) << ", setting_ns: " << p.setting_ns
        << ", expected_ns: " << p.expected_ns;
}

} // namespace

class configCheckReorderWaitTest : public TestWithParam<ReorderWaitParam>
{
};

// 欠番を待つ時間が、省略時は RAW だけ 10 ミリ秒で、値を指定した場合はどの種別でもその値になることの確認 (AC-10)
TEST_P(configCheckReorderWaitTest, only_raw_waits_by_default)
{
    // Arrange
    // [状態] - reorder_timeout を、param の制御と値にする。
    const ReorderWaitParam &param = GetParam();
    potr_time_setting setting = {};
    setting.control = param.control;
    setting.value = cplat_timespan{param.setting_ns / 1000000000, param.setting_ns % 1000000000};

    // Pre-Assert

    // Act
    // [手順] - potr_internal_config_resolve_reorder_wait() を呼び出す。
    cplat_timespan actual = potr_internal_config_resolve_reorder_wait(param.type, &setting);

    // Assert
    // [確認_正常系] - 戻り値が param.expected_ns ナノ秒であること。
    EXPECT_EQ(param.expected_ns, actual.tv_sec * 1000000000 + actual.tv_nsec);
}

INSTANTIATE_TEST_SUITE_P(
    Types, configCheckReorderWaitTest,
    Values(ReorderWaitParam{"unicast_raw_omitted", 10000000, 0, POTR_TIME_CONTROL_INHERIT, POTR_TYPE_UNICAST_RAW},
           ReorderWaitParam{"multicast_raw_omitted", 10000000, 0, POTR_TIME_CONTROL_INHERIT, POTR_TYPE_MULTICAST_RAW},
           ReorderWaitParam{"broadcast_raw_omitted", 10000000, 0, POTR_TIME_CONTROL_INHERIT, POTR_TYPE_BROADCAST_RAW},
           ReorderWaitParam{"unicast_raw_group_omitted", 10000000, 0, POTR_TIME_CONTROL_INHERIT,
                            POTR_TYPE_UNICAST_RAW_GROUP},
           ReorderWaitParam{"unicast_omitted", 0, 0, POTR_TIME_CONTROL_INHERIT, POTR_TYPE_UNICAST},
           ReorderWaitParam{"multicast_omitted", 0, 0, POTR_TIME_CONTROL_INHERIT, POTR_TYPE_MULTICAST},
           ReorderWaitParam{"broadcast_omitted", 0, 0, POTR_TIME_CONTROL_INHERIT, POTR_TYPE_BROADCAST},
           ReorderWaitParam{"unicast_bidir_omitted", 0, 0, POTR_TIME_CONTROL_INHERIT, POTR_TYPE_UNICAST_BIDIR},
           ReorderWaitParam{"unicast_bidir_n1_omitted", 0, 0, POTR_TIME_CONTROL_INHERIT, POTR_TYPE_UNICAST_BIDIR_N1},
           ReorderWaitParam{"unicast_raw_zero", 0, 0, POTR_TIME_CONTROL_VALUE, POTR_TYPE_UNICAST_RAW},
           ReorderWaitParam{"unicast_raw_group_zero", 0, 0, POTR_TIME_CONTROL_VALUE, POTR_TYPE_UNICAST_RAW_GROUP},
           ReorderWaitParam{"unicast_raw_explicit", 25000000, 25000000, POTR_TIME_CONTROL_VALUE, POTR_TYPE_UNICAST_RAW},
           ReorderWaitParam{"unicast_explicit", 25000000, 25000000, POTR_TIME_CONTROL_VALUE, POTR_TYPE_UNICAST},
           ReorderWaitParam{"unicast_bidir_n1_explicit", 1500000000, 1500000000, POTR_TIME_CONTROL_VALUE,
                            POTR_TYPE_UNICAST_BIDIR_N1}),
    [](const TestParamInfo<ReorderWaitParam> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** 認証方式と通信種別ごとに、max_payload を受け付けるかどうかの組です。 */
struct CertPayloadParam
{
    std::string name;
    potr_type type;
    potr_auth auth;
    uint16_t max_payload;
    uint16_t field_error;
    int expected_issue;
};

void PrintTo(const CertPayloadParam &, std::ostream *);
void PrintTo(const CertPayloadParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", auth: " << static_cast<int>(p.auth)
        << ", max_payload: " << p.max_payload << ", expected_issue: " << p.expected_issue;
}

/** UDP の全種別の 255 と 256、TCP と事前共有鍵の 64 の組を作ります。 */
std::vector<CertPayloadParam> cert_payload_cases()
{
    std::vector<CertPayloadParam> cases;

    for (const potr_type type : {POTR_TYPE_UNICAST_RAW, POTR_TYPE_MULTICAST_RAW, POTR_TYPE_BROADCAST_RAW,
                                 POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST, POTR_TYPE_UNICAST_BIDIR,
                                 POTR_TYPE_UNICAST_BIDIR_N1, POTR_TYPE_UNICAST_RAW_GROUP})
    {
        const std::string prefix = "udp_type" + std::to_string(static_cast<int>(type));

        cases.push_back({prefix + "_255", type, POTR_AUTH_CERT, 255U, 0U, 1});
        cases.push_back({prefix + "_256", type, POTR_AUTH_CERT, 256U, 0U, 0});
    }

    cases.push_back({"tcp_64", POTR_TYPE_TCP, POTR_AUTH_CERT, 64U, 0U, 0});
    cases.push_back({"tcp_bidir_64", POTR_TYPE_TCP_BIDIR, POTR_AUTH_CERT, 64U, 0U, 0});
    cases.push_back({"unicast_psk_64", POTR_TYPE_UNICAST, POTR_AUTH_PSK, 64U, 0U, 0});
    cases.push_back({"unicast_reported_value", POTR_TYPE_UNICAST, POTR_AUTH_CERT, 0U, 1U, 0});

    return cases;
}

} // namespace

class configCheckCertPayloadTest : public TestWithParam<CertPayloadParam>
{
};

// 証明書方式の UDP だけ、max_payload が 256 未満であることを制約の誤りとすることの確認
// potr-req: id=POTR-CONFIG-FUNC-022; uuid=894bee13-4052-4673-bfa0-0c66bb680fb7
TEST_P(configCheckCertPayloadTest, only_udp_with_certificate_requires_256)
{
    // Arrange
    const CertPayloadParam param = GetParam();
    potr_global_config g;
    potr_service_def s;
    potr_internal_config_field_errors errs = {};
    std::vector<check_issue> issues;
    potr_internal_config_reporter reporter = {};
    init_valid_unicast(&g, &s);
    s.type = param.type;
    s.auth = param.auth;
    g.max_payload = param.max_payload;

    // [状態] - 通信種別が param.type、認証方式が param.auth、max_payload が param.max_payload の設定を用意する。
    if (param.field_error != 0U)
    {
        // [状態] - param.field_error が真の場合は、max_payload の誤りを報告済みの状態にする。
        errs.global_mask |= (1U << POTR_CONFIG_GFIELD_MAX_PAYLOAD);
    }

    potr_internal_config_reporter_init(&reporter, "json", collect_issue, &issues, 0);

    // Pre-Assert

    // Act
    // [手順] - サービスの定義を検査する。
    int actual_ret = potr_internal_config_check_service(&g, &s, POTR_CONFIG_ROLE_ALL, 0U, 1, 0, &errs, "/services/1001",
                                                        1, 1001, &reporter);

    // Assert
    // [確認_異常系] - 制約の誤りを、サービスの auth の場所で報告したかどうかが param.expected_issue と一致すること。
    EXPECT_EQ(param.expected_issue != 0, has_issue_path(issues, POTR_CONFIG_ISSUE_CONSTRAINT, "/services/1001/auth"));

    if (param.expected_issue != 0)
    {
        // [確認_異常系] - 誤りとする場合は、戻り値が POTR_ERR_INVALID_CONFIG であること。
        EXPECT_EQ(POTR_ERR_INVALID_CONFIG, actual_ret);
    }
}

INSTANTIATE_TEST_SUITE_P(Payloads, configCheckCertPayloadTest, ValuesIn(cert_payload_cases()),
                         [](const TestParamInfo<CertPayloadParam> &param_info) { return param_info.param.name; });

namespace
{

/** 構造体で直接指定した送信の速さの制限と、期待する結果です。 */
struct SendRateStructParam
{
    const char *name;
    potr_type type;
    uint32_t global_burst;
    uint64_t global_rate;
    uint64_t service_rate;
    uint32_t service_burst;
    potr_internal_send_rate_state expected_state;
    potr_config_issue_kind kind;
    int pad;
    const char *key_path; /* 誤りを期待しない場合は nullptr */
};

void PrintTo(const SendRateStructParam &, std::ostream *);
void PrintTo(const SendRateStructParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", global: " << p.global_rate << "/"
        << p.global_burst << ", service: " << p.service_rate << "/" << p.service_burst
        << ", state: " << static_cast<int>(p.expected_state)
        << ", issue: " << ((p.key_path != nullptr) ? p.key_path : "(none)");
}

} // namespace

class configCheckSendRateTest : public TestWithParam<SendRateStructParam>
{
};

// 構造体で直接指定した送信の速さの制限を、設定ファイルと同じ条件で判定し、検査することの確認
// potr-req: id=POTR-CONFIG-FUNC-023; uuid=5c0d8c6d-0916-4b19-86bf-c98dafb8a2cd
TEST_P(configCheckSendRateTest, struct_values_are_resolved_and_checked)
{
    // Arrange
    const SendRateStructParam &param = GetParam();
    const int is_group = (param.type == POTR_TYPE_UNICAST_RAW_GROUP) ? 1 : 0;
    potr_global_config g;
    potr_service_def s;
    potr_member_def members[2] = {};
    potr_internal_send_rate_config actual = {1U, 1U, 1U};
    std::vector<check_issue> issues;
    potr_internal_config_reporter reporter = {};
    init_valid_unicast(&g, &s);
    s.type = param.type;

    if (is_group != 0)
    {
        std::memset(s.src_addr[0], 0, sizeof(s.src_addr[0]));
        std::memset(s.dst_addr[0], 0, sizeof(s.dst_addr[0]));
        s.dst_port = 0U;
        s.port = 5001U;
        members[0].member_id = 1U;
        members[0].addr[0] = "127.0.0.1";
        members[1].member_id = 2U;
        members[1].addr[0] = "127.0.0.2";
        s.members = members;
        s.member_count = 2U;
    }

    g.send_rate_limit = param.global_rate;
    g.send_burst_size = param.global_burst;
    s.send_rate_limit = param.service_rate;
    s.send_burst_size = param.service_burst;

    // [状態] - 通信種別が param.type で、送信の速さの制限が param の各値の構造体を用意する。
    potr_internal_config_reporter_init(&reporter, "struct", collect_issue, &issues, 0);

    // Pre-Assert

    // Act
    // [手順] - errors に nullptr を指定して potr_internal_config_resolve_send_rate() を呼び出す。
    const potr_internal_send_rate_state actual_state = potr_internal_config_resolve_send_rate(&s, &g, nullptr, &actual);

    // [手順] - global とサービスを指定して potr_internal_config_check_all() を呼び出す。
    const int actual_ret = potr_internal_config_check_all(&g, &s, (is_group != 0) ? POTR_ROLE_MEMBER : POTR_ROLE_SENDER,
                                                          (is_group != 0) ? 1U : 0U, &reporter);

    // Assert
    // [確認_正常系] - actual_state が param.expected_state と一致すること。
    EXPECT_EQ(param.expected_state, actual_state);

    if (param.expected_state == POTR_INTERNAL_SEND_RATE_STATE_ENABLED)
    {
        // [確認_正常系] - actual.rate が、サービス、global の順に選んだ値と一致すること。
        EXPECT_EQ((param.service_rate != 0U) ? param.service_rate : param.global_rate, actual.rate);

        // [確認_正常系] - actual.burst_size が、サービス、global の順に選んだ値と一致すること。
        EXPECT_EQ((param.service_burst != 0U) ? param.service_burst : param.global_burst, actual.burst_size);
        EXPECT_EQ(1472U, actual.minimum_burst_size); // [確認_正常系] - actual.minimum_burst_size が 1472 であること。
    }
    else
    {
        EXPECT_EQ(0U, actual.rate);       // [確認_正常系] - actual.rate が 0 であること。
        EXPECT_EQ(0U, actual.burst_size); // [確認_正常系] - actual.burst_size が 0 であること。
    }

    // [確認_正常系] - 誤りを期待しない場合だけ、potr_internal_config_check_all() の戻り値が POTR_OK であること。
    EXPECT_EQ((param.key_path == nullptr) ? POTR_OK : POTR_ERR_INVALID_CONFIG, actual_ret);

    if (param.key_path != nullptr)
    {
        // [確認_異常系] - param.kind と param.key_path を指定した has_issue_path() の戻り値が true であること。
        EXPECT_TRUE(has_issue_path(issues, param.kind, param.key_path));
    }
}

INSTANTIATE_TEST_SUITE_P(
    Values, configCheckSendRateTest,
    Values(SendRateStructParam{"zero_is_unlimited", POTR_TYPE_UNICAST, 0U, 0U, 0U, 0U,
                               POTR_INTERNAL_SEND_RATE_STATE_NONE, POTR_CONFIG_ISSUE_SYNTAX, 0, nullptr},
           SendRateStructParam{"global_values", POTR_TYPE_UNICAST, 3000U, 64000U, 0U, 0U,
                               POTR_INTERNAL_SEND_RATE_STATE_ENABLED, POTR_CONFIG_ISSUE_SYNTAX, 0, nullptr},
           SendRateStructParam{"service_values", POTR_TYPE_UNICAST, 3000U, 64000U, 1000000U, 5000U,
                               POTR_INTERNAL_SEND_RATE_STATE_ENABLED, POTR_CONFIG_ISSUE_SYNTAX, 0, nullptr},
           SendRateStructParam{"service_removes_limit", POTR_TYPE_UNICAST, 3000U, 64000U, POTR_SEND_RATE_UNLIMITED, 0U,
                               POTR_INTERNAL_SEND_RATE_STATE_NONE, POTR_CONFIG_ISSUE_SYNTAX, 0, nullptr},
           SendRateStructParam{"service_rate_over_maximum", POTR_TYPE_UNICAST, 3000U, 64000U, 1000000000001U, 0U,
                               POTR_INTERNAL_SEND_RATE_STATE_UNDETERMINED, POTR_CONFIG_ISSUE_OUT_OF_RANGE, 0,
                               "/send_rate_limit"},
           SendRateStructParam{"global_does_not_accept_unlimited", POTR_TYPE_UNICAST, 3000U, POTR_SEND_RATE_UNLIMITED,
                               0U, 0U, POTR_INTERNAL_SEND_RATE_STATE_NONE, POTR_CONFIG_ISSUE_OUT_OF_RANGE, 0,
                               "/global/send_rate_limit"},
           SendRateStructParam{"burst_over_maximum", POTR_TYPE_UNICAST, 0U, 0U, 0U, UINT32_MAX,
                               POTR_INTERNAL_SEND_RATE_STATE_NONE, POTR_CONFIG_ISSUE_OUT_OF_RANGE, 0,
                               "/send_burst_size"},
           SendRateStructParam{"burst_missing", POTR_TYPE_UNICAST, 0U, 64000U, 0U, 0U,
                               POTR_INTERNAL_SEND_RATE_STATE_BURST_MISSING, POTR_CONFIG_ISSUE_MISSING, 0,
                               "/send_burst_size"},
           SendRateStructParam{"burst_too_small", POTR_TYPE_UNICAST, 1471U, 64000U, 0U, 0U,
                               POTR_INTERNAL_SEND_RATE_STATE_BURST_TOO_SMALL, POTR_CONFIG_ISSUE_CONSTRAINT, 0,
                               "/send_burst_size"},
           SendRateStructParam{"raw_ignores_global", POTR_TYPE_UNICAST_RAW, 0U, 64000U, 0U, 0U,
                               POTR_INTERNAL_SEND_RATE_STATE_NONE, POTR_CONFIG_ISSUE_SYNTAX, 0, nullptr},
           SendRateStructParam{"raw_rejects_rate", POTR_TYPE_UNICAST_RAW, 0U, 0U, POTR_SEND_RATE_UNLIMITED, 0U,
                               POTR_INTERNAL_SEND_RATE_STATE_NONE, POTR_CONFIG_ISSUE_NOT_APPLICABLE, 0,
                               "/send_rate_limit"},
           SendRateStructParam{"raw_group_rejects_burst", POTR_TYPE_UNICAST_RAW_GROUP, 0U, 0U, 0U, 3000U,
                               POTR_INTERNAL_SEND_RATE_STATE_NONE, POTR_CONFIG_ISSUE_NOT_APPLICABLE, 0,
                               "/send_burst_size"}),
    [](const TestParamInfo<SendRateStructParam> &param_info) { return std::string(param_info.param.name); });

// 使う値に誤りがある場合は、送信の速さの制限を判定せず、ほかの誤りを重ねて報告しないことの確認
TEST(configCheckTest, sendRateIsUndeterminedWhenUsedValueHasError)
{
    // Arrange
    struct Case
    {
        uint64_t service_rate;
        uint32_t global_error;
        uint32_t service_burst;
        uint64_t service_error;
        potr_internal_send_rate_state expected;
        int pad;
    };
    const uint32_t g_rate = 1U << POTR_CONFIG_GFIELD_SEND_RATE_LIMIT;
    const uint32_t g_burst = 1U << POTR_CONFIG_GFIELD_SEND_BURST_SIZE;
    const uint32_t g_payload = 1U << POTR_CONFIG_GFIELD_MAX_PAYLOAD;
    const uint64_t s_type = UINT64_C(1) << POTR_CONFIG_SFIELD_TYPE;
    const uint64_t s_rate = UINT64_C(1) << POTR_CONFIG_SFIELD_SEND_RATE_LIMIT;
    const uint64_t s_burst = UINT64_C(1) << POTR_CONFIG_SFIELD_SEND_BURST_SIZE;

    // [状態] - 誤りを記録した項目と、サービスの値の組を 9 つ用意する。global は 64,000 bit/s、100 バイトとする。
    const std::vector<Case> cases = {{0U, g_rate, 0U, 0U, POTR_INTERNAL_SEND_RATE_STATE_UNDETERMINED, 0},
                                     {1000U, g_rate, 0U, 0U, POTR_INTERNAL_SEND_RATE_STATE_BURST_TOO_SMALL, 0},
                                     {0U, g_burst, 0U, 0U, POTR_INTERNAL_SEND_RATE_STATE_UNDETERMINED, 0},
                                     {0U, g_burst, 1472U, 0U, POTR_INTERNAL_SEND_RATE_STATE_ENABLED, 0},
                                     {POTR_SEND_RATE_UNLIMITED, g_burst, 0U, 0U, POTR_INTERNAL_SEND_RATE_STATE_NONE, 0},
                                     {0U, g_payload, 0U, 0U, POTR_INTERNAL_SEND_RATE_STATE_ENABLED, 0},
                                     {0U, 0U, 1472U, s_type, POTR_INTERNAL_SEND_RATE_STATE_UNDETERMINED, 0},
                                     {0U, 0U, 1472U, s_rate, POTR_INTERNAL_SEND_RATE_STATE_UNDETERMINED, 0},
                                     {0U, 0U, 0U, s_burst, POTR_INTERNAL_SEND_RATE_STATE_UNDETERMINED, 0}};
    std::vector<potr_internal_send_rate_state> actual;
    std::vector<potr_internal_send_rate_state> expected;

    // Pre-Assert

    // Act
    for (const Case &item : cases)
    {
        potr_global_config g;
        potr_service_def s;
        potr_internal_config_field_errors errors = {};
        potr_internal_send_rate_config config = {};
        init_valid_unicast(&g, &s);
        g.send_rate_limit = 64000U;
        g.send_burst_size = 100U;
        s.send_rate_limit = item.service_rate;
        s.send_burst_size = item.service_burst;
        errors.global_mask = item.global_error;
        errors.service_mask = item.service_error;

        // [手順] - 組ごとに potr_internal_config_resolve_send_rate() を呼び出す。
        actual.push_back(potr_internal_config_resolve_send_rate(&s, &g, &errors, &config));
        expected.push_back(item.expected);
    }

    // Assert
    EXPECT_EQ(expected, actual); // [確認_異常系] - actual が expected と一致すること。
}
