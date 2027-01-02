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

#include <porter/potr_context.h>
#include <porter/potr_handle.h>
#include <porter/potr_peer_table.h>
#include <atomic>

using namespace testing;

namespace
{

/** 相手の 1 つがいなくなる理由です。 */
enum class Departure
{
    kExpired,      /**< 監視の期限切れ。 */
    kFinished,     /**< 相手が先に閉じた。 */
    kDisconnected, /**< サーバーが potr_peer_disconnect() で切断した。 */
    kAuthFailure,  /**< 証明書方式の認証失敗が上限に達した。 */
    kExhausted,    /**< 送出番号を使い切った。 */
    kOverlap,      /**< 新しい相手が受け取り終えた後に、前の相手を切断した。 */
    kSlow          /**< 遅いために、サーバーが切断した。 */
};

/** 相手がいなくなる理由と、受け取り終えているかの組です。 */
struct DepartureParam
{
    std::string name;
    int wait_before_close = 0;
    int is_timed_out = 0;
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
    /* 局 1 の状態は、送信と受信の両スレッドが使うピアのロックを取って調べる。 */
    bool inspectPeer(potr_peer_id id, const std::function<bool(potr_context *, potr_internal_peer_context *)> &check)
    {
        potr_context *ctx = nullptr;
        if (potr_internal_handle_acquire(handles.values[kSender], &ctx) != POTR_OK)
        {
            return false;
        }

        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
        auto *peer = potr_internal_peer_find_by_id(ctx, id);
        const bool result = peer != nullptr && check(ctx, peer);
        cplat_local_lock_unlock(ctx->peers_mutex);
        potr_internal_handle_release(ctx);

        return result;
    }

    /* 通知とピアの更新は別のスレッドで進むため、切断通知の後も解放が終わるまで待つ。 */
    bool waitPeer(potr_peer_id id, const std::function<bool(potr_context *, potr_internal_peer_context *)> &check)
    {
        const auto started = Clock::now();

        do
        {
            if (inspectPeer(id, check))
            {
                return true;
            }

            sleep_ms(1);
        } while (elapsed_since(started) < kSilenceMaxMs);

        return false;
    }

    /* 局 1 の確認状態を保持したまま、局 4 にだけ別のデータを送り、確認を待つ。 */
    bool confirmNewPeer(bool complete)
    {
        openStation(kServer, 4);

        if (HasFatalFailure() || !wait_for([] { return s_logs[kSender].connected == 4; }))
        {
            return false;
        }

        potr_peer_id id;

        {
            std::lock_guard<std::mutex> lock(s_mutex);
            id = s_logs[kSender].peer;
        }

        const uint32_t number = UINT32_MAX;
        if (id == peers[1] ||
            potr_service_send(handles.values[kSender], id, &number, sizeof(number), 0, nullptr) != POTR_OK ||
            !wait_for([] { return s_logs[4].numbers == std::vector<uint32_t>{UINT32_MAX}; }))
        {
            return false;
        }

        return waitPeer(id, [](potr_context *, auto *peer)
                        { return peer->delivery.is_notified != 0 && peer->delivery.confirmed_seq == 1U; }) &&
               inspectPeer(peers[1],
                           [complete](potr_context *ctx, auto *peer)
                           {
                               return (peer->delivery.confirmed_seq == peer->send_window.next_seq) == complete &&
                                      cplat_atomic_load_i32(&ctx->has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE) == 0;
                           });
    }

    /* しきい値までの回数だけを省き、次の実パケットの処理で切断させる。 */
    bool prepareLimit(Departure departure)
    {
        return inspectPeer(peers[1],
                           [departure](potr_context *ctx, auto *peer)
                           {
                               if (departure == Departure::kAuthFailure)
                               {
                                   cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
                                   auto &failures = peer->certificate.auth_failures;
                                   const bool ready = failures.threshold > 0U && peer->certificate.established != 0;
                                   if (ready)
                                   {
                                       failures.count = failures.threshold - 1U;
                                   }
                                   cplat_local_lock_unlock(ctx->certificate_mutex);
                                   return ready;
                               }
                               peer->tx_session.next_counter_hi = UINT64_MAX;
                               peer->tx_session.next_counter_lo = UINT64_MAX;
                               return true;
                           });
    }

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

        if (departure == Departure::kDisconnected || departure == Departure::kOverlap)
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
    const bool timed = GetParam().is_timed_out != 0;
    const bool limit = departure == Departure::kAuthFailure || departure == Departure::kExhausted;
    const bool overlap = departure == Departure::kOverlap;
    const auto corrupt = std::make_shared<std::atomic<bool>>(false);
    const auto lost_peer = std::make_shared<std::string>();
    const auto reason = std::make_shared<std::atomic<bool>>(false);
    const std::string cause = departure == Departure::kExpired       ? " DISCONNECTED (timeout "
                              : departure == Departure::kFinished    ? " FIN received ("
                              : departure == Departure::kAuthFailure ? "authentication failures reached threshold"
                              : departure == Departure::kExhausted   ? "128-bit transmit counter exhausted"
                                                                     : "disconnecting slow peer=";

    // [状態] - 離脱の理由と、未達になった相手を記録する。
    ON_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .WillByDefault(
            [reason, cause, lost_peer](cplat_tracer *tracer, cplat_trace_level level, const cplat_utc_time *at,
                                       const char *text)
            {
                if (text != nullptr && std::strstr(text, cause.c_str()) != nullptr)
                {
                    reason->store(true);
                }
                if (text != nullptr && std::strstr(text, " reason=peer_gone ") != nullptr)
                {
                    std::lock_guard<std::mutex> lock(s_mutex);
                    *lost_peer = text;
                }
                return record_trace(tracer, level, at, text);
            });
    if (departure == Departure::kAuthFailure)
    {
        uses_certificate = 1;

        // [状態] - 指定した時点で、局 1 からの暗号化済みパケット 1 個だけ、認証タグの末尾を変えて送る。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [corrupt](cplat_socket_watch *watch, const void *data, size_t size, const cplat_ipv4_endpoint *endpoint,
                          size_t *sent, cplat_error *detail)
                {
                    uint32_t seq = 0U;
                    if (s_stations.station_of(watch) == 1 &&
                        (packet_flags(data, size, &seq) & POTR_FLAG_ENCRYPTED) != 0U && corrupt->exchange(false))
                    {
                        const auto *bytes = static_cast<const uint8_t *>(data);
                        std::vector<uint8_t> copy(bytes, bytes + size);
                        copy.back() ^= 1U;
                        return delegate_real_cplat_socket_watch_sendto(watch, copy.data(), copy.size(), endpoint, sent,
                                                                       detail);
                    }
                    return send_datagram(watch, data, size, endpoint, sent, detail);
                });
    }

    if (timed)
    {
        global.close_timeout = porter_test_time_setting_ms(300U); // [状態] - 閉じる期限を 300 ミリ秒とする。
    }

    // [状態] - 上限と新旧の相手の試験を除き、サーバーの監視期限を 1 秒とする。両端の window_size は 16 とする。
    if (!limit && !overlap)
    {
        global.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kShortTimeoutMs));
    }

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

        if (GetParam().wait_before_close == 0)
        {
            sleep_ms(kConfirmedMs); // [手順] - 送ってすぐ閉じる条件では、最初の 10 件の確認を待つ。
        }
    }

    // [手順] - 離脱前に、局 1 宛ての送出と到着確認の進み具合を調べる。
    const bool progress =
        departure == Departure::kSlow ||
        waitPeer(peers[1], [is_complete](potr_context *, auto *peer)
                 { return peer->send_window.next_seq == 11U && (peer->delivery.confirmed_seq == 11U) == is_complete; });

    // [手順] - 新旧の相手がいる場合は、局 4 への到着確認が局 1 の確認状態を変えないことを調べる。
    const bool distinct = !overlap || confirmNewPeer(is_complete);

    if (limit)
    {
        isolateStation(); // [手順] - 局 1 の再接続を防ぎ、認証の失敗か送出番号の使い切りを起こす。
    }

    const bool prepared = !limit || prepareLimit(departure);
    corrupt->store(departure == Departure::kAuthFailure);
    const int depart_ret = depart(departure); // [手順] - 局 1 を、param の理由でいなくならせる。

    // [手順] - サーバーが、局 1 の切断を通知するまで待つ。
    const bool departed = wait_for([] { return s_logs[kSender].disconnected > 0; }, kSilenceMaxMs);
    isolateStation();

    // [手順] - 解放の処理が終わった時点で、局 1 の分だけが未達の原因かを調べる。
    const std::string peer_reason = " peer=" + std::to_string(peers[1]) + " reason=peer_gone ";
    const bool released =
        departed &&
        waitPeer(peers[2],
                 [&](potr_context *ctx, auto *)
                 {
                     std::lock_guard<std::mutex> lock(s_mutex);
                     return potr_internal_peer_find_by_id(ctx, peers[1]) == nullptr &&
                            (cplat_atomic_load_i32(&ctx->has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE) != 0) ==
                                !is_complete &&
                            (is_complete ? lost_peer->empty() : lost_peer->find(peer_reason) != std::string::npos);
                 });
    const bool expected_cause = departure == Departure::kDisconnected || overlap || reason->load();
    const size_t departed_count = receivedBy(1, 1)[0].size();
    const uint32_t first_after = next_number;
    const int second_failures = sendNumbers(20); // [手順] - 残りの相手へ 20 件を送る。

    // [手順] - 到着を待つ場合は、閉じる前に局 2 と局 3 の全件を照合する。
    const bool before = GetParam().wait_before_close == 0 || (waitReceived(2, 3) && allReceived(2) == receivedBy(2, 3));
    bool acknowledged = !timed;
    bool last = true;

    if (timed)
    {
        // [手順] - 局 2 の確認が追い付くまで待つ。
        acknowledged = waitPeer(peers[2], [](potr_context *, auto *peer)
                                { return peer->delivery.confirmed_seq == peer->send_window.next_seq; });

        // [手順] - 局 2 の確認を止め、最後の 1 件を残った全員に届ける。
        set_filter([](const Wire &wire) { return wire.station != 1 && (wire.station != 2 || !is_notice(wire)); });
        last = sendNumber() == POTR_OK && waitReceived(2, overlap ? 4 : 3);
    }

    // [手順] - 新しい局には、専用の 1 件と前の局の切断後の全件が届くまで待つ。
    auto expected = numbersFrom(first_after);
    expected.insert(expected.begin(), UINT32_MAX);
    const bool new_peer = !overlap || (waitReceived(4, 4) && receivedBy(4, 4)[0] == expected);
    const CloseResult closed = closeSender(); // [手順] - サーバーを閉じる。
    const bool received = waitReceived(2, 3); // [手順] - 残りの相手に、最後の番号が届くまで待つ。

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

    EXPECT_TRUE(released);     // [確認_正常系 回数=PARAM] - 局 1 の解放時、未確認の場合だけ局 1 が未達となること。
    EXPECT_TRUE(new_peer);     // [確認_正常系 回数=PARAM] - 局 4 にも参加後の全件が届くこと。
    EXPECT_TRUE(progress);     // [確認_正常系 回数=PARAM] - 遅延以外では離脱時の送出と確認が予定どおりであること。
    EXPECT_TRUE(before);       // [確認_正常系 回数=PARAM] - 到着を待つ場合は、閉じる前に残りの相手に全件が届くこと。
    EXPECT_TRUE(acknowledged); // [確認_正常系 回数=PARAM] - 追加送信の直前まで局 2 が確認済みであること。
    EXPECT_TRUE(last);         // [確認_正常系 回数=PARAM] - 期限を過ぎる場合も最後の送信が成功し、全員に届くこと。
    EXPECT_TRUE(distinct);     // [確認_正常系 回数=PARAM] - 局 4 の確認で局 1 の判定が変わらないこと。
    EXPECT_TRUE(prepared);     // [確認_正常系 回数=PARAM] - 上限を使う場合は局 1 の設定に成功すること。

    // [確認_異常系 回数=PARAM] - 明示的に切断した場合を除き、指定の離脱理由が記録されること。
    EXPECT_TRUE(expected_cause);

    // [確認_正常系 回数=PARAM] - 期限超過を優先し、それ以外は離脱時の確認の有無で決まること。
    EXPECT_EQ(timed ? POTR_ERR_TIMEOUT : (is_complete ? POTR_OK : POTR_ERR_DISCONNECTED), closed.ret);

    // [確認_正常系 回数=PARAM] - 未達のときは、期限を過ぎた場合だけ局 2 の未確認分も残ること。
    EXPECT_EQ(!is_complete, closed.trace.find(timed ? "(unconfirmed=1 undelivered=1 result="
                                                    : "(unconfirmed=0 undelivered=1 result=") != std::string::npos);
}

namespace
{
std::vector<DepartureParam> departures()
{
    std::vector<DepartureParam> cases;

    for (const auto &item : std::vector<std::pair<std::string, Departure>>{{"expired", Departure::kExpired},
                                                                           {"finished", Departure::kFinished},
                                                                           {"disconnected", Departure::kDisconnected},
                                                                           {"slow", Departure::kSlow},
                                                                           {"auth_failure", Departure::kAuthFailure},
                                                                           {"exhausted", Departure::kExhausted},
                                                                           {"overlap", Departure::kOverlap}})
    {
        const auto kind = item.second;
        const auto before = item.first + "_before_completion";
        const auto after = item.first + "_after_completion";

        if (kind != Departure::kOverlap && kind != Departure::kAuthFailure && kind != Departure::kExhausted)
        {
            cases.push_back({before, 0, 0, kind, 0});

            if (kind != Departure::kSlow)
            {
                cases.push_back({after, 0, 0, kind, 1});
            }
        }

        cases.push_back({before + "_delivered", 1, 0, kind, 0});
        cases.push_back({before + "_timed_out", 1, 1, kind, 0});

        if (kind != Departure::kSlow)
        {
            cases.push_back({after + "_delivered", 1, 0, kind, 1});
        }
    }

    return cases;
}
} // namespace

INSTANTIATE_TEST_SUITE_P(Departures, porterCloseDeliveryServerTest, ValuesIn(departures()),
                         [](const TestParamInfo<DepartureParam> &param_info) { return param_info.param.name; });
