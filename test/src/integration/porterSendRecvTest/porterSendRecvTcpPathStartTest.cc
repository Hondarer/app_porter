#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <porter.h>
#include <porter_test_helper.h>
#include <porter_test_tcp_pair.h>
#include <porter_test_tcp_relay.h>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{
constexpr int no_path = -1;
constexpr int both_paths = 2;

/* つなぐ経路と切る経路の順序。経路は番号 (0 と 1) で表し、行わない段階は no_path とする。 */
struct path_start_case
{
    const char *name;
    potr_type type;
    int first_path; /* 最初につなぐ経路。both_paths は、2 経路を同時につなぐ。 */
    int added_path; /* 通信の開始の後につなぐ経路。 */
    int cut_path;   /* 最後に切る経路。 */
    int receiver_close_ret;
    int _pad;
};

void PrintTo(const path_start_case &, std::ostream *);
void PrintTo(const path_start_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", type: " << static_cast<int>(p.type) << ", first_path: " << p.first_path
        << ", added_path: " << p.added_path << ", cut_path: " << p.cut_path
        << ", receiver_close_ret: " << p.receiver_close_ret;
}

/* 1 つの段階で、送る向きごとに送るメッセージの個数。 */
constexpr uint32_t messages_per_step = 40U;
} // namespace

class porterSendRecvTcpPathStartTest : public TestWithParam<path_start_case>
{
};

// 2 経路の TCP で、どの経路からつながり、どの経路が切れても、残りの経路で全メッセージが順に届き、先に閉じる送信役の close が成功することの確認
TEST_P(porterSendRecvTcpPathStartTest, every_message_arrives_in_any_connect_order)
{
    // Arrange
    const path_start_case param = GetParam();
    std::vector<uint16_t> ports;

    // [状態] - 中継役と受信役の待ち受けに使うポートを allocateTestPorts() で 2 個払い出す。
    // [状態確認] - allocateTestPorts() の戻り値が true であること。
    ASSERT_TRUE(allocateTestPorts(2U, ports));
    porter_test_tcp_pair pair(param.type, ports[0], ports[1]);

    // [状態] - 2 経路の受信役と送信役を開く。どの経路も、まだつながらない。
    // [状態確認] - pair.open() の戻り値が true であること。
    ASSERT_TRUE(pair.open());
    bool added_delivered = true;
    bool cut_delivered = true;

    // Pre-Assert

    // Act
    bool started; // [手順] - 最初の経路 (both_paths の場合は 2 経路) をつなぐ。

    if (param.first_path == both_paths)
    {
        started = pair.relay().start(1) && pair.relay().start(0);
    }
    else
    {
        started = pair.relay().start(param.first_path);
    }

    // [手順] - つながった経路だけで、メッセージを送る。
    const bool first_delivered = started && pair.wait_until_deliverable() && pair.exchange(messages_per_step);
    if (first_delivered && param.added_path != no_path)
    {
        // [手順] - 残りの経路をつなぎ、その経路も DATA を運び始めるまで、メッセージを送る。
        added_delivered = pair.relay().start(param.added_path) && pair.exchange_until_carried(param.added_path);
    }

    if (first_delivered && added_delivered && param.cut_path != no_path)
    {
        pair.relay().cut(param.cut_path);                 // [手順] - 経路の一方を切る。
        cut_delivered = pair.exchange(messages_per_step); // [手順] - 残った経路だけで、メッセージを送る。
    }

    const int sender_close_ret = pair.close_sender();     // [手順] - 送信役を閉じる。
    const int receiver_close_ret = pair.close_receiver(); // [手順] - 受信役を閉じる。

    // Assert
    EXPECT_TRUE(started); // [確認_正常系 回数=PARAM] - 最初の経路の待ち受けの開始に成功していること。

    // [確認_正常系 回数=PARAM] - first_delivered が true であること。(最初の経路だけで、全メッセージが順に届いたことの確認)
    EXPECT_TRUE(first_delivered);

    // [確認_正常系 回数=PARAM] - added_delivered が true であること。(経路を追加した後も、全メッセージが順に届いたことの確認)
    EXPECT_TRUE(added_delivered);

    // [確認_正常系 回数=PARAM] - cut_delivered が true であること。(経路の一方が切れた後も、全メッセージが順に届いたことの確認)
    EXPECT_TRUE(cut_delivered);

    // [確認_正常系 回数=PARAM] - 送信役の potr_service_close() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, sender_close_ret);

    // [確認_正常系 回数=PARAM] - 受信役の potr_service_close() の戻り値が param.receiver_close_ret であること。
    // (tcp_bidir の受信役は、送信役が先に閉じたため、送ったデータが届いたことを確かめられない)
    EXPECT_EQ(param.receiver_close_ret, receiver_close_ret);
}

INSTANTIATE_TEST_SUITE_P(
    , porterSendRecvTcpPathStartTest,
    Values(path_start_case{"tcp_only_second", POTR_TYPE_TCP, 1, no_path, no_path, POTR_OK, 0},
           path_start_case{"tcp_second_then_first", POTR_TYPE_TCP, 1, 0, 1, POTR_OK, 0},
           path_start_case{"tcp_first_then_second", POTR_TYPE_TCP, 0, 1, 0, POTR_OK, 0},
           path_start_case{"tcp_both_at_once", POTR_TYPE_TCP, both_paths, no_path, no_path, POTR_OK, 0},
           path_start_case{"tcp_bidir_only_second", POTR_TYPE_TCP_BIDIR, 1, no_path, no_path, POTR_ERR_DISCONNECTED, 0},
           path_start_case{"tcp_bidir_second_then_first", POTR_TYPE_TCP_BIDIR, 1, 0, 1, POTR_ERR_DISCONNECTED, 0},
           path_start_case{"tcp_bidir_first_then_second", POTR_TYPE_TCP_BIDIR, 0, 1, 0, POTR_ERR_DISCONNECTED, 0},
           path_start_case{"tcp_bidir_both_at_once", POTR_TYPE_TCP_BIDIR, both_paths, no_path, no_path,
                           POTR_ERR_DISCONNECTED, 0}),
    [](const TestParamInfo<path_start_case> &param_info) { return std::string(param_info.param.name); });
