#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <porter/protocol/config_member.h>
#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>
using namespace testing;

namespace
{

constexpr uint32_t kSourceAddress = 101U;
constexpr uint32_t kDestinationAddress = 102U;

/* 診断出力の 1 件。 */
struct TraceLine
{
    int64_t level;
    std::string text;
};

/* 経路を開く関数の種類。 */
enum class OpenKind
{
    unicast,
    multicast,
    broadcast,
    bidir,
    n1
};

/** 種別と役割ごとの、MTU の問い合わせに使うアドレスです。 */
struct MtuAddressParam
{
    const char *name;
    OpenKind kind;
    potr_role role;
    const char *source;
    const char *destination;
    uint32_t expected_address;
    int _pad = 0;
};

void PrintTo(const MtuAddressParam &, std::ostream *);
void PrintTo(const MtuAddressParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", role: " << static_cast<int>(p.role) << ", source: " << p.source
        << ", destination: " << p.destination << ", expected_address: " << p.expected_address;
}

/** 1 経路ごとの MTU の結果と、期待する上限の組です。 */
struct MtuLimitParam
{
    const char *name;
    std::vector<int> results;
    std::vector<uint32_t> mtus;
    uint32_t max_payload;
    uint32_t expected_mtu_limit;
    uint32_t expected_payload_limit;
    potr_auth auth;
    int64_t expected_info;
    int64_t expected_warning;
};

void PrintTo(const MtuLimitParam &, std::ostream *);
void PrintTo(const MtuLimitParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", max_payload: " << p.max_payload << ", expected_mtu_limit: " << p.expected_mtu_limit
        << ", expected_payload_limit: " << p.expected_payload_limit << ", expected_info: " << p.expected_info
        << ", expected_warning: " << p.expected_warning << ", auth: " << static_cast<int>(p.auth);
}

int open_paths(potr_context *ctx, OpenKind kind, potr_role role)
{
    switch (kind)
    {
    case OpenKind::multicast:
        return api_open_paths_multicast(ctx, role);
    case OpenKind::broadcast:
        return api_open_paths_broadcast(ctx, role);
    case OpenKind::bidir:
        return api_open_paths_unicast_bidir(ctx, role);
    case OpenKind::n1:
        return api_open_paths_unicast_bidir_n1(ctx);
    case OpenKind::unicast:
    default:
        return api_open_paths_unicast(ctx, role);
    }
}

int64_t count_traces(const std::vector<TraceLine> &traces, int64_t level)
{
    int64_t count = 0;

    for (const TraceLine &trace : traces)
    {
        if (trace.level == level && trace.text.find("mtu[") != std::string::npos)
        {
            count++;
        }
    }

    return count;
}

// [サブ手順 名前=apiOpenPathsUdpMtuTest.PrepareSockets]
void prepare_sockets(NiceMock<Mock_cplat> &mock_cplat, NiceMock<Mock_porter> &mock_porter,
                     std::vector<TraceLine> &traces)
{
    static int dummy_watch_token = 0;

    // [状態] - cplat_socket_open() から、ソケット 9 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(static_cast<cplat_socket>(9)), Return(CPLAT_OK)));

    // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - cplat_socket_set_reuse_address() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - cplat_socket_bind() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind(_, _, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - cplat_socket_watch_attach() から、仮の登録を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_attach(_, _, _))
        .WillByDefault(
            DoAll(SetArgPointee<1>(reinterpret_cast<cplat_socket_watch *>(&dummy_watch_token)), Return(CPLAT_OK)));

    // [状態] - cplat_socket_set_multicast_ttl() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_multicast_ttl(_, _, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - cplat_socket_set_multicast_interface() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_multicast_interface(_, _, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - cplat_socket_set_broadcast() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_broadcast(_, _, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - potr_internal_peer_table_init() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_table_init(_)).WillByDefault(Return(POTR_OK));
    const auto resolve = [](const char *text, uint32_t *out)
    {
        *out = (std::strncmp(text, "src", 3) == 0) ? kSourceAddress : kDestinationAddress;
        return POTR_OK;
    };

    // [状態] - api_paths_resolve_ipv4() から、"src" で始まるアドレスを kSourceAddress、ほかを kDestinationAddress として POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _)).WillByDefault(resolve);

    // [状態] - api_paths_parse_ipv4() から、api_paths_resolve_ipv4() と同じ結果を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _)).WillByDefault(resolve);

    // [状態] - cplat_tracer_writef_at() から、診断出力を traces へ残して 0 を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .WillByDefault(
            [&traces](cplat_tracer *, cplat_trace_level level, const cplat_utc_time *, const char *text)
            {
                traces.push_back(TraceLine{static_cast<int64_t>(level), text});
                return 0;
            });
}
// [サブ手順終了]

} // namespace

class apiOpenPathsUdpMtuAddressTest : public TestWithParam<MtuAddressParam>
{
};

// 種別と役割ごとに、経路が使う自局のアドレスの MTU を 1 回だけ問い合わせることの確認
TEST_P(apiOpenPathsUdpMtuAddressTest, queries_local_address_of_each_path)
{
    // Arrange
    const MtuAddressParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    std::vector<TraceLine> traces;

    // [サブ手順参照 名前=apiOpenPathsUdpMtuTest.PrepareSockets]
    prepare_sockets(mock_cplat, mock_porter, traces);

    // [状態] - 送信元が param.source、宛先が param.destination で、経路が 1 つの構成を用意する。
    potr_context ctx = {};
    ctx.service.dst_port = 5000U;
    ctx.global.max_payload = 1376U;
    std::memcpy(ctx.service.multicast_group, "239.0.0.1", sizeof("239.0.0.1"));
    std::memcpy(ctx.service.src_addr[0], param.source, std::strlen(param.source) + 1U);
    std::memcpy(ctx.service.dst_addr[0], param.destination, std::strlen(param.destination) + 1U);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_net_local_ipv4_mtu() が param.expected_address を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_net_local_ipv4_mtu() から、1000 を設定して CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_net_local_ipv4_mtu(param.expected_address, NotNull()))
        .WillOnce(DoAll(SetArgPointee<1>(1000U), Return(CPLAT_OK)));

    // Act
    const int actual_ret = open_paths(&ctx, param.kind, param.role); // [手順] - param.role で経路を開く。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 経路を開く関数の戻り値が POTR_OK であること。
    EXPECT_EQ(1, ctx.n_path);       // [確認_正常系] - 経路の数が 1 であること。

    // [確認_正常系] - 自局の上限が、1000 からヘッダーの 124 を引いた 876 であること。
    EXPECT_EQ(876U, potr_internal_payload_limit(&ctx));
}

INSTANTIATE_TEST_SUITE_P(
    Types, apiOpenPathsUdpMtuAddressTest,
    Values(
        MtuAddressParam{"unicast_sender", OpenKind::unicast, POTR_ROLE_SENDER, "src", "dst", kSourceAddress},
        MtuAddressParam{"unicast_receiver", OpenKind::unicast, POTR_ROLE_RECEIVER, "src", "dst", kDestinationAddress},
        MtuAddressParam{"multicast_sender", OpenKind::multicast, POTR_ROLE_SENDER, "src", "", kSourceAddress},
        MtuAddressParam{"multicast_receiver", OpenKind::multicast, POTR_ROLE_RECEIVER, "src", "dst",
                        kDestinationAddress},
        MtuAddressParam{"broadcast_sender", OpenKind::broadcast, POTR_ROLE_SENDER, "src", "", kSourceAddress},
        MtuAddressParam{"broadcast_receiver", OpenKind::broadcast, POTR_ROLE_RECEIVER, "src", "", CPLAT_IPV4_ADDR_ANY},
        MtuAddressParam{"bidir_sender", OpenKind::bidir, POTR_ROLE_SENDER, "src", "dst", kSourceAddress},
        MtuAddressParam{"bidir_sender_without_source", OpenKind::bidir, POTR_ROLE_SENDER, "", "dst",
                        CPLAT_IPV4_ADDR_ANY},
        MtuAddressParam{"bidir_receiver", OpenKind::bidir, POTR_ROLE_RECEIVER, "src", "dst", kDestinationAddress},
        MtuAddressParam{"bidir_receiver_without_address", OpenKind::bidir, POTR_ROLE_RECEIVER, "", "",
                        CPLAT_IPV4_ADDR_ANY},
        MtuAddressParam{"n1_with_address", OpenKind::n1, POTR_ROLE_RECEIVER, "", "dst", kDestinationAddress},
        MtuAddressParam{"n1_without_address", OpenKind::n1, POTR_ROLE_RECEIVER, "", "", CPLAT_IPV4_ADDR_ANY}),
    [](const TestParamInfo<MtuAddressParam> &param_info) { return std::string(param_info.param.name); });

class apiOpenPathsUdpMtuLimitTest : public TestWithParam<MtuLimitParam>
{
};

// 自局の上限が、全経路の MTU の最小値と max_payload の小さいほうになり、取得できない経路を除くことの確認
// potr-req: id=POTR-MESSAGE-FUNC-012; uuid=5d6763fb-df42-4e43-8ff3-bba3095805a1
// potr-req: id=POTR-SECURITY-FUNC-016; uuid=91216057-f03b-404e-ad8c-1606fe4cb3cc
TEST_P(apiOpenPathsUdpMtuLimitTest, limit_is_minimum_of_paths_and_max_payload)
{
    // Arrange
    const MtuLimitParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    std::vector<TraceLine> traces;

    // [サブ手順参照 名前=apiOpenPathsUdpMtuTest.PrepareSockets]
    prepare_sockets(mock_cplat, mock_porter, traces);
    potr_context ctx = {};
    ctx.service.dst_port = 5000U;
    ctx.service.auth = param.auth;
    ctx.global.max_payload = static_cast<uint16_t>(param.max_payload);

    for (size_t i = 0U; i < param.results.size(); i++)
    {
        std::memcpy(ctx.service.src_addr[i], "src", sizeof("src"));
        std::memcpy(ctx.service.dst_addr[i], "dst", sizeof("dst"));
    }

    // [状態] - param.results と同じ数の経路を持つ unicast の構成を用意する。
    size_t queried = 0U;

    // [状態] - cplat_net_local_ipv4_mtu() から、経路の順に param.results の結果と param.mtus の値を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_net_local_ipv4_mtu(_, _))
        .WillByDefault(
            [&](uint32_t, uint32_t *mtu_out)
            {
                const size_t index = queried++;

                if (param.results[index] == CPLAT_OK)
                {
                    *mtu_out = param.mtus[index];
                }
                return param.results[index];
            });

    // Pre-Assert

    // Act
    const int actual_ret = api_open_paths_unicast(&ctx, POTR_ROLE_SENDER); // [手順] - 送信者として経路を開く。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - api_open_paths_unicast() の戻り値が POTR_OK であること。

    // [確認_正常系] - MTU から求めた上限が param.expected_mtu_limit であること。
    EXPECT_EQ(param.expected_mtu_limit, cplat_atomic_load_u32(&ctx.mtu_payload_limit, CPLAT_MEMORY_ORDER_ACQUIRE));

    // [確認_正常系] - 自局の上限が param.expected_payload_limit であること。
    EXPECT_EQ(param.expected_payload_limit, potr_internal_payload_limit(&ctx));

    // [確認_正常系] - MTU についての INFO の件数が param.expected_info であること。
    EXPECT_EQ(param.expected_info, count_traces(traces, CPLAT_TRACE_LEVEL_INFO));

    // [確認_正常系] - MTU についての WARNING の件数が param.expected_warning であること。
    EXPECT_EQ(param.expected_warning, count_traces(traces, CPLAT_TRACE_LEVEL_WARNING));
}

INSTANTIATE_TEST_SUITE_P(
    Values, apiOpenPathsUdpMtuLimitTest,
    Values(MtuLimitParam{"ethernet", {CPLAT_OK}, {1500U}, 1376U, 1376U, 1376U, POTR_AUTH_PSK, 0, 0},
           MtuLimitParam{"just_below_ethernet", {CPLAT_OK}, {1499U}, 1376U, 1375U, 1375U, POTR_AUTH_PSK, 1, 0},
           MtuLimitParam{"jumbo", {CPLAT_OK}, {9000U}, 1376U, 8876U, 1376U, POTR_AUTH_PSK, 0, 0},
           MtuLimitParam{
               "first_is_smaller", {CPLAT_OK, CPLAT_OK}, {1400U, 1500U}, 1376U, 1276U, 1276U, POTR_AUTH_PSK, 1, 0},
           MtuLimitParam{
               "second_is_smaller", {CPLAT_OK, CPLAT_OK}, {1500U, 1400U}, 1376U, 1276U, 1276U, POTR_AUTH_PSK, 1, 0},
           MtuLimitParam{"failed_path_is_excluded",
                         {CPLAT_ERR_NOT_FOUND, CPLAT_OK},
                         {0U, 1400U},
                         1376U,
                         1276U,
                         1276U,
                         POTR_AUTH_PSK,
                         2,
                         0},
           MtuLimitParam{"all_failed", {CPLAT_ERR_NOT_FOUND}, {0U}, 1376U, 0U, 1376U, POTR_AUTH_PSK, 1, 0},
           MtuLimitParam{"unlimited", {CPLAT_OK}, {UINT32_MAX}, 65411U, 0U, 65411U, POTR_AUTH_PSK, 0, 0},
           MtuLimitParam{"exactly_minimum", {CPLAT_OK}, {188U}, 1376U, 64U, 64U, POTR_AUTH_PSK, 1, 0},
           MtuLimitParam{"below_minimum", {CPLAT_OK}, {187U}, 1376U, 64U, 64U, POTR_AUTH_PSK, 1, 1},
           MtuLimitParam{"below_header", {CPLAT_OK}, {100U}, 1376U, 64U, 64U, POTR_AUTH_PSK, 1, 1},
           MtuLimitParam{"certificate_with_room", {CPLAT_OK}, {380U}, 1376U, 256U, 256U, POTR_AUTH_CERT, 1, 0},
           MtuLimitParam{"certificate_without_room", {CPLAT_OK}, {379U}, 1376U, 255U, 255U, POTR_AUTH_CERT, 1, 1},
           MtuLimitParam{"psk_does_not_need_room", {CPLAT_OK}, {379U}, 1376U, 255U, 255U, POTR_AUTH_PSK, 1, 0}),
    [](const TestParamInfo<MtuLimitParam> &param_info) { return std::string(param_info.param.name); });

// GROUP で、後から使い始めた経路の MTU が小さい場合に、自局の上限が小さくなることの確認
TEST(apiOpenPathsUdpMtuTest, group_retry_lowers_limit_by_path_opened_later)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    std::vector<TraceLine> traces;

    // [サブ手順参照 名前=apiOpenPathsUdpMtuTest.PrepareSockets]
    prepare_sockets(mock_cplat, mock_porter, traces);
    const uint32_t local_address = cplat_hton32(0xC0000202U);

    // [状態] - cplat_net_local_ipv4_addresses() から、192.0.2.2 だけを返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _))
        .WillByDefault(
            [&](uint32_t *addrs, size_t capacity, size_t *count)
            {
                *count = 1U;
                if (addrs != nullptr && capacity > 0U)
                {
                    addrs[0] = local_address;
                }
                return CPLAT_OK;
            });
    potr_internal_group_member self = {};
    self.member_id = 1U;
    self.path_present[1] = 1U;

    // [状態確認] - "192.0.2.2" を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_ipv4_range_parse("192.0.2.2", &self.path_range[1]));

    // [状態] - MTU が 1500 の経路 0 だけを開いていて、経路 1 (192.0.2.2) は開けていないサービスを用意する。
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    ctx.service.port = 5000U;
    ctx.global.max_payload = 1376U;
    ctx.self_member_id = 1U;
    ctx.group_members = &self;
    ctx.group_member_count = 1U;
    ctx.group_path_enabled[0] = 1U;
    ctx.group_path_enabled[1] = 1U;
    ctx.n_path = 2;
    ctx.sock[0] = static_cast<cplat_socket>(8);
    ctx.sock[1] = CPLAT_INVALID_SOCKET;
    ctx.group_bind_retry_pending = 1;
    ctx.health_interval.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_interval.value = cplat_timespan{3, 0};
    ctx.group_next_bind_retry_at = cplat_monotonic_time{10, 0};
    cplat_atomic_store_u32(&ctx.mtu_payload_limit, 1376U, CPLAT_MEMORY_ORDER_RELEASE);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_net_local_ipv4_mtu() が 192.0.2.2 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_net_local_ipv4_mtu() から、1400 を設定して CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_net_local_ipv4_mtu(local_address, NotNull()))
        .WillOnce(DoAll(SetArgPointee<1>(1400U), Return(CPLAT_OK)));

    // Act
    // [手順] - 10 秒に、開けていない経路を使い始める試行をする。
    const int bound_ret = api_group_retry_unbound_paths(&ctx, cplat_monotonic_time{10, 0});

    // Assert
    EXPECT_EQ(1, bound_ret); // [確認_正常系] - api_group_retry_unbound_paths() の戻り値が 1 であること。

    // [確認_正常系] - 自局の上限が、1400 からヘッダーの 124 を引いた 1276 になること。
    EXPECT_EQ(1276U, potr_internal_payload_limit(&ctx));
}
