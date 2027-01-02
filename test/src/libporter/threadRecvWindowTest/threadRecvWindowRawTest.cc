/**
 *******************************************************************************
 *  @file           threadRecvWindowRawTest.cc
 *  @brief          RAW の受信ウィンドウについて、複製の排除、通番の一巡、セッションの採用を検証します。
 *
 *  片方向の RAW (unicast_raw) と GROUP の RAW (unicast_raw_group) は、同じ関数で受信ウィンドウを扱います。
 *
 *******************************************************************************
 */
#include "threadRecvWindowRawFixture.h"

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
    int late_adopted = receive(old_late, 10U, 0);     // [手順] - 遅れて届いた、前のセッション 10 の DATA を受信する。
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
