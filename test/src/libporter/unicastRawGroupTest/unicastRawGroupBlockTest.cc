/**
 *******************************************************************************
 *  @file           unicastRawGroupBlockTest.cc
 *  @brief          unicast_raw_group の、通信の閉塞と解除、相手に接続を求める関数の結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/26
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include "unicast_raw_group_test_support.h"

#include <filesystem>
#include <fstream>
#include <porter/potr_block.h>
#include <porter/trace/trace_point.h>
#include <porter/trace/trace_record.h>
#include <porter_test_trace_file.h>

namespace
{

constexpr int64_t kExpiryMs = 60000;     /* テストが時計を進めるまで過ぎない、監視の期限 [ms]。 */
constexpr int64_t kLongInterval = 60000; /* 定期の PING を待たずに済んだことを確かめるための監視の間隔 [ms]。 */

/** 一覧の 1 件を、比較と表示に使う文字列にします。経路の番号の "*" は、すべての経路を表します。 */
std::string describe(const potr_block_info &info)
{
    const std::string path = (info.path_index == POTR_BLOCK_ALL_PATHS) ? "*" : std::to_string(info.path_index);

    return std::to_string(info.member_id) + "/" + path + "/" + info.address;
}

/** 閉塞の一覧を、件数を調べてから読み取り、登録の順の文字列で返します。 */
std::vector<std::string> readBlocks(potr_context *handle)
{
    size_t total = 0U;
    std::vector<std::string> texts;

    if (potr_service_get_blocks(handle, nullptr, 0U, &total) != POTR_OK)
    {
        return {"error"};
    }

    std::vector<potr_block_info> items(total);

    if (potr_service_get_blocks(handle, items.data(), items.size(), &total) != POTR_OK)
    {
        return {"error"};
    }

    for (const potr_block_info &item : items)
    {
        texts.push_back(describe(item));
    }

    return texts;
}

/** 2 つの経路を持つ、固定の局 1 と、固定または範囲の相手 2 の名簿です。 */
struct TwoPathMembers
{
    potr_member_def items[2] = {};

    explicit TwoPathMembers(bool is_range)
    {
        items[0].member_id = 1U;
        items[0].addr[0] = "127.0.11.1";
        items[0].addr[1] = "127.0.12.1";
        items[1].member_id = 2U;
        items[1].addr[0] = is_range ? "127.0.13.0/24" : "127.0.13.1";
        items[1].addr[1] = is_range ? "127.0.14.0/24" : "127.0.14.1";
    }
};

/** 指定した宛先へ送出したデータグラムの数です。 */
size_t countSentTo(const std::vector<SentPacket> &packets, const char *address)
{
    uint32_t value = 0U;
    size_t count = 0U;

    if (cplat_ipv4_parse(address, &value) != CPLAT_OK)
    {
        return SIZE_MAX;
    }

    for (const SentPacket &packet : packets)
    {
        count += (packet.destination == value) ? 1U : 0U;
    }

    return count;
}

/** テストの間だけ使う、作業ディレクトリです。 */
struct WorkDirectory
{
    std::filesystem::path path;

    explicit WorkDirectory(const std::string &name) : path(std::filesystem::absolute(name))
    {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path / "output");
    }
    ~WorkDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
    WorkDirectory(const WorkDirectory &) = delete;
    WorkDirectory &operator=(const WorkDirectory &) = delete;
};

/** 通信記録から、結果が BLOCKED のパケットの種別を、記録の順に返します。暗号化の印は除きます。 */
std::vector<uint32_t> readBlockedKinds(const std::string &output_dir)
{
    std::vector<uint32_t> kinds;

    for (const porter_test_trace_packet &entry : porter_test_read_trace_packets(output_dir))
    {
        if (entry.result == static_cast<uint8_t>(POTR_TRACE_DISCARD_BLOCKED))
        {
            kinds.push_back(entry.packet_flags & ~static_cast<uint32_t>(POTR_FLAG_ENCRYPTED));
        }
    }

    return kinds;
}

/** サービスを開く関数です。 */
struct OpenParam
{
    const char *name;
    int uses_config; /**< potr_service_open_from_config() で開くなら 1、potr_service_open() で開くなら 0。 */
    int _pad = 0;    /**< 8 [byte] 境界のパディング。 */
};

void PrintTo(const OpenParam &, std::ostream *);
void PrintTo(const OpenParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", uses_config: " << p.uses_config;
}

/** 引数の誤りと、その結果です。 */
struct ResultParam
{
    const char *name;
    potr_block_peer peer;
    size_t path_index;
    int uses_peer; /**< 0 なら、相手に POTR_BLOCK_ALL_PEERS を渡す。 */
    int expected;
};

void PrintTo(const ResultParam &, std::ostream *);
void PrintTo(const ResultParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", member_id: " << p.peer.member_id << ", expected: " << p.expected;
}

/** 接続を求める局と相手の構成です。 */
struct ConnectParam
{
    const char *name;
    int uses_certificate; /**< 証明書方式なら 1、事前共有鍵方式なら 0。 */
    int is_range;         /**< 相手が範囲の端局なら 1。 */
    uint32_t caller;      /**< potr_peer_connect() を呼び出す局のメンバー ID。 */
    int is_immediate;     /**< 監視の間隔を待たずに接続するなら 1。 */
};

void PrintTo(const ConnectParam &, std::ostream *);
void PrintTo(const ConnectParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", uses_certificate: " << p.uses_certificate << ", is_range: " << p.is_range
        << ", caller: " << p.caller << ", is_immediate: " << p.is_immediate;
}

} // namespace

class unicastRawGroupBlockTest : public unicastRawGroupTest
{
  protected:
    potr_context *ha = nullptr;
    potr_context *hb = nullptr;
    potr_peer_id b_id = POTR_PEER_NA;

    // [サブ手順 名前=unicastRawGroupBlockTest.openPair]
    /** 局 1 と局 2 を開き、互いの接続が通知されるまで待ちます。 */
    void openPair(const potr_global_config &g, const potr_service_def &s)
    {
        // [状態] - メンバー 1 と 2 のサービスを開き、ha と hb に保持する。
        // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha,
                                             nullptr));

        // [状態確認] - メンバー 2 を指定した potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 2U, nullptr, 0U, nullptr, 0U, kCallbacks[1], &hb,
                                             nullptr));
        const size_t path_count = (s.members[0].addr[1] != nullptr) ? 2U : 1U;

        for (EventLog *log : {&logs[0], &logs[1]})
        {
            // [状態確認] - すべての経路の POTR_EVENT_PATH_CONNECTED を待つ waitForEvent() の戻り値が true であること。
            ASSERT_TRUE(log->waitForEvent(POTR_EVENT_PATH_CONNECTED, path_count, 10000));
        }

        // [状態確認] - logs[0].findFirstPeer() の戻り値が true であること。
        ASSERT_TRUE(logs[0].findFirstPeer(POTR_EVENT_CONNECTED, b_id));
    }
    // [サブ手順終了]
};

// AC-09: 4 つの単位を重ねて閉塞し、記録が 1 つでも残る間は通信せず、同じ単位の解除だけが記録を消すことの確認
// potr-req: id=POTR-SERVICE-FUNC-021; uuid=64c22202-1119-406b-aa2d-f17b0937daa0
TEST_F(unicastRawGroupBlockTest, overlapping_blocks_are_released_only_by_the_same_unit)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    porter_test_clock clock;  // [状態] - porter が読む単調時計を、テストから進められるようにする。
    clock.install(mock_cplat);
    const TwoPathMembers members(false);
    const potr_global_config g = makeGlobal(100, kExpiryMs, 50);
    const potr_service_def s = makeBaseGroupService(allocPort(), members.items, 2U);

    // [状態] - 2 つの経路を持つ局 1 と局 2 を、接続した状態にする。
    // [サブ手順参照 名前=unicastRawGroupBlockTest.openPair]
    // [状態確認] - openPair() で致命的な失敗がないこと。
    ASSERT_NO_FATAL_FAILURE(openPair(g, s));
    const potr_block_peer node = {2U, 0U, nullptr};
    std::vector<int> rets;
    std::vector<int> send_rets;

    // Pre-Assert

    // Act
    // [手順] - 局 2 の経路 1、局 2、経路 0、サービス全体、もう一度局 2 の順に、局 1 で potr_service_block() を呼び出す。
    rets.push_back(potr_service_block(ha, &node, 1U));
    rets.push_back(potr_service_block(ha, &node, POTR_BLOCK_ALL_PATHS));
    rets.push_back(potr_service_block(ha, POTR_BLOCK_ALL_PEERS, 0U));
    rets.push_back(potr_service_block(ha, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS));
    rets.push_back(potr_service_block(ha, &node, POTR_BLOCK_ALL_PATHS));
    const std::vector<std::string> all = readBlocks(ha);
    send_rets.push_back(potr_service_send(ha, b_id, "x", 1U, POTR_SEND_BLOCKING, nullptr));

    // [手順] - サービス全体、局 2 の順に potr_service_unblock() を呼び出し、そのたびに局 2 へ送信する。
    rets.push_back(potr_service_unblock(ha, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS));
    send_rets.push_back(potr_service_send(ha, b_id, "x", 1U, POTR_SEND_BLOCKING, nullptr));
    rets.push_back(potr_service_unblock(ha, &node, POTR_BLOCK_ALL_PATHS));

    // 経路 0 の閉塞と、局 2 の経路 1 の閉塞が残り、合わせて局 2 の全経路を閉塞している。
    send_rets.push_back(potr_service_send(ha, b_id, "x", 1U, POTR_SEND_BLOCKING, nullptr));
    const std::vector<std::string> remaining = readBlocks(ha);

    // [手順] - 記録のない局 2 の経路 0 と、すでに解除した局 2 を指定して potr_service_unblock() を呼び出す。
    const int other_unit_ret = potr_service_unblock(ha, &node, 0U);
    const int repeated_ret = potr_service_unblock(ha, &node, POTR_BLOCK_ALL_PATHS);

    // 局 2 は、FIN を受けてから監視の期限の間、局 1 の同じセッションを受け入れない。
    // [手順] - 局 2 が FIN による切断を通知し、期限を記録するまで待機し、時計を監視の期限より進める。
    const bool released = logs[1].waitForEvent(POTR_EVENT_DISCONNECTED, 1U) && waitForFinRecorded(hb, 1U);
    clock.advance(kExpiryMs + 1000);

    // [手順] - 経路 0 を解除し、両方の局が経路 0 で再び接続するまで待機してから、局 2 へ "again" を送信する。
    rets.push_back(potr_service_unblock(ha, POTR_BLOCK_ALL_PEERS, 0U));
    const bool reconnected =
        logs[0].waitForEvent(POTR_EVENT_CONNECTED, 2U, 10000) && logs[1].waitForEvent(POTR_EVENT_CONNECTED, 2U, 10000);
    sent.clear();
    const int again_ret = potr_service_send(ha, b_id, "again", 5U, POTR_SEND_BLOCKING, nullptr);
    const bool arrived = logs[1].waitForData("again", 10000);
    const size_t blocked_path_count = countSentTo(sent.from(1U), "127.0.14.1");

    // [手順] - 局 2 の経路 1 を解除し、経路 1 が再び接続するまで待機する。
    rets.push_back(potr_service_unblock(ha, &node, 1U));
    const bool path_recovered = logs[0].waitForEvent(POTR_EVENT_PATH_CONNECTED, 4U, 10000);
    const std::vector<std::string> last = readBlocks(ha);

    // Assert
    // [確認_正常系] - rets の 9 件が、すべて POTR_OK であること。(同じ単位の重ねての閉塞を含む)
    EXPECT_EQ(std::vector<int>(9U, POTR_OK), rets);

    // [確認_正常系] - 一覧が、閉塞した順の 4 件であること。(同じ単位が 1 件にまとまることの確認)
    EXPECT_EQ(std::vector<std::string>({"2/1/", "2/*/", "0/0/", "0/*/"}), all);

    // [確認_異常系] - 記録が残る間の 3 回の送信の戻り値が、すべて POTR_ERR_BLOCKED であること。
    EXPECT_EQ(std::vector<int>(3U, POTR_ERR_BLOCKED), send_rets);

    // [確認_正常系] - 解除した後の一覧が、残りの 2 件であること。
    EXPECT_EQ(std::vector<std::string>({"2/1/", "0/0/"}), remaining);

    // [確認_異常系] - other_unit_ret が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, other_unit_ret);
    EXPECT_EQ(POTR_ERR_NOT_FOUND, repeated_ret); // [確認_異常系] - repeated_ret が POTR_ERR_NOT_FOUND であること。

    // [確認_正常系] - released が true であること。(局 2 が、監視の期限を待たずに切断を通知したことの確認)
    EXPECT_TRUE(released);
    EXPECT_TRUE(reconnected);      // [確認_正常系] - reconnected が true であること。
    EXPECT_EQ(POTR_OK, again_ret); // [確認_正常系] - again_ret が POTR_OK であること。
    EXPECT_TRUE(arrived);          // [確認_正常系] - arrived が true であること。

    // [確認_正常系] - 閉塞が残る経路 1 の宛先への送出が 0 件であること。
    EXPECT_EQ(0U, blocked_path_count);
    EXPECT_TRUE(path_recovered);                // [確認_正常系] - path_recovered が true であること。
    EXPECT_TRUE(last.empty());                  // [確認_正常系] - last が空であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hb)); // [確認_正常系] - hb を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-10: 相手の閉塞で FIN を 1 回だけ送って切断を通知し、以後は送出せず、届いたパケットを認証の前に破棄して通信記録に残すことの確認
// potr-req: id=POTR-SESSION-FUNC-016; uuid=a5895a06-8ab8-4f17-9c51-5619839998f1
TEST_F(unicastRawGroupBlockTest, blocked_peer_is_disconnected_and_its_packets_are_discarded)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    ReceiveProgress progress; // [状態] - 受信スレッドが処理し終えたパケットを数えるようにする。
    progress.install(mock_cplat);
    WorkDirectory work("tmp_group_block");
    const std::string config_path = (work.path / "station.trace.jsonc").string();
    const std::string output_dir = (work.path / "output").generic_string();
    porter_test_write_trace_config(config_path, kServiceId, output_dir); // [状態] - 通信記録の専用ファイルを用意する。
    const uint16_t port = allocPort();
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    const potr_global_config g = makeGlobal(100, 10000, 50);
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    applyPsk(s);

    // [状態] - 事前共有鍵方式でメンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha,
                                         config_path.c_str()));
    RawUdpSender b;
    ASSERT_TRUE(b.open("127.0.12.1", port)); // [状態確認] - メンバー 2 の送信側の b.open() の戻り値が true であること。

    // [状態] - メンバー 2 の DATA を送信するラムダ sendData() を用意する。
    const auto sendData = [&](uint32_t session_id, int64_t tv_sec, uint32_t seq, const std::string &text)
    {
        const std::vector<uint8_t> elem = buildPlainDataPayload(text);
        const std::vector<uint8_t> packet =
            buildPskPacket(s.encrypt_key, kServiceId, tv_sec, 0, session_id, seq, 0U, POTR_FLAG_DATA, 2U, 1U, 0U,
                           seq + 1U, elem.data(), elem.size());
        b.sendTo("127.0.11.1", port, packet.data(), packet.size());
    };
    sendData(41U, 1000, 0U, "first");          // [状態] - メンバー 2 のセッション 41 で接続した状態にする。
    ASSERT_TRUE(logs[0].waitForData("first")); // [状態確認] - "first" を待つ waitForData() の戻り値が true であること。

    // [状態確認] - logs[0].findFirstPeer() の戻り値が true であること。
    ASSERT_TRUE(logs[0].findFirstPeer(POTR_EVENT_CONNECTED, b_id));
    const potr_block_peer node = {2U, 0U, nullptr};
    sent.clear();

    // Pre-Assert

    // Act
    const int block_ret = potr_service_block(ha, &node, POTR_BLOCK_ALL_PATHS); // [手順] - メンバー 2 を閉塞する。
    const std::vector<SentPacket> fins = sent.from(1U, POTR_FLAG_FIN);
    sent.clear();
    const bool disconnected = logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000);

    // [手順] - 閉塞する前のセッションと、再起動した後のセッションの DATA を届ける。
    sendData(41U, 1000, 1U, "blocked");
    sendData(42U, 1001, 0U, "restarted");

    // [手順] - 閉塞する前のセッションの PING を届け、監視の間隔の 5 回分だけ待つ。
    const uint8_t path_states[POTR_MAX_PATH] = {};
    const std::vector<uint8_t> ping = buildPskPacket(s.encrypt_key, kServiceId, 1000, 0, 41U, 2U, 0U, POTR_FLAG_PING,
                                                     2U, 1U, 0U, 3U, path_states, sizeof(path_states));
    b.sendTo("127.0.11.1", port, ping.data(), ping.size());

    // [手順] - 届けたパケットを、メンバー 1 の受信スレッドが処理し終えるまで待つ。
    // [状態確認] - progress.waitProcessed() の戻り値が true であること。
    ASSERT_TRUE(progress.waitProcessed(4));
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const size_t blocked_count = sent.from(1U).size();

    // [手順] - メンバー 2 の閉塞を解除し、新しいセッションの DATA を届ける。
    const int unblock_ret = potr_service_unblock(ha, &node, POTR_BLOCK_ALL_PATHS);
    sendData(43U, 1002, 0U, "after");
    const bool arrived = logs[0].waitForData("after", 10000);
    const int close_ret = potr_service_close(ha);
    const std::vector<uint32_t> recorded = readBlockedKinds(output_dir);

    // Assert
    EXPECT_EQ(POTR_OK, block_ret); // [確認_正常系] - block_ret が POTR_OK であること。

    // [確認_正常系] - 閉塞の関数が戻った時点で、FIN を 1 個送出していること。
    ASSERT_EQ(1U, fins.size());

    // [確認_正常系] - FIN に POTR_FLAG_FIN_TARGET_VALID が付いていないこと。(相手に最後の DATA を待たせないことの確認)
    EXPECT_EQ(0, fins[0].flags() & POTR_FLAG_FIN_TARGET_VALID);
    EXPECT_TRUE(disconnected);    // [確認_正常系] - disconnected が true であること。
    EXPECT_EQ(0U, blocked_count); // [確認_正常系] - 閉塞中の送出が 0 件であること。

    // [確認_異常系] - 結果が BLOCKED の通信記録が、届けた順の DATA、DATA、PING の 3 件であること。
    EXPECT_EQ(std::vector<uint32_t>({POTR_FLAG_DATA, POTR_FLAG_DATA, POTR_FLAG_PING}), recorded);
    EXPECT_EQ(POTR_OK, unblock_ret); // [確認_正常系] - unblock_ret が POTR_OK であること。
    EXPECT_TRUE(arrived);            // [確認_正常系] - arrived が true であること。

    // [確認_正常系] - 通知の列が、閉塞中の DATA を含まず、切断が 1 回であること。
    EXPECT_EQ("C first D C after", logs[0].sequence(b_id, true).substr(0U, 17U));
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系] - close_ret が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-11: 閉塞した相手への個別送信と、全員送信の対象と戻り値の確認
// potr-req: id=POTR-SESSION-FUNC-017; uuid=ea16b2b6-e6eb-4445-beaa-f0b522742236
TEST_F(unicastRawGroupBlockTest, sends_report_blocked_destinations)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    potr_member_def members[4] = {};
    const char *const addresses[4] = {"127.0.11.1", "127.0.12.1", "127.0.13.1", "127.0.14.0/24"};

    for (uint32_t i = 0U; i < 4U; i++)
    {
        members[i].member_id = i + 1U;
        members[i].addr[0] = addresses[i];
    }

    const potr_global_config g = makeGlobal();

    // [状態] - 固定の局 1、起動しない固定の局 2 と 3、起動しない範囲のメンバー 4 のサービス定義を用意する。
    const potr_service_def s = makeBaseGroupService(allocPort(), members, 4U);

    // [状態] - メンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    potr_peer_id second = POTR_PEER_NA;
    potr_peer_id third = POTR_PEER_NA;

    // [状態確認] - 局 2 の検索の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(ha, 2U, &second));

    // [状態確認] - 局 3 の検索の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(ha, 3U, &third));
    const potr_block_peer second_node = {2U, 0U, nullptr};
    const potr_block_peer third_node = {3U, 0U, nullptr};
    potr_send_result items[4][3] = {};
    potr_send_results results[4] = {{items[0], 3U, 9U}, {items[1], 3U, 9U}, {items[2], 3U, 9U}, {items[3], 3U, 9U}};
    int rets[5] = {};

    // Pre-Assert

    // Act
    // [手順] - 局 2 を閉塞し、局 2 への個別送信と全員送信を行う。
    const int block_second_ret = potr_service_block(ha, &second_node, POTR_BLOCK_ALL_PATHS);
    rets[0] = potr_service_send(ha, second, "x", 1U, POTR_SEND_BLOCKING, &results[0]);
    rets[1] = potr_service_send(ha, POTR_PEER_ALL, "x", 1U, POTR_SEND_BLOCKING, &results[1]);

    // [手順] - 局 2 へ、完了を待たない個別送信を行う。
    const int nonblocking_ret = potr_service_send(ha, second, "x", 1U, 0, nullptr);

    // [手順] - 局 3 も閉塞し、全員送信を行う。
    const int block_third_ret = potr_service_block(ha, &third_node, POTR_BLOCK_ALL_PATHS);
    rets[2] = potr_service_send(ha, POTR_PEER_ALL, "x", 1U, POTR_SEND_BLOCKING, &results[2]);

    // [手順] - サービス全体も閉塞し、全員送信と、宛先に POTR_PEER_NA を指定した送信を行う。
    const int block_service_ret = potr_service_block(ha, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    rets[3] = potr_service_send(ha, POTR_PEER_ALL, "x", 1U, POTR_SEND_BLOCKING, &results[3]);
    rets[4] = potr_service_send(ha, POTR_PEER_NA, "x", 1U, POTR_SEND_BLOCKING, nullptr);

    // [手順] - サービス全体の閉塞中に、存在しない相手への個別送信を行う。
    const int unknown_ret = potr_service_send(ha, third + 100U, "x", 1U, POTR_SEND_BLOCKING, nullptr);

    // Assert
    EXPECT_EQ(POTR_OK, block_second_ret);  // [確認_正常系] - block_second_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, block_third_ret);   // [確認_正常系] - block_third_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, block_service_ret); // [確認_正常系] - block_service_ret が POTR_OK であること。

    // [確認_異常系] - 閉塞した局 2 への個別送信が POTR_ERR_BLOCKED であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, rets[0]);
    EXPECT_EQ(1U, results[0].total); // [確認_異常系] - results[0].total が 1 であること。

    // [確認_異常系] - items[0][0].result が POTR_ERR_BLOCKED であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, items[0][0].result);
    EXPECT_EQ(POTR_OK, rets[1]); // [確認_正常系] - 局 3 が残る全員送信の戻り値が POTR_OK であること。

    // [確認_正常系] - results[1].total が 1 であること。(局 2 を対象に数えないことの確認)
    EXPECT_EQ(1U, results[1].total);
    EXPECT_EQ(third, items[1][0].peer_id); // [確認_正常系] - items[1][0].peer_id が third と一致すること。

    // [確認_異常系] - 閉塞で対象がなくなった全員送信が POTR_ERR_BLOCKED であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, rets[2]);
    EXPECT_EQ(0U, results[2].total); // [確認_異常系] - results[2].total が 0 であること。

    // [確認_異常系] - サービス全体の閉塞中の全員送信が POTR_ERR_BLOCKED であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, rets[3]);
    EXPECT_EQ(0U, results[3].total); // [確認_異常系] - results[3].total が 0 であること。

    // [確認_異常系] - 閉塞した局 2 への、完了を待たない個別送信も POTR_ERR_BLOCKED であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, nonblocking_ret);

    // [確認_異常系] - サービス全体の閉塞中は、存在しない相手への個別送信も POTR_ERR_BLOCKED であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, unknown_ret);

    // [確認_異常系] - 引数の誤りを閉塞より先に検査し、POTR_ERR_INVALID_ARGUMENT を返すこと。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, rets[4]);
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-11: 待ち合わせ中の送信がある状態で相手を閉塞すると、送信が POTR_ERR_BLOCKED で戻り、データを送らないことの確認
// potr-req: id=POTR-SESSION-FUNC-017; uuid=ea16b2b6-e6eb-4445-beaa-f0b522742236
TEST_F(unicastRawGroupBlockTest, waiting_send_returns_when_the_peer_is_blocked)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    const potr_global_config g = makeGlobal(kLongInterval, kLongInterval * 3);
    const potr_service_def s = makeBaseGroupService(allocPort(), members, 2U);
    std::mutex gate_mutex;
    std::condition_variable gate_changed;
    std::thread::id send_thread;
    cplat_local_lock *peers_mutex = nullptr;
    bool is_armed = false;
    bool has_arrived = false;
    bool is_open = false;

    // [状態] - is_armed が true の間、送信スレッドがピアの表のロックを取る直前で待つように、cplat_local_lock_lock() の既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            [&](cplat_local_lock *lock, cplat_timespan timeout)
            {
                {
                    std::unique_lock<std::mutex> guard(gate_mutex);
                    if (is_armed && lock == peers_mutex && std::this_thread::get_id() == send_thread)
                    {
                        has_arrived = true;
                        gate_changed.notify_all();
                        gate_changed.wait_for(guard, std::chrono::seconds(20), [&] { return is_open; });
                        is_armed = false;
                    }
                }
                return delegate_real_cplat_local_lock_lock(lock, timeout);
            });

    // [状態] - メンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    // [状態確認] - 局 2 の検索の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(ha, 2U, &b_id));

    // [状態確認] - 送信スレッドを知るための potr_service_send() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_send(ha, b_id, "sent", 4U, POTR_SEND_BLOCKING, nullptr));
    ASSERT_EQ(1U, sent.from(1U, POTR_FLAG_DATA).size()); // [状態確認] - 送出した DATA が 1 個であること。

    {
        ContextAccess access(ha);
        ASSERT_NE(nullptr, access.ctx); // [状態確認] - access.ctx が nullptr 以外であること。
        std::lock_guard<std::mutex> guard(gate_mutex);
        peers_mutex = access.ctx->peers_mutex;
        send_thread = sent.from(1U, POTR_FLAG_DATA).front().thread;
        is_armed = true;
    }

    sent.clear();
    const potr_block_peer node = {2U, 0U, nullptr};
    int first_ret = POTR_OK;
    int second_ret = POTR_OK;

    // Pre-Assert

    // Act
    // [手順] - 別スレッドで、送信スレッドが取り出す DATA の potr_service_send() を呼び出し、送り出す直前まで進むのを待つ。
    std::thread first([&] { first_ret = potr_service_send(ha, b_id, "taken", 5U, POTR_SEND_BLOCKING, nullptr); });
    bool is_waiting = false;

    {
        std::unique_lock<std::mutex> guard(gate_mutex);
        is_waiting = gate_changed.wait_for(guard, std::chrono::seconds(10), [&] { return has_arrived; });
    }

    // [手順] - 別スレッドで、キューに残る DATA の potr_service_send() を呼び出し、登録されるまで待つ。
    std::thread second([&] { second_ret = potr_service_send(ha, b_id, "queued", 6U, POTR_SEND_BLOCKING, nullptr); });
    const bool is_queued = waitUntil(
        [&]
        {
            ContextAccess access(ha);
            return access.ctx != nullptr && potr_internal_send_queue_count_unsent(&access.ctx->send_queue) != 0U;
        });
    const int block_ret = potr_service_block(ha, &node, POTR_BLOCK_ALL_PATHS); // [手順] - 局 2 を閉塞する。

    // [手順] - 送信スレッドを進め、2 つの送信が戻るまで待つ。
    {
        std::lock_guard<std::mutex> guard(gate_mutex);
        is_open = true;
        gate_changed.notify_all();
    }

    first.join();
    second.join();
    const size_t data_count = sent.from(1U, POTR_FLAG_DATA).size();

    // Assert
    EXPECT_TRUE(is_waiting);                    // [確認_正常系] - is_waiting が true であること。
    EXPECT_TRUE(is_queued);                     // [確認_正常系] - is_queued が true であること。
    EXPECT_EQ(POTR_OK, block_ret);              // [確認_正常系] - block_ret が POTR_OK であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, first_ret);     // [確認_異常系] - first_ret が POTR_ERR_BLOCKED であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, second_ret);    // [確認_異常系] - second_ret が POTR_ERR_BLOCKED であること。
    EXPECT_EQ(0U, data_count);                  // [確認_異常系] - 閉塞した後に送出した DATA が 0 個であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-12: 2 経路のうち 1 経路の閉塞では残りの経路で通信が続き、残りの経路も閉塞すると切断を 1 回通知することの確認
// potr-req: id=POTR-MULTIPATH-FUNC-017; uuid=483833f0-bd7e-49b3-b779-c650f8d57dc9
TEST_F(unicastRawGroupBlockTest, path_blocks_leave_other_paths_until_all_are_blocked)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    const TwoPathMembers members(false);
    const potr_global_config g = makeGlobal(100, 60000, 50);
    const potr_service_def s = makeBaseGroupService(allocPort(), members.items, 2U);

    // [状態] - 2 つの経路を持つ局 1 と局 2 を、接続した状態にする。
    // [サブ手順参照 名前=unicastRawGroupBlockTest.openPair]
    // [状態確認] - openPair() で致命的な失敗がないこと。
    ASSERT_NO_FATAL_FAILURE(openPair(g, s));
    const potr_block_peer node = {2U, 0U, nullptr};
    sent.clear();

    // Pre-Assert

    // Act
    // [手順] - 局 1 で、経路 0 を閉塞する。
    const int first_ret = potr_service_block(ha, POTR_BLOCK_ALL_PEERS, 0U);
    const size_t first_fin_count = sent.from(1U, POTR_FLAG_FIN).size();
    sent.clear();

    // [手順] - 局 2 へ "one_path" を送信し、監視の間隔の 3 回分だけ待つ。
    const int one_path_ret = potr_service_send(ha, b_id, "one_path", 8U, POTR_SEND_BLOCKING, nullptr);
    const bool arrived = logs[1].waitForData("one_path");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const std::vector<SentPacket> one_path = sent.from(1U);
    const std::string before = logs[0].sequence(b_id, true);
    const size_t path_event_count = logs[0].countEvent(POTR_EVENT_PATH_DISCONNECTED, b_id, true);
    sent.clear();

    // [手順] - 局 1 で、局 2 の経路 1 を閉塞し、局 2 への送信と、監視の間隔の 3 回分の待機を行う。
    const int last_ret = potr_service_block(ha, &node, 1U);
    const std::vector<SentPacket> fins = sent.from(1U, POTR_FLAG_FIN);
    sent.clear();
    const bool disconnected = logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000, b_id, true);

    // 相手は FIN を受けて、監視の期限 (60 秒) を待たずに切断を通知する。
    const bool notified = logs[1].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000);
    const int blocked_ret = potr_service_send(ha, b_id, "x", 1U, POTR_SEND_BLOCKING, nullptr);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const size_t blocked_count = sent.from(1U).size();

    // Assert
    EXPECT_EQ(POTR_OK, first_ret);    // [確認_正常系] - first_ret が POTR_OK であること。
    EXPECT_EQ(0U, first_fin_count);   // [確認_正常系] - 1 経路の閉塞で送出した FIN が 0 個であること。
    EXPECT_EQ(POTR_OK, one_path_ret); // [確認_正常系] - one_path_ret が POTR_OK であること。
    EXPECT_TRUE(arrived);             // [確認_正常系] - arrived が true であること。

    // [確認_正常系] - 閉塞した経路 0 の宛先への送出が 0 件であること。
    EXPECT_EQ(0U, countSentTo(one_path, "127.0.13.1"));

    // [確認_正常系] - 残りの経路 1 の宛先への送出があること。
    EXPECT_GT(countSentTo(one_path, "127.0.14.1"), 0U);
    EXPECT_EQ("C", before);          // [確認_正常系] - 1 経路の閉塞では切断を通知しないこと。
    EXPECT_EQ(1U, path_event_count); // [確認_正常系] - 経路の切断の通知が 1 回であること。
    EXPECT_EQ(POTR_OK, last_ret);    // [確認_正常系] - last_ret が POTR_OK であること。
    ASSERT_EQ(1U, fins.size());      // [確認_正常系] - 最後の経路の閉塞で送出した FIN が 1 個であること。

    // [確認_正常系] - FIN の宛先が、最後の経路 1 であること。
    EXPECT_EQ(1U, countSentTo(fins, "127.0.14.1"));
    EXPECT_TRUE(disconnected);                // [確認_正常系] - disconnected が true であること。
    EXPECT_TRUE(notified);                    // [確認_正常系] - notified が true であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, blocked_ret); // [確認_異常系] - blocked_ret が POTR_ERR_BLOCKED であること。
    EXPECT_EQ(0U, blocked_count);             // [確認_正常系] - 全経路を閉塞した後の送出が 0 件であること。

    // [確認_正常系] - 切断の通知が 1 回だけであること。
    EXPECT_EQ("C D", logs[0].sequence(b_id, true));
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hb)); // [確認_正常系] - hb を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-13: 接続中の範囲の端局を 1 つの経路のアドレスで閉塞すると、すべての経路が止まり、別の経路のアドレスでも解除できることの確認
// potr-req: id=POTR-SESSION-FUNC-018; uuid=0db8ae71-bc24-4806-82ea-a126f0afa90b
TEST_F(unicastRawGroupBlockTest, connected_station_is_identified_by_any_of_its_addresses)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    porter_test_clock clock;  // [状態] - porter が読む単調時計を、テストから進められるようにする。
    clock.install(mock_cplat);
    const TwoPathMembers members(true);
    const potr_global_config g = makeGlobal(100, kExpiryMs, 50);
    const potr_service_def s = makeBaseGroupService(allocPort(), members.items, 2U);

    // [状態] - 2 つの経路を持つ固定の局 1 と範囲の端局を、接続した状態にする。
    // [サブ手順参照 名前=unicastRawGroupBlockTest.openPair]
    // [状態確認] - openPair() で致命的な失敗がないこと。
    ASSERT_NO_FATAL_FAILURE(openPair(g, s));
    const potr_block_peer by_first = {2U, 0U, "127.0.13.1"};
    const potr_block_peer by_second = {2U, 0U, "127.0.14.1"};

    // Pre-Assert

    // Act
    // [手順] - 経路 1 のアドレスで端局を閉塞し、同じ端局を経路 0 のアドレスでもう一度閉塞する。
    const int block_ret = potr_service_block(ha, &by_second, POTR_BLOCK_ALL_PATHS);
    const int repeated_ret = potr_service_block(ha, &by_first, POTR_BLOCK_ALL_PATHS);
    const std::vector<std::string> blocks = readBlocks(ha);
    const bool disconnected = logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000, b_id, true);
    const int send_ret = potr_service_send(ha, b_id, "x", 1U, POTR_SEND_BLOCKING, nullptr);

    // 端局は、FIN を受けてから監視の期限の間、局 1 の同じセッションを受け入れない。
    // [手順] - 端局が FIN による切断を通知し、期限を記録するまで待機し、時計を監視の期限より進める。
    const bool released = logs[1].waitForEvent(POTR_EVENT_DISCONNECTED, 1U) && waitForFinRecorded(hb, 1U);
    clock.advance(kExpiryMs + 1000);
    sent.clear();

    // [手順] - 端局が定期の PING を送り続ける間、監視の間隔の 5 回分だけ待つ。
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const size_t blocked_count = sent.from(1U).size();
    const size_t connected_count = logs[0].countEvent(POTR_EVENT_CONNECTED);

    // [手順] - 経路 0 のアドレスで解除し、端局が再び接続するまで待つ。
    const int unblock_ret = potr_service_unblock(ha, &by_first, POTR_BLOCK_ALL_PATHS);
    const std::vector<std::string> last = readBlocks(ha);
    const bool reconnected = logs[0].waitForEvent(POTR_EVENT_CONNECTED, 2U, 10000);

    // Assert
    EXPECT_EQ(POTR_OK, block_ret);    // [確認_正常系] - block_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, repeated_ret); // [確認_正常系] - repeated_ret が POTR_OK であること。

    // [確認_正常系] - 一覧が、最初に指定したアドレスの 1 件であること。
    EXPECT_EQ(std::vector<std::string>({"2/*/127.0.14.1"}), blocks);
    EXPECT_TRUE(disconnected); // [確認_正常系] - disconnected が true であること。

    // [確認_異常系] - 閉塞した端局の peer_id への送信が POTR_ERR_BLOCKED であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, send_ret);

    // [確認_正常系] - released が true であること。(端局が、監視の期限を待たずに切断を通知したことの確認)
    EXPECT_TRUE(released);
    EXPECT_EQ(0U, blocked_count);               // [確認_正常系] - 閉塞中の送出が、どちらの経路でも 0 件であること。
    EXPECT_EQ(1U, connected_count);             // [確認_正常系] - 閉塞中に接続を通知していないこと。
    EXPECT_EQ(POTR_OK, unblock_ret);            // [確認_正常系] - unblock_ret が POTR_OK であること。
    EXPECT_TRUE(last.empty());                  // [確認_正常系] - last が空であること。
    EXPECT_TRUE(reconnected);                   // [確認_正常系] - reconnected が true であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hb)); // [確認_正常系] - hb を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-13: 未接続の端局を経路 1 のアドレスで閉塞した後、経路 0 から先に接続した端局を、同じ端局と分かった時点で切断することの確認
// potr-req: id=POTR-SESSION-FUNC-018; uuid=0db8ae71-bc24-4806-82ea-a126f0afa90b
TEST_F(unicastRawGroupBlockTest, station_connected_from_another_path_is_blocked_when_recognized)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    const uint16_t port = allocPort();
    const TwoPathMembers members(true);
    const potr_global_config g = makeGlobal(100, 10000, 50);
    potr_service_def s = makeBaseGroupService(port, members.items, 2U);
    applyPsk(s);

    // [状態] - 事前共有鍵方式でメンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender first;
    RawUdpSender second;
    ASSERT_TRUE(first.open("127.0.13.1", port));  // [状態確認] - 経路 0 の送信側の open() の戻り値が true であること。
    ASSERT_TRUE(second.open("127.0.14.1", port)); // [状態確認] - 経路 1 の送信側の open() の戻り値が true であること。

    // [状態] - 端局の同じセッションの DATA を、指定した経路から送信するラムダ sendData() を用意する。
    const auto sendData = [&](RawUdpSender &from, const char *to, uint32_t seq, const std::string &text)
    {
        const std::vector<uint8_t> elem = buildPlainDataPayload(text);
        const std::vector<uint8_t> packet =
            buildPskPacket(s.encrypt_key, kServiceId, 1000, 0, 51U, seq, 0U, POTR_FLAG_DATA, 2U, 1U, 0U, seq + 1U,
                           elem.data(), elem.size());
        from.sendTo(to, port, packet.data(), packet.size());
    };
    const potr_block_peer by_first = {2U, 0U, "127.0.13.1"};
    const potr_block_peer by_second = {2U, 0U, "127.0.14.1"};

    // Pre-Assert

    // Act
    // [手順] - 経路 1 のアドレスで、まだ接続していない端局を閉塞する。
    const int block_ret = potr_service_block(ha, &by_second, POTR_BLOCK_ALL_PATHS);

    // [手順] - 端局の DATA を経路 0 から届ける。この時点では、閉塞した端局と同じ端局だと分からない。
    sendData(first, "127.0.11.1", 0U, "unknown");
    const bool arrived = logs[0].waitForData("unknown");

    // [手順] - 同じセッションの DATA を経路 1 から届け、切断が通知されるまで待つ。
    sendData(second, "127.0.12.1", 1U, "recognized");
    const bool disconnected = logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000);
    sent.clear();

    // [手順] - 同じセッションの DATA を経路 0 から届け、監視の間隔の 3 回分だけ待つ。
    sendData(first, "127.0.11.1", 2U, "late");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const size_t blocked_count = sent.from(1U).size();

    // [手順] - 経路 0 のアドレスで解除する。
    const int unblock_ret = potr_service_unblock(ha, &by_first, POTR_BLOCK_ALL_PATHS);

    // Assert
    EXPECT_EQ(POTR_OK, block_ret); // [確認_正常系] - block_ret が POTR_OK であること。
    EXPECT_TRUE(arrived);          // [確認_正常系] - arrived が true であること。
    EXPECT_TRUE(disconnected);     // [確認_正常系] - disconnected が true であること。

    // [確認_正常系] - 通知の列が、同じ端局と分かった後の DATA を含まないこと。
    EXPECT_EQ("C unknown D", logs[0].sequence());
    EXPECT_EQ(0U, blocked_count); // [確認_正常系] - 切断した後の送出が 0 件であること。

    // [確認_正常系] - unblock_ret が POTR_OK であること。(経路 0 のアドレスが記録に加わったことの確認)
    EXPECT_EQ(POTR_OK, unblock_ret);
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-13: 閉塞して切断した端局の同じセッションのパケットが、記録にない経路 1 から届くと、そのアドレスも閉塞の記録に加わることの確認
// potr-req: id=POTR-SESSION-FUNC-018; uuid=0db8ae71-bc24-4806-82ea-a126f0afa90b
TEST_F(unicastRawGroupBlockTest, blocked_station_is_learned_from_its_session_on_another_path)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    ReceiveProgress progress; // [状態] - 受信スレッドが処理し終えたパケットを数えるようにする。
    progress.install(mock_cplat);
    const uint16_t port = allocPort();
    const TwoPathMembers members(true);
    const potr_global_config g = makeGlobal(100, 10000, 50);
    potr_service_def s = makeBaseGroupService(port, members.items, 2U);
    applyPsk(s);

    // [状態] - 事前共有鍵方式でメンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender first;
    RawUdpSender second;
    ASSERT_TRUE(first.open("127.0.13.1", port));  // [状態確認] - 経路 0 の送信側の open() の戻り値が true であること。
    ASSERT_TRUE(second.open("127.0.14.1", port)); // [状態確認] - 経路 1 の送信側の open() の戻り値が true であること。

    // [状態] - 端局の DATA を、指定した経路とセッションで送信するラムダ sendData() を用意する。
    const auto sendData =
        [&](RawUdpSender &from, const char *to, uint32_t session_id, uint32_t seq, const std::string &text)
    {
        const std::vector<uint8_t> elem = buildPlainDataPayload(text);
        const std::vector<uint8_t> packet =
            buildPskPacket(s.encrypt_key, kServiceId, 1000 + session_id, 0, session_id, seq, 0U, POTR_FLAG_DATA, 2U, 1U,
                           0U, seq + 1U, elem.data(), elem.size());
        from.sendTo(to, port, packet.data(), packet.size());
    };
    sendData(first, "127.0.11.1", 51U, 0U, "first"); // [状態] - 経路 0 だけから、セッション 51 で接続した状態にする。
    ASSERT_TRUE(logs[0].waitForData("first")); // [状態確認] - "first" を待つ waitForData() の戻り値が true であること。
    const potr_block_peer by_first = {2U, 0U, "127.0.13.1"};
    const potr_block_peer by_second = {2U, 0U, "127.0.14.1"};

    // Pre-Assert

    // Act
    const int block_ret = potr_service_block(ha, &by_first, POTR_BLOCK_ALL_PATHS); // [手順] - 端局を閉塞する。
    const bool disconnected = logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000);

    // [手順] - 閉塞する前のセッションの DATA を、経路 1 から届ける。
    sendData(second, "127.0.12.1", 51U, 1U, "same session");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    // [手順] - 再起動した後のセッションの DATA を、経路 1 から届ける。
    sendData(second, "127.0.12.1", 52U, 0U, "restarted");

    // [手順] - 届けたパケットを、メンバー 1 の受信スレッドが処理し終えるまで待つ。
    // [状態確認] - progress.waitProcessed() の戻り値が true であること。
    ASSERT_TRUE(progress.waitProcessed(3));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const std::string blocked_sequence = logs[0].sequence();

    // [手順] - 経路 1 のアドレスで解除する。
    const int unblock_ret = potr_service_unblock(ha, &by_second, POTR_BLOCK_ALL_PATHS);

    // Assert
    EXPECT_EQ(POTR_OK, block_ret); // [確認_正常系] - block_ret が POTR_OK であること。
    EXPECT_TRUE(disconnected);     // [確認_正常系] - disconnected が true であること。

    // [確認_正常系] - 経路 1 から届いた、再起動した後のセッションでも接続しないこと。
    EXPECT_EQ("C first D", blocked_sequence);

    // [確認_正常系] - unblock_ret が POTR_OK であること。(経路 1 のアドレスが記録に加わったことの確認)
    EXPECT_EQ(POTR_OK, unblock_ret);
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-13: 2 つの経路のアドレスで別々に閉塞した端局が、同じ端局と分かった時点で 1 件の記録になることの確認
// potr-req: id=POTR-SESSION-FUNC-018; uuid=0db8ae71-bc24-4806-82ea-a126f0afa90b
TEST_F(unicastRawGroupBlockTest, records_of_one_station_are_merged_when_recognized)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    ReceiveProgress progress; // [状態] - 受信スレッドが処理し終えたパケットを数えるようにする。
    progress.install(mock_cplat);
    const uint16_t port = allocPort();
    const TwoPathMembers members(true);
    const potr_global_config g = makeGlobal(100, 10000, 50);
    potr_service_def s = makeBaseGroupService(port, members.items, 2U);
    applyPsk(s);

    // [状態] - 事前共有鍵方式でメンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender first;
    RawUdpSender second;
    ASSERT_TRUE(first.open("127.0.13.1", port));  // [状態確認] - 経路 0 の送信側の open() の戻り値が true であること。
    ASSERT_TRUE(second.open("127.0.14.1", port)); // [状態確認] - 経路 1 の送信側の open() の戻り値が true であること。

    // [状態] - 端局の同じセッションの DATA を、指定した経路から送信するラムダ sendData() を用意する。
    const auto sendData = [&](RawUdpSender &from, const char *to, uint32_t seq, const std::string &text)
    {
        const std::vector<uint8_t> elem = buildPlainDataPayload(text);
        const std::vector<uint8_t> packet =
            buildPskPacket(s.encrypt_key, kServiceId, 1000, 0, 51U, seq, 0U, POTR_FLAG_DATA, 2U, 1U, 0U, seq + 1U,
                           elem.data(), elem.size());
        from.sendTo(to, port, packet.data(), packet.size());
    };
    sendData(first, "127.0.11.1", 0U, "first"); // [状態] - 端局が、経路 0 だけから接続した状態にする。
    ASSERT_TRUE(logs[0].waitForData("first")); // [状態確認] - "first" を待つ waitForData() の戻り値が true であること。
    const potr_block_peer by_first = {2U, 0U, "127.0.13.1"};
    const potr_block_peer by_second = {2U, 0U, "127.0.14.1"};
    size_t separate_total = 0U;
    size_t merged_total = 0U;
    size_t final_total = 7U;

    // Pre-Assert

    // Act
    // [手順] - 経路 1 のアドレスと経路 0 のアドレスで、端局を続けて閉塞する。この時点では、別の端局として記録する。
    const std::vector<int> block_rets = {potr_service_block(ha, &by_second, POTR_BLOCK_ALL_PATHS),
                                         potr_service_block(ha, &by_first, POTR_BLOCK_ALL_PATHS)};
    const int separate_ret = potr_service_get_blocks(ha, nullptr, 0U, &separate_total);

    // [手順] - 同じセッションの DATA を経路 1 から届け、同じ端局だと分からせる。
    sendData(second, "127.0.12.1", 1U, "recognized");

    // [手順] - 届けたパケットを、メンバー 1 の受信スレッドが処理し終えるまで待つ。
    // [状態確認] - progress.waitProcessed() の戻り値が true であること。
    ASSERT_TRUE(progress.waitProcessed(2));
    const int merged_ret = potr_service_get_blocks(ha, nullptr, 0U, &merged_total);

    // [手順] - 経路 0 のアドレスで、1 回だけ解除する。
    const int unblock_ret = potr_service_unblock(ha, &by_first, POTR_BLOCK_ALL_PATHS);
    const int final_ret = potr_service_get_blocks(ha, nullptr, 0U, &final_total);

    // Assert
    // [確認_正常系] - 閉塞の戻り値が 2 件とも POTR_OK であること。
    EXPECT_EQ(std::vector<int>(2U, POTR_OK), block_rets);
    EXPECT_EQ(POTR_OK, separate_ret);           // [確認_正常系] - separate_ret が POTR_OK であること。
    EXPECT_EQ(2U, separate_total);              // [確認_正常系] - 同じ端局と分かる前の一覧が 2 件であること。
    EXPECT_EQ(POTR_OK, merged_ret);             // [確認_正常系] - merged_ret が POTR_OK であること。
    EXPECT_EQ(1U, merged_total);                // [確認_正常系] - 同じ端局と分かった後の一覧が 1 件であること。
    EXPECT_EQ(POTR_OK, unblock_ret);            // [確認_正常系] - unblock_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, final_ret);              // [確認_正常系] - final_ret が POTR_OK であること。
    EXPECT_EQ(0U, final_total);                 // [確認_正常系] - 1 回の解除で、一覧が 0 件になること。
    EXPECT_EQ("C first D", logs[0].sequence()); // [確認_正常系] - 閉塞した後の DATA を受け取らないこと。
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

class unicastRawGroupBlockOpenTest : public unicastRawGroupBlockTest, public WithParamInterface<OpenParam>
{
};

// AC-14: 開く 2 つの関数のどちらでも、相手と経路を指定した最初の閉塞の一覧を渡すと、閉塞の範囲へ最初から何も送らないことの確認
// potr-req: id=POTR-SERVICE-FUNC-022; uuid=adb5bab2-f47c-497e-81a9-25019c7bd47e
TEST_P(unicastRawGroupBlockOpenTest, initial_blocks_take_effect_before_the_first_packet)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp 回数=PARAM]
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    const uint16_t port = allocPort();
    const TwoPathMembers members(false);
    potr_member_def three[3] = {members.items[0], members.items[1], {}};
    three[2].member_id = 3U;
    three[2].addr[0] = "127.0.15.1";
    three[2].addr[1] = "127.0.16.1";
    const potr_global_config g = makeGlobal(50, 10000, 50);
    const potr_service_def s = makeBaseGroupService(port, three, 3U);
    WorkDirectory work("tmp_group_block_open");
    const std::string config_path = (work.path / "service.json").string();
    const potr_block_peer third = {3U, 0U, nullptr};

    // [状態] - 同じ監視の間隔、ポート、名簿の設定ファイルを用意する。
    std::ofstream(config_path, std::ios::binary)
        << "{\"global\":{\"udp_health_interval\":\"50ms\",\"udp_health_timeout\":\"10s\"},\"services\":{\""
        << kServiceId << "\":{\"type\":\"unicast_raw_group\",\"port\":" << port
        << ",\"members\":{\"1\":{\"addr1\":\"127.0.11.1\",\"addr2\":\"127.0.12.1\"},"
           "\"2\":{\"addr1\":\"127.0.13.1\",\"addr2\":\"127.0.14.1\"},"
           "\"3\":{\"addr1\":\"127.0.15.1\",\"addr2\":\"127.0.16.1\"}}}}}";

    // [状態] - 局 3 と、経路 0 を閉塞する一覧を、同じ単位の重複を含めて用意する。
    const potr_block_entry blocks[3] = {{&third, POTR_BLOCK_ALL_PATHS}, {POTR_BLOCK_ALL_PEERS, 0U}, {&third, SIZE_MAX}};

    // Pre-Assert

    // Act
    // [手順] - param の関数で、一覧を指定してメンバー 1 のサービスを開き、局 2 の経路 1 への送出を確かめてから、監視の間隔の 6 回分だけ待つ。
    const int open_ret =
        (GetParam().uses_config != 0)
            ? potr_service_open_from_config(config_path.c_str(), kServiceId, POTR_ROLE_MEMBER, 1U, nullptr, 0U, blocks,
                                            3U, kCallbacks[0], &ha)
            : potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, blocks, 3U, kCallbacks[0], &ha, nullptr);
    ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - open_ret が POTR_OK であること。
    (void)waitUntil([&sent] { return countSentTo(sent.from(1U), "127.0.14.1") > 0U; });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const std::vector<SentPacket> packets = sent.from(1U);
    const std::vector<std::string> texts = readBlocks(ha);
    const int connect_ret = potr_peer_connect(ha, &third); // [手順] - 局 3 との接続を求める。

    // Assert
    EXPECT_EQ(POTR_ERR_BLOCKED, connect_ret); // [確認_異常系 回数=PARAM] - connect_ret が POTR_ERR_BLOCKED であること。

    // [確認_正常系 回数=PARAM] - 閉塞していない局 2 の経路 1 への送出があること。
    EXPECT_GT(countSentTo(packets, "127.0.14.1"), 0U);

    // [確認_正常系 回数=PARAM] - すべての送出が、局 2 の経路 1 へのものであること。
    EXPECT_EQ(packets.size(), countSentTo(packets, "127.0.14.1"));

    // [確認_正常系 回数=PARAM] - 一覧が、重複をまとめた 2 件であること。
    EXPECT_EQ(std::vector<std::string>({"3/*/", "0/0/"}), texts);
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系 回数=PARAM] - ha を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(Functions, unicastRawGroupBlockOpenTest,
                         Values(OpenParam{"open", 0}, OpenParam{"open_from_config", 1}),
                         [](const TestParamInfo<OpenParam> &param_info) { return std::string(param_info.param.name); });

// AC-10: まだ接続していない相手を閉塞しても、終了を通知するパケットを送らず、切断も通知しないことの確認
// potr-req: id=POTR-SESSION-FUNC-016; uuid=a5895a06-8ab8-4f17-9c51-5619839998f1
TEST_F(unicastRawGroupBlockTest, unconnected_peer_is_blocked_without_fin)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    const uint16_t port = allocPort();
    const TwoPathMembers members(false);
    const potr_global_config g = makeGlobal(50, 10000, 50);
    const potr_service_def s = makeBaseGroupService(port, members.items, 2U);
    const potr_block_peer second = {2U, 0U, nullptr};

    // [状態] - 相手を開かずに、メンバー 1 のサービスだけを開き、ha に保持する。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    // Pre-Assert

    // Act
    // [手順] - まだ接続していない相手を閉塞し、監視の間隔の 4 回分だけ待つ。
    const int block_ret = potr_service_block(ha, &second, POTR_BLOCK_ALL_PATHS);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    // Assert
    EXPECT_EQ(POTR_OK, block_ret); // [確認_正常系] - block_ret が POTR_OK であること。

    // [確認_正常系] - メンバー 1 が送出した FIN が 0 個であること。
    EXPECT_EQ(0U, sent.from(1U, POTR_FLAG_FIN).size());
    EXPECT_EQ("", logs[0].sequence());          // [確認_正常系] - 接続と切断のどちらも通知しないこと。
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-10: 証明書方式の相手を閉塞すると鍵を破棄し、解除した後に鍵の確立からやり直すことの確認
// potr-req: id=POTR-SESSION-FUNC-016; uuid=a5895a06-8ab8-4f17-9c51-5619839998f1
TEST_F(unicastRawGroupBlockTest, blocked_certificate_peer_restarts_the_key_agreement)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    porter_test_clock clock;  // [状態] - porter が読む単調時計を、テストから進められるようにする。
    clock.install(mock_cplat);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[0].cert_name = "urn:porter:peer";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    members[1].cert_name = "porter.test";
    const potr_global_config g = makeGlobal(100, kExpiryMs, 50);
    potr_service_def services[2] = {makeBaseGroupService(allocPort(), members, 2U), {}};
    CertificateFiles files[2] = {CertificateFiles("server"), CertificateFiles("client")};
    services[1] = services[0];
    files[0].apply(services[0]);
    files[1].apply(services[1]);

    // [状態] - メンバー 1 と 2 のサービスを、証明書方式で開く。
    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &services[0], POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U,
                                         kCallbacks[0], &ha, nullptr));

    // [状態確認] - メンバー 2 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &services[1], POTR_ROLE_MEMBER, 2U, nullptr, 0U, nullptr, 0U,
                                         kCallbacks[1], &hb, nullptr));

    for (EventLog *log : {&logs[0], &logs[1]})
    {
        // [状態確認] - POTR_EVENT_CONNECTED を待つ waitForEvent() の戻り値が true であること。
        ASSERT_TRUE(log->waitForEvent(POTR_EVENT_CONNECTED, 1U, 10000));
    }

    const int connected_established = readPeerState(ha, 2U).established;
    const potr_block_peer second = {2U, 0U, nullptr};

    // Pre-Assert

    // Act
    const int block_ret = potr_service_block(ha, &second, POTR_BLOCK_ALL_PATHS); // [手順] - 相手を閉塞する。
    const int blocked_established = readPeerState(ha, 2U).established;

    // [手順] - FIN による相手の切断の通知と期限の記録を待ち、時計を監視の期限より進めてから解除し、再び接続するまで待つ。
    // 相手は、FIN を受けてから監視の期限の間、同じセッションを受け入れない。
    const bool disconnected = logs[1].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000) && waitForFinRecorded(hb, 1U);
    clock.advance(kExpiryMs + 1000);
    sent.clear();
    const int unblock_ret = potr_service_unblock(ha, &second, POTR_BLOCK_ALL_PATHS);
    const bool reconnected = logs[0].waitForEvent(POTR_EVENT_CONNECTED, 2U, 20000);
    const std::vector<SentPacket> packets = sent.from(1U);

    // Assert
    EXPECT_EQ(1, connected_established); // [確認_正常系] - 接続中は、鍵を確立した状態であること。
    EXPECT_EQ(POTR_OK, block_ret);       // [確認_正常系] - block_ret が POTR_OK であること。
    EXPECT_EQ(0, blocked_established);   // [確認_正常系] - 閉塞した時点で、鍵を破棄した状態であること。
    EXPECT_TRUE(disconnected);           // [確認_正常系] - disconnected が true であること。
    EXPECT_EQ(POTR_OK, unblock_ret);     // [確認_正常系] - unblock_ret が POTR_OK であること。
    EXPECT_TRUE(reconnected);            // [確認_正常系] - reconnected が true であること。
    ASSERT_FALSE(packets.empty());       // [確認_正常系] - 解除した後の送出があること。

    // [確認_正常系] - 解除した後の最初の送出が、鍵の確立のパケットであること。
    EXPECT_NE(0, packets[0].flags() & POTR_FLAG_HANDSHAKE);
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hb)); // [確認_正常系] - hb を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-10: 閉塞した相手から届いた鍵の確立のパケットを、応答せずに破棄して通信記録に残し、解除した後は同じパケットに応答することの確認
// potr-req: id=POTR-SESSION-FUNC-016; uuid=a5895a06-8ab8-4f17-9c51-5619839998f1
TEST_F(unicastRawGroupBlockTest, handshake_from_blocked_peer_is_recorded_and_not_answered)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    ReceiveProgress progress; // [状態] - 受信スレッドが処理し終えたパケットを数えるようにする。
    progress.install(mock_cplat);
    WorkDirectory work("tmp_group_block_handshake");
    const std::string config_path = (work.path / "station.trace.jsonc").string();
    const std::string output_dir = (work.path / "output").generic_string();
    porter_test_write_trace_config(config_path, kServiceId, output_dir); // [状態] - 通信記録の専用ファイルを用意する。
    const uint16_t port = allocPort();
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[0].cert_name = "urn:porter:peer";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    members[1].cert_name = "porter.test";
    const potr_global_config g = makeGlobal(100, 10000, 50);
    potr_service_def services[2] = {makeBaseGroupService(port, members, 2U), {}};
    CertificateFiles files[2] = {CertificateFiles("server"), CertificateFiles("client")};
    services[1] = services[0];
    files[0].apply(services[0]);
    files[1].apply(services[1]);

    // [状態] - 鍵の確立を始める側のメンバー 1 だけを開き、最初に送出した鍵の確立のパケットを控えてから閉じる。
    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &services[0], POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U,
                                         kCallbacks[0], &ha, nullptr));

    // [状態確認] - メンバー 1 が鍵の確立のパケットを送出すること。
    ASSERT_TRUE(waitUntil([&sent] { return !sent.from(1U, POTR_FLAG_HANDSHAKE).empty(); }));
    ASSERT_EQ(POTR_OK, potr_service_close(ha)); // [状態確認] - ha を閉じる戻り値が POTR_OK であること。
    const std::vector<uint8_t> hello = sent.from(1U, POTR_FLAG_HANDSHAKE)[0].wire;

    // [状態] - メンバー 2 のサービスを、通信記録を有効にして開き、hb に保持する。
    // [状態確認] - メンバー 2 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &services[1], POTR_ROLE_MEMBER, 2U, nullptr, 0U, nullptr, 0U,
                                         kCallbacks[1], &hb, config_path.c_str()));
    RawUdpSender a;
    ASSERT_TRUE(a.open("127.0.11.1", port)); // [状態確認] - メンバー 1 の送信側の a.open() の戻り値が true であること。
    const potr_block_peer first = {1U, 0U, nullptr};

    // Pre-Assert

    // Act
    // [手順] - メンバー 1 を閉塞し、控えたパケットを 2 回届けて、監視の間隔の 5 回分だけ待つ。
    const int block_ret = potr_service_block(hb, &first, POTR_BLOCK_ALL_PATHS);
    a.sendTo("127.0.12.1", port, hello.data(), hello.size());
    a.sendTo("127.0.12.1", port, hello.data(), hello.size());

    // [手順] - 届けたパケットを、メンバー 2 の受信スレッドが処理し終えるまで待つ。
    // [状態確認] - progress.waitProcessed() の戻り値が true であること。
    ASSERT_TRUE(progress.waitProcessed(2));
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const size_t blocked_count = sent.from(2U).size();

    // [手順] - メンバー 1 の閉塞を解除し、同じパケットを届けて、応答を待つ。
    const int unblock_ret = potr_service_unblock(hb, &first, POTR_BLOCK_ALL_PATHS);
    a.sendTo("127.0.12.1", port, hello.data(), hello.size());
    const bool answered = waitUntil([&sent] { return !sent.from(2U, POTR_FLAG_HANDSHAKE).empty(); });
    const int close_ret = potr_service_close(hb);

    // Assert
    EXPECT_EQ(POTR_OK, block_ret); // [確認_正常系] - block_ret が POTR_OK であること。
    EXPECT_EQ(0U, blocked_count);  // [確認_正常系] - 閉塞中の送出が 0 件であること。

    // [確認_異常系] - 結果が BLOCKED の通信記録が、鍵の確立のパケットの 2 件であること。
    EXPECT_EQ(std::vector<uint32_t>(2U, POTR_FLAG_HANDSHAKE), readBlockedKinds(output_dir));
    EXPECT_EQ(POTR_OK, unblock_ret); // [確認_正常系] - unblock_ret が POTR_OK であること。

    // [確認_正常系] - 解除した後は、同じパケットに応答すること。(届けたパケットが正しいことの確認)
    EXPECT_TRUE(answered);
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系] - close_ret が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-10: 送出の直前の検査が、閉塞した相手と経路の宛先だけを閉塞中と判定し、範囲の中にある固定の相手の宛先を含めないことの確認
// potr-req: id=POTR-SESSION-FUNC-016; uuid=a5895a06-8ab8-4f17-9c51-5619839998f1
TEST_F(unicastRawGroupBlockTest, destination_check_covers_only_the_blocked_peer_and_path)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[0].addr[1] = "127.0.12.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.13.0/24";
    members[1].addr[1] = "127.0.14.0/24";
    members[2].member_id = 3U;
    members[2].addr[0] = "127.0.13.9";
    members[2].addr[1] = "127.0.14.9";
    const potr_global_config g = makeGlobal();
    const potr_service_def s = makeBaseGroupService(allocPort(), members, 3U);

    // [状態] - メンバー 2 が範囲、メンバー 3 がその範囲の中の固定の相手である名簿で、メンバー 1 のサービスを開く。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    const potr_block_peer range = {2U, 0U, nullptr};

    // [状態] - 経路と宛先を指定して検査の結果を返すラムダ check() を用意する。
    const auto check = [&](int path_index, const char *address)
    {
        ContextAccess access(ha);
        cplat_ipv4_endpoint endpoint = {};

        if (access.ctx == nullptr || cplat_ipv4_parse(address, &endpoint.address) != CPLAT_OK)
        {
            return -1;
        }

        return potr_internal_block_is_destination_blocked(access.ctx, path_index, &endpoint);
    };

    // Pre-Assert

    // Act
    const int block_ret = potr_service_block(ha, &range, 1U); // [手順] - 範囲のメンバーの経路 1 を閉塞する。

    // [手順] - 範囲の端局の経路 1 と経路 0、固定の相手の経路 1 の宛先を検査する。
    const std::vector<int> checks = {check(1, "127.0.14.1"), check(0, "127.0.13.1"), check(1, "127.0.14.9")};

    // Assert
    EXPECT_EQ(POTR_OK, block_ret); // [確認_正常系] - block_ret が POTR_OK であること。

    // [確認_正常系] - 範囲の端局の経路 1 の宛先だけを、閉塞中と判定すること。
    EXPECT_EQ(std::vector<int>({1, 0, 0}), checks);
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

class unicastRawGroupBlockResultTest : public unicastRawGroupTest, public WithParamInterface<ResultParam>
{
};

// AC-14: 閉塞の対象の誤りを、閉塞、解除、最初の閉塞の一覧で同じ戻り値にし、誤った一覧ではサービスを開かないことの確認
// potr-req: id=POTR-SERVICE-FUNC-023; uuid=8726a806-82d4-4825-b5f8-5e7a848988d0
TEST_P(unicastRawGroupBlockResultTest, invalid_targets_are_rejected)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp 回数=PARAM]
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    const ResultParam &param = GetParam();
    const uint16_t port = allocPort();
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    members[2].member_id = 3U;
    members[2].addr[0] = "127.0.13.0/24";
    const potr_global_config g = makeGlobal();
    const potr_service_def s = makeBaseGroupService(port, members, 3U);
    const potr_block_peer *peer = (param.uses_peer != 0) ? &param.peer : POTR_BLOCK_ALL_PEERS;
    const potr_block_entry entry = {peer, param.path_index};
    potr_context *handle = nullptr;
    potr_context *rejected = nullptr;

    // [状態] - メンバー 1 のサービスを開き、handle に保持する。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &handle,
                                         nullptr));

    // Pre-Assert

    // Act
    // [手順] - param の対象を指定して、potr_service_block() と potr_service_unblock() を呼び出す。
    const int block_ret = potr_service_block(handle, peer, param.path_index);
    const int unblock_ret = potr_service_unblock(handle, peer, param.path_index);
    const std::vector<std::string> blocks = readBlocks(handle);
    const int close_ret = potr_service_close(handle);
    sent.clear();

    // [手順] - param の対象の一覧を指定して potr_service_open() を呼び出す。
    const int open_ret =
        potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, &entry, 1U, kCallbacks[0], &rejected, nullptr);

    // Assert
    EXPECT_EQ(param.expected, block_ret);   // [確認_異常系 回数=PARAM] - block_ret が param.expected であること。
    EXPECT_EQ(param.expected, unblock_ret); // [確認_異常系 回数=PARAM] - unblock_ret が param.expected であること。
    EXPECT_TRUE(blocks.empty());            // [確認_異常系 回数=PARAM] - blocks が空であること。
    EXPECT_EQ(POTR_OK, close_ret);          // [確認_正常系 回数=PARAM] - close_ret が POTR_OK であること。
    EXPECT_EQ(param.expected, open_ret);    // [確認_異常系 回数=PARAM] - open_ret が param.expected であること。
    EXPECT_EQ(nullptr, rejected);           // [確認_異常系 回数=PARAM] - rejected が nullptr であること。
    EXPECT_TRUE(sent.from(1U).empty());     // [確認_異常系 回数=PARAM] - 開かなかったサービスの送出が 0 件であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(
    targets, unicastRawGroupBlockResultTest,
    Values(ResultParam{"unknown_member", {9U, 0U, nullptr}, POTR_BLOCK_ALL_PATHS, 1, POTR_ERR_NOT_FOUND},
           ResultParam{"zero_member", {0U, 0U, nullptr}, POTR_BLOCK_ALL_PATHS, 1, POTR_ERR_NOT_FOUND},
           ResultParam{"self", {1U, 0U, nullptr}, POTR_BLOCK_ALL_PATHS, 1, POTR_ERR_NOT_FOUND},
           ResultParam{"path_out_of_range", {2U, 0U, nullptr}, 1U, 1, POTR_ERR_INVALID_ARGUMENT},
           ResultParam{"service_path_out_of_range", {0U, 0U, nullptr}, 1U, 0, POTR_ERR_INVALID_ARGUMENT},
           ResultParam{"unreadable_address", {3U, 0U, "station"}, POTR_BLOCK_ALL_PATHS, 1, POTR_ERR_INVALID_ARGUMENT},
           ResultParam{
               "address_outside_range", {3U, 0U, "127.0.14.1"}, POTR_BLOCK_ALL_PATHS, 1, POTR_ERR_INVALID_ARGUMENT},
           ResultParam{
               "address_for_fixed_member", {2U, 0U, "127.0.12.1"}, POTR_BLOCK_ALL_PATHS, 1, POTR_ERR_INVALID_ARGUMENT}),
    [](const TestParamInfo<ResultParam> &param_info) { return std::string(param_info.param.name); });

// AC-14: 一覧が NULL で件数が 0 以外の場合と、ハンドルや件数の格納先が NULL の場合の戻り値の確認
// potr-req: id=POTR-SERVICE-FUNC-023; uuid=8726a806-82d4-4825-b5f8-5e7a848988d0
TEST_F(unicastRawGroupBlockTest, null_arguments_are_rejected)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    const TwoPathMembers members(false);
    const potr_global_config g = makeGlobal();
    const potr_service_def s = makeBaseGroupService(allocPort(), members.items, 2U);
    potr_context *rejected = nullptr;
    size_t total = 7U;

    // [状態] - サービスを開いて閉じ、無効なハンドルを ha に残す。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    potr_block_info item = {};
    const int no_total_ret = potr_service_get_blocks(ha, &item, 1U, nullptr);
    const int no_items_ret = potr_service_get_blocks(ha, nullptr, 1U, &total);
    ASSERT_EQ(POTR_OK, potr_service_close(ha)); // [状態確認] - potr_service_close() の戻り値が POTR_OK であること。

    // Pre-Assert

    // Act
    // [手順] - blocks に NULL、block_count に 1 を指定して potr_service_open() を呼び出す。
    const int open_ret =
        potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 1U, kCallbacks[0], &rejected, nullptr);

    // [手順] - NULL のハンドルと、閉じたハンドルで、閉塞、解除、一覧、接続の関数を呼び出す。
    const std::vector<int> null_rets = {
        potr_service_block(nullptr, nullptr, SIZE_MAX), potr_service_unblock(nullptr, nullptr, SIZE_MAX),
        potr_service_get_blocks(nullptr, nullptr, 0U, &total), potr_peer_connect(nullptr, nullptr)};
    const std::vector<int> closed_rets = {
        potr_service_block(ha, nullptr, SIZE_MAX), potr_service_unblock(ha, nullptr, SIZE_MAX),
        potr_service_get_blocks(ha, nullptr, 0U, &total), potr_peer_connect(ha, nullptr)};

    // Assert
    // [確認_異常系] - open_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, open_ret);
    EXPECT_EQ(nullptr, rejected); // [確認_異常系] - rejected が nullptr であること。

    // [確認_異常系] - no_total_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, no_total_ret);

    // [確認_異常系] - no_items_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, no_items_ret);

    // [確認_異常系] - null_rets の 4 件が、すべて POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(std::vector<int>(4U, POTR_ERR_INVALID_ARGUMENT), null_rets);

    // [確認_異常系] - closed_rets の 4 件が、すべて POTR_ERR_INVALID_HANDLE であること。
    EXPECT_EQ(std::vector<int>(4U, POTR_ERR_INVALID_HANDLE), closed_rets);
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

class unicastRawGroupConnectTest : public unicastRawGroupTest, public WithParamInterface<ConnectParam>
{
};

// AC-16: 監視の間隔を待たずに接続を始め、鍵の確立を相手が始める側では相手の再試行を待つことの確認
// potr-req: id=POTR-SESSION-FUNC-019; uuid=2dbe7de8-6296-457b-afd2-59abdac840d8
// potr-req: id=POTR-HEALTH-FUNC-017; uuid=0041faba-495c-4e46-afe3-3ac87508a50d
TEST_P(unicastRawGroupConnectTest, connection_starts_without_waiting_for_the_interval)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp 回数=PARAM]
    const ConnectParam &param = GetParam();
    porter_test_clock clock; // [状態] - porter が読む単調時計を、テストから進められるようにする。
    clock.install(mock_cplat);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 2U;
    members[1].addr[0] = (param.is_range != 0) ? "127.0.12.0/24" : "127.0.12.1";
    const potr_global_config g = makeGlobal(kLongInterval, kLongInterval * 3);
    potr_service_def services[2] = {makeBaseGroupService(allocPort(), members, 2U), {}};
    CertificateFiles files[2] = {CertificateFiles("server"), CertificateFiles("client")};
    services[1] = services[0];

    if (param.uses_certificate != 0)
    {
        members[0].cert_name = "urn:porter:peer";
        members[1].cert_name = "porter.test";
        files[0].apply(services[0]);
        files[1].apply(services[1]);
    }
    else
    {
        applyPsk(services[0]);
        applyPsk(services[1]);
    }

    const potr_block_entry all = {POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS};
    potr_context *handles[2] = {};

    for (uint32_t i = 0U; i < 2U; i++)
    {
        // [状態] - 開いた時点の PING と鍵の確立で接続しないよう、サービス全体を閉塞した状態で、局 1 と局 2 を開く。
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&g, &services[i], POTR_ROLE_MEMBER, i + 1U, nullptr, 0U, &all, 1U,
                                             kCallbacks[i], &handles[i], nullptr));
    }

    potr_context *caller = handles[param.caller - 1U];
    potr_context *partner = handles[2U - param.caller];
    EventLog &caller_log = logs[param.caller - 1U];
    const uint32_t other = 3U - param.caller;
    const potr_block_peer peer = {other, 0U, (other == 2U && param.is_range != 0) ? "127.0.12.1" : nullptr};

    // [状態] - 開いた時点の処理が終わるまで 300 ミリ秒待ち、時計を止める。止めている間は、定期の PING も、鍵の確立の再送も始まらない。
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    clock.stop();

    // Pre-Assert

    // Act
    const int blocked_ret = potr_peer_connect(caller, &peer); // [手順] - 閉塞中に potr_peer_connect() を呼び出す。

    // [手順] - 呼び出す局の閉塞を解除する。
    const int unblock_ret = potr_service_unblock(caller, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);

    // [手順] - 解除で始まった通信のパケットを、閉塞中の相手が捨て終えるまで 300 ミリ秒待つ。
    std::this_thread::sleep_for(std::chrono::milliseconds(300));

    // [手順] - 鍵の確立を相手が始める構成では相手の閉塞を続け、ほかの構成では相手の閉塞も解除する。
    int partner_ret =
        (param.is_immediate != 0) ? potr_service_unblock(partner, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS) : POTR_OK;
    const int connect_ret = potr_peer_connect(caller, &peer); // [手順] - 解除の後に potr_peer_connect() を呼び出す。

    // [手順] - 接続が通知されるまで待機する。鍵の確立を相手が始める構成では、1 秒の間、接続しないことを確かめる。
    const bool connected = caller_log.waitForEvent(POTR_EVENT_CONNECTED, 1U, (param.is_immediate != 0) ? 10000 : 1000);
    clock.resume(); // [手順] - 時計を動かす。

    if (param.is_immediate == 0)
    {
        // [手順] - 相手の閉塞を解除し、相手に鍵の確立を始めさせる。
        partner_ret = potr_service_unblock(partner, POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    }

    const bool connected_finally = caller_log.waitForEvent(POTR_EVENT_CONNECTED, 1U, 10000);
    const int repeated_ret = potr_peer_connect(caller, &peer); // [手順] - もう一度 potr_peer_connect() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_ERR_BLOCKED, blocked_ret); // [確認_異常系 回数=PARAM] - blocked_ret が POTR_ERR_BLOCKED であること。
    EXPECT_EQ(POTR_OK, unblock_ret);          // [確認_正常系 回数=PARAM] - unblock_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, partner_ret);          // [確認_正常系 回数=PARAM] - partner_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, connect_ret);          // [確認_正常系 回数=PARAM] - connect_ret が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 時計を止めた間 (再送も監視の間隔も来ない間) に接続したかどうかが、param.is_immediate と一致すること。
    EXPECT_EQ(param.is_immediate != 0, connected);

    // [確認_正常系 回数=PARAM] - 相手の閉塞も解除した後に、接続が通知されること。
    EXPECT_TRUE(connected_finally);
    EXPECT_EQ(POTR_OK, repeated_ret); // [確認_正常系 回数=PARAM] - repeated_ret が POTR_OK であること。

    for (potr_context *handle : handles)
    {
        // [確認_正常系 回数=PARAM*2] - potr_service_close() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_service_close(handle));
    }
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(
    configurations, unicastRawGroupConnectTest,
    Values(ConnectParam{"psk_fixed", 0, 0, 1U, 1}, ConnectParam{"psk_unknown_station", 0, 1, 1U, 1},
           ConnectParam{"psk_from_station", 0, 1, 2U, 1}, ConnectParam{"certificate_initiator", 1, 0, 1U, 1},
           ConnectParam{"certificate_responder", 1, 0, 2U, 0},
           ConnectParam{"certificate_station_initiator", 1, 1, 2U, 1},
           ConnectParam{"certificate_station_responder", 1, 1, 1U, 0}),
    [](const TestParamInfo<ConnectParam> &param_info) { return std::string(param_info.param.name); });

// AC-16: 開いた直後の、鍵の確立の最初のパケットへの応答が届く前に接続を求めても、監視の間隔を待たずに接続することの確認
// potr-req: id=POTR-SESSION-FUNC-019; uuid=2dbe7de8-6296-457b-afd2-59abdac840d8
TEST_F(unicastRawGroupBlockTest, connect_before_the_first_answer_does_not_delay_the_connection)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[0].cert_name = "urn:porter:peer";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    members[1].cert_name = "porter.test";
    const potr_global_config g = makeGlobal(kLongInterval, kLongInterval * 3);
    potr_service_def services[2] = {makeBaseGroupService(allocPort(), members, 2U), {}};
    CertificateFiles files[2] = {CertificateFiles("server"), CertificateFiles("client")};
    services[1] = services[0];
    files[0].apply(services[0]);
    files[1].apply(services[1]);
    std::atomic<int> answers{0};

    // [状態] - cplat_socket_watch_sendto() が、局 2 が送る鍵の確立の最初のパケットだけを、100 ミリ秒遅らせて送るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_sendto(_, _, _, _, _, _))
        .WillByDefault(
            [&answers](cplat_socket_watch *watch, const void *buf, size_t size, const cplat_ipv4_endpoint *to,
                       size_t *sent, cplat_error *detail)
            {
                const uint8_t *bytes = static_cast<const uint8_t *>(buf);

                if (readBe(bytes + POTR_PKT_OFF_MEMBER_ID, 4U) == 2U &&
                    (readBe(bytes + POTR_PKT_OFF_FLAGS, 2U) & POTR_FLAG_HANDSHAKE) != 0U && answers.fetch_add(1) == 0)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                return delegate_real_cplat_socket_watch_sendto(watch, buf, size, to, sent, detail);
            });
    const potr_block_peer second = {2U, 0U, nullptr};

    // [状態] - 応答する側の局 2 と、鍵の確立を始める側の局 1 を、この順に開く。
    // [状態確認] - メンバー 2 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &services[1], POTR_ROLE_MEMBER, 2U, nullptr, 0U, nullptr, 0U,
                                         kCallbacks[1], &hb, nullptr));

    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &services[0], POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U,
                                         kCallbacks[0], &ha, nullptr));

    // [状態確認] - 局 2 が、最初のパケットへの応答を送り始めていること。
    ASSERT_TRUE(waitUntil([&answers] { return answers.load() != 0; }));

    // Pre-Assert

    // Act
    // [手順] - 応答が届く前に、potr_peer_connect(ha, &second) を呼び出す。
    const int connect_ret = potr_peer_connect(ha, &second);
    const bool connected = logs[0].waitForEvent(POTR_EVENT_CONNECTED, 1U, 10000);

    // Assert
    EXPECT_EQ(POTR_OK, connect_ret); // [確認_正常系] - connect_ret が POTR_OK であること。

    // [確認_正常系] - 監視の間隔 (60 秒) より前に、接続が通知されること。
    EXPECT_TRUE(connected);
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(hb)); // [確認_正常系] - hb を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-16: 接続を求める相手の誤りと、相手の閉塞の戻り値の確認
// potr-req: id=POTR-SESSION-FUNC-019; uuid=2dbe7de8-6296-457b-afd2-59abdac840d8
TEST_F(unicastRawGroupBlockTest, connect_reports_invalid_and_blocked_peers)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    members[2].member_id = 3U;
    members[2].addr[0] = "127.0.13.0/24";
    const potr_global_config g = makeGlobal(kLongInterval, kLongInterval * 3);
    const potr_service_def s = makeBaseGroupService(allocPort(), members, 3U);

    // [状態] - メンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    const potr_block_peer unknown = {9U, 0U, nullptr};
    const potr_block_peer self = {1U, 0U, nullptr};
    const potr_block_peer range = {3U, 0U, nullptr};
    const potr_block_peer outside = {3U, 0U, "127.0.14.1"};
    const potr_block_peer node = {2U, 0U, nullptr};
    const potr_block_peer station = {3U, 0U, "127.0.13.1"};
    const potr_block_peer other_station = {3U, 0U, "127.0.13.2"};

    // [状態] - 固定の局 2 と、範囲の端局 127.0.13.1 の経路 0 を閉塞する。
    // [状態確認] - 局 2 を指定した potr_service_block() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_block(ha, &node, POTR_BLOCK_ALL_PATHS));

    // [状態確認] - 端局を指定した potr_service_block() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_block(ha, &station, 0U));

    // Pre-Assert

    // Act
    const int null_ret = potr_peer_connect(ha, nullptr);     // [手順] - 相手に NULL を指定する。
    const int unknown_ret = potr_peer_connect(ha, &unknown); // [手順] - 名簿にないメンバー ID を指定する。
    const int self_ret = potr_peer_connect(ha, &self);       // [手順] - 自局を指定する。
    const int range_ret = potr_peer_connect(ha, &range);     // [手順] - 範囲のメンバーでアドレスを省く。
    const int outside_ret = potr_peer_connect(ha, &outside); // [手順] - 範囲の外のアドレスを指定する。
    const int node_ret = potr_peer_connect(ha, &node);       // [手順] - 閉塞した固定の局を指定する。

    // [手順] - 全経路を閉塞した、認識していない端局を指定する。
    const int station_ret = potr_peer_connect(ha, &station);

    // [手順] - 閉塞していない、認識していない端局を指定する。
    const int other_ret = potr_peer_connect(ha, &other_station);

    // Assert
    // [確認_異常系] - null_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_ret);
    EXPECT_EQ(POTR_ERR_NOT_FOUND, unknown_ret); // [確認_異常系] - unknown_ret が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, self_ret);    // [確認_異常系] - self_ret が POTR_ERR_NOT_FOUND であること。

    // [確認_異常系] - range_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, range_ret);

    // [確認_異常系] - outside_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, outside_ret);
    EXPECT_EQ(POTR_ERR_BLOCKED, node_ret);      // [確認_異常系] - node_ret が POTR_ERR_BLOCKED であること。
    EXPECT_EQ(POTR_ERR_BLOCKED, station_ret);   // [確認_異常系] - station_ret が POTR_ERR_BLOCKED であること。
    EXPECT_EQ(POTR_OK, other_ret);              // [確認_正常系] - other_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// 接続を求める関数と閉塞の関数が、時刻の取得と領域の確保の失敗を、それぞれの戻り値で知らせ、サービスを続けられることの確認
// potr-req: id=POTR-SESSION-FUNC-019; uuid=2dbe7de8-6296-457b-afd2-59abdac840d8
TEST_F(unicastRawGroupBlockTest, connect_and_block_report_failures_of_clock_and_memory)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 3U;
    members[1].addr[0] = "127.0.13.0/24";
    const potr_global_config g = makeGlobal(kLongInterval, kLongInterval * 3);
    const potr_service_def s = makeBaseGroupService(allocPort(), members, 2U);
    const std::thread::id caller = std::this_thread::get_id();
    std::atomic<bool> clock_fails{false};
    std::atomic<bool> allocation_fails{false};

    // [状態] - clock_fails が真の間、このスレッドの cplat_monotonic_time_now() だけが CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&clock_fails, caller](cplat_monotonic_time *now)
            {
                const bool fails = clock_fails.load() && std::this_thread::get_id() == caller;

                return fails ? CPLAT_ERR_UNKNOWN : delegate_real_cplat_monotonic_time_now(now);
            });

    // [状態] - allocation_fails が真の間、このスレッドの cplat_calloc() だけが NULL を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_calloc(_, _))
        .WillByDefault(
            [&allocation_fails, caller](size_t count, size_t size)
            {
                const bool fails = allocation_fails.load() && std::this_thread::get_id() == caller;

                return fails ? nullptr : delegate_real_cplat_calloc(count, size);
            });

    // [状態] - メンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    const potr_block_peer station = {3U, 0U, "127.0.13.1"};
    size_t blocks_after_failure = 99U;

    // Pre-Assert

    // Act
    clock_fails.store(true);
    const int clock_ret = potr_peer_connect(ha, &station); // [手順] - 時刻を取得できない状態で、端局を指定する。

    // [手順] - 時刻を取得できない状態で、端局を閉塞する。
    const int block_ret = potr_service_block(ha, &station, POTR_BLOCK_ALL_PATHS);
    const int list_ret = potr_service_get_blocks(ha, nullptr, 0U, &blocks_after_failure);
    clock_fails.store(false);
    allocation_fails.store(true);
    const int memory_ret = potr_peer_connect(ha, &station); // [手順] - 領域を確保できない状態で、端局を指定する。
    allocation_fails.store(false);
    const int retried_ret = potr_peer_connect(ha, &station); // [手順] - どちらの失敗もない状態で、端局を指定する。

    // Assert
    EXPECT_EQ(POTR_ERR_IO, clock_ret);   // [確認_異常系] - clock_ret が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, block_ret);   // [確認_異常系] - block_ret が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_OK, list_ret);        // [確認_正常系] - list_ret が POTR_OK であること。
    EXPECT_EQ(0U, blocks_after_failure); // [確認_異常系] - 失敗した閉塞の記録が残らないこと。

    // [確認_異常系] - memory_ret が POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, memory_ret);
    EXPECT_EQ(POTR_OK, retried_ret);            // [確認_正常系] - retried_ret が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// 閉塞の関数を、通知の関数の中から呼び出せることの確認
// potr-req: id=POTR-SERVICE-FUNC-021; uuid=64c22202-1119-406b-aa2d-f17b0937daa0
TEST_F(unicastRawGroupBlockTest, functions_can_be_called_from_the_callback)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    static std::atomic<potr_context *> s_handle{nullptr};
    static std::mutex s_result_mutex;
    static std::vector<int> s_results;
    static EventLog s_log;
    const uint16_t port = allocPort();
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    const potr_global_config g = makeGlobal(100, 10000, 50);
    const potr_service_def s = makeBaseGroupService(port, members, 2U);
    s_results.clear();
    s_log.clear();

    // [状態] - DATA の通知の中で、局 2 の閉塞、一覧、接続、解除の関数を順に呼び出すコールバックを用意する。
    const potr_recv_fn callback =
        [](int64_t service_id, potr_peer_id peer_id, potr_event event, const void *data, size_t size)
    {
        if (event == POTR_EVENT_DATA)
        {
            const potr_block_peer node = {2U, 0U, nullptr};
            potr_context *handle = s_handle.load();
            size_t total = 0U;
            std::lock_guard<std::mutex> guard(s_result_mutex);
            s_results.push_back(potr_service_block(handle, &node, POTR_BLOCK_ALL_PATHS));
            s_results.push_back(potr_service_get_blocks(handle, nullptr, 0U, &total));
            s_results.push_back(potr_peer_connect(handle, &node));
            s_results.push_back(potr_service_unblock(handle, &node, POTR_BLOCK_ALL_PATHS));
        }

        s_log.push(service_id, peer_id, event, data, size);
    };

    // [状態] - メンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, callback, &ha, nullptr));
    s_handle.store(ha);
    RawUdpSender b;
    ASSERT_TRUE(b.open("127.0.12.1", port)); // [状態確認] - メンバー 2 の送信側の b.open() の戻り値が true であること。
    const std::vector<uint8_t> packet = buildPlainPacket(2U, 1000, 41U, 0U, 0U, POTR_FLAG_DATA, 1U, "x");

    // Pre-Assert

    // Act
    b.sendTo("127.0.11.1", port, packet.data(), packet.size()); // [手順] - 局 2 の DATA を届ける。
    const bool arrived = s_log.waitForData("x", 10000);
    const bool disconnected = s_log.waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000);

    // Assert
    EXPECT_TRUE(arrived);      // [確認_正常系] - arrived が true であること。
    EXPECT_TRUE(disconnected); // [確認_正常系] - disconnected が true であること。

    {
        std::lock_guard<std::mutex> guard(s_result_mutex);

        // [確認_正常系] - 閉塞、一覧、解除が POTR_OK、閉塞中の接続が POTR_ERR_BLOCKED であること。
        EXPECT_EQ(std::vector<int>({POTR_OK, POTR_OK, POTR_ERR_BLOCKED, POTR_OK}), s_results);
    }

    EXPECT_EQ(POTR_OK, potr_service_close(ha)); // [確認_正常系] - ha を閉じる戻り値が POTR_OK であること。
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]
