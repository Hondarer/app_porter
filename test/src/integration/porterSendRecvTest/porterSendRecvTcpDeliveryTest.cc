#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_tcp_close.h>
#include <porter_test_tcp_pair.h>
#include <porter_test_tcp_relay.h>
#include <chrono>
#include <cstdint>
#include <future>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

namespace
{
/* つなぐ経路の数と、送る向きの種別。 */
struct delivery_case
{
    const char *name;
    potr_type type;
    int paths;
};

void PrintTo(const delivery_case &, std::ostream *);
void PrintTo(const delivery_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", paths: " << p.paths;
}

/* 届く前に切るメッセージの番号の始まりと個数。 */
constexpr uint32_t first_number = 0U;
constexpr uint32_t message_count = 10U;

/* つなぎ直した後に送るメッセージの番号。 */
constexpr uint32_t last_number = 1000000U;
} // namespace

/*
 * 送ったデータが届いたかどうかを、close の戻り値で判断できることを確かめる結合テスト。
 * 届く前に切れる状態は、中継役の転送を止めて作る。止めた後に送ったデータは、切るまで届かないため、処理の速さで結果が変わらない。
 */
class porterSendRecvTcpDeliveryTest : public TestWithParam<delivery_case>
{
  protected:
    // 払い出したポート (要素は、中継役と受信役の待ち受けの 2 個)。
    std::vector<uint16_t> test_ports;

    // [サブ手順 名前=porterSendRecvTcpDeliveryTest.SetUp]
    void SetUp() override
    {
        // [状態] - 中継役と受信役の待ち受けに使うポートを allocateTestPorts() で 2 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(2U, test_ports));
    }
    // [サブ手順終了]

    /* param.paths 本の経路をつなぐ。 */
    static bool start_paths(porter_test_tcp_pair &pair)
    {
        for (int path = 0; path < GetParam().paths; ++path)
        {
            if (!pair.relay().start(path))
            {
                return false;
            }
        }

        return true;
    }

    /* 受信役と送信役を開き、param.paths 本の経路がすべてつながり、送信できる状態になるまで待つ。 */
    static bool open_connected(porter_test_tcp_pair &pair)
    {
        return pair.open() && start_paths(pair) && pair.wait_until_deliverable() &&
               porter_test_poll_until(
                   [&pair]
                   {
                       int connected = 0;
                       for (int path = 0; path < GetParam().paths; ++path)
                       {
                           connected += (pair.relay().returned(path) > 0) ? 1 : 0;
                       }
                       return connected == GetParam().paths;
                   });
    }

    /* すべての経路で、送信役から受信役への転送を止める。 */
    static bool hold_paths(porter_test_tcp_pair &pair)
    {
        for (int path = 0; path < GetParam().paths; ++path)
        {
            if (!pair.relay().hold(path))
            {
                return false;
            }
        }

        return true;
    }

    /* すべての経路を切る。 */
    static void cut_paths(porter_test_tcp_pair &pair)
    {
        for (int path = 0; path < GetParam().paths; ++path)
        {
            pair.relay().cut(path);
        }
    }
};

// 送ったデータが届く前に接続が切れた後に閉じると、成功ではなく切断を返すことの確認
// [サブ手順参照 名前=porterSendRecvTcpDeliveryTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvTcpDeliveryTest, close_reports_data_lost_before_arrival)
{
    // Arrange
    porter_test_tcp_pair pair(GetParam().type, test_ports[0], test_ports[1]);
    // [状態確認] - 受信役と送信役を開いてつなぐ open_connected() の戻り値が true であること。
    ASSERT_TRUE(open_connected(
        pair));
    ASSERT_TRUE(hold_paths(pair)); // [状態確認] - 送信役からの転送を止める hold_paths() の戻り値が true であること。

    // Pre-Assert

    // Act
    // [手順] - 届かない状態で 10 件を送る。
    const bool sent = pair.send_all_from_sender(first_number, message_count);
    cut_paths(pair); // [手順] - 届く前に、すべての経路を切る。

    /* 送信役が切断を検知し、つなぎ直しを始める時間を置く。検知の前に閉じ始めた場合も、期待する結果は変わらない。 */
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const int close_ret = pair.close_sender(); // [手順] - 送信役を閉じる。

    // Assert
    EXPECT_TRUE(sent); // [確認_正常系 回数=PARAM] - 10 件の送信が、すべて POTR_OK を返していること。

    // [確認_異常系 回数=PARAM] - 送信役の potr_service_close() の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, close_ret);

    // [確認_正常系 回数=PARAM] - 10 件が 1 件も届いていないこと。(届く前に切れたことの確認)
    EXPECT_EQ(std::vector<uint32_t>(), pair.received_numbers());
}

// 届く前に切れた後につなぎ直し、次のデータが届いてから閉じても、切れる前のデータを忘れずに切断を返すことの確認
// [サブ手順参照 名前=porterSendRecvTcpDeliveryTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvTcpDeliveryTest, close_reports_lost_data_after_reconnect)
{
    // Arrange
    porter_test_tcp_pair pair(GetParam().type, test_ports[0], test_ports[1]);
    // [状態確認] - 受信役と送信役を開いてつなぐ open_connected() の戻り値が true であること。
    ASSERT_TRUE(open_connected(
        pair));
    ASSERT_TRUE(hold_paths(pair)); // [状態確認] - 送信役からの転送を止める hold_paths() の戻り値が true であること。

    // Pre-Assert

    // Act
    // [手順] - 届かない状態で 10 件を送る。
    const bool sent = pair.send_all_from_sender(first_number, message_count);
    cut_paths(pair); // [手順] - 届く前に、すべての経路を切る。

    // [手順] - つなぎ直し、送信できる状態になるまで待つ。
    const bool reconnected = start_paths(pair) && pair.wait_until_deliverable();
    const bool last_sent = pair.send_all_from_sender(last_number, 1U); // [手順] - 1 件を送る。
    const int close_ret = pair.close_sender();                         // [手順] - 送信役を閉じる。
    const bool last_received = pair.wait_until_received(last_number);

    // Assert
    EXPECT_TRUE(sent);          // [確認_正常系 回数=PARAM] - 10 件の送信が、すべて POTR_OK を返していること。
    EXPECT_TRUE(reconnected);   // [確認_正常系 回数=PARAM] - 切れた後に、つなぎ直していること。
    EXPECT_TRUE(last_sent);     // [確認_正常系 回数=PARAM] - 最後の 1 件の送信が POTR_OK を返していること。
    EXPECT_TRUE(last_received); // [確認_正常系 回数=PARAM] - 最後の 1 件が、受信役に届いていること。

    // [確認_異常系 回数=PARAM] - 送信役の potr_service_close() の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, close_ret);
}

// 送ったデータが届く前に受信役が先に閉じた場合も、送信役の close が切断を返すことの確認
// [サブ手順参照 名前=porterSendRecvTcpDeliveryTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvTcpDeliveryTest, close_reports_lost_data_when_receiver_closes_first)
{
    // Arrange
    porter_test_tcp_pair pair(GetParam().type, test_ports[0], test_ports[1]);
    // [状態確認] - 受信役と送信役を開いてつなぐ open_connected() の戻り値が true であること。
    ASSERT_TRUE(open_connected(
        pair));
    ASSERT_TRUE(hold_paths(pair)); // [状態確認] - 送信役からの転送を止める hold_paths() の戻り値が true であること。

    // Pre-Assert

    // Act
    // [手順] - 届かない状態で 10 件を送る。
    const bool sent = pair.send_all_from_sender(first_number, message_count);

    // [手順] - 受信役を先に閉じる。tcp_bidir の受信役は、送信役の確認が届かないため、経路を切るまで戻らない。
    std::future<int> receiver_closed = std::async(std::launch::async, [&pair] { return pair.close_receiver(); });
    bool notified = true;

    if (GetParam().type == POTR_TYPE_TCP_BIDIR)
    {
        // [手順] - tcp_bidir の場合は、送信役が受信役の終了を処理するまで待つ。
        notified =
            pair.wait_until_sender_disconnected();
    }
    else
    {
        (void)receiver_closed.wait_for(std::chrono::seconds(20)); // [手順] - tcp の場合は、受信役が閉じ終えるまで待つ。
    }

    const int close_ret = pair.close_sender(); // [手順] - 送信役を閉じる。
    cut_paths(pair);
    (void)receiver_closed.get(); // 受信役の結果はこのテストの対象ではないため、戻り値は明示的に破棄する。

    // Assert
    EXPECT_TRUE(sent);     // [確認_正常系 回数=PARAM] - 10 件の送信が、すべて POTR_OK を返していること。
    EXPECT_TRUE(notified); // [確認_正常系 回数=PARAM] - tcp_bidir の送信役に、切断が通知されていること。

    // [確認_異常系 回数=PARAM] - 送信役の potr_service_close() の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, close_ret);

    // [確認_正常系 回数=PARAM] - 10 件が 1 件も届いていないこと。(届く前に受信役が閉じたことの確認)
    EXPECT_EQ(std::vector<uint32_t>(), pair.received_numbers());
}

// 待ち合わせなしで送ったデータが送信キューに残ったまま接続が切れると、つなぎ直した接続では送らず、close が切断を返すことの確認
// [サブ手順参照 名前=porterSendRecvTcpDeliveryTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvTcpDeliveryTest, queued_data_is_not_sent_on_next_connection)
{
    // Arrange
    porter_test_tcp_pair pair(GetParam().type, test_ports[0], test_ports[1]);
    // [状態確認] - 受信役と送信役を開いてつなぐ open_connected() の戻り値が true であること。
    ASSERT_TRUE(open_connected(
        pair));
    ASSERT_TRUE(hold_paths(pair)); // [状態確認] - 送信役からの転送を止める hold_paths() の戻り値が true であること。
    uint32_t queued = 0U;
    auto full_since = std::chrono::steady_clock::now();

    // [状態] - 送信スレッドが書き込みの待機に入り、送信キューの満杯が 100 [ms] 続くまで、待ち合わせなしで送る。
    // [状態確認] - 満杯を待つ porter_test_poll_until() の戻り値が true であること。
    ASSERT_TRUE(porter_test_poll_until(
        [&]
        {
            int send_ret = pair.send_from_sender(first_number + queued, 0);
            while (send_ret == POTR_OK)
            {
                queued++;
                full_since = std::chrono::steady_clock::now();
                send_ret = pair.send_from_sender(first_number + queued, 0);
            }
            return send_ret == POTR_ERR_FULL &&
                   std::chrono::steady_clock::now() - full_since > std::chrono::milliseconds(100);
        }));

    // Pre-Assert

    // Act
    cut_paths(pair); // [手順] - 送信キューにデータが残ったまま、すべての経路を切る。

    // [手順] - つなぎ直し、確認用のメッセージが届くまで待つ。
    const bool reconnected = start_paths(pair) && pair.wait_until_deliverable();
    const bool last_sent = pair.send_all_from_sender(last_number, 1U); // [手順] - 新しい番号のメッセージを 1 件送る。
    const bool last_received = pair.wait_until_received(last_number);
    const int close_ret = pair.close_sender(); // [手順] - 送信役を閉じる。

    // Assert
    EXPECT_TRUE(reconnected);   // [確認_正常系 回数=PARAM] - 切れた後に、つなぎ直していること。
    EXPECT_TRUE(last_sent);     // [確認_正常系 回数=PARAM] - 最後の 1 件の送信が POTR_OK を返していること。
    EXPECT_TRUE(last_received); // [確認_正常系 回数=PARAM] - 最後の 1 件が、受信役に届いていること。

    // [確認_異常系 回数=PARAM] - 受信役に届いた番号が最後の 1 件だけであること。(登録した順に送るため、残ったデータを送っていれば、最後の 1 件より先に届く)
    EXPECT_EQ(std::vector<uint32_t>{last_number}, pair.received_numbers());

    // [確認_異常系 回数=PARAM] - 送信役の potr_service_close() の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, close_ret);
}

// 受信役が受け取れる大きさを超えたメッセージを送って閉じると、後続のデータが届いていても切断を返すことの確認
// [サブ手順参照 名前=porterSendRecvTcpDeliveryTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvTcpDeliveryTest, close_reports_message_dropped_by_receiver)
{
    // Arrange
    porter_test_tcp_pair pair(GetParam().type, test_ports[0], test_ports[1]);
    pair.set_receiver_max_message_size(4096U); // [状態] - 受信役の max_message_size を 4096 とする。
    // [状態確認] - 受信役と送信役を開いてつなぐ open_connected() の戻り値が true であること。
    ASSERT_TRUE(open_connected(
        pair));

    // Pre-Assert

    // Act
    // [手順] - 8000 バイトのメッセージを、待ち合わせありで送る。
    const int send_ret = pair.send_from_sender(first_number, static_cast<int>(POTR_SEND_BLOCKING), 8000U);
    // [手順] - 受け取れる大きさのメッセージを 1 件送る。
    const bool last_sent =
        pair.send_all_from_sender(last_number, 1U);
    const bool last_received = pair.wait_until_received(last_number);
    const int close_ret = pair.close_sender(); // [手順] - 送信役を閉じる。

    // Assert
    EXPECT_EQ(POTR_OK, send_ret); // [確認_正常系 回数=PARAM] - 大きいメッセージの送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(last_sent);       // [確認_正常系 回数=PARAM] - 最後の 1 件の送信が POTR_OK を返していること。
    EXPECT_TRUE(last_received);   // [確認_正常系 回数=PARAM] - 接続が続き、最後の 1 件が届いていること。

    // [確認_異常系 回数=PARAM] - 送信役の potr_service_close() の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, close_ret);
}

// 接続が切れずに全データが届いてから閉じると、成功を返すことの確認
// [サブ手順参照 名前=porterSendRecvTcpDeliveryTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvTcpDeliveryTest, close_succeeds_when_every_message_arrived)
{
    // Arrange
    porter_test_tcp_pair pair(GetParam().type, test_ports[0], test_ports[1]);
    // [状態確認] - 受信役と送信役を開いてつなぐ open_connected() の戻り値が true であること。
    ASSERT_TRUE(open_connected(
        pair));

    // Pre-Assert

    // Act
    const bool sent = pair.send_all_from_sender(first_number, message_count); // [手順] - 10 件を送る。
    const int close_ret = pair.close_sender(); // [手順] - 届くのを待たずに、送信役を閉じる。
    const bool received = pair.wait_until_received(first_number + message_count - 1U);

    // Assert
    EXPECT_TRUE(sent);     // [確認_正常系 回数=PARAM] - 10 件の送信が、すべて POTR_OK を返していること。
    EXPECT_TRUE(received); // [確認_正常系 回数=PARAM] - 最後の 1 件が、受信役に届いていること。

    // [確認_正常系 回数=PARAM] - 送信役の potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, close_ret);

    // [確認_正常系 回数=PARAM] - 10 件が 1 回ずつ届いていること。
    EXPECT_EQ(static_cast<size_t>(message_count), pair.received_numbers().size());
}

// 閉じる処理と切断が重なっても、届いていないデータがあれば、close が成功を返さないことの確認
// [サブ手順参照 名前=porterSendRecvTcpDeliveryTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvTcpDeliveryTest, close_overlapping_disconnect_never_reports_success)
{
    // Arrange
    porter_test_tcp_pair pair(GetParam().type, test_ports[0], test_ports[1]);
    // [状態確認] - 受信役と送信役を開いてつなぐ open_connected() の戻り値が true であること。
    ASSERT_TRUE(open_connected(
        pair));
    ASSERT_TRUE(hold_paths(pair)); // [状態確認] - 送信役からの転送を止める hold_paths() の戻り値が true であること。

    // [状態] - 届かない状態で 10 件を送る。
    // [状態確認] - 10 件を送る send_all_from_sender() の戻り値が true であること。
    ASSERT_TRUE(pair.send_all_from_sender(first_number, message_count));

    // Pre-Assert

    // Act
    // [手順] - 別のスレッドで送信役を閉じ始める。
    std::future<int> closed = std::async(std::launch::async, [&pair] { return pair.close_sender(); });
    cut_paths(pair); // [手順] - 同時に、すべての経路を切る。
    const int close_ret = closed.get();

    // Assert
    // [確認_異常系 回数=PARAM] - 送信役の potr_service_close() の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, close_ret);
}

INSTANTIATE_TEST_SUITE_P(, porterSendRecvTcpDeliveryTest,
                         Values(delivery_case{"tcp_1path", POTR_TYPE_TCP, 1},
                                delivery_case{"tcp_2path", POTR_TYPE_TCP, 2},
                                delivery_case{"tcp_bidir_1path", POTR_TYPE_TCP_BIDIR, 1},
                                delivery_case{"tcp_bidir_2path", POTR_TYPE_TCP_BIDIR, 2}),
                         [](const TestParamInfo<delivery_case> &param_info)
                         { return std::string(param_info.param.name); });
