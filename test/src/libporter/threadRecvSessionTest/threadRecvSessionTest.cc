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

// 初回、再接続、秒・ナノ秒・ID の大小、完全一致で採用結果と結合状態を照合する。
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
        ctx.peer_session_known = input.known;
        ctx.peer_session_ts = {10, 20};
        ctx.peer_session_id = 30U;
        uint8_t fragment[] = {'A', 'B'};
        ctx.frag_buf = fragment;
        ctx.frag_buf_size = sizeof(fragment);
        ctx.frag_count = 1U;
        ctx.frag_compressed = 1;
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

        // Act
        const int adopted = thread_recv_session_adopt(&slot, &pkt); // [手順] - 未完の断片がある状態で採用を判定する。

        // Assert
        // [確認_正常系 回数=10] - thread_recv_session_adopt() の戻り値が input.accepted と一致すること。
        EXPECT_EQ(input.accepted, adopted);
        // [確認_正常系 回数=10] - ctx.frag_buf_size が初期化時は 0、保持時は 2 であること。
        EXPECT_EQ(expected_size, ctx.frag_buf_size);
        // [確認_正常系 回数=10] - ctx.frag_count が初期化時は 0、保持時は 1 であること。
        EXPECT_EQ(expected_count, ctx.frag_count);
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
    }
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
        peers[i].frag_count = 1U;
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
    EXPECT_EQ(0U, peers[0].frag_count);     // [確認_正常系] - peers[0].frag_count が 0 であること。
    EXPECT_EQ(0, peers[0].frag_compressed); // [確認_正常系] - peers[0].frag_compressed が 0 であること。
    EXPECT_EQ(2U, peers[1].frag_buf_size);  // [確認_正常系] - peers[1].frag_buf_size が 2 であること。
    EXPECT_EQ(1U, peers[1].frag_count);     // [確認_正常系] - peers[1].frag_count が 1 であること。
    EXPECT_EQ(1, peers[1].frag_compressed); // [確認_正常系] - peers[1].frag_compressed が 1 であること。
    // [確認_正常系] - 別のピアの断片を "XY" と比較した std::memcmp() の戻り値が 0 であること。
    EXPECT_EQ(0, std::memcmp(peers[1].frag_buf, "XY", 2U));
}
