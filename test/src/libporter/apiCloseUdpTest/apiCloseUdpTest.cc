/**
 *******************************************************************************
 *  @file           apiCloseUdpTest.cc
 *  @brief          再送を行う UDP のサービスを閉じるときの、届いたことの確認と戻り値を検証します。
 *
 *******************************************************************************
 */
#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <porter/potr_flow_control.h>
#include "api_close_udp.h"

#include <algorithm>
#include <functional>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

namespace
{

/** 再送を行う UDP で、DATA を送る側の局です。 */
struct CloseStation
{
    const char *name;
    potr_type type;
    int is_multi_peer; /**< 相手ごとに状態を持つか (N 対 1 のサーバー)。 */
};

void PrintTo(const CloseStation &, std::ostream *);
void PrintTo(const CloseStation &p, std::ostream *os)
{
    *os << p.name;
}

const CloseStation kUnicast = {"unicast", POTR_TYPE_UNICAST, 0};
const CloseStation kMulticast = {"multicast", POTR_TYPE_MULTICAST, 0};
const CloseStation kBroadcast = {"broadcast", POTR_TYPE_BROADCAST, 0};
const CloseStation kBidir = {"unicast_bidir", POTR_TYPE_UNICAST_BIDIR, 0};
const CloseStation kServer = {"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1};

/** 送信側が次に使う番号です。この番号の手前まで届いたことを確かめると、確認が終わります。 */
constexpr uint32_t kNextSeq = 100U;

/** N 対 1 のサーバーで、確認が終わっていない相手の位置です。ほかの相手は、確認が終わっています。 */
constexpr size_t kUnconfirmedPeer = 1U;

/** 期限がないことを表す時刻 [ms] です。 */
constexpr int64_t kNoDeadline = INT64_MAX;

/** ミリ秒の値を、単調増加時刻へ変換する。0 ミリ秒は、テストの開始時刻の 1000 秒とする。 */
cplat_monotonic_time timeOf(int64_t milliseconds)
{
    return cplat_monotonic_time{1000 + milliseconds / 1000, (milliseconds % 1000) * 1000000};
}

/** 時間を、ミリ秒へ切り上げて変換する。 */
int64_t toMilliseconds(cplat_timespan span)
{
    return span.tv_sec * 1000 + (span.tv_nsec + 999999) / 1000000;
}

} // namespace

/** 番号 99 まで送り終え、番号 98 までしか届いたことを確かめていない局を用意します。時刻は、待機のたびに進みます。 */
class apiCloseUdpFixture : public Test
{
  protected:
    // [サブ手順 名前=apiCloseUdpFixture.SetUp]
    void SetUp() override
    {
        ctx.role = POTR_ROLE_SENDER;
        ctx.peers = peers;
        ctx.max_peers = 3;
        ctx.has_sent_data = 1;
        ctx.send_window.next_seq = kNextSeq;
        ctx.delivery.confirmed_seq = kNextSeq - 1U;
        ctx.delivery.is_notified = 1;
        ctx.flow_control_config.request_interval = cplat_timespan{0, 200000000};
        ctx.flow_control_config.request_lifetime = cplat_timespan{1, 0};
        cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | kNextSeq, CPLAT_MEMORY_ORDER_RELEASE);
        cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);

        for (size_t i = 0U; i < 3U; i++)
        {
            peers[i].active = 1;
            peers[i].peer_id = i + 1U;
            peers[i].send_window.next_seq = kNextSeq;
            peers[i].delivery.confirmed_seq = (i == kUnconfirmedPeer) ? kNextSeq - 1U : kNextSeq;
            peers[i].delivery.is_notified = 1;
            peers[i].flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | kNextSeq;
            cplat_atomic_store_i32(&peers[i].health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
        }

        // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_lock(_, _)).WillByDefault(Return(CPLAT_OK));

        // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());

        // [状態] - cplat_monotonic_time_now() から、テストの時刻を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = timeOf(now_ms);
                    return CPLAT_OK;
                });

        // [状態] - cplat_condvar_wait() から、待つ時間だけ時刻を進め、on_wait を呼んで戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_condvar_wait(_, _, _))
            .WillByDefault(
                [this](cplat_condvar *, cplat_local_lock *, cplat_timespan timeout)
                {
                    now_ms += std::max<int64_t>(toMilliseconds(timeout), 1);
                    const bool notified = now_ms >= wake_ms;
                    if (notified)
                    {
                        now_ms = wake_ms;
                        wake_ms = kNoDeadline;
                    }

                    if (on_wait)
                    {
                        on_wait();
                    }

                    return notified ? CPLAT_OK : CPLAT_ERR_TIMEOUT;
                });

        // [状態] - potr_internal_close_remaining() から、deadline_ms までの残り時間を返し、過ぎた場合は記録して POTR_ERR_TIMEOUT を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_close_remaining(_, _, _))
            .WillByDefault(
                [this](potr_context *context, int *, cplat_timespan *remaining_out)
                {
                    if (now_ms >= deadline_ms)
                    {
                        cplat_atomic_store_i32(&context->close_timed_out, 1, CPLAT_MEMORY_ORDER_RELEASE);
                        return POTR_ERR_TIMEOUT;
                    }

                    if (remaining_out != nullptr)
                    {
                        const int64_t rest = deadline_ms - now_ms;
                        *remaining_out = (deadline_ms == kNoDeadline)
                                             ? cplat_timespan_infinity()
                                             : cplat_timespan{rest / 1000, (rest % 1000) * 1000000};
                    }

                    return POTR_OK;
                });

        // [状態] - potr_internal_close_is_expired() から、deadline_ms を過ぎたかを返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_close_is_expired(_))
            .WillByDefault([this](const potr_context *) { return (now_ms >= deadline_ms) ? 1 : 0; });

        // [状態] - potr_internal_flow_control_send_query() から、時刻と相手を残し、send_ms だけ時刻を進めて戻るように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_flow_control_send_query(_, _))
            .WillByDefault(
                [this](potr_context *, potr_internal_peer_context *peer)
                {
                    query_times.push_back(now_ms);
                    query_peers.push_back(peer);
                    now_ms += send_ms;
                });

        // [状態] - potr_internal_flow_control_query_capacity() から、1 つの問い合わせに載せられる数として 3 を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_flow_control_query_capacity(_)).WillByDefault(Return(3U));

        // [状態] - potr_internal_receiver_get_close_status() から、shared_status と、待つのをやめる時刻を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_receiver_get_close_status(_, _, _, _))
            .WillByDefault(
                [this](potr_context *, cplat_monotonic_time, uint32_t, potr_internal_optional_monotonic_time *until)
                {
                    potr_internal_receiver_close_status status = shared_status;

                    if (now_ms >= shared_until_ms)
                    {
                        status.waiting = 0U;
                    }

                    if (status.waiting != 0U)
                    {
                        potr_internal_optional_monotonic_time_set(until, timeOf(shared_until_ms));
                    }

                    return status;
                });

        // [状態] - potr_internal_receiver_unconfirmed_list() から、確認が終わっていない受信者の残りの数を、capacity までで返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_receiver_unconfirmed_list(_, _, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, cplat_monotonic_time, uint32_t, size_t *position,
                       potr_internal_packet_session_hdr *, size_t capacity)
                {
                    const size_t count = (std::min)(shared_status.unconfirmed - *position, capacity);
                    *position += count;
                    return count;
                });

        // [状態] - potr_internal_flow_control_send_receiver_query() から、時刻と載せた数を残し、send_ms だけ時刻を進めて戻るように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_flow_control_send_receiver_query(_, _, _))
            .WillByDefault(
                [this](potr_context *, const potr_internal_packet_session_hdr *, size_t count)
                {
                    query_times.push_back(now_ms);
                    query_counts.push_back(count);
                    now_ms += send_ms;
                });
    }
    // [サブ手順終了]

    /** 通信種別を設定する。 */
    void useStation(const CloseStation &station)
    {
        ctx.service.type = station.type;
        ctx.is_multi_peer = station.is_multi_peer;
    }

    /** 最後まで届いたことを確かめた状態にする。 */
    void confirmAll()
    {
        ctx.delivery.confirmed_seq = kNextSeq;
        peers[kUnconfirmedPeer].delivery.confirmed_seq = kNextSeq;
        shared_status.unconfirmed = 0U;
        shared_status.waiting = 0U;
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peers[3] = {};
    int64_t now_ms = 0;                /**< テストの時刻 [ms]。 */
    int64_t wake_ms = kNoDeadline;     /**< 通知で待機を解除する時刻 [ms]。 */
    int64_t deadline_ms = kNoDeadline; /**< サービスを閉じる期限 [ms]。 */
    int64_t send_ms = 0;               /**< 1 回の問い合わせの送出にかかる時間 [ms]。 */
    int64_t shared_until_ms = 1000;    /**< multicast と broadcast で、待つのをやめる時刻 [ms]。 */
    potr_internal_receiver_close_status shared_status = {
        2U, 1U, 1U};               /**< multicast と broadcast の受信者の数。2 個のうち 1 個の確認が終わっていない。 */
    std::function<void()> on_wait; /**< 待機から戻る直前に呼ぶ処理。 */
    std::vector<int64_t> query_times;                            /**< 問い合わせを送った時刻 [ms]。 */
    std::vector<const potr_internal_peer_context *> query_peers; /**< 問い合わせを送った相手。 */
    std::vector<size_t> query_counts;                            /**< 問い合わせに載せた受信者の数。 */
};

/** 再送を行う UDP の 5 つの種別で確かめる場面です。 */
class apiCloseUdpTest : public apiCloseUdpFixture, public WithParamInterface<CloseStation>
{
  protected:
    // [サブ手順 名前=apiCloseUdpTest.SetUp]
    void SetUp() override
    {
        // [サブ手順参照 名前=apiCloseUdpFixture.SetUp]
        apiCloseUdpFixture::SetUp();
        useStation(GetParam()); // [状態] - パラメーターの通信種別を設定する。
    }
    // [サブ手順終了]
};

INSTANTIATE_TEST_SUITE_P(Types, apiCloseUdpTest, Values(kUnicast, kMulticast, kBroadcast, kBidir, kServer),
                         [](const TestParamInfo<CloseStation> &p) { return std::string(p.param.name); });

// すべて届いたことを確かめ終えている場合は、問い合わせも待機もせず、期限を過ぎていても成功とすることの確認
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_P(apiCloseUdpTest, confirmed_data_closes_without_waiting)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpTest.SetUp 回数=PARAM]
    confirmAll();    // [状態] - 最後まで届いたことを確かめた状態にする。
    deadline_ms = 0; // [状態] - 期限を過ぎた状態にする。

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    EXPECT_TRUE(query_times.empty()); // [確認_正常系 回数=PARAM] - 問い合わせを送らないこと。
    EXPECT_EQ(0, now_ms);             // [確認_正常系 回数=PARAM] - 待たないこと。
    EXPECT_EQ(POTR_OK, result);       // [確認_正常系 回数=PARAM] - 戻り値が POTR_OK であること。
}

// 送り終えた直後に問い合わせを送り、返信で確かめた時点で、次の PING を待たずに成功とすることの確認 (AC-15)
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_P(apiCloseUdpTest, reply_to_first_query_finishes_confirmation)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpTest.SetUp 回数=PARAM]
    // [状態] - 最初の待機の間に、最後まで届いたことが分かるようにする。
    on_wait = [this]() { confirmAll(); };

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    EXPECT_EQ((std::vector<int64_t>{0}), query_times); // [確認_正常系 回数=PARAM] - 問い合わせを、すぐに 1 回送ること。
    EXPECT_EQ(10, now_ms);      // [確認_正常系 回数=PARAM] - 最初の待機 (10 ミリ秒) の後に戻ること。
    EXPECT_EQ(POTR_OK, result); // [確認_正常系 回数=PARAM] - 戻り値が POTR_OK であること。
}

// 何も届かない相手への問い合わせを、10 ミリ秒から 2 倍ずつ 200 ミリ秒まで延ばして繰り返し、最初の問い合わせから 1 秒で待つのをやめ、切断とすることの確認 (AC-16)
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_P(apiCloseUdpTest, silent_peer_is_given_up_after_lifetime)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpTest.SetUp 回数=PARAM]

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 相手から何も届かないまま、確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    // [確認_正常系 回数=PARAM] - 問い合わせの間隔が、10、20、40、80、160、200 ミリ秒の順に延びること。
    EXPECT_EQ((std::vector<int64_t>{0, 10, 30, 70, 150, 310, 510, 710, 910}), query_times);
    EXPECT_EQ(1000, now_ms);                  // [確認_異常系 回数=PARAM] - 1 秒で待つのをやめること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, result); // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
}

// 確かめ終わる前に期限を過ぎると、待つのをやめ、期限の超過とすることの確認 (AC-17)
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_P(apiCloseUdpTest, deadline_ends_confirmation)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpTest.SetUp 回数=PARAM]
    deadline_ms = 305; // [状態] - 期限を 305 ミリ秒後とする。

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 相手から何も届かないまま、確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    EXPECT_EQ(305, now_ms);              // [確認_異常系 回数=PARAM] - 期限の時刻に戻ること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, result); // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_TIMEOUT であること。
}

// 期限までの時間が 0 の場合に、確かめていないデータがあれば、問い合わせも待機もせずに期限の超過とすることの確認
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_P(apiCloseUdpTest, zero_timeout_with_unconfirmed_data_times_out_at_once)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpTest.SetUp 回数=PARAM]
    deadline_ms = 0; // [状態] - 期限までの時間を 0 とする。

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    EXPECT_TRUE(query_times.empty());    // [確認_正常系 回数=PARAM] - 問い合わせを送らないこと。
    EXPECT_EQ(0, now_ms);                // [確認_正常系 回数=PARAM] - 待たないこと。
    EXPECT_EQ(POTR_ERR_TIMEOUT, result); // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_TIMEOUT であること。
}

// 送信待ちのデータを期限までに送り切れない場合に、残りを中断し、確認へ進まずに期限の超過とすることの確認 (AC-17)
// potr-req: id=POTR-SERVICE-FUNC-004; uuid=680958c7-6704-4b4d-bd11-1fca3f4d0134
TEST_P(apiCloseUdpTest, undrained_queue_is_aborted_at_deadline)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpTest.SetUp 回数=PARAM]
    // [状態] - potr_internal_send_queue_wait_drained_until() から、期限の時刻まで進めて POTR_ERR_TIMEOUT を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_wait_drained_until(&ctx.send_queue, _))
        .WillByDefault(
            [this](potr_internal_send_queue *, cplat_monotonic_time)
            {
                now_ms = 500;
                deadline_ms = 500;
                return POTR_ERR_TIMEOUT;
            });

    // Pre-Assert
    // [Pre-Assert確認_異常系 回数=PARAM] - potr_internal_send_queue_abort() が、POTR_ERR_CANCELED を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_abort(&ctx.send_queue, POTR_ERR_CANCELED)).Times(1);

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    EXPECT_TRUE(query_times.empty());    // [確認_正常系 回数=PARAM] - 問い合わせを送らないこと。
    EXPECT_EQ(500, now_ms);              // [確認_正常系 回数=PARAM] - 期限の後に待たないこと。
    EXPECT_EQ(POTR_ERR_TIMEOUT, result); // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_TIMEOUT であること。
}

// 受付済みの関数を待つ間に期限を過ぎていた場合に、送り切ることも確認も待たないことの確認
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_P(apiCloseUdpTest, already_timed_out_close_does_not_wait)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpTest.SetUp 回数=PARAM]
    // [状態] - 期限で打ち切ったことを記録済みとする。
    cplat_atomic_store_i32(&ctx.close_timed_out, 1, CPLAT_MEMORY_ORDER_RELEASE);

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - potr_internal_send_queue_wait_drained_until() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wait_drained_until(_, _)).Times(0);

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    EXPECT_TRUE(query_times.empty());    // [確認_正常系 回数=PARAM] - 問い合わせを送らないこと。
    EXPECT_EQ(POTR_ERR_TIMEOUT, result); // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_TIMEOUT であること。
}

// 閉塞している場合と、継続できない異常が起きている場合に、新しい確認を行わず、知らされた番号だけで決めることの確認
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_P(apiCloseUdpTest, blocked_or_failed_service_is_not_queried)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpTest.SetUp 回数=PARAM]
    int blocked = 1; // [状態] - サービスの全体を閉塞した状態にする。

    // [状態] - potr_internal_block_is_service_blocked() から blocked を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_block_is_service_blocked(&ctx))
        .WillByDefault([&blocked](const potr_context *) { return blocked; });

    for (int confirmed : {0, 1})
    {
        if (confirmed != 0)
        {
            confirmAll(); // [状態] - 2 回目は全員の確認を終えた状態にする。
        }
        for (int failed : {0, 1})
        {
            // [状態] - 閉塞と、閉塞を解いて異常が起きた状態を順に設定する。
            SCOPED_TRACE(Message() << "confirmed " << confirmed << ", failed " << failed);
            blocked = 1 - failed;
            cplat_atomic_store_i32(&ctx.fatal_error, failed != 0 ? POTR_ERR_IO : POTR_OK, CPLAT_MEMORY_ORDER_RELEASE);

            // Pre-Assert

            // Act
            api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
            const int result = api_decide_udp_close_result(&ctx); // [手順] - 閉塞または異常のまま戻り値を決める。

            // Assert
            EXPECT_TRUE(query_times.empty()); // [確認_正常系 回数=PARAM*4] - 問い合わせを送らないこと。
            EXPECT_EQ(0, now_ms);             // [確認_正常系 回数=PARAM*4] - 待たないこと。
            // [確認_正常系 回数=PARAM*4] - 確認済みなら POTR_OK、未確認なら POTR_ERR_DISCONNECTED であること。
            EXPECT_EQ(confirmed != 0 ? POTR_OK : POTR_ERR_DISCONNECTED, result);
        }
    }
}

namespace
{

/** 戻り値を決める 3 つの事実と、期待する戻り値の組です。 */
struct CloseFact
{
    int is_timed_out;
    int has_undelivered;
    int has_unsent;
    int expected_result;
};

} // namespace

// 最後まで届いたことを確かめた後でも、期限の超過を最優先とし、未達の記録と送られずに残ったデータを切断とすることの確認 (AC-20)
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_P(apiCloseUdpTest, recorded_facts_decide_result_after_confirmation)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpTest.SetUp 回数=PARAM]
    // [状態] - 期限の超過、未達の記録、送られずに残ったデータの有無を組み合わせた 5 条件を用意する。
    const CloseFact facts[] = {{0, 0, 0, POTR_OK},
                               {0, 1, 0, POTR_ERR_DISCONNECTED},
                               {0, 0, 1, POTR_ERR_DISCONNECTED},
                               {1, 0, 0, POTR_ERR_TIMEOUT},
                               {1, 1, 1, POTR_ERR_TIMEOUT}};
    confirmAll(); // [状態] - 最後まで届いたことを確かめた状態にする。

    for (const CloseFact &fact : facts)
    {
        SCOPED_TRACE(Message() << "is_timed_out " << fact.is_timed_out << ", has_undelivered " << fact.has_undelivered
                               << ", has_unsent " << fact.has_unsent);
        cplat_atomic_store_i32(&ctx.close_timed_out, fact.is_timed_out, CPLAT_MEMORY_ORDER_RELEASE);
        cplat_atomic_store_i32(&ctx.has_undelivered, fact.has_undelivered, CPLAT_MEMORY_ORDER_RELEASE);

        // [状態] - potr_internal_send_queue_has_unsent() から fact.has_unsent を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_send_queue_has_unsent(&ctx.send_queue))
            .WillByDefault(Return(fact.has_unsent));

        // Pre-Assert

        // Act
        const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

        // Assert
        // [確認_正常系 回数=PARAM*5] - 戻り値が fact.expected_result と一致すること。
        EXPECT_EQ(fact.expected_result, result);
    }
}

namespace
{

/** 相手の状態と、確認を待つ時間の組です。 */
struct PeerStateCase
{
    const char *name;
    CloseStation station;
    int is_notified;        /**< 相手から範囲を知らされたことがあるか。 */
    int is_limit_dropped;   /**< 何も届かないため、範囲を破棄しているか。 */
    int is_peer_closed;     /**< 相手の FIN を受けたか。 */
    int is_alive;           /**< 相手とつながっているか。 */
    int64_t last_packet_ms; /**< 問い合わせの後に、最後にパケットが届く時刻 [ms]。0 は届かないことを表す。 */
    int64_t expected_ms;    /**< 待つのをやめる時刻 [ms]。 */
    int confirmed = 0;
    int _pad = 0;
};

void PrintTo(const PeerStateCase &, std::ostream *);
void PrintTo(const PeerStateCase &p, std::ostream *os)
{
    *os << p.name << ", expected_ms: " << p.expected_ms;
}

} // namespace

class apiCloseUdpPeerTest : public apiCloseUdpFixture, public WithParamInterface<PeerStateCase>
{
};

// 確かめられないと分かっている相手を待たず、一度も範囲を知らせていない相手は 1 秒待ち、パケットが届く間は待ち続けることの確認 (AC-16)
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_P(apiCloseUdpPeerTest, waits_only_for_reachable_peer)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpFixture.SetUp 回数=PARAM]
    const PeerStateCase &param = GetParam();
    const uint64_t limit =
        (param.is_limit_dropped != 0) ? POTR_FLOW_SEND_LIMIT_NO_PEER : (POTR_FLOW_SEND_LIMIT_HELD | kNextSeq);
    potr_internal_peer_context &peer = peers[kUnconfirmedPeer];
    useStation(param.station);

    // [状態] - 相手の状態を param のとおりにする。
    ctx.delivery.is_notified = param.is_notified;
    ctx.delivery.is_peer_closed = param.is_peer_closed;
    cplat_atomic_store_u64(&ctx.flow_send_limit, limit, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&ctx.health_alive, param.is_alive, CPLAT_MEMORY_ORDER_RELEASE);
    peer.delivery.is_notified = param.is_notified;
    peer.delivery.is_peer_closed = param.is_peer_closed;
    peer.flow_send_limit = limit;
    cplat_atomic_store_i32(&peer.health_alive, param.is_alive, CPLAT_MEMORY_ORDER_RELEASE);

    if (param.confirmed != 0)
    {
        confirmAll(); // [状態] - 相手の確認を終えた状態にする。
    }

    // [状態] - param.last_packet_ms まで、待機から戻るたびに相手からパケットが届くようにする。
    on_wait = [&]()
    {
        const cplat_monotonic_time at = timeOf((std::min)(now_ms, param.last_packet_ms));

        if (param.station.type == POTR_TYPE_MULTICAST || param.station.type == POTR_TYPE_BROADCAST)
        {
            // 受信者の管理表が返す期限を、最後の到着から 1 秒後に更新する。
            shared_until_ms = (std::min)(now_ms, param.last_packet_ms) + 1000;
        }
        else if (param.last_packet_ms != 0)
        {
            peer.flow_last_packet_at = at;
            // [状態確認] - 最後にパケットが届いた時刻を記録する戻り値が CPLAT_OK であること。
            EXPECT_EQ(CPLAT_OK, potr_internal_monotonic_atomic_time_store(&ctx.flow_last_packet_at, at));
        }
    };

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    EXPECT_EQ(param.expected_ms, now_ms); // [確認_正常系 回数=PARAM] - 待つのをやめる時刻が一致すること。
    // [確認_正常系 回数=PARAM] - 待たない相手には、問い合わせも送らないこと。
    EXPECT_EQ(param.expected_ms == 0, query_times.empty());
    // [確認_正常系 回数=PARAM] - 確認済みなら POTR_OK、未確認なら POTR_ERR_DISCONNECTED であること。
    EXPECT_EQ(param.confirmed != 0 ? POTR_OK : POTR_ERR_DISCONNECTED, result);
}

INSTANTIATE_TEST_SUITE_P(States, apiCloseUdpPeerTest,
                         Values(PeerStateCase{"unicast_never_notified", kUnicast, 0, 1, 0, 0, 0, 1000},
                                PeerStateCase{"unicast_dropped_limit", kUnicast, 1, 1, 0, 0, 0, 0},
                                PeerStateCase{"unicast_without_connection_state", kUnicast, 1, 0, 0, 0, 0, 1000},
                                PeerStateCase{"unicast_packets_until_600", kUnicast, 1, 0, 0, 0, 600, 1600},
                                PeerStateCase{"multicast_packets_until_600", kMulticast, 1, 0, 0, 1, 600, 1600},
                                PeerStateCase{"broadcast_packets_until_600", kBroadcast, 1, 0, 0, 1, 600, 1600},
                                PeerStateCase{"bidir_disconnected_confirmed", kBidir, 1, 0, 0, 0, 0, 0, 1},
                                PeerStateCase{"bidir_dropped_limit", kBidir, 1, 1, 0, 1, 0, 0},
                                PeerStateCase{"bidir_disconnected", kBidir, 1, 0, 0, 0, 0, 0},
                                PeerStateCase{"bidir_peer_closed", kBidir, 1, 0, 1, 1, 0, 0},
                                PeerStateCase{"bidir_packets_until_600", kBidir, 1, 0, 0, 1, 600, 1600},
                                PeerStateCase{"server_dropped_limit", kServer, 1, 1, 0, 1, 0, 0},
                                PeerStateCase{"server_disconnected", kServer, 1, 0, 0, 0, 0, 0},
                                PeerStateCase{"server_peer_closed", kServer, 1, 0, 1, 1, 0, 0},
                                PeerStateCase{"server_packets_until_600", kServer, 1, 0, 0, 1, 600, 1600}),
                         [](const TestParamInfo<PeerStateCase> &p) { return std::string(p.param.name); });

namespace
{

/** 送り切る間に、受信者がいなくなったと判断済みかと、確認を待つ時間の組です。 */
struct SilentReceiverCase
{
    const char *name;
    CloseStation station;
    int64_t is_silent;   /**< 受信者がいなくなったと判断済みか。 */
    int64_t expected_ms; /**< 待つのをやめる時刻 [ms]。 */
};

void PrintTo(const SilentReceiverCase &, std::ostream *);
void PrintTo(const SilentReceiverCase &p, std::ostream *os)
{
    *os << p.name << ", expected_ms: " << p.expected_ms;
}

} // namespace

class apiCloseUdpSilentReceiverTest : public apiCloseUdpFixture, public WithParamInterface<SilentReceiverCase>
{
};

// unicast で、受信者を認識した後にいなくなったと判断済みの場合は、送り終えた後に改めて 1 秒待たないことの確認
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_P(apiCloseUdpSilentReceiverTest, known_silent_receiver_is_not_waited_again)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpFixture.SetUp 回数=PARAM]
    useStation(GetParam().station);
    // [状態] - サービスごとの送出上限を、受信者を認識した後の「上限なし」にする。
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - potr_internal_receiver_is_silent() から、GetParam().is_silent を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_receiver_is_silent(&ctx))
        .WillByDefault(Return(static_cast<int>(GetParam().is_silent)));

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    EXPECT_EQ(GetParam().expected_ms, now_ms); // [確認_正常系 回数=PARAM] - 待つのをやめる時刻が一致すること。
    // [確認_正常系 回数=PARAM] - 待たない場合は、問い合わせも送らないこと。
    EXPECT_EQ(GetParam().expected_ms == 0, query_times.empty());
    EXPECT_EQ(POTR_ERR_DISCONNECTED, result); // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。
}

INSTANTIATE_TEST_SUITE_P(Receivers, apiCloseUdpSilentReceiverTest,
                         Values(SilentReceiverCase{"unicast_silent", kUnicast, 1, 0},
                                SilentReceiverCase{"unicast_not_silent", kUnicast, 0, 1000},
                                SilentReceiverCase{"bidir_ignores_receiver_table", kBidir, 1, 1000}),
                         [](const TestParamInfo<SilentReceiverCase> &p) { return std::string(p.param.name); });

// N 対 1 のサーバーで、確認が終わっていない相手だけに問い合わせ、使っていない位置と確認が終わった相手には送らないことの確認
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_F(apiCloseUdpFixture, server_queries_only_unconfirmed_peers)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpFixture.SetUp]
    useStation(kServer);
    for (auto &peer : peers)
    {
        peer.active = 0; // [状態] - 全員が未接続の状態にする。
    }

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                             // [手順] - 接続相手がいない状態で確認する。
    const int empty_result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    EXPECT_TRUE(query_times.empty()); // [確認_正常系] - 問い合わせを送らないこと。
    EXPECT_EQ(0, now_ms);             // [確認_正常系] - 待たないこと。
    EXPECT_EQ(POTR_OK, empty_result); // [確認_正常系] - 戻り値が POTR_OK であること。

    // Arrange
    peers[0].active = 1;
    peers[kUnconfirmedPeer].active = 1;
    peers[2].active = 0; // [状態] - 位置 2 を使っていない状態とし、確かめていない番号を残す。
    peers[2].delivery.confirmed_seq = kNextSeq - 1U;
    on_wait = [this]() { confirmAll(); }; // [状態] - 最初の待機の間に、最後まで届いたことが分かるようにする。

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    // [確認_正常系] - 確認が終わっていない相手だけに、1 回問い合わせること。
    EXPECT_EQ((std::vector<const potr_internal_peer_context *>{&peers[kUnconfirmedPeer]}), query_peers);
    EXPECT_EQ(POTR_OK, result); // [確認_正常系] - 使っていない位置を数えず、戻り値が POTR_OK であること。

    // Arrange
    now_ms = 0;
    query_times.clear();
    query_peers.clear();
    wake_ms = 100;
    for (size_t i = 0U; i < 2U; i++)
    {
        peers[i].delivery.confirmed_seq = kNextSeq - 1U;
        peers[i].delivery.close_query_at = potr_internal_optional_monotonic_time_none();
    }
    // [状態] - 未確認の 2 人が 100 ミリ秒と 300 ミリ秒にそれぞれ返信する。
    on_wait = [this]()
    {
        if (now_ms == 100)
        {
            peers[0].delivery.confirmed_seq = kNextSeq;
            wake_ms = 300;
        }
        if (now_ms == 300)
        {
            peers[1].delivery.confirmed_seq = kNextSeq;
        }
    };

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                                // [手順] - 2 人の確認を待つ。
    const int parallel_result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    ASSERT_GE(query_times.size(), 2U); // [確認_正常系] - 問い合わせが 2 回以上あること。
    // [確認_正常系] - 最初の 2 回はどちらも開始時刻に送ること。
    EXPECT_EQ((std::vector<int64_t>{0, 0}), std::vector<int64_t>(query_times.begin(), query_times.begin() + 2));
    // [確認_正常系] - 最初の 2 回の相手が未確認の 2 人であること。
    EXPECT_THAT(std::vector<const potr_internal_peer_context *>(query_peers.begin(), query_peers.begin() + 2),
                testing::UnorderedElementsAre(&peers[0], &peers[1]));
    EXPECT_EQ(300, now_ms);              // [確認_正常系] - 遅い相手の返信時に戻ること。
    EXPECT_EQ(POTR_OK, parallel_result); // [確認_正常系] - 戻り値が POTR_OK であること。
}

// 相手ごとの送出に時間がかかる場合に、期限を過ぎた時点で残りの相手へ送るのをやめ、期限の超過とすることの確認
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_F(apiCloseUdpFixture, server_stops_querying_peers_after_deadline)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpFixture.SetUp]
    useStation(kServer);
    // [状態] - 3 個の相手のすべてを、確認が終わっていない状態にする。
    peers[0].delivery.confirmed_seq = kNextSeq - 1U;
    peers[2].delivery.confirmed_seq = kNextSeq - 1U;
    send_ms = 100;                                   // [状態] - 1 回の送出に 100 ミリ秒かかるものとする。
    deadline_ms = 150;                               // [状態] - 期限を 150 ミリ秒後とする。

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    // [確認_異常系] - 期限の前に送り始めた 2 個の相手だけに問い合わせること。
    EXPECT_EQ((std::vector<const potr_internal_peer_context *>{&peers[0], &peers[1]}), query_peers);
    EXPECT_EQ(200, now_ms); // [確認_異常系] - 期限の時点で行っていた送出が終わると、すぐに戻ること。
    // [確認_正常系] - 2 個目の相手を待つ時間を、その相手へ問い合わせた時刻から数えること。
    EXPECT_EQ(timeOf(100).tv_nsec, peers[1].delivery.close_query_at.value.tv_nsec);
    EXPECT_EQ(POTR_ERR_TIMEOUT, result); // [確認_異常系] - 戻り値が POTR_ERR_TIMEOUT であること。
}

// 期限で残りの相手へ送るのをやめても、その間に全員の確認が済んでいれば、期限の超過としないことの確認
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_F(apiCloseUdpFixture, server_confirmed_during_last_send_succeeds)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpFixture.SetUp]
    useStation(kServer);
    peers[2].delivery.confirmed_seq = kNextSeq - 1U; // [状態] - 2 個の相手を、確認が終わっていない状態にする。
    send_ms = 100;                                   // [状態] - 1 回の送出に 100 ミリ秒かかるものとする。
    deadline_ms = 50;                                // [状態] - 期限を 50 ミリ秒後とする。
    ctx.peers_mutex = reinterpret_cast<cplat_local_lock *>(&send_ms);
    // [状態] - cplat_local_lock_unlock() から、期限の後に peers_mutex を解放した時点で、全員が最後まで受け取った状態にして戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(ctx.peers_mutex))
        .WillByDefault(
            [this](cplat_local_lock *)
            {
                if (now_ms >= deadline_ms)
                {
                    peers[1].delivery.confirmed_seq = kNextSeq;
                    peers[2].delivery.confirmed_seq = kNextSeq;
                }
            });

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    // [確認_正常系] - 期限の前に送り始めた 1 個の相手だけに問い合わせること。
    EXPECT_EQ((std::vector<const potr_internal_peer_context *>{&peers[1]}), query_peers);
    EXPECT_EQ(POTR_OK, result); // [確認_正常系] - 戻り値が POTR_OK であること。
}

/** multicast と broadcast だけで確かめる場面です。 */
class apiCloseUdpSharedTest : public apiCloseUdpFixture, public WithParamInterface<CloseStation>
{
  protected:
    // [サブ手順 名前=apiCloseUdpSharedTest.SetUp]
    void SetUp() override
    {
        // [サブ手順参照 名前=apiCloseUdpFixture.SetUp]
        apiCloseUdpFixture::SetUp();
        useStation(GetParam()); // [状態] - パラメーターの通信種別を設定する。
    }
    // [サブ手順終了]
};

INSTANTIATE_TEST_SUITE_P(Types, apiCloseUdpSharedTest, Values(kMulticast, kBroadcast),
                         [](const TestParamInfo<CloseStation> &p) { return std::string(p.param.name); });

// 受信者が見つからない場合に、送っていれば 1 秒だけ待って成功とし、送っていなければ待たないことの確認 (AC-16)
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_P(apiCloseUdpSharedTest, missing_receivers_are_waited_only_after_sending)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpSharedTest.SetUp 回数=PARAM]
    shared_status = {0U, 0U, 0U}; // [状態] - 受信者が 1 個も見つからない状態にする。
    ctx.has_sent_data = 0;        // [状態] - 1 件も送っていない状態にする。

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx); // [手順] - 1 件も送っていない状態で、確認の処理を行う。
    const int unsent_result = api_decide_udp_close_result(&ctx);
    const int64_t unsent_ms = now_ms;
    ctx.has_sent_data = 1;
    api_confirm_udp_delivery(&ctx); // [手順] - 送った後の状態で、確認の処理を行う。
    const int sent_result = api_decide_udp_close_result(&ctx);

    // Assert
    EXPECT_EQ(0, unsent_ms);           // [確認_正常系 回数=PARAM] - 送っていなければ待たないこと。
    EXPECT_EQ(POTR_OK, unsent_result); // [確認_正常系 回数=PARAM] - 送っていなければ POTR_OK であること。
    EXPECT_EQ(1000, now_ms);           // [確認_正常系 回数=PARAM] - 送った後は 1 秒だけ待つこと。
    EXPECT_EQ(POTR_OK, sent_result);   // [確認_正常系 回数=PARAM] - 受信者がいなければ POTR_OK であること。
}

// 待つ間に受信者が見つかった場合に、その受信者の確認を待つことの確認
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_P(apiCloseUdpSharedTest, receiver_found_while_waiting_is_confirmed)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpSharedTest.SetUp 回数=PARAM]
    shared_status = {0U, 0U, 0U}; // [状態] - 受信者が 1 個も見つからない状態にする。
    shared_until_ms = 1400;

    // [状態] - 400 ミリ秒の時点で受信者が 1 個見つかり、700 ミリ秒の時点で最後まで受け取るようにする。
    on_wait = [this]()
    {
        const size_t remaining = (now_ms >= 700) ? 0U : 1U;

        if (now_ms >= 400)
        {
            shared_status = {1U, remaining, remaining};
        }
    };

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    EXPECT_GE(now_ms, 700);     // [確認_正常系 回数=PARAM] - 受け取るまで待つこと。
    EXPECT_LT(now_ms, 800);     // [確認_正常系 回数=PARAM] - 受け取った後は、すぐに戻ること。
    EXPECT_EQ(POTR_OK, result); // [確認_正常系 回数=PARAM] - 戻り値が POTR_OK であること。
}

// 待つのをやめた受信者だけが残った場合に、待たずに切断とすることの確認 (AC-16)
// potr-req: id=POTR-SERVICE-FUNC-026; uuid=9eab7eff-4b7b-4ac8-8724-32ed874e2e05
TEST_P(apiCloseUdpSharedTest, excluded_receiver_is_not_waited)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpSharedTest.SetUp 回数=PARAM]
    shared_status = {2U, 1U, 0U}; // [状態] - 確認が終わっていない 1 個を、待たない受信者とする。

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    EXPECT_EQ(0, now_ms);                     // [確認_正常系 回数=PARAM] - 待たないこと。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, result); // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_DISCONNECTED であること。

    for (size_t remaining : {1U, 0U})
    {
        SCOPED_TRACE(remaining);
        now_ms = 0;
        query_times.clear();
        shared_status = {2U, 2U, 1U}; // [状態] - 未確認の 2 人のうち、通常の受信者だけを待つ。
        wake_ms = 300;
        on_wait = [this, remaining]()
        {
            if (now_ms >= 300)
            {
                // [状態] - 300 ミリ秒で通常の受信者が返信し、除外した受信者の返信の有無を変える。
                shared_status = {2U, remaining, 0U};
            }
        };

        // Pre-Assert

        // Act
        api_confirm_udp_delivery(&ctx);                             // [手順] - 通常の受信者の確認を待つ。
        const int mixed_result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

        // Assert
        EXPECT_FALSE(query_times.empty()); // [確認_正常系 回数=PARAM*2] - 問い合わせを送ること。
        EXPECT_EQ(300, now_ms);            // [確認_正常系 回数=PARAM*2] - 通常の受信者の返信時に戻ること。
        // [確認_正常系 回数=PARAM*2] - 未確認が残れば POTR_ERR_DISCONNECTED、残らなければ POTR_OK であること。
        EXPECT_EQ(remaining != 0U ? POTR_ERR_DISCONNECTED : POTR_OK, mixed_result);
    }
}

// 確認が終わっていない受信者を 1 つの問い合わせに載せきれない場合に、全員を複数に分けて続けて送ることの確認
// potr-req: id=POTR-DELIVERY-FUNC-026; uuid=55deaea0-e802-48d3-803e-e25927ee47bb
TEST_P(apiCloseUdpSharedTest, queries_cover_all_unconfirmed_receivers)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpSharedTest.SetUp 回数=PARAM]
    shared_status = {9U, 7U, 7U};         // [状態] - 9 個のうち 7 個の確認が終わっていない状態にする。
    on_wait = [this]() { confirmAll(); }; // [状態] - 最初の待機の間に、最後まで届いたことが分かるようにする。

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx); // [手順] - 確認の処理を行う。

    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    // [確認_正常系 回数=PARAM] - 1 つに 3 個まで載せ、3 回に分けて 7 個すべてを載せること。
    EXPECT_EQ((std::vector<size_t>{3U, 3U, 1U}), query_counts);
    EXPECT_EQ((std::vector<int64_t>{0, 0, 0}), query_times); // [確認_正常系 回数=PARAM] - 同じ時刻に続けて送ること。
    EXPECT_EQ(10, now_ms);                                   // [確認_正常系 回数=PARAM] - 最初の待機の後に戻ること。
    EXPECT_EQ(POTR_OK, result);                              // [確認_正常系 回数=PARAM] - 戻り値が POTR_OK であること。
}

// 複数の問い合わせに分けて送る場合に、期限を過ぎた時点で残りを送るのをやめ、期限の超過とすることの確認
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_P(apiCloseUdpSharedTest, queries_stop_after_deadline)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpSharedTest.SetUp 回数=PARAM]
    shared_status = {9U, 9U, 9U}; // [状態] - 9 個の受信者のすべてを、確認が終わっていない状態にする。
    send_ms = 100;                // [状態] - 1 回の送出に 100 ミリ秒かかるものとする。
    deadline_ms = 150;            // [状態] - 期限を 150 ミリ秒後とする。

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    // [確認_異常系 回数=PARAM] - 3 つに分ける問い合わせのうち、期限の前に送り始めた 2 つだけを送ること。
    EXPECT_EQ((std::vector<size_t>{3U, 3U}), query_counts);
    EXPECT_EQ(200, now_ms); // [確認_異常系 回数=PARAM] - 期限の時点で行っていた送出が終わると、すぐに戻ること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, result); // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_TIMEOUT であること。
}
