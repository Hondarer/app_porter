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
#include <memory>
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

INSTANTIATE_TEST_SUITE_P(, porterSendRecvTcpCloseTest,
                         Values(porter_test_close_case{"tcp_1path", POTR_TYPE_TCP, 1},
                                porter_test_close_case{"tcp_2path", POTR_TYPE_TCP, 2},
                                porter_test_close_case{"tcp_bidir_1path", POTR_TYPE_TCP_BIDIR, 1},
                                porter_test_close_case{"tcp_bidir_2path", POTR_TYPE_TCP_BIDIR, 2}),
                         [](const TestParamInfo<porter_test_close_case> &param_info)
                         { return std::string(param_info.param.name); });
