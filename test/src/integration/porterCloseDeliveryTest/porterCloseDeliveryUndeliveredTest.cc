/**
 *******************************************************************************
 *  @file           porterCloseDeliveryUndeliveredTest.cc
 *  @brief          再送を行う UDP で、途中で起きた未達を閉じるまで覚えておくことを、実ソケットで確かめる結合テストです。
 *  @author         Tetsuo Honda
 *  @date           2026/12/31
 *  @version        1.0.0
 *
 *  受信側のプロセスの強制終了は、その局が送受信するパケットをすべて失わせてから閉じることで起こします。\n
 *  送信側からは、終了の通知がないまま、別のセッションで起動し直したように見えます。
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

/* 閉じるまでの未達だけが理由であることを表す、警告の一部です。 */
constexpr const char *kOnlyUndelivered = "(unconfirmed=0 undelivered=1 result=";

/** 受け取る局を 1 個だけ使う、通信種別です。 */
constexpr Route kSingleMulticast = {"multicast", POTR_TYPE_MULTICAST, 1};
constexpr Route kSingleBroadcast = {"broadcast", POTR_TYPE_BROADCAST, 1};
constexpr Route kSingleServer = {"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1};

constexpr int64_t kDeadlineMs = 300;
constexpr const char *kTimedUndelivered = "(unconfirmed=1 undelivered=1 result=";

enum class Scene
{
    kNormal,
    kTimeout,
    kPending,
    kBlock,
    kSilence,
    kGone
};

struct SceneParam
{
    std::string name;
    Route route;
    Scene scene;
    int _pad; /**< 8 [byte] アラインメント用の明示パディング。 */
};

void PrintTo(const SceneParam &, std::ostream *);
void PrintTo(const SceneParam &param, std::ostream *os)
{
    *os << param.name;
}

std::string scene_name(const TestParamInfo<SceneParam> &param_info)
{
    return param_info.param.name;
}

std::vector<SceneParam> scenes(std::initializer_list<Route> routes, Scene extra, const char *suffix)
{
    std::vector<SceneParam> cases;

    for (const auto &route : routes)
    {
        cases.push_back({route.name, route, Scene::kNormal, 0});
        cases.push_back({std::string(route.name) + suffix, route, extra, 0});
    }

    return cases;
}

/* 局 1 の送出上限と、送る局が確認した番号を、それぞれの保護下で読む。 */
struct Progress
{
    uint64_t limit = 0U;
    uint32_t confirmed = 0U;
    int notified = 0;
    uint32_t next = 0U;
    uint32_t first = 0U;
    int undelivered = 0;
    int active = 0; /* 片方向の受信報告が有効か */
};

class SingleReceiver : public porterCloseDeliveryFixture
{
  protected:
    Progress progress(const Route &route)
    {
        Progress state;
        potr_context *ctx = nullptr;
        if (potr_internal_handle_acquire(handles.values[kSender], &ctx) != POTR_OK)
        {
            return state;
        }

        if (is_from_server(route))
        {
            potr_peer_id current;

            {
                std::lock_guard<std::mutex> lock(s_mutex);
                current = s_logs[kSender].peer;
            }

            cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
            const auto *peer = potr_internal_peer_find_by_id(ctx, current);
            if (peer != nullptr)
            {
                state = {peer->flow_send_limit, peer->delivery.confirmed_seq, peer->delivery.is_notified,
                         peer->send_window.next_seq, peer->delivery.received_first};
            }

            cplat_local_lock_unlock(ctx->peers_mutex);
        }
        else
        {
            cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
            const uint32_t next = ctx->send_window.next_seq;
            cplat_local_lock_unlock(ctx->send_window_mutex);
            cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
            state = {cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE),
                     ctx->delivery.confirmed_seq, ctx->delivery.is_notified, next, ctx->delivery.received_first};
            if (!is_bidirectional(route.type))
            {
                for (const auto *entry = ctx->receivers; entry != nullptr; entry = entry->next)
                {
                    const auto &receiver = *entry;
                    if (receiver.active != 0 || receiver.delivery.is_notified != 0 || route.type == POTR_TYPE_UNICAST)
                    {
                        state.active = receiver.active;
                        state.limit = receiver.flow_send_limit;

                        if (route.type != POTR_TYPE_UNICAST)
                        {
                            state.confirmed = receiver.delivery.confirmed_seq;
                            state.notified = receiver.delivery.is_notified;
                        }

                        break;
                    }
                }
            }

            cplat_local_lock_unlock(ctx->callback_mutex);
        }

        state.undelivered = cplat_atomic_load_i32(&ctx->has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE);
        potr_internal_handle_release(ctx);

        return state;
    }

    bool confirmed(const Route &route)
    {
        const auto started = Clock::now();

        do
        {
            const Progress state = progress(route);
            if (state.notified != 0 && state.confirmed == state.next && state.next != 0U)
            {
                return true;
            }

            sleep_ms(1);
        } while (elapsed_since(started) < kSilenceMaxMs);

        return false;
    }

    /* 期限超過の場合だけ、復旧後の最後の 1 件を渡し、確認を返さない。 */
    bool sendLast(const Route &route, bool timed, bool waits_confirmation = true)
    {
        if (!timed)
        {
            return true;
        }

        if (waits_confirmation && !confirmed(route))
        {
            return false;
        }

        set_filter(drop_from_receivers());

        return sendNumber() == POTR_OK && waitReceived(1, 1);
    }

    // [サブ手順 名前=SingleReceiver.watchReason]
    std::shared_ptr<std::atomic<bool>> watchReason(const std::string &reason)
    {
        const auto seen = std::make_shared<std::atomic<bool>>(false);

        // [状態] - 指定の未達原因を含む警告が出たことを記録する。
        ON_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
            .WillByDefault(
                [seen, reason](cplat_tracer *tracer, cplat_trace_level level, const cplat_utc_time *at,
                               const char *text)
                {
                    if (text != nullptr && std::strstr(text, reason.c_str()) != nullptr)
                    {
                        seen->store(true);
                    }
                    return record_trace(tracer, level, at, text);
                });

        return seen;
    }
    // [サブ手順終了]

    /* 局 1 が送受信するパケットをすべて失わせてから、局 1 を閉じる。 */
    void killReceiver()
    {
        set_filter(drop_everything());

        /* データを送っていない局のため、戻り値は明示的に破棄する。 */
        (void)handles.close(1);
    }

    /* 双方向の種別で、送る局が、いまの相手の切断と、次の相手との接続の通知を受けるまで待つ。片方向の種別では待たない。 */
    static bool waitReconnected(const Route &route, int64_t receiver_connected)
    {
        if (!is_bidirectional(route.type))
        {
            return true;
        }

        return wait_for(
            [receiver_connected]
            {
                return s_logs[kSender].disconnected > 0 && s_logs[kSender].connected > 1 &&
                       s_logs[1].connected > receiver_connected;
            });
    }

    /* 双方向の種別で、送る局が切断の通知を受けるまで待つ。片方向の種別では待たない。 */
    static bool waitSenderDisconnected(const Route &route)
    {
        return !is_bidirectional(route.type) || wait_for([] { return s_logs[kSender].disconnected > 0; });
    }
};

class porterCloseDeliveryUndeliveredTest : public SingleReceiver, public WithParamInterface<Route>
{
};

class porterCloseDeliverySkipTest : public SingleReceiver, public WithParamInterface<SceneParam>
{
};

class porterCloseDeliveryInterruptionTest : public SingleReceiver, public WithParamInterface<SceneParam>
{
};

} // namespace

// 監視の期限より長く途切れた間のデータを飛ばして受け取り直すと、最後まで届いても未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliverySkipTest, skipped_data_is_remembered_until_close)
{
    // Arrange
    const auto &route = GetParam().route;
    const bool timed = GetParam().scene == Scene::kTimeout;

    // [サブ手順参照 名前=SingleReceiver.watchReason 回数=PARAM]
    const auto cause = watchReason(" reason=skipped ");

    if (timed)
    {
        global.close_timeout = porter_test_time_setting_ms(kDeadlineMs); // [状態] - 閉じる期限を 300 ミリ秒とする。
    }

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(100, kShortTimeoutMs); // [状態] - 監視の期限を 1 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(route));

    ASSERT_TRUE(confirmed(route)); // [状態確認] - 最初の 1 件を送る局が確認したこと。

    // Pre-Assert

    // Act
    set_filter(drop_to_receivers()); // [手順] - 局 1 へ届くパケットだけを、すべて失わせる。
    const uint32_t first_lost = next_number;
    const int failures = sendNumbers(5); // [手順] - 5 件を送り、局 1 が期限切れを通知するまで待つ。
    const bool expired = wait_for([] { return s_logs[1].disconnected > 0; });
    set_filter(nullptr); // [手順] - 通信を戻し、新しい番号が届くまで送る。
    const bool recovered = sendUntilReceived(1);

    // [手順] - 期限を過ぎる場合は、復旧分の到着を確認してから返信を止め、最後の 1 件を届ける。
    const bool last = sendLast(GetParam().route, timed);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_TRUE(last);          // [確認_正常系 回数=PARAM] - 期限を過ぎる場合も最後の送信が成功し、届くこと。
    EXPECT_TRUE(cause->load()); // [確認_異常系 回数=PARAM] - 途中を飛ばしたことが未達の原因として記録されること。
    EXPECT_EQ(0, failures);     // [確認_正常系 回数=PARAM] - 5 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(expired);       // [確認_異常系 回数=PARAM] - 局 1 が、期限切れによる切断を通知すること。
    EXPECT_TRUE(recovered);     // [確認_正常系 回数=PARAM] - 通信を戻した後のデータが届くこと。

    // [確認_異常系 回数=PARAM] - 途切れた間のデータが、通信を戻した後にも届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(first_lost)));

    // [確認_異常系 回数=PARAM] - 期限を過ぎた場合だけ POTR_ERR_TIMEOUT、それ以外は POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(timed ? POTR_ERR_TIMEOUT : POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 未達が残り、期限を過ぎた場合だけ未確認が 1 件あること。
    EXPECT_THAT(closed.trace, HasSubstr(timed ? kTimedUndelivered : kOnlyUndelivered));
}

// 送るのを止めてから監視の期限より長く途切れても、続きから受け取れば、未達にならないことの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryInterruptionTest, interruption_without_data_is_not_undelivered)
{
    // Arrange
    const auto &route = GetParam().route;
    const Scene scene = GetParam().scene;
    const bool pending = scene != Scene::kNormal;
    const bool silence = scene == Scene::kSilence;
    const bool block = scene == Scene::kBlock;
    const bool keep_peer = pending && is_from_server(route);

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    if (silence)
    {
        disableExclusion(); // [状態] - 監視期限を 10 秒のままにし、遅い相手を切断しない。
        global.window_size = 16U;
        receiver_global.window_size = 16U;
    }
    else
    {
        setHealth(100, kShortTimeoutMs); // [状態] - 監視期限を 1 秒とする。

        if (keep_peer)
        {
            global.udp_health_timeout = porter_test_time_setting_ms(10000U); // [状態] - 未確認の局を解放しない。
        }
    }

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(route));
    const bool observe_expiry = route.type == POTR_TYPE_UNICAST && scene == Scene::kPending;

    if (pending)
    {
        ASSERT_TRUE(confirmed(route)); // [状態確認] - 最初の 1 件の到着が確認済みであること。

        if (observe_expiry)
        {
            const auto started = Clock::now();
            while (progress(route).active == 0 && elapsed_since(started) < kSilenceMaxMs)
            {
                sleep_ms(1); // [状態] - 受信報告が届くまで待つ。
            }

            ASSERT_NE(0, progress(route).active); // [状態確認] - 送る局で受信報告が有効であること。
        }

        set_filter(drop_from_receivers()); // [状態] - 局 1 からの返信を止める。
    }

    const auto stopped = Clock::now();
    const uint64_t limit = silence ? progress(route).limit : 0U;
    ASSERT_EQ(0, sendNumbers(10));   // [状態確認] - 10 件の送信をすべて受け付けること。
    ASSERT_TRUE(waitReceived(1, 1)); // [状態確認] - 局 1 に、最後の番号が届くこと。

    if (!pending)
    {
        sleep_ms(kConfirmedMs); // [状態] - 送る局が、届いたことを確かめ終えるまで待つ。
    }
    else
    {
        ASSERT_EQ(1U, progress(route).confirmed); // [状態確認] - 届いた 10 件はまだ未確認であること。
    }

    // Pre-Assert

    // Act
    bool expired = true;
    bool resumed = true;
    bool reconnected = true;

    if (silence)
    {
        // [手順] - 通知済みの上限を超えて送り、返信を止めたまま最後の番号が届くまで待つ。

        const int failures = sendNumbers(32);
        const bool received = waitReceived(1, 1);
        const auto elapsed = elapsed_since(stopped);
        resumed = failures == 0 && received && (limit & POTR_FLOW_SEND_LIMIT_STATE_MASK) == POTR_FLOW_SEND_LIMIT_HELD &&
                  static_cast<uint32_t>(limit) < next_number && progress(route).limit == POTR_FLOW_SEND_LIMIT_NO_PEER &&
                  elapsed >= kShortTimeoutMs && elapsed < kSilenceMaxMs && disconnectedCount(1) == 0 &&
                  disconnectedCount(kSender) == 0;
    }
    else if (block)
    {
        // [手順] - 送信済みの分だけを未確認のまま残して閉塞し、局 1 が切断を通知したら解除する。
        const int blocked = potr_service_block(handles.values[kSender], POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
        expired = wait_for([] { return s_logs[1].disconnected > 0; });
        const int unblocked = potr_service_unblock(handles.values[kSender], POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
        resumed = blocked == POTR_OK && unblocked == POTR_OK;
    }
    else
    {
        // [手順] - 通信を止め、監視の期限が切れるまで待つ。片方向の未確認時は 1 秒経過後の PING も待つ。
        const auto ping = std::make_shared<bool>(false);
        set_filter(
            [ping, stopped](const Wire &wire)
            {
                if (wire.is_to_receiver != 0 && (wire.flags & POTR_FLAG_PING) != 0U &&
                    elapsed_since(stopped) >= kShortTimeoutMs)
                {
                    *ping = true;
                    s_changed.notify_all();
                }
                return false;
            });
        expired = wait_for([] { return s_logs[1].disconnected > 0; }) && (keep_peer || waitSenderDisconnected(route));

        if (observe_expiry)
        {
            // [手順] - 返信を止めたまま次の送信で報告の期限を判定させる。
            const bool elapsed = wait_for([ping] { return *ping; }, kSilenceMaxMs);
            set_filter(drop_from_receivers());
            expired =
                expired && elapsed && sendNumber() == POTR_OK && waitReceived(1, 1) && progress(route).active == 0;
        }
    }

    set_filter(nullptr); // [手順] - 通信を戻し、双方向の種別では、つながり直すまで待つ。

    if (!silence)
    {
        reconnected = keep_peer ? wait_for([] { return s_logs[1].connected > 1 && s_logs[kSender].disconnected == 0; })
                                : waitReconnected(route, 1);
    }

    const bool recovered = sendUntilReceived(1); // [手順] - 新しい番号が届くまで送る。

    // [手順] - 無応答の後は、送る局に復帰が伝わるまで待つ。1 秒より長く何も届いていない相手は、閉じるときに待たないため。
    const bool returned = !silence || confirmed(route);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_TRUE(returned); // [確認_正常系 回数=PARAM] - 無応答の後に、全件の到着を送る局が確認すること。
    EXPECT_TRUE(expired);  // [確認_異常系 回数=PARAM] - 監視期限切れと閉塞で局 1 が切断を通知すること。

    // [確認_正常系 回数=PARAM] - 閉塞と解除が成功し、無応答の場合は 1 秒以上 3 秒未満で上限を破棄して送信を再開すること。
    EXPECT_TRUE(resumed);
    EXPECT_TRUE(reconnected);       // [確認_正常系 回数=PARAM] - 双方向の種別で、つながり直すこと。
    EXPECT_TRUE(recovered);         // [確認_正常系 回数=PARAM] - 通信を戻した後のデータが届くこと。
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 途切れた前後の全件が、欠落も重複もなく届くこと。
    EXPECT_EQ(allReceived(1), receivedBy(1, 1));
}

namespace
{
std::vector<SceneParam> interruptions()
{
    auto cases =
        scenes({kUnicast, kSingleMulticast, kSingleBroadcast, kBidir, kSingleServer}, Scene::kPending, "_pending");
    cases.push_back({"unicast_block", kUnicast, Scene::kBlock, 0});

    for (const auto &route : {kUnicast, kBidir, kSingleServer})
    {
        cases.push_back({std::string(route.name) + "_silence", route, Scene::kSilence, 0});
    }

    return cases;
}
} // namespace
INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryInterruptionTest, ValuesIn(interruptions()), scene_name);

// 受信側が受け取れない大きさのメッセージは未達になり、続くメッセージは受け取れることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryUndeliveredTest, message_too_large_for_receiver_is_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    receiver_global.max_message_size = 2000U; // [状態] - 局 1 が受け取るメッセージの大きさの上限を 2,000 バイトとする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    const uint32_t large_number = next_number;
    const int large_ret = sendNumber(kFragmentedSize); // [手順] - 3,000 バイトのメッセージを 1 件送る。
    const int failures = sendNumbers(10);              // [手順] - 1,000 バイトのメッセージを 10 件送る。
    const bool received = waitReceived(1, 1);          // [手順] - 最後の番号が届くまで待つ。
    const int64_t disconnected = disconnectedCount(1); /* 送る局が閉じた後は切断になるため、閉じる前に数える。 */
    const CloseResult closed = closeSender();          // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(POTR_OK, large_ret); // [確認_正常系 回数=PARAM] - 大きいメッセージの送信の戻り値が POTR_OK であること。
    EXPECT_EQ(0, failures);        // [確認_正常系 回数=PARAM] - 10 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);         // [確認_正常系 回数=PARAM] - 局 1 に、最後の番号が届くこと。

    // [確認_異常系 回数=PARAM] - 大きいメッセージが、局 1 に届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(large_number)));

    // [確認_正常系 回数=PARAM] - 大きいメッセージのほかの 11 件が届くこと。
    EXPECT_EQ(static_cast<size_t>(next_number) - 1U, receivedBy(1, 1)[0].size());
    EXPECT_EQ(0, disconnected); // [確認_正常系 回数=PARAM] - 送る局を閉じる前に、局 1 が切断を通知していないこと。

    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 閉じるまでの未達だけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(kOnlyUndelivered));
}

// 展開できないメッセージは未達になり、続くメッセージは受け取れることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryUndeliveredTest, message_failed_to_decompress_is_undelivered)
{
    // Arrange
    int64_t broken_count = 0;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // [状態] - 圧縮したメッセージの、元の大きさに続くデータの先頭を、局 1 が読む前に、展開できない値へ書き換える。
    set_filter(
        [&broken_count](const Wire &wire)
        {
            if (wire.is_to_receiver != 0 && (wire.element_flags & POTR_FLAG_COMPRESSED) != 0U)
            {
                /* ペイロード エレメントのヘッダーと、8 バイトの元の大きさの後が、圧縮したデータである。0xFF は、種類が不正なブロックを表す。 */
                wire.payload[POTR_PAYLOAD_ELEM_HDR_SIZE + 8U] = 0xFFU;
                broken_count++;
            }

            return true;
        });

    // Pre-Assert

    // Act
    const uint32_t broken_number = next_number;
    const int broken_ret = sendNumber(kFragmentedSize, POTR_SEND_COMPRESS); // [手順] - 圧縮を指定して 1 件送る。
    const int failures = sendNumbers(10);              // [手順] - 圧縮しないメッセージを 10 件送る。
    const bool received = waitReceived(1, 1);          // [手順] - 最後の番号が届くまで待つ。
    const int64_t disconnected = disconnectedCount(1); /* 送る局が閉じた後は切断になるため、閉じる前に数える。 */
    const CloseResult closed = closeSender();          // [手順] - 送る局を閉じる。
    set_filter(nullptr);                               // [手順] - 書き換えるのをやめる。

    // Assert
    EXPECT_EQ(POTR_OK, broken_ret); // [確認_正常系 回数=PARAM] - 圧縮を指定した送信の戻り値が POTR_OK であること。
    EXPECT_LT(0, broken_count);     // [確認_異常系 回数=PARAM] - 圧縮したデータを書き換えたこと。
    EXPECT_EQ(0, failures);         // [確認_正常系 回数=PARAM] - 10 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);          // [確認_正常系 回数=PARAM] - 局 1 に、最後の番号が届くこと。

    // [確認_異常系 回数=PARAM] - 展開できないメッセージが、局 1 に届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(broken_number)));

    // [確認_正常系 回数=PARAM] - 展開できないメッセージのほかの 11 件が届くこと。
    EXPECT_EQ(static_cast<size_t>(next_number) - 1U, receivedBy(1, 1)[0].size());
    EXPECT_EQ(0, disconnected); // [確認_正常系 回数=PARAM] - 送る局を閉じる前に、局 1 が切断を通知していないこと。

    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 閉じるまでの未達だけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(kOnlyUndelivered));
}

// 分割したメッセージの途中で監視の期限が切れると、続きから受け取り直しても、そのメッセージは未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryUndeliveredTest, fragmented_message_across_expiration_is_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(100, kShortTimeoutMs); // [状態] - 監視の期限を 1 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_continuation_held = 1; // [状態] - 送る局が、メッセージの続きを載せた DATA を渡すのを止める。
    }

    // [状態] - メッセージの続きが届くまで、局 1 へ届くパケットのうち、DATA だけを渡す。続きが届いた後は、すべて渡す。
    int64_t is_resumed = 0;
    set_filter(
        [&is_resumed](const Wire &wire)
        {
            if (wire.is_to_receiver != 0 && (wire.element_flags & POTR_FLAG_CONTINUATION) != 0U)
            {
                is_resumed = 1;
            }

            return wire.is_to_receiver == 0 || (wire.flags & POTR_FLAG_DATA) != 0U || is_resumed != 0;
        });

    // Pre-Assert

    // Act
    const uint32_t split_number = next_number;
    const int split_ret = sendNumber(kFragmentedSize); // [手順] - 3 個の DATA に分かれるメッセージを 1 件送る。
    const bool expired =
        wait_for([] { return s_logs[1].disconnected > 0; }); // [手順] - 局 1 が期限切れを通知するまで待つ。

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_continuation_held = 0; // [手順] - 続きを載せた DATA を渡す。
        s_changed.notify_all();
    }

    const bool recovered = sendUntilReceived(1); // [手順] - 新しい番号が届くまで送る。
    const CloseResult closed = closeSender();    // [手順] - 送る局を閉じる。
    set_filter(nullptr);

    // Assert
    EXPECT_EQ(POTR_OK, split_ret); // [確認_正常系 回数=PARAM] - 分割するメッセージの送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(expired);          // [確認_異常系 回数=PARAM] - 局 1 が、期限切れによる切断を通知すること。
    EXPECT_TRUE(recovered);        // [確認_正常系 回数=PARAM] - 続くデータが届くこと。

    // [確認_異常系 回数=PARAM] - 分割したメッセージが、局 1 に届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(split_number)));

    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryUndeliveredTest,
                         Values(kUnicast, kSingleMulticast, kSingleBroadcast, kBidir, kSingleServer), route_name);

namespace
{

/** 1 対 1 の種別で、受信側の強制終了と起動し直しを確かめる土台です。 */
class porterCloseDeliveryRestartTest : public SingleReceiver, public WithParamInterface<SceneParam>
{
};

class porterCloseDeliveryGoneTest : public SingleReceiver, public WithParamInterface<SceneParam>
{
};

} // namespace

// 送信中に受信側が異常終了して起動し直すと、最後まで届いても未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryRestartTest, receiver_restarted_while_sending_is_undelivered)
{
    // Arrange
    const auto &route = GetParam().route;
    const bool timed = GetParam().scene == Scene::kTimeout;

    // [サブ手順参照 名前=SingleReceiver.watchReason 回数=PARAM]
    const auto cause = watchReason(" reason=peer_gone ");

    if (timed)
    {
        global.close_timeout = porter_test_time_setting_ms(kDeadlineMs); // [状態] - 閉じる期限を 300 ミリ秒とする。
    }

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(100, kShortTimeoutMs); // [状態] - 監視の期限を 1 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(route));

    ASSERT_TRUE(confirmed(route)); // [状態確認] - 最初の 1 件を送る局が確認したこと。

    // Pre-Assert

    // Act
    set_filter(drop_everything()); // [手順] - 局 1 が送受信するパケットをすべて失わせ、5 件を送る。
    const int failures = sendNumbers(5);
    const bool sent = wait_for([] { return s_logs[1].newest == 5; }); // [手順] - 旧局への送出を待つ。
    killReceiver();                                                   // [手順] - 局 1 を強制終了し、起動し直す。
    set_filter(nullptr);

    // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation 回数=PARAM]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(route, 1));
    const bool reconnected = waitReconnected(route, 1); // [手順] - 双方向の種別では、つながり直すまで待つ。
    const bool recovered = sendUntilReceived(1);        // [手順] - 新しい番号が届くまで送る。

    // [手順] - 期限を過ぎる場合は、復旧分の到着を確認してから返信を止め、最後の 1 件を届ける。
    const bool last = sendLast(GetParam().route, timed);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_TRUE(sent); // [確認_正常系 回数=PARAM] - 旧局宛てに 5 件目まで送出したこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(1U))); // [確認_異常系 回数=PARAM] - 失った先頭が届かないこと。
    EXPECT_TRUE(last);          // [確認_正常系 回数=PARAM] - 期限を過ぎる場合も最後の送信が成功し、届くこと。
    EXPECT_TRUE(cause->load()); // [確認_異常系 回数=PARAM] - 相手の消失による未達が記録されること。
    EXPECT_EQ(0, failures);     // [確認_正常系 回数=PARAM] - 5 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(reconnected);   // [確認_正常系 回数=PARAM] - 双方向の種別で、つながり直すこと。
    EXPECT_TRUE(recovered);     // [確認_正常系 回数=PARAM] - 起動し直した後のデータが届くこと。

    // [確認_異常系 回数=PARAM] - 期限を過ぎた場合だけ POTR_ERR_TIMEOUT、それ以外は POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(timed ? POTR_ERR_TIMEOUT : POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 未達が残り、期限を過ぎた場合だけ未確認が 1 件あること。
    EXPECT_THAT(closed.trace, HasSubstr(timed ? kTimedUndelivered : kOnlyUndelivered));
}

// 送るのを止めて 1 秒待った後に受信側が異常終了して起動し直しても、続きから全件が届き、未達にならないことの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryGoneTest, receiver_restarted_after_confirmation_is_not_undelivered)
{
    // Arrange
    const auto &route = GetParam().route;
    const bool restart = GetParam().scene != Scene::kGone;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(100, kShortTimeoutMs); // [状態] - 監視の期限を 1 秒とする。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(route));
    ASSERT_EQ(0, sendNumbers(10)); // [状態確認] - 10 件の送信をすべて受け付けること。
    const auto stopped_at = Clock::now();
    ASSERT_TRUE(waitReceived(1, 1)); // [状態確認] - 局 1 に、最後の番号が届くこと。

    // Pre-Assert

    // Act
    // [手順] - 送信を止めてから再起動時は 1.2 秒、それ以外は 1 秒待ち、局 1 を強制終了する。
    if (restart)
    {
        sleep_ms(kConfirmedMs);
    }
    else
    {
        std::this_thread::sleep_until(stopped_at + std::chrono::milliseconds(kShortTimeoutMs));
    }

    killReceiver();
    bool reconnected = true;
    int failures = 0;
    bool received = true;

    if (restart)
    {
        set_filter(nullptr);

        // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation 回数=PARAM]
        // [状態確認] - openStation() で致命的な失敗が発生しないこと。
        ASSERT_NO_FATAL_FAILURE(openStation(route, 1));
        reconnected = waitReconnected(route, 1); // [手順] - 双方向の種別では、つながり直すまで待つ。
        failures = sendNumbers(10);              // [手順] - 続く 10 件を送り、最後の番号が届くまで待つ。
        received = waitReceived(1, 1);
    }

    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_TRUE(reconnected);       // [確認_正常系 回数=PARAM] - 双方向の種別で、つながり直すこと。
    EXPECT_EQ(0, failures);         // [確認_正常系 回数=PARAM] - 続く 10 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);          // [確認_正常系 回数=PARAM] - 最後の番号が届くこと。
    EXPECT_EQ(POTR_OK, closed.ret); // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 起動し直した前後の全件が、欠落も重複もなく届くこと。(起動し直した直後のデータが失われないことの確認)
    EXPECT_EQ(allReceived(1), receivedBy(1, 1));
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliverySkipTest,
                         ValuesIn(scenes({kUnicast, kSingleMulticast, kSingleBroadcast, kBidir, kSingleServer},
                                         Scene::kTimeout, "_timed_out")),
                         scene_name);
INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryRestartTest,
                         ValuesIn(scenes({kUnicast, kBidir, kSingleServer}, Scene::kTimeout, "_timed_out")),
                         scene_name);
INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryGoneTest,
                         ValuesIn(scenes({kUnicast, kBidir, kSingleServer}, Scene::kGone, "_without_restart")),
                         scene_name);

// unicast で、分割したメッセージの先頭だけを受け取った相手が終了し、次の相手が続きの番号から受け取り始めると、未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_F(porterCloseDeliveryFixture, message_split_between_two_receivers_is_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp]
    global.window_size = 2U;

    // [状態] - window_size を 2 とする。(DATA を 1 個受け取るたびに範囲を知らせるため)
    receiver_global.window_size = 2U;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(kUnicast));

    const uint32_t split_number = next_number;
    int64_t head_seq = -1;
    int64_t is_head_notified = 0;
    int64_t is_resumed = 0;

    // [状態] - メッセージの続きが届くまで、局 1 へ届くパケットのうち、DATA だけを渡す。局 1 が先頭を受け取ったと知らせたかを記録する。
    set_filter(
        [&](const Wire &wire)
        {
            if (wire.is_to_receiver == 0)
            {
                if ((wire.flags & POTR_FLAG_FLOW_CONTROL) != 0U && head_seq >= 0 &&
                    wire.seq == static_cast<uint32_t>(head_seq) + 1U)
                {
                    is_head_notified = 1;
                    s_changed.notify_all();
                }

                return true;
            }

            if (wire.number == static_cast<int64_t>(split_number))
            {
                head_seq = static_cast<int64_t>(wire.seq);
            }

            if ((wire.element_flags & POTR_FLAG_CONTINUATION) != 0U)
            {
                is_resumed = 1;
            }

            return (wire.flags & POTR_FLAG_DATA) != 0U || is_resumed != 0;
        });

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_continuation_held = 1; // [状態] - 送る局が、メッセージの続きを載せた DATA を渡すのを止める。
    }

    // Pre-Assert

    // Act
    const int split_ret = sendNumber(kFragmentedSize); // [手順] - 3 個の DATA に分かれるメッセージを 1 件送る。
    const bool notified = wait_for([&] { return is_head_notified != 0; });
    sleep_ms(kReportedMs); // [手順] - 局 1 が先頭を受け取ったことを、送る局が確かめるまで待つ。

    // [手順] - 局 1 を閉じ、別のセッションで開き直す。データを送っていないため、戻り値は明示的に破棄する。
    (void)handles.close(1);

    // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(kUnicast, 1));

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_is_continuation_held = 0; // [手順] - 続きを載せた DATA を渡す。
        s_changed.notify_all();
    }

    const bool recovered = sendUntilReceived(1); // [手順] - 新しい番号が届くまで送る。
    const CloseResult closed = closeSender();    // [手順] - 送る局を閉じる。
    set_filter(nullptr);

    // Assert
    EXPECT_EQ(POTR_OK, split_ret); // [確認_正常系] - 分割するメッセージの送信の戻り値が POTR_OK であること。
    EXPECT_TRUE(notified);         // [確認_正常系] - 最初の局 1 が、先頭の断片まで受け取ったと知らせること。
    EXPECT_NE(0, is_resumed);      // [確認_正常系] - 開き直した局 1 へ、続きの断片が届くこと。
    EXPECT_TRUE(recovered);        // [確認_正常系] - 続くデータが届くこと。

    // [確認_異常系] - 分割したメッセージが、どちらの局 1 にも届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(split_number)));
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret); // [確認_異常系] - 戻り値が POTR_ERR_DISCONNECTED であること。

    // [確認_異常系] - 閉じるまでの未達だけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(kOnlyUndelivered));
}

namespace
{

/** 控えがなくなるまで相手からの通信を止める場面の条件です。 */
struct RejectParam
{
    const char *name;
    Route route;
    int64_t is_timed_out; /* 閉じるときに、期限を過ぎさせるか */
};

void PrintTo(const RejectParam &, std::ostream *);
void PrintTo(const RejectParam &param, std::ostream *os)
{
    *os << param.name;
}

class porterCloseDeliveryRejectTest : public SingleReceiver, public WithParamInterface<RejectParam>
{
};

} // namespace

// 相手からの通信が 1 秒より長く止まり、失われた DATA を再送できなくなると、最後まで届いても未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_P(porterCloseDeliveryRejectTest, data_that_cannot_be_resent_is_undelivered)
{
    // Arrange
    const bool is_timed_out = GetParam().is_timed_out != 0;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=SingleReceiver.watchReason 回数=PARAM]
    const auto missing = watchReason("NACK seq=1 not in window -> REJECT");
    disableExclusion(); // [状態] - 遅い相手を切断しない設定にする。

    // [状態] - 両端の window_size を 16 とする。
    global.window_size = 16U;
    receiver_global.window_size = 16U;

    if (is_timed_out)
    {
        global.close_timeout = porter_test_time_setting_ms(300U); // [状態] - 閉じる期限を 300 ミリ秒とする。
    }

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam().route));
    const uint32_t lost_number = next_number;

    ASSERT_TRUE(confirmed(GetParam().route)); // [状態確認] - 初回の到着確認が済んでいること。
    bool allow_request = false;
    bool requested = false;
    bool rejected = false;
    int64_t lost_seq = -1;
    std::array<uint8_t, POTR_IDENTITY_SIZE> identity{};

    // [状態] - 最初の欠落番号を控え、控えがなくなってから再送の要求だけを通す。
    set_filter(
        [&](const Wire &wire)
        {
            if (wire.is_to_receiver != 0 && wire.number == static_cast<int64_t>(lost_number))
            {
                lost_seq = wire.seq;
                return false;
            }
            if (wire.size >= POTR_PACKET_HEADER_SIZE && allow_request)
            {
                potr_packet header = {};
                std::memcpy(&header, wire.data, POTR_PACKET_HEADER_SIZE);
                if (cplat_ntoh32(header.ack_num) == lost_seq)
                {
                    if (wire.is_to_receiver == 0 && (wire.flags & POTR_FLAG_NACK) != 0U)
                    {
                        std::memcpy(identity.data() + POTR_IDENTITY_UTC_SEC_OFF, &header.session_tv_sec,
                                    sizeof(header.session_tv_sec));
                        std::memcpy(identity.data() + POTR_IDENTITY_UTC_NSEC_OFF, &header.session_tv_nsec,
                                    sizeof(header.session_tv_nsec));
                        std::memcpy(identity.data() + POTR_IDENTITY_ID_OFF, &header.session_id,
                                    sizeof(header.session_id));
                        requested = true;
                        return true;
                    }
                    if (wire.is_to_receiver != 0 && (wire.flags & POTR_FLAG_REJECT) != 0U && requested &&
                        wire.payload_size == identity.size() &&
                        std::equal(identity.begin(), identity.end(), wire.payload))
                    {
                        rejected = true;
                        s_changed.notify_all();
                    }
                }
            }
            return wire.is_to_receiver != 0;
        });

    // Pre-Assert

    // Act
    // [手順] - window_size より多い 100 件を送り、最後の番号を渡し終えるまで待つ。
    const int failures = sendNumbers(100);
    const int64_t newest = static_cast<int64_t>(next_number) - 1;
    const bool sent = wait_for([newest] { return s_logs[1].newest == newest; });

    {
        std::lock_guard<std::mutex> lock(s_mutex);
        allow_request = true; // [手順] - 失った番号の再送を求め、同じ局と番号への拒否を待つ。
    }

    const bool refused = wait_for([&] { return rejected; }, kSilenceMaxMs);
    const bool marked = progress(GetParam().route).undelivered != 0;
    set_filter(nullptr); // [手順] - 通信を戻し、新しい番号が届くまで送る。
    const bool recovered = sendUntilReceived(1);
    const bool acknowledged = !is_timed_out || confirmed(GetParam().route);
    int late_ret = POTR_OK;
    bool arrived = true;

    if (is_timed_out)
    {
        set_filter(drop_from_receivers()); // [手順] - 期限を過ぎさせる場合は、局 1 からの通信を再び止めて、1 件を送る。
        late_ret = sendNumber();
        arrived = waitReceived(1, 1); // [手順] - 最後の番号の到着を待つ。
    }

    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_TRUE(acknowledged && arrived); // [確認_正常系 回数=PARAM] - 確認後の追加分も届くこと。

    // [確認_異常系 回数=PARAM] - 控えがない番号 1 を求めた局に、その番号の REJECT が返ること。
    EXPECT_TRUE(refused && marked && lost_seq == 1 && missing->load());
    EXPECT_EQ(0, failures);       // [確認_正常系 回数=PARAM] - 100 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(sent);            // [確認_正常系 回数=PARAM] - 何も届かない間に、最後の番号まで渡したこと。
    EXPECT_TRUE(recovered);       // [確認_正常系 回数=PARAM] - 通信を戻した後のデータが届くこと。
    EXPECT_EQ(POTR_OK, late_ret); // [確認_正常系 回数=PARAM] - 最後の送信の戻り値が POTR_OK であること。

    // [確認_異常系 回数=PARAM] - 失わせた DATA のメッセージが、局 1 に届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(lost_number)));

    // [確認_異常系 回数=PARAM] - 戻り値が、期限を過ぎれば POTR_ERR_TIMEOUT、過ぎなければ POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(is_timed_out ? POTR_ERR_TIMEOUT : POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 警告に、閉じるまでの未達が出ること。期限を過ぎない場合は、それだけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(is_timed_out ? kTimedUndelivered : kOnlyUndelivered));
}

INSTANTIATE_TEST_SUITE_P(
    Routes, porterCloseDeliveryRejectTest,
    Values(RejectParam{"multicast", kSingleMulticast, 0}, RejectParam{"broadcast", kSingleBroadcast, 0},
           RejectParam{"multicast_timed_out", kSingleMulticast, 1},
           RejectParam{"broadcast_timed_out", kSingleBroadcast, 1}, RejectParam{"unicast", kUnicast, 0},
           RejectParam{"unicast_bidir", kBidir, 0}, RejectParam{"unicast_bidir_n1", kSingleServer, 0},
           RejectParam{"unicast_timed_out", kUnicast, 1}, RejectParam{"unicast_bidir_timed_out", kBidir, 1},
           RejectParam{"unicast_bidir_n1_timed_out", kSingleServer, 1}),
    [](const TestParamInfo<RejectParam> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** 分割したメッセージの送信を、途中で失敗させる場合の、待ち合わせの有無です。 */
struct AbortParam
{
    const char *name;
    int flags;
    int expected_close_ret;
    Route route;
};

void PrintTo(const AbortParam &, std::ostream *);
void PrintTo(const AbortParam &param, std::ostream *os)
{
    *os << param.name;
}

class porterCloseDeliveryAbortTest : public SingleReceiver, public WithParamInterface<AbortParam>
{
};

} // namespace

// 分割したメッセージの送信を閉塞で途中でやめると、待ち合わせありでは未達にならず、待ち合わせなしでは未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryAbortTest, partially_sent_message_is_undelivered_only_without_waiting)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [サブ手順参照 名前=SingleReceiver.watchReason 回数=PARAM]
    const auto dropped = watchReason(" reason=dropped ");
    const bool timed = GetParam().expected_close_ret == POTR_ERR_TIMEOUT;
    if (timed)
    {
        global.close_timeout = porter_test_time_setting_ms(kDeadlineMs); // [状態] - 閉じる期限を 300 ミリ秒とする。
    }

    // [状態] - 両端の window_size を 16 とする。
    global.window_size = 16U;
    receiver_global.window_size = 16U;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam().route));

    if (!timed && GetParam().route.type == POTR_TYPE_UNICAST)
    {
        sleep_ms(kReportedMs); // [状態] - 受け取る局のすべての通知が、送る局へ届くまで待つ。
    }

    ASSERT_TRUE(confirmed(GetParam().route)); // [状態確認] - 初回の到着が確認済みであること。

    // [状態] - 局 1 が送るパケットをすべて失わせ、送ってよい範囲が進まないようにする。
    set_filter(drop_from_receivers());
    int split_ret = POTR_ERR_UNKNOWN;

    // Pre-Assert

    // Act
    const uint32_t split_number = next_number;

    // [手順] - 別のスレッドから、約 30 個の DATA に分かれる 40,000 バイトのメッセージを送る。
    std::thread sending([this, &split_ret] { split_ret = sendNumber(40000U, GetParam().flags); });
    const bool started = wait_for([] { return s_logs[1].packets > 5; }); // [手順] - 6 個目の DATA が届くまで待つ。
    const int block_ret = potr_service_block(handles.values[kSender], POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);

    // [手順] - 送る局を閉塞し、送信が戻ってから解除する。
    sending.join();
    next_number = split_number + 1U; /* 失敗した送信の番号も使い終えたものとし、続くメッセージと見分ける。 */
    const int unblock_ret = potr_service_unblock(handles.values[kSender], POTR_BLOCK_ALL_PEERS, POTR_BLOCK_ALL_PATHS);
    set_filter(nullptr); // [手順] - 通信を戻し、新しい番号が届くまで送る。
    const bool recovered = sendUntilReceived(1);

    /* 破棄は送る局が自分で記録するため、確認を待たない。共有の宛先へは、送信が止まると、閉じるまで問い合わせない。 */
    // [手順] - 期限を過ぎる場合は、返信を止め、最後の 1 件を届ける。
    const bool last = sendLast(GetParam().route, timed, false);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    auto expected = numbersFrom(0U);
    expected.erase(expected.begin() + split_number);

    // Assert
    EXPECT_TRUE(last);                        // [確認_正常系 回数=PARAM] - 追加送信が成功し、最後の番号が届くこと。
    EXPECT_EQ(expected, receivedBy(1, 1)[0]); // [確認_正常系 回数=PARAM] - 破棄した番号以外の全件が届くこと。

    // [確認_異常系 回数=PARAM] - 待ち合わせなしの場合は未達が残り、期限を過ぎた場合だけ未確認分が残ること。
    EXPECT_TRUE(GetParam().flags != 0 ||
                closed.trace.find(timed ? kTimedUndelivered : kOnlyUndelivered) != std::string::npos);

    // [確認_異常系 回数=PARAM] - 待ち合わせなしの場合だけ、送信側で破棄したことが未達の理由に挙がること。
    EXPECT_EQ(GetParam().flags == 0, dropped->load());
    EXPECT_TRUE(started);            // [確認_正常系 回数=PARAM] - 分割したメッセージの一部が渡されたこと。
    EXPECT_EQ(POTR_OK, block_ret);   // [確認_正常系 回数=PARAM] - 閉塞の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, unblock_ret); // [確認_正常系 回数=PARAM] - 解除の戻り値が POTR_OK であること。

    // [確認_正常系 回数=PARAM] - 待ち合わせありの送信だけが、失敗を返すこと。
    EXPECT_EQ(GetParam().flags == 0, split_ret == POTR_OK);
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - 解除した後のデータが届くこと。

    // [確認_異常系 回数=PARAM] - 途中でやめたメッセージが、局 1 に届いていないこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(split_number)));

    // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が GetParam().expected_close_ret であること。
    EXPECT_EQ(GetParam().expected_close_ret, closed.ret);
}

INSTANTIATE_TEST_SUITE_P(Waiting, porterCloseDeliveryAbortTest,
                         Values(AbortParam{"waiting", POTR_SEND_BLOCKING, POTR_OK, kUnicast},
                                AbortParam{"not_waiting", 0, POTR_ERR_DISCONNECTED, kUnicast},
                                AbortParam{"not_waiting_timed_out", 0, POTR_ERR_TIMEOUT, kUnicast},
                                AbortParam{"multicast", 0, POTR_ERR_DISCONNECTED, kSingleMulticast},
                                AbortParam{"broadcast", 0, POTR_ERR_DISCONNECTED, kSingleBroadcast},
                                AbortParam{"multicast_timed_out", 0, POTR_ERR_TIMEOUT, kSingleMulticast},
                                AbortParam{"broadcast_timed_out", 0, POTR_ERR_TIMEOUT, kSingleBroadcast}),
                         [](const TestParamInfo<AbortParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

class porterCloseDeliverySealTest : public SingleReceiver, public WithParamInterface<SceneParam>
{
};
} // namespace

// 閉塞できない双方向の種別で、受付後に封緘できずに破棄した 1 件が未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliverySealTest, accepted_message_dropped_before_transmission)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    const bool timed = GetParam().scene == Scene::kTimeout;
    uses_certificate = 1; // [状態] - 証明書方式を使う。

    if (timed)
    {
        global.close_timeout = porter_test_time_setting_ms(kDeadlineMs); // [状態] - 閉じる期限を 300 ミリ秒とする。
    }

    // [サブ手順参照 名前=SingleReceiver.watchReason 回数=PARAM]
    const auto dropped = watchReason(" reason=dropped ");
    const auto failed = std::make_shared<std::atomic<int>>(0);

    // [状態] - メッセージ番号 1 の DATA だけ、暗号化を失敗させて送出前に破棄させる。
    ON_CALL(mock_cplat, cplat_crypto_encrypt(_, _, _, _, _, _, _, _))
        .WillByDefault(
            [failed](uint8_t *out, size_t *dst_size, const uint8_t *input, size_t src_size, const uint8_t *key,
                     const uint8_t *nonce, const uint8_t *aad, size_t aad_size) -> int
            {
                uint32_t seq = 0U;
                if (aad_size == POTR_PACKET_HEADER_SIZE && (packet_flags(aad, aad_size, &seq) & POTR_FLAG_DATA) != 0U &&
                    src_size == kMessageSize + POTR_PAYLOAD_ELEM_HDR_SIZE)
                {
                    uint32_t number = 0U;
                    std::memcpy(&number, input + POTR_PAYLOAD_ELEM_HDR_SIZE, sizeof(number));
                    if (number == 1U)
                    {
                        failed->fetch_add(1);
                        return CPLAT_ERR_INVALID_ARGUMENT;
                    }
                }
                return delegate_real_cplat_crypto_encrypt(out, dst_size, input, src_size, key, nonce, aad, aad_size);
            });

    // [サブ手順参照 名前=porterCloseDeliveryFixture.openAll 回数=PARAM]
    // [状態確認] - openAll() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openAll(GetParam().route));
    ASSERT_TRUE(wait_for([] { return s_logs[1].connected == 1; })); // [状態確認] - 局 1 が接続を通知すること。
    ASSERT_EQ(POTR_OK, sendNumber());                               // [状態確認] - 最初の送信が成功すること。
    ASSERT_TRUE(waitReceived(1, 1));                                // [状態確認] - 局 1 に番号 0 が届くこと。

    // Pre-Assert

    // Act
    const int accepted = sendNumber(); // [手順] - 待ち合わせなしで番号 1 を送る。
    const auto start = Clock::now();
    while (!dropped->load() && elapsed_since(start) < kSilenceMaxMs)
    {
        sleep_ms(1); // [手順] - 送信側の破棄の記録を待つ。
    }

    const bool recovered = sendNumber() == POTR_OK && waitReceived(1, 1); // [手順] - 番号 2 を届ける。

    // [手順] - 期限を過ぎる場合は、復旧分の到着を確認してから返信を止め、最後の 1 件を届ける。
    const bool last = sendLast(GetParam().route, timed);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。
    auto expected = numbersFrom(0U);
    if (expected.size() > 1U)
    {
        expected.erase(expected.begin() + 1);
    }

    // Assert
    EXPECT_EQ(POTR_OK, accepted);             // [確認_正常系 回数=PARAM] - 番号 1 の送信を受け付けること。
    EXPECT_EQ(1, failed->load());             // [確認_異常系 回数=PARAM] - 番号 1 の暗号化だけが 1 回失敗すること。
    EXPECT_TRUE(dropped->load());             // [確認_異常系 回数=PARAM] - 送信側で破棄が記録されること。
    EXPECT_TRUE(recovered && last);           // [確認_正常系 回数=PARAM] - 後続の送信が成功し、最後まで届くこと。
    EXPECT_EQ(expected, receivedBy(1, 1)[0]); // [確認_正常系 回数=PARAM] - 番号 1 以外の全件が届くこと。

    // [確認_異常系 回数=PARAM] - 未達が記録され、期限を過ぎた場合だけ未確認分が残ること。
    EXPECT_THAT(closed.trace, HasSubstr(timed ? kTimedUndelivered : kOnlyUndelivered));

    // [確認_異常系 回数=PARAM] - 期限を過ぎた場合は POTR_ERR_TIMEOUT、ほかは POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(timed ? POTR_ERR_TIMEOUT : POTR_ERR_DISCONNECTED, closed.ret);
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliverySealTest,
                         ValuesIn(scenes({kBidir, kSingleServer}, Scene::kTimeout, "_timed_out")), scene_name);

namespace
{
/** 種別ごとに違う場面を確かめる土台です。 */
class porterCloseDeliverySceneTest : public porterCloseDeliveryFixture
{
};

/** 双方向の種別で確かめる土台です。 */
class porterCloseDeliveryFinTest : public porterCloseDeliveryFixture, public WithParamInterface<Route>
{
};

/** 1 対多の種別で確かめる土台です。 */
class porterCloseDeliveryFirstNoticeTest : public porterCloseDeliveryFixture, public WithParamInterface<Route>
{
};

} // namespace

// unicast で受信側を開く前に送ったデータは、その後に最後まで届いても未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_F(porterCloseDeliverySceneTest, data_sent_before_receiver_starts_is_undelivered)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp]
    // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(kUnicast, kSender));

    // Pre-Assert

    // Act
    const int failures = sendNumbers(3); // [手順] - 局 1 を開く前に、3 件を送る。
    sleep_ms(kReportedMs);               // [手順] - 送信スレッドが 3 件を渡し終えるまで待つ。

    // [手順] - 局 1 を開く。
    // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation]
    // [状態確認] - openStation() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(openStation(kUnicast, 1));
    const bool recovered = sendUntilReceived(1); // [手順] - 新しい番号が届くまで送る。
    const CloseResult closed = closeSender();    // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures);                              // [確認_正常系] - 3 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(recovered);                              // [確認_正常系] - 局 1 を開いた後のデータが届くこと。
    EXPECT_THAT(receivedBy(1, 1)[0], Not(Contains(0U))); // [確認_異常系] - 局 1 を開く前のデータが届いていないこと。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);        // [確認_異常系] - 戻り値が POTR_ERR_DISCONNECTED であること。
}

// unicast_bidir で、両端が送って同時に閉じると、どちらも期限の中で戻り、POTR_OK を返した側のデータがすべて届いていることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_F(porterCloseDeliverySceneTest, both_ends_close_at_the_same_time)
{
    // Arrange
    constexpr uint32_t kCount = 200U;
    std::vector<uint32_t> expected;

    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp]
    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(kBidir));

    for (uint32_t number = 0U; number < kCount; number++)
    {
        std::vector<uint8_t> message(kMessageSize, 0U);

        std::memcpy(message.data(), &number, sizeof(number));
        expected.push_back(number);

        // [状態] - 局 1 から、番号 0 から 199 までの 200 件を送る。
        // [状態確認] - potr_service_send() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK,
                  potr_service_send(handles.values[1], POTR_PEER_NA, message.data(), message.size(), 0, nullptr));
    }

    ASSERT_EQ(0, sendNumbers(static_cast<int>(kCount))); // [状態確認] - 送る局からの 200 件を、すべて受け付けること。
    int receiver_ret = POTR_ERR_UNKNOWN;
    int64_t receiver_ms = 0;

    // Pre-Assert

    // Act
    // [手順] - 両方の局を、別のスレッドから同時に閉じる。
    std::thread closer(
        [this, &receiver_ret, &receiver_ms]
        {
            const Clock::time_point started = Clock::now();
            receiver_ret = handles.close(1);
            receiver_ms = elapsed_since(started);
        });
    const CloseResult closed = closeSender();
    closer.join();

    // Assert
    // [確認_正常系] - 送る局を閉じる戻り値が、POTR_OK または POTR_ERR_DISCONNECTED であること。
    EXPECT_THAT(closed.ret, AnyOf(POTR_OK, POTR_ERR_DISCONNECTED));

    // [確認_正常系] - 局 1 を閉じる戻り値が、POTR_OK または POTR_ERR_DISCONNECTED であること。
    EXPECT_THAT(receiver_ret, AnyOf(POTR_OK, POTR_ERR_DISCONNECTED));
    EXPECT_GT(6000, closed.elapsed_ms); // [確認_正常系] - 送る局が、期限の 5 秒に 1 秒を加えた時間より早く閉じること。
    EXPECT_GT(6000, receiver_ms);       // [確認_正常系] - 局 1 が、期限の 5 秒に 1 秒を加えた時間より早く閉じること。

    // [確認_正常系] - 送る局が POTR_OK を返した場合、局 1 に全件が届いていること。
    EXPECT_TRUE(closed.ret != POTR_OK || allReceived(1) == receivedBy(1, 1));

    // [確認_正常系] - 局 1 が POTR_OK を返した場合、送る局に全件が届いていること。
    EXPECT_TRUE(receiver_ret != POTR_OK || expected == receivedBy(kSender, kSender)[0]);
}

// 途中を飛ばしたという通知がすべて失われても、相手の終了の通知に載った番号から、未達と判断することの確認
// potr-req: id=POTR-SERVICE-FUNC-005; uuid=b556164c-2c90-4636-b4d3-1ba8d1adfd35
TEST_P(porterCloseDeliveryFinTest, skipped_data_is_known_from_end_notice)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    // [状態] - 局 1 の監視の期限だけを 1 秒とする。
    receiver_global.udp_health_timeout = porter_test_time_setting_ms(static_cast<uint64_t>(kShortTimeoutMs));

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    // [手順] - 局 1 へ届くパケットだけを失わせ、5 件を送り、局 1 が期限切れを通知するまで待つ。
    set_filter(drop_to_receivers());
    const int failures = sendNumbers(5);
    const bool expired = wait_for([] { return s_logs[1].disconnected > 0; });

    // [手順] - 局 1 へ届く通信を戻し、局 1 が送る範囲の通知だけを失わせる。
    set_filter([](const Wire &wire)
               { return wire.is_to_receiver != 0 || (wire.flags & POTR_FLAG_FLOW_CONTROL) == 0U; });

    // [手順] - 局 1 がつながり直すのを待ってから、新しい番号が届くまで送る。(つながる前に届いたデータは捨てられ、範囲も増えないため)
    const bool reconnected = wait_for([] { return s_logs[1].connected > 1; });
    const bool recovered = sendUntilReceived(1);
    const int64_t disconnected = disconnectedCount(kSender);

    // [手順] - 局 1 を先に閉じ、送る局が切断を通知するまで待つ。
    const int receiver_ret = handles.close(1);
    const bool finished = wait_for([disconnected] { return s_logs[kSender].disconnected > disconnected; });
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures);           // [確認_正常系 回数=PARAM] - 5 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(expired);             // [確認_異常系 回数=PARAM] - 局 1 が、期限切れによる切断を通知すること。
    EXPECT_TRUE(reconnected);         // [確認_正常系 回数=PARAM] - 局 1 が、つながり直すこと。
    EXPECT_TRUE(recovered);           // [確認_正常系 回数=PARAM] - 通信を戻した後のデータが届くこと。
    EXPECT_EQ(POTR_OK, receiver_ret); // [確認_正常系 回数=PARAM] - 局 1 を閉じる戻り値が POTR_OK であること。
    EXPECT_TRUE(finished);            // [確認_正常系 回数=PARAM] - 送る局が、局 1 の終了による切断を通知すること。

    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryFinTest, Values(kBidir, kSingleServer), route_name);

namespace
{

/** 相手が先に閉じる場面で、最後のデータまで受け取っているかの組です。 */
struct EarlyCloseParam
{
    const char *name;
    int is_complete;
    int expected_ret;
    Route route;
    int during_close;
    int restart;
};

void PrintTo(const EarlyCloseParam &, std::ostream *);
void PrintTo(const EarlyCloseParam &param, std::ostream *os)
{
    *os << param.name;
}

/* 通常の送信スレッドの問い合わせと、閉じるスレッドの問い合わせを見分ける。 */
thread_local bool s_closing_sender = false;

class porterCloseDeliveryEarlyCloseTest : public SingleReceiver, public WithParamInterface<EarlyCloseParam>
{
};

} // namespace

// 相手が先に閉じたとき、終了の通知と次の相手の受け取り開始番号から到着を判定することの確認
// potr-req: id=POTR-SERVICE-FUNC-005; uuid=b556164c-2c90-4636-b4d3-1ba8d1adfd35
TEST_P(porterCloseDeliveryEarlyCloseTest, end_notice_decides_result_without_waiting)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    const bool is_complete = GetParam().is_complete != 0;

    const Route &route = GetParam().route;
    const bool during = GetParam().during_close != 0;
    const bool restart = GetParam().restart != 0;
    const bool unicast = route.type == POTR_TYPE_UNICAST;
    const bool replay = restart && !is_complete && GetParam().expected_ret == POTR_OK;
    const bool skips = restart && !is_complete && !replay; /* 次の局 1 が、番号 5 を飛ばして受け取り始めるか */
    const bool timed = GetParam().expected_ret == POTR_ERR_TIMEOUT;
    if (timed)
    {
        global.close_timeout = porter_test_time_setting_ms(kDeadlineMs); // [状態] - 閉じる期限を 300 ミリ秒とする。
    }

    // [サブ手順参照 名前=SingleReceiver.watchReason 回数=PARAM]
    const auto gone = watchReason(" reason=peer_gone ");
    const auto query = std::make_shared<std::atomic<bool>>(false);

    if (during)
    {
        // [状態] - 送る局を閉じるスレッドが、確認の問い合わせを送った時点を記録する。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [query](cplat_socket_watch *watch, const void *data, size_t size, const cplat_ipv4_endpoint *endpoint,
                        size_t *sent, cplat_error *detail)
                {
                    const int result = send_datagram(watch, data, size, endpoint, sent, detail);
                    if (s_closing_sender && result == CPLAT_OK)
                    {
                        const auto *bytes = static_cast<const uint8_t *>(data);
                        uint32_t seq = 0U;
                        if ((packet_flags(data, size, &seq) & POTR_FLAG_FLOW_CONTROL) != 0U &&
                            size > POTR_PACKET_HEADER_SIZE &&
                            bytes[POTR_PACKET_HEADER_SIZE] == POTR_FLOW_CONTROL_STATE_QUERY)
                        {
                            std::lock_guard<std::mutex> lock(s_mutex);
                            query->store(true);
                            s_changed.notify_all();
                        }
                    }
                    return result;
                });
    }

    const auto held = std::make_shared<std::vector<uint8_t>>();
    const auto release = std::make_shared<std::atomic<bool>>(false);

    if (replay)
    {
        // [状態] - 次の局 1 の最初の受信で、保留した DATA を後続の PING より先に渡す。
        ON_CALL(mock_cplat, cplat_socket_recvfrom(_, _, _, _, _, _))
            .WillByDefault(
                [held, release](cplat_socket sock, void *buf, size_t size, cplat_ipv4_endpoint *endpoint,
                                size_t *received, cplat_error *detail)
                {
                    const int result = receive_datagram(sock, buf, size, endpoint, received, detail);
                    if (result == CPLAT_OK && s_stations.station_of_socket(sock) == 1 && release->exchange(false) &&
                        !held->empty() && size >= held->size())
                    {
                        std::memcpy(buf, held->data(), held->size());
                        *received = held->size();
                    }
                    return result;
                });
    }

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(route));

    if (!during && !restart)
    {
        sleep_ms(kReportedMs); // [状態] - 相手を先に閉じる場合は、周期の通知を待つ。
    }

    if (unicast)
    {
        ASSERT_EQ(0, sendNumbers(4));    // [状態確認] - FIN がない場合は先に 4 件送れること。
        ASSERT_TRUE(waitReceived(1, 1)); // [状態確認] - 4 件目まで届くこと。
    }

    ASSERT_TRUE(confirmed(route)); // [状態確認] - 先に送った分は確認済みであること。
    int64_t fin = -1;
    Clock::time_point fin_at{};

    // [状態] - 範囲の通知を止め、未確認を残す場合は最後の DATA を保留する。FIN の番号と時刻を控える。
    set_filter(
        [&](const Wire &wire)
        {
            if (wire.is_to_receiver == 0)
            {
                if ((wire.flags & POTR_FLAG_FIN) != 0U && fin < 0)
                {
                    fin = wire.seq;
                    fin_at = Clock::now();
                }
                return !is_notice(wire);
            }
            if (!is_complete && wire.number == 5)
            {
                if (held->empty())
                {
                    held->assign(wire.data, wire.data + wire.size);
                }
                return false;
            }
            return true;
        });

    // Pre-Assert

    // Act
    const int failures = sendNumbers(unicast ? 1 : 5); // [手順] - 番号 5 まで送り、予定の番号が届くまで待つ。
    const uint32_t expected_newest = is_complete ? 5U : 4U;
    const bool received =
        wait_for([&] { return s_logs[1].numbers.back() == expected_newest && (is_complete || !held->empty()); });
    const bool pending = progress(route).confirmed == (unicast ? 5U : 1U);
    CloseResult closed = {};
    Clock::time_point returned{};
    std::thread closing;
    bool queried = true;

    if (during)
    {
        // [手順] - 別スレッドで送る局を閉じ、そのスレッドの問い合わせが出るまで待つ。
        closing = std::thread(
            [&]
            {
                s_closing_sender = true;
                closed = closeSender();
                returned = Clock::now();
            });
        queried = wait_for([&] { return query->load(); }, kSilenceMaxMs);
    }

    const int receiver_ret = handles.close(1); // [手順] - 局 1 を閉じ、双方向の場合は切断を待つ。
    const bool finished = unicast || wait_for([] { return s_logs[kSender].disconnected > 0; }, kSilenceMaxMs);
    set_filter(nullptr);
    bool continued = true;
    bool first = true;

    if (restart)
    {
        // [手順] - 局 1 を開き直し、保留した番号 5 か次の番号 6 から受け取らせる。
        release->store(replay);

        // [サブ手順参照 名前=porterCloseDeliveryFixture.openStation 回数=PARAM]
        // [状態確認] - openStation() で致命的な失敗が発生しないこと。
        ASSERT_NO_FATAL_FAILURE(openStation(route, 1));
        const bool connected = waitReconnected(route, 1);
        const bool delivered = !replay || waitReceived(1, 1);
        continued = connected && delivered && sendNumber() == POTR_OK && waitReceived(1, 1) && confirmed(route);
        const auto adopted = progress(route);
        first = !release->load() && adopted.first == (replay ? 5U : 6U) && (adopted.undelivered != 0) == skips;
        continued = continued && sendLast(GetParam().route, timed);
    }

    if (during)
    {
        closing.join(); // [手順] - 送る局を閉じた時刻を調べる。
    }
    else
    {
        closed = closeSender(); // [手順] - 送る局を閉じる。
    }

    auto expected = numbersFrom(0U);
    if (!is_complete && !replay && expected.size() > 5U)
    {
        expected.erase(expected.begin() + 5);
    }

    const auto delay = std::chrono::duration_cast<std::chrono::milliseconds>(returned - fin_at).count();

    // Assert
    EXPECT_TRUE(pending); // [確認_正常系 回数=PARAM] - 局 1 を閉じる前に未確認分が残っていること。
    EXPECT_TRUE(queried); // [確認_正常系 回数=PARAM] - 確認中の終了では閉じるスレッドが先に問い合わせたこと。

    // [確認_正常系 回数=PARAM] - FIN の有無と番号が合うこと。
    EXPECT_EQ(unicast ? -1 : static_cast<int64_t>(expected_newest) + 1, fin);

    // [確認_正常系 回数=PARAM] - 確認中の FIN から 1 秒の無応答を待たずに戻ること。
    EXPECT_TRUE(!during || (returned >= fin_at && delay < kSilenceMinMs));
    EXPECT_TRUE(continued); // [確認_正常系 回数=PARAM] - 起動し直した相手に後続の最後まで届くこと。

    // [確認_正常系 回数=PARAM] - 新しい相手の開始番号が合い、番号 5 を飛ばした場合だけ交代による未達が残ること。
    EXPECT_TRUE(first && (!restart || gone->load() == skips));
    EXPECT_EQ(expected, receivedBy(1, 1)[0]); // [確認_正常系 回数=PARAM] - 予定した全件が順番どおり届くこと。

    // [確認_異常系 回数=PARAM] - 引継ぎで飛ばした分が未達に残り、期限を過ぎた場合だけ未確認分も残ること。
    EXPECT_TRUE(!skips || closed.trace.find(timed ? kTimedUndelivered : kOnlyUndelivered) != std::string::npos);
    EXPECT_EQ(0, failures);           // [確認_正常系 回数=PARAM] - 5 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(received);            // [確認_正常系 回数=PARAM] - 予定した番号まで届くこと。
    EXPECT_EQ(POTR_OK, receiver_ret); // [確認_正常系 回数=PARAM] - 局 1 を閉じる戻り値が POTR_OK であること。
    EXPECT_TRUE(finished);            // [確認_正常系 回数=PARAM] - 送る局が、局 1 の終了による切断を通知すること。

    // [確認_正常系 回数=PARAM] - 閉じる関数の戻り値が GetParam().expected_ret であること。
    EXPECT_EQ(GetParam().expected_ret, closed.ret);

    // [確認_正常系 回数=PARAM] - 先に FIN が届いた場合は約 1 秒の確認を待たずに戻ること。
    EXPECT_TRUE(during || restart || closed.elapsed_ms < kSilenceMinMs);
}

INSTANTIATE_TEST_SUITE_P(
    Progress, porterCloseDeliveryEarlyCloseTest,
    Values(EarlyCloseParam{"complete", 1, POTR_OK, kBidir, 0, 0},
           EarlyCloseParam{"incomplete", 0, POTR_ERR_DISCONNECTED, kBidir, 0, 0},
           EarlyCloseParam{"bidir_complete_during_close", 1, POTR_OK, kBidir, 1, 0},
           EarlyCloseParam{"bidir_incomplete_during_close", 0, POTR_ERR_DISCONNECTED, kBidir, 1, 0},
           EarlyCloseParam{"server_complete_during_close", 1, POTR_OK, kSingleServer, 1, 0},
           EarlyCloseParam{"server_incomplete_during_close", 0, POTR_ERR_DISCONNECTED, kSingleServer, 1, 0},
           EarlyCloseParam{"bidir_continue", 1, POTR_OK, kBidir, 0, 1},
           EarlyCloseParam{"bidir_skip", 0, POTR_ERR_DISCONNECTED, kBidir, 0, 1},
           EarlyCloseParam{"bidir_skip_timed_out", 0, POTR_ERR_TIMEOUT, kBidir, 0, 1},
           EarlyCloseParam{"unicast_continue", 0, POTR_OK, kUnicast, 0, 1}),
    [](const TestParamInfo<EarlyCloseParam> &param_info) { return std::string(param_info.param.name); });

// 受信者の最初の通知が失われ、途中を飛ばして受け取り直した後の通知だけが届いた場合も、未達になることの確認
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(porterCloseDeliveryFirstNoticeTest, skipped_data_is_known_without_first_notice)
{
    // Arrange
    // [サブ手順参照 名前=porterCloseDeliveryFixture.SetUp 回数=PARAM]
    setHealth(100, kShortTimeoutMs); // [状態] - 監視の期限を 1 秒とする。
    set_filter([](const Wire &wire)
               { return !is_notice(wire); }); // [状態] - 局 1 が送る、範囲の通知と受信報告を、すべて失わせる。

    // [サブ手順参照 名前=porterCloseDeliveryFixture.connect 回数=PARAM]
    // [状態確認] - connect() で致命的な失敗が発生しないこと。
    ASSERT_NO_FATAL_FAILURE(connect(GetParam()));

    // Pre-Assert

    // Act
    // [手順] - 両方の向きのパケットを失わせて 5 件を送り、局 1 が期限切れを通知するまで待つ。
    set_filter(drop_everything());
    const int failures = sendNumbers(5);
    const bool expired = wait_for([] { return s_logs[1].disconnected > 0; });
    set_filter([](const Wire &wire) { return !is_notice(wire); });
    const bool recovered = sendUntilReceived(1); // [手順] - 局 1 へ届く通信だけを戻し、新しい番号が届くまで送る。

    // [手順] - すべての通信を戻し、局 1 の通知が届くまで待つ。
    set_filter(nullptr);
    sleep_ms(kReportedMs);
    const CloseResult closed = closeSender(); // [手順] - 送る局を閉じる。

    // Assert
    EXPECT_EQ(0, failures); // [確認_正常系 回数=PARAM] - 5 件の送信をすべて受け付けたこと。
    EXPECT_TRUE(expired);   // [確認_異常系 回数=PARAM] - 局 1 が、期限切れによる切断を通知すること。
    EXPECT_TRUE(recovered); // [確認_正常系 回数=PARAM] - 通信を戻した後のデータが届くこと。

    // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, closed.ret);

    // [確認_異常系 回数=PARAM] - 閉じるまでの未達だけが理由であること。
    EXPECT_THAT(closed.trace, HasSubstr(kOnlyUndelivered));
}

INSTANTIATE_TEST_SUITE_P(Routes, porterCloseDeliveryFirstNoticeTest, Values(kSingleMulticast, kSingleBroadcast),
                         route_name);
