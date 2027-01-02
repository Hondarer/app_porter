/**
 *******************************************************************************
 *  @file           porterCloseDeliveryTest.cc
 *  @brief          再送を行う UDP で、損失があっても全件が届くことと、閉じるときの確認を、実ソケットで確かめる結合テストです。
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

using namespace testing;

namespace
{

/** 5 つの通信種別で確かめる土台です。 */
class porterCloseDeliveryTest : public porterCloseDeliveryFixture, public WithParamInterface<Route>
{
};

} // namespace

// 連続で送ってすぐに閉じても、すべての受信側に全件が届き、POTR_OK が返ることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryTest, everything_is_delivered_when_closed_right_after_sending)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    const int failures = sendNumbers(1000);   // [手順] - 1,000 件を、待ち合わせを指定せずに続けて送る。
    const CloseResult closed = closeSender(); // [手順] - すぐに送る局を閉じる。受け取る局は開いたままにする。
    const bool received = waitReceived(1, GetParam().receiver_count); // [手順] - 最後の番号の通知を待つ。

    // Assert
    EXPECT_EQ(0, failures);         // [確認_正常系 回数=PARAM] - 1,000 件の送信をすべて受け付けたこと。
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。
    EXPECT_EQ("", closed.trace);    // [確認_正常系 回数=PARAM] - 確かめられないデータの警告が出ていないこと。
    EXPECT_TRUE(received);          // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、最後の番号が届くこと。

    // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、送った順に、欠落も重複もなく全件が届くこと。
    EXPECT_EQ(allReceived(GetParam().receiver_count), receivedBy(1, GetParam().receiver_count));
}

// 最後の DATA だけが失われても、次の PING を待たずに再送され、すぐに POTR_OK で閉じることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
// potr-req: id=POTR-DELIVERY-FUNC-026; uuid=55deaea0-e802-48d3-803e-e25927ee47bb
TEST_P(porterCloseDeliveryTest, lost_last_data_is_resent_before_next_ping)
{
    // Arrange
    const auto lost = std::make_shared<int64_t>(0);

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(10000, 30000); // [状態] - PING の間隔を 10 秒、監視の期限を 30 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // [状態] - これから送る 10 件の最後の DATA を、受け取る局ごとに 1 回だけ失わせる。
    set_filter(drop_first_time(next_number + 9U, next_number + 9U, lost));

    // Pre-Assert

    // Act
    const int failures = sendNumbers(10);                             // [手順] - 10 件を続けて送る。
    const CloseResult closed = closeSender();                         // [手順] - すぐに送る局を閉じる。
    const bool received = waitReceived(1, GetParam().receiver_count); // [手順] - 最後の番号の通知を待つ。

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系 回数=PARAM] - 10 件の送信をすべて受け付けたこと。

    // [確認_正常系 回数=PARAM] - 最後の DATA を、受け取る局のすべてで 1 回ずつ失わせたこと。
    EXPECT_EQ(GetParam().receiver_count, *lost);
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 閉じる関数が、次の PING を待たず、1 秒より早く戻ること。
    EXPECT_GT(1000, closed.elapsed_ms);
    EXPECT_TRUE(received); // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、最後の番号が届くこと。

    // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、全件が届くこと。
    EXPECT_EQ(allReceived(GetParam().receiver_count), receivedBy(1, GetParam().receiver_count));
}

// DATA と範囲の通知と問い合わせの一部を失わせても、すべての受信側に全件が届くことの確認
// potr-req: id=POTR-DELIVERY-FUNC-026; uuid=55deaea0-e802-48d3-803e-e25927ee47bb
TEST_P(porterCloseDeliveryTest, everything_is_delivered_with_partial_loss)
{
    // Arrange
    int64_t flow_counts[kStations] = {};
    int64_t lost_flow_count = 0;
    std::set<std::pair<int, int64_t>> seen;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [状態] - 遅い受信側を待つのをやめない設定にする。(失わせた通知による停止で、除外されないようにするため)
    disableExclusion();
    global.close_timeout = porter_test_time_setting_ms(30000U); // [状態] - 閉じる期限を 30 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    /*
     * フロー制御のパケットは、局ごとに数える。まとめて数えると、1 個の問い合わせが 3 つの局に届いてちょうど 3 個になり、
     * 届く順番が変わらない環境では、同じ局に宛てた問い合わせだけを失わせ続ける。
     */
    // [状態] - 番号が 10 の倍数の DATA を局ごとに 1 回と、フロー制御のパケットを局ごとに 3 個に 1 個、失わせる。
    set_filter(
        [&flow_counts, &lost_flow_count, &seen](const Wire &wire)
        {
            if ((wire.flags & POTR_FLAG_FLOW_CONTROL) != 0U)
            {
                const bool is_passed = ++flow_counts[wire.station] % 3 != 0;

                lost_flow_count += is_passed ? 0 : 1;

                return is_passed;
            }

            return wire.is_to_receiver == 0 || wire.number <= 0 || wire.number % 10 != 0 ||
                   !seen.insert({wire.station, wire.number}).second;
        });

    // Pre-Assert

    // Act
    const int failures = sendNumbers(500);                            // [手順] - 500 件を続けて送る。
    const CloseResult closed = closeSender();                         // [手順] - すぐに送る局を閉じる。
    const bool received = waitReceived(1, GetParam().receiver_count); // [手順] - 最後の番号の通知を待つ。
    set_filter(nullptr);                                              // [手順] - 失わせるのをやめる。

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系 回数=PARAM] - 500 件の送信をすべて受け付けたこと。

    // [確認_正常系 回数=PARAM] - 受け取る局のすべてで、番号が 10 の倍数の DATA を 50 個ずつ失わせたこと。
    EXPECT_EQ(static_cast<size_t>(GetParam().receiver_count) * 50U, seen.size());
    EXPECT_LE(1, lost_flow_count);  // [確認_正常系 回数=PARAM] - フロー制御のパケットを 1 個以上失わせたこと。
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。
    EXPECT_TRUE(received);          // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、最後の番号が届くこと。

    // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、送った順に、欠落も重複もなく全件が届くこと。
    EXPECT_EQ(allReceived(GetParam().receiver_count), receivedBy(1, GetParam().receiver_count));
}

// 送ってよい範囲の後ろがすべて失われて送信が止まっても、次の PING を待たずに再送され、送信が続くことの確認
// potr-req: id=POTR-DELIVERY-FUNC-026; uuid=55deaea0-e802-48d3-803e-e25927ee47bb
TEST_P(porterCloseDeliveryTest, sending_resumes_before_next_ping_when_end_of_range_is_lost)
{
    // Arrange
    const auto lost = std::make_shared<int64_t>(0);

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(10000, 30000); // [状態] - PING の間隔を 10 秒、監視の期限を 30 秒とする。
    disableExclusion();      // [状態] - 遅い受信側を待つのをやめない設定にする。

    // [状態] - 両端の window_size を 16 とする。
    global.window_size = 16U;
    receiver_global.window_size = 16U;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // [状態] - 番号 5 から 20 までの 16 個の DATA を、局ごとに 1 回ずつ失わせる。範囲は最大 15 個のため、範囲の最後の DATA が必ず含まれる。
    set_filter(drop_first_time(5U, 20U, lost));

    // Pre-Assert

    // Act
    const Clock::time_point started = Clock::now();
    const int failures = sendNumbers(100);                            // [手順] - 100 件を続けて送る。
    const bool received = waitReceived(1, GetParam().receiver_count); // [手順] - 最後の番号の通知を待つ。
    const int64_t elapsed_ms = elapsed_since(started);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系 回数=PARAM] - 100 件の送信をすべて受け付けたこと。

    // [確認_正常系 回数=PARAM] - 受け取る局のすべてで、16 個の DATA を 1 回ずつ失わせたこと。
    EXPECT_EQ(GetParam().receiver_count * 16, *lost);
    EXPECT_TRUE(received); // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、最後の番号が届くこと。

    // [確認_正常系 回数=PARAM] - PING の間隔の半分の 5 秒より早く、全件が届くこと。
    EXPECT_GT(5000, elapsed_ms);
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、全件が届くこと。
    EXPECT_EQ(allReceived(GetParam().receiver_count), receivedBy(1, GetParam().receiver_count));
}

// すでに受け取った番号の再送の要求が、控えがなくなった後に届いても、未達にならないことの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryTest, late_request_for_received_data_is_not_undelivered)
{
    // Arrange
    int64_t held_count = 0;
    size_t held_size = 0U;
    const auto lost = std::make_shared<int64_t>(0);

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // ほかの局も失うと、ほかの局の要求による再送が先に届き、局 1 が要求を送らないことがある。
    // [状態] - 次の番号の DATA を、局 1 だけ 1 回失わせる。局 1 の最初の再送の要求は、渡さずに残す。
    const Filter drop_data = drop_first_time(next_number, next_number, lost);
    set_filter(
        [&held_count, &held_size, drop_data](const Wire &wire)
        {
            if (wire.station == 1 && wire.is_to_receiver == 0 && (wire.flags & POTR_FLAG_NACK) != 0U && held_count == 0)
            {
                held_count++;
                held_size = wire.size;
                s_held.emplace_back(wire.data, wire.data + wire.size);

                return false;
            }

            return wire.station != 1 || drop_data(wire);
        });

    // Pre-Assert

    // Act
    const int failures = sendNumbers(200); // [手順] - window_size の 64 より多い 200 件を送り、全件が届くまで待つ。
    const bool received = waitReceived(1, GetParam().receiver_count);
    sleep_ms(kConfirmedMs); // [手順] - 送る局が、届いたことを確かめ終えるまで待つ。

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_replaying = 1; // [手順] - 残しておいた再送の要求を、局 1 から送る。
    }

    // [手順] - 保留した要求を取り出し、OS への送出が終わるまで待つ。
    const bool replayed = wait_for([] { return s_held.empty() && !s_replayed_sizes.empty(); }, kSilenceMaxMs);

    // [手順] - 送る局が、再送の要求を処理するまで待つ。処理したことは通知されないため、状態では待てない。
    sleep_ms(kReportedMs);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。
    set_filter(nullptr);                      // [手順] - 失わせるのをやめる。

    std::vector<size_t> replayed_sizes;

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        replayed_sizes = s_replayed_sizes;
    }

    // Assert
    EXPECT_EQ(0, failures);   // [確認_正常系 回数=PARAM] - 200 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);    // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、最後の番号が届くこと。
    EXPECT_EQ(1, held_count); // [確認_正常系 回数=PARAM] - 局 1 の再送の要求を 1 個残したこと。

    // [確認_正常系 回数=PARAM] - 再投入の送出が 1 回成功し、要求の全バイトを OS が受け付けたこと。
    EXPECT_EQ(std::vector<size_t>{held_size}, replayed_sizes);
    EXPECT_TRUE(replayed);          // [確認_正常系 回数=PARAM] - 残しておいた再送の要求を送ったこと。
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、全件が届くこと。
    EXPECT_EQ(allReceived(GetParam().receiver_count), receivedBy(1, GetParam().receiver_count));
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryTest, Values(kUnicast, kMulticast, kBroadcast, kBidir, kServer),
                         route_name);

namespace
{

/** 両端の window_size の組です。 */
struct WindowParam
{
    const char *name;
    Route route;
    uint16_t sender_window;
    uint16_t receiver_window;
    int _pad; /**< 8 [byte] アラインメント用の明示パディング。 */
};

void PrintTo(const WindowParam &, std::ostream *);
void PrintTo(const WindowParam &param, std::ostream *os)
{
    *os << param.name;
}

/* 局ごとの新規 DATA と、受け取ったと送る局が知っている範囲の次の番号。初回の通番は 0。 */
struct Outstanding
{
    const potr_internal_receiver *receiver = nullptr;
    uint32_t confirmed = 0U;
    uint32_t next = 0U;
    uint32_t sending = 0U;
    uint32_t closing = 0U;

    void record(uint32_t seq, bool is_closing)
    {
        if (static_cast<int32_t>(seq - next) < 0)
        {
            return; /* 再送や別経路の同じ DATA は数えない。 */
        }

        next = seq + 1U;
        uint32_t &peak = is_closing ? closing : sending;
        peak = (std::max)(peak, next - confirmed);
    }
};

/* 送出中に製品のロックを取り直さずに済むよう、確認番号を保護するロックを解く直前に写す。 */
struct WindowObservation
{
    std::mutex mutex;
    potr_context *sender = nullptr;
    cplat_local_lock *guard = nullptr;
    std::vector<Outstanding> logs;
    std::vector<uint16_t> destinations;
    uint32_t width = 0U; /* 受け取った次の番号から、送出上限までの個数 */
    int is_server = 0;

    WindowObservation(const Route &route, const std::vector<uint16_t> &ports, uint32_t window_size)
        : logs(static_cast<size_t>(route.receiver_count)), width(window_size - 1U),
          is_server(is_from_server(route) ? 1 : 0)
    {
        for (size_t i = 1U; i <= logs.size(); i++)
        {
            destinations.push_back(cplat_hton16(ports[i]));
        }
    }

    /*
     * 片方向の種別では、受信報告が送出上限だけを運ぶことがある。
     * 送出上限は、受け取った次の番号に両端の window_size の小さいほうから 1 を引いた数を加えた値なので、そこから逆算する。
     */
    uint32_t confirmed_by(const potr_internal_receiver &receiver, uint32_t confirmed) const
    {
        const uint32_t reported = static_cast<uint32_t>(receiver.flow_send_limit) - width;
        const bool is_held = (receiver.flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK) == POTR_FLOW_SEND_LIMIT_HELD;

        return (is_held && static_cast<int32_t>(reported - confirmed) > 0) ? reported : confirmed;
    }

    void snapshot(cplat_local_lock *mtx)
    {
        std::lock_guard<std::mutex> lock(mutex);

        if (mtx != guard || sender == nullptr)
        {
            return;
        }

        if (is_server != 0)
        {
            for (int i = 0; i < sender->max_peers; i++)
            {
                const auto &peer = sender->peers[i];
                if (peer.active != 0)
                {
                    for (size_t j = 0U; j < logs.size(); j++)
                    {
                        if (peer.dest_addr[0].port == destinations[j])
                        {
                            logs[j].confirmed = peer.delivery.confirmed_seq;
                        }
                    }
                }
            }
        }
        else if (logs.size() == 1U)
        {
            logs.front().confirmed = sender->delivery.confirmed_seq;

            if (sender->service.type == POTR_TYPE_UNICAST && sender->receivers != nullptr)
            {
                logs.front().confirmed = confirmed_by(*sender->receivers, sender->delivery.confirmed_seq);
            }
        }
        else
        {
            /* この試験では局の出入りがない。報告の到着順によらず、同じ受信者の記録を更新する。 */
            for (const auto *r = sender->receivers; r != nullptr; r = r->next)
            {
                for (Outstanding &log : logs)
                {
                    if (log.receiver == nullptr || log.receiver == r)
                    {
                        log.receiver = r;
                        log.confirmed = confirmed_by(*r, r->delivery.confirmed_seq);
                        break;
                    }
                }
            }
        }
    }

    void sent(uint32_t seq, const cplat_ipv4_endpoint *endpoint)
    {
        std::unique_lock<std::mutex> lock(mutex);

        /* N 対 1 は全員宛の受付にも peers_mutex が要るため、最後の 1 件だけを残す。 */
        if (sender != nullptr && seq == (is_server != 0 ? 1000U : 800U))
        {
            lock.unlock();
            const auto started = Clock::now();
            while (cplat_atomic_load_i32(&sender->close_requested, CPLAT_MEMORY_ORDER_ACQUIRE) == 0 &&
                   elapsed_since(started) < kSilenceMaxMs)
            {
                std::this_thread::yield();
            }

            lock.lock();
        }

        const bool closing =
            sender != nullptr && cplat_atomic_load_i32(&sender->close_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0;

        for (size_t i = 0U; i < logs.size(); i++)
        {
            if (is_server == 0 || (endpoint != nullptr && endpoint->port == destinations[i]))
            {
                logs[i].record(seq, closing);
            }
        }
    }
};

class porterCloseDeliveryWindowTest : public porterCloseDeliveryFixture, public WithParamInterface<WindowParam>
{
};

} // namespace

// 両端の window_size が違っても、問い合わせを待たずに送信が続き、全件が届くことの確認
// potr-req: id=POTR-DELIVERY-FUNC-018; uuid=7ec73e14-fe88-4e9c-994a-6d8990caa4ba
TEST_P(porterCloseDeliveryWindowTest, different_window_sizes_do_not_lose_data)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    const Route &route = GetParam().route;

    // [状態] - 両端の window_size を違う値にする。
    global.window_size = GetParam().sender_window;
    receiver_global.window_size = GetParam().receiver_window;

    disableExclusion(); // [状態] - 遅い受信者も最後まで待つ。
    const auto observation = std::make_shared<WindowObservation>(
        route, ports, (std::min)(GetParam().sender_window, GetParam().receiver_window));

    // [状態] - 送る局が受理した確認番号を、保護するロックを解く直前に記録する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(
            [observation](cplat_local_lock *mtx)
            {
                observation->snapshot(mtx);
                delegate_real_cplat_local_lock_unlock(mtx);
            });
    {
        std::lock_guard<std::mutex> lock(s_mutex);

        // [状態] - 初回の送信から局別に未確認数を数え、終盤の DATA は閉じ始めてから OS へ渡す。
        s_on_data = [observation](uint32_t seq, const cplat_ipv4_endpoint *endpoint)
        { observation->sent(seq, endpoint); };
    }

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(route));

    potr_context *ctx = nullptr;

    // [状態確認] - 送る局の内部状態を参照できること。
    ASSERT_EQ(POTR_OK, potr_internal_handle_acquire(handles.values[kSender], &ctx));
    cplat_local_lock *guard = is_from_server(route) ? ctx->peers_mutex : ctx->callback_mutex;

    {
        std::lock_guard<std::mutex> lock(observation->mutex);
        observation->sender = ctx;
        observation->guard = guard;
    }

    // [状態] - 初回の送信に対する通知がすでに届いていれば、その確認番号も写す。
    (void)cplat_local_lock_lock(guard, cplat_timespan_infinity());
    cplat_local_lock_unlock(guard);

    // 以後は送る局のスレッドが動いている間だけ、その局の状態を参照する。
    potr_internal_handle_release(ctx);

    // Pre-Assert

    // Act
    const int failures = sendNumbers(1000);   // [手順] - 1,000 件を続けて送る。
    const CloseResult closed = closeSender(); // [手順] - すぐに送る局を閉じる。

    {
        std::lock_guard<std::mutex> lock(observation->mutex);
        observation->sender = nullptr;
        observation->guard = nullptr;
    }

    const bool received = waitReceived(1, route.receiver_count); // [手順] - 最後の番号の通知を待つ。

    // Assert
    EXPECT_EQ(0, failures);         // [確認_正常系 回数=PARAM] - 1,000 件の送信をすべて受け付けたこと。
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。
    EXPECT_TRUE(received);          // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、最後の番号が届くこと。

    const uint32_t limit = (std::min)(GetParam().sender_window, GetParam().receiver_window);

    for (const Outstanding &log : observation->logs)
    {
        EXPECT_EQ(next_number, log.next); // [確認_正常系 回数=PARAM] - 各局宛に最後の DATA まで送出したこと。
        EXPECT_GT(log.sending, 0U);       // [確認_正常系 回数=PARAM] - 通常の送信中に新規 DATA を送出したこと。
        EXPECT_LE(log.sending, limit); // [確認_正常系 回数=PARAM] - 通常の未確認数の最大が小さい側の範囲内であること。
        EXPECT_GT(log.closing, 0U);    // [確認_正常系 回数=PARAM] - 閉じる処理中に新規 DATA を送出したこと。
        EXPECT_LE(log.closing, limit); // [確認_正常系 回数=PARAM] - 閉じる間の未確認数の最大も同じ範囲内であること。
    }

    // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、送った順に、欠落も重複もなく全件が届くこと。
    EXPECT_EQ(allReceived(route.receiver_count), receivedBy(1, route.receiver_count));
}

INSTANTIATE_TEST_SUITE_P(Windows, porterCloseDeliveryWindowTest,
                         Values(WindowParam{"unicast_64_256", kUnicast, 64U, 256U, 0},
                                WindowParam{"unicast_256_64", kUnicast, 256U, 64U, 0},
                                WindowParam{"multicast_64_256", kMulticast, 64U, 256U, 0},
                                WindowParam{"multicast_256_64", kMulticast, 256U, 64U, 0},
                                WindowParam{"broadcast_64_256", kBroadcast, 64U, 256U, 0},
                                WindowParam{"broadcast_256_64", kBroadcast, 256U, 64U, 0},
                                WindowParam{"unicast_bidir_64_256", kBidir, 64U, 256U, 0},
                                WindowParam{"unicast_bidir_256_64", kBidir, 256U, 64U, 0},
                                WindowParam{"unicast_bidir_n1_64_256", kServer, 64U, 256U, 0},
                                WindowParam{"unicast_bidir_n1_256_64", kServer, 256U, 64U, 0}),
                         [](const TestParamInfo<WindowParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 確認のために渡すパケットの種類です。 */
enum class Control
{
    kQuery,  /**< 確認の問い合わせ。 */
    kNotice, /**< 範囲の通知。 */
    kRequest /**< 再送の要求。 */
};

/** 失わせる確認のパケットです。 */
struct ControlParam
{
    std::string name;
    Route route;
    Control control;
    int _pad; /**< 8 [byte] アラインメント用の明示パディング。 */
};

void PrintTo(const ControlParam &, std::ostream *);
void PrintTo(const ControlParam &param, std::ostream *os)
{
    *os << param.name;
}

std::vector<ControlParam> every_control()
{
    const std::pair<const char *, Control> controls[] = {
        {"query", Control::kQuery}, {"notice", Control::kNotice}, {"request", Control::kRequest}};
    std::vector<ControlParam> params;

    for (const Route &route : {kUnicast, kMulticast, kBroadcast, kBidir, kServer})
    {
        for (const auto &control : controls)
        {
            params.push_back(ControlParam{std::string(route.name) + "_" + control.first, route, control.second, 0});
        }
    }

    return params;
}

bool is_control(const Wire &wire, Control control)
{
    switch (control)
    {
    case Control::kQuery:
        return wire.is_to_receiver != 0 && is_query(wire);
    case Control::kNotice:
        return wire.is_to_receiver == 0 && (wire.flags & POTR_FLAG_FLOW_CONTROL) != 0U;
    case Control::kRequest:
    default:
        return wire.is_to_receiver == 0 && (wire.flags & POTR_FLAG_NACK) != 0U;
    }
}

class porterCloseDeliveryControlTest : public porterCloseDeliveryFixture, public WithParamInterface<ControlParam>
{
};

} // namespace

// 確認の問い合わせ、範囲の通知、再送の要求の 1 回目が失われても、全件が届いて POTR_OK で閉じることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryControlTest, lost_first_control_packet_is_recovered)
{
    // Arrange
    const Route &route = GetParam().route;
    const Control control = GetParam().control;
    const auto lost_data = std::make_shared<int64_t>(0);
    std::set<int> lost_control;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(route));

    // [状態] - これから送る 10 件の最後の DATA と、GetParam().control の種類のパケットを、受け取る局ごとに 1 回ずつ失わせる。
    const Filter drop_data = drop_first_time(next_number + 9U, next_number + 9U, lost_data);
    set_filter(
        [&control, drop_data, &lost_control](const Wire &wire)
        {
            if (is_control(wire, control) && lost_control.insert(wire.station).second)
            {
                return false;
            }

            return drop_data(wire);
        });

    // Pre-Assert

    // Act
    const int failures = sendNumbers(10);                        // [手順] - 10 件を続けて送る。
    const CloseResult closed = closeSender();                    // [手順] - すぐに送る局を閉じる。
    const bool received = waitReceived(1, route.receiver_count); // [手順] - 最後の番号の通知を待つ。
    set_filter(nullptr);                                         // [手順] - 失わせるのをやめる。

    // Assert
    EXPECT_EQ(0, failures);                      // [確認_正常系 回数=PARAM] - 10 件の送信をすべて受け付けたこと。
    EXPECT_EQ(route.receiver_count, *lost_data); // [確認_正常系 回数=PARAM] - 最後の DATA を局ごとに失わせたこと。

    // [確認_正常系 回数=PARAM] - 確認のためのパケットを 1 個以上失わせたこと。
    EXPECT_FALSE(lost_control.empty());
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。
    EXPECT_TRUE(received);          // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、最後の番号が届くこと。

    // [確認_正常系 回数=PARAM] - 受け取る局のすべてに、全件が届くこと。
    EXPECT_EQ(allReceived(route.receiver_count), receivedBy(1, route.receiver_count));
}

INSTANTIATE_TEST_SUITE_P(Controls, porterCloseDeliveryControlTest, ValuesIn(every_control()),
                         [](const TestParamInfo<ControlParam> &param_info) { return param_info.param.name; });

namespace
{

/** 受信側を開かない場合の期待値です。 */
struct AbsentParam
{
    Route route;
    int expected_ret;
    int _pad; /**< 8 [byte] アラインメント用の明示パディング。 */
};

void PrintTo(const AbsentParam &, std::ostream *);
void PrintTo(const AbsentParam &param, std::ostream *os)
{
    *os << param.route.name << ", expected_ret: " << param.expected_ret;
}

class porterCloseDeliveryAbsentTest : public porterCloseDeliveryFixture, public WithParamInterface<AbsentParam>
{
};

} // namespace

// 受信側がいないまま送って閉じると、約 1 秒待ち、unicast では未確認、multicast と broadcast では POTR_OK になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryAbsentTest, absent_receiver_is_waited_for_one_second)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [状態] - 受け取る局を開かず、送る局だけを開く。
    // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation 回数=PARAM]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(GetParam().route, kSender));

    // Pre-Assert

    // Act
    const int failures = sendNumbers(3);      // [手順] - 3 件を送る。
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系 回数=PARAM] - 3 件の送信をすべて受け付けたこと。

    // [確認_異常系 回数=PARAM] - 閉じる関数の戻り値が GetParam().expected_ret であること。
    EXPECT_EQ(GetParam().expected_ret, closed.ret);
    EXPECT_LE(kSilenceMinMs, closed.elapsed_ms); // [確認_正常系 回数=PARAM] - 約 1 秒の間、受信側を待つこと。
    EXPECT_GT(kSilenceMaxMs, closed.elapsed_ms); // [確認_正常系 回数=PARAM] - 1 秒を過ぎたら、待つのをやめること。
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryAbsentTest,
                         Values(AbsentParam{kUnicast, POTR_ERR_DISCONNECTED, 0}, AbsentParam{kMulticast, POTR_OK, 0},
                                AbsentParam{kBroadcast, POTR_OK, 0}),
                         [](const TestParamInfo<AbsentParam> &param_info)
                         { return std::string(param_info.param.route.name); });

namespace
{

/** 受信側から何も届かなくなる理由です。 */
struct SilentParam
{
    const char *name;
    Route route;
    int64_t is_receiver_closed; /* 受信側を先に閉じるか。そうでなければ、受信側が送るパケットをすべて失わせる */
};

void PrintTo(const SilentParam &, std::ostream *);
void PrintTo(const SilentParam &param, std::ostream *os)
{
    *os << param.name;
}

class porterCloseDeliverySilentTest : public porterCloseDeliveryFixture, public WithParamInterface<SilentParam>
{
};

} // namespace

// 受信側から何も届かなくなった後に送って閉じると、約 1 秒で待つのをやめ、確かめられないデータがあることを返すことの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliverySilentTest, silent_receiver_is_given_up_after_one_second)
{
    // Arrange
    const Route &route = GetParam().route;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(route));
    sleep_ms(kReportedMs); // [状態] - 受け取る局のすべての通知が、送る局へ届くまで待つ。

    if (GetParam().is_receiver_closed != 0)
    {
        for (int station = 1; station <= route.receiver_count; station++)
        {
            // [状態] - 受け取る局をすべて閉じる。データを送っていないため、戻り値は明示的に破棄する。
            (void)handles.close(station);
        }
    }
    else
    {
        set_filter(drop_from_receivers()); // [状態] - 受け取る局が送るパケットを、すべて失わせる。
    }

    // Pre-Assert

    // Act
    const int failures = sendNumbers(10);     // [手順] - 10 件を送る。
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系 回数=PARAM] - 10 件の送信をすべて受け付けたこと。

    // [確認_異常系 回数=PARAM] - 閉じる関数の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);
    EXPECT_LE(kSilenceMinMs, closed.elapsed_ms); // [確認_正常系 回数=PARAM] - 約 1 秒の間、確認を待つこと。
    EXPECT_GT(kSilenceMaxMs, closed.elapsed_ms); // [確認_正常系 回数=PARAM] - 1 秒を過ぎたら、待つのをやめること。

    // [確認_異常系 回数=PARAM] - 受け取る局の数だけ確かめられなかったことと、それまでに未達がないことが、警告に出ること。
    EXPECT_THAT(closed.trace,
                HasSubstr("(unconfirmed=" + std::to_string(route.receiver_count) + " undelivered=0 result="));
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliverySilentTest,
                         Values(SilentParam{"unicast", kUnicast, 0}, SilentParam{"multicast", kMulticast, 0},
                                SilentParam{"broadcast", kBroadcast, 0}, SilentParam{"unicast_bidir", kBidir, 0},
                                SilentParam{"unicast_bidir_n1", kServer, 0}, SilentParam{"unicast_closed", kUnicast, 1},
                                SilentParam{"multicast_closed", kMulticast, 1},
                                SilentParam{"broadcast_closed", kBroadcast, 1}),
                         [](const TestParamInfo<SilentParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 送信待ちが残ったまま、受信側がいなくなる場面を確かめる土台です。 */
class porterCloseDeliveryVanishedTest : public porterCloseDeliveryFixture, public WithParamInterface<Route>
{
};

} // namespace

// 送ってよい範囲の外のデータが残ったまま受信側がいなくなっても、範囲で止まる 1 秒と確認の 1 秒を重ねて待たずに閉じることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryVanishedTest, vanished_receiver_with_queued_data_is_waited_once)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    disableExclusion(); // [状態] - 遅い相手を切断しない設定にする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));
    sleep_ms(kReportedMs);             // [状態] - 範囲の通知が、送る局へ届くまで待つ。
    set_filter(drop_from_receivers()); // [状態] - 受け取る局が送るパケットを、すべて失わせる。

    // Pre-Assert

    // Act
    /* N 対 1 では、範囲を使い切ると、受け付けられるまで送り直す。その間も受信側を待つため、送り始めてからの時間を測る。 */
    const Clock::time_point started = Clock::now();
    const int failures = sendNumbers(200);             // [手順] - window_size の 64 より多い 200 件を送る。
    const CloseResult closed = closeSender();          // [手順] - すぐに送る局を閉じる。
    const int64_t elapsed_ms = elapsed_since(started); // [手順] - 送り始めてから閉じ終えるまでの時間を測る。

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系 回数=PARAM] - 200 件の送信をすべて受け付けたこと。

    // [確認_異常系 回数=PARAM] - 閉じる関数の戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);
    EXPECT_LE(kSilenceMinMs, elapsed_ms);  // [確認_正常系 回数=PARAM] - 約 1 秒の間、受信側を待つこと。
    EXPECT_GT(kSilenceOnceMs, elapsed_ms); // [確認_正常系 回数=PARAM] - 1 秒の待機を 2 回は行わないこと。
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryVanishedTest,
                         Values(kUnicast, kMulticast, kBroadcast, kBidir, kServer), route_name);

namespace
{

/** 閉じる期限を確かめる土台です。 */
class porterCloseDeliveryTimeoutTest : public porterCloseDeliveryFixture, public WithParamInterface<Route>
{
};

} // namespace

// close_timeout が 0 秒の場合、確かめていないデータがあれば、待たずに POTR_ERR_TIMEOUT を返すことの確認
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_P(porterCloseDeliveryTimeoutTest, zero_timeout_does_not_wait_for_unconfirmed_data)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    global.close_timeout = porter_test_time_setting_ms(0U); // [状態] - 閉じる期限を 0 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));
    sleep_ms(kReportedMs);             // [状態] - 受け取る局のすべての通知が、送る局へ届くまで待つ。
    set_filter(drop_from_receivers()); // [状態] - 受け取る局が送るパケットを、すべて失わせる。

    // [状態] - 1 件を送り、受け取る局のすべてに届くまで待つ。
    ASSERT_EQ(POTR_OK, sendNumber());                        // [状態確認] - 送信の戻り値が POTR_OK であること。
    ASSERT_TRUE(waitReceived(1, GetParam().receiver_count)); // [状態確認] - 受け取る局のすべてに届くこと。

    // Pre-Assert

    // Act
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(POTR_ERR_TIMEOUT, closed.ret); // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_GT(500, closed.elapsed_ms);       // [確認_正常系 回数=PARAM] - 閉じる関数が 500 ミリ秒より早く戻ること。
}

// close_timeout が 0 秒でも、1 件も送っていなければ POTR_OK を返すことの確認
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_P(porterCloseDeliveryTimeoutTest, zero_timeout_without_data_succeeds)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    global.close_timeout = porter_test_time_setting_ms(0U); // [状態] - 閉じる期限を 0 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.openAll 回数=PARAM]
    // [状態確認] - openAll() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openAll(GetParam()));

    // Pre-Assert

    // Act
    const CloseResult closed = closeSender(); // [手順] - 1 件も送らずに、送る局を閉じる。

    // Assert
    EXPECT_EQ(POTR_OK, closed.ret);    // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。
    EXPECT_GT(500, closed.elapsed_ms); // [確認_正常系 回数=PARAM] - 閉じる関数が 500 ミリ秒より早く戻ること。
}

// 送信の速さの制限で送り切れない場合、閉じる関数が期限で戻り、待っていた送信を取り消すことの確認
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_P(porterCloseDeliveryTimeoutTest, rate_limited_close_returns_at_deadline_and_cancels_waiting_send)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    global.close_timeout = porter_test_time_setting_ms(1000U); // [状態] - 閉じる期限を 1 秒とする。
    send_rate_limit = 80000U; // [状態] - 送信の速さを毎秒 80 kbit (メッセージで毎秒約 9 件) に制限する。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));
    ASSERT_EQ(0, sendNumbers(60)); // [状態確認] - 送り終えるまでに約 6 秒かかる 60 件の送信を、すべて受け付けること。
    int waiting_ret = POTR_ERR_UNKNOWN;

    // Pre-Assert

    // Act
    // [手順] - 別のスレッドから、待ち合わせを指定して 1 件を送り、待ち始めるまで 200 ミリ秒待つ。待っていることは、外から読めないため、状態では待てない。
    std::thread waiting([this, &waiting_ret] { waiting_ret = sendNumber(kMessageSize, POTR_SEND_BLOCKING); });
    sleep_ms(200);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。
    waiting.join();

    // Assert
    EXPECT_EQ(POTR_ERR_TIMEOUT, closed.ret); // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_LE(1000, closed.elapsed_ms);      // [確認_異常系 回数=PARAM] - 閉じる関数が、期限の 1 秒まで待つこと。

    // [確認_異常系 回数=PARAM] - 閉じる関数が、期限に 1 秒を加えた 2 秒以内に戻ること。
    EXPECT_GE(2000, closed.elapsed_ms);

    // [確認_異常系 回数=PARAM] - 待っていた送信の戻り値が POTR_ERR_CANCELED であること。
    EXPECT_EQ(POTR_ERR_CANCELED, waiting_ret);
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryTimeoutTest,
                         Values(kUnicast, kMulticast, kBroadcast, kBidir, kServer), route_name);
