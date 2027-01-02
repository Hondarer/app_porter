#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <porter/protocol/config_member.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <ostream>
#include <string>
#include <vector>
using namespace testing;

namespace
{
void setup_default_udp_watch_and_ttl(testing::NiceMock<Mock_cplat> &mock_cplat)
{
    static int dummy_watch_token = 0;
    ON_CALL(mock_cplat, cplat_socket_watch_attach(testing::_, testing::_, testing::_))
        .WillByDefault(
            [](cplat_socket, cplat_socket_watch **watch_out, cplat_error *)
            {
                if (watch_out != nullptr)
                {
                    *watch_out = reinterpret_cast<cplat_socket_watch *>(&dummy_watch_token);
                }
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_socket_set_multicast_ttl(testing::_, testing::_, testing::_))
        .WillByDefault(testing::Return(CPLAT_OK));
    ON_CALL(mock_cplat, cplat_net_local_ipv4_mtu(testing::_, testing::_))
        .WillByDefault(testing::DoAll(testing::SetArgPointee<1>(1500U), testing::Return(CPLAT_OK)));
}
} // namespace

TEST(apiOpenPathsUdpTest, unicast_requires_destination_port)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {}; // [状態] - 必須ポートを未設定にする。
    // Act
    int actual_ret = api_open_paths_unicast(&ctx, POTR_ROLE_SENDER); // [手順] - ソケット準備を試す。
    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, actual_ret); // [確認_異常系] - 必須ポートの欠落を設定エラーとして拒否すること。
}

TEST(apiOpenPathsUdpTest, multicast_requires_destination_port)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {}; // [状態] - 必須ポートを未設定にする。
    // Act
    int actual_ret = api_open_paths_multicast(&ctx, POTR_ROLE_RECEIVER); // [手順] - ソケット準備を試す。
    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, actual_ret); // [確認_異常系] - 必須ポートの欠落を設定エラーとして拒否すること。
}

TEST(apiOpenPathsUdpTest, broadcast_requires_destination_port)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {}; // [状態] - 必須ポートを未設定にする。
    // Act
    int actual_ret = api_open_paths_broadcast(&ctx, POTR_ROLE_SENDER); // [手順] - ソケット準備を試す。
    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, actual_ret); // [確認_異常系] - 必須ポートの欠落を設定エラーとして拒否すること。
}

TEST(apiOpenPathsUdpTest, bidir_requires_destination_port)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {}; // [状態] - 必須ポートを未設定にする。
    // Act
    int actual_ret = api_open_paths_unicast_bidir(&ctx, POTR_ROLE_SENDER); // [手順] - ソケット準備を試す。
    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, actual_ret); // [確認_異常系] - 必須ポートの欠落を設定エラーとして拒否すること。
}

TEST(apiOpenPathsUdpTest, n1_requires_destination_port)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {}; // [状態] - 必須ポートを未設定にする。
    // Act
    int actual_ret = api_open_paths_unicast_bidir_n1(&ctx); // [手順] - ソケット準備を試す。
    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_CONFIG, actual_ret); // [確認_異常系] - 必須ポートの欠落を設定エラーとして拒否すること。
}

TEST(apiOpenPathsUdpTest, unicast_success)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.dst_addr[0], "dst", sizeof("dst"));

    int opens = 0;
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [&](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(++opens);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力に呼び出しごとに 1 ずつ増やしたソケット番号を設定して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - ソケット生成と bind の結果を制御する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _))
        .WillByDefault([&](cplat_socket, const cplat_ipv4_endpoint *, cplat_error *) { return CPLAT_OK; });
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 未登録ソケットを 閉じないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(2))).Times(0);
    // Act
    int actual_ret = api_open_paths_unicast(&ctx, POTR_ROLE_SENDER); // [手順] - unicast を準備する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                       // [確認_正常系] - 準備結果を返すこと。
    EXPECT_EQ(1, ctx.n_path);                             // [確認_正常系] - 成功したパスを保持すること。
    EXPECT_EQ(static_cast<cplat_socket>(1), ctx.sock[0]); // [確認_正常系] - 登録済みソケットの所有権を保持すること。
}

TEST(apiOpenPathsUdpTest, unicast_second_bind_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.dst_addr[0], "dst", sizeof("dst"));
    std::memcpy(ctx.service.src_addr[1], "src2", sizeof("src2"));
    std::memcpy(ctx.service.dst_addr[1], "dst2", sizeof("dst2"));
    int opens = 0;
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [&](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(++opens);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力に呼び出しごとに 1 ずつ増やしたソケット番号を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _))
        .WillByDefault(
            [&](cplat_socket, const cplat_ipv4_endpoint *, cplat_error *)
            {
                return opens == 2 ? CPLAT_ERR_UNKNOWN : CPLAT_OK;
            }); // [状態] - cplat_socket_bind_udp_exclusive() から、ソケット生成が 2 回目のときだけ CPLAT_ERR_UNKNOWN を返し、それ以外は CPLAT_OK を返すように既定動作を設定する。
    int watch_token = 0;
    ON_CALL(mock_cplat, cplat_socket_watch_attach(_, _, _))
        .WillByDefault(
            [&](cplat_socket, cplat_socket_watch **watch_out, cplat_error *)
            {
                *watch_out = reinterpret_cast<cplat_socket_watch *>(&watch_token);
                return CPLAT_OK;
            }); // [状態] - ソケット生成と bind の結果を制御する。
    // Pre-Assert
    {
        InSequence seq;
        // [Pre-Assert確認_異常系] - cplat_socket_close() が 2 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_close() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(2))).WillOnce(Return());
        // [Pre-Assert確認_異常系] - cplat_socket_watch_detach() が watch_token の watch を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_watch_detach() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_detach(reinterpret_cast<cplat_socket_watch *>(&watch_token)))
            .WillOnce(Return());
        // [Pre-Assert確認_異常系] - cplat_socket_close() が 1 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_close() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(1))).WillOnce(Return());
    }
    // 失敗した 2 本目のソケットを閉じた後、1 本目の watch を解除してソケットを閉じること。
    // Act
    int actual_ret = api_open_paths_unicast(&ctx, POTR_ROLE_SENDER); // [手順] - unicast を準備する。
    // Assert
    EXPECT_EQ(POTR_ERR_IO, actual_ret);           // [確認_異常系] - 準備結果を返すこと。
    EXPECT_EQ(0, ctx.n_path);                     // [確認_異常系] - 途中失敗時は全経路を回収して 0 に戻すこと。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.sock[0]); // [確認_異常系] - 回収済みソケットを無効値へ戻すこと。
    EXPECT_EQ(nullptr, ctx.udp_watch[0]);         // [確認_異常系] - 回収済み watch を NULL へ戻すこと。
}

TEST(apiOpenPathsUdpTest, multicast_success)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力にソケット番号 9 を設定して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - cplat_socket_set_reuse_address() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).WillByDefault(Return(CPLAT_OK));
    ON_CALL(mock_cplat, cplat_socket_bind(_, _, _))
        .WillByDefault(Return(CPLAT_OK)); // [状態] - cplat_socket_bind() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 方式に必要な設定と bind の結果を指定する。
    ON_CALL(mock_cplat, cplat_socket_set_broadcast(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 未登録ソケットを 閉じないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(9))).Times(0);
    // Act
    int actual_ret = api_open_paths_multicast(&ctx, POTR_ROLE_RECEIVER); // [手順] - 方式別の経路を準備する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 準備結果を保持すること。
    EXPECT_EQ(1, ctx.n_path);       // [確認_正常系] - 成功したパスだけを数えること。
}

TEST(apiOpenPathsUdpTest, multicast_operation_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力にソケット番号 9 を設定して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - cplat_socket_set_reuse_address() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).WillByDefault(Return(CPLAT_OK));
    ON_CALL(mock_cplat, cplat_socket_bind(_, _, _))
        .WillByDefault(Return(
            CPLAT_ERR_UNKNOWN)); // [状態] - cplat_socket_bind() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 方式に必要な設定と bind の結果を指定する。
    ON_CALL(mock_cplat, cplat_socket_set_broadcast(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_異常系] - 未登録ソケットを 1 回閉じること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(9))).Times(1);
    // Act
    int actual_ret = api_open_paths_multicast(&ctx, POTR_ROLE_RECEIVER); // [手順] - 方式別の経路を準備する。
    // Assert
    EXPECT_EQ(POTR_ERR_IO, actual_ret); // [確認_異常系] - 準備結果を保持すること。
    EXPECT_EQ(0, ctx.n_path);           // [確認_異常系] - 成功したパスだけを数えること。
}

TEST(apiOpenPathsUdpTest, broadcast_success)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力にソケット番号 9 を設定して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - cplat_socket_set_reuse_address() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).WillByDefault(Return(CPLAT_OK));
    ON_CALL(mock_cplat, cplat_socket_bind(_, _, _))
        .WillByDefault(Return(CPLAT_OK)); // [状態] - cplat_socket_bind() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 方式に必要な設定と bind の結果を指定する。
    ON_CALL(mock_cplat, cplat_socket_set_broadcast(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 未登録ソケットを 閉じないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(9))).Times(0);
    // Act
    int actual_ret = api_open_paths_broadcast(&ctx, POTR_ROLE_RECEIVER); // [手順] - 方式別の経路を準備する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 準備結果を保持すること。
    EXPECT_EQ(1, ctx.n_path);       // [確認_正常系] - 成功したパスだけを数えること。
}

TEST(apiOpenPathsUdpTest, broadcast_operation_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力にソケット番号 9 を設定して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - cplat_socket_set_reuse_address() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).WillByDefault(Return(CPLAT_OK));
    ON_CALL(mock_cplat, cplat_socket_bind(_, _, _))
        .WillByDefault(Return(
            CPLAT_ERR_UNKNOWN)); // [状態] - cplat_socket_bind() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 方式に必要な設定と bind の結果を指定する。
    ON_CALL(mock_cplat, cplat_socket_set_broadcast(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_異常系] - 未登録ソケットを 1 回閉じること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(9))).Times(1);
    // Act
    int actual_ret = api_open_paths_broadcast(&ctx, POTR_ROLE_RECEIVER); // [手順] - 方式別の経路を準備する。
    // Assert
    EXPECT_EQ(POTR_ERR_IO, actual_ret); // [確認_異常系] - 準備結果を保持すること。
    EXPECT_EQ(0, ctx.n_path);           // [確認_異常系] - 成功したパスだけを数えること。
}

TEST(apiOpenPathsUdpTest, dynamic_bidir_success)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;

    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力にソケット番号 9 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 方式に必要な設定と bind の結果を指定する。
    ON_CALL(mock_cplat, cplat_socket_set_broadcast(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 未登録ソケットを 閉じないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(9))).Times(0);
    // Act
    int actual_ret = api_open_paths_unicast_bidir(&ctx, POTR_ROLE_RECEIVER); // [手順] - 方式別の経路を準備する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 準備結果を保持すること。
    EXPECT_EQ(1, ctx.n_path);       // [確認_正常系] - 成功したパスだけを数えること。
}

TEST(apiOpenPathsUdpTest, dynamic_bidir_operation_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;

    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力にソケット番号 9 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _))
        .WillByDefault(Return(
            CPLAT_ERR_UNKNOWN)); // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 方式に必要な設定と bind の結果を指定する。
    ON_CALL(mock_cplat, cplat_socket_set_broadcast(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_異常系] - 未登録ソケットを 1 回閉じること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(9))).Times(1);
    // Act
    int actual_ret = api_open_paths_unicast_bidir(&ctx, POTR_ROLE_RECEIVER); // [手順] - 方式別の経路を準備する。
    // Assert
    EXPECT_EQ(POTR_ERR_IO, actual_ret); // [確認_異常系] - 準備結果を保持すること。
    EXPECT_EQ(0, ctx.n_path);           // [確認_異常系] - 成功したパスだけを数えること。
}

TEST(apiOpenPathsUdpTest, n1_success)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;

    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力にソケット番号 9 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 方式に必要な設定と bind の結果を指定する。
    ON_CALL(mock_cplat, cplat_socket_set_broadcast(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 未登録ソケットを 閉じないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(9))).Times(0);
    // Act
    int actual_ret = api_open_paths_unicast_bidir_n1(&ctx); // [手順] - 方式別の経路を準備する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 準備結果を保持すること。
    EXPECT_EQ(1, ctx.n_path);       // [確認_正常系] - 成功したパスだけを数えること。
}

TEST(apiOpenPathsUdpTest, n1_operation_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;

    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力にソケット番号 9 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _))
        .WillByDefault(Return(
            CPLAT_ERR_UNKNOWN)); // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 方式に必要な設定と bind の結果を指定する。
    ON_CALL(mock_cplat, cplat_socket_set_broadcast(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_異常系] - 未登録ソケットを 1 回閉じること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(9))).Times(1);
    // Act
    int actual_ret = api_open_paths_unicast_bidir_n1(&ctx); // [手順] - 方式別の経路を準備する。
    // Assert
    EXPECT_EQ(POTR_ERR_IO, actual_ret); // [確認_異常系] - 準備結果を保持すること。
    EXPECT_EQ(0, ctx.n_path);           // [確認_異常系] - 成功したパスだけを数えること。
}

TEST(apiOpenPathsUdpTest, n1_table_failure_preserves_socket_for_cleanup)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(5);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力にソケット番号 5 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    int watch_token = 0;
    ON_CALL(mock_cplat, cplat_socket_watch_attach(_, _, _))
        .WillByDefault(
            [&](cplat_socket, cplat_socket_watch **watch_out, cplat_error *)
            {
                *watch_out = reinterpret_cast<cplat_socket_watch *>(&watch_token);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_watch_attach() から、出力に watch_token の watch を設定して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - ソケット生成後のピア テーブル初期化を失敗させる。
    ON_CALL(mock_porter, potr_internal_peer_table_init(_)).WillByDefault(Return(POTR_ERR_OUT_OF_MEMORY));
    // Pre-Assert
    {
        InSequence seq;
        // [Pre-Assert確認_異常系] - cplat_socket_watch_detach() が watch_token の watch を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_watch_detach() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_detach(reinterpret_cast<cplat_socket_watch *>(&watch_token)))
            .WillOnce(Return());
        // [Pre-Assert確認_異常系] - cplat_socket_close() が 5 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_close() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(5))).WillOnce(Return());
    }
    // テーブル初期化失敗時に watch を解除してソケットを閉じること。
    // Act
    int actual_ret = api_open_paths_unicast_bidir_n1(&ctx); // [手順] - N:1 を準備する。
    // Assert
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, actual_ret); // [確認_異常系] - テーブルの失敗を返すこと。
    EXPECT_EQ(0, ctx.n_path);                      // [確認_異常系] - 回収後は経路数が 0 であること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.sock[0]);  // [確認_異常系] - 回収済みソケットが無効値であること。
    EXPECT_EQ(nullptr, ctx.udp_watch[0]);          // [確認_異常系] - 回収済み watch が NULL であること。
}

TEST(apiOpenPathsUdpTest, resolution_failure_precedes_socket_creation)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42 を設定して POTR_OK を返すように既定動作を設定する。
    NiceMock<Mock_cplat> mock_cplat;
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.dst_addr[0], "dst", sizeof("dst"));
    // [状態] - アドレス解決を失敗させる。
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _)).WillByDefault(Return(POTR_ERR_INVALID_ARGUMENT));
    // Pre-Assert
    EXPECT_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .Times(0); // [Pre-Assert確認_異常系] - 解決失敗後にソケットを生成しないこと。
    // Act
    int actual_ret = api_open_paths_unicast(&ctx, POTR_ROLE_RECEIVER); // [手順] - 経路を準備する。
    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, actual_ret); // [確認_異常系] - アドレスの結果分類を保持すること。
    EXPECT_EQ(0, ctx.n_path);                         // [確認_異常系] - 未完成の経路を数えないこと。
}

// 受信側が dst_addr1 の解決値でグループに参加することの確認
TEST(apiOpenPathsUdpTest, multicast_receiver_joins_with_dst_addr)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *host, uint32_t *out)
            {
                if (std::strcmp(host, "dst") == 0)
                {
                    *out = 77U;
                }
                else
                {
                    *out = 42U;
                }
                return POTR_OK;
            }); // [状態] - src は 42U、dst は 77U に解決する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - グループ アドレスの解析を成功させる。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.dst_addr[0], "dst", sizeof("dst"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - ソケット生成を成功させる。
    // [状態] - cplat_socket_set_reuse_address() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).WillByDefault(Return(CPLAT_OK));
    ON_CALL(mock_cplat, cplat_socket_bind(_, _, _)).WillByDefault(Return(CPLAT_OK)); // [状態] - bind を成功させる。
    // [状態] - グループ参加を成功させる。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_join_multicast_group() が 77U を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, 77U, _)).Times(1);
    EXPECT_CALL(mock_cplat, cplat_socket_close(_)).Times(0); // [Pre-Assert確認_正常系] - 未登録ソケットを閉じないこと。
    // Act
    int actual_ret = api_open_paths_multicast(&ctx, POTR_ROLE_RECEIVER); // [手順] - 受信側の経路を準備する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - api_open_paths_multicast() の戻り値が POTR_OK であること。
    EXPECT_EQ(1, ctx.n_path);       // [確認_正常系] - ctx.n_path が 1 であること。
    // [確認_正常系] - ctx.multicast_if_resolved[0] が 77U であること。(dst_addr1 の解決値を参加 NIC として保持したことの確認)
    EXPECT_EQ(77U, ctx.multicast_if_resolved[0]);
    // [確認_正常系] - ctx.src_addr_resolved[0] が 42U であること。(送信元の照合値を変えていないことの確認)
    EXPECT_EQ(42U, ctx.src_addr_resolved[0]);
}

// 受信側が dst_addr1 を省略したとき src_addr1 の解決値でグループに参加することの確認
TEST(apiOpenPathsUdpTest, multicast_receiver_joins_with_src_addr_when_dst_omitted)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - アドレス解決を 42U で成功させる。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - グループ アドレスの解析を成功させる。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - ソケット生成を成功させる。
    // [状態] - cplat_socket_set_reuse_address() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).WillByDefault(Return(CPLAT_OK));
    ON_CALL(mock_cplat, cplat_socket_bind(_, _, _)).WillByDefault(Return(CPLAT_OK)); // [状態] - bind を成功させる。
    // [状態] - グループ参加を成功させる。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_join_multicast_group() が 42U を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, 42U, _)).Times(1);
    // Act
    int actual_ret = api_open_paths_multicast(&ctx, POTR_ROLE_RECEIVER); // [手順] - 受信側の経路を準備する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - api_open_paths_multicast() の戻り値が POTR_OK であること。
    EXPECT_EQ(1, ctx.n_path);       // [確認_正常系] - ctx.n_path が 1 であること。
    // [確認_正常系] - ctx.multicast_if_resolved[0] が 42U であること。(省略時に src_addr1 の解決値を参加 NIC としたことの確認)
    EXPECT_EQ(42U, ctx.multicast_if_resolved[0]);
}

// 送信側は dst_addr1 があっても src_addr1 の解決値でグループに参加することの確認
TEST(apiOpenPathsUdpTest, multicast_sender_joins_with_src_addr)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *host, uint32_t *out)
            {
                if (std::strcmp(host, "dst") == 0)
                {
                    *out = 77U;
                }
                else
                {
                    *out = 42U;
                }
                return POTR_OK;
            }); // [状態] - src は 42U、dst は 77U に解決する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - グループ アドレスの解析を成功させる。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.dst_addr[0], "dst", sizeof("dst"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - ソケット生成を成功させる。
    // [状態] - bind を成功させる。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - グループ参加を成功させる。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - 送信インターフェイスの設定を成功させる。
    ON_CALL(mock_cplat, cplat_socket_set_multicast_interface(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_join_multicast_group() が 42U を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, 42U, _)).Times(1);
    // [Pre-Assert確認_正常系] - api_paths_resolve_ipv4() が 1 回呼び出されること。(dst_addr1 を解決しないことの確認)
    EXPECT_CALL(mock_porter, api_paths_resolve_ipv4(_, _)).Times(1);
    // Act
    int actual_ret = api_open_paths_multicast(&ctx, POTR_ROLE_SENDER); // [手順] - 送信側の経路を準備する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - api_open_paths_multicast() の戻り値が POTR_OK であること。
    EXPECT_EQ(1, ctx.n_path);       // [確認_正常系] - ctx.n_path が 1 であること。
    // [確認_正常系] - ctx.multicast_if_resolved[0] が 42U であること。(送信側が src_addr1 の解決値を参加 NIC としたことの確認)
    EXPECT_EQ(42U, ctx.multicast_if_resolved[0]);
}

// 送信側で送信インターフェイスの設定に失敗した場合に、ソケットを閉じて POTR_ERR_IO を返すことの確認
TEST(apiOpenPathsUdpTest, multicast_sender_set_interface_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - src を 42U に解決する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - グループ アドレスの解析を成功させる。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - ソケット生成を成功させる。
    // [状態] - bind を成功させる。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - グループ参加を成功させる。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_socket_set_multicast_interface() が 9、42U を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_socket_set_multicast_interface() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_set_multicast_interface(static_cast<cplat_socket>(9), 42U, _))
        .WillOnce(Return(CPLAT_ERR_UNKNOWN));
    // [Pre-Assert確認_異常系] - cplat_socket_close() が 9 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(9))).Times(1);
    // Act
    int actual_ret = api_open_paths_multicast(&ctx, POTR_ROLE_SENDER); // [手順] - 送信側の経路を準備する。
    // Assert
    // [確認_異常系] - api_open_paths_multicast() の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, actual_ret);
}

// dst_addr2 だけの経路を列挙しないことの確認
TEST(apiOpenPathsUdpTest, multicast_ignores_dst_only_path)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *host, uint32_t *out)
            {
                if (std::strcmp(host, "dst2") == 0)
                {
                    *out = 77U;
                }
                else
                {
                    *out = 42U;
                }
                return POTR_OK;
            }); // [状態] - src は 42U、dst2 は 77U に解決する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - グループ アドレスの解析を成功させる。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.dst_addr[1], "dst2", sizeof("dst2"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            }); // [状態] - ソケット生成を成功させる。
    // [状態] - cplat_socket_set_reuse_address() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).WillByDefault(Return(CPLAT_OK));
    ON_CALL(mock_cplat, cplat_socket_bind(_, _, _)).WillByDefault(Return(CPLAT_OK)); // [状態] - bind を成功させる。
    // [状態] - グループ参加を成功させる。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _)).WillByDefault(Return(CPLAT_OK));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_join_multicast_group() が 42U を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, 42U, _)).Times(1);
    // [Pre-Assert確認_正常系] - api_paths_resolve_ipv4() が 1 回呼び出されること。(dst_addr2 だけの経路を解決しないことの確認)
    EXPECT_CALL(mock_porter, api_paths_resolve_ipv4(_, _)).Times(1);
    // Act
    int actual_ret = api_open_paths_multicast(&ctx, POTR_ROLE_RECEIVER); // [手順] - 受信側の経路を準備する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - api_open_paths_multicast() の戻り値が POTR_OK であること。
    EXPECT_EQ(1, ctx.n_path); // [確認_正常系] - ctx.n_path が 1 であること。(dst_addr2 だけの経路を数えないことの確認)
}

// 受信側で dst_addr1 の解決に失敗したとき open が失敗することの確認
TEST(apiOpenPathsUdpTest, multicast_receiver_dst_resolution_failure)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *host, uint32_t *out)
            {
                if (std::strcmp(host, "dst") == 0)
                {
                    return POTR_ERR_INVALID_ARGUMENT;
                }
                *out = 42U;
                return POTR_OK;
            }); // [状態] - src の解決は成功させ、dst の解決は失敗させる。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - グループ アドレスの解析を成功させる。
    potr_context ctx = {};
    ctx.service.dst_port = 1234;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.dst_addr[0], "dst", sizeof("dst"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    // Pre-Assert
    // [Pre-Assert確認_異常系] - 解決失敗後にソケットを生成しないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_open(_, _, _)).Times(0);
    // Act
    int actual_ret = api_open_paths_multicast(&ctx, POTR_ROLE_RECEIVER); // [手順] - 受信側の経路を準備する。
    // Assert
    // [確認_異常系] - api_open_paths_multicast() の戻り値が POTR_ERR_INVALID_ARGUMENT であること。(解決関数の結果を返したことの確認)
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, actual_ret);
    EXPECT_EQ(0, ctx.n_path); // [確認_異常系] - ctx.n_path が 0 であること。
}

// udp_receive_buffer_size の値の決まり方 (既定値、global、service 優先、DISABLED の扱い) の確認
TEST(apiOpenPathsUdpTest, udp_receive_buffer_size_resolution)
{
    // Arrange
    // [状態] - サービス定義とグローバル設定を 0 初期化する。
    potr_service_def svc = {};
    potr_global_config glb = {};

    // Pre-Assert

    // Act
    uint32_t default_val = resolve_udp_receive_buffer_size(&svc, &glb);
    // [手順] - 両方 0 で解決する。
    glb.udp_receive_buffer_size = 1048576U;
    uint32_t global_val = resolve_udp_receive_buffer_size(&svc, &glb);
    // [手順] - global に 1048576U、service に 0 で解決する。
    svc.udp_receive_buffer_size = 524288U;
    uint32_t service_val = resolve_udp_receive_buffer_size(&svc, &glb);
    // [手順] - service に 524288U を指定して解決する。
    svc.udp_receive_buffer_size = POTR_FLOW_CONTROL_DISABLED;
    uint32_t service_disabled_val = resolve_udp_receive_buffer_size(&svc, &glb);
    // [手順] - service に POTR_FLOW_CONTROL_DISABLED を指定して解決する。
    svc.udp_receive_buffer_size = 0U;
    glb.udp_receive_buffer_size = POTR_FLOW_CONTROL_DISABLED;
    uint32_t global_disabled_val = resolve_udp_receive_buffer_size(&svc, &glb);
    // [手順] - global に POTR_FLOW_CONTROL_DISABLED、service に 0 を指定して解決する。
    svc.udp_receive_buffer_size = 262144U;
    // [手順] - global が POTR_FLOW_CONTROL_DISABLED のまま、service に 262144U を指定して解決する。
    uint32_t service_over_global_disabled_val = resolve_udp_receive_buffer_size(&svc, &glb);

    // Assert
    // [確認_正常系] - 両方 0 のとき既定値 (4194304U) であること。
    EXPECT_EQ(POTR_DEFAULT_UDP_RECEIVE_BUFFER_SIZE, default_val);
    EXPECT_EQ(1048576U, global_val);     // [確認_正常系] - service が 0 のとき global の値であること。
    EXPECT_EQ(524288U, service_val);     // [確認_正常系] - service が非 0 のとき service の値が優先されること。
    EXPECT_EQ(0U, service_disabled_val); // [確認_正常系] - service が DISABLED のとき 0U (要求しない) であること。
    // [確認_正常系] - global が DISABLED かつ service が 0 のとき 0U (要求しない) であること。
    EXPECT_EQ(0U, global_disabled_val);
    // [確認_正常系] - global の DISABLED を service の値で上書きできること。
    EXPECT_EQ(262144U, service_over_global_disabled_val);
}

// UDP の全通信種別 (送信者・受信者、片方向・双方向・N 対 1) で cplat_socket_set_receive_buffer_size() を呼ぶことの確認
TEST(apiOpenPathsUdpTest, udp_receive_buffer_size_requested_on_all_udp_paths)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42U を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 42U を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_table_init(_))
        .WillByDefault(
            Return(POTR_OK)); // [状態] - potr_internal_peer_table_init() から POTR_OK を返すように既定動作を設定する。
    int next_sock = 10;
    ON_CALL(mock_cplat, cplat_socket_open(CPLAT_SOCKET_UDP, _, _))
        .WillByDefault(
            [&](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(++next_sock);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力に呼び出しごとに 1 ずつ増やしたソケット番号を設定して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - cplat_socket_set_reuse_address() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _)).WillByDefault(Return(CPLAT_OK));
    ON_CALL(mock_cplat, cplat_socket_bind(_, _, _))
        .WillByDefault(Return(CPLAT_OK)); // [状態] - cplat_socket_bind() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_multicast_interface(_, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_set_multicast_interface() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_broadcast(_, _, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_socket_set_broadcast() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_get_receive_buffer_size(_, _, _))
        .WillByDefault(
            [](cplat_socket, size_t *size_out, cplat_error *)
            {
                *size_out = POTR_DEFAULT_UDP_RECEIVE_BUFFER_SIZE;
                return CPLAT_OK;
            }); // [状態] - UDP ソケットの作成・設定をすべて成功させ、取得値は要求値と同じにする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - UDP の全 11 経路で既定値 (4 MiB) の要求が 1 回ずつ呼ばれること。
    // [Pre-Assert手順] - cplat_socket_set_receive_buffer_size() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat,
                cplat_socket_set_receive_buffer_size(_, static_cast<size_t>(POTR_DEFAULT_UDP_RECEIVE_BUFFER_SIZE), _))
        .Times(11)
        .WillRepeatedly(Return(CPLAT_OK));

    // Act
    // [手順] - unicast の送信者と受信者を開く。
    potr_context ctx = {};
    ctx.service.dst_port = 5000;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.dst_addr[0], "dst", sizeof("dst"));
    int ret_unicast_sender = api_open_paths_unicast(&ctx, POTR_ROLE_SENDER);
    ctx.n_path = 0;
    int ret_unicast_receiver = api_open_paths_unicast(&ctx, POTR_ROLE_RECEIVER);

    // [手順] - multicast の送信者と受信者を開く。
    ctx = {};
    ctx.service.dst_port = 6000;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.multicast_group, "239.0.0.1", sizeof("239.0.0.1"));
    int ret_mcast_sender = api_open_paths_multicast(&ctx, POTR_ROLE_SENDER);
    ctx.n_path = 0;
    int ret_mcast_receiver = api_open_paths_multicast(&ctx, POTR_ROLE_RECEIVER);

    // [手順] - broadcast の送信者と受信者を開く。
    ctx = {};
    ctx.service.dst_port = 7000;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    int ret_bcast_sender = api_open_paths_broadcast(&ctx, POTR_ROLE_SENDER);
    ctx.n_path = 0;
    int ret_bcast_receiver = api_open_paths_broadcast(&ctx, POTR_ROLE_RECEIVER);

    // [手順] - unicast_bidir の動的受信者、1:1 送信者、1:1 受信者を開く。
    ctx = {};
    ctx.service.dst_port = 8000;
    int ret_bidir_dyn_receiver = api_open_paths_unicast_bidir(&ctx, POTR_ROLE_RECEIVER);
    ctx = {};
    ctx.service.dst_port = 8000;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.dst_addr[0], "dst", sizeof("dst"));
    int ret_bidir_sender = api_open_paths_unicast_bidir(&ctx, POTR_ROLE_SENDER);
    ctx.n_path = 0;
    int ret_bidir_receiver = api_open_paths_unicast_bidir(&ctx, POTR_ROLE_RECEIVER);

    // [手順] - unicast_bidir_n1 の dst_addr 省略と dst_addr 指定を開く。
    ctx = {};
    ctx.service.dst_port = 9000;
    int ret_n1_any = api_open_paths_unicast_bidir_n1(&ctx);
    ctx = {};
    ctx.service.dst_port = 9000;
    std::memcpy(ctx.service.dst_addr[0], "dst", sizeof("dst"));
    int ret_n1_addr = api_open_paths_unicast_bidir_n1(&ctx);

    // Assert
    EXPECT_EQ(POTR_OK, ret_unicast_sender);     // [確認_正常系] - unicast 送信者が成功すること。
    EXPECT_EQ(POTR_OK, ret_unicast_receiver);   // [確認_正常系] - unicast 受信者が成功すること。
    EXPECT_EQ(POTR_OK, ret_mcast_sender);       // [確認_正常系] - multicast 送信者が成功すること。
    EXPECT_EQ(POTR_OK, ret_mcast_receiver);     // [確認_正常系] - multicast 受信者が成功すること。
    EXPECT_EQ(POTR_OK, ret_bcast_sender);       // [確認_正常系] - broadcast 送信者が成功すること。
    EXPECT_EQ(POTR_OK, ret_bcast_receiver);     // [確認_正常系] - broadcast 受信者が成功すること。
    EXPECT_EQ(POTR_OK, ret_bidir_dyn_receiver); // [確認_正常系] - unicast_bidir 動的受信者が成功すること。
    EXPECT_EQ(POTR_OK, ret_bidir_sender);       // [確認_正常系] - unicast_bidir 送信者が成功すること。
    EXPECT_EQ(POTR_OK, ret_bidir_receiver);     // [確認_正常系] - unicast_bidir 受信者が成功すること。
    EXPECT_EQ(POTR_OK, ret_n1_any);             // [確認_正常系] - unicast_bidir_n1 (INADDR_ANY) が成功すること。
    EXPECT_EQ(POTR_OK, ret_n1_addr);            // [確認_正常系] - unicast_bidir_n1 (dst_addr 指定) が成功すること。
}

// udp_receive_buffer_size が「要求しない」(POTR_FLOW_CONTROL_DISABLED) のとき、要求を呼ばないことの確認
TEST(apiOpenPathsUdpTest, udp_receive_buffer_size_disabled_skips_request)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42U を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(10);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力にソケット番号 10 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - サービスの udp_receive_buffer_size に POTR_FLOW_CONTROL_DISABLED を設定する。
    potr_context ctx = {};
    ctx.service.dst_port = 5000;
    ctx.service.udp_receive_buffer_size = POTR_FLOW_CONTROL_DISABLED;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.dst_addr[0], "dst", sizeof("dst"));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_set_receive_buffer_size() が呼ばれないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_set_receive_buffer_size(_, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - cplat_socket_get_receive_buffer_size() が呼ばれないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_get_receive_buffer_size(_, _, _)).Times(0);

    // Act
    int actual_ret = api_open_paths_unicast(&ctx, POTR_ROLE_RECEIVER); // [手順] - unicast 経路を開く。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 戻り値が POTR_OK であること。
}

// 要求が失敗してもエラーにせず続行し、警告に要求値・実際の値・OS 設定の見直しをサービスごとに 1 回記録することの確認
TEST(apiOpenPathsUdpTest, udp_receive_buffer_size_failure_continues_and_warns_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42U を設定して POTR_OK を返すように既定動作を設定する。
    int opens = 0;
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [&](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(++opens);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力に呼び出しごとに 1 ずつ増やしたソケット番号を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_receive_buffer_size(_, _, _))
        .WillByDefault(Return(
            CPLAT_ERR_UNKNOWN)); // [状態] - cplat_socket_set_receive_buffer_size() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_get_receive_buffer_size(_, _, _))
        .WillByDefault(
            [](cplat_socket, size_t *size_out, cplat_error *)
            {
                *size_out = 212992U;
                return CPLAT_OK;
            }); // [状態] - cplat_socket_get_receive_buffer_size() から、受信バッファー サイズの出力に 212992U を設定して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 2 経路の unicast で、要求を失敗させ、取得値を 212992 にする。
    potr_context ctx = {};
    ctx.service.service_id = 1001;
    ctx.service.dst_port = 5000;
    ctx.global.udp_receive_buffer_size = 4194304U;
    std::memcpy(ctx.service.src_addr[0], "src1", sizeof("src1"));
    std::memcpy(ctx.service.dst_addr[0], "dst1", sizeof("dst1"));
    std::memcpy(ctx.service.src_addr[1], "src2", sizeof("src2"));
    std::memcpy(ctx.service.dst_addr[1], "dst2", sizeof("dst2"));

    // Pre-Assert
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    // [Pre-Assert確認_正常系] - 2 経路あっても警告に要求値、実際の値、OS 設定の見直しが 1 回だけ記録されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                                   AllOf(HasSubstr("requested=4194304"), HasSubstr("actual=212992"),
                                                         HasSubstr("OS receive buffer settings"))))
        .Times(1);

    // Act
    int actual_ret = api_open_paths_unicast(&ctx, POTR_ROLE_RECEIVER); // [手順] - 2 経路の unicast を開く。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 要求が失敗してもエラーにせず POTR_OK を返すこと。
    EXPECT_EQ(2, ctx.n_path);       // [確認_正常系] - 2 経路すべてが開かれること。
}

// 受信バッファーの大きさを取得できない場合に、エラーにせず続行し、実際の値が不明であることを、警告にサービスごとに 1 回記録することの確認
TEST(apiOpenPathsUdpTest, udp_receive_buffer_size_unknown_continues_and_warns_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    // [状態] - api_paths_resolve_ipv4() から、出力に 42U を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            });
    int opens = 0;
    // [状態] - cplat_socket_open() から、出力に呼び出しごとに 1 ずつ増やしたソケット番号を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [&](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(++opens);
                return CPLAT_OK;
            });
    // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_socket_set_receive_buffer_size() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_receive_buffer_size(_, _, _)).WillByDefault(Return(CPLAT_ERR_UNKNOWN));
    // [状態] - cplat_socket_get_receive_buffer_size() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_get_receive_buffer_size(_, _, _)).WillByDefault(Return(CPLAT_ERR_UNKNOWN));
    // [状態] - 2 経路の unicast で、要求と取得をどちらも失敗させる。
    potr_context ctx = {};
    ctx.service.service_id = 1001;
    ctx.service.dst_port = 5000;
    ctx.global.udp_receive_buffer_size = 4194304U;
    std::memcpy(ctx.service.src_addr[0], "src1", sizeof("src1"));
    std::memcpy(ctx.service.dst_addr[0], "dst1", sizeof("dst1"));
    std::memcpy(ctx.service.src_addr[1], "src2", sizeof("src2"));
    std::memcpy(ctx.service.dst_addr[1], "dst2", sizeof("dst2"));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    // [Pre-Assert確認_正常系] - 2 経路あっても警告に要求値、実際の値、OS 設定の見直しが 1 回だけ記録されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                                   AllOf(HasSubstr("requested=4194304"), HasSubstr("actual=unknown"),
                                                         HasSubstr("OS receive buffer settings"))))
        .Times(1);

    // Act
    int actual_ret = api_open_paths_unicast(&ctx, POTR_ROLE_RECEIVER); // [手順] - 2 経路の unicast を開く。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 取得が失敗してもエラーにせず POTR_OK を返すこと。
    EXPECT_EQ(2, ctx.n_path);       // [確認_正常系] - 2 経路すべてが開かれること。
}

// 取得値が要求値より小さい場合に警告をサービスごとに 1 回記録し、要求値以上の場合は記録しないことの確認
TEST(apiOpenPathsUdpTest, udp_receive_buffer_size_compares_actual_and_requested_for_warning)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    setup_default_udp_watch_and_ttl(mock_cplat);
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42U を設定して POTR_OK を返すように既定動作を設定する。
    int opens = 0;
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [&](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(++opens);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力に呼び出しごとに 1 ずつ増やしたソケット番号を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_receive_buffer_size(_, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_set_receive_buffer_size() から CPLAT_OK を返すように既定動作を設定する。
    size_t mock_actual_size = 425984U;
    ON_CALL(mock_cplat, cplat_socket_get_receive_buffer_size(_, _, _))
        .WillByDefault(
            [&](cplat_socket, size_t *size_out, cplat_error *)
            {
                *size_out = mock_actual_size;
                return CPLAT_OK;
            }); // [状態] - cplat_socket_get_receive_buffer_size() から、受信バッファー サイズの出力に mock_actual_size を設定して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 要求成功とし、取得値が要求値未満・同値・2 倍の 3 ケースを用意する。
    potr_context ctx_small = {};
    ctx_small.service.service_id = 1002;
    ctx_small.service.dst_port = 5001;
    ctx_small.service.udp_receive_buffer_size = 4194304U;
    std::memcpy(ctx_small.service.src_addr[0], "src1", sizeof("src1"));
    std::memcpy(ctx_small.service.dst_addr[0], "dst1", sizeof("dst1"));
    std::memcpy(ctx_small.service.src_addr[1], "src2", sizeof("src2"));
    std::memcpy(ctx_small.service.dst_addr[1], "dst2", sizeof("dst2"));
    potr_context ctx_exact = ctx_small;
    ctx_exact.service.service_id = 1003;
    potr_context ctx_doubled = ctx_small;
    ctx_doubled.service.service_id = 1004;

    // Pre-Assert
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    // [Pre-Assert確認_正常系] - 取得値が要求値より小さいサービス 1002 は 2 経路でも警告が 1 回だけ記録されること。
    EXPECT_CALL(mock_cplat,
                cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                       AllOf(HasSubstr("service_id=1002"), HasSubstr("requested=4194304"),
                                             HasSubstr("actual=425984"), HasSubstr("OS receive buffer settings"))))
        .Times(1);
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("service_id=1003")))
        .Times(0); // [Pre-Assert確認_正常系] - 取得値が要求値と同じサービス 1003 は警告を記録しないこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr("service_id=1004")))
        .Times(0); // [Pre-Assert確認_正常系] - 取得値が要求値の 2 倍のサービス 1004 は警告を記録しないこと。

    // Act
    mock_actual_size = 425984U;
    int ret_small = api_open_paths_unicast(&ctx_small, POTR_ROLE_RECEIVER);
    // [手順] - 取得値 425984 (< 4194304) でサービス 1002 を開く。
    mock_actual_size = 4194304U;
    int ret_exact = api_open_paths_unicast(&ctx_exact, POTR_ROLE_RECEIVER);
    // [手順] - 取得値 4194304 (== 4194304) でサービス 1003 を開く。
    mock_actual_size = 8388608U;
    // [手順] - 取得値 8388608 (2 倍) でサービス 1004 を開く。
    int ret_doubled = api_open_paths_unicast(&ctx_doubled, POTR_ROLE_RECEIVER);

    // Assert
    EXPECT_EQ(POTR_OK, ret_small);   // [確認_正常系] - サービス 1002 が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret_exact);   // [確認_正常系] - サービス 1003 が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret_doubled); // [確認_正常系] - サービス 1004 が POTR_OK であること。
}

namespace
{

/**
 *  文字列の IPv4 アドレスを、ネットワーク バイト オーダーの値にします。
 *  Google Mock は引数の照合中に内部の排他を保持します。照合からも呼び出すため、mock を通さずに実関数を呼びます。
 */
int parse_address(const char *text, uint32_t *out)
{
    return (delegate_real_cplat_ipv4_parse(text, out) == CPLAT_OK) ? POTR_OK : POTR_ERR_IO;
}

/** アドレスとポートが、期待するエンドポイントと一致することを判定します。照合中に呼ばれるため、mock の関数を使いません。 */
MATCHER_P2(IsEndpoint, address, port, "")
{
    uint32_t expected = 0U;
    uint8_t port_octets[2] = {};

    if (arg == nullptr || parse_address(address, &expected) != POTR_OK)
    {
        return false;
    }
    std::memcpy(port_octets, &arg->port, sizeof(port_octets));
    const int actual_port = (port_octets[0] << 8) | port_octets[1];
    *result_listener << "address: " << arg->address << ", port: " << actual_port;
    return arg->address == expected && actual_port == port;
}

/** サービス定義の文字列の欄へ、文字列を格納します。 */
template <size_t Size> void set_text(char (&field)[Size], const char *text)
{
    std::snprintf(field, Size, "%s", text);
}

/** 1 から順に番号を付けたソケットを返すように、ソケットの操作の既定動作を設定します。 */
// [サブ手順 名前=apiOpenPathsUdpTest.PrepareNumberedSockets]
void prepare_numbered_sockets(NiceMock<Mock_cplat> &mock_cplat, NiceMock<Mock_porter> &mock_porter, int &opens)
{
    setup_default_udp_watch_and_ttl(mock_cplat);
    // [状態] - api_paths_resolve_ipv4() から、"192.0.2.1" 形式の文字列を解析した値を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _)).WillByDefault(parse_address);
    // [状態] - api_paths_parse_ipv4() から、api_paths_resolve_ipv4() と同じ結果を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _)).WillByDefault(parse_address);
    // [状態] - cplat_socket_open() から、出力に 1 から順に増やしたソケット番号を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_open(CPLAT_SOCKET_UDP, _, _))
        .WillByDefault(
            [&opens](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(++opens);
                return CPLAT_OK;
            });
    // [状態] - cplat_socket_close() が、何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_close(_)).WillByDefault(Return());
    // [状態] - cplat_socket_watch_detach() が、何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_detach(_)).WillByDefault(Return());
    // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_socket_set_multicast_interface() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_multicast_interface(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_socket_set_broadcast() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_broadcast(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - potr_internal_peer_table_init() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_table_init(_)).WillByDefault(Return(POTR_OK));
    // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_socket_bind() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_socket_set_reuse_address() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).WillByDefault(Return(CPLAT_OK));
}
// [サブ手順終了]

} // namespace

// unicast / unicast_bidir の送信者が port=0 (OS 自動割り当て) の場合も、共有を指定せずに独占して bind することの確認
TEST(apiOpenPathsUdpTest, unicast_ephemeral_port_binds_exclusively)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int opens = 0;
    // [サブ手順参照 名前=apiOpenPathsUdpTest.PrepareNumberedSockets]
    prepare_numbered_sockets(mock_cplat, mock_porter, opens);
    // [状態] - unicast と unicast_bidir の送信者に src_port=0 を設定する。
    potr_context ctx_unicast = {};
    ctx_unicast.service.dst_port = 5000;
    set_text(ctx_unicast.service.src_addr[0], "192.0.2.1");
    set_text(ctx_unicast.service.dst_addr[0], "192.0.2.2");
    potr_context ctx_bidir = {};
    ctx_bidir.service.dst_port = 5001;
    set_text(ctx_bidir.service.dst_addr[0], "192.0.2.2");

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_set_reuse_address() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - cplat_socket_bind() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_bind(_, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - cplat_socket_bind_udp_exclusive() がソケット 1 と 192.0.2.1 のポート 0 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat,
                cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(1), IsEndpoint("192.0.2.1", 0), _))
        .Times(1);
    // [Pre-Assert確認_正常系] - cplat_socket_bind_udp_exclusive() がソケット 2 と 0.0.0.0 のポート 0 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(2), IsEndpoint("0.0.0.0", 0), _))
        .Times(1);

    // Act
    // [手順] - src_port=0 で unicast 送信者の経路を開く。
    int ret_unicast = api_open_paths_unicast(&ctx_unicast, POTR_ROLE_SENDER);
    // [手順] - src_port=0 で unicast_bidir 送信者の経路を開く。
    int ret_bidir = api_open_paths_unicast_bidir(&ctx_bidir, POTR_ROLE_SENDER);

    // Assert
    EXPECT_EQ(POTR_OK, ret_unicast); // [確認_正常系] - api_open_paths_unicast() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret_bidir);   // [確認_正常系] - api_open_paths_unicast_bidir() の戻り値が POTR_OK であること。
}

// unicast / unicast_bidir / unicast_bidir_n1 が固定ポートの場合に、共有を指定せずに独占して bind することの確認
TEST(apiOpenPathsUdpTest, unicast_fixed_port_binds_exclusively)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int opens = 0;
    // [サブ手順参照 名前=apiOpenPathsUdpTest.PrepareNumberedSockets]
    prepare_numbered_sockets(mock_cplat, mock_porter, opens);
    potr_context ctx = {};

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_set_reuse_address() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - cplat_socket_bind() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_bind(_, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 独占の bind が、unicast 送信者のソケット 1 と 192.0.2.1:40000 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat,
                cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(1), IsEndpoint("192.0.2.1", 40000), _))
        .Times(1);
    // [Pre-Assert確認_正常系] - 独占の bind が、unicast 受信者のソケット 2 と 192.0.2.2:5000 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat,
                cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(2), IsEndpoint("192.0.2.2", 5000), _))
        .Times(1);
    // [Pre-Assert確認_正常系] - 独占の bind が、unicast_bidir 送信者のソケット 3 と 0.0.0.0:40001 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat,
                cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(3), IsEndpoint("0.0.0.0", 40001), _))
        .Times(1);
    // [Pre-Assert確認_正常系] - 独占の bind が、unicast_bidir 受信者のソケット 4 と 0.0.0.0:5001 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat,
                cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(4), IsEndpoint("0.0.0.0", 5001), _))
        .Times(1);
    // [Pre-Assert確認_正常系] - 独占の bind が、unicast_bidir_n1 のソケット 5 と 0.0.0.0:5002 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat,
                cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(5), IsEndpoint("0.0.0.0", 5002), _))
        .Times(1);

    // Act
    ctx.service.src_port = 40000;
    ctx.service.dst_port = 5000;
    set_text(ctx.service.src_addr[0], "192.0.2.1");
    set_text(ctx.service.dst_addr[0], "192.0.2.2");
    // [手順] - 固定ポートで unicast の送信者と受信者を開く。
    int ret_unicast_sender = api_open_paths_unicast(&ctx, POTR_ROLE_SENDER);
    ctx.n_path = 0;
    int ret_unicast_receiver = api_open_paths_unicast(&ctx, POTR_ROLE_RECEIVER);

    ctx = {};
    ctx.service.src_port = 40001;
    ctx.service.dst_port = 5001;
    set_text(ctx.service.dst_addr[0], "192.0.2.2");
    // [手順] - 固定ポートで unicast_bidir の送信者と受信者を開く。
    int ret_bidir_sender = api_open_paths_unicast_bidir(&ctx, POTR_ROLE_SENDER);
    ctx = {};
    ctx.service.dst_port = 5001;
    int ret_bidir_receiver = api_open_paths_unicast_bidir(&ctx, POTR_ROLE_RECEIVER);

    ctx = {};
    ctx.service.dst_port = 5002;
    int ret_n1 = api_open_paths_unicast_bidir_n1(&ctx); // [手順] - 固定ポートで unicast_bidir_n1 サーバーを開く。

    // Assert
    EXPECT_EQ(POTR_OK, ret_unicast_sender);   // [確認_正常系] - ret_unicast_sender が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret_unicast_receiver); // [確認_正常系] - ret_unicast_receiver が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret_bidir_sender);     // [確認_正常系] - ret_bidir_sender が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret_bidir_receiver);   // [確認_正常系] - ret_bidir_receiver が POTR_OK であること。
    EXPECT_EQ(POTR_OK, ret_n1);               // [確認_正常系] - ret_n1 が POTR_OK であること。
}

// multicast / broadcast の送信者は、経路ごとの src_addr へ独占して bind し、受信者は共有を指定して 0.0.0.0 へ bind することの確認
TEST(apiOpenPathsUdpTest, multicast_and_broadcast_sender_is_exclusive_and_receiver_is_shared)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int opens = 0;
    // [サブ手順参照 名前=apiOpenPathsUdpTest.PrepareNumberedSockets]
    prepare_numbered_sockets(mock_cplat, mock_porter, opens);
    // [状態] - 2 経路の multicast と broadcast のサービスを用意する。
    potr_context ctx = {};
    ctx.service.dst_port = 6000;
    set_text(ctx.service.src_addr[0], "192.0.2.1");
    set_text(ctx.service.src_addr[1], "198.51.100.1");
    set_text(ctx.service.multicast_group, "239.0.0.1");

    // Pre-Assert
    for (int first : {1, 5})
    {
        // [Pre-Assert確認_正常系] - 独占の bind が、src_port=0 の送信者の経路 0 のソケットと 192.0.2.1:0 を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_cplat,
                    cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(first), IsEndpoint("192.0.2.1", 0), _))
            .Times(1);
        // [Pre-Assert確認_正常系] - 独占の bind が、src_port=0 の送信者の経路 1 のソケットと 198.51.100.1:0 を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(first + 1),
                                                                IsEndpoint("198.51.100.1", 0), _))
            .Times(1);
        // [Pre-Assert確認_正常系] - 独占の bind が、固定 src_port の送信者の経路 0 のソケットと 192.0.2.1:40010 を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(first + 2),
                                                                IsEndpoint("192.0.2.1", 40010), _))
            .Times(1);
        // [Pre-Assert確認_正常系] - 独占の bind が、固定 src_port の送信者の経路 1 のソケットと 198.51.100.1:40010 を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(first + 3),
                                                                IsEndpoint("198.51.100.1", 40010), _))
            .Times(1);
    }
    // [Pre-Assert確認_正常系] - 送信者のソケット 1 から 8 を指定した cplat_socket_set_reuse_address() の呼び出しがないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_set_reuse_address(Le(static_cast<cplat_socket>(8)), _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 受信者の 4 つのソケットと 1 を指定した cplat_socket_set_reuse_address() が 4 回呼び出されること。
    // [Pre-Assert手順] - cplat_socket_set_reuse_address() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_set_reuse_address(Gt(static_cast<cplat_socket>(8)), 1, _))
        .Times(4)
        .WillRepeatedly(Return(CPLAT_OK));
    // [Pre-Assert確認_正常系] - 受信者の 4 つのソケットと 0.0.0.0:6000 を指定した cplat_socket_bind() が 4 回呼び出されること。
    // [Pre-Assert手順] - cplat_socket_bind() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_bind(Gt(static_cast<cplat_socket>(8)), IsEndpoint("0.0.0.0", 6000), _))
        .Times(4)
        .WillRepeatedly(Return(CPLAT_OK));

    // Act
    std::vector<int> results;
    // [手順] - multicast の送信者を、src_port=0 と固定の src_port で開く。
    results.push_back(api_open_paths_multicast(&ctx, POTR_ROLE_SENDER));
    ctx.n_path = 0;
    ctx.service.src_port = 40010;
    results.push_back(api_open_paths_multicast(&ctx, POTR_ROLE_SENDER));
    ctx.n_path = 0;
    // [手順] - broadcast の送信者を、src_port=0 と固定の src_port で開く。
    ctx.service.src_port = 0;
    results.push_back(api_open_paths_broadcast(&ctx, POTR_ROLE_SENDER));
    ctx.n_path = 0;
    ctx.service.src_port = 40010;
    results.push_back(api_open_paths_broadcast(&ctx, POTR_ROLE_SENDER));
    ctx.n_path = 0;
    // [手順] - multicast と broadcast の受信者を開く。
    results.push_back(api_open_paths_multicast(&ctx, POTR_ROLE_RECEIVER));
    ctx.n_path = 0;
    results.push_back(api_open_paths_broadcast(&ctx, POTR_ROLE_RECEIVER));

    // Assert
    EXPECT_THAT(results, Each(POTR_OK)); // [確認_正常系] - results の 6 つの値がすべて POTR_OK であること。
}

/** 使用中のポートを開く種別です。 */
struct port_in_use_case
{
    const char *name;
    potr_type type;
    int padding;
};

void PrintTo(const port_in_use_case &value, std::ostream *output);
void PrintTo(const port_in_use_case &value, std::ostream *output)
{
    *output << "name: " << value.name;
}

class apiOpenPathsUdpInUseTest : public TestWithParam<port_in_use_case>
{
};

// 2 つ目の経路のポートが使用中の場合に、開いた経路をすべて閉じて POTR_ERR_IO を返し、アドレスとポートを記録することの確認
TEST_P(apiOpenPathsUdpInUseTest, closes_all_paths_and_records_endpoint)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int opens = 0;
    // [サブ手順参照 名前=apiOpenPathsUdpTest.PrepareNumberedSockets]
    prepare_numbered_sockets(mock_cplat, mock_porter, opens);
    const port_in_use_case &param = GetParam();
    uint32_t local_addrs[2] = {};
    potr_internal_group_member self = {};
    self.member_id = 1U;
    self.path_present[0] = 1U;
    self.path_present[1] = 1U;
    // [状態確認] - "192.0.2.1" を指定した parse_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, parse_address("192.0.2.1", &local_addrs[0]));
    // [状態確認] - "198.51.100.1" を指定した parse_address() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, parse_address("198.51.100.1", &local_addrs[1]));
    // [状態確認] - "192.0.2.1" を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_ipv4_range_parse("192.0.2.1", &self.path_range[0]));
    // [状態確認] - "198.51.100.1" を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_ipv4_range_parse("198.51.100.1", &self.path_range[1]));
    // [状態] - cplat_net_local_ipv4_addresses() から、自局の 2 つのアドレスを返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _))
        .WillByDefault(
            [&local_addrs](uint32_t *addrs, size_t capacity, size_t *count)
            {
                *count = 2U;
                if (addrs != nullptr)
                {
                    std::copy_n(local_addrs, (std::min)(capacity, static_cast<size_t>(2U)), addrs);
                }
                return CPLAT_OK;
            });
    potr_context ctx = {};
    // [状態] - 自局の 192.0.2.1:5000 と 198.51.100.1:5000 を使う、2 経路のサービスを用意する。
    std::fill(std::begin(ctx.sock), std::end(ctx.sock), CPLAT_INVALID_SOCKET);
    ctx.service.service_id = 1001;
    ctx.service.type = param.type;
    ctx.service.dst_port = 5000;
    ctx.service.port = 5000;
    set_text(ctx.service.src_addr[0], "192.0.2.10");
    set_text(ctx.service.src_addr[1], "198.51.100.10");
    set_text(ctx.service.dst_addr[0], "192.0.2.1");
    set_text(ctx.service.dst_addr[1], "198.51.100.1");
    ctx.self_member_id = 1U;
    ctx.group_members = &self;
    ctx.group_member_count = 1U;

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 独占の bind が、ソケット 1 と 192.0.2.1:5000 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - 1 つ目の経路の bind から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat,
                cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(1), IsEndpoint("192.0.2.1", 5000), _))
        .WillOnce(Return(CPLAT_OK));
    // [Pre-Assert確認_異常系] - 独占の bind が、ソケット 2 と 198.51.100.1:5000 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - 2 つ目の経路の bind から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat,
                cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(2), IsEndpoint("198.51.100.1", 5000), _))
        .WillOnce(Return(CPLAT_ERR_UNKNOWN));
    // [Pre-Assert確認_異常系] - cplat_socket_close() がソケット 1 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(1))).Times(1);
    // [Pre-Assert確認_異常系] - cplat_socket_close() がソケット 2 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(2))).Times(1);
    // [Pre-Assert確認_異常系] - サービス ID、アドレス、ポートを含む bind の失敗が、ERROR で 1 回記録されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_socket_failure_at(
                                 _, _, CPLAT_TRACE_LEVEL_ERROR, NotNull(),
                                 StrEq("bind failed (service_id=1001 addr=198.51.100.1 port=5000)")))
        .Times(1);

    // Act
    // [手順] - 受信者、または GROUP の参加者として経路を開く。
    const int actual_ret = param.type == POTR_TYPE_UNICAST_RAW_GROUP ? api_open_paths_unicast_raw_group(&ctx)
                                                                     : api_open_paths_unicast(&ctx, POTR_ROLE_RECEIVER);

    // Assert
    EXPECT_EQ(POTR_ERR_IO, actual_ret);           // [確認_異常系] - 経路を開く関数の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.sock[0]); // [確認_異常系] - ctx.sock[0] が CPLAT_INVALID_SOCKET であること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.sock[1]); // [確認_異常系] - ctx.sock[1] が CPLAT_INVALID_SOCKET であること。
}

INSTANTIATE_TEST_SUITE_P(Types, apiOpenPathsUdpInUseTest,
                         Values(port_in_use_case{"unicast", POTR_TYPE_UNICAST, 0},
                                port_in_use_case{"unicast_raw", POTR_TYPE_UNICAST_RAW, 0},
                                port_in_use_case{"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP, 0}),
                         [](const TestParamInfo<port_in_use_case> &param_info)
                         { return std::string(param_info.param.name); });

// 片方向の受信者で共有を指定できない場合に、bind せずにソケットを閉じ、POTR_ERR_IO を返すことの確認
TEST(apiOpenPathsUdpTest, multicast_and_broadcast_receiver_fails_when_sharing_is_unavailable)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int opens = 0;
    // [サブ手順参照 名前=apiOpenPathsUdpTest.PrepareNumberedSockets]
    prepare_numbered_sockets(mock_cplat, mock_porter, opens);
    // [状態] - サービス ID が 2001 でポートが 6001 の、multicast と broadcast のサービスを用意する。
    potr_context ctx = {};
    ctx.service.service_id = 2001;
    ctx.service.dst_port = 6001;
    set_text(ctx.service.src_addr[0], "192.0.2.1");
    set_text(ctx.service.multicast_group, "239.0.0.1");

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_socket_set_reuse_address() が 1 を指定して 2 回呼び出されること。
    // [Pre-Assert手順] - cplat_socket_set_reuse_address() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_set_reuse_address(_, 1, _)).Times(2).WillRepeatedly(Return(CPLAT_ERR_UNKNOWN));
    EXPECT_CALL(mock_cplat, cplat_socket_bind(_, _, _))
        .Times(0); // [Pre-Assert確認_異常系] - cplat_socket_bind() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(1)))
        .Times(1); // [Pre-Assert確認_異常系] - cplat_socket_close() がソケット 1 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(2)))
        .Times(1); // [Pre-Assert確認_異常系] - cplat_socket_close() がソケット 2 を指定して 1 回呼び出されること。
    // [Pre-Assert確認_異常系] - サービス ID、アドレス、ポートを含む共有の指定の失敗が、ERROR で 2 回記録されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_socket_failure_at(
                                 _, _, CPLAT_TRACE_LEVEL_ERROR, NotNull(),
                                 StrEq("set_reuse_address failed (service_id=2001 addr=0.0.0.0 port=6001)")))
        .Times(2);

    // Act
    int ret_multicast = api_open_paths_multicast(&ctx, POTR_ROLE_RECEIVER); // [手順] - multicast の受信者を開く。
    ctx.n_path = 0;
    int ret_broadcast = api_open_paths_broadcast(&ctx, POTR_ROLE_RECEIVER); // [手順] - broadcast の受信者を開く。

    // Assert
    // [確認_異常系] - api_open_paths_multicast() の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, ret_multicast);
    // [確認_異常系] - api_open_paths_broadcast() の戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, ret_broadcast);
}

// multicast と multicast_raw の送信役で、1・255・構造体 0 (実効 1) の TTL が watch_attach より前に全経路へ設定されることの確認
TEST(apiOpenPathsUdpTest, multicast_sender_sets_effective_ttl_before_watch_attach)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42U を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 0xE0000101U;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 0xE0000101U を設定して POTR_OK を返すように既定動作を設定する。
    int opens = 0;
    int watch_tokens[12] = {};
    ON_CALL(mock_cplat, cplat_socket_open(CPLAT_SOCKET_UDP, _, _))
        .WillByDefault(
            [&](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(++opens);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力に呼び出しごとに 1 ずつ増やしたソケット番号を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - cplat_socket_set_multicast_interface() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_multicast_interface(_, _, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - multicast と multicast_raw の 2 経路送信役で ttl = 0、1、255 を検証する。
    const potr_type types[2] = {POTR_TYPE_MULTICAST, POTR_TYPE_MULTICAST_RAW};
    const uint8_t configured_ttls[3] = {0U, 1U, 255U};
    const unsigned int expected_ttls[3] = {1U, 1U, 255U};

    // Pre-Assert
    {
        InSequence seq;
        int sock_id = 0;
        for (int t = 0; t < 2; t++)
        {
            for (int v = 0; v < 3; v++)
            {
                for (int p = 0; p < 2; p++)
                {
                    sock_id++;
                    cplat_socket expected_sock = static_cast<cplat_socket>(sock_id);
                    cplat_socket_watch *watch_ptr = reinterpret_cast<cplat_socket_watch *>(&watch_tokens[sock_id - 1]);
                    // [Pre-Assert確認_正常系 回数=12] - cplat_socket_set_multicast_ttl() が経路のソケットと実効 TTL を指定して 1 回呼び出されること。
                    // [Pre-Assert手順] - cplat_socket_set_multicast_ttl() から CPLAT_OK を返す。
                    EXPECT_CALL(mock_cplat, cplat_socket_set_multicast_ttl(expected_sock, expected_ttls[v], _))
                        .WillOnce(Return(CPLAT_OK));
                    // [Pre-Assert確認_正常系 回数=12] - cplat_socket_watch_attach() が経路のソケットを指定して 1 回呼び出されること。
                    // [Pre-Assert手順] - cplat_socket_watch_attach() から、出力に経路の watch を設定して CPLAT_OK を返す。
                    EXPECT_CALL(mock_cplat, cplat_socket_watch_attach(expected_sock, _, _))
                        .WillOnce(DoAll(SetArgPointee<1>(watch_ptr), Return(CPLAT_OK)));
                }
            }
        }
    }
    // 各経路で実効 TTL が設定された直後に watch_attach が呼ばれること。

    // Act & Assert
    for (int t = 0; t < 2; t++)
    {
        for (int v = 0; v < 3; v++)
        {
            potr_context ctx = {};
            ctx.service.type = types[t];
            ctx.service.dst_port = 6100;
            ctx.service.ttl = configured_ttls[v];
            std::memcpy(ctx.service.src_addr[0], "src1", sizeof("src1"));
            std::memcpy(ctx.service.src_addr[1], "src2", sizeof("src2"));
            std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
            int actual_ret = api_open_paths_multicast(&ctx, POTR_ROLE_SENDER);
            EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 送信役の経路準備が成功すること。
            EXPECT_EQ(2, ctx.n_path);       // [確認_正常系] - 2 経路とも開かれること。
        }
    }
}

// 受信役および multicast 以外の UDP 種別では cplat_socket_set_multicast_ttl() を呼ばないことの確認
TEST(apiOpenPathsUdpTest, multicast_ttl_not_set_for_receiver_or_other_types)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42U を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 0xE0000101U;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 0xE0000101U を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_peer_table_init(_))
        .WillByDefault(
            Return(POTR_OK)); // [状態] - potr_internal_peer_table_init() から POTR_OK を返すように既定動作を設定する。
    int opens = 0;
    int watch_token = 0;
    ON_CALL(mock_cplat, cplat_socket_open(CPLAT_SOCKET_UDP, _, _))
        .WillByDefault(
            [&](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(++opens);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力に呼び出しごとに 1 ずつ増やしたソケット番号を設定して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - cplat_socket_set_reuse_address() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_reuse_address(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _)).WillByDefault(Return(CPLAT_OK));
    ON_CALL(mock_cplat, cplat_socket_bind(_, _, _))
        .WillByDefault(Return(CPLAT_OK)); // [状態] - cplat_socket_bind() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_broadcast(_, _, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_socket_set_broadcast() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_attach(_, _, _))
        .WillByDefault(
            [&](cplat_socket, cplat_socket_watch **watch_out, cplat_error *)
            {
                *watch_out = reinterpret_cast<cplat_socket_watch *>(&watch_token);
                return CPLAT_OK;
            }); // [状態] - 受信役および unicast / broadcast / unicast_bidir / unicast_bidir_n1 を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_set_multicast_ttl() が一度も呼ばれないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_set_multicast_ttl(_, _, _)).Times(0);

    // Act
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.service.dst_port = 6000;
    ctx.service.ttl = 16U;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    int ret_mcast_recv = api_open_paths_multicast(&ctx, POTR_ROLE_RECEIVER);

    ctx = {};
    ctx.service.type = POTR_TYPE_MULTICAST_RAW;
    ctx.service.dst_port = 6001;
    ctx.service.ttl = 16U;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));
    int ret_mcast_raw_recv = api_open_paths_multicast(&ctx, POTR_ROLE_RECEIVER);

    ctx = {};
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.service.dst_port = 6002;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    std::memcpy(ctx.service.dst_addr[0], "dst", sizeof("dst"));
    int ret_unicast = api_open_paths_unicast(&ctx, POTR_ROLE_SENDER);

    ctx = {};
    ctx.service.type = POTR_TYPE_BROADCAST;
    ctx.service.dst_port = 6003;
    std::memcpy(ctx.service.src_addr[0], "src", sizeof("src"));
    int ret_broadcast = api_open_paths_broadcast(&ctx, POTR_ROLE_SENDER);

    ctx = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.service.dst_port = 6004;
    std::memcpy(ctx.service.dst_addr[0], "dst", sizeof("dst"));
    int ret_bidir = api_open_paths_unicast_bidir(&ctx, POTR_ROLE_SENDER);

    ctx = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.service.dst_port = 6005;
    int ret_n1 = api_open_paths_unicast_bidir_n1(&ctx);

    // Assert
    EXPECT_EQ(POTR_OK, ret_mcast_recv);     // [確認_正常系] - multicast 受信役が成功すること。
    EXPECT_EQ(POTR_OK, ret_mcast_raw_recv); // [確認_正常系] - multicast_raw 受信役が成功すること。
    EXPECT_EQ(POTR_OK, ret_unicast);        // [確認_正常系] - unicast 送信役が成功すること。
    EXPECT_EQ(POTR_OK, ret_broadcast);      // [確認_正常系] - broadcast 送信役が成功すること。
    EXPECT_EQ(POTR_OK, ret_bidir);          // [確認_正常系] - unicast_bidir 送信役が成功すること。
    EXPECT_EQ(POTR_OK, ret_n1);             // [確認_正常系] - unicast_bidir_n1 が成功すること。
}

// 2 本目の経路で TTL 設定に失敗した場合に、1 本目を含めた全 watch とソケットを回収して POTR_ERR_IO を返すことの確認
TEST(apiOpenPathsUdpTest, multicast_second_path_ttl_failure_rolls_back_all_paths)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_porter, api_paths_resolve_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 42U;
                return POTR_OK;
            }); // [状態] - api_paths_resolve_ipv4() から、出力に 42U を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, api_paths_parse_ipv4(_, _))
        .WillByDefault(
            [](const char *, uint32_t *out)
            {
                *out = 0xE0000101U;
                return POTR_OK;
            }); // [状態] - api_paths_parse_ipv4() から、出力に 0xE0000101U を設定して POTR_OK を返すように既定動作を設定する。
    int opens = 0;
    int watch_token1 = 0;
    cplat_socket_watch *watch1 = reinterpret_cast<cplat_socket_watch *>(&watch_token1);
    ON_CALL(mock_cplat, cplat_socket_open(CPLAT_SOCKET_UDP, _, _))
        .WillByDefault(
            [&](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(++opens);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_open() から、出力に呼び出しごとに 1 ずつ増やしたソケット番号を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_join_multicast_group(_, _, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_join_multicast_group() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_multicast_interface(_, _, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_set_multicast_interface() から CPLAT_OK を返すように既定動作を設定する。

    // [状態] - 2 経路の multicast 送信役で 2 本目の TTL 設定を失敗させる。
    potr_context ctx = {};
    ctx.service.service_id = 777;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.service.dst_port = 6200;
    ctx.service.ttl = 8U;
    std::memcpy(ctx.service.src_addr[0], "src1", sizeof("src1"));
    std::memcpy(ctx.service.src_addr[1], "src2", sizeof("src2"));
    std::memcpy(ctx.service.multicast_group, "239.1.2.3", sizeof("239.1.2.3"));

    // Pre-Assert
    {
        InSequence seq;
        // [Pre-Assert確認_異常系] - cplat_socket_set_multicast_ttl() が 1 と 8 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_set_multicast_ttl() から CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_set_multicast_ttl(static_cast<cplat_socket>(1), 8U, _))
            .WillOnce(Return(CPLAT_OK));
        // [Pre-Assert確認_異常系] - cplat_socket_watch_attach() が 1 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_watch_attach() から、出力に watch1 を設定して CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_attach(static_cast<cplat_socket>(1), _, _))
            .WillOnce(DoAll(SetArgPointee<1>(watch1), Return(CPLAT_OK)));
        // [Pre-Assert確認_異常系] - cplat_socket_set_multicast_ttl() が 2 と 8 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_set_multicast_ttl() から CPLAT_ERR_UNKNOWN を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_set_multicast_ttl(static_cast<cplat_socket>(2), 8U, _))
            .WillOnce(Return(CPLAT_ERR_UNKNOWN));
        // [Pre-Assert確認_異常系] - cplat_socket_close() が 2 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_close() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(2))).WillOnce(Return());
        // [Pre-Assert確認_異常系] - cplat_socket_watch_detach() が watch1 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_watch_detach() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_detach(watch1)).WillOnce(Return());
        // [Pre-Assert確認_異常系] - cplat_socket_close() が 1 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_close() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(1))).WillOnce(Return());
    }
    // 2 本目の失敗後に 2 本目を閉じ、1 本目の watch 解除とソケット閉鎖を行うこと。

    // Act
    int actual_ret = api_open_paths_multicast(&ctx, POTR_ROLE_SENDER); // [手順] - 2 経路の multicast 送信役を開く。

    // Assert
    EXPECT_EQ(POTR_ERR_IO, actual_ret);           // [確認_異常系] - 戻り値が POTR_ERR_IO であること。
    EXPECT_EQ(0, ctx.n_path);                     // [確認_異常系] - 開いた経路が残らないこと。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.sock[0]); // [確認_異常系] - 1 本目のソケットが無効値であること。
    EXPECT_EQ(nullptr, ctx.udp_watch[0]);         // [確認_異常系] - 1 本目の watch が NULL であること。
}

// GROUP で、サービスを開いた後に自局のアドレスが現れたら、開けていない経路を開くことの確認
TEST(apiOpenPathsUdpTest, group_retry_binds_after_address_appears)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    setup_default_udp_watch_and_ttl(mock_cplat);
    std::vector<uint32_t> local_addrs = {cplat_hton32(0xC0000201U)}; // [状態] - 自局のアドレスを 192.0.2.1 だけにする。
    // [状態] - cplat_net_local_ipv4_addresses() から、local_addrs の内容を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _))
        .WillByDefault(
            [&](uint32_t *addrs, size_t capacity, size_t *count)
            {
                *count = local_addrs.size();
                if (addrs != nullptr)
                {
                    std::copy_n(local_addrs.begin(), (std::min)(capacity, local_addrs.size()), addrs);
                }
                return CPLAT_OK;
            });
    // [状態] - cplat_socket_open() から、出力にソケット番号 9 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [](cplat_socket_kind, cplat_socket *out, cplat_error *)
            {
                *out = static_cast<cplat_socket>(9);
                return CPLAT_OK;
            });
    potr_internal_group_member self = {};
    self.member_id = 1U;
    self.path_present[0] = 1U;
    self.path_present[1] = 1U;
    // [状態確認] - "192.0.2.1" を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_ipv4_range_parse("192.0.2.1", &self.path_range[0]));
    // [状態確認] - "192.0.2.2" を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_ipv4_range_parse("192.0.2.2", &self.path_range[1]));
    // [状態] - 経路 0 (192.0.2.1) は開いていて、経路 1 (192.0.2.2) は開けていない、試行の間隔が 3 秒のサービスを用意する。
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    ctx.service.port = 5000U;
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

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_bind_udp_exclusive() がソケット番号 9 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(9), _, _))
        .WillOnce(Return(CPLAT_OK));

    // Act
    int absent_ret = api_group_retry_unbound_paths(&ctx, cplat_monotonic_time{10, 0}); // [手順] - 10 秒に試行する。
    cplat_socket absent_sock = ctx.sock[1];
    int absent_pending = ctx.group_bind_retry_pending;
    local_addrs.push_back(cplat_hton32(0xC0000202U)); // [手順] - 自局のアドレスに 192.0.2.2 を加える。
    // [手順] - 次の時刻より前の 12 秒に呼ぶ。
    int early_ret = api_group_retry_unbound_paths(&ctx, cplat_monotonic_time{12, 0});
    // [手順] - 次の時刻の 13 秒に試行する。
    int bound_ret = api_group_retry_unbound_paths(&ctx, cplat_monotonic_time{13, 0});

    // Assert
    EXPECT_EQ(0, absent_ret); // [確認_正常系] - アドレスがない間の戻り値が 0 であること。
    // [確認_正常系] - アドレスがない間の ctx.sock[1] が CPLAT_INVALID_SOCKET であること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, absent_sock);
    EXPECT_EQ(1, absent_pending); // [確認_正常系] - アドレスがない間は、開けていない経路が残る 1 であること。
    EXPECT_EQ(0, early_ret);      // [確認_正常系] - 次の時刻より前の戻り値が 0 であること。
    EXPECT_EQ(1, bound_ret);      // [確認_正常系] - アドレスが現れた後の戻り値が 1 であること。
    EXPECT_EQ(static_cast<cplat_socket>(9), ctx.sock[1]); // [確認_正常系] - ctx.sock[1] がソケット番号 9 であること。
    // [確認_正常系] - ctx.group_local_addr[1] が 192.0.2.2 であること。
    EXPECT_EQ(cplat_hton32(0xC0000202U), ctx.group_local_addr[1]);
    EXPECT_EQ(0, ctx.group_bind_retry_pending); // [確認_正常系] - 開けていない経路がない 0 であること。
}

// AC-04: GROUP で、自局にアドレスがない経路を診断出力の警告に残し、残りの経路で開くことの確認
TEST(apiOpenPathsUdpTest, group_open_warns_absent_paths_and_uses_remaining_path)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    setup_default_udp_watch_and_ttl(mock_cplat);
    // [状態] - cplat_net_local_ipv4_addresses() から、192.0.2.1 だけを返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _))
        .WillByDefault(
            [](uint32_t *addrs, size_t capacity, size_t *count)
            {
                *count = 1U;
                if (addrs != nullptr && capacity > 0U)
                {
                    addrs[0] = cplat_hton32(0xC0000201U);
                }
                return CPLAT_OK;
            });
    // [状態] - cplat_socket_open() から、出力にソケット番号 9 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(static_cast<cplat_socket>(9)), Return(CPLAT_OK)));
    // [状態] - cplat_socket_watch_detach() が、何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_detach(_)).WillByDefault(Return());
    // [状態] - cplat_socket_close() が、何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_close(_)).WillByDefault(Return());
    const char *const roster[4] = {"192.0.2.1", "198.51.100.0/24", "192.0.2.3", "203.0.113.0/24"};
    potr_internal_group_member self = {};
    self.member_id = 1U;
    potr_context ctx = {};
    for (size_t i = 0U; i < 4U; i++)
    {
        self.path_present[i] = 1U;
        // [状態確認] - roster[i] を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_ipv4_range_parse(roster[i], &self.path_range[i]));
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
    }
    ctx.service.service_id = 1001;
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    ctx.service.port = 5000U;
    ctx.self_member_id = 1U;
    ctx.group_members = &self;
    ctx.group_member_count = 1U;
    ctx.group_has_bind_addr[1] = 1U;
    ctx.group_bind_addr[1] = cplat_hton32(0xC633640AU);
    ctx.health_interval.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_interval.value = cplat_timespan{3, 0};
    // [状態] - 4 経路のうち、経路 0 だけが自局にあるサービスを用意する。経路 1 は bind するアドレス 198.51.100.10 を渡し、経路 2 は固定のアドレス、経路 3 は範囲で、どちらも bind するアドレスを渡さない。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_bind_udp_exclusive() がソケット番号 9 を指定して 1 回だけ呼び出されること。
    // [Pre-Assert手順] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(9), _, _))
        .WillOnce(Return(CPLAT_OK));
    // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    // [Pre-Assert確認_正常系] - 経路 1 の渡したアドレスが自局にないことが、WARNING で 1 回記録されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                                   HasSubstr("service_id=1001 member_id=1 path=1 addr=198.51.100.10"
                                                             " not assigned locally, will retry")))
        .Times(1);
    // [Pre-Assert確認_正常系] - 経路 2 の固定のアドレスが自局にないことが、WARNING で 1 回記録されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                                   HasSubstr("service_id=1001 member_id=1 path=2 no local address"
                                                             " matches roster, will retry")))
        .Times(1);
    // [Pre-Assert確認_正常系] - 経路 3 の範囲に入るアドレスが自局にないことが、WARNING で 1 回記録されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                                   HasSubstr("service_id=1001 member_id=1 path=3 no local address"
                                                             " matches roster, will retry")))
        .Times(1);

    // Act
    int actual_ret = api_open_paths_unicast_raw_group(&ctx); // [手順] - 4 経路の GROUP を開く。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 残りの経路で開き、戻り値が POTR_OK であること。
    EXPECT_EQ(static_cast<cplat_socket>(9), ctx.sock[0]); // [確認_正常系] - ctx.sock[0] がソケット番号 9 であること。
    // [確認_正常系] - ctx.group_local_addr[0] が 192.0.2.1 であること。
    EXPECT_EQ(cplat_hton32(0xC0000201U), ctx.group_local_addr[0]);
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.sock[1]); // [確認_正常系] - 経路 1 を開いていないこと。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.sock[2]); // [確認_正常系] - 経路 2 を開いていないこと。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.sock[3]); // [確認_正常系] - 経路 3 を開いていないこと。
    EXPECT_EQ(1, ctx.group_bind_retry_pending);   // [確認_正常系] - 開けていない経路が残る 1 であること。
}

// AC-04: GROUP で、サービスを開いた後の試行で候補のアドレスが 2 つ以上ある間は、診断出力に残して経路を開かないことの確認
TEST(apiOpenPathsUdpTest, group_retry_logs_and_waits_while_multiple_addresses_match)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    setup_default_udp_watch_and_ttl(mock_cplat);
    // [状態] - 自局のアドレスを 192.0.2.2 と 192.0.2.3 にする。
    std::vector<uint32_t> local_addrs = {cplat_hton32(0xC0000202U), cplat_hton32(0xC0000203U)};
    // [状態] - cplat_net_local_ipv4_addresses() から、local_addrs の内容を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _))
        .WillByDefault(
            [&](uint32_t *addrs, size_t capacity, size_t *count)
            {
                *count = local_addrs.size();
                if (addrs != nullptr)
                {
                    std::copy_n(local_addrs.begin(), (std::min)(capacity, local_addrs.size()), addrs);
                }
                return CPLAT_OK;
            });
    // [状態] - cplat_socket_open() から、出力にソケット番号 9 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(static_cast<cplat_socket>(9)), Return(CPLAT_OK)));
    potr_internal_group_member self = {};
    self.member_id = 1U;
    self.path_present[0] = 1U;
    self.path_present[1] = 1U;
    // [状態確認] - "198.51.100.1" を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_ipv4_range_parse("198.51.100.1", &self.path_range[0]));
    // [状態確認] - "192.0.2.0/24" を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_ipv4_range_parse("192.0.2.0/24", &self.path_range[1]));
    // [状態] - 経路 0 は開いていて、経路 1 (192.0.2.0/24) は開けていない、試行の間隔が 3 秒のサービスを用意する。
    potr_context ctx = {};
    ctx.service.service_id = 1001;
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    ctx.service.port = 5000U;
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

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_socket_bind_udp_exclusive() がソケット番号 9 を指定して 1 回だけ呼び出されること。
    // [Pre-Assert手順] - cplat_socket_bind_udp_exclusive() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(static_cast<cplat_socket>(9), _, _))
        .WillOnce(Return(CPLAT_OK));
    // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    // [Pre-Assert確認_異常系] - 経路 1 の候補のアドレスが 2 つあることが、ERROR で 1 回記録されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, nullptr,
                                                   HasSubstr("service_id=1001 member_id=1 path=1 multiple local"
                                                             " addresses (2) match range")))
        .Times(1);

    // Act
    // [手順] - 候補のアドレスが 2 つある 10 秒に試行する。
    int multiple_ret = api_group_retry_unbound_paths(&ctx, cplat_monotonic_time{10, 0});
    cplat_socket multiple_sock = ctx.sock[1];
    int multiple_pending = ctx.group_bind_retry_pending;
    local_addrs.pop_back(); // [手順] - 自局のアドレスから 192.0.2.3 を外す。
    // [手順] - 候補のアドレスが 1 つになった 13 秒に試行する。
    int single_ret = api_group_retry_unbound_paths(&ctx, cplat_monotonic_time{13, 0});

    // Assert
    EXPECT_EQ(0, multiple_ret); // [確認_異常系] - 候補が 2 つある間の戻り値が 0 であること。
    // [確認_異常系] - 候補が 2 つある間の ctx.sock[1] が CPLAT_INVALID_SOCKET であること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, multiple_sock);
    EXPECT_EQ(1, multiple_pending); // [確認_異常系] - 候補が 2 つある間は、開けていない経路が残る 1 であること。
    EXPECT_EQ(1, single_ret);       // [確認_正常系] - 候補が 1 つになった後の戻り値が 1 であること。
    EXPECT_EQ(static_cast<cplat_socket>(9), ctx.sock[1]); // [確認_正常系] - ctx.sock[1] がソケット番号 9 であること。
    // [確認_正常系] - ctx.group_local_addr[1] が 192.0.2.2 であること。
    EXPECT_EQ(cplat_hton32(0xC0000202U), ctx.group_local_addr[1]);
}

// GROUP で、サービスを開いた後の試行でポートが使用中の間は記録して試し続け、空いたら経路を使い始めることの確認
TEST(apiOpenPathsUdpTest, group_retry_continues_while_port_is_in_use)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int opens = 0;
    // [サブ手順参照 名前=apiOpenPathsUdpTest.PrepareNumberedSockets]
    prepare_numbered_sockets(mock_cplat, mock_porter, opens);
    // [状態] - cplat_net_local_ipv4_addresses() から、192.0.2.2 だけを返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_net_local_ipv4_addresses(_, _, _))
        .WillByDefault(
            [](uint32_t *addrs, size_t capacity, size_t *count)
            {
                *count = 1U;
                if (addrs != nullptr && capacity > 0U)
                {
                    addrs[0] = cplat_hton32(0xC0000202U);
                }
                return CPLAT_OK;
            });
    potr_internal_group_member self = {};
    self.member_id = 1U;
    self.path_present[0] = 1U;
    self.path_present[1] = 1U;
    // [状態確認] - "192.0.2.2" を指定した potr_internal_ipv4_range_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_ipv4_range_parse("192.0.2.2", &self.path_range[1]));
    // [状態] - 経路 0 は開いていて、経路 1 (192.0.2.2) は開けていない、試行の間隔が 3 秒のサービスを用意する。
    potr_context ctx = {};
    ctx.service.service_id = 1001;
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    ctx.service.port = 5000U;
    ctx.self_member_id = 1U;
    ctx.group_members = &self;
    ctx.group_member_count = 1U;
    ctx.group_path_enabled[0] = 1U;
    ctx.group_path_enabled[1] = 1U;
    ctx.n_path = 2;
    ctx.sock[0] = static_cast<cplat_socket>(80);
    ctx.sock[1] = CPLAT_INVALID_SOCKET;
    ctx.group_bind_retry_pending = 1;
    ctx.health_interval.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_interval.value = cplat_timespan{3, 0};
    ctx.group_next_bind_retry_at = cplat_monotonic_time{10, 0};

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 独占の bind が、192.0.2.2:5000 を指定して 3 回呼び出されること。
    // [Pre-Assert手順] - 1 回目と 2 回目は CPLAT_ERR_UNKNOWN、3 回目は CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_bind_udp_exclusive(_, IsEndpoint("192.0.2.2", 5000), _))
        .WillOnce(Return(CPLAT_ERR_UNKNOWN))
        .WillOnce(Return(CPLAT_ERR_UNKNOWN))
        .WillOnce(Return(CPLAT_OK));
    // [Pre-Assert確認_異常系] - bind の失敗が、試行のたびに ERROR で計 2 回記録されること。
    EXPECT_CALL(mock_porter,
                potr_internal_trace_socket_failure_at(_, _, CPLAT_TRACE_LEVEL_ERROR, NotNull(),
                                                      StrEq("bind failed (service_id=1001 addr=192.0.2.2 port=5000)")))
        .Times(2);

    // Act
    // [手順] - ポートが使用中の 10 秒と 13 秒に試行する。
    int first_ret = api_group_retry_unbound_paths(&ctx, cplat_monotonic_time{10, 0});
    int second_ret = api_group_retry_unbound_paths(&ctx, cplat_monotonic_time{13, 0});
    cplat_socket used_sock = ctx.sock[1];
    int used_pending = ctx.group_bind_retry_pending;
    // [手順] - ポートが空いた 16 秒に試行する。
    int bound_ret = api_group_retry_unbound_paths(&ctx, cplat_monotonic_time{16, 0});

    // Assert
    EXPECT_EQ(0, first_ret);                    // [確認_異常系] - 使用中の間の 1 回目の戻り値が 0 であること。
    EXPECT_EQ(0, second_ret);                   // [確認_異常系] - 使用中の間の 2 回目の戻り値が 0 であること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, used_sock); // [確認_異常系] - used_sock が CPLAT_INVALID_SOCKET であること。
    // [確認_異常系] - used_pending が 1 であること。(開けていない経路を試し続けることの確認)
    EXPECT_EQ(1, used_pending);
    // [確認_正常系] - ctx.sock[0] が 80 であること。(開いている経路を使い続けることの確認)
    EXPECT_EQ(static_cast<cplat_socket>(80), ctx.sock[0]);
    EXPECT_EQ(1, bound_ret); // [確認_正常系] - 空いた後の api_group_retry_unbound_paths() の戻り値が 1 であること。
    EXPECT_EQ(static_cast<cplat_socket>(3), ctx.sock[1]); // [確認_正常系] - ctx.sock[1] が 3 であること。
    EXPECT_EQ(0, ctx.group_bind_retry_pending); // [確認_正常系] - ctx.group_bind_retry_pending が 0 であること。
}
