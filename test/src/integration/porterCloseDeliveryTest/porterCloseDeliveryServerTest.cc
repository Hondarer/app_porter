/**
 *******************************************************************************
 *  @file           porterCloseDeliveryServerTest.cc
 *  @brief          unicast_bidir_n1 のサーバーで、相手の 1 つがいなくなった場合の未達の判断を、実ソケットで確かめる結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/31
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include "porterCloseDeliveryTest.h"

using namespace testing;

namespace
{

/** 相手の 1 つがいなくなる理由です。 */
enum class Departure
{
    kExpired,      /**< 監視の期限切れ。 */
    kFinished,     /**< 相手が先に閉じた。 */
    kDisconnected, /**< サーバーが potr_peer_disconnect() で切断した。 */
    kSlow          /**< 遅いために、サーバーが切断した。 */
};

/** 相手がいなくなる理由と、受け取り終えているかの組です。 */
struct DepartureParam
{
    const char *name;
    Departure departure;
    int is_complete; /* いなくなる相手が、送ったデータを受け取り終え、サーバーがそれを確かめているか */
};

void PrintTo(const DepartureParam &, std::ostream *);
void PrintTo(const DepartureParam &param, std::ostream *os)
{
    *os << param.name;
}

/** 局 1 をいなくなる相手、局 2 と局 3 を残る相手とする土台です。 */
class porterCloseDeliveryServerTest : public porterCloseDeliveryFixture, public WithParamInterface<DepartureParam>
{
  protected:
    /* 局 1 が送受信するパケットを、すべて失わせる。 */
    static void isolateStation()
    {
        set_filter([](const Wire &wire) { return wire.station != 1; });
    }

    /* 局 1 が受け取り終えないようにする。相手の終了と遅い相手の切断では、それぞれに必要なパケットだけを失わせる。 */
    static void interruptStation(Departure departure)
    {
        if (departure == Departure::kFinished)
        {
            set_filter([](const Wire &wire) { return wire.station != 1 || wire.is_to_receiver == 0; });
        }
        else if (departure == Departure::kSlow)
        {
            set_filter([](const Wire &wire) { return wire.station != 1 || !is_notice(wire); });
        }
        else
        {
            isolateStation();
        }
    }

    /* 局 1 を、departure の理由でいなくならせる。potr_peer_disconnect() と閉じる関数の戻り値を返す。 */
    int depart(Departure departure)
    {
        int ret = POTR_OK;

        if (departure == Departure::kFinished)
        {
            ret = handles.close(1);
        }

        if (departure == Departure::kDisconnected)
        {
            isolateStation(); /* 切断した後に、局 1 がつながり直さないようにする。 */
            ret = potr_peer_disconnect(handles.values[kSender], peers[1]);
        }

        if (departure == Departure::kExpired)
        {
            isolateStation();
        }

        return ret;
    }
};

} // namespace

// 相手の 1 つがいなくなったとき、受け取り終えていれば未達にならず、受け取り終えていなければ未達になり、どちらも残りの相手に全件が届くことの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
// potr-req: id=POTR-SERVICE-FUNC-005; uuid=b556164c-2c90-4636-b4d3-1ba8d1adfd35
TEST_P(porterCloseDeliveryServerTest, departed_peer_is_undelivered_only_before_completion)
{
    // Arrange
    const Departure departure = GetParam().departure;
    const bool is_complete = GetParam().is_complete != 0;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [状態] - サーバーの監視の期限だけを 1 秒とし、両端の window_size を 16 とする。
    global.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kShortTimeoutMs));
    global.window_size = 16U;
    receiver_global.window_size = 16U;

    // [状態] - サーバーと 3 つの相手をつなげる。
    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(kServer));

    // Pre-Assert

    // Act
    if (!is_complete)
    {
        interruptStation(departure); // [手順] - 受け取り終える前の場合は、局 1 の通信を止める。
    }

    int first_failures = sendNumbers(10); // [手順] - 全員へ 10 件を送る。

    // [手順] - 遅い相手の切断を起こす場合は、送ってよい範囲を使い切った局 1 が送信を妨げ続けるように、切断の通知まで送り続ける。
    const Clock::time_point started = Clock::now();

    while (departure == Departure::kSlow && disconnectedCount(kSender) == 0 && elapsed_since(started) < kWaitMs)
    {
        first_failures += sendNumbers(1);
    }

    if (is_complete)
    {
        (void)waitReceived(1, 1); /* 届いたことは、下の全件の確認で確かめるため、戻り値は明示的に破棄する。 */
        sleep_ms(kConfirmedMs);   // [手順] - 受け取り終えた後の場合は、サーバーが、届いたことを確かめ終えるまで待つ。
    }

    const int depart_ret = depart(departure); // [手順] - 局 1 を、param の理由でいなくならせる。

    // [手順] - サーバーが、局 1 の切断を通知するまで待つ。
    const bool departed = wait_for([] { return s_logs[kSender].disconnected > 0; });
    isolateStation();
    const size_t departed_count = receivedBy(1, 1)[0].size();
    const int second_failures = sendNumbers(20); // [手順] - 残りの相手へ 20 件を送る。
    const CloseResult closed = closeSender();    // [手順] - すぐにサーバーを閉じる。
    const bool received = waitReceived(2, 3);    // [手順] - 残りの相手に、最後の番号が届くまで待つ。

    // Assert
    EXPECT_EQ(0, first_failures);   // [確認_正常系 回数=PARAM] - 全員への送信をすべて受け付けたこと。
    EXPECT_EQ(0, second_failures);  // [確認_正常系 回数=PARAM] - 残りの相手への 20 件の送信をすべて受け付けたこと。
    EXPECT_EQ(POTR_OK, depart_ret); // [確認_正常系 回数=PARAM] - 局 1 をいなくならせる操作が成功すること。
    EXPECT_TRUE(departed);          // [確認_異常系 回数=PARAM] - サーバーが、切断を通知すること。
    EXPECT_TRUE(received);          // [確認_正常系 回数=PARAM] - 残りの相手に、最後の番号が届くこと。

    // [確認_正常系 回数=PARAM] - 残りの 2 つの相手に、欠落も重複もなく全件が届くこと。
    EXPECT_EQ(allReceived(2), receivedBy(2, 3));

    // [確認_正常系 回数=PARAM] - 受け取り終えた後の場合だけ、局 1 に、いなくなる前の 11 件が届いていること。遅い相手の場合は、届いていてもよい。
    EXPECT_TRUE(departure == Departure::kSlow || is_complete == (departed_count == 11U));

    // [確認_正常系 回数=PARAM] - 戻り値が、受け取り終えた後は POTR_OK、受け取り終える前は POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(is_complete ? POTR_OK : POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_正常系 回数=PARAM] - 受け取り終える前の場合だけ、閉じるまでの未達だけが理由の警告が出ること。
    EXPECT_EQ(!is_complete, closed.trace.find("(unconfirmed=0 undelivered=1 result=") != std::string::npos);
}

INSTANTIATE_TEST_SUITE_P(Departures, porterCloseDeliveryServerTest,
                         Values(DepartureParam{"expired_after_completion", Departure::kExpired, 1},
                                DepartureParam{"expired_before_completion", Departure::kExpired, 0},
                                DepartureParam{"finished_after_completion", Departure::kFinished, 1},
                                DepartureParam{"finished_before_completion", Departure::kFinished, 0},
                                DepartureParam{"disconnected_after_completion", Departure::kDisconnected, 1},
                                DepartureParam{"disconnected_before_completion", Departure::kDisconnected, 0},
                                DepartureParam{"slow_before_completion", Departure::kSlow, 0}),
                         [](const TestParamInfo<DepartureParam> &param_info)
                         { return std::string(param_info.param.name); });
