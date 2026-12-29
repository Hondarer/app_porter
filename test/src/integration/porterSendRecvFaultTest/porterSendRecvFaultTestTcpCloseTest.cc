#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_tcp_close.h>
#include <porter_test_tcp_peer.h>
#include <cplat/clock/monotonic_time.h>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using namespace testing;

namespace
{
std::atomic<int> s_clock_fails{0}; /* 単調時刻の取得を失敗させているか (1: 失敗させる)。 */

int read_clock(cplat_monotonic_time *time_out)
{
    if (s_clock_fails.load() != 0)
    {
        return CPLAT_ERR_UNKNOWN;
    }

    return delegate_real_cplat_monotonic_time_now(time_out);
}
} // namespace

class porterSendRecvFaultTestTcpCloseTest : public TestWithParam<porter_test_close_case>
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;

    // 払い出したポート (要素は 1 個)。uint16_t のメンバーは構造体の詰め物の警告になるため、配列で持つ。
    std::vector<uint16_t> test_ports;

    // [サブ手順 名前=porterSendRecvFaultTestTcpCloseTest.SetUp]
    void SetUp() override
    {
        // [状態] - 待ち受けに使うポートを allocateTestPorts() で 1 個払い出す。
        // [状態確認] - allocateTestPorts() の戻り値が true であること。
        ASSERT_TRUE(allocateTestPorts(1U, test_ports));
        s_clock_fails.store(0);

        // [状態] - cplat_monotonic_time_now() から、指定した間は CPLAT_ERR_UNKNOWN を返し、それ以外は実関数の結果を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_monotonic_time_now(_)).WillByDefault(read_clock);
    }
    // [サブ手順終了]
};

// 異常で送信スレッドが止まり、未送信のデータが残ったまま閉じると、成功ではなく切断を返すことの確認
// [サブ手順参照 名前=porterSendRecvFaultTestTcpCloseTest.SetUp 回数=PARAM]
TEST_P(porterSendRecvFaultTestTcpCloseTest, close_reports_unsent_data_after_sending_is_aborted)
{
    // Arrange
    const porter_test_close_case param = GetParam();
    auto state = std::make_shared<porter_test_close_state>();
    porter_test_tcp_peer peer(test_ports[0], porter_test_close_service_id);

    // [状態] - close の期限を 10 秒にした送信役を開き、読まない相手と全経路をつなぐ。
    // [状態確認] - porter_test_open_connected_sender() の戻り値が true であること。
    ASSERT_TRUE(porter_test_open_connected_sender(param, test_ports[0], 10000U, peer, &state->handle));

    // [状態] - 送信スレッドが書き込みの待機に入り、送信キューが満杯になるまで送信する。
    // [状態確認] - porter_test_fill_send_queue() の戻り値が true であること。
    ASSERT_TRUE(porter_test_fill_send_queue(state->handle));
    s_clock_fails.store(1); // [状態] - 単調時刻の取得を失敗させる。
    bool pinged = true;
    bool disconnected = true;

    for (int i = 0; i < param.paths; ++i)
    {
        pinged = peer.send_ping(i) && pinged; // [状態] - 全経路から PING を送り、受信の処理で時刻の取得の失敗を起こす。
    }

    /* 中断の前に相手が読み始めると、書き込みの待機が解けて全データを送り終える場合があるため、中断を確かめてから読む。 */
    const bool aborted = porter_test_poll_until(
        [&state]
        {
            const int send_ret = porter_test_send_message(state->handle, 0);
            return send_ret != POTR_OK && send_ret != POTR_ERR_FULL;
        }); // [状態] - 満杯のままの送信役が、送信を中断するまで待つ。
    for (int i = 0; i < param.paths; ++i)
    {
        disconnected = peer.read_until_closed(i) && disconnected; // [状態] - 送信役が全経路の接続を閉じるまで待つ。
    }

    s_clock_fails.store(0);
    ASSERT_TRUE(pinged);       // [状態確認] - peer.send_ping() の戻り値が、すべて true であること。
    ASSERT_TRUE(aborted);      // [状態確認] - 送信の中断を待つ porter_test_poll_until() の戻り値が true であること。
    ASSERT_TRUE(disconnected); // [状態確認] - peer.read_until_closed() の戻り値が、すべて true であること。
    int actual_ret = POTR_ERR_UNKNOWN;

    // Pre-Assert

    // Act
    // [手順] - 未送信のデータが残っている送信役を閉じる。
    const bool actual_in_time = porter_test_close_or_give_up(state, peer, &actual_ret);

    // Assert
    // [確認_異常系 回数=PARAM] - porter_test_close_or_give_up() の戻り値が true であること。(potr_service_close() が時間内に戻ったことの確認)
    EXPECT_TRUE(actual_in_time);

    // [確認_異常系 回数=PARAM] - potr_service_close() の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret);
}

INSTANTIATE_TEST_SUITE_P(, porterSendRecvFaultTestTcpCloseTest,
                         Values(porter_test_close_case{"tcp_1path", POTR_TYPE_TCP, 1},
                                porter_test_close_case{"tcp_2path", POTR_TYPE_TCP, 2},
                                porter_test_close_case{"tcp_bidir_1path", POTR_TYPE_TCP_BIDIR, 1},
                                porter_test_close_case{"tcp_bidir_2path", POTR_TYPE_TCP_BIDIR, 2}),
                         [](const TestParamInfo<porter_test_close_case> &param_info)
                         { return std::string(param_info.param.name); });
