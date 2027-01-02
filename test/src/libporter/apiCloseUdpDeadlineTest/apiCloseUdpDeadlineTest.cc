/**
 *******************************************************************************
 *  @file           apiCloseUdpDeadlineTest.cc
 *  @brief          OS の送信バッファーが詰まったまま、多数の相手がいるサービスを閉じても、期限の後すぐに戻ることを検証します。
 *
 *  閉じる処理、問い合わせの送出、ソケットの送信は実物を使い、cplat のソケットと時刻だけを Mock_cplat で置き換えます。
 *******************************************************************************
 */
#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <cplat/crt/stdlib.h>
#include <cplat/net/byteorder.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/porter_result.h>
#include <porter/potr_flow_control.h>
#include <porter/protocol/packet.h>
#include "api_close_udp.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <ostream>
#include <string>

using namespace testing;

namespace
{

/** 多数の相手へ DATA を送る局です。 */
struct ManyPeerStation
{
    const char *name;
    potr_type type;
    int is_multi_peer; /**< 相手ごとに状態を持つか (N 対 1 のサーバー)。 */
};

void PrintTo(const ManyPeerStation &, std::ostream *);
void PrintTo(const ManyPeerStation &p, std::ostream *os)
{
    *os << p.name;
}

/** 確認が終わっていない相手の数です。 */
constexpr size_t kPeerCount = 1024U;

/** 送信側が次に使う番号です。どの相手も、この手前の 1 個が届いたことを確かめていません。 */
constexpr uint32_t kNextSeq = 100U;

/** 送信の空きを待つ最大の時間 [ms] です。 */
constexpr int64_t kSendWaitMs = 100;

/** サービスを閉じる期限 [ms] です。3 回目の送出を待つ間に過ぎる値とします。 */
constexpr int64_t kCloseTimeoutMs = 250;

/** ミリ秒の値を、単調増加時刻へ変換する。0 ミリ秒は、テストの開始時刻の 1000 秒とする。 */
cplat_monotonic_time timeOf(int64_t milliseconds)
{
    return cplat_monotonic_time{1000 + milliseconds / 1000, (milliseconds % 1000) * 1000000};
}

} // namespace

/** 2 本の経路のどちらも送信バッファーが詰まり、送出が毎回 100 ミリ秒待って失敗する局を用意します。 */
class apiCloseUdpDeadlineTest : public Test, public WithParamInterface<ManyPeerStation>
{
  protected:
    // [サブ手順 名前=apiCloseUdpDeadlineTest.SetUp]
    void SetUp() override
    {
        // [状態] - 閉じる期限を 250 ミリ秒とする。
        ctx.service.type = GetParam().type;
        ctx.service.service_id = 1;
        ctx.is_multi_peer = GetParam().is_multi_peer;
        ctx.role = POTR_ROLE_SENDER;
        ctx.peers = peers.get();
        ctx.max_peers = static_cast<int>(kPeerCount);
        ctx.has_sent_data = 1;
        ctx.send_window.next_seq = kNextSeq;
        ctx.flow_control_config.request_interval = cplat_timespan{0, 200000000};
        ctx.flow_control_config.request_lifetime = cplat_timespan{1, 0};
        ctx.global.window_size = 256U;
        ctx.global.max_payload = 1400U;
        ctx.global.close_timeout.control = POTR_TIME_CONTROL_VALUE;
        ctx.global.close_timeout.value = cplat_timespan{0, kCloseTimeoutMs * 1000000};

        for (size_t i = 0U; i < POTR_MAX_PATH; i++)
        {
            ctx.sock[i] = CPLAT_INVALID_SOCKET;
        }

        ctx.n_path = 2;

        for (size_t i = 0U; i < 2U; i++)
        {
            ctx.sock[i] = static_cast<cplat_socket>(10 + i);
            ctx.udp_watch[i] = reinterpret_cast<cplat_socket_watch *>(&watch_token);
            ctx.dest_addr[i].address = cplat_hton32(0xEF000001U);
            ctx.dest_addr[i].port = cplat_hton16(5000U);
        } // [状態] - 経路を 2 本とする。

        for (size_t i = 0U; i < kPeerCount; i++)
        {
            peers[i].active = 1;
            peers[i].peer_id = i + 1U;
            peers[i].send_window.next_seq = kNextSeq;
            peers[i].delivery.confirmed_seq = kNextSeq - 1U;
            peers[i].delivery.is_notified = 1;
            peers[i].flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | kNextSeq;
            cplat_atomic_store_i32(&peers[i].health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
            peers[i].dest_addr[0] = ctx.dest_addr[0];
            peers[i].dest_addr[1] = ctx.dest_addr[1];
        } // [状態] - 確認が終わっていない相手を 1,024 個とする。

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

        // [状態] - cplat_condvar_wait() から、時刻を 1 ミリ秒進めて CPLAT_ERR_TIMEOUT を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_condvar_wait(_, _, _))
            .WillByDefault(
                [this](cplat_condvar *, cplat_local_lock *, cplat_timespan)
                {
                    now_ms++;
                    return CPLAT_ERR_TIMEOUT;
                });

        // [状態] - potr_internal_packet_build_flow_control_query() から、封緘できる最小のパケットを組み立てて POTR_OK を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_packet_build_flow_control_query(_, _, _, _, _, _, _))
            .WillByDefault(
                [](potr_packet *packet, const potr_internal_packet_session_hdr *, uint8_t *payload, uint32_t, uint32_t,
                   const potr_internal_packet_session_hdr *, size_t)
                {
                    std::memset(payload, 0, POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE);
                    payload[0] = static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_QUERY);
                    std::memset(packet, 0, POTR_PACKET_HEADER_SIZE);
                    packet->payload = payload;
                    packet->payload_size = cplat_hton16(static_cast<uint16_t>(POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE));
                    return POTR_OK;
                });

        // [状態] - potr_internal_receiver_get_close_status() から、1,024 個の受信者がすべて確認を待つ状況を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_receiver_get_close_status(_, _, _, _))
            .WillByDefault(
                [](potr_context *, cplat_monotonic_time, uint32_t, potr_internal_optional_monotonic_time *until)
                {
                    potr_internal_optional_monotonic_time_set(until, timeOf(1000));
                    return potr_internal_receiver_close_status{kPeerCount, kPeerCount, kPeerCount};
                });

        // [状態] - potr_internal_receiver_unconfirmed_list() から、確認が終わっていない受信者の残りの数を、capacity までで返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_receiver_unconfirmed_list(_, _, _, _, _, _))
            .WillByDefault(
                [](potr_context *, cplat_monotonic_time, uint32_t, size_t *position,
                   potr_internal_packet_session_hdr *list, size_t capacity)
                {
                    const size_t count = (std::min)(kPeerCount - *position, capacity);
                    *position += count;

                    std::memset(list, 0, sizeof(*list) * count);
                    return count;
                });

        // [状態] - cplat_socket_watch_sendto() から、送信の空きがないことを返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [this](cplat_socket_watch *, const void *, size_t, const cplat_ipv4_endpoint *, size_t *, cplat_error *)
                {
                    send_count++;
                    return CPLAT_ERR_WOULD_BLOCK;
                });

        // [状態] - cplat_socket_watch_wait_writable() から、時刻を 100 ミリ秒進めて CPLAT_ERR_TIMEOUT を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_wait_writable(_, _, _, _))
            .WillByDefault(
                [this](cplat_socket_watch *, cplat_socket_wait_cancel *, cplat_timespan, cplat_error *)
                {
                    now_ms += kSendWaitMs;
                    return CPLAT_ERR_TIMEOUT;
                });
    }
    // [サブ手順終了]

    void TearDown() override
    {
        for (size_t i = 0U; i < POTR_MAX_PATH; i++)
        {
            cplat_free(ctx.udp_send_refusals[i].entries);
            ctx.udp_send_refusals[i].entries = nullptr;
        }
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    std::unique_ptr<potr_internal_peer_context[]> peers = std::make_unique<potr_internal_peer_context[]>(kPeerCount);
    int64_t now_ms = 0;  /**< テストの時刻 [ms]。 */
    int send_count = 0;  /**< OS へ送出を試みた回数。 */
    int watch_token = 0; /**< ソケットの登録として渡す、実体のない印。 */
};

INSTANTIATE_TEST_SUITE_P(Types, apiCloseUdpDeadlineTest,
                         Values(ManyPeerStation{"multicast", POTR_TYPE_MULTICAST, 0},
                                ManyPeerStation{"broadcast", POTR_TYPE_BROADCAST, 0},
                                ManyPeerStation{"unicast_bidir_n1", POTR_TYPE_UNICAST_BIDIR_N1, 1}),
                         [](const TestParamInfo<ManyPeerStation> &p) { return std::string(p.param.name); });

// 送出が毎回 100 ミリ秒待つ状態で 1,024 個の相手がいても、期限から 100 ミリ秒以内に、期限の超過として戻ることの確認
// potr-req: id=POTR-SERVICE-FUNC-006; uuid=0e5fbec0-ea7c-45a5-a2f2-6db90b4acdd5
TEST_P(apiCloseUdpDeadlineTest, stalled_sends_to_many_peers_end_at_deadline)
{
    // Arrange
    // [サブ手順参照 名前=apiCloseUdpDeadlineTest.SetUp 回数=PARAM]
    potr_internal_close_deadline_publish(&ctx); // [状態] - 閉じる期限を公開する。

    // Pre-Assert

    // Act
    api_confirm_udp_delivery(&ctx);                       // [手順] - 確認の処理を行う。
    const int result = api_decide_udp_close_result(&ctx); // [手順] - 戻り値を決める。

    // Assert
    // [確認_異常系 回数=PARAM] - 期限を超える時間が、1 回の送出の待ち (100 ミリ秒) までであること。
    EXPECT_LE(now_ms, kCloseTimeoutMs + kSendWaitMs);

    // [確認_異常系 回数=PARAM] - 1 つ目の問い合わせの 2 本の経路と、2 つ目の問い合わせの 1 本目の経路だけに送出を試みること。
    EXPECT_EQ(3, send_count);
    EXPECT_EQ(POTR_ERR_TIMEOUT, result); // [確認_異常系 回数=PARAM] - 戻り値が POTR_ERR_TIMEOUT であること。
}
