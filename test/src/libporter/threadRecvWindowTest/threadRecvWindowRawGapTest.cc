/**
 *******************************************************************************
 *  @file           threadRecvWindowRawGapTest.cc
 *  @brief          RAW の追い越しへの待ち合わせと、届かない欠番を飛ばす処理を、入力と通知の順で検証します (AC-10)。
 *
 *  通知の順は、次の語を空白で区切った文字列で表します。
 *  D は切断、C は接続、数字は DATA の番号、| は時刻を進めて待つ期限を判定した時点、F は FIN の発火です。
 *  経路ごとの通知を含める場合は、d0 が経路 0 の切断、c0 が経路 0 の接続です。
 *
 *******************************************************************************
 */
#include "threadRecvWindowRawFixture.h"
extern "C"
{
#include "thread_recv_health.h"
}
#include <tuple>

namespace
{

/** 入力の種類です。 */
enum class Op
{
    Data,      /**< number 番の DATA を、path の経路で受信する。 */
    Ping,      /**< 次に割り当てる番号が number の PING を、path の経路で受信する。 */
    Fin,       /**< number 番の手前までを目標とする FIN を保留する。 */
    Wait,      /**< number ミリ秒だけ時刻を進め、待つ期限を判定する。 */
    Health,    /**< number ミリ秒だけ時刻を進め、監視の期限を判定する。 */
    NewSession /**< より新しいセッションの、番号が number の DATA を、path の経路で受信する。 */
};

struct Step
{
    Op op;
    int number;
    int path;
};

Step data(int number, int path = 0)
{
    return {Op::Data, number, path};
}

Step ping(int number, int path = 0)
{
    return {Op::Ping, number, path};
}

Step fin(int number, int path = 0)
{
    return {Op::Fin, number, path};
}

Step wait(int milliseconds)
{
    return {Op::Wait, milliseconds, 0};
}

/** 10 番まで受け取った状態からの入力と、期待する通知の順の組です。受信ウィンドウは 8 個、待つ時間は 50 ミリ秒です。 */
struct GapCase
{
    const char *name;
    std::vector<Step> steps;
    const char *expected;
};

void PrintTo(const GapCase &, std::ostream *);
void PrintTo(const GapCase &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", expected: \"" << p.expected << "\"";
}

/** RAW の通信種別です。 */
struct GapType
{
    const char *name;
    potr_type type;
    int is_group; /**< GROUP のピアの受信状態を使うなら 1。 */
};

void PrintTo(const GapType &, std::ostream *);
void PrintTo(const GapType &p, std::ostream *os)
{
    *os << p.name;
}

const GapType kGapTypes[] = {{"unicast_raw", POTR_TYPE_UNICAST_RAW, 0},
                             {"multicast_raw", POTR_TYPE_MULTICAST_RAW, 0},
                             {"broadcast_raw", POTR_TYPE_BROADCAST_RAW, 0},
                             {"unicast_raw_group", POTR_TYPE_UNICAST_RAW_GROUP, 1}};

} // namespace

class threadRecvWindowRawGapTest : public threadRecvWindowRawTest
{
  protected:
    // [サブ手順 名前=threadRecvWindowRawGapTest.startFromTen]
    // 通信種別と 10 番の通番を決め、10 番の DATA を、n_paths 本の経路で受け取った状態にする。
    void startFromTen(const GapType &type, uint32_t seq_of_ten, int n_paths)
    {
        delegate_real_cplat_local_lock_create(&ctx.peers_mutex);
        delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);
        ctx.peers = &peer;
        ctx.max_peers = 1;

        if (type.is_group != 0)
        {
            // [サブ手順参照 名前=threadRecvWindowRawTest.UseGroupPeer]
            // [状態確認] - UseGroupPeer() で致命的な失敗が起きないこと。
            ASSERT_NO_FATAL_FAILURE(UseGroupPeer());
            peer.is_fixed = 1;
            peer.dest_addr[0].address = 1U;
            peer.dest_addr[1].address = 2U;
        }

        ctx.service.type = type.type;
        ctx.peer_session_id = 10U;
        base_seq = seq_of_ten;

        // [状態] - FIN の発火を記録し、受信の状態を終えるように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_fin_fire(_, _))
            .WillByDefault(
                [this](thread_recv_slot *fired, uint32_t)
                {
                    notices.push_back({POTR_EVENT_ERROR, 0U, "F"});
                    *fired->pending_fin = 0;
                    fired->peer = nullptr;
                });

        // [状態] - 監視の処理が組み立てるビューを、fixture のビューと同じにするように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_slot_init_peer(_, _, _))
            .WillByDefault([this](thread_recv_slot *out, potr_context *, potr_internal_peer_context *)
                           { *out = slot; });

        // [状態] - potr_internal_recv_release_held() が、fixture のビューの DATA を渡し終えるように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_recv_release_held(_, _))
            .WillByDefault([this](potr_context *, potr_internal_peer_context *)
                           { thread_recv_window_release_held(&slot); });
        potr_internal_window_recv_reset(slot.recv_window, base_seq);

        for (int path = 0; path < n_paths; path++)
        {
            apply(data(10, path));
        } // [状態] - 10 番の DATA を、n_paths 本の経路で受け取る。

        notices.clear();
    }
    // [サブ手順終了]

    // [サブ手順 名前=threadRecvWindowRawGapTest.TearDown]
    void TearDown() override
    {
        // [サブ手順参照 名前=threadRecvWindowRawTest.TearDown]
        threadRecvWindowRawTest::TearDown();
        delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
        delegate_real_cplat_local_lock_dispose(ctx.peers_mutex);
    }
    // [サブ手順終了]

    /** すべての経路のソケットを開いていない状態にする。届いているパケットが残っていないため、期限の時点で切断と判定される。 */
    void closeSockets()
    {
        for (cplat_socket &sock : ctx.sock)
        {
            sock = CPLAT_INVALID_SOCKET;
        }
    }

    uint32_t seqOf(int number) const
    {
        return base_seq + static_cast<uint32_t>(number) - 10U;
    }

    /** 1 つの入力を、受信スレッドと同じ順で処理する。 */
    void apply(const Step &step)
    {
        switch (step.op)
        {
        case Op::Data:
        {
            const DataPacket packet(seqOf(step.number), std::to_string(step.number));
            (void)thread_recv_window_accept_outer(&slot, &packet.packet, step.path);
            break;
        }
        case Op::Ping:
        {
            potr_packet packet = {};
            packet.flags = POTR_FLAG_PING;
            packet.seq_num = seqOf(step.number);
            (void)thread_recv_update_path_health(&slot, step.path);
            thread_recv_sync_path_state(&slot);
            thread_recv_window_scan_ping_gap(&slot, &packet, step.path);
            break;
        }
        case Op::Fin:
            *slot.pending_fin = 1;
            *slot.fin_target_seq = seqOf(step.number);
            thread_recv_window_wait_fin_target(&slot, step.path);
            break;
        case Op::Wait:
            advanceMs(step.number);
            notices.push_back({POTR_EVENT_ERROR, 0U, "|"});
            thread_recv_window_check_reorder_timeout(&slot);
            break;
        case Op::Health:
            advanceMs(step.number);
            if (slot.peer != nullptr)
            {
                thread_recv_health_check_peers(&ctx);
            }
            else
            {
                thread_recv_health_check_service(&slot);
            }

            break;
        case Op::NewSession:
        default:
        {
            DataPacket packet(static_cast<uint32_t>(step.number), "n" + std::to_string(step.number));
            packet.packet.session_id = ctx.peer_session_id + 1U;

            if (thread_recv_session_adopt(&slot, &packet.packet) != 0)
            {
                (void)thread_recv_window_accept_outer(&slot, &packet.packet, step.path);
            }

            break;
        }
        }
    }

    // [サブ手順 名前=threadRecvWindowRawGapTest.run]
    // 入力を順に処理し、通知の順を文字列で返す。
    std::string run(const std::vector<Step> &steps, bool with_paths)
    {
        for (const Step &step : steps)
        {
            apply(step); // [手順] - 入力を 1 つ処理する。
        }

        return log(with_paths);
    }
    // [サブ手順終了]

    std::string log(bool with_paths) const
    {
        std::string text;

        for (const Notice &notice : notices)
        {
            std::string token = notice.payload;

            if (notice.event == POTR_EVENT_CONNECTED)
            {
                token = "C";
            }
            else if (notice.event == POTR_EVENT_DISCONNECTED)
            {
                token = "D";
            }
            else if (notice.event == POTR_EVENT_PATH_CONNECTED || notice.event == POTR_EVENT_PATH_DISCONNECTED)
            {
                if (!with_paths)
                {
                    continue;
                }

                token = ((notice.event == POTR_EVENT_PATH_CONNECTED) ? "c" : "d") + std::to_string(notice.path);
            }

            text += (text.empty() ? "" : " ") + token;
        }

        return text;
    }

    uint32_t base_seq = 0U;
    uint32_t _pad_base_seq = 0U; /**< 8 [byte] アラインメント用の明示パディング。 */
};

/** 通信種別、10 番の通番、入力と通知の組です。 */
class threadRecvWindowRawGapCaseTest : public threadRecvWindowRawGapTest,
                                       public WithParamInterface<std::tuple<GapType, uint32_t, GapCase>>
{
};

// RAW の 4 種で、欠番を待ち、届かない欠番だけを飛ばして、欠落の位置で切断と接続を通知することの確認 (AC-10)
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowRawGapCaseTest, notifies_loss_at_its_position)
{
    // Arrange
    const GapCase &param = std::get<2>(GetParam());

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(std::get<0>(GetParam()), std::get<1>(GetParam()), 1));
    const potr_internal_replay_window replay_before = peer.replay_window;

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string actual = run(param.steps, false);

    // Assert
    EXPECT_EQ(param.expected, actual); // [確認_正常系] - 通知の順が param.expected と一致すること。

    // [確認_正常系] - セッションが既知のままであること。
    EXPECT_EQ(1, *slot.peer_session_known);

    // [確認_正常系] - 再送攻撃の検出の窓が変わらないこと。
    EXPECT_EQ(0, std::memcmp(&replay_before, &peer.replay_window, sizeof(replay_before)));
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown]

namespace
{

const GapCase kGapCases[] = {
    {"arrives_in_time", {data(12), wait(49), data(11)}, "| 11 12"},
    {"one_missing", {data(12), data(13), wait(49), wait(1)}, "| | D C 12 13"},
    {"two_separate", {data(12), data(13), data(15), wait(50), wait(49), wait(1)}, "| D C 12 13 | | D C 15"},
    {"second_arrives", {data(12), data(13), data(15), wait(10), data(14), wait(40)}, "| | D C 12 13 14 15"},
    {"two_consecutive", {data(13), wait(50)}, "| D C 13"},
    {"first_of_two_arrives", {data(13), wait(10), data(11), wait(49), wait(1)}, "| 11 | | D C 13"},
    {"late_packet_is_dropped", {data(12), wait(50), data(11), data(13)}, "| D C 12 13"},
    {"deadline_kept_while_receiving",
     {data(12), wait(20), data(13), wait(20), data(14), wait(10)},
     "| | | D C 12 13 14"},
    {"window_full_by_one",
     {data(12), data(13), data(14), data(15), data(16), data(17), data(18), wait(10), data(19)},
     "| D C 12 13 14 15 16 17 18 19"},
    {"window_full_and_next_gap",
     {data(12), data(13), data(14), wait(10), data(22), wait(49), wait(1)},
     "| D C 12 13 14 | | D C 22"},
    {"window_full_keeps_deadline",
     {data(15), wait(10), data(20), wait(39), wait(1), wait(49), wait(1)},
     "| | | D C 15 | | D C 20"},
    {"far_ahead", {data(100), wait(49), wait(1)}, "| | D C 100"},
    {"far_ahead_and_oldest_arrives", {data(100), wait(10), data(93), wait(50)}, "| D C 93 | D C 100"},
    {"far_ahead_twice", {data(12), wait(10), data(100), wait(50), data(200), wait(50)}, "| D C 12 | D C 100 | D C 200"},
    {"ping_arrives_in_time", {ping(13), wait(49), data(11), data(12)}, "| 11 12"},
    {"ping_tail_loss", {ping(13), wait(49), wait(1), data(13)}, "| | D C 13"},
    {"ping_tail_loss_and_more", {ping(13), wait(50), data(14), wait(50)}, "| D C | 14"},
    {"ping_beyond_window", {ping(110), wait(49), ping(110), wait(1), data(110)}, "| | D C 110"},
    {"ping_and_held_data", {data(12), ping(14), wait(50), wait(50)}, "| D C 12 | D C"},
    {"old_ping_is_ignored", {data(12), ping(11), ping(10), wait(49), ping(9), wait(1)}, "| | D C 12"},
    {"fin_after_reorder", {data(12), data(13), fin(14), wait(49), data(11)}, "| 11 12 13 F"},
    {"fin_after_gap", {data(12), data(13), fin(14), wait(50)}, "| D C 12 13 F"},
    {"fin_tail_arrives", {fin(12), wait(49), data(11)}, "| 11 F"},
    {"fin_tail_loss", {fin(12), wait(49), wait(1)}, "| | D C F"},
    {"fin_and_two_losses", {data(12), fin(14), wait(50), wait(49), wait(1)}, "| D C 12 | | D C F"},
    {"fin_keeps_deadline", {ping(12), wait(30), fin(13), wait(20)}, "| | D C F"},
    {"fin_after_notified_tail", {ping(12), wait(50), fin(13), wait(50)}, "| D C | F"},
};

} // namespace

INSTANTIATE_TEST_SUITE_P(RawTypes, threadRecvWindowRawGapCaseTest,
                         Combine(ValuesIn(kGapTypes), Values(1000U, UINT32_MAX - 1U), ValuesIn(kGapCases)),
                         [](const TestParamInfo<std::tuple<GapType, uint32_t, GapCase>> &param_info)
                         {
                             return std::string(std::get<2>(param_info.param).name) + "_" +
                                    std::get<0>(param_info.param).name +
                                    ((std::get<1>(param_info.param) == 1000U) ? "" : "_wraparound");
                         });

/** 通信種別ごとに、待つ時間と経路の扱いを確かめます。 */
class threadRecvWindowRawGapTypeTest : public threadRecvWindowRawGapTest, public WithParamInterface<GapType>
{
};

// RAW の 4 種で、待つ時間が 0 なら、欠番を見つけた時点で飛ばすことの確認 (AC-10)
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowRawGapTypeTest, zero_wait_skips_immediately)
{
    // Arrange
    ctx.reorder_wait = cplat_timespan{0, 0}; // [状態] - 待つ時間を 0 にする。

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(GetParam(), 1000U, 1));

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string actual = run({data(12), data(11), data(13), ping(15), data(15), fin(17)}, false);

    // Assert
    // [確認_正常系] - 11 番の欠落の位置で切断と接続を通知し、遅れた 11 番を捨て、PING が示した 14 番と、FIN が示した 16 番の欠落も、直ちに通知すること。
    EXPECT_EQ("D C 12 13 D C 15 D C F", actual);
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown]

// RAW の 4 種で、2 つの経路のうち片方だけで欠けた DATA を失わず、切断も通知しないことの確認 (AC-10)
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowRawGapTypeTest, loss_on_one_path_is_not_notified)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(GetParam(), 1000U, 2));

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string actual = run({data(12, 0), wait(5), data(11, 1), data(12, 1), data(13, 1), data(13, 0)}, true);

    // Assert
    // [確認_正常系] - 経路 0 で欠けた 11 番を経路 1 から受け取り、切断なしで順に渡すこと。
    EXPECT_EQ("| 11 12 13", actual);
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown]

// RAW の 4 種で、欠落の後に接続を通知する経路が、待たせていた DATA を受け取った経路であることの確認 (AC-10)
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowRawGapTypeTest, connects_paths_that_received_held_data)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(GetParam(), 1000U, 2));

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string one_path = run({data(12, 1), wait(50), data(13, 0)}, true);
    notices.clear();

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string both_paths = run({data(15, 0), data(15, 1), wait(50)}, true);
    notices.clear();

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string ping_path = run({ping(17, 1), wait(50), data(17, 0)}, true);
    notices.clear();

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string fin_path = run({fin(19, 1), wait(50)}, true);

    // Assert
    // [確認_正常系] - 経路 1 だけが受け取った場合は、経路 1 を接続し、経路 0 を次の受信で接続すること。
    EXPECT_EQ("| d0 d1 D c1 C 12 c0 13", one_path);
    EXPECT_EQ("| d0 d1 D c0 c1 C 15", both_paths); // [確認_正常系] - 両方の経路が受け取った場合は、両方を接続すること。

    // [確認_正常系] - PING で分かった末尾の欠落では、PING を受けた経路 1 を接続すること。
    EXPECT_EQ("| d0 d1 D c1 C c0 17", ping_path);

    // [確認_正常系] - FIN で分かった末尾の欠落では、FIN を受けた経路 1 を接続してから、FIN を発火すること。
    EXPECT_EQ("| d0 d1 D c1 C F", fin_path);
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown]

// RAW の 4 種で、待つ間に監視の期限が切れた経路を、欠落の後に接続へ戻さないことの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowRawGapTypeTest, expired_path_is_not_reconnected)
{
    // Arrange
    closeSockets(); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    ctx.reorder_wait = cplat_timespan{0, 150000000};
    ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_timeout.value = cplat_timespan{0, 100000000}; // [状態] - 待つ時間を 150、監視の期限を 100 ミリ秒とする。

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(GetParam(), 1000U, 2));

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string actual =
        run({data(12, 1), data(13, 1), wait(60), ping(11, 0), {Op::Health, 40, 0}, wait(50), data(14, 0)}, true);

    // Assert
    // [確認_正常系] - 期限が切れた経路 1 の切断の後、欠落の位置で経路 0 だけを接続し、待たせていた DATA を渡すこと。
    EXPECT_EQ("| d1 | d0 D c0 C 12 13 14", actual);
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown]

// RAW の 4 種で、監視の期限切れの前に、待たせていた DATA を渡し終えることの確認 (AC-10)
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowRawGapTypeTest, held_data_is_delivered_before_health_timeout)
{
    // Arrange
    closeSockets(); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    ctx.reorder_wait = cplat_timespan{1, 0};
    ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;

    // [状態] - 待つ時間を 1 秒、監視の期限を 100 ミリ秒とする。
    ctx.health_timeout.value = cplat_timespan{0, 100000000};

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(GetParam(), 1000U, 1));

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string before = run({data(12), data(13), data(15), ping(17), {Op::Health, 99, 0}}, false);

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string after = run({{Op::Health, 1, 0}}, false);

    // Assert
    EXPECT_EQ("", before); // [確認_正常系] - 監視の期限の前は、何も通知しないこと。

    // [確認_正常系] - 監視の期限で、2 か所の欠落と待たせていた DATA、PING が示した末尾の欠落を順に通知してから、切断すること。
    EXPECT_EQ("D C 12 13 D C 15 D C D", after);
    EXPECT_EQ(0, slot.recv_gap->pending); // [確認_正常系] - 欠番の待機が残らないこと。
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown]

INSTANTIATE_TEST_SUITE_P(RawTypes, threadRecvWindowRawGapTypeTest, ValuesIn(kGapTypes),
                         [](const TestParamInfo<GapType> &param_info) { return std::string(param_info.param.name); });

/** 片方向の RAW の 3 種。GROUP はセッションの採用を受信スレッドで行うため、含めない。 */
class threadRecvWindowRawGapOnewayTest : public threadRecvWindowRawGapTest, public WithParamInterface<GapType>
{
};

// 片方向の RAW の 3 種で、より新しいセッションを採用する前に、待たせていた DATA を渡し終え、切断を通知することの確認 (AC-10、AC-32)
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowRawGapOnewayTest, held_data_is_delivered_before_new_session)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(GetParam(), 1000U, 1));

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string actual = run({data(12), data(13), fin(15), {Op::NewSession, 1, 0}, wait(50)}, false);

    // Assert
    // [確認_正常系] - 途中と末尾の欠落の位置の通知と、待たせていた DATA の後に、相手の再起動の切断と接続を通知し、新しいセッションの DATA を渡すこと。
    EXPECT_EQ("D C 12 13 D C D C n1 |", actual);
    EXPECT_EQ(0, ctx.pending_fin); // [確認_正常系] - 前のセッションの FIN の保留が残らないこと。
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown]

// 片方向の RAW の 3 種で、何も受け取っていないセッションから FIN だけが届いた場合に、欠落を通知せずに終えることの確認 (AC-10)
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowRawGapOnewayTest, fin_without_received_data_ends_silently)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(GetParam(), 1000U, 1));
    thread_recv_disconnect_service_all_paths(&ctx); // [状態] - 接続を通知する前の状態にする。
    notices.clear();

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string target_ahead = run({fin(15), wait(49), wait(1)}, false);
    notices.clear();

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string target_behind = run({fin(5)}, false);

    // Assert
    // [確認_正常系] - 目標が基点より先にある場合は、待つ時間の後に、欠落を通知せずに FIN を発火すること。
    EXPECT_EQ("| | F", target_ahead);

    // [確認_正常系] - 目標が基点より前にある場合は、待つ DATA がないため、直ちに FIN を発火すること。
    EXPECT_EQ("F", target_behind);
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown]

INSTANTIATE_TEST_SUITE_P(RawTypes, threadRecvWindowRawGapOnewayTest, Values(kGapTypes[0], kGapTypes[1], kGapTypes[2]),
                         [](const TestParamInfo<GapType> &param_info) { return std::string(param_info.param.name); });

// unicast_raw_group で、保留中の FIN を監視の期限で終える前に、待たせていた DATA を渡し終えることの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_F(threadRecvWindowRawGapTest, group_held_data_is_delivered_before_pending_fin_expires)
{
    // Arrange
    closeSockets(); // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    ctx.reorder_wait = cplat_timespan{1, 0};
    ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;

    // [状態] - 待つ時間を 1 秒、監視の期限を 100 ミリ秒とする。
    ctx.health_timeout.value = cplat_timespan{0, 100000000};

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(kGapTypes[3], 1000U, 1));

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    std::string actual = run({data(12), data(13), fin(15), {Op::Health, 100, 0}}, false);

    // Assert
    // [確認_正常系] - 途中と末尾の欠落の位置の通知と、待たせていた DATA の後に、切断を通知し、FIN を 1 回だけ発火すること。
    EXPECT_EQ("D C 12 13 D C D F", actual);
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown]

// 欠番の先にある送信済みの終わりに追い付いたら、通番の一巡で取り違えないよう、記録を消すことの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_F(threadRecvWindowRawGapTest, reached_sent_end_is_forgotten)
{
    // Arrange
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(kGapTypes[0], 1000U, 1));

    // Pre-Assert

    // Act
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    (void)run({ping(13), data(11)}, false);
    int before = ctx.recv_gap.has_sent_end;

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run]
    (void)run({data(12)}, false);

    // Assert
    EXPECT_EQ(1, before);                    // [確認_正常系] - 追い付く前は、送信済みの終わりを知っていること。
    EXPECT_EQ(0, ctx.recv_gap.has_sent_end); // [確認_正常系] - 追い付いた後は、記録を消すこと。
    EXPECT_EQ(0, ctx.recv_gap.pending);      // [確認_正常系] - 欠番の待機が残らないこと。
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown]

// 再送する通信種別では、受信の状態を作り直す前の処理が、欠番の後ろの DATA を渡さないことの確認
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_F(threadRecvWindowRawGapTest, retransmitting_type_does_not_release_held_data)
{
    // Arrange
    const GapType unicast = {"unicast", POTR_TYPE_UNICAST, 0};

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(unicast, 1000U, 1));
    apply(data(12)); // [状態] - 11 番が欠けたまま、12 番を受け取る。

    // Pre-Assert

    // Act
    thread_recv_window_release_held(&slot); // [手順] - thread_recv_window_release_held() を呼び出す。

    // Assert
    EXPECT_EQ("", log(false)); // [確認_正常系] - 何も通知しないこと。

    // [確認_正常系] - 12 番を受信ウィンドウに保持したままであること。
    EXPECT_EQ(1, potr_internal_window_recv_has_packet(&ctx.recv_window, seqOf(12)));
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown]

// RAW の 4 種で、返送できる経路があっても、欠番、末尾の欠落、受信ウィンドウの満杯で NACK を送らないことの確認 (AC-10)
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp 回数=PARAM]
TEST_P(threadRecvWindowRawGapTypeTest, never_sends_nack)
{
    // Arrange
    const GapType &param = GetParam();
    std::vector<uint8_t> wire(POTR_PACKET_HEADER_SIZE + POTR_MAX_PAYLOAD);

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen 回数=PARAM]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(param, 1000U, 1));
    slot.session_id = &ctx.session_id;
    slot.session_ts = &ctx.session_ts;
    ctx.n_path = 1;
    ctx.sock[0] = (cplat_socket)5;
    ctx.src_addr_resolved[0] = 1U;
    ctx.peer_port[0] = 9000U;
    ctx.dest_addr[0].address = 1U;
    ctx.dest_addr[0].port = 9000U;
    peer.dest_addr[0] = ctx.dest_addr[0];
    ctx.recv_buf = wire.data();
    slot.dest_addr = peer.dest_addr; // [状態] - 再送する通信種別なら NACK を返せる経路を 1 本用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - potr_internal_udp_sendto() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _)).Times(0);

    // Act
    // [手順] - 11 番の欠番、PING で分かる 13 番の欠落、受信ウィンドウに収まらない 100 番、FIN で分かる 101 番の欠落を、待つ期限を挟んで入力する。
    // [サブ手順参照 名前=threadRecvWindowRawGapTest.run 回数=PARAM]
    const std::string actual =
        run({data(12), wait(50), ping(14), wait(50), data(15), data(100), wait(50), fin(102), wait(50)}, false);

    // Assert
    // [確認_正常系 回数=PARAM] - 通知の順が、11 番、13 番と 14 番、16 番から 99 番、101 番の 4 か所の欠落で、切断と接続を 1 回ずつ通知した形であること。(欠番を認識したうえで NACK を送っていないことの確認)
    EXPECT_EQ("| D C 12 | D C 15 | D C 100 | D C F", actual);
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown 回数=PARAM]

/** 再送する通信種別の、欠番を待つ時間の扱いです。 */
struct NackWaitParam
{
    const char *name;
    potr_type type;
    int is_multi_peer;
    int64_t wait_ms;
    int64_t max_wait_ms; /**< 分散を含めた、待つ時間の上限。 */
};

void PrintTo(const NackWaitParam &, std::ostream *);
void PrintTo(const NackWaitParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", wait_ms: " << p.wait_ms;
}

class threadRecvWindowNackWaitTest : public threadRecvWindowRawGapTest, public WithParamInterface<NackWaitParam>
{
};

// 再送する通信種別で、指定した時間だけ欠番を待ってから NACK を送ることの確認 (AC-10)
// [サブ手順参照 名前=threadRecvWindowRawTest.SetUp]
TEST_P(threadRecvWindowNackWaitTest, waits_before_nack)
{
    // Arrange
    const NackWaitParam &param = GetParam();
    int nacks = 0;
    std::vector<uint8_t> wire(POTR_PACKET_HEADER_SIZE + POTR_MAX_PAYLOAD);
    const GapType type = {param.name, param.type, param.is_multi_peer};
    ctx.reorder_wait = cplat_timespan{0, param.wait_ms * 1000000}; // [状態] - 待つ時間を param.wait_ms にする。

    // [サブ手順参照 名前=threadRecvWindowRawGapTest.startFromTen]
    // [状態確認] - startFromTen() で致命的な失敗が起きないこと。
    ASSERT_NO_FATAL_FAILURE(startFromTen(type, 1000U, 1));
    slot.session_id = &ctx.session_id;
    slot.session_ts = &ctx.session_ts;
    slot.dest_addr = peer.dest_addr;
    ctx.n_path = 1;
    ctx.sock[0] = (cplat_socket)5;
    ctx.src_addr_resolved[0] = 1U;
    ctx.peer_port[0] = 9000U;
    ctx.dest_addr[0].address = 1U;
    ctx.dest_addr[0].port = 9000U;
    peer.dest_addr[0] = ctx.dest_addr[0];
    ctx.recv_buf = wire.data();

    if (param.is_multi_peer == 0)
    {
        slot.dest_addr = ctx.dest_addr;
    } // [状態] - NACK を返せる経路を 1 本用意する。

    // [状態] - potr_internal_udp_sendto() から、回数を数えて POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, const void *, size_t, const cplat_ipv4_endpoint *, cplat_error *)
            {
                nacks++;
                return POTR_OK;
            });

    // Pre-Assert

    // Act
    apply(data(12)); // [手順] - 11 番が欠けたまま、12 番を受け取る。
    int at_detection = nacks;

    if (param.wait_ms > 0)
    {
        apply(wait(static_cast<int>(param.wait_ms) - 1));
    } // [手順] - 待つ時間の 1 ミリ秒前に、期限を判定する。

    int before_deadline = nacks;
    apply(wait(static_cast<int>(param.max_wait_ms - param.wait_ms) + 1)); // [手順] - 待つ時間の上限に、期限を判定する。
    int after_deadline = nacks;

    // Assert
    if (param.wait_ms > 0)
    {
        EXPECT_EQ(0, at_detection);    // [確認_正常系] - 欠番を見つけた時点では NACK を送らないこと。
        EXPECT_EQ(0, before_deadline); // [確認_正常系] - 待つ時間の前は NACK を送らないこと。
    }
    else
    {
        EXPECT_GE(at_detection, 1); // [確認_正常系] - 待たない設定では、欠番を見つけた時点で NACK を送ること。
    }

    EXPECT_GE(after_deadline, 1); // [確認_正常系] - 待つ時間が過ぎた後は、NACK を送っていること。

    // [確認_正常系] - 再送する通信種別では、切断を通知しないこと。
    EXPECT_EQ(0U, countEvent(POTR_EVENT_DISCONNECTED));
}
// [サブ手順参照 名前=threadRecvWindowRawGapTest.TearDown]

INSTANTIATE_TEST_SUITE_P(Types, threadRecvWindowNackWaitTest,
                         Values(NackWaitParam{"unicast_default", POTR_TYPE_UNICAST, 0, 0, 0},
                                NackWaitParam{"unicast_explicit", POTR_TYPE_UNICAST, 0, 50, 50},
                                NackWaitParam{"multicast_explicit", POTR_TYPE_MULTICAST, 0, 50, 100},
                                NackWaitParam{"unicast_bidir_n1_default", POTR_TYPE_UNICAST_BIDIR_N1, 1, 0, 0},
                                NackWaitParam{"unicast_bidir_n1_explicit", POTR_TYPE_UNICAST_BIDIR_N1, 1, 50, 50}),
                         [](const TestParamInfo<NackWaitParam> &param_info)
                         { return std::string(param_info.param.name); });
