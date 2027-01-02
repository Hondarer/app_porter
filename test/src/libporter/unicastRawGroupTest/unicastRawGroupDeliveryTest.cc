/**
 *******************************************************************************
 *  @file           unicastRawGroupDeliveryTest.cc
 *  @brief          unicast_raw_group の、同居するサービスの分離、全員送信の対象、未送信の DATA、資源、送出番号の結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/24
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include "unicast_raw_group_test_support.h"

#include <map>
#include <set>
#include <tuple>

namespace
{

EventLog *s_other_log = nullptr; /* GROUP ではない同居サービスの通知の記録。 */

void onOtherEvent(int64_t service_id, potr_peer_id peer_id, potr_event event, const void *data, size_t size)
{
    if (s_other_log != nullptr)
    {
        s_other_log->push(service_id, peer_id, event, data, size);
    }
}

/** パケットのサービス ID を書き換えます。 */
std::vector<uint8_t> withServiceId(std::vector<uint8_t> packet, int64_t service_id)
{
    writeBe64(packet.data(), static_cast<uint64_t>(service_id));
    return packet;
}

/** 通知されたイベントのサービス ID の種類です。 */
std::set<int64_t> serviceIds(EventLog &log)
{
    std::lock_guard<std::mutex> lock(log.mu);
    std::set<int64_t> ids;

    for (const RecordedEvent &event : log.events)
    {
        ids.insert(event.service_id);
    }

    return ids;
}

/** 認証の方式と、相手の種類です。 */
struct UnsentParam
{
    const char *name;
    int uses_encryption; /**< 事前共有鍵方式で暗号化するなら 1。 */
    int is_range;        /**< 相手が範囲の端局なら 1。 */
};

void PrintTo(const UnsentParam &, std::ostream *);
void PrintTo(const UnsentParam &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", uses_encryption: " << p.uses_encryption << ", is_range: " << p.is_range;
}

} // namespace

class unicastRawGroupDeliveryTest : public unicastRawGroupTest
{
};

// AC-02: GROUP の個別送信で、宛先なしの POTR_PEER_NA と割り当てていない peer_id を拒否し、何も送出しないことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupDeliveryTest, unspecified_and_unassigned_destinations_are_rejected)
{
    // Arrange
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    const potr_global_config g = makeGlobal();
    const potr_service_def s = makeBaseGroupService(allocPort(), members, 2U);
    potr_context *ha = nullptr;

    // [状態] - メンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    // Pre-Assert

    // Act
    // [手順] - POTR_PEER_NA を指定して potr_service_send() を呼び出す。
    const int na_ret = potr_service_send(ha, POTR_PEER_NA, "x", 1U, POTR_SEND_BLOCKING, nullptr);

    // [手順] - 割り当てていない 999 を指定して potr_service_send() を呼び出す。
    const int unassigned_ret = potr_service_send(ha, 999U, "x", 1U, POTR_SEND_BLOCKING, nullptr);
    const size_t data_count = sent.from(1U, POTR_FLAG_DATA).size();

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, na_ret);  // [確認_異常系] - na_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_NOT_FOUND, unassigned_ret); // [確認_異常系] - unassigned_ret が POTR_ERR_NOT_FOUND であること。
    EXPECT_EQ(0U, data_count);                     // [確認_異常系] - data_count が 0 であること。

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-20: 全員送信で、一部の相手への送出だけを OS が拒むと、その相手の結果だけが POTR_ERR_IO になり、全体が POTR_ERR_PARTIAL になることの確認
// potr-req: id=POTR-TRANSPORT-FUNC-016; uuid=505b727f-7489-4fae-9560-9fef6931754f
TEST_F(unicastRawGroupDeliveryTest, refused_peer_makes_send_to_all_partial)
{
    // Arrange
    // [サブ手順参照 名前=unicastRawGroupTest.SetUp]
    std::atomic<int> is_refusing{0};
    cplat_ipv4_endpoint refused = {};

    // [状態確認] - 拒む宛先を作る makeEndpoint() の戻り値が true であること。
    ASSERT_TRUE(makeEndpoint("127.0.12.1", 0U, &refused));

    // [状態] - cplat_socket_watch_sendto() から、is_refusing が 1 の間は局 2 への送出を CPLAT_ERR_UNKNOWN で拒み、それ以外は実関数の結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_sendto(_, _, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *watch, const void *buf, size_t size, const cplat_ipv4_endpoint *to, size_t *sent,
                cplat_error *detail)
            {
                if (is_refusing.load() != 0 && to->address == refused.address)
                {
                    *sent = 0U;
                    return static_cast<int>(CPLAT_ERR_UNKNOWN);
                }

                return delegate_real_cplat_socket_watch_sendto(watch, buf, size, to, sent, detail);
            });

    // [状態] - cplat_socket_watch_sendto_multi() から、先頭の宛先に同じ規則を当てはめ、1 個だけを送るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_sendto_multi(_, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *watch, const cplat_socket_datagram *datagrams, size_t, size_t *sent,
                cplat_error *detail)
            {
                if (is_refusing.load() != 0 && datagrams[0].endpoint->address == refused.address)
                {
                    *sent = 0U;
                    return static_cast<int>(CPLAT_ERR_UNKNOWN);
                }

                return delegate_real_cplat_socket_watch_sendto_multi(watch, datagrams, 1U, sent, detail);
            });
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    members[2].member_id = 3U;
    members[2].addr[0] = "127.0.13.1";
    const potr_global_config g = makeGlobal();
    const potr_service_def s = makeBaseGroupService(allocPort(), members, 3U);
    potr_context *handles[3] = {};

    for (uint32_t i = 0U; i < 3U; i++)
    {
        // [状態] - 固定の局 1、2、3 のサービスを開き、handles に保持する。
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, i + 1U, nullptr, 0U, nullptr, 0U, kCallbacks[i],
                                             &handles[i], nullptr));
    }

    potr_peer_id second = POTR_PEER_NA;
    potr_peer_id third = POTR_PEER_NA;

    // [状態確認] - 局 2 の検索の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(handles[0], 2U, &second));

    // [状態確認] - 局 3 の検索の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(handles[0], 3U, &third));
    potr_send_result items[2][2] = {};
    potr_send_results results[2] = {{items[0], 2U, 9U}, {items[1], 2U, 9U}};

    // Pre-Assert

    // Act
    is_refusing.store(1); // [手順] - 局 2 への送出を拒むようにし、局 1 から全員へ "partial" を送る。
    const int partial_ret =
        potr_service_send(handles[0], POTR_PEER_ALL, "partial", 7U, POTR_SEND_BLOCKING, &results[0]);

    is_refusing.store(0); // [手順] - 局 2 への送出を拒まないようにし、局 1 から全員へ "all" を送る。
    const int all_ret = potr_service_send(handles[0], POTR_PEER_ALL, "all", 3U, POTR_SEND_BLOCKING, &results[1]);
    const bool arrived = logs[1].waitForData("all", 10000) && logs[2].waitForData("all", 10000);

    // Assert
    EXPECT_EQ(POTR_ERR_PARTIAL, partial_ret); // [確認_異常系] - partial_ret が POTR_ERR_PARTIAL であること。
    EXPECT_EQ(2U, results[0].total);          // [確認_異常系] - results[0].total が 2 であること。
    EXPECT_EQ(second, items[0][0].peer_id);   // [確認_異常系] - items[0][0].peer_id が second と一致すること。

    // [確認_異常系] - 送出を拒まれた局 2 の結果が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, items[0][0].result);
    EXPECT_EQ(third, items[0][1].peer_id);  // [確認_正常系] - items[0][1].peer_id が third と一致すること。
    EXPECT_EQ(POTR_OK, items[0][1].result); // [確認_正常系] - 局 3 の結果が POTR_OK であること。
    EXPECT_EQ(POTR_OK, all_ret);            // [確認_正常系] - 拒まれなくなった後の全員送信が POTR_OK であること。
    EXPECT_TRUE(arrived);                   // [確認_正常系] - 局 2 と局 3 に "all" が届くこと。

    // [確認_異常系] - 局 2 に届いたデータが "all" だけであること。(拒まれたデータが後から届かないことの確認)
    EXPECT_EQ(std::vector<std::string>({"all"}), logs[1].dataPayloads());

    // [確認_正常系] - 局 3 に、"partial" と "all" が送った順に届くこと。
    EXPECT_EQ(std::vector<std::string>({"partial", "all"}), logs[2].dataPayloads());

    for (potr_context *handle : handles)
    {
        // [確認_正常系 回数=3] - handle を閉じる戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_service_close(handle));
    }
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-05: 同じポートを異なるアドレスで使う別の GROUP と別の種別のサービスに、互いのデータと宛先を誤ったデータを通知しないことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupDeliveryTest, colocated_services_do_not_receive_each_other)
{
    // Arrange
    constexpr int64_t kSecondGroupId = kServiceId + 1;
    constexpr int64_t kOnewayId = kServiceId + 2;
    const uint16_t port = allocPort();
    const potr_global_config g = makeGlobal(100, 10000, 50);
    potr_member_def first_members[2] = {};
    potr_member_def second_members[3] = {};
    first_members[0].member_id = 1U;
    first_members[0].addr[0] = "127.0.11.1";
    first_members[1].member_id = 2U;
    first_members[1].addr[0] = "127.0.12.1";
    second_members[0].member_id = 1U;
    second_members[0].addr[0] = "127.0.13.1";
    second_members[1].member_id = 2U;
    second_members[1].addr[0] = "127.0.14.1";
    second_members[2].member_id = 3U;
    second_members[2].addr[0] = "127.0.16.1";
    const potr_service_def first = makeBaseGroupService(port, first_members, 2U);
    potr_service_def second = makeBaseGroupService(port, second_members, 3U);
    second.service_id = kSecondGroupId;
    potr_service_def oneway = makeBaseGroupService(0U, nullptr, 0U);
    oneway.service_id = kOnewayId;
    oneway.type = POTR_TYPE_UNICAST_RAW;
    oneway.dst_port = port;
    cplat_strcpy(oneway.src_addr[0], sizeof(oneway.src_addr[0]), "127.0.16.1");
    cplat_strcpy(oneway.dst_addr[0], sizeof(oneway.dst_addr[0]), "127.0.15.1");
    EventLog other_log;
    s_other_log = &other_log;
    potr_context *handles[5] = {};

    for (size_t i = 0U; i < 4U; i++)
    {
        const potr_service_def &service = (i < 2U) ? first : second;

        // [状態] - 2 つの GROUP のメンバー 1 と 2 を、同じポートで、それぞれ別のアドレスに開く。
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&g, &service, POTR_ROLE_MEMBER, static_cast<uint32_t>(i % 2U + 1U),
                                             nullptr, 0U, nullptr, 0U, kCallbacks[i], &handles[i], nullptr));
    }

    // [状態] - 同じポートを別のアドレスで使う、unicast_raw の受信役を開く。
    // [状態確認] - 受信役の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_service_open(&g, &oneway, POTR_ROLE_RECEIVER, 0U, nullptr, 0U, nullptr, 0U, onOtherEvent,
                                         &handles[4], nullptr));
    RawUdpSender raw;

    // [状態] - 2 つ目の GROUP のメンバー 3 で、unicast_raw の送信元でもある 127.0.16.1 の送信側 raw を用意する。
    // [状態確認] - raw.open() の戻り値が true であること。
    ASSERT_TRUE(raw.open("127.0.16.1", port));
    const std::vector<uint8_t> wrong = buildPlainPacket(3U, 1000, 31U, 0U, 0U, POTR_FLAG_DATA, 1U, "wrong_service");
    const std::vector<uint8_t> to_second =
        withServiceId(buildPlainPacket(3U, 1000, 32U, 0U, 0U, POTR_FLAG_DATA, 1U, "to_second"), kSecondGroupId);
    const std::vector<uint8_t> to_oneway =
        withServiceId(buildPlainPacket(0U, 1000, 33U, 0U, 0U, POTR_FLAG_DATA, 1U, "to_oneway"), kOnewayId);
    std::vector<int> send_rets;

    // Pre-Assert

    // Act
    for (size_t i = 0U; i < 4U; i++)
    {
        const std::string text = "from" + std::to_string(i);

        // [手順] - 2 つの GROUP の 4 局から、それぞれ全員へ potr_service_send() を呼び出す。
        send_rets.push_back(
            potr_service_send(handles[i], POTR_PEER_ALL, text.data(), text.size(), POTR_SEND_BLOCKING, nullptr));
    }

    // [手順] - 2 つ目の GROUP の局と unicast_raw の受信役へ、1 つ目の GROUP のサービス ID の DATA、続けて正しいサービス ID の DATA を送信する。
    raw.sendTo("127.0.13.1", port, wrong.data(), wrong.size());
    raw.sendTo("127.0.13.1", port, to_second.data(), to_second.size());
    raw.sendTo("127.0.15.1", port, wrong.data(), wrong.size());
    raw.sendTo("127.0.15.1", port, to_oneway.data(), to_oneway.size());
    const bool arrived = logs[0].waitForData("from1") && logs[1].waitForData("from0") && logs[2].waitForData("from3") &&
                         logs[3].waitForData("from2") && logs[2].waitForData("to_second") &&
                         other_log.waitForData("to_oneway");
    std::vector<std::string> second_first = logs[2].dataPayloads();
    std::sort(second_first.begin(), second_first.end());

    // Assert
    // [確認_正常系] - send_rets の 4 件が、すべて POTR_OK であること。
    EXPECT_EQ(std::vector<int>(4U, POTR_OK), send_rets);
    EXPECT_TRUE(arrived); // [確認_正常系] - arrived が true であること。(正しい宛先のデータがすべて届いたことの確認)

    // [確認_正常系] - 1 つ目の GROUP のメンバー 1 に通知されたデータが、"from1" だけであること。
    EXPECT_EQ(std::vector<std::string>({"from1"}), logs[0].dataPayloads());

    // [確認_正常系] - 1 つ目の GROUP のメンバー 2 に通知されたデータが、"from0" だけであること。
    EXPECT_EQ(std::vector<std::string>({"from0"}), logs[1].dataPayloads());

    // [確認_正常系] - 2 つ目の GROUP のメンバー 1 に通知されたデータが、"from3" と "to_second" だけであること。
    EXPECT_EQ(std::vector<std::string>({"from3", "to_second"}), second_first);

    // [確認_正常系] - 2 つ目の GROUP のメンバー 2 に通知されたデータが、"from2" だけであること。
    EXPECT_EQ(std::vector<std::string>({"from2"}), logs[3].dataPayloads());

    // [確認_正常系] - unicast_raw の受信役に通知されたデータが、"to_oneway" だけであること。
    EXPECT_EQ(std::vector<std::string>({"to_oneway"}), other_log.dataPayloads());

    for (size_t i = 0U; i < 4U; i++)
    {
        const int64_t own_id = (i < 2U) ? kServiceId : kSecondGroupId;

        // [確認_正常系 回数=4] - 各局に通知されたサービス ID が、自身のサービス ID だけであること。
        EXPECT_EQ(std::set<int64_t>({own_id}), serviceIds(logs[i]));
    }

    // [確認_正常系] - unicast_raw の受信役に通知されたサービス ID が、自身のサービス ID だけであること。
    EXPECT_EQ(std::set<int64_t>({kOnewayId}), serviceIds(other_log));

    for (potr_context *handle : handles)
    {
        // [確認_正常系 回数=5] - handle を指定した potr_service_close() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_service_close(handle));
    }

    // Cleanup
    s_other_log = nullptr;
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-08: 範囲の端局が、名乗り出た後は全員送信の対象に加わり、切断した後は対象から外れることの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupDeliveryTest, range_station_is_included_while_recognized)
{
    // Arrange
    const uint16_t port = allocPort();
    const potr_global_config g = makeGlobal(100, 10000, 50);
    potr_member_def members[3] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.11.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.12.1";
    members[2].member_id = 3U;
    members[2].addr[0] = "127.0.13.0/24";

    // [状態] - 固定局 1、起動しない固定局 2、範囲のメンバー 3 のサービス定義を用意する。
    const potr_service_def s = makeBaseGroupService(port, members, 3U);
    potr_context *ha = nullptr;
    potr_context *hr = nullptr;
    potr_peer_id b_id = POTR_PEER_NA;
    potr_peer_id r_id = POTR_PEER_NA;
    potr_send_result items[3][3] = {};
    potr_send_results results[3] = {{items[0], 3U, 0U}, {items[1], 3U, 0U}, {items[2], 3U, 0U}};
    int rets[3] = {};

    // [状態] - メンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));

    // [状態確認] - member_id 2 を指定した potr_peer_find_by_member() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_peer_find_by_member(ha, 2U, &b_id));

    // Pre-Assert

    // Act
    // [手順] - 範囲の端局が名乗り出る前に、全員へ "before" を指定して potr_service_send() を呼び出す。
    rets[0] = potr_service_send(ha, POTR_PEER_ALL, "before", 6U, POTR_SEND_BLOCKING, &results[0]);

    // [手順] - 範囲のメンバー 3 のサービスを開き、PING で名乗り出て接続が通知されるまで待機する。
    // [状態確認] - メンバー 3 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 3U, nullptr, 0U, nullptr, 0U, kCallbacks[1], &hr, nullptr));

    // [状態確認] - POTR_EVENT_CONNECTED を待つ logs[0].waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_CONNECTED, 1U, 10000));

    // [状態確認] - logs[0].findFirstPeer() の戻り値が true であること。
    ASSERT_TRUE(logs[0].findFirstPeer(POTR_EVENT_CONNECTED, r_id));

    // [手順] - 名乗り出た後に、全員へ "during" を指定して potr_service_send() を呼び出す。
    rets[1] = potr_service_send(ha, POTR_PEER_ALL, "during", 6U, POTR_SEND_BLOCKING, &results[1]);
    const bool arrived = logs[1].waitForData("during");

    // [手順] - 範囲の端局を閉じ、切断が通知されるまで待機する。
    const int close_ret = potr_service_close(hr);

    // [状態確認] - r_id の POTR_EVENT_DISCONNECTED を待つ logs[0].waitForEvent() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000, r_id, true));

    // [手順] - 切断の後に、全員へ "after" を指定して potr_service_send() を呼び出す。
    rets[2] = potr_service_send(ha, POTR_PEER_ALL, "after", 5U, POTR_SEND_BLOCKING, &results[2]);

    // Assert
    for (const int ret : rets)
    {
        // [確認_正常系 回数=3] - 全員送信の potr_service_send() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, ret);
    }

    EXPECT_EQ(1U, results[0].total);      // [確認_正常系] - results[0].total が 1 であること。
    EXPECT_EQ(b_id, items[0][0].peer_id); // [確認_正常系] - items[0][0].peer_id が b_id と一致すること。
    EXPECT_EQ(2U, results[1].total);      // [確認_正常系] - results[1].total が 2 であること。

    // [確認_正常系] - items[1] の 2 件の peer_id が、b_id と r_id であること。
    EXPECT_EQ(std::set<potr_peer_id>({b_id, r_id}), std::set<potr_peer_id>({items[1][0].peer_id, items[1][1].peer_id}));
    EXPECT_TRUE(arrived);                 // [確認_正常系] - arrived が true であること。
    EXPECT_EQ(1U, results[2].total);      // [確認_正常系] - results[2].total が 1 であること。
    EXPECT_EQ(b_id, items[2][0].peer_id); // [確認_正常系] - items[2][0].peer_id が b_id と一致すること。

    // [確認_正常系] - 範囲の端局に通知されたデータが、"during" だけであること。
    EXPECT_EQ(std::vector<std::string>({"during"}), logs[1].dataPayloads());
    EXPECT_EQ(POTR_OK, close_ret); // [確認_正常系] - close_ret が POTR_OK であること。

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

class unicastRawGroupDeliveryUnsentTest : public unicastRawGroupTest, public WithParamInterface<UnsentParam>
{
};

// AC-12: 相手の新しいセッションを受信したら、その相手宛ての未送信のデータを送らずに捨て、その後のデータは送ることの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp 回数=PARAM]
TEST_P(unicastRawGroupDeliveryUnsentTest, new_session_discards_data_waiting_to_be_sent)
{
    // Arrange
    const UnsentParam &param = GetParam();
    const uint16_t port = allocPort();
    const potr_global_config g = makeGlobal(1000, 20000, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = (param.is_range != 0) ? "127.0.0.128/25" : "127.0.0.129";
    potr_service_def s = makeBaseGroupService(port, members, 2U);

    if (param.uses_encryption != 0)
    {
        applyPsk(s);
    }

    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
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
    potr_context *ha = nullptr;

    // [状態] - param の認証の方式でメンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender b;

    // [状態確認] - メンバー 2 の送信側の b.open() の戻り値が true であること。
    ASSERT_TRUE(b.open("127.0.0.129", port));

    // [状態] - メンバー 2 の DATA を、開始時刻を指定したセッションの最初のパケットとして送信するラムダ sendFirst() を用意する。
    const auto sendFirst = [&](int64_t tv_sec, uint32_t session_id, const std::string &text)
    {
        const std::vector<uint8_t> elem = buildPlainDataPayload(text);
        const std::vector<uint8_t> packet =
            (param.uses_encryption != 0) ? buildPskPacket(s.encrypt_key, kServiceId, tv_sec, 0, session_id, 0U, 0U,
                                                          POTR_FLAG_DATA, 2U, 1U, 0U, 1U, elem.data(), elem.size())
                                         : buildPlainPacket(2U, tv_sec, session_id, 0U, 0U, POTR_FLAG_DATA, 1U, text);
        b.sendTo("127.0.0.1", port, packet.data(), packet.size());
    };
    potr_peer_id b_id = POTR_PEER_NA;
    sendFirst(1000, 41U, "old"); // [状態] - メンバー 2 のセッション 41 で接続した状態にする。

    // [状態確認] - "old" を待つ logs[0].waitForData() の戻り値が true であること。
    ASSERT_TRUE(logs[0].waitForData("old"));

    // [状態確認] - logs[0].findFirstPeer() の戻り値が true であること。
    ASSERT_TRUE(logs[0].findFirstPeer(POTR_EVENT_CONNECTED, b_id));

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

    int unsent_ret = POTR_OK;

    // Pre-Assert

    // Act
    // [手順] - 別スレッドで、メンバー 2 を指定して "unsent" の potr_service_send() を呼び出す。
    std::thread sender([&] { unsent_ret = potr_service_send(ha, b_id, "unsent", 6U, POTR_SEND_BLOCKING, nullptr); });
    bool is_waiting = false;

    {
        // [手順] - 送信スレッドが、キューから取り出した "unsent" を送り出す直前に達するまで待機する。
        std::unique_lock<std::mutex> guard(gate_mutex);
        is_waiting = gate_changed.wait_for(guard, std::chrono::seconds(10), [&] { return has_arrived; });
    }

    // [手順] - "unsent" が、再起動の前の送信として送信キューに登録されるまで待機する。
    const bool is_queued = waitUntil(
        [&]
        {
            ContextAccess access(ha);
            return access.ctx != nullptr && potr_internal_send_queue_count_unsent(&access.ctx->send_queue) != 0U;
        });
    sendFirst(1001, 42U, "new"); // [手順] - メンバー 2 の新しいセッション 42 の DATA を送信し、通知されるまで待機する。
    const bool arrived = logs[0].waitForData("new", 10000);

    {
        std::lock_guard<std::mutex> guard(gate_mutex);
        is_open = true;
        gate_changed.notify_all(); // [手順] - 送信スレッドを進める。
    }

    sender.join();

    // [手順] - メンバー 2 を指定して "after" の potr_service_send() を呼び出す。
    const int after_ret = potr_service_send(ha, b_id, "after", 5U, POTR_SEND_BLOCKING, nullptr);
    const size_t data_count = sent.from(1U, POTR_FLAG_DATA).size();

    // Assert
    // [確認_正常系 回数=PARAM] - is_waiting が true であること。(未送信のデータがある間に再起動したことの確認)
    EXPECT_TRUE(is_waiting);
    EXPECT_TRUE(is_queued); // [確認_正常系 回数=PARAM] - is_queued が true であること。
    EXPECT_TRUE(arrived);   // [確認_正常系 回数=PARAM] - arrived が true であること。

    // [確認_正常系 回数=PARAM] - 通知の列が、切断と接続の後に新しいセッションのデータを渡した形であること。
    EXPECT_EQ("C old D C new", logs[0].sequence(b_id, true));

    // [確認_異常系 回数=PARAM] - unsent_ret が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, unsent_ret);
    EXPECT_EQ(POTR_OK, after_ret); // [確認_正常系 回数=PARAM] - after_ret が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - data_count が "sent" と "after" の 2 であること。("unsent" を送出しなかったことの確認)
    EXPECT_EQ(2U, data_count);

    // [確認_正常系 回数=PARAM] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(AuthAndSides, unicastRawGroupDeliveryUnsentTest,
                         Values(UnsentParam{"psk_fixed", 1, 0}, UnsentParam{"psk_range", 1, 1},
                                UnsentParam{"plain_fixed", 0, 0}, UnsentParam{"plain_range", 0, 1}),
                         [](const TestParamInfo<UnsentParam> &param_info)
                         { return std::string(param_info.param.name); });

// AC-16: 固定の相手の受信の状態を、最初の有効な受信で確保し、FIN で解放して、peer_id は変えないことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupDeliveryTest, receive_state_is_allocated_on_first_reception)
{
    // Arrange
    const uint16_t port = allocPort();
    const potr_global_config g = makeGlobal(1000, 20000, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.2";
    const potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;

    // [状態] - メンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender b;
    ASSERT_TRUE(b.open("127.0.0.2", port)); // [状態確認] - メンバー 2 の送信側の b.open() の戻り値が true であること。
    const std::vector<uint8_t> data = buildPlainPacket(2U, 1000, 41U, 0U, 0U, POTR_FLAG_DATA, 1U, "first");
    const std::vector<uint8_t> fin = buildPlainPacket(2U, 1000, 41U, 0U, 1U, POTR_FLAG_FIN, 2U, "");

    // Pre-Assert

    // Act
    // [手順] - 固定の相手へ potr_service_send() を呼び出し、受信の前の状態を読み取る。
    const int send_ret = potr_service_send(ha, POTR_PEER_ALL, "x", 1U, POTR_SEND_BLOCKING, nullptr);
    const PeerState before = readPeerState(ha, 2U);
    b.sendTo("127.0.0.1", port, data.data(), data.size()); // [手順] - 最初の DATA を送信し、通知されるまで待機する。
    const bool arrived = logs[0].waitForData("first");
    const PeerState during = readPeerState(ha, 2U);
    b.sendTo("127.0.0.1", port, fin.data(), fin.size()); // [手順] - FIN を送信し、切断が通知されるまで待機する。
    const bool finished = logs[0].waitForEvent(POTR_EVENT_DISCONNECTED, 1U, 10000);
    const bool released = waitUntil([&] { return readPeerState(ha, 2U).recv_allocated == 0; });
    const PeerState after = readPeerState(ha, 2U);

    // Assert
    EXPECT_EQ(POTR_OK, send_ret);              // [確認_正常系] - send_ret が POTR_OK であること。
    EXPECT_NE(POTR_PEER_NA, before.peer_id);   // [確認_正常系] - before.peer_id が POTR_PEER_NA 以外であること。
    EXPECT_EQ(0, before.recv_allocated);       // [確認_正常系] - before.recv_allocated が 0 であること。
    EXPECT_TRUE(arrived);                      // [確認_正常系] - arrived が true であること。
    EXPECT_EQ(1, during.recv_allocated);       // [確認_正常系] - during.recv_allocated が 1 であること。
    EXPECT_EQ(before.peer_id, during.peer_id); // [確認_正常系] - during.peer_id が before.peer_id と一致すること。
    EXPECT_TRUE(finished);                     // [確認_正常系] - finished が true であること。
    EXPECT_TRUE(released);                     // [確認_正常系] - released が true であること。
    EXPECT_EQ(before.peer_id, after.peer_id);  // [確認_正常系] - after.peer_id が before.peer_id と一致すること。

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-17: 同じ範囲のメンバーの 2 端局へ送るパケットが、同じ鍵を使い、送出番号を共有してノンスを重複させないことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupDeliveryTest, stations_of_same_range_never_share_nonce)
{
    // Arrange
    const uint16_t port = allocPort();
    const potr_global_config g = makeGlobal(1000, 20000, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 3U;
    members[1].addr[0] = "127.0.0.128/25";
    potr_service_def s = makeBaseGroupService(port, members, 2U);
    applyPsk(s);
    SendRecorder sent;
    sent.install(mock_cplat); // [状態] - 局の送出を記録するようにする。
    potr_context *ha = nullptr;

    // [状態] - 事前共有鍵で暗号化するメンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender stations[2];
    const char *const addresses[2] = {"127.0.0.129", "127.0.0.130"};
    potr_peer_id ids[2] = {};

    for (size_t i = 0U; i < 2U; i++)
    {
        const std::vector<uint8_t> elem = buildPlainDataPayload("hello" + std::to_string(i));
        const std::vector<uint8_t> hello =
            buildPskPacket(s.encrypt_key, kServiceId, 1000, 0, static_cast<uint32_t>(41U + i), 0U, 0U, POTR_FLAG_DATA,
                           3U, 1U, 0U, 1U, elem.data(), elem.size());

        // [状態] - 範囲のメンバー 3 の 2 端局から DATA を送り、それぞれの peer_id を取得する。
        // [状態確認] - stations[i].open() の戻り値が true であること。
        ASSERT_TRUE(stations[i].open(addresses[i], port));
        stations[i].sendTo("127.0.0.1", port, hello.data(), hello.size());

        // [状態確認] - 端局の DATA を待つ logs[0].waitForData() の戻り値が true であること。
        ASSERT_TRUE(logs[0].waitForData("hello" + std::to_string(i)));

        // [状態確認] - potr_peer_find_by_address() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_peer_find_by_address(ha, addresses[i], &ids[i]));
    }

    std::vector<int> send_rets;

    // Pre-Assert

    // Act
    for (int i = 0; i < 10; i++)
    {
        // [手順] - 2 端局へ交互に 10 回、個別に potr_service_send() を呼び出す。
        send_rets.push_back(potr_service_send(ha, ids[i % 2], "single", 6U, POTR_SEND_BLOCKING, nullptr));
    }

    // [手順] - 全員へ potr_service_send() を呼び出す。
    send_rets.push_back(potr_service_send(ha, POTR_PEER_ALL, "all", 3U, POTR_SEND_BLOCKING, nullptr));

    // [手順] - 送出したすべてのパケットの送出番号を集め、メンバー ID 3 宛ての鍵で開封する。
    const std::vector<SentPacket> packets = sent.from(1U);
    std::set<std::tuple<uint32_t, uint64_t, uint64_t>> numbers;
    std::set<uint32_t> destinations;
    std::set<uint32_t> opened_destinations;

    for (const SentPacket &packet : packets)
    {
        const std::pair<uint64_t, uint64_t> counter = packet.counter();
        uint8_t key[CPLAT_CRYPTO_KEY_SIZE] = {};
        uint8_t nonce[CPLAT_CRYPTO_NONCE_SIZE] = {};
        std::vector<uint8_t> plain(packet.wire.size());
        size_t plain_size = plain.size();

        numbers.insert(std::make_tuple(packet.sessionId(), counter.first, counter.second));
        destinations.insert(packet.destination);

        // 宛先のメンバー ID 3 だけから導出した同じ鍵で、どちらの端局宛ても開けることを確かめる。
        derivePskKey(s.encrypt_key, kServiceId, static_cast<int64_t>(readBe(packet.wire.data() + 8, 8U)),
                     static_cast<int64_t>(readBe(packet.wire.data() + 88, 8U)), packet.sessionId(), 1U, 3U,
                     counter.first, counter.second, key);
        writeBe32(nonce, packet.sessionId());
        writeBe64(nonce + 4, counter.second);

        if (cplat_crypto_decrypt(plain.data(), &plain_size, packet.wire.data() + POTR_PACKET_HEADER_WIRE_SIZE,
                                 packet.wire.size() - POTR_PACKET_HEADER_WIRE_SIZE, key, nonce, packet.wire.data(),
                                 POTR_PACKET_HEADER_WIRE_SIZE) == CPLAT_OK)
        {
            opened_destinations.insert(packet.destination);
        }
    }

    // Assert
    // [確認_正常系] - send_rets の 11 件が、すべて POTR_OK であること。
    EXPECT_EQ(std::vector<int>(11U, POTR_OK), send_rets);
    EXPECT_LE(12U, packets.size()); // [確認_正常系] - packets.size() の戻り値が 12 以上であること。

    // [確認_正常系] - numbers.size() の戻り値が packets.size() の戻り値と一致すること。(セッションと送出番号の組が重複しないことの確認)
    EXPECT_EQ(packets.size(), numbers.size());
    EXPECT_EQ(2U, destinations.size()); // [確認_正常系] - destinations.size() の戻り値が 2 であること。

    // [確認_正常系] - opened_destinations が destinations と一致すること。(2 端局の鍵が同じであることの確認)
    EXPECT_EQ(destinations, opened_destinations);

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-31: 分割したメッセージの途中の断片から受信を始めた相手について、残りの断片を通知せず、後続のメッセージをすべて通知することの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupDeliveryTest, reception_started_inside_message_skips_only_its_rest)
{
    // Arrange
    const uint16_t port = allocPort();
    const potr_global_config g = makeGlobal(1000, 20000, 50);
    potr_member_def members[2] = {};
    members[0].member_id = 1U;
    members[0].addr[0] = "127.0.0.1";
    members[1].member_id = 2U;
    members[1].addr[0] = "127.0.0.2";
    const potr_service_def s = makeBaseGroupService(port, members, 2U);
    potr_context *ha = nullptr;

    // [状態] - メンバー 1 のサービスを開き、ha に保持する。
    // [状態確認] - メンバー 1 を指定した potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr));
    RawUdpSender b;
    ASSERT_TRUE(b.open("127.0.0.2", port)); // [状態確認] - メンバー 2 の送信側の b.open() の戻り値が true であること。
    const std::vector<std::pair<uint16_t, std::string>> elements = {{POTR_FLAG_MORE_FRAG | POTR_FLAG_CONTINUATION, "b"},
                                                                    {POTR_FLAG_CONTINUATION, "c"},
                                                                    {0U, "X"},
                                                                    {POTR_FLAG_MORE_FRAG, "Y"},
                                                                    {POTR_FLAG_CONTINUATION, "Z"}};

    // Pre-Assert

    // Act
    for (uint32_t i = 0U; i < elements.size(); i++)
    {
        // [手順] - 途中の断片 (通番 12)、最後の断片、分割しない "X"、2 個に分割した "YZ" を順に送信する。
        const std::vector<uint8_t> packet =
            buildPlainPacket(2U, 1000, 41U, 12U + i, 0U, POTR_FLAG_DATA, 1U + i, elements[i].second, elements[i].first);
        b.sendTo("127.0.0.1", port, packet.data(), packet.size());
    }

    const bool arrived = logs[0].waitForData("YZ");

    // Assert
    EXPECT_TRUE(arrived); // [確認_正常系] - arrived が true であること。

    // [確認_正常系] - 通知の列が、接続の後に "X" と "YZ" だけを渡した形であること。
    EXPECT_EQ("C X YZ", logs[0].sequence());

    // [確認_正常系] - ha を指定した potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_service_close(ha));
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-20: サービスを開くときに作るソケットが、経路ごとに 1 個であることの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupDeliveryTest, opens_one_socket_per_path)
{
    // Arrange
    std::atomic<int64_t> opened{0};

    // [状態] - cplat_socket_open() から、呼び出しの回数を数えて実関数へ委譲するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(
            [&](cplat_socket_kind kind, cplat_socket *out, cplat_error *detail)
            {
                opened.fetch_add(1);
                return delegate_real_cplat_socket_open(kind, out, detail);
            });
    const char *const own[4] = {"127.0.11.1", "127.0.12.1", "127.0.13.1", "127.0.14.1"};
    const char *const remote[4] = {"127.0.21.1", "127.0.22.1", "127.0.23.1", "127.0.24.1"};
    const potr_global_config g = makeGlobal();
    std::vector<int64_t> counts;

    // Pre-Assert

    // Act
    for (const size_t path_count : {static_cast<size_t>(1U), static_cast<size_t>(2U), static_cast<size_t>(4U)})
    {
        const uint16_t port = allocPort();
        potr_member_def members[2] = {};
        potr_context *ha = nullptr;
        members[0].member_id = 1U;
        members[1].member_id = 2U;

        for (size_t i = 0U; i < path_count; i++)
        {
            members[0].addr[i] = own[i];
            members[1].addr[i] = remote[i];
        }

        const potr_service_def s = makeBaseGroupService(port, members, 2U);
        opened.store(0);

        // [手順] - 経路の数を 1、2、4 に変えて、メンバー 1 を指定した potr_service_open() を呼び出す。
        const int open_ret =
            potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[0], &ha, nullptr);
        ASSERT_EQ(POTR_OK, open_ret); // [状態確認] - open_ret が POTR_OK であること。
        counts.push_back(opened.load());
        const int close_ret = potr_service_close(ha); // [手順] - ha を指定して potr_service_close() を呼び出す。
        ASSERT_EQ(POTR_OK, close_ret);                // [状態確認] - close_ret が POTR_OK であること。
    }

    // Assert
    // [確認_正常系] - counts が、経路の数と同じ 1、2、4 であること。
    EXPECT_EQ(std::vector<int64_t>({1, 2, 4}), counts);
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]

// AC-20: 複数のスレッドから全員送信と個別送信を並行して続けながら、範囲の端局の加入と離脱を繰り返しても、ほかの局の送受信を損なわず、資源を残さないことの確認
// [サブ手順参照 名前=unicastRawGroupTest.SetUp]
TEST_F(unicastRawGroupDeliveryTest, concurrent_sends_survive_joins_and_leaves)
{
    // Arrange
    // MSVC は、参照で捕捉したラムダ式の中で、静的でない定数を配列の大きさに使うと C2131 とするため、static とする。
    static constexpr size_t kFixedCount = 3U;
    static constexpr int kMessageCount = 100;
    static constexpr int kBatchSize = 10;
    constexpr size_t kJoinCount = 10U;
    const char *const addresses[kFixedCount] = {"127.0.11.1", "127.0.12.1", "127.0.13.1"};
    const potr_global_config g = makeGlobal(200, 20000, 1000);
    potr_member_def members[kFixedCount + 1U] = {};

    for (size_t i = 0U; i < kFixedCount; i++)
    {
        members[i].member_id = static_cast<uint32_t>(i + 1U);
        members[i].addr[0] = addresses[i];
    }

    members[kFixedCount].member_id = 4U;
    members[kFixedCount].addr[0] = "127.0.14.0/24";

    // [状態] - 固定のメンバー 1 から 3 と、範囲のメンバー 4 のサービス定義を用意する。
    const potr_service_def s = makeBaseGroupService(allocPort(), members, kFixedCount + 1U);
    potr_context *handles[kFixedCount] = {};
    potr_context *warm = nullptr;

    // [状態] - 初回だけ起動する資源を計測の基準に含めるため、サービスを 1 回開いて閉じる。
    // [状態確認] - warm の potr_service_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK,
              potr_service_open(&g, &s, POTR_ROLE_MEMBER, 1U, nullptr, 0U, nullptr, 0U, kCallbacks[3], &warm, nullptr));
    ASSERT_EQ(POTR_OK, potr_service_close(warm)); // [状態確認] - potr_service_close() の戻り値が POTR_OK であること。
#if defined(PLATFORM_LINUX)
    const int threads_before = countRunningThreads();
    const int fds_before = countDirEntries("/proc/self/fd");
#endif /* PLATFORM_LINUX */
    for (size_t i = 0U; i < kFixedCount; i++)
    {
        // [状態] - 固定のメンバー 1 から 3 のサービスを開き、互いに接続した状態にする。
        // [状態確認] - potr_service_open() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_service_open(&g, &s, POTR_ROLE_MEMBER, static_cast<uint32_t>(i + 1U), nullptr, 0U,
                                             nullptr, 0U, kCallbacks[i], &handles[i], nullptr));
    }

    std::set<potr_peer_id> fixed_ids[kFixedCount];
    potr_peer_id next_ids[kFixedCount] = {};

    for (size_t i = 0U; i < kFixedCount; i++)
    {
        // [状態確認] - 2 件の POTR_EVENT_CONNECTED を待つ waitForEvent() の戻り値が true であること。
        ASSERT_TRUE(logs[i].waitForEvent(POTR_EVENT_CONNECTED, kFixedCount - 1U, 10000));

        for (size_t j = 1U; j < kFixedCount; j++)
        {
            potr_peer_id id = POTR_PEER_NA;

            // [状態確認] - potr_peer_find_by_member() の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK,
                      potr_peer_find_by_member(handles[i], static_cast<uint32_t>((i + j) % kFixedCount + 1U), &id));
            fixed_ids[i].insert(id);

            if (j == 1U)
            {
                next_ids[i] = id;
            }
        }
    }

    std::atomic<int64_t> failures{0};

    // [状態] - i の局から全員へ 100 件を送り、10 件ごとに固定の相手への到着を待つ処理 sendToAll() を用意する。
    const auto sendToAll = [&](size_t i)
    {
        for (int n = 0; n < kMessageCount; n++)
        {
            const std::string text = "all" + std::to_string(i) + "-" + std::to_string(n);
            potr_send_result items[kFixedCount + 1U] = {};
            potr_send_results results = {items, kFixedCount + 1U, 0U};
            (void)potr_service_send(handles[i], POTR_PEER_ALL, text.data(), text.size(), POTR_SEND_BLOCKING, &results);
            size_t succeeded = 0U;

            for (size_t k = 0U; k < results.total && k < kFixedCount + 1U; k++)
            {
                if (fixed_ids[i].count(items[k].peer_id) != 0U && items[k].result == POTR_OK)
                {
                    succeeded++;
                }
            }

            // 範囲の端局への送信は、離脱と重なると失敗してよいため、固定の相手の結果だけを確かめる。
            failures.fetch_add((succeeded == kFixedCount - 1U) ? 0 : 1);

            if ((n + 1) % kBatchSize == 0 && (!logs[(i + 1U) % kFixedCount].waitForData(text, 10000) ||
                                              !logs[(i + 2U) % kFixedCount].waitForData(text, 10000)))
            {
                failures.fetch_add(1);
            }
        }
    };

    // [状態] - i の局から次の番号の局へ個別に 100 件を送り、10 件ごとに到着を待つ処理 sendToNext() を用意する。
    const auto sendToNext = [&](size_t i)
    {
        for (int n = 0; n < kMessageCount; n++)
        {
            const std::string text = "next" + std::to_string(i) + "-" + std::to_string(n);
            const int ret =
                potr_service_send(handles[i], next_ids[i], text.data(), text.size(), POTR_SEND_BLOCKING, nullptr);
            if (ret != POTR_OK || ((n + 1) % kBatchSize == 0 && !logs[(i + 1U) % kFixedCount].waitForData(text, 10000)))
            {
                failures.fetch_add(1);
            }
        }
    };

    // Pre-Assert

    // Act
    std::vector<std::thread> workers;

    for (size_t i = 0U; i < kFixedCount; i++)
    {
        // [手順] - 3 局のそれぞれで、全員送信と個別送信を、別のスレッドで並行して続ける。
        workers.emplace_back(sendToAll, i);
        workers.emplace_back(sendToNext, i);
    }

    size_t completed_joins = 0U;

    for (size_t n = 0U; n < kJoinCount; n++)
    {
        const std::string text = "join" + std::to_string(n);
        potr_context *joiner = nullptr;
        bool is_seen = potr_service_open(&g, &s, POTR_ROLE_MEMBER, 4U, nullptr, 0U, nullptr, 0U, kCallbacks[3], &joiner,
                                         nullptr) == POTR_OK;
        is_seen = is_seen && potr_service_send(joiner, POTR_PEER_ALL, text.data(), text.size(), POTR_SEND_BLOCKING,
                                               nullptr) == POTR_OK;

        for (EventLog *log : {&logs[0], &logs[1], &logs[2]})
        {
            is_seen = is_seen && log->waitForData(text, 10000);
        }

        is_seen = joiner != nullptr && potr_service_close(joiner) == POTR_OK && is_seen;

        for (EventLog *log : {&logs[0], &logs[1], &logs[2]})
        {
            is_seen = is_seen && log->waitForEvent(POTR_EVENT_DISCONNECTED, n + 1U, 10000);
        }

        completed_joins += is_seen ? 1U : 0U;
    } // [手順] - 送信が続く間に、範囲の端局が、加入、全員送信、離脱を 10 回繰り返す。

    for (std::thread &worker : workers)
    {
        worker.join();
    }

    // Assert
    // [確認_正常系] - failures が 0 であること。(固定の相手への送信がすべて成功し、届いたことの確認)
    EXPECT_EQ(0, failures.load());
    EXPECT_EQ(kJoinCount, completed_joins); // [確認_正常系] - completed_joins が 10 であること。

    for (size_t i = 0U; i < kFixedCount; i++)
    {
        std::map<std::string, std::vector<int>> received;

        for (const std::string &text : logs[i].dataPayloads())
        {
            const size_t separator = text.find('-');
            if (separator != std::string::npos)
            {
                received[text.substr(0U, separator)].push_back(std::stoi(text.substr(separator + 1U)));
            }
        }

        std::vector<int> sequence;

        for (int n = 0; n < kMessageCount; n++)
        {
            sequence.push_back(n);
        }

        const std::map<std::string, std::vector<int>> expected = {
            {"all" + std::to_string((i + 1U) % kFixedCount), sequence},
            {"all" + std::to_string((i + 2U) % kFixedCount), sequence},
            {"next" + std::to_string((i + 2U) % kFixedCount), sequence}};

        // [確認_正常系 回数=3] - 送信元のスレッドごとに、100 件が欠けず、重複せず、順に届いていること。
        EXPECT_EQ(expected, received);

        for (const potr_peer_id id : fixed_ids[i])
        {
            // [確認_正常系 回数=3*2] - 固定の相手の POTR_EVENT_DISCONNECTED の件数が 0 であること。
            EXPECT_EQ(0U, logs[i].countEvent(POTR_EVENT_DISCONNECTED, id, true));
        }

        // [確認_正常系 回数=3] - 離脱した範囲の端局のピアが残っていないこと。
        EXPECT_EQ(POTR_PEER_NA, readPeerState(handles[i], 4U).peer_id);
    }

    for (potr_context *handle : handles)
    {
        // [確認_正常系 回数=3] - handle を指定した potr_service_close() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, potr_service_close(handle));
    }
#if defined(PLATFORM_LINUX)
    // [確認_正常系] - スレッドの数が、開く前と一致すること。
    EXPECT_EQ(threads_before, countRunningThreads());

    // [確認_正常系] - ファイル記述子の数が、開く前と一致すること。
    EXPECT_EQ(fds_before, countDirEntries("/proc/self/fd"));
#endif /* PLATFORM_LINUX */
}
// [サブ手順参照 名前=unicastRawGroupTest.TearDown]
