#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_tcp_close.h>
#include <porter_test_tcp_peer.h>
#include <chrono>
#include <cstdint>
#include <future>
#include <memory>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

using namespace testing;

namespace
{
/* 受け付けられなくなるまで送信を続ける。キューの満杯の間は、送り直す。 */
void send_until_closed(const std::shared_ptr<porter_test_close_state> &state, int flags)
{
    int send_ret = POTR_OK;

    while (send_ret == POTR_OK || send_ret == POTR_ERR_FULL)
    {
        send_ret = porter_test_send_message(state->handle, flags);
        if (send_ret == POTR_OK)
        {
            state->accepted.fetch_add(1);
        }
    }
}
} // namespace

/* 時刻の取得の失敗を起こすテストは、porterSendRecvFaultTest にある。 */
class porterSendRecvTcpCloseTest : public TestWithParam<porter_test_close_case>
{
  protected:
    // 払い出したポート (要素は 1 個)。uint16_t のメンバーは構造体の詰め物の警告になるため、配列で持つ。
    std::vector<uint16_t> test_ports;

    // [サブ手順 名前=porterSendRecvTcpCloseTest.SetUp]
    void SetUp() override
    {
        // [状態] - 待ち受けに使うポートを allocateTestPorts() で 1 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(1U, test_ports));
    }
    // [サブ手順終了]
};

// 相手が読まずに PING だけを送る接続を閉じると、期限で戻り、期限の超過を返すことの確認
// [サブ手順参照 名前=porterSendRecvTcpCloseTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvTcpCloseTest, close_returns_timeout_when_peer_does_not_read)
{
    // Arrange
    const porter_test_close_case param = GetParam();
    auto state = std::make_shared<porter_test_close_state>();
    porter_test_tcp_peer peer(test_ports[0], porter_test_close_service_id);

    // [状態] - close の期限を 500 [ms] にした送信役を開き、読まない相手と全経路をつなぐ。
    // [状態確認] - porter_test_open_connected_sender() の戻り値が true であること。
    ASSERT_TRUE(porter_test_open_connected_sender(param, test_ports[0], 500U, peer, &state->handle));

    // [状態] - 相手の受信バッファーが埋まり、送信スレッドが書き込みの待機に入るまで送信する。
    // [状態確認] - porter_test_fill_send_queue() の戻り値が true であること。
    ASSERT_TRUE(porter_test_fill_send_queue(state->handle));

    for (int i = 0; i < param.paths; ++i)
    {
        // [状態] - 書き込みの待機中の送信役へ、全経路から PING を送る。
        // [状態確認] - peer.send_ping() の戻り値が true であること。
        ASSERT_TRUE(peer.send_ping(i));
    }

    /* 受信スレッドが PING を処理する時間を置く。処理の前に閉じ始めた場合も、期待する結果は変わらない。 */
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    int actual_ret = POTR_ERR_UNKNOWN;

    // Pre-Assert

    // Act
    // [手順] - 書き込みの待機中の送信役を閉じる。
    const bool actual_in_time = porter_test_close_or_give_up(state, peer, &actual_ret);

    // Assert
    // [確認_異常系 回数=PARAM] - porter_test_close_or_give_up() の戻り値が true であること。(potr_service_close() が時間内に戻ったことの確認)
    EXPECT_TRUE(actual_in_time);

    // [確認_異常系 回数=PARAM] - potr_service_close() の戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, actual_ret);
}

// 相手が PING を送り続ける接続で、送信しながら閉じることを繰り返しても、毎回、成功して戻ることの確認
// [サブ手順参照 名前=porterSendRecvTcpCloseTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvTcpCloseTest, close_while_sending_returns_every_time)
{
    // Arrange
    const porter_test_close_case param = GetParam();
    constexpr int repeat = 10;      // [状態] - 閉じる回数を 10 回とする。
    constexpr int sender_count = 4; // [状態] - 送信するスレッドを 4 個 (待ち合わせありとなしの半分ずつ) とする。
    int returned = 0;
    int succeeded = 0;

    // Pre-Assert

    // Act
    for (int n = 0; n < repeat; ++n)
    {
        auto state = std::make_shared<porter_test_close_state>();
        porter_test_tcp_peer peer(test_ports[0], porter_test_close_service_id);
        std::vector<std::thread> senders;
        int ret = POTR_ERR_UNKNOWN;

        // [手順] - 送信役を開き、読みながら PING を送り続ける相手とつなぐ。
        const bool connected = porter_test_open_connected_sender(param, test_ports[0], 10000U, peer, &state->handle);
        ASSERT_TRUE(connected); // [状態確認] - porter_test_open_connected_sender() の戻り値が true であること。

        for (int i = 0; i < param.paths; ++i)
        {
            peer.start_reading(i);
        }

        for (int i = 0; i < sender_count; ++i)
        {
            const int flags = (i % 2 == 0) ? static_cast<int>(POTR_SEND_BLOCKING) : 0;
            senders.emplace_back(send_until_closed, state, flags);
        }

        const bool sending = porter_test_poll_until([&state] { return state->accepted.load() >= 200; });

        // [手順] - 送信を続けている間に、送信役を閉じる。
        const bool in_time = porter_test_close_or_give_up(state, peer, &ret);

        for (std::thread &sender : senders)
        {
            if (in_time)
            {
                sender.join();
            }
            else
            {
                sender.detach();
            }
        }

        // [状態確認] - 200 件の送信を受け付けるまで待つ porter_test_poll_until() の戻り値が true であること。
        ASSERT_TRUE(sending);

        if (!in_time)
        {
            break;
        }

        returned++;

        if (ret == POTR_OK)
        {
            succeeded++;
        }
    }

    // Assert
    // [確認_正常系 回数=PARAM] - returned が repeat と一致すること。(potr_service_close() が毎回、時間内に戻ったことの確認)
    EXPECT_EQ(repeat, returned);

    // [確認_正常系 回数=PARAM] - succeeded が repeat と一致すること。(potr_service_close() の戻り値が毎回 POTR_OK であったことの確認)
    EXPECT_EQ(repeat, succeeded);
}

namespace
{
/* 送信が待つ箇所と、送信するスレッドの数。 */
struct stuck_send_case
{
    const char *name;
    int senders;
    int fills_queue; /* 1: 送信キューを満杯にして、空きを待たせる。0: 登録したメッセージの送信の完了を待たせる。 */
};

void PrintTo(const stuck_send_case &, std::ostream *);
void PrintTo(const stuck_send_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", senders: " << p.senders << ", fills_queue: " << p.fills_queue;
}

/* 待ち合わせありの送信を、失敗するまで続け、最後の結果を返す。成功した件数は state->accepted へ加える。 */
int send_blocking_until_error(const std::shared_ptr<porter_test_close_state> &state)
{
    int send_ret = POTR_OK;

    while (send_ret == POTR_OK)
    {
        send_ret = porter_test_send_message(state->handle, static_cast<int>(POTR_SEND_BLOCKING));
        if (send_ret == POTR_OK)
        {
            state->accepted.fetch_add(1);
        }
    }

    return send_ret;
}
} // namespace

class porterSendRecvTcpStuckSendTest : public TestWithParam<stuck_send_case>
{
  protected:
    // 払い出したポート (要素は 1 個)。uint16_t のメンバーは構造体の詰め物の警告になるため、配列で持つ。
    std::vector<uint16_t> test_ports;

    // [サブ手順 名前=porterSendRecvTcpStuckSendTest.SetUp]
    void SetUp() override
    {
        // [状態] - 待ち受けに使うポートを allocateTestPorts() で 1 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(1U, test_ports));
    }
    // [サブ手順終了]
};

// 相手が読まないために待っている送信が、close の期限で中断を返し、close が期限の超過を返すことの確認
// [サブ手順参照 名前=porterSendRecvTcpStuckSendTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvTcpStuckSendTest, waiting_sends_return_canceled_when_close_deadline_expires)
{
    // Arrange
    const stuck_send_case param = GetParam();
    auto state = std::make_shared<porter_test_close_state>();
    porter_test_tcp_peer peer(test_ports[0], porter_test_close_service_id);

    // [状態] - close の期限を 1 秒にした送信役を開き、読まない相手とつなぐ。
    // [状態確認] - porter_test_open_connected_sender() の戻り値が true であること。
    ASSERT_TRUE(porter_test_open_connected_sender(porter_test_close_case{"", POTR_TYPE_TCP, 1}, test_ports[0], 1000U,
                                                  peer, &state->handle));

    if (param.fills_queue != 0)
    {
        // [状態] - param.fills_queue が 1 の場合は、送信キューが満杯になるまで送信する。
        // [状態確認] - porter_test_fill_send_queue() の戻り値が true であること。
        ASSERT_TRUE(porter_test_fill_send_queue(state->handle));
    }

    std::vector<std::promise<int>> results(static_cast<size_t>(param.senders));
    std::vector<std::thread> senders;

    // [状態] - param.senders 個のスレッドで、待ち合わせありの送信を続ける。
    for (std::promise<int> &result : results)
    {
        senders.emplace_back([state, &result] { result.set_value(send_blocking_until_error(state)); });
    }

    int accepted_before = state->accepted.load();
    auto changed_at = std::chrono::steady_clock::now();

    // [状態] - 成功した送信の件数が 2 秒の間変わらなくなり、すべてのスレッドが待機に入るまで待つ。
    const bool stuck = porter_test_poll_until(
        [&]
        {
            const int accepted = state->accepted.load();
            if (accepted != accepted_before)
            {
                accepted_before = accepted;
                changed_at = std::chrono::steady_clock::now();
            }
            return std::chrono::steady_clock::now() - changed_at > std::chrono::seconds(2);
        });
    int close_ret = POTR_ERR_UNKNOWN;

    // Pre-Assert

    // Act
    // [手順] - 送信が待っている間に、送信役を閉じる。
    const bool in_time = porter_test_close_or_give_up(state, peer, &close_ret);
    peer.stop();
    std::vector<int> actual_results;

    for (size_t i = 0U; i < senders.size(); ++i)
    {
        actual_results.push_back(results[i].get_future().get());
        senders[i].join();
    }

    // Assert
    EXPECT_TRUE(stuck);   // [確認_正常系 回数=PARAM] - 閉じる前に、送信が進まなくなっていること。
    EXPECT_TRUE(in_time); // [確認_異常系 回数=PARAM] - potr_service_close() が時間内に戻っていること。

    // [確認_異常系 回数=PARAM] - potr_service_close() の戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, close_ret);

    // [確認_異常系 回数=PARAM] - 待っていた送信の戻り値が、すべて POTR_ERR_CANCELED であること。
    EXPECT_EQ(std::vector<int>(static_cast<size_t>(param.senders), POTR_ERR_CANCELED), actual_results);

    // [確認_異常系 回数=PARAM] - 閉じ始めた後に、成功を返した送信がないこと。(捨てたデータの送信が成功を返していないことの確認)
    EXPECT_EQ(accepted_before, state->accepted.load());
}

INSTANTIATE_TEST_SUITE_P(
    , porterSendRecvTcpStuckSendTest,
    Values(stuck_send_case{"completion_1_sender", 1, 0}, stuck_send_case{"completion_4_senders", 4, 0},
           stuck_send_case{"queue_space_1_sender", 1, 1}, stuck_send_case{"queue_space_4_senders", 4, 1}),
    [](const TestParamInfo<stuck_send_case> &param_info) { return std::string(param_info.param.name); });

INSTANTIATE_TEST_SUITE_P(, porterSendRecvTcpCloseTest,
                         Values(porter_test_close_case{"tcp_1path", POTR_TYPE_TCP, 1},
                                porter_test_close_case{"tcp_2path", POTR_TYPE_TCP, 2},
                                porter_test_close_case{"tcp_bidir_1path", POTR_TYPE_TCP_BIDIR, 1},
                                porter_test_close_case{"tcp_bidir_2path", POTR_TYPE_TCP_BIDIR, 2}),
                         [](const TestParamInfo<porter_test_close_case> &param_info)
                         { return std::string(param_info.param.name); });
