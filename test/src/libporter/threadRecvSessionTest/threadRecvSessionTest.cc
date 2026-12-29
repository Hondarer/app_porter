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
    int adopted_same = thread_recv_session_adopt(&slot, &same_ping);
    uint8_t reasons_same = peer.flow_request_reasons;
    int request_same = potr_internal_optional_monotonic_time_is_set(&peer.flow_request_expire_at);
    // [手順] - 同じセッション 30 の PING で採用を判定する。
    int adopted_new = thread_recv_session_adopt(&slot, &new_ping);
    // [手順] - 新しいセッション 31 の PING で採用を判定する。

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
    // [状態] - 2 ピアが異なる断片を保持し、先頭のピアのセッションが未知に戻っている。

    // Pre-Assert

    // Act
    const int adopted = thread_recv_session_adopt(&slot, &ping); // [手順] - 先頭のピアで PING を採用する。

    // Assert
    EXPECT_EQ(1, adopted);                  // [確認_正常系] - thread_recv_session_adopt() の戻り値が 1 であること。
    EXPECT_EQ(0U, peers[0].frag_buf_size);  // [確認_正常系] - peers[0].frag_buf_size が 0 であること。
    EXPECT_EQ(0U, peers[0].frag_packet_count); // [確認_正常系] - peers[0].frag_packet_count が 0 であること。
    EXPECT_EQ(0, peers[0].frag_compressed); // [確認_正常系] - peers[0].frag_compressed が 0 であること。
    EXPECT_EQ(2U, peers[1].frag_buf_size);  // [確認_正常系] - peers[1].frag_buf_size が 2 であること。
    EXPECT_EQ(1U, peers[1].frag_packet_count); // [確認_正常系] - peers[1].frag_packet_count が 1 であること。
    EXPECT_EQ(1, peers[1].frag_compressed); // [確認_正常系] - peers[1].frag_compressed が 1 であること。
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
