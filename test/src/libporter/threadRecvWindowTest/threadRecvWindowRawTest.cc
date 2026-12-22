/**
 *******************************************************************************
 *  @file           threadRecvWindowRawTest.cc
 *  @brief          RAW の受信ウィンドウについて、複製の排除、欠番の待機期限による切断と受信の再開を検証します。
 *
 *  片方向の RAW (unicast_raw) と GROUP の RAW (unicast_raw_group) は、同じ関数で受信ウィンドウを扱います。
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
extern "C"
{
#include <porter/potr_path_event.h>
#include <porter/protocol/window.h>
#include <porter_test_owned_lock.h>
#include "thread_recv_window.h"
}
#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{

/** 欠番の待機期限 [ms]。 */
constexpr int64_t kReorderTimeoutMs = 50;

/** 受信ウィンドウの基点の初期値。 */
constexpr uint32_t kFirstSeq = 100U;

/** 受信ウィンドウの大きさ (パケット数)。 */
constexpr uint16_t kWindowSize = 8U;

/** 通知の種類、ピア ID、DATA の内容。 */
struct Notice
{
    potr_event event;
    uint32_t _pad = 0U; /**< peer_id を 8 [byte] 境界に揃える明示パディング。 */
    potr_peer_id peer_id;
    std::string payload;

    Notice(potr_event notice_event, potr_peer_id notice_peer_id, const std::string &notice_payload)
        : event(notice_event), peer_id(notice_peer_id), payload(notice_payload)
    {
    }

    bool operator==(const Notice &other) const
    {
        return event == other.event && peer_id == other.peer_id && payload == other.payload;
    }
};

/** accept_outer に渡す、パック済みペイロード 1 件の DATA パケット。 */
struct DataPacket
{
    std::vector<uint8_t> body;
    potr_packet packet = {};

    DataPacket(uint32_t seq_num, const std::string &text)
    {
        const uint16_t elem_flags = cplat_hton16(0U);
        const uint32_t elem_size = cplat_hton32(static_cast<uint32_t>(text.size()));

        body.resize(POTR_PAYLOAD_ELEM_HDR_SIZE + text.size());
        std::memcpy(body.data(), &elem_flags, sizeof(elem_flags));
        std::memcpy(body.data() + sizeof(elem_flags), &elem_size, sizeof(elem_size));
        std::memcpy(body.data() + POTR_PAYLOAD_ELEM_HDR_SIZE, text.data(), text.size());
        packet.service_id = 101;
        packet.seq_num = seq_num;
        packet.flags = POTR_FLAG_DATA;
        packet.payload_size = static_cast<uint16_t>(body.size());
        packet.protocol_version = POTR_PROTOCOL_VERSION;
        packet.payload = body.data();
    }
};

} // namespace

class threadRecvWindowRawTest : public Test
{
  protected:
    // [サブ手順 名前=threadRecvWindowRawTest.SetUp]
    void SetUp() override
    {
        current_instance = this;
        now = cplat_monotonic_time{1000, 0};
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.service.service_id = 101;
        ctx.service.type = POTR_TYPE_UNICAST_RAW;
        ctx.global.window_size = kWindowSize;
        ctx.global.max_payload = 64U;
        ctx.global.reorder_timeout.control = POTR_TIME_CONTROL_VALUE;
        ctx.global.reorder_timeout.value = cplat_timespan{0, kReorderTimeoutMs * 1000000};
        ctx.n_path = 2;

        // 通知スレッドを起動せず (ctx.notifications が nullptr)、通知をコールバックへ同期的に渡す。
        ctx.callback = &threadRecvWindowRawTest::onRecvEvent;

        // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));
        // [状態] - 既知のセッションと再送攻撃の検出の窓を持つ、2 経路の unicast_raw の受信者を用意する。
        useServiceSlot();

        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = now;
                    return CPLAT_OK;
                }); // [状態] - cplat_monotonic_time_now() から、テストが進める時刻を返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_fin_pending_reached(_, _))
            .WillByDefault(
                [](const thread_recv_slot *recv_slot, uint32_t *target_out)
                {
                    *target_out = *recv_slot->fin_target_seq;
                    return static_cast<int>(*recv_slot->pending_fin != 0 &&
                                            recv_slot->recv_window->next_seq == *recv_slot->fin_target_seq);
                }); // [状態] - thread_recv_fin_pending_reached() が、製品と同じ条件で判定するように既定動作を設定する。
        // [状態] - thread_recv_slot_deliver_payload_elem() が、接続済みの DATA を配送として記録するように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(_, _))
            .WillByDefault(
                [this](thread_recv_slot *recv_slot, const potr_packet *elem)
                {
                    if (cplat_atomic_load_i32(recv_slot->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
                    {
                        notices.push_back({POTR_EVENT_DATA, recv_slot->peer_id,
                                           std::string(reinterpret_cast<const char *>(elem->payload),
                                                       elem->payload_size)});
                    }
                });
    }
    // [サブ手順終了]

    // [サブ手順 名前=threadRecvWindowRawTest.TearDown]
    void TearDown() override
    {
        potr_internal_window_dispose(&ctx.recv_window);
        potr_internal_window_dispose(&peer.recv_window);
        potr_internal_callback_mutex_dispose(&ctx);
        current_instance = nullptr;
    }
    // [サブ手順終了]

    /** 受信状態のビューを、サービスが持つ受信状態に向ける。 */
    void useServiceSlot()
    {
        ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, kFirstSeq, kWindowSize, 64U));
        ctx.peer_session_known = 1;
        slot = {};
        slot.ctx = &ctx;
        slot.peer_id = POTR_PEER_NA;
        slot.recv_window = &ctx.recv_window;
        slot.peer_session_id = &ctx.peer_session_id;
        slot.peer_session_ts = &ctx.peer_session_ts;
        slot.peer_session_known = &ctx.peer_session_known;
        slot.reorder_pending = &ctx.reorder_pending;
        slot.reorder_nack_num = &ctx.reorder_nack_num;
        slot.reorder_deadline = &ctx.reorder_deadline;
        slot.pending_fin = &ctx.pending_fin;
        slot.fin_target_seq = &ctx.fin_target_seq;
        slot.frag_buf_size = &ctx.frag_buf_size;
        slot.frag_count = &ctx.frag_count;
        slot.frag_compressed = &ctx.frag_compressed;
        slot.health_alive = &ctx.health_alive;
        slot.last_recv_at = &ctx.last_recv_at;
        slot.path_last_recv_at = ctx.path_last_recv_at;
        slot.path_ping_state = ctx.path_ping_state;
        slot.remote_path_ping_state = ctx.remote_path_ping_state;
    }

    // [サブ手順 名前=threadRecvWindowRawTest.UseGroupPeer]
    void UseGroupPeer()
    {
        ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
        ctx.role = POTR_ROLE_MEMBER;
        ctx.is_multi_peer = 1;
        peer.peer_id = 7U;
        peer.active = 1;
        peer.member_id = 3U;
        peer.recv_allocated = 1;
        peer.peer_session_known = 1;
        peer.replay_window.known = 1;
        // [状態] - 既知のセッションと再送攻撃の検出の窓を持つ、unicast_raw_group のピア (ピア ID 7) を用意する。
        // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_init(&peer.recv_window, kFirstSeq, kWindowSize, 64U));
        slot.peer = &peer;
        slot.peer_id = peer.peer_id;
        slot.recv_window = &peer.recv_window;
        slot.peer_session_id = &peer.peer_session_id;
        slot.peer_session_ts = &peer.peer_session_ts;
        slot.peer_session_known = &peer.peer_session_known;
        slot.reorder_pending = &peer.reorder_pending;
        slot.reorder_nack_num = &peer.reorder_nack_num;
        slot.reorder_deadline = &peer.reorder_deadline;
        slot.pending_fin = &peer.pending_fin;
        slot.fin_target_seq = &peer.fin_target_seq;
        slot.frag_buf_size = &peer.frag_buf_size;
        slot.frag_count = &peer.frag_count;
        slot.frag_compressed = &peer.frag_compressed;
        slot.health_alive = &peer.health_alive;
        slot.last_recv_at = &peer.last_recv_at;
        slot.path_last_recv_at = peer.path_last_recv_at;
        slot.path_ping_state = peer.path_ping_state;
        slot.remote_path_ping_state = peer.remote_path_ping_state;
    }
    // [サブ手順終了]

    /** 指定した時間だけ、テストの時刻を進める。 */
    void advanceMs(int64_t milliseconds)
    {
        now.tv_nsec += milliseconds * 1000000;
        now.tv_sec += now.tv_nsec / 1000000000;
        now.tv_nsec %= 1000000000;
    }

    /** 通知のうち、指定した種類の件数を返す。 */
    size_t countEvent(potr_event event) const
    {
        size_t count = 0U;

        for (const Notice &notice : notices)
        {
            if (notice.event == event)
            {
                count++;
            }
        }

        return count;
    }

    static void onRecvEvent(int64_t, potr_peer_id peer_id, potr_event event, const void *, size_t)
    {
        if (current_instance != nullptr)
        {
            current_instance->notices.push_back({event, peer_id, ""});
        }
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    thread_recv_slot slot = {};
    cplat_monotonic_time now = {};
    std::vector<Notice> notices;
    static threadRecvWindowRawTest *current_instance;
};

threadRecvWindowRawTest *threadRecvWindowRawTest::current_instance = nullptr;

// unicast_raw で、別の経路から届いた配信済みの DATA の複製を、切断せずに捨てることの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_F(threadRecvWindowRawTest, unicast_raw_drops_duplicate_from_other_path)
{
    // Arrange
    const DataPacket first(kFirstSeq, "first");      // [状態] - 基点と同じ通番 100 の DATA を用意する。
    const DataPacket second(kFirstSeq + 1U, "next"); // [状態] - 続きの通番 101 の DATA を用意する。
    const std::vector<Notice> expected = {
        {POTR_EVENT_PATH_CONNECTED, POTR_PEER_NA, ""}, {POTR_EVENT_CONNECTED, POTR_PEER_NA, ""},
        {POTR_EVENT_DATA, POTR_PEER_NA, "first"},      {POTR_EVENT_PATH_CONNECTED, POTR_PEER_NA, ""},
        {POTR_EVENT_DATA, POTR_PEER_NA, "next"},
    };

    // Pre-Assert

    // Act
    // [手順] - 通番 100 の DATA を経路 0 で受け付ける。
    (void)thread_recv_window_accept_outer(&slot, &first.packet, 0);
    // [手順] - 同じ通番 100 の複製を経路 1 で受け付ける。
    (void)thread_recv_window_accept_outer(&slot, &first.packet, 1);
    // [手順] - 通番 101 の DATA を経路 0 で受け付ける。
    (void)thread_recv_window_accept_outer(&slot, &second.packet, 0);

    // Assert
    // [確認_正常系] - 通知が、経路 0 の接続、接続、"first"、経路 1 の接続、"next" の順の 5 件であること。(複製の通知と切断がないことの確認)
    EXPECT_EQ(expected, notices);
    EXPECT_EQ(kFirstSeq + 2U, ctx.recv_window.base_seq); // [確認_正常系] - ctx.recv_window.base_seq が 102 であること。
    // [確認_正常系] - ctx.path_last_recv_at[1] が設定済みであること。(複製も経路 1 の生存を示すことの確認)
    EXPECT_TRUE(potr_internal_optional_monotonic_time_is_set(&ctx.path_last_recv_at[1]));
}
// [サブ手順参照 名前=threadRecvWindowRawTest.TearDown]

// unicast_raw_group で、別の経路から届いた配信済みの DATA の複製を、切断せずに捨てることの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_F(threadRecvWindowRawTest, group_drops_duplicate_from_other_path)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawTest.UseGroupPeer]
    // [状態確認] - UseGroupPeer() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(UseGroupPeer());
    const DataPacket first(kFirstSeq, "first");      // [状態] - 基点と同じ通番 100 の DATA を用意する。
    const DataPacket second(kFirstSeq + 1U, "next"); // [状態] - 続きの通番 101 の DATA を用意する。
    const std::vector<Notice> expected = {
        {POTR_EVENT_PATH_CONNECTED, 7U, ""}, {POTR_EVENT_CONNECTED, 7U, ""}, {POTR_EVENT_DATA, 7U, "first"},
        {POTR_EVENT_PATH_CONNECTED, 7U, ""}, {POTR_EVENT_DATA, 7U, "next"},
    };

    // Pre-Assert

    // Act
    // [手順] - 通番 100 の DATA を経路 0 で受け付ける。
    (void)thread_recv_window_accept_outer(&slot, &first.packet, 0);
    // [手順] - 同じ通番 100 の複製を経路 1 で受け付ける。
    (void)thread_recv_window_accept_outer(&slot, &first.packet, 1);
    // [手順] - 通番 101 の DATA を経路 0 で受け付ける。
    (void)thread_recv_window_accept_outer(&slot, &second.packet, 0);

    // Assert
    // [確認_正常系] - 通知が、ピア ID 7 の経路 0 の接続、接続、"first"、経路 1 の接続、"next" の順の 5 件であること。(複製の通知と切断がないことの確認)
    EXPECT_EQ(expected, notices);
    // [確認_正常系] - peer.recv_window.base_seq が 102 であること。
    EXPECT_EQ(kFirstSeq + 2U, peer.recv_window.base_seq);
}
// [サブ手順参照 名前=threadRecvWindowRawTest.TearDown]

// unicast_raw_group で、欠番の待機期限が切れたら、既知のセッションを残し、続きの通番から受信を再開できる状態にすることの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_F(threadRecvWindowRawTest, group_reorder_timeout_keeps_session_and_waits_forward_seq)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawTest.UseGroupPeer]
    // [状態確認] - UseGroupPeer() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(UseGroupPeer());
    const DataPacket first(kFirstSeq, "first");      // [状態] - 基点と同じ通番 100 の DATA を用意する。
    const DataPacket ahead(kFirstSeq + 2U, "ahead"); // [状態] - 通番 101 を飛ばした通番 102 の DATA を用意する。
    (void)thread_recv_window_accept_outer(&slot, &first.packet, 0); // [状態] - 通番 100 の DATA を受け付け済みにする。
    // [状態] - 通番 102 の DATA を受け、欠番 101 の待機を始める。
    (void)thread_recv_window_accept_outer(&slot, &ahead.packet, 0);
    ASSERT_EQ(1, peer.reorder_pending); // [状態確認] - peer.reorder_pending が 1 であること。

    // Pre-Assert

    // Act
    advanceMs(kReorderTimeoutMs - 1);
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 待機期限の 1 ミリ秒前に期限を判定する。
    size_t disconnected_before = countEvent(POTR_EVENT_DISCONNECTED);
    advanceMs(1);
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 待機期限に達した時点で期限を判定する。

    // Assert
    EXPECT_EQ(0U, disconnected_before); // [確認_正常系] - 期限前の DISCONNECTED の通知が 0 件であること。
    EXPECT_EQ(1U, countEvent(POTR_EVENT_DISCONNECTED)); // [確認_正常系] - DISCONNECTED の通知が 1 件であること。
    EXPECT_EQ(1, peer.peer_session_known);              // [確認_正常系] - peer.peer_session_known が 1 であること。
    EXPECT_EQ(1, peer.replay_window.known);             // [確認_正常系] - peer.replay_window.known が 1 であること。
    // [確認_正常系] - peer.recv_rebase が POTR_INTERNAL_RECV_REBASE_FORWARD であること。
    EXPECT_EQ(POTR_INTERNAL_RECV_REBASE_FORWARD, peer.recv_rebase);
    // [確認_正常系] - peer.recv_window.base_seq が 103 であること。(届いていた通番 102 の次から再開することの確認)
    EXPECT_EQ(kFirstSeq + 3U, peer.recv_window.base_seq);
    // [確認_正常系] - peer.last_recv_at が設定済みであること。(次の受信がなければ期限切れにできることの確認)
    EXPECT_TRUE(potr_internal_optional_monotonic_time_is_set(&peer.last_recv_at));
}
// [サブ手順参照 名前=threadRecvWindowRawTest.TearDown]

// unicast_raw では、欠番の待機期限が切れたら、これまでどおりセッションを未知に戻すことの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_F(threadRecvWindowRawTest, unicast_raw_reorder_timeout_forgets_session_as_before)
{
    // Arrange
    const DataPacket first(kFirstSeq, "first");      // [状態] - 基点と同じ通番 100 の DATA を用意する。
    const DataPacket ahead(kFirstSeq + 2U, "ahead"); // [状態] - 通番 101 を飛ばした通番 102 の DATA を用意する。
    (void)thread_recv_window_accept_outer(&slot, &first.packet, 0); // [状態] - 通番 100 の DATA を受け付け済みにする。
    // [状態] - 通番 102 の DATA を受け、欠番 101 の待機を始める。
    (void)thread_recv_window_accept_outer(&slot, &ahead.packet, 0);

    // Pre-Assert

    // Act
    advanceMs(kReorderTimeoutMs);
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 待機期限に達した時点で期限を判定する。

    // Assert
    EXPECT_EQ(1U, countEvent(POTR_EVENT_DISCONNECTED)); // [確認_正常系] - DISCONNECTED の通知が 1 件であること。
    EXPECT_EQ(0, ctx.peer_session_known);               // [確認_正常系] - ctx.peer_session_known が 0 であること。
}
// [サブ手順参照 名前=threadRecvWindowRawTest.TearDown]

// unicast_raw_group で、FIN を保留したまま欠番の待機期限が切れたら、欠番による切断ではなく FIN として終えることの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_F(threadRecvWindowRawTest, group_reorder_timeout_fires_pending_fin)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawTest.UseGroupPeer]
    // [状態確認] - UseGroupPeer() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(UseGroupPeer());
    const DataPacket first(kFirstSeq, "first");      // [状態] - 基点と同じ通番 100 の DATA を用意する。
    const DataPacket ahead(kFirstSeq + 2U, "ahead"); // [状態] - 通番 101 を飛ばした通番 102 の DATA を用意する。
    (void)thread_recv_window_accept_outer(&slot, &first.packet, 0); // [状態] - 通番 100 の DATA を受け付け済みにする。
    // [状態] - 通番 102 の DATA を受け、欠番 101 の待機を始める。
    (void)thread_recv_window_accept_outer(&slot, &ahead.packet, 0);
    peer.pending_fin = 1;
    peer.fin_target_seq = kFirstSeq + 3U; // [状態] - 目標通番 103 の FIN を保留中にする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - thread_recv_fin_fire() が slot と目標通番 103 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, thread_recv_fin_fire(&slot, kFirstSeq + 3U))
        .Times(1);

    // Act
    advanceMs(kReorderTimeoutMs);
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 待機期限に達した時点で期限を判定する。

    // Assert
    // [確認_正常系] - peer.recv_rebase が POTR_INTERNAL_RECV_REBASE_NONE であること。(欠番による切断の処理へ進まないことの確認)
    EXPECT_EQ(POTR_INTERNAL_RECV_REBASE_NONE, peer.recv_rebase);
}
// [サブ手順参照 名前=threadRecvWindowRawTest.TearDown]

namespace
{

/** RAW の通信種別と、テスト名に使う名前。 */
struct RawTypeParam
{
    const char *name;
    potr_type type;
    int is_group; /**< GROUP のピアの受信状態を使うなら 1。 */
};

void PrintTo(const RawTypeParam &, std::ostream *);
void PrintTo(const RawTypeParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", is_group: " << p.is_group;
}

/** テスト名に、通信種別の名前を使う。 */
std::string rawTypeName(const TestParamInfo<RawTypeParam> &param_info)
{
    return param_info.param.name;
}

} // namespace

class threadRecvWindowRawTypeTest : public threadRecvWindowRawTest, public WithParamInterface<RawTypeParam>
{
  protected:
    // [サブ手順 名前=threadRecvWindowRawTypeTest.UseParamType]
    void UseParamType()
    {
        if (GetParam().is_group != 0)
        {
            // [サブ手順参照 名前=threadRecvWindowRawTest.UseGroupPeer]
            // [状態確認] - UseGroupPeer() で致命的な失敗が起きないこと。
            ASSERT_NO_FATAL_FAILURE(UseGroupPeer());
        }

        ctx.service.type = GetParam().type; // [状態] - 通信種別を param.type にする。
    }
    // [サブ手順終了]

    /** 通知された DATA の内容を、届いた順に返す。 */
    std::vector<std::string> payloads() const
    {
        std::vector<std::string> result;

        for (const Notice &notice : notices)
        {
            if (notice.event == POTR_EVENT_DATA)
            {
                result.push_back(notice.payload);
            }
        }

        return result;
    }

    /** 受信スレッドと同じ順序で、セッションの採用の判定と DATA の受け付けを行い、採用の判定の結果を返す。 */
    int receive(DataPacket &data, uint32_t session_id, int path_idx)
    {
        int adopted;

        data.packet.session_id = session_id;
        adopted = thread_recv_session_adopt(&slot, &data.packet);
        if (adopted != 0)
        {
            (void)thread_recv_window_accept_outer(&slot, &data.packet, path_idx);
        }

        return adopted;
    }
};

// RAW の 4 種で、通番の一巡をまたいでも正しい DATA を受け取り続け、各 DATA の複製だけを切断せずに捨てることの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowRawTypeTest, drops_only_duplicates_across_seq_wraparound)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawTypeTest.UseParamType]
    // [状態確認] - UseParamType() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(UseParamType());
    // [状態] - 受信ウィンドウの基点を、一巡の 2 つ手前の UINT32_MAX - 1 にする。
    potr_internal_window_recv_reset(slot.recv_window, UINT32_MAX - 1U);

    // Pre-Assert

    // Act
    // [手順] - 通番 UINT32_MAX - 1 から 2 までの 5 件の DATA を、それぞれ経路 0 と、複製として経路 1 で受け付ける。
    uint32_t seq = UINT32_MAX - 1U;
    for (int i = 0; i < 5; i++)
    {
        const DataPacket data(seq, "d" + std::to_string(i));
        (void)thread_recv_window_accept_outer(&slot, &data.packet, 0);
        (void)thread_recv_window_accept_outer(&slot, &data.packet, 1);
        seq++;
    }

    // Assert
    // [確認_正常系] - payloads() の戻り値が、複製を含まない "d0" から "d4" の 5 件であること。
    EXPECT_EQ(std::vector<std::string>({"d0", "d1", "d2", "d3", "d4"}), payloads());
    // [確認_正常系] - countEvent() の POTR_EVENT_DISCONNECTED の件数が 0 であること。
    EXPECT_EQ(0U, countEvent(POTR_EVENT_DISCONNECTED));
    EXPECT_EQ(3U, slot.recv_window->base_seq); // [確認_正常系] - slot.recv_window->base_seq が 3 であること。
}
// [サブ手順参照 名前=threadRecvWindowRawTest.TearDown]

// RAW の 4 種で、複数の経路の順序の入れ替わりで先の通番が届いた後に、欠けていた通番の DATA を捨てずに並べ直すことの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowRawTypeTest, accepts_missing_seq_while_waiting_for_reorder)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawTypeTest.UseParamType]
    // [状態確認] - UseParamType() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(UseParamType());
    const DataPacket first(kFirstSeq, "first");      // [状態] - 基点と同じ通番 100 の DATA を用意する。
    const DataPacket second(kFirstSeq + 1U, "next"); // [状態] - 通番 101 の DATA を用意する。

    // Pre-Assert

    // Act
    // [手順] - 通番 101 の DATA を経路 0 で受け付ける。
    (void)thread_recv_window_accept_outer(&slot, &second.packet, 0);
    // [手順] - 遅れて届いた通番 100 の DATA を経路 1 で受け付ける。
    (void)thread_recv_window_accept_outer(&slot, &first.packet, 1);

    // Assert
    // [確認_正常系] - payloads() の戻り値が "first"、"next" の順の 2 件であること。
    EXPECT_EQ(std::vector<std::string>({"first", "next"}), payloads());
    // [確認_正常系] - countEvent() の POTR_EVENT_DISCONNECTED の件数が 0 であること。
    EXPECT_EQ(0U, countEvent(POTR_EVENT_DISCONNECTED));
}
// [サブ手順参照 名前=threadRecvWindowRawTest.TearDown]

INSTANTIATE_TEST_SUITE_P(RawTypes, threadRecvWindowRawTypeTest,
                         Values(RawTypeParam{"unicast_raw", POTR_TYPE_UNICAST_RAW, 0},
                                RawTypeParam{"multicast_raw", POTR_TYPE_MULTICAST_RAW, 0},
                                RawTypeParam{"broadcast_raw", POTR_TYPE_BROADCAST_RAW, 0},
                                RawTypeParam{"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP, 1}),
                         rawTypeName);

/** 片方向の RAW の 3 種。GROUP はセッションの採用を受信スレッドで行うため、含めない。 */
class threadRecvWindowRawOnewayTest : public threadRecvWindowRawTypeTest
{
};

// 片方向の RAW の 3 種で、再起動した送信者の通番が基点より前から始まっても、最初の DATA から受け取ることの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowRawOnewayTest, accepts_restarted_sender_from_first_seq)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawTypeTest.UseParamType]
    // [状態確認] - UseParamType() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(UseParamType());
    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    ctx.peer_session_id = 10U; // [状態] - セッション 10 の、基点が 100 の受信状態にする。
    DataPacket old_data(kFirstSeq, "old");
    DataPacket new_first(0U, "new0");
    DataPacket new_second(1U, "new1");
    DataPacket old_late(kFirstSeq + 1U, "old_late");

    // Pre-Assert

    // Act
    (void)receive(old_data, 10U, 0); // [手順] - セッション 10 の通番 100 の DATA を受信する。
    // [手順] - 再起動した送信者の、識別子が大きいセッション 11 の通番 0 の DATA を受信する。
    int first_adopted = receive(new_first, 11U, 1);
    int late_adopted = receive(old_late, 10U, 0); // [手順] - 遅れて届いた、前のセッション 10 の DATA を受信する。
    int second_adopted = receive(new_second, 11U, 0); // [手順] - セッション 11 の続きの通番 1 の DATA を受信する。

    // Assert
    EXPECT_EQ(1, first_adopted);  // [確認_正常系] - 新しいセッションの採用の判定が 1 (採用) であること。
    EXPECT_EQ(0, late_adopted);   // [確認_正常系] - 前のセッションの採用の判定が 0 (破棄) であること。
    EXPECT_EQ(1, second_adopted); // [確認_正常系] - 続きの DATA の採用の判定が 1 (採用) であること。
    // [確認_正常系] - payloads() の戻り値が "old"、"new0"、"new1" の 3 件であること。
    EXPECT_EQ(std::vector<std::string>({"old", "new0", "new1"}), payloads());
}
// [サブ手順参照 名前=threadRecvWindowRawTest.TearDown]

// 片方向の RAW の 3 種で、セッションが未知のときに届いた途中の通番から受け取り、以前の基点より前でも捨てないことの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowRawOnewayTest, accepts_from_middle_of_unknown_session)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawTypeTest.UseParamType]
    // [状態確認] - UseParamType() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(UseParamType());
    // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
    porter_test_owned_lock window_lock(&ctx.send_window_mutex);
    ctx.peer_session_known = 0;
    // [状態] - セッションが未知で、以前の受信による基点 5000 が残る受信状態にする。
    potr_internal_window_recv_reset(&ctx.recv_window, 5000U);
    DataPacket middle(40U, "seq40");
    DataPacket next(41U, "seq41");

    // Pre-Assert

    // Act
    (void)receive(middle, 10U, 0); // [手順] - 途中の通番 40 の DATA を受信する。
    (void)receive(middle, 10U, 1); // [手順] - 同じ通番 40 の複製を、別の経路で受信する。
    (void)receive(next, 10U, 0);   // [手順] - 続きの通番 41 の DATA を受信する。

    // Assert
    // [確認_正常系] - payloads() の戻り値が "seq40"、"seq41" の 2 件であること。
    EXPECT_EQ(std::vector<std::string>({"seq40", "seq41"}), payloads());
    // [確認_正常系] - countEvent() の POTR_EVENT_DISCONNECTED の件数が 0 であること。
    EXPECT_EQ(0U, countEvent(POTR_EVENT_DISCONNECTED));
}
// [サブ手順参照 名前=threadRecvWindowRawTest.TearDown]

INSTANTIATE_TEST_SUITE_P(RawTypes, threadRecvWindowRawOnewayTest,
                         Values(RawTypeParam{"unicast_raw", POTR_TYPE_UNICAST_RAW, 0},
                                RawTypeParam{"multicast_raw", POTR_TYPE_MULTICAST_RAW, 0},
                                RawTypeParam{"broadcast_raw", POTR_TYPE_BROADCAST_RAW, 0}),
                         rawTypeName);

/** 欠番の待機中に遅れて届く PING の通番を、パラメーターとする。 */
class threadRecvWindowGroupOldPingTest : public threadRecvWindowRawTest, public WithParamInterface<uint32_t>
{
};

// unicast_raw_group で、欠番の待機中に遅れて届いた古い PING が、待機を取り消さず、期限も延ばさないことの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowGroupOldPingTest, keeps_reorder_deadline)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawTest.UseGroupPeer]
    // [状態確認] - UseGroupPeer() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(UseGroupPeer());
    const DataPacket first(kFirstSeq, "first");
    const DataPacket ahead(kFirstSeq + 2U, "ahead");
    potr_packet old_ping = {};
    old_ping.flags = POTR_FLAG_PING;
    old_ping.seq_num = GetParam();
    // [状態] - 通番 100 の DATA を受け取った後、通番 101 が欠けたまま通番 102 の DATA が届き、欠番の待機中にする。
    (void)thread_recv_window_accept_outer(&slot, &first.packet, 0);
    (void)thread_recv_window_accept_outer(&slot, &ahead.packet, 0);
    ASSERT_EQ(1, peer.reorder_pending); // [状態確認] - peer.reorder_pending が 1 であること。

    // Pre-Assert

    // Act
    advanceMs(kReorderTimeoutMs - 1);
    // [手順] - 待機期限の 1 ミリ秒前に、通番が param の PING を処理する。
    thread_recv_window_scan_ping_gap(&slot, &old_ping);
    int pending_after_ping = peer.reorder_pending;
    advanceMs(1);
    thread_recv_window_check_reorder_timeout(&slot); // [手順] - 最初に決まった待機期限の時刻に、期限を判定する。

    // Assert
    EXPECT_EQ(1, pending_after_ping); // [確認_正常系] - 古い PING の後の peer.reorder_pending が 1 のままであること。
    // [確認_正常系] - countEvent() の POTR_EVENT_DISCONNECTED の件数が 1 であること。
    EXPECT_EQ(1U, countEvent(POTR_EVENT_DISCONNECTED));
}
// [サブ手順参照 名前=threadRecvWindowRawTest.TearDown]

INSTANTIATE_TEST_SUITE_P(PingSeqs, threadRecvWindowGroupOldPingTest,
                         Values(kFirstSeq + 1U, kFirstSeq, kFirstSeq - 1U, kFirstSeq - 1000U));

// unicast_raw_group で、PING の通番が受信ウィンドウの大きさより先でも欠番として待ち、期限の後に切断することの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_F(threadRecvWindowRawTest, group_detects_gap_from_ping_beyond_window)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawTest.UseGroupPeer]
    // [状態確認] - UseGroupPeer() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(UseGroupPeer());
    const DataPacket first(kFirstSeq, "first");
    const DataPacket resumed(kFirstSeq + 100U, "resumed");
    potr_packet ping = {};
    ping.flags = POTR_FLAG_PING;
    ping.seq_num = kFirstSeq + 100U;
    // [状態] - 通番 100 の DATA を受け取り、次の通番が 200 の PING (その間の 99 件が届いていない) を用意する。
    (void)thread_recv_window_accept_outer(&slot, &first.packet, 0);

    // Pre-Assert

    // Act
    thread_recv_window_scan_ping_gap(&slot, &ping); // [手順] - PING を処理する。
    size_t disconnected_before_deadline = countEvent(POTR_EVENT_DISCONNECTED);
    advanceMs(kReorderTimeoutMs);
    thread_recv_window_scan_ping_gap(&slot, &ping); // [手順] - 待機期限の時刻に、同じ通番の次の PING を処理する。
    size_t disconnected_at_deadline = countEvent(POTR_EVENT_DISCONNECTED);
    (void)thread_recv_window_accept_outer(&slot, &resumed.packet, 0); // [手順] - 続きの通番 200 の DATA を受け付ける。

    // Assert
    EXPECT_EQ(0U, disconnected_before_deadline); // [確認_正常系] - 期限の前の切断の通知が 0 件であること。
    EXPECT_EQ(1U, disconnected_at_deadline);     // [確認_正常系] - 期限の時点の切断の通知が 1 件であること。
    // [確認_正常系] - countEvent() の POTR_EVENT_DISCONNECTED の件数が 1 のままであること。(再開で切断を重ねないことの確認)
    EXPECT_EQ(1U, countEvent(POTR_EVENT_DISCONNECTED));
    // [確認_正常系] - notices の最後の要素が、続きの DATA の "resumed" であること。
    EXPECT_EQ((Notice{POTR_EVENT_DATA, 7U, "resumed"}), notices.back());
}
// [サブ手順参照 名前=threadRecvWindowRawTest.TearDown]
