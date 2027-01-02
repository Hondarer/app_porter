/**
 *******************************************************************************
 *  @file           threadRecvHealthBacklogTest.cc
 *  @brief          監視の期限を過ぎても、届いているパケットを読み終えるまで切断しないことを検証します (AC-27)。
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

#include <array>
#include <cstdint>
#include <ostream>
#include <string>

using namespace testing;

namespace
{

/** 監視の対象とする UDP の通信種別と、自局の役割の組です。 */
struct BacklogType
{
    const char *name;
    potr_type type;
    potr_role role;
    int is_multi_peer;
    int _pad; /**< 8 バイト境界のパディング。 */
};

void PrintTo(const BacklogType &, std::ostream *);
void PrintTo(const BacklogType &p, std::ostream *os)
{
    *os << p.name;
}

const BacklogType kBacklogTypes[] = {{"unicast", POTR_TYPE_UNICAST, POTR_ROLE_RECEIVER, 0, 0},
                                     {"multicast", POTR_TYPE_MULTICAST, POTR_ROLE_RECEIVER, 0, 0},
                                     {"broadcast", POTR_TYPE_BROADCAST, POTR_ROLE_RECEIVER, 0, 0},
                                     {"unicast_raw", POTR_TYPE_UNICAST_RAW, POTR_ROLE_RECEIVER, 0, 0},
                                     {"multicast_raw", POTR_TYPE_MULTICAST_RAW, POTR_ROLE_RECEIVER, 0, 0},
                                     {"broadcast_raw", POTR_TYPE_BROADCAST_RAW, POTR_ROLE_RECEIVER, 0, 0},
                                     {"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_RECEIVER, 0, 0},
                                     {"unicast_bidir_n1_server", POTR_TYPE_UNICAST_BIDIR_N1, POTR_ROLE_RECEIVER, 1, 0},
                                     {"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP, POTR_ROLE_MEMBER, 1, 0}};

constexpr int64_t kTimeoutMs = 1000;
constexpr size_t kReceiveCapacity = 5000U;

} // namespace

/** 2 経路で接続済みの相手を 1 つ (相手ごとに判定する種別では 2 つ) 持つ局を用意します。 */
class threadRecvHealthBacklogTest : public TestWithParam<BacklogType>
{
  protected:
    // [サブ手順 名前=threadRecvHealthBacklogTest.SetUp]
    void SetUp() override
    {
        now = cplat_monotonic_time{100, 0};
        ctx.service.type = GetParam().type;
        ctx.role = GetParam().role;
        ctx.is_multi_peer = GetParam().is_multi_peer;
        ctx.peers = peers.data();
        ctx.max_peers = static_cast<int>(peers.size());
        ctx.n_path = 2;
        ctx.sock[0] = static_cast<cplat_socket>(5);
        ctx.sock[1] = static_cast<cplat_socket>(6);
        ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;
        ctx.health_timeout.value = cplat_timespan{kTimeoutMs / 1000, 0};
        slot.ctx = &ctx;
        cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);

        for (size_t i = 0U; i < peers.size(); i++)
        {
            peers[i].active = 1;
            peers[i].is_fixed = 1;
            peers[i].peer_id = i + 1U;
            peers[i].dest_addr[0].address = 1U;
            peers[i].dest_addr[1].address = 2U;
            cplat_atomic_store_i32(&peers[i].health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
        }

        // [状態] - 期限が 1 秒で、2 つの経路のソケットを開き、接続済みの局を用意する。

        // [状態] - cplat_monotonic_time_now() から、テストが進める時刻を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(DoAll(SetArgPointee<0>(ByRef(now)), Return(CPLAT_OK)));

        // [状態] - cplat_socket_get_receive_buffer_size() から、5000 バイトを設定して CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_get_receive_buffer_size(_, _, _))
            .WillByDefault(DoAll(SetArgPointee<1>(kReceiveCapacity), Return(CPLAT_OK)));

        // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_lock(_, _)).WillByDefault(Return(CPLAT_OK));

        // [状態] - cplat_local_lock_unlock() から、何もせずに戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());

        // [状態] - thread_recv_set_path_ping_state() から、不通とした経路を数えて 1 を返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _))
            .WillByDefault(
                [this](cplat_atomic_u8 *, uint8_t state)
                {
                    expired_paths += (state == POTR_PING_STATE_ABNORMAL) ? 1 : 0;
                    return 1;
                });

        // [状態] - thread_recv_disconnect_service_all_paths() が、切断の回数を数えるように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_disconnect_service_all_paths(_))
            .WillByDefault([this](potr_context *) { disconnects++; });

        // [状態] - thread_recv_disconnect_peer_all_paths() が、切断の回数と最後の相手を残すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(_, _))
            .WillByDefault(
                [this](potr_context *, potr_internal_peer_context *peer)
                {
                    disconnects++;
                    last_peer = peer->peer_id;
                });

        // [状態] - potr_internal_peer_path_clear() が、経路の宛先と最後の受信の時刻を消すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_peer_path_clear(_, _, _))
            .WillByDefault(
                [](const potr_context *, potr_internal_peer_context *peer, int path)
                {
                    peer->dest_addr[path] = {};
                    potr_internal_optional_monotonic_time_clear(&peer->path_last_recv_at[path]);
                });

        // [状態] - potr_internal_peer_free() が、相手を使用中でない状態にするように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_peer_free(_, _))
            .WillByDefault([](potr_context *, potr_internal_peer_context *peer) { peer->active = 0; });
    }
    // [サブ手順終了]

    /** 指定した相手から、指定した経路で、有効な PING を受けたことにする。1:1 の種別では相手の番号を使わない。 */
    void receivePing(size_t peer, int path)
    {
        if (GetParam().is_multi_peer != 0)
        {
            potr_internal_optional_monotonic_time_set(&peers[peer].path_last_recv_at[path], now);
            potr_internal_optional_monotonic_time_set(&peers[peer].last_recv_at, now);
        }
        else
        {
            potr_internal_optional_monotonic_time_set(&ctx.path_last_recv_at[path], now);
            potr_internal_optional_monotonic_time_set(&ctx.last_recv_at, now);
        }
    }

    /** 受信スレッドの 1 周回分として、時刻を進め、監視の期限を判定する。 */
    void check(int64_t milliseconds)
    {
        now.tv_nsec += milliseconds * 1000000;
        now.tv_sec += now.tv_nsec / 1000000000;
        now.tv_nsec %= 1000000000;

        if (GetParam().is_multi_peer != 0)
        {
            thread_recv_health_check_peers(&ctx);
        }
        else
        {
            thread_recv_health_check_service(&slot);
        }
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    std::array<potr_internal_peer_context, 2> peers = {};
    thread_recv_slot slot = {};
    cplat_monotonic_time now = {};
    int expired_paths = 0;
    int disconnects = 0;
    potr_peer_id last_peer = 0U;
};

INSTANTIATE_TEST_SUITE_P(Types, threadRecvHealthBacklogTest, ValuesIn(kBacklogTypes),
                         [](const TestParamInfo<BacklogType> &p) { return std::string(p.param.name); });

// 期限を過ぎた時点で届いていた分を、2 つの経路とも読み終えた時点で、経路の断と切断を 1 回ずつ通知することの確認
// potr-req: id=POTR-HEALTH-FUNC-018; uuid=0b53c082-2a0f-48f7-94e6-8897ea09e3ef
TEST_P(threadRecvHealthBacklogTest, disconnects_after_reading_arrived_packets)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvHealthBacklogTest.SetUp 回数=PARAM]
    ctx.recv_backlog_read[0] = 700U; // [状態] - 経路 0 のソケットから、すでに 700 バイトを読んだ状態にする。
    receivePing(0U, 0);              // [状態] - 経路 0 だけで PING を受けた状態にする。

    // Pre-Assert

    // Act
    check(kTimeoutMs - 1); // [手順] - 期限の 1 ミリ秒前に、監視の期限を判定する。
    const int awaiting_before = ctx.is_awaiting_health_backlog;
    check(1); // [手順] - 期限の時点で判定する。
    const int awaiting_at = ctx.is_awaiting_health_backlog;
    ctx.recv_backlog_read[0] += kReceiveCapacity - 1U;
    ctx.recv_backlog_read[1] += kReceiveCapacity;
    check(1); // [手順] - 経路 0 に 1 バイトを残して読み、判定する。
    const int disconnects_before = disconnects + expired_paths;
    ctx.recv_backlog_read[0] += 1U;
    ctx.recv_backlog_read[1] -= 1U;
    check(1); // [手順] - 受信したことのない経路 1 だけに 1 バイトを残した状態で、判定する。
    const int disconnects_other_path = disconnects + expired_paths;

    // [手順] - 2 つの経路とも読み終えた状態で、判定する。
    ctx.recv_backlog_read[1] += 1U;
    check(1);
    const int awaiting_after = ctx.is_awaiting_health_backlog;
    check(kTimeoutMs * 2); // [手順] - 2 秒後に、もう一度判定する。

    // Assert
    EXPECT_EQ(0, awaiting_before); // [確認_正常系 回数=PARAM] - 期限の前は、読み終えるのを待たないこと。
    EXPECT_EQ(1, awaiting_at);     // [確認_正常系 回数=PARAM] - 期限の時点から、読み終えるのを待つこと。

    // [確認_正常系 回数=PARAM] - 経路 0 を読み終える前に、経路の断も切断もないこと。
    EXPECT_EQ(0, disconnects_before);

    // [確認_正常系 回数=PARAM] - 経路 1 を読み終える前に、経路の断も切断もないこと。
    EXPECT_EQ(0, disconnects_other_path);
    EXPECT_EQ(1, disconnects);    // [確認_異常系 回数=PARAM] - 読み終えた時点で、切断が 1 回であること。
    EXPECT_EQ(1, expired_paths);  // [確認_異常系 回数=PARAM] - 受信していた経路 0 だけが不通になること。
    EXPECT_EQ(0, awaiting_after); // [確認_正常系 回数=PARAM] - 切断した後は、読み終えるのを待たないこと。
}

// 期限を過ぎた後に、届いていた PING を読んだ場合に切断せず、次に途絶えたときは、改めて届いている分を読み終えるまで待つことの確認
// potr-req: id=POTR-HEALTH-FUNC-018; uuid=0b53c082-2a0f-48f7-94e6-8897ea09e3ef
TEST_P(threadRecvHealthBacklogTest, arrived_ping_keeps_connection)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvHealthBacklogTest.SetUp 回数=PARAM]
    // [状態] - 2 つの経路で PING を受けた状態にする。
    receivePing(0U, 0);
    receivePing(0U, 1);
    check(kTimeoutMs); // [状態] - 期限を過ぎ、届いていた分を読み終えるのを待っている状態にする。

    // Pre-Assert

    // Act
    ctx.recv_backlog_read[0] += 100U;
    receivePing(0U, 0); // [手順] - 届いていた分の途中で、経路 0 の PING を読む。
    check(0);           // [手順] - 監視の期限を判定する。
    ctx.recv_backlog_read[1] += 100U;
    receivePing(0U, 1); // [手順] - 続けて、経路 1 の PING を読む。
    check(0);           // [手順] - 監視の期限を判定する。
    const int awaiting = ctx.is_awaiting_health_backlog;
    const int expired_first = disconnects + expired_paths;
    ctx.recv_backlog_read[0] += kReceiveCapacity * 2U;
    ctx.recv_backlog_read[1] += kReceiveCapacity * 2U;
    check(kTimeoutMs); // [手順] - 多くのパケットを読みながら期限が過ぎた時点で、判定する。
    const int expired_second = disconnects + expired_paths;
    ctx.recv_backlog_read[0] += kReceiveCapacity;
    ctx.recv_backlog_read[1] += kReceiveCapacity;
    check(0); // [手順] - 受信バッファーの大きさの分を読み、判定する。

    // Assert
    EXPECT_EQ(0, awaiting);       // [確認_正常系 回数=PARAM] - PING を読んだ後は、読み終えるのを待たないこと。
    EXPECT_EQ(0, expired_first);  // [確認_正常系 回数=PARAM] - PING を読んだ後に、経路の断も切断もないこと。
    EXPECT_EQ(0, expired_second); // [確認_正常系 回数=PARAM] - 次の期限の時点で、すぐには切断しないこと。
    EXPECT_EQ(2, expired_paths);  // [確認_異常系 回数=PARAM] - 読み終えた後に、2 つの経路が不通になること。
    EXPECT_EQ(1, disconnects);    // [確認_異常系 回数=PARAM] - 読み終えた後に、切断が 1 回であること。
}

// 片方の経路だけが期限を過ぎた場合に、その経路に届いている分だけを読み終えてから、その経路だけを不通とすることの確認
// potr-req: id=POTR-HEALTH-FUNC-018; uuid=0b53c082-2a0f-48f7-94e6-8897ea09e3ef
TEST_P(threadRecvHealthBacklogTest, one_path_waits_only_for_its_socket)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvHealthBacklogTest.SetUp 回数=PARAM]
    // [状態] - 2 つの経路で PING を受けた状態にする。
    receivePing(0U, 0);
    receivePing(0U, 1);

    // Pre-Assert

    // Act
    check(kTimeoutMs / 2);
    receivePing(0U, 1);    // [手順] - 期限の半分の時点で、経路 1 だけ PING を受ける。
    check(kTimeoutMs / 2); // [手順] - 経路 0 の期限の時点で、判定する。
    ctx.recv_backlog_read[1] += kReceiveCapacity;
    check(0); // [手順] - 経路 1 だけを読み、判定する。
    const int expired_before = expired_paths;
    ctx.recv_backlog_read[0] += kReceiveCapacity;
    check(0); // [手順] - 経路 0 を読み終え、判定する。
    const int expired_after = expired_paths;
    check(0); // [手順] - もう一度判定する。

    // Assert
    EXPECT_EQ(0, expired_before); // [確認_正常系 回数=PARAM] - 経路 0 を読み終える前に、経路の断がないこと。
    EXPECT_EQ(1, expired_after);  // [確認_異常系 回数=PARAM] - 経路 0 を読み終えた時点で、1 経路が不通になること。
    EXPECT_EQ(1, expired_paths);  // [確認_異常系 回数=PARAM] - 続けて判定しても、経路の断が重ならないこと。
    EXPECT_EQ(0, disconnects);    // [確認_正常系 回数=PARAM] - 切断がないこと。

    // [確認_正常系 回数=PARAM] - 読み終えるのを待つ状態が残らないこと。
    EXPECT_EQ(0, ctx.is_awaiting_health_backlog);
}

// 不通とした経路に、その後に届いたパケットも読み終えてから、切断することの確認
// potr-req: id=POTR-HEALTH-FUNC-018; uuid=0b53c082-2a0f-48f7-94e6-8897ea09e3ef
TEST_P(threadRecvHealthBacklogTest, expired_path_is_read_again_before_disconnect)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvHealthBacklogTest.SetUp 回数=PARAM]
    receivePing(0U, 0);
    check(kTimeoutMs / 2);
    receivePing(0U, 1);    // [状態] - 経路 1 だけ、期限の半分だけ後に PING を受けた状態にする。
    check(kTimeoutMs / 2); // [状態] - 経路 0 の期限を過ぎ、読み終えるのを待っている状態にする。
    ctx.recv_backlog_read[0] += kReceiveCapacity;
    check(0); // [状態] - 経路 0 を読み終え、不通とした状態にする。

    // Pre-Assert

    // Act
    check(kTimeoutMs / 2); // [手順] - 次の判定を、経路 1 の期限の時点で行う。
    ctx.recv_backlog_read[1] += kReceiveCapacity;
    check(0); // [手順] - 経路 1 だけを読み終え、判定する。
    const int disconnects_before = disconnects;
    ctx.recv_backlog_read[0] += kReceiveCapacity;
    check(0); // [手順] - 経路 0 も読み終え、判定する。

    // Assert
    EXPECT_EQ(0, disconnects_before); // [確認_正常系 回数=PARAM] - 経路 0 を読み終える前に、切断がないこと。
    EXPECT_EQ(1, disconnects);        // [確認_異常系 回数=PARAM] - 読み終えた時点で、切断が 1 回であること。
    EXPECT_EQ(2, expired_paths);      // [確認_異常系 回数=PARAM] - 2 つの経路が 1 回ずつ不通になること。
}

// 受信バッファーの大きさを取得できない場合に、既定の大きさの分を読み終えるまで待つことの確認
// potr-req: id=POTR-HEALTH-FUNC-018; uuid=0b53c082-2a0f-48f7-94e6-8897ea09e3ef
TEST_P(threadRecvHealthBacklogTest, unknown_buffer_size_uses_default)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvHealthBacklogTest.SetUp 回数=PARAM]
    ctx.n_path = 1;     // [状態] - 経路を 1 本とする。
    receivePing(0U, 0); // [状態] - PING を受けた状態にする。

    // Pre-Assert
    // [Pre-Assert確認_異常系 回数=PARAM] - cplat_socket_get_receive_buffer_size() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_socket_get_receive_buffer_size() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_get_receive_buffer_size(ctx.sock[0], _, _))
        .WillOnce(Return(CPLAT_ERR_UNKNOWN));

    // Act
    check(kTimeoutMs); // [手順] - 期限の時点で、判定する。
    ctx.recv_backlog_read[0] = POTR_DEFAULT_UDP_RECEIVE_BUFFER_SIZE - 1U;
    check(0); // [手順] - 既定の大きさより 1 バイト少なく読み、判定する。
    const int disconnects_before = disconnects;
    ctx.recv_backlog_read[0] = POTR_DEFAULT_UDP_RECEIVE_BUFFER_SIZE;
    check(0); // [手順] - 既定の大きさの分を読み、判定する。

    // Assert
    EXPECT_EQ(0, disconnects_before); // [確認_正常系 回数=PARAM] - 読み終える前に切断がないこと。
    EXPECT_EQ(1, disconnects);        // [確認_異常系 回数=PARAM] - 読み終えた時点で、切断が 1 回であること。
}

/** 相手ごとに監視する種別で、2 つの相手を使って確かめる土台です。 */
class threadRecvHealthBacklogPeerTest : public threadRecvHealthBacklogTest
{
};

INSTANTIATE_TEST_SUITE_P(Types, threadRecvHealthBacklogPeerTest, Values(kBacklogTypes[7], kBacklogTypes[8]),
                         [](const TestParamInfo<BacklogType> &p) { return std::string(p.param.name); });

// 同じソケットで受ける相手のうち、期限を過ぎた相手だけを、届いている分を読み終えた後に切断することの確認
// potr-req: id=POTR-HEALTH-FUNC-018; uuid=0b53c082-2a0f-48f7-94e6-8897ea09e3ef
TEST_P(threadRecvHealthBacklogPeerTest, only_expired_peer_is_disconnected)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvHealthBacklogTest.SetUp 回数=PARAM]
    ctx.n_path = 1; // [状態] - 経路を 1 本とする。

    // [状態] - 2 つの相手から PING を受けた状態にする。
    receivePing(0U, 0);
    receivePing(1U, 0);

    // Pre-Assert

    // Act
    check(kTimeoutMs); // [手順] - 期限の時点で、判定する。
    ctx.recv_backlog_read[0] += 100U;
    receivePing(0U, 0); // [手順] - 届いていた分の途中で、相手 1 の PING を読む。
    check(0);           // [手順] - 監視の期限を判定する。
    const int awaiting = ctx.is_awaiting_health_backlog;
    const int disconnects_before = disconnects;
    ctx.recv_backlog_read[0] += kReceiveCapacity - 100U;
    check(0); // [手順] - 残りを読み終え、判定する。

    // Assert
    // [確認_正常系 回数=PARAM] - 相手 1 の PING を読んだ後も、相手 2 のために読み終えるのを待つこと。
    EXPECT_EQ(1, awaiting);
    EXPECT_EQ(0, disconnects_before); // [確認_正常系 回数=PARAM] - 読み終える前に切断がないこと。
    EXPECT_EQ(1, disconnects);        // [確認_異常系 回数=PARAM] - 読み終えた時点で、切断が 1 回であること。
    EXPECT_EQ(2U, last_peer);         // [確認_異常系 回数=PARAM] - 切断した相手が 2 であること。
}
