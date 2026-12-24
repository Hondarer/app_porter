/**
 *******************************************************************************
 *  @file           potrContextTest.cc
 *  @brief          通信種別と役割ごとに、従来の分岐と判定関数の結果が一致することを検証します。
 *******************************************************************************
 */
#include <cplat/base/macro.h>
#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <porter/potr_context.h>

// 各期待値表の列はこの順に並ぶ。RAW 3 種、通常の片方向 UDP 3 種、双方向 UDP 2 種、TCP 2 種、GROUP 1 種。
static constexpr potr_type s_types[] = {
    POTR_TYPE_UNICAST_RAW, POTR_TYPE_MULTICAST_RAW, POTR_TYPE_BROADCAST_RAW,
    POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST,
    POTR_TYPE_UNICAST_BIDIR, POTR_TYPE_UNICAST_BIDIR_N1, POTR_TYPE_TCP, POTR_TYPE_TCP_BIDIR,
    POTR_TYPE_UNICAST_RAW_GROUP,
};

// RAW のみ対応する通常の通信種別に変換することの確認
TEST(potrContextTest, raw_base_types)
{
    // Arrange
    const potr_type expected[] = {
        POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST,
        POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST,
        POTR_TYPE_UNICAST_BIDIR, POTR_TYPE_UNICAST_BIDIR_N1, POTR_TYPE_TCP, POTR_TYPE_TCP_BIDIR,
        POTR_TYPE_UNICAST_RAW_GROUP,
    };
    potr_type actual[CPLAT_COUNTOF(s_types)] = {};
    // Pre-Assert
    // Act
    for (size_t i = 0; i < CPLAT_COUNTOF(s_types); ++i)
    {
        actual[i] = raw_base_type(s_types[i]); // [手順] - 各通信種別のベース通信種別を取得する。
    }
    // Assert
    for (size_t i = 0; i < CPLAT_COUNTOF(s_types); ++i)
    {
        // [確認_正常系 回数=11] - raw_base_type() の戻り値が期待するベース通信種別と一致すること。
        EXPECT_EQ(expected[i], actual[i]) << s_types[i];
    }
}

// 通信種別だけで決まる性質の確認
TEST(potrContextTest, type_properties)
{
    // Arrange
    struct row
    {
        int (*predicate)(potr_type);
        int expected[CPLAT_COUNTOF(s_types)];
        int _pad = 0; /**< 8 [byte] アラインメント用の明示パディング。 */
    };
    const row cases[] = {
        {is_tcp_type,                             {0, 0, 0,  0, 0, 0,  0, 0,  1, 1,  0}},
        {is_raw_type,                             {1, 1, 1,  0, 0, 0,  0, 0,  0, 0,  1}},
        {is_oneway_udp_type,                      {1, 1, 1,  1, 1, 1,  0, 0,  0, 0,  0}},
        {type_uses_immediate_health_ping,         {0, 0, 0,  0, 0, 0,  1, 1,  1, 1,  1}},
        {is_bidirectional_udp_type,               {0, 0, 0,  0, 0, 0,  1, 1,  0, 0,  0}},
        {type_uses_shared_destination,            {0, 0, 0,  0, 1, 1,  0, 0,  0, 0,  0}},
        {is_bidirectional_pair_type,              {0, 0, 0,  0, 0, 0,  1, 0,  0, 1,  0}},
        {is_oneway_unicast_with_flow_control_type, {0, 0, 0,  1, 0, 0,  0, 0,  1, 0,  0}},
        {type_uses_mutual_ping,                   {0, 0, 0,  0, 0, 0,  1, 0,  0, 0,  0}},
        {type_uses_multiple_peers,                {0, 0, 0,  0, 0, 0,  0, 1,  0, 0,  0}},
        {is_bidirectional_type,                   {0, 0, 0,  0, 0, 0,  1, 1,  0, 1,  0}},
        {type_tracks_single_udp_send_time,        {0, 0, 0,  1, 0, 0,  1, 0,  0, 0,  0}},
        {is_group_type,                           {0, 0, 0,  0, 0, 0,  0, 0,  0, 0,  1}},
        {is_group_requiring_fixed_member,         {0, 0, 0,  0, 0, 0,  0, 0,  0, 0,  1}},
    };
    int actual[CPLAT_COUNTOF(cases)][CPLAT_COUNTOF(s_types)] = {};
    // Pre-Assert
    // Act
    for (size_t i = 0; i < CPLAT_COUNTOF(cases); ++i)
    {
        for (size_t j = 0; j < CPLAT_COUNTOF(s_types); ++j)
        {
            actual[i][j] = cases[i].predicate(s_types[j]); // [手順] - 各通信種別の性質を判定する。
        }
    }
    // Assert
    for (size_t i = 0; i < CPLAT_COUNTOF(cases); ++i)
    {
        for (size_t j = 0; j < CPLAT_COUNTOF(s_types); ++j)
        {
            // [確認_正常系 回数=14*11] - 各判定関数の戻り値が通信種別ごとの期待値と一致すること。
            EXPECT_EQ(cases[i].expected[j], actual[i][j]) << "row=" << i << " type=" << s_types[j];
        }
    }
}

// 通信種別と役割の両方で決まる性質の確認
TEST(potrContextTest, role_properties)
{
    // Arrange
    struct row
    {
        int (*predicate)(potr_type, potr_role);
        int sender[CPLAT_COUNTOF(s_types)];
        int receiver[CPLAT_COUNTOF(s_types)];
    };
    // 各行の左が送信者、右が受信者。各経路の呼び出し前提にかかわらず、元の条件式を全種別で評価する。
    // 最後の列の GROUP には送信者と受信者の区別がないため、左右とも POTR_ROLE_MEMBER で評価する。
    const row cases[] = {
        {type_allows_data_send,         {1, 1, 1,  1, 1, 1,  1, 1,  1, 1,  1}, {0, 0, 0,  0, 0, 0,  1, 1,  0, 1,  1}},
        {type_sends_udp_data,           {1, 1, 1,  1, 1, 1,  1, 1,  1, 1,  1}, {0, 0, 0,  0, 0, 0,  1, 1,  0, 0,  1}},
        {type_sends_tcp_data,           {1, 1, 1,  1, 1, 1,  1, 1,  1, 1,  0}, {0, 0, 0,  0, 0, 0,  0, 0,  0, 1,  0}},
        {type_receives_udp_data,        {0, 0, 0,  0, 0, 0,  1, 0,  0, 0,  1}, {1, 1, 1,  1, 1, 1,  1, 1,  1, 1,  1}},
        {type_uses_udp_destination,     {1, 1, 1,  1, 1, 1,  1, 1,  1, 1,  0}, {0, 0, 0,  0, 0, 0,  1, 0,  0, 0,  0}},
        {is_oneway_udp_sender,          {1, 1, 1,  1, 1, 1,  0, 0,  0, 0,  0}, {0, 0, 0,  0, 0, 0,  0, 0,  0, 0,  0}},
        {type_sends_receiver_reports,   {0, 0, 0,  0, 0, 0,  0, 0,  0, 0,  0}, {0, 0, 0,  1, 1, 1,  0, 0,  0, 0,  0}},
        {type_learns_udp_destination,   {0, 0, 0,  0, 0, 0,  0, 0,  0, 0,  0}, {0, 0, 0,  0, 0, 0,  1, 0,  0, 0,  0}},
        {is_shared_destination_sender,  {0, 0, 0,  0, 1, 1,  0, 0,  0, 0,  0}, {0, 0, 0,  0, 0, 0,  0, 0,  0, 0,  0}},
        {is_shared_destination_receiver, {0, 0, 0,  0, 0, 0,  0, 0,  0, 0,  0}, {0, 0, 0,  0, 1, 1,  0, 0,  0, 0,  0}},
    };
    int sender[CPLAT_COUNTOF(cases)][CPLAT_COUNTOF(s_types)] = {};
    int receiver[CPLAT_COUNTOF(cases)][CPLAT_COUNTOF(s_types)] = {};
    // Pre-Assert
    // Act
    for (size_t i = 0; i < CPLAT_COUNTOF(cases); ++i)
    {
        for (size_t j = 0; j < CPLAT_COUNTOF(s_types); ++j)
        {
            potr_role left = POTR_ROLE_SENDER;
            potr_role right = POTR_ROLE_RECEIVER;
            if (s_types[j] == POTR_TYPE_UNICAST_RAW_GROUP)
            {
                left = POTR_ROLE_MEMBER;
                right = POTR_ROLE_MEMBER;
            }
            // [手順] - 各通信種別の送信者と受信者について同じ性質を判定する。GROUP では、どちらもメンバーとして判定する。
            sender[i][j] = cases[i].predicate(s_types[j], left);
            receiver[i][j] = cases[i].predicate(s_types[j], right);
        }
    }
    // Assert
    for (size_t i = 0; i < CPLAT_COUNTOF(cases); ++i)
    {
        for (size_t j = 0; j < CPLAT_COUNTOF(s_types); ++j)
        {
            // [確認_正常系 回数=10*11] - 送信者の各判定関数の戻り値が通信種別ごとの期待値と一致すること。
            EXPECT_EQ(cases[i].sender[j], sender[i][j]) << "row=" << i << " type=" << s_types[j];
            // [確認_正常系 回数=10*11] - 受信者の各判定関数の戻り値が通信種別ごとの期待値と一致すること。
            EXPECT_EQ(cases[i].receiver[j], receiver[i][j]) << "row=" << i << " type=" << s_types[j];
        }
    }
}
