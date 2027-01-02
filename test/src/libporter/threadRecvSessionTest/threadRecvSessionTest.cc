#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter_test_owned_lock.h>
#include "thread_recv_session.h"
#include <cstring>
#include <ostream>
#include <string>
#include <tuple>
#include <vector>

// 初回、再接続、秒・ナノ秒・ID の大小、完全一致で、採用結果、結合状態、相手の再起動による切断を照合する。 (AC-32)
TEST(threadRecvSessionTest, adoption_resets_only_new_udp_sessions)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    struct sample
    {
        int64_t sec;
        int64_t nsec;
        uint32_t id;
        int known;
        int accepted;
        int reset;
        potr_type type;
        int flags;

        /* 待たせていたデータを渡し終える処理の回数。既知のセッションを、より新しいものに替えるときだけ 1。 */
        int64_t releases;
    };

    // [状態] - 追跡中の組を (10, 20, 30) とし、上位の項目と下位の項目で大小が逆になる入力を含める。
    const sample cases[] = {
        {9, 21, 31, 0, 1, 1, POTR_TYPE_UNICAST, POTR_FLAG_DATA, 0},
        {10, 20, 30, 0, 1, 1, POTR_TYPE_MULTICAST, POTR_FLAG_PING, 0},
        {11, 19, 29, 1, 1, 1, POTR_TYPE_BROADCAST, POTR_FLAG_DATA, 1},
        {10, 21, 29, 1, 1, 1, POTR_TYPE_UNICAST_RAW, POTR_FLAG_PING, 1},
        {10, 20, 31, 1, 1, 1, POTR_TYPE_MULTICAST_RAW, POTR_FLAG_DATA, 1},
        {10, 20, 30, 1, 1, 0, POTR_TYPE_BROADCAST_RAW, POTR_FLAG_DATA, 0},
        {9, 21, 31, 1, 0, 0, POTR_TYPE_MULTICAST, POTR_FLAG_DATA, 0},
        {10, 19, 31, 1, 0, 0, POTR_TYPE_UNICAST_BIDIR, POTR_FLAG_PING, 0},
        {10, 20, 29, 1, 0, 0, POTR_TYPE_MULTICAST, POTR_FLAG_DATA, 0},
        {11, 19, 29, 1, 1, 0, POTR_TYPE_TCP_BIDIR, POTR_FLAG_DATA, 1},
    };
    for (const auto &input : cases)
    {
        SCOPED_TRACE(testing::Message() << "case " << (&input - cases) << ", type " << input.type);
        potr_context ctx = {};

        // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
        porter_test_owned_lock window_lock(&ctx.send_window_mutex);
        ctx.service.type = input.type;
        ctx.recv_payload_capacity = 1376U;
        ctx.peer_session_known = input.known;
        ctx.peer_session_ts = {10, 20};
        ctx.peer_session_id = 30U;
        uint8_t fragment[] = {'A', 'B'};
        ctx.frag_buf = fragment;
        ctx.frag_buf_size = sizeof(fragment);
        ctx.frag_packet_count = 1U;
        ctx.frag_compressed = 1;
        ctx.path_logical_alive[0] = 1;
        ctx.remote_path_ping_state[0] = POTR_PING_STATE_NORMAL;
        cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_NORMAL, CPLAT_MEMORY_ORDER_RELAXED);

        // [状態] - 経路 0 で接続中の状態にする。
        cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
        thread_recv_slot slot = {};
        thread_recv_slot_init_ctx(&slot, &ctx);
        potr_packet pkt = {};
        pkt.flags = static_cast<uint16_t>(input.flags);
        pkt.session_tv_sec = input.sec;
        pkt.session_tv_nsec = input.nsec;
        pkt.session_id = input.id;

        size_t expected_size = sizeof(fragment);
        uint32_t expected_count = 1U;
        int expected_compressed = 1;

        if (input.reset)
        {
            expected_size = 0U;
            expected_count = 0U;
            expected_compressed = 0;
        }

        /* 相手のセッションが既知でない場合と、より新しいものに替える場合に、採用する。 */
        const bool adopts_session = (input.accepted != 0) && (input.known == 0 || input.releases != 0);

        /* 既知のセッションを、より新しいものに替える UDP の場合だけ、切断する。 */
        const bool is_restart = (input.releases != 0) && (is_tcp_type(input.type) == 0);
        const int expected_alive = is_restart ? 0 : 1;
        const uint8_t expected_ping_state =
            static_cast<uint8_t>(is_restart ? POTR_PING_STATE_UNDEFINED : POTR_PING_STATE_NORMAL);
        cplat_utc_time expected_ts = ctx.peer_session_ts;
        uint32_t expected_id = ctx.peer_session_id;

        if (input.accepted)
        {
            expected_ts = {input.sec, input.nsec};
            expected_id = input.id;
        }

        // Pre-Assert
        // [Pre-Assert確認_正常系 回数=10] - 前のセッションの識別子が残る間に、thread_recv_window_release_held() が input.releases 回呼び出されること。
        // [Pre-Assert手順] - 呼び出された時点の ctx.peer_session_id が 30 であることを確かめる。
        EXPECT_CALL(mock_porter, thread_recv_window_release_held(&slot))
            .Times(static_cast<int>(input.releases))
            .WillRepeatedly([&](thread_recv_slot *) { EXPECT_EQ(30U, ctx.peer_session_id); });

        // [Pre-Assert確認_正常系 回数=10] - 新しいセッションを採用する場合だけ、受信ウィンドウを、受信容量の 1,376 のまま初期化すること。
        EXPECT_CALL(mock_porter, potr_internal_window_init(&ctx.recv_window, _, _, 1376U))
            .Times(adopts_session ? 1 : 0);

        // Act
        const int adopted = thread_recv_session_adopt(&slot, &pkt); // [手順] - 未完の断片がある状態で採用を判定する。

        // Assert
        // [確認_正常系 回数=10] - thread_recv_session_adopt() の戻り値が input.accepted と一致すること。
        EXPECT_EQ(input.accepted, adopted);

        // [確認_正常系 回数=10] - ctx.frag_buf_size が初期化時は 0、保持時は 2 であること。
        EXPECT_EQ(expected_size, ctx.frag_buf_size);

        // [確認_正常系 回数=10] - ctx.frag_packet_count が初期化時は 0、保持時は 1 であること。
        EXPECT_EQ(expected_count, ctx.frag_packet_count);

        // [確認_正常系 回数=10] - ctx.frag_compressed が初期化時は 0、保持時は 1 であること。
        EXPECT_EQ(expected_compressed, ctx.frag_compressed);
        EXPECT_EQ(fragment, ctx.frag_buf);    // [確認_正常系 回数=10] - ctx.frag_buf が fragment と一致すること。
        EXPECT_EQ(1, ctx.peer_session_known); // [確認_正常系 回数=10] - ctx.peer_session_known が 1 であること。

        // [確認_正常系 回数=10] - ctx.peer_session_ts.tv_sec が expected_ts.tv_sec と一致すること。
        EXPECT_EQ(expected_ts.tv_sec, ctx.peer_session_ts.tv_sec);

        // [確認_正常系 回数=10] - ctx.peer_session_ts.tv_nsec が expected_ts.tv_nsec と一致すること。
        EXPECT_EQ(expected_ts.tv_nsec, ctx.peer_session_ts.tv_nsec);

        // [確認_正常系 回数=10] - ctx.peer_session_id が expected_id と一致すること。
        EXPECT_EQ(expected_id, ctx.peer_session_id);

        // [確認_正常系 回数=10] - ctx.health_alive が、相手の再起動では 0、それ以外では 1 であること。
        EXPECT_EQ(expected_alive, cplat_atomic_load_i32(&ctx.health_alive, CPLAT_MEMORY_ORDER_ACQUIRE));

        // [確認_正常系 回数=10] - 経路 0 の受信状態が、相手の再起動では不定、それ以外では正常であること。
        EXPECT_EQ(expected_ping_state, cplat_atomic_load_u8(&ctx.path_ping_state[0], CPLAT_MEMORY_ORDER_RELAXED));

        // [確認_正常系 回数=10] - 相手から通知された経路 0 の受信状態が、相手の再起動では不定、それ以外では正常であること。
        EXPECT_EQ(expected_ping_state, ctx.remote_path_ping_state[0]);
    }
}

// 1 対 1 の双方向 UDP で、セッションを採用するたびに、動的に学習した宛先だけを忘れることの確認 (AC-32)
TEST(threadRecvSessionTest, adoption_forgets_only_learned_destination)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    struct sample
    {
        const char *src_addr;
        potr_role role;
        int known;
        uint16_t src_port;
        uint16_t expected_port;
        uint32_t expected_address;
    };

    // [状態] - 送信元の指定、役割、相手のセッションが既知かを変えた入力を用意する。
    const sample cases[] = {
        {"", POTR_ROLE_RECEIVER, 1, 0U, 0U, 0U},
        {"", POTR_ROLE_RECEIVER, 0, 0U, 0U, 0U},
        {"127.0.0.1", POTR_ROLE_RECEIVER, 1, 0U, 0U, 5U},
        {"127.0.0.1", POTR_ROLE_RECEIVER, 1, 9U, 7U, 5U},
        {"", POTR_ROLE_SENDER, 1, 0U, 7U, 5U},
    };
    for (const auto &input : cases)
    {
        SCOPED_TRACE(testing::Message() << "case " << (&input - cases));
        potr_context ctx = {};

        // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
        porter_test_owned_lock window_lock(&ctx.send_window_mutex);
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
        ctx.role = input.role;
        ctx.n_path = 1;
        std::memcpy(ctx.service.src_addr[0], input.src_addr, std::strlen(input.src_addr) + 1U);
        ctx.service.src_port = input.src_port;
        ctx.peer_session_known = input.known;
        ctx.peer_session_id = 30U;
        ctx.peer_port[0] = 7U;
        ctx.dest_addr[0].address = 5U;
        ctx.dest_addr[0].port = 7U;
        thread_recv_slot slot = {};
        thread_recv_slot_init_ctx(&slot, &ctx);
        potr_packet ping = {};
        ping.flags = POTR_FLAG_PING;
        ping.session_id = 31U;

        // Pre-Assert

        // Act
        int adopted = thread_recv_session_adopt(&slot, &ping); // [手順] - セッション 31 の PING で採用を判定する。

        // Assert
        EXPECT_EQ(1, adopted);           // [確認_正常系 回数=5] - thread_recv_session_adopt() の戻り値が 1 であること。
        EXPECT_EQ(0U, ctx.peer_port[0]); // [確認_正常系 回数=5] - 学習した送信元のポートを忘れること。

        // [確認_正常系 回数=5] - 宛先のアドレスが、動的に学習した場合だけ未設定へ戻ること。
        EXPECT_EQ(input.expected_address, ctx.dest_addr[0].address);

        // [確認_正常系 回数=5] - 宛先のポートが、動的に学習した場合だけ未設定へ戻ること。
        EXPECT_EQ(input.expected_port, ctx.dest_addr[0].port);
    }
}

// N 対 1 のピアでは、より新しいセッションを採用しても切断を通知しないことの確認 (AC-32)
TEST(threadRecvSessionTest, peer_new_session_keeps_connection)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};

    // [状態] - ピアの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&peer.send_window_mutex);
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    ctx.peers = &peer;
    ctx.max_peers = 1;
    peer.active = 1;
    peer.peer_id = 1U;
    peer.peer_session_id = 30U;
    peer.peer_session_known = 1;
    peer.path_logical_alive[0] = 1;

    // [状態] - 経路 0 で接続中の、セッション 30 のピアを用意する。
    cplat_atomic_store_i32(&peer.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    thread_recv_slot slot = {};
    thread_recv_slot_init_peer(&slot, &ctx, &peer);
    potr_packet ping = {};
    ping.flags = POTR_FLAG_PING;
    ping.session_id = 31U;

    // Pre-Assert

    // Act
    int adopted = thread_recv_session_adopt(&slot, &ping); // [手順] - セッション 31 の PING で採用を判定する。

    // Assert
    EXPECT_EQ(1, adopted);                // [確認_正常系] - thread_recv_session_adopt() の戻り値が 1 であること。
    EXPECT_EQ(31U, peer.peer_session_id); // [確認_正常系] - セッションが 31 に替わること。

    // [確認_正常系] - peer.health_alive が 1 のままであること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&peer.health_alive, CPLAT_MEMORY_ORDER_ACQUIRE));
}

// N 対 1 のピアでは、より新しいセッションを採用すると、前のセッションから受けた抑制の要求と理由の組、および送出上限を取り消すことの確認
// potr-req: id=POTR-TRACE-FUNC-061; uuid=4407788d-17e5-46ef-a665-e0c329509b3a
TEST(threadRecvSessionTest, peer_new_session_clears_flow_control_request)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};

    // [状態] - ピアの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&peer.send_window_mutex);
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    ctx.is_multi_peer = 1;
    ctx.peers = &peer;
    ctx.max_peers = 1;
    peer.active = 1;
    peer.peer_id = 1U;
    peer.peer_session_id = 30U;
    peer.peer_session_known = 1;
    peer.send_window.next_seq = 7U;
    peer.flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 9U;
    potr_internal_flow_control_peer_request_set(&peer,
                                                potr_internal_optional_monotonic_time_some(cplat_monotonic_time{9, 0}),
                                                (uint8_t)POTR_FLOW_CONTROL_REASON_TRACE);
    potr_internal_flow_control_peer_sync(&ctx, &peer);

    // [状態] - セッション 30 のピアから、期限 9 秒の抑制の要求 (理由は通信記録) と送出上限 9 を受けた状態にする。
    thread_recv_slot slot = {};
    thread_recv_slot_init_peer(&slot, &ctx, &peer);
    potr_packet same_ping = {};
    potr_packet new_ping = {};
    same_ping.flags = POTR_FLAG_PING;
    same_ping.session_id = 30U;
    new_ping.flags = POTR_FLAG_PING;
    new_ping.session_id = 31U;

    // Pre-Assert

    // Act
    // [手順] - 同じセッション 30 の PING で採用を判定する。
    int adopted_same = thread_recv_session_adopt(&slot, &same_ping);
    uint8_t reasons_same = peer.flow_request_reasons;
    int request_same = potr_internal_optional_monotonic_time_is_set(&peer.flow_request_expire_at);

    // [手順] - 新しいセッション 31 の PING で採用を判定する。
    int adopted_new = thread_recv_session_adopt(&slot, &new_ping);

    // Assert
    EXPECT_EQ(1, adopted_same); // [確認_正常系] - 同じセッションを受理すること。

    // [確認_正常系] - 同じセッションでは、理由の組を保つこと。
    EXPECT_EQ((uint8_t)POTR_FLOW_CONTROL_REASON_TRACE, reasons_same);
    EXPECT_NE(0, request_same); // [確認_正常系] - 同じセッションでは、抑制の要求を保つこと。
    EXPECT_EQ(1, adopted_new);  // [確認_正常系] - 新しいセッションを採用すること。

    // [確認_正常系] - 新しいセッションの採用で、抑制の要求を取り消すこと。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&peer.flow_request_expire_at));
    EXPECT_EQ(0U, peer.flow_request_reasons); // [確認_正常系] - 理由の組も 0 へ戻すこと。

    // [確認_正常系] - 送出上限が、次の通番 7 を基準とする未通知へ戻ること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 7U, peer.flow_send_limit);
}

// N 対 1 の再採用で別のピアの未完の断片を保持することの確認
TEST(threadRecvSessionTest, peer_readoption_is_local)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
    potr_internal_peer_context peers[2] = {};

    // [状態] - ピアの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock first_window_lock(&peers[0].send_window_mutex);

    // [状態] - 2 ピアが異なる断片を保持し、先頭のピアのセッションが未知に戻っている。
    porter_test_owned_lock second_window_lock(&peers[1].send_window_mutex);
    ctx.is_multi_peer = 1;
    ctx.peers = peers;
    ctx.max_peers = 2;
    ctx.n_peers = 2;
    uint8_t fragments[][2] = {{'A', 'B'}, {'X', 'Y'}};

    for (size_t i = 0; i < 2U; ++i)
    {
        peers[i].active = 1;
        peers[i].peer_id = static_cast<potr_peer_id>(i + 1U);
        peers[i].peer_session_id = static_cast<uint32_t>(30U + i);
        peers[i].peer_session_known = (i != 0U);
        peers[i].frag_buf = fragments[i];
        peers[i].frag_buf_size = 2U;
        peers[i].frag_packet_count = 1U;
        peers[i].frag_compressed = 1;
    }

    thread_recv_slot slot = {};
    thread_recv_slot_init_peer(&slot, &ctx, &peers[0]);
    potr_packet ping = {};
    ping.flags = POTR_FLAG_PING;
    ping.session_id = 30U;

    // Pre-Assert

    // Act
    const int adopted = thread_recv_session_adopt(&slot, &ping); // [手順] - 先頭のピアで PING を採用する。

    // Assert
    EXPECT_EQ(1, adopted);                     // [確認_正常系] - thread_recv_session_adopt() の戻り値が 1 であること。
    EXPECT_EQ(0U, peers[0].frag_buf_size);     // [確認_正常系] - peers[0].frag_buf_size が 0 であること。
    EXPECT_EQ(0U, peers[0].frag_packet_count); // [確認_正常系] - peers[0].frag_packet_count が 0 であること。
    EXPECT_EQ(0, peers[0].frag_compressed);    // [確認_正常系] - peers[0].frag_compressed が 0 であること。
    EXPECT_EQ(2U, peers[1].frag_buf_size);     // [確認_正常系] - peers[1].frag_buf_size が 2 であること。
    EXPECT_EQ(1U, peers[1].frag_packet_count); // [確認_正常系] - peers[1].frag_packet_count が 1 であること。
    EXPECT_EQ(1, peers[1].frag_compressed);    // [確認_正常系] - peers[1].frag_compressed が 1 であること。

    // [確認_正常系] - 別のピアの断片を "XY" と比較した std::memcmp() の戻り値が 0 であること。
    EXPECT_EQ(0, std::memcmp(peers[1].frag_buf, "XY", 2U));
}

namespace
{

/** 受けたパケットのセッションと、渡した再送を取り消すかどうかの組です。 */
struct ForgetResendParam
{
    const char *name;
    potr_type type;
    int known;           /* 相手のセッションが既知か */
    int64_t session_sec; /* 受けたパケットのセッションの開始時刻 (既知のセッションは 10) */
    int64_t expected_clears;
};

void PrintTo(const ForgetResendParam &, std::ostream *);
void PrintTo(const ForgetResendParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", type: " << static_cast<int>(p.type) << ", known: " << p.known
        << ", session_sec: " << p.session_sec << ", expected_clears: " << p.expected_clears;
}

} // namespace

class threadRecvSessionForgetResendTest : public TestWithParam<ForgetResendParam>
{
};

// 双方向の UDP で相手のセッションが替わった場合だけ、前のセッションの相手のために渡した再送を取り消すことの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_P(threadRecvSessionForgetResendTest, handed_resends_are_canceled_for_new_session)
{
    // Arrange
    const ForgetResendParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    potr_packet pkt = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    ctx.service.type = param.type;
    ctx.peer_session_known = param.known;
    ctx.peer_session_ts = {10, 0};
    ctx.peer_session_id = 30U; // [状態] - 既知のセッションを (10, 0, 30) とし、既知かどうかを param.known とする。
    thread_recv_slot_init_ctx(&slot, &ctx);
    pkt.flags = POTR_FLAG_PING;
    pkt.session_tv_sec = param.session_sec;
    pkt.session_id = 30U; // [状態] - 開始時刻が param.session_sec のセッションの PING を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_window_send_clear_all_resends() が、&ctx.send_window を指定して param.expected_clears 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_window_send_clear_all_resends(&ctx.send_window))
        .Times(static_cast<int>(param.expected_clears));

    // Act
    // [手順] - thread_recv_session_adopt() を呼び出す。
    const int actual_ret = thread_recv_session_adopt(&slot, &pkt);

    // Assert
    // [確認_正常系] - actual_ret が、古いセッションの場合は 0、それ以外は 1 であること。
    EXPECT_EQ((param.session_sec < 10) ? 0 : 1, actual_ret);
}

INSTANTIATE_TEST_SUITE_P(Sessions, threadRecvSessionForgetResendTest,
                         Values(ForgetResendParam{"bidir_new_session", POTR_TYPE_UNICAST_BIDIR, 1, 11, 1},
                                ForgetResendParam{"bidir_first_contact", POTR_TYPE_UNICAST_BIDIR, 0, 10, 1},
                                ForgetResendParam{"n1_client_new_session", POTR_TYPE_UNICAST_BIDIR_N1, 1, 11, 1},
                                ForgetResendParam{"bidir_same_session", POTR_TYPE_UNICAST_BIDIR, 1, 10, 0},
                                ForgetResendParam{"bidir_old_session", POTR_TYPE_UNICAST_BIDIR, 1, 9, 0},
                                ForgetResendParam{"oneway_new_session", POTR_TYPE_UNICAST, 1, 11, 0}),
                         [](const TestParamInfo<ForgetResendParam> &param_info)
                         { return std::string(param_info.param.name); });

/* 通信種別と、相手のセッションが既知かどうかごとの、受信ウィンドウを始める通番。 */
struct window_start_case
{
    const char *name;
    potr_type type;
    int is_session_known;
    uint32_t expected_seq;
    int _pad;
};

void PrintTo(const window_start_case &, std::ostream *);
void PrintTo(const window_start_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type)
        << ", is_session_known: " << p.is_session_known << ", expected_seq: " << p.expected_seq;
}

class threadRecvSessionWindowStartTest : public TestWithParam<window_start_case>
{
};

// 複数の経路で 1 番の DATA が先に届いても、TCP は 0 番から受信を始め、ほかの種別は届いた番号から始めることの確認
TEST_P(threadRecvSessionWindowStartTest, tcp_window_always_starts_from_zero)
{
    // Arrange
    const window_start_case param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    thread_recv_slot slot = {};
    potr_packet pkt = {};
    ctx.service.type = param.type; // [状態] - 通信種別を param.type にする。
    ctx.recv_payload_capacity = 1376U;
    ctx.peer_session_known = param.is_session_known; // [状態] - 相手のセッションが既知かどうかを設定する。
    ctx.peer_session_ts = {10, 20};
    ctx.peer_session_id = 30U;
    thread_recv_slot_init_ctx(&slot, &ctx);
    pkt.flags = POTR_FLAG_DATA;
    pkt.seq_num = 1U;
    pkt.session_tv_sec = 11;
    pkt.session_id = 31U;

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - 受信ウィンドウの初期化が、param.expected_seq を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_window_init(&ctx.recv_window, param.expected_seq, _, 1376U)).Times(1);

    // Act
    // [手順] - 新しいセッションの 1 番の DATA を渡す。
    const int actual_adopted = thread_recv_session_adopt(&slot, &pkt);

    // Assert
    EXPECT_EQ(1, actual_adopted); // [確認_正常系 回数=PARAM] - セッションを採用すること。
}

INSTANTIATE_TEST_SUITE_P(, threadRecvSessionWindowStartTest,
                         Values(window_start_case{"tcp_first_contact", POTR_TYPE_TCP, 0, 0U, 0},
                                window_start_case{"tcp_bidir_first_contact", POTR_TYPE_TCP_BIDIR, 0, 0U, 0},
                                window_start_case{"tcp_new_session", POTR_TYPE_TCP, 1, 0U, 0},
                                window_start_case{"unicast_first_contact", POTR_TYPE_UNICAST, 0, 1U, 0},
                                window_start_case{"unicast_new_session", POTR_TYPE_UNICAST, 1, 1U, 0}),
                         [](const TestParamInfo<window_start_case> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 受け取り始めの番号を変える操作です。 */
enum class ReceiveStartAction
{
    Adopt,    /**< 送信者のセッションの DATA で、採用を判定する。 */
    Advance,  /**< 次に受け取る番号を進める。 */
    Forget,   /**< 監視の期限切れで、相手のセッションを未知に戻す。 */
    Fragment, /**< 分割したメッセージの、先頭の断片を受け取った状態にする。 */
};

/** 受け取り始めの番号を変える操作 1 つです。 */
struct ReceiveStartStep
{
    ReceiveStartAction action;
    uint32_t seq;            /**< 採用する DATA の番号、次に受け取る番号、または先頭の断片の番号。 */
    int64_t session_sec = 0; /**< 採用を判定する DATA のセッションの開始時刻。 */
};

/** 操作の並びと、残る番号の組です。 */
struct ReceiveStartParam
{
    const char *name;
    std::vector<ReceiveStartStep> steps;
    uint32_t expected_first;   /**< 受け取り始めの番号。 */
    uint32_t expected_next;    /**< 次に受け取る番号。 */
    int expected_skipped;      /**< 途中のデータを利用者へ渡せなかった印。 */
    uint32_t expected_fin_seq; /**< FIN に載せる番号。 */
};

void PrintTo(const ReceiveStartParam &, std::ostream *);
void PrintTo(const ReceiveStartParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", steps: " << p.steps.size() << ", expected_first: " << p.expected_first
        << ", expected_next: " << p.expected_next << ", expected_skipped: " << p.expected_skipped
        << ", expected_fin_seq: " << p.expected_fin_seq;
}

} // namespace

class threadRecvSessionReceiveStartTest : public TestWithParam<std::tuple<potr_type, ReceiveStartParam>>
{
};

// 再送を行う UDP で、続きから受け取り直すと受け取り始めの番号が変わらず、途中を失うと変わるか印が付くことの確認
TEST_P(threadRecvSessionReceiveStartTest, receive_start_follows_session_and_loss)
{
    // Arrange
    const potr_type type = std::get<0>(GetParam());
    const ReceiveStartParam &param = std::get<1>(GetParam());
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    uint8_t fragment[8] = {};
    thread_recv_slot slot = {};
    ctx.service.type = type; // [状態] - 通信種別を、再送を行う UDP の 1 つにする。
    ctx.frag_buf = fragment;
    thread_recv_slot_init_ctx(&slot, &ctx);

    // [状態] - potr_internal_window_init() が、受信ウィンドウの次の番号を、渡された番号にするように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_window_init(&ctx.recv_window, _, _, _))
        .WillByDefault(
            [](potr_internal_window *window, uint32_t seq, uint16_t, uint16_t)
            {
                window->next_seq = seq;
                return POTR_OK;
            });

    // Pre-Assert

    // Act
    for (const ReceiveStartStep &step : param.steps)
    {
        // [手順] - param.steps の順に、採用、番号の更新、監視の期限切れ、断片の受信を行う。
        switch (step.action)
        {
        case ReceiveStartAction::Adopt:
        {
            potr_packet pkt = {};
            pkt.flags = POTR_FLAG_DATA;
            pkt.seq_num = step.seq;
            pkt.session_id = 30U;
            pkt.session_tv_sec = step.session_sec;
            thread_recv_session_adopt(&slot, &pkt);
            break;
        }
        case ReceiveStartAction::Advance:
            ctx.recv_window.next_seq = step.seq;
            thread_recv_session_advance_receive(&slot, step.seq);
            break;
        case ReceiveStartAction::Forget:
            ctx.peer_session_known = 0;
            break;
        case ReceiveStartAction::Fragment:
            ctx.frag_buf_size = 1U;
            ctx.frag_first_seq = step.seq;
            break;
        default:
            break;
        }
    }

    // Assert
    // [確認_正常系 回数=PARAM] - 受け取り始めの番号が param.expected_first であること。
    EXPECT_EQ(param.expected_first, ctx.receive_start.received_first);

    // [確認_正常系 回数=PARAM] - 次に受け取る番号が param.expected_next であること。
    EXPECT_EQ(param.expected_next, ctx.receive_start.received_next);

    // [確認_正常系 回数=PARAM] - 途中のデータを利用者へ渡せなかった印が param.expected_skipped であること。
    EXPECT_EQ(param.expected_skipped, ctx.receive_start.is_skipped);

    // [確認_正常系 回数=PARAM] - FIN に載せる番号が param.expected_fin_seq であること。
    EXPECT_EQ((uint64_t)param.expected_fin_seq,
              cplat_atomic_load_u64(&ctx.receive_fin_seq, CPLAT_MEMORY_ORDER_ACQUIRE));
}

INSTANTIATE_TEST_SUITE_P(
    Steps, threadRecvSessionReceiveStartTest,
    Combine(Values(POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST, POTR_TYPE_UNICAST_BIDIR,
                   POTR_TYPE_UNICAST_BIDIR_N1),
            Values(ReceiveStartParam{"first_contact", {{ReceiveStartAction::Adopt, 5U, 10}}, 5U, 5U, 0, 5U},
                   ReceiveStartParam{"continued_after_timeout",
                                     {{ReceiveStartAction::Adopt, 5U, 10},
                                      {ReceiveStartAction::Advance, 8U},
                                      {ReceiveStartAction::Forget, 0U},
                                      {ReceiveStartAction::Adopt, 8U, 10}},
                                     5U,
                                     8U,
                                     0,
                                     8U},
                   ReceiveStartParam{"skipped_after_timeout",
                                     {{ReceiveStartAction::Adopt, 5U, 10},
                                      {ReceiveStartAction::Advance, 8U},
                                      {ReceiveStartAction::Forget, 0U},
                                      {ReceiveStartAction::Adopt, 12U, 10},
                                      {ReceiveStartAction::Advance, 13U}},
                                     12U,
                                     13U,
                                     1,
                                     8U},
                   ReceiveStartParam{"skipped_twice",
                                     {{ReceiveStartAction::Adopt, 5U, 10},
                                      {ReceiveStartAction::Advance, 8U},
                                      {ReceiveStartAction::Forget, 0U},
                                      {ReceiveStartAction::Adopt, 12U, 10},
                                      {ReceiveStartAction::Forget, 0U},
                                      {ReceiveStartAction::Adopt, 20U, 10}},
                                     20U,
                                     20U,
                                     1,
                                     8U},
                   ReceiveStartParam{"restarted_from_old_data",
                                     {{ReceiveStartAction::Adopt, 5U, 10},
                                      {ReceiveStartAction::Advance, 8U},
                                      {ReceiveStartAction::Forget, 0U},
                                      {ReceiveStartAction::Adopt, 6U, 10},
                                      {ReceiveStartAction::Advance, 7U}},
                                     5U,
                                     8U,
                                     0,
                                     8U},
                   ReceiveStartParam{"new_sender_session",
                                     {{ReceiveStartAction::Adopt, 5U, 10},
                                      {ReceiveStartAction::Advance, 8U},
                                      {ReceiveStartAction::Forget, 0U},
                                      {ReceiveStartAction::Adopt, 12U, 10},
                                      {ReceiveStartAction::Adopt, 3U, 11}},
                                     3U,
                                     3U,
                                     0,
                                     3U},
                   ReceiveStartParam{"continued_across_wraparound",
                                     {{ReceiveStartAction::Adopt, UINT32_MAX - 1U, 10},
                                      {ReceiveStartAction::Advance, 1U},
                                      {ReceiveStartAction::Forget, 0U},
                                      {ReceiveStartAction::Adopt, 1U, 10}},
                                     UINT32_MAX - 1U,
                                     1U,
                                     0,
                                     1U},
                   ReceiveStartParam{"skipped_across_wraparound",
                                     {{ReceiveStartAction::Adopt, UINT32_MAX - 1U, 10},
                                      {ReceiveStartAction::Advance, UINT32_MAX},
                                      {ReceiveStartAction::Forget, 0U},
                                      {ReceiveStartAction::Adopt, 2U, 10}},
                                     2U,
                                     2U,
                                     1,
                                     UINT32_MAX},
                   ReceiveStartParam{"fragments_lost_by_timeout",
                                     {{ReceiveStartAction::Adopt, 5U, 10},
                                      {ReceiveStartAction::Fragment, 6U},
                                      {ReceiveStartAction::Advance, 8U},
                                      {ReceiveStartAction::Forget, 0U},
                                      {ReceiveStartAction::Adopt, 8U, 10}},
                                     5U,
                                     8U,
                                     1,
                                     6U},
                   ReceiveStartParam{"fragments_lost_and_skipped",
                                     {{ReceiveStartAction::Adopt, 5U, 10},
                                      {ReceiveStartAction::Fragment, 6U},
                                      {ReceiveStartAction::Advance, 8U},
                                      {ReceiveStartAction::Forget, 0U},
                                      {ReceiveStartAction::Adopt, 12U, 10}},
                                     12U,
                                     12U,
                                     1,
                                     6U},
                   ReceiveStartParam{"fragments_of_previous_session",
                                     {{ReceiveStartAction::Adopt, 5U, 10},
                                      {ReceiveStartAction::Fragment, 6U},
                                      {ReceiveStartAction::Advance, 8U},
                                      {ReceiveStartAction::Adopt, 3U, 11}},
                                     3U,
                                     3U,
                                     0,
                                     3U})),
    [](const TestParamInfo<std::tuple<potr_type, ReceiveStartParam>> &param_info)
    {
        return std::string(std::get<1>(param_info.param).name) + "_type" +
               std::to_string(static_cast<int>(std::get<0>(param_info.param)));
    });

namespace
{

/** 採用の判定を通らずにセッションが設定された相手から、最初のパケットを受ける場面です。 */
struct DirectSessionParam
{
    const char *name;
    potr_type type;
    int is_peer;               /**< 相手ごとのスロットで受けるか (N 対 1 のサーバー)。 */
    int is_fin_pending;        /**< 相手の FIN を先に受けて、目標の番号を待っているか。 */
    uint32_t flags;            /**< 最初に受けるパケットの種類。番号は 5000 とする。 */
    int expected_known;        /**< 受け取り始めの番号を記録するか。 */
    uint32_t expected_first;   /**< 受け取り始めの番号。 */
    uint32_t expected_fin_seq; /**< 番号を 2 つ進めた後の、FIN に載せる番号。 */
    int expected_init;         /**< 受信ウィンドウを、受けた番号で初期化する回数。 */
};

void PrintTo(const DirectSessionParam &, std::ostream *);
void PrintTo(const DirectSessionParam &p, std::ostream *os)
{
    *os << p.name;
}

} // namespace

class threadRecvSessionDirectTest : public TestWithParam<DirectSessionParam>
{
};

// 証明書認証の完了などでセッションが直接設定された相手でも、最初の DATA か PING で、受け取り始めの番号を 1 回だけ記録することの確認
// potr-req: id=POTR-SERVICE-FUNC-005; uuid=b556164c-2c90-4636-b4d3-1ba8d1adfd35
TEST_P(threadRecvSessionDirectTest, first_packet_starts_receiving_once)
{
    // Arrange
    const DirectSessionParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    thread_recv_slot slot = {};
    potr_packet pkt = {};

    // [状態] - サービスとピアの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    porter_test_owned_lock peer_window_lock(&peer.send_window_mutex);
    ctx.service.type = param.type;
    ctx.is_multi_peer = param.is_peer;
    ctx.recv_payload_capacity = 1376U;
    ctx.peer_session_id = 30U;
    ctx.peer_session_known = 1;
    ctx.pending_fin = param.is_fin_pending;
    peer.active = 1;
    peer.peer_id = 1U;
    peer.peer_session_id = 30U;
    peer.peer_session_known = 1; // [状態] - セッション 30 を、採用の判定を通さずに、既知の状態にする。
    peer.pending_fin = param.is_fin_pending;

    if (param.is_peer != 0)
    {
        thread_recv_slot_init_peer(&slot, &ctx, &peer);
    }
    else
    {
        thread_recv_slot_init_ctx(&slot, &ctx);
    }

    pkt.flags = static_cast<uint16_t>(param.flags);
    pkt.session_id = 30U;
    pkt.seq_num = 5000U;

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - 受信ウィンドウを、受けた番号の 5000 で、param.expected_init 回初期化すること。
    // [Pre-Assert手順] - 受信ウィンドウの次の番号を、渡された番号にする。
    EXPECT_CALL(mock_porter, potr_internal_window_init(slot.recv_window, 5000U, _, 1376U))
        .Times(param.expected_init)
        .WillRepeatedly(
            [](potr_internal_window *window, uint32_t seq, uint16_t, uint16_t)
            {
                window->next_seq = seq;
                return POTR_OK;
            });

    // [Pre-Assert確認_正常系 回数=PARAM] - 受け取り始めの番号を、フロー制御へ param.expected_known 回伝えること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_on_receive_start(&ctx, slot.peer_id, _, param.expected_first))
        .Times(param.expected_known);

    // Act
    const int first_ret = thread_recv_session_adopt(&slot, &pkt); // [手順] - 番号 5000 のパケットで採用を判定する。

    // [手順] - 次に受け取る番号を 2 つ進めてから、番号 5002 のパケットで、もう一度採用を判定する。
    thread_recv_session_advance_receive(&slot, param.expected_first + 2U);
    pkt.seq_num = 5002U;
    const int second_ret = thread_recv_session_adopt(&slot, &pkt);

    // Assert
    EXPECT_EQ(1, first_ret);  // [確認_正常系 回数=PARAM] - 1 回目のパケットを受理すること。
    EXPECT_EQ(1, second_ret); // [確認_正常系 回数=PARAM] - 2 回目のパケットを受理すること。

    // [確認_正常系 回数=PARAM] - 受け取り始めの番号を記録したかが param.expected_known と一致すること。
    EXPECT_EQ(param.expected_known, slot.receive_start->is_known);

    // [確認_正常系 回数=PARAM] - 受け取り始めの番号が param.expected_first であること。
    EXPECT_EQ(param.expected_first, slot.receive_start->received_first);
    EXPECT_EQ(0, slot.receive_start->is_skipped); // [確認_正常系 回数=PARAM] - 途中を飛ばした印が付かないこと。

    // [確認_正常系 回数=PARAM] - FIN に載せる番号が param.expected_fin_seq であること。
    EXPECT_EQ(param.expected_fin_seq, potr_internal_receive_start_fin_seq(slot.receive_start));
}

INSTANTIATE_TEST_SUITE_P(
    Packets, threadRecvSessionDirectTest,
    Values(DirectSessionParam{"server_ping", POTR_TYPE_UNICAST_BIDIR_N1, 1, 0, POTR_FLAG_PING, 1, 5000U, 5002U, 1},
           DirectSessionParam{"server_data", POTR_TYPE_UNICAST_BIDIR_N1, 1, 0, POTR_FLAG_DATA, 1, 5000U, 5002U, 1},
           DirectSessionParam{"server_reject", POTR_TYPE_UNICAST_BIDIR_N1, 1, 0, POTR_FLAG_REJECT, 0, 0U, 0U, 0},
           DirectSessionParam{"server_fin", POTR_TYPE_UNICAST_BIDIR_N1, 1, 0, POTR_FLAG_FIN, 0, 0U, 0U, 0},
           DirectSessionParam{"server_data_after_fin", POTR_TYPE_UNICAST_BIDIR_N1, 1, 1, POTR_FLAG_DATA, 1, 0U, 2U, 0},
           DirectSessionParam{"unicast_data_after_fin", POTR_TYPE_UNICAST, 0, 1, POTR_FLAG_DATA, 1, 0U, 2U, 0},
           DirectSessionParam{"multicast_data_after_fin", POTR_TYPE_MULTICAST, 0, 1, POTR_FLAG_DATA, 1, 0U, 2U, 0},
           DirectSessionParam{"bidir_data_after_fin", POTR_TYPE_UNICAST_BIDIR, 0, 1, POTR_FLAG_DATA, 1, 0U, 2U, 0},
           DirectSessionParam{"raw_group_data", POTR_TYPE_UNICAST_RAW_GROUP, 1, 0, POTR_FLAG_DATA, 0, 0U, 0U, 0}),
    [](const TestParamInfo<DirectSessionParam> &param_info) { return std::string(param_info.param.name); });

// 受け取ったデータを捨てた記録で、最初の番号だけを残し、フロー制御へ伝え、理由を載せた警告を 1 回だけ出すことの確認
TEST(threadRecvSessionTest, lost_data_is_published_and_warned_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};

    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    thread_recv_slot slot = {};
    potr_packet pkt = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    thread_recv_slot_init_ctx(&slot, &ctx);
    pkt.flags = POTR_FLAG_DATA;
    pkt.session_id = 30U;
    thread_recv_session_adopt(&slot, &pkt); // [状態] - 番号 0 から受け取り始めた状態にする。
    ctx.recv_window.next_seq = 5U;

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 理由と番号を含む WARNING を 1 回だけ出力すること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                                   HasSubstr("received data lost, reason=message_too_large seq=3")))
        .Times(1);

    // [Pre-Assert確認_正常系] - 記録のたびに、印を付けた番号をフロー制御へ伝えること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_on_receive_start(
                                 &ctx, POTR_PEER_NA,
                                 Pointee(AllOf(Field(&potr_internal_receive_start::is_skipped, 1),
                                               Field(&potr_internal_receive_start::first_skipped, 3U))),
                                 5U))
        .Times(2);

    // Act
    thread_recv_session_note_lost_data(&slot, 3U, "message_too_large"); // [手順] - 番号 3 を捨てたと記録する。
    thread_recv_session_note_lost_data(&slot, 4U, "decompress_failed"); // [手順] - 続けて、番号 4 を捨てたと記録する。

    // Assert
    // [確認_正常系] - FIN に載せる番号が、最初に捨てた番号 3 であること。
    EXPECT_EQ(3U, cplat_atomic_load_u64(&ctx.receive_fin_seq, CPLAT_MEMORY_ORDER_ACQUIRE));
}

// 再送を行う UDP 以外では、捨てたデータを記録しないことの確認
TEST(threadRecvSessionTest, lost_data_is_ignored_for_types_without_resend)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;

    // [状態] - 再送を行う UDP 以外の種別を用意する。
    const potr_type types[] = {POTR_TYPE_UNICAST_RAW, POTR_TYPE_MULTICAST_RAW, POTR_TYPE_TCP};

    // Pre-Assert
    // [Pre-Assert確認_正常系] - フロー制御へ伝えないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_on_receive_start(_, _, _, _)).Times(0);

    for (const potr_type type : types)
    {
        potr_context ctx = {};
        thread_recv_slot slot = {};
        ctx.service.type = type;
        ctx.receive_start.is_known = 1;
        thread_recv_slot_init_ctx(&slot, &ctx);

        // Act
        thread_recv_session_note_lost_data(&slot, 3U, "malformed"); // [手順] - 番号 3 を捨てたと記録する。

        // Assert
        EXPECT_EQ(0, ctx.receive_start.is_skipped); // [確認_正常系 回数=3] - 印が付かないこと。
    }
}
