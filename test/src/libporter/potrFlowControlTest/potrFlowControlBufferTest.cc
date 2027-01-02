/**
 *******************************************************************************
 *  @file           potrFlowControlBufferTest.cc
 *  @brief          OS の受信バッファーに基づく送出上限と、multicast と broadcast の通知と問い合わせを検証します。
 *
 *  OS の受信バッファーの大きさは cplat_socket_get_receive_buffer_size() の mock で与えます。
 *  フロー制御パケットの組み立ては Mock_porter で置き換え、状態と送出上限の値を記録します。
 *  封緘は実物 (packet_seal.c) を使い、送出は cplat_socket_sendto() の呼び出しで確認します。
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
#include <porter/porter_const.h>
#include <porter/potr_context.h>
#include <porter/potr_flow_control.h>
#include <porter/protocol/packet.h>
#include <cplat/net/byteorder.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace testing;
static cplat_timespan flow_test_timespan_from_ms(int64_t milliseconds)
{
    cplat_timespan span = {0, 0};
    int ret = cplat_timespan_from_milliseconds(milliseconds, &span);
    if (ret != CPLAT_OK)
    {
        std::abort();
    }
    return span;
}

static cplat_monotonic_time flow_test_monotonic_from_ms(uint64_t milliseconds)
{
    return cplat_monotonic_time{static_cast<int64_t>(milliseconds / 1000U),
                                static_cast<int64_t>(milliseconds % 1000U) * 1000000};
}

static cplat_monotonic_time flow_test_monotonic_add_ms(cplat_monotonic_time value, int64_t milliseconds)
{
    cplat_timespan span = flow_test_timespan_from_ms(milliseconds);
    cplat_monotonic_time result = {0, 0};
    int ret = cplat_monotonic_time_add_timespan(&value, &span, &result);
    if (ret != CPLAT_OK)
    {
        std::abort();
    }
    return result;
}

static uint64_t flow_test_monotonic_to_ms(cplat_monotonic_time value)
{
    return (uint64_t)(value.tv_sec * INT64_C(1000) + value.tv_nsec / INT64_C(1000000));
}

static int64_t flow_test_timespan_to_ms(cplat_timespan span)
{
    int64_t milliseconds = 0;
    int ret = cplat_timespan_to_milliseconds(&span, &milliseconds);
    if (ret != CPLAT_OK)
    {
        std::abort();
    }
    return milliseconds;
}

/* 未設定は 0 (予定なし) として扱います。 */
static uint64_t flow_test_optional_to_ms(potr_internal_optional_monotonic_time value)
{
    if (!potr_internal_optional_monotonic_time_is_set(&value))
    {
        return 0U;
    }

    return flow_test_monotonic_to_ms(value.value);
}

static potr_internal_optional_monotonic_time
flow_test_atomic_optional_time_load(const potr_internal_atomic_optional_monotonic_time *source)
{
    potr_internal_optional_monotonic_time value = potr_internal_optional_monotonic_time_none();
    int ret = potr_internal_atomic_optional_monotonic_time_load(source, &value);
    if (ret != CPLAT_OK)
    {
        std::abort();
    }
    return value;
}

namespace
{
const uint8_t kSuppress = (uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS;
const uint8_t kResume = (uint8_t)POTR_FLOW_CONTROL_STATE_RESUME;
const uint8_t kQuery = (uint8_t)POTR_FLOW_CONTROL_STATE_QUERY;
const uint8_t kUnlimited = (uint8_t)POTR_FLOW_CONTROL_STATE_UNLIMITED;
const int kLinuxDefaultBuffer = 212992;  // Linux の既定の OS の受信バッファーの大きさ [byte]
const int kWindowsDefaultBuffer = 65536; // Windows の既定の OS の受信バッファーの大きさ [byte]
const uint32_t kSenderSessionId = 1U;    // 採用している送信者のセッション識別子
const uint32_t kOwnSessionId = 0x77U;    // 受信者自身のセッション識別子

} // namespace

class potrFlowControlBufferTest : public Test
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx;
    cplat_monotonic_time now_at = flow_test_monotonic_from_ms(1000U);
    std::vector<uint8_t> states;        // フロー制御パケットの組み立てで渡された状態の履歴
    std::vector<uint32_t> limits;       // フロー制御パケットの組み立てで渡された送出上限の履歴
    int sendto_count = 0;               // cplat_socket_sendto() の呼び出し回数
    int receive_buffer_query_count = 0; // cplat_socket_get_receive_buffer_size() の呼び出し回数
    int receive_buffer_query_fails = 0; // cplat_socket_get_receive_buffer_size() を失敗させるか (1: 失敗させる)
    int buffer_sizes[2] = {kLinuxDefaultBuffer, kLinuxDefaultBuffer}; // ソケット 5 と 6 の OS の受信バッファーの大きさ
    int fixture_padding = 0;                       // クラスのサイズを 8 バイト境界にそろえるためのパディング
    std::vector<cplat_ipv4_endpoint> destinations; // 送出先の履歴
    potr_internal_peer_context *peer10 = nullptr;
    potr_internal_peer_context *peer11 = nullptr;
    cplat_utc_time sender_ts = {};

    // cplat_socket_get_receive_buffer_size() の mock の応答。ソケット 6 は buffer_sizes[1]、それ以外は buffer_sizes[0] を返す。
    int fill_buffer_size(intptr_t socket_value, size_t *size_out)
    {
        receive_buffer_query_count++;
        if (receive_buffer_query_fails != 0)
        {
            return CPLAT_ERR_UNKNOWN;
        }
        *size_out = (size_t)(socket_value == 6 ? buffer_sizes[1] : buffer_sizes[0]);
        return CPLAT_OK;
    }

    // [サブ手順 名前=potrFlowControlBufferTest.SetUp]
    void SetUp() override
    {
        memset(&ctx, 0, sizeof(ctx));
        cplat_local_lock_create(
            &ctx.send_window_mutex); // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
        cplat_local_lock_create(&ctx.callback_mutex); // [状態] - 届いたことの記録を守る排他を作る。
        ctx.service.type = POTR_TYPE_UNICAST;
        ctx.service.service_id = 1;
        ctx.service.src_port = 5000;
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.n_path = 1;
        ctx.sock[0] = 5;
        ctx.sock[1] = 6;
        ctx.src_addr_resolved[0] = 0x0100007FU;
        ctx.src_addr_resolved[1] = 0x0100007FU;
        ctx.dest_addr[0].address = 0x0200007FU;
        ctx.dest_addr[0].port = cplat_hton16(6000);
        ctx.dest_addr[1].address = 0x0300007FU;
        ctx.dest_addr[1].port = cplat_hton16(6001);
        ctx.session_id = kOwnSessionId;
        ctx.session_ts.tv_sec = 200;
        ctx.session_ts.tv_nsec = 7;
        ctx.flow_control_config.capacity = 0U;
        ctx.flow_control_config.suppress_percent = 80U;
        ctx.flow_control_config.resume_percent = 60U;
        ctx.flow_control_config.request_interval = flow_test_timespan_from_ms(200);
        ctx.flow_control_config.request_lifetime = flow_test_timespan_from_ms(1000);
        ctx.flow_control_config.receive_buffer_percent = 100U;
        ctx.global.max_payload = 1400U;
        ctx.global.window_size = 256U;
        // [状態] - unicast の受信者で、容量 0、受信バッファーの幅の割合 100、max_payload 1400 とする
        //          (OS の受信バッファーが 212992 の場合に幅 42)。
        sender_ts.tv_sec = 100;
        sender_ts.tv_nsec = 5;
        ctx.peer_session_known = 1;
        ctx.peer_session_id = kSenderSessionId;
        ctx.peer_session_ts = sender_ts;
        // [状態] - 採用している送信者を、セッション識別子 1、開始時刻 100 秒 5 ナノ秒とする。
        peer10 = new potr_internal_peer_context();
        peer11 = new potr_internal_peer_context();
        cplat_local_lock_create(&peer10->send_window_mutex); // [状態] - ピアの送信ウィンドウの排他を作る。
        cplat_local_lock_create(&peer11->send_window_mutex);
        peer10->session_id = 0x1010U;
        peer11->session_id = 0x1111U;
        peer10->dest_addr[0].address = 0x0A00007FU;
        peer10->dest_addr[0].port = cplat_hton16(7010);
        peer11->dest_addr[0].address = 0x0B00007FU;
        peer11->dest_addr[0].port = cplat_hton16(7011);

        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = now_at;
                    return CPLAT_OK;
                }); // [状態] - 現在時刻を now_at で制御する。
        ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, int, const void *, size_t, const cplat_ipv4_endpoint *dest, cplat_error *)
                {
                    sendto_count++;
                    destinations.push_back(*dest);
                    return POTR_OK;
                }); // [状態] - 送出回数と宛先を記録して成功を返す。
        ON_CALL(mock_porter, potr_internal_packet_build_flow_control(_, _, _, _, _, _, _, _))
            .WillByDefault(
                [this](potr_packet *packet, const potr_internal_packet_session_hdr *, uint8_t *payload, uint8_t state,
                       uint32_t send_limit, uint8_t, uint32_t, uint32_t)
                {
                    states.push_back(state);
                    limits.push_back(send_limit);
                    memset(payload, 0, POTR_FLOW_CONTROL_PAYLOAD_SIZE);
                    payload[0] = state;
                    memset(packet, 0, POTR_PACKET_HEADER_SIZE);
                    packet->payload = payload;
                    packet->payload_size = cplat_hton16((uint16_t)POTR_FLOW_CONTROL_PAYLOAD_SIZE);
                    return POTR_OK;
                }); // [状態] - 状態と送出上限を記録し、封緘できる最小のパケットを組み立てて POTR_OK を返す。
        ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, _))
            .WillByDefault(
                [this](const potr_context *, potr_peer_id id) -> potr_internal_peer_context *
                {
                    if (id == 10U)
                    {
                        return peer10;
                    }
                    if (id == 11U)
                    {
                        return peer11;
                    }
                    return nullptr;
                }); // [状態] - ピア識別子 10 と 11 だけ存在するピアを返す。
        // [状態] - cplat_socket_get_receive_buffer_size() で、ソケットごとの buffer_sizes を返す (receive_buffer_query_fails が 1 なら失敗)。
        ON_CALL(mock_cplat, cplat_socket_get_receive_buffer_size(_, _, _))
            .WillByDefault([this](cplat_socket sock, size_t *size_out, cplat_error *)
                           { return fill_buffer_size((intptr_t)sock, size_out); });
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrFlowControlBufferTest.TearDown]
    void TearDown() override
    {
        potr_internal_flow_control_stop(&ctx);
        if (ctx.peers_mutex != nullptr)
        {
            cplat_local_lock_dispose(ctx.peers_mutex);
            ctx.peers_mutex = nullptr;
        }
        cplat_local_lock_dispose(ctx.send_window_mutex);
        ctx.send_window_mutex = nullptr;
        cplat_local_lock_dispose(ctx.callback_mutex);
        ctx.callback_mutex = nullptr;
        cplat_local_lock_dispose(peer10->send_window_mutex);
        cplat_local_lock_dispose(peer11->send_window_mutex);
        delete peer10;
        delete peer11;
    }
    // [サブ手順終了]

    // N:1 モードの構成にする。
    void enable_multi_peer(int peer_count)
    {
        ctx.is_multi_peer = 1;
        ctx.n_peers = peer_count;
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
        cplat_local_lock_create(&ctx.peers_mutex);
    }

    // multicast の受信者の構成にする。
    void enable_multicast_receiver()
    {
        ctx.service.type = POTR_TYPE_MULTICAST;
        ctx.role = POTR_ROLE_RECEIVER;
    }

    // on_received を呼び出す。N:1 モードでは呼び出し元の契約に従い peers_mutex を保持する。
    void received(potr_peer_id peer_id, uint32_t next_seq, int data_packet = 1, uint32_t session_id = kSenderSessionId)
    {
        if (ctx.is_multi_peer)
        {
            (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
        }
        potr_internal_flow_control_on_received(&ctx, peer_id, session_id, &sender_ts, next_seq, data_packet, 0U);
        if (ctx.is_multi_peer)
        {
            cplat_local_lock_unlock(ctx.peers_mutex);
        }
    }

    // admit を呼び出す (N:1 モード以外)。
    int admit(size_t size)
    {
        return potr_internal_flow_control_admit(&ctx, POTR_PEER_NA, kSenderSessionId, &sender_ts, size);
    }

    // 採用している送信者からの問い合わせを組み立てる。
    // receivers が空でない場合は、問い合わせる受信者のセッション識別子 (開始時刻は自身と同じ) を並べる。
    potr_packet make_query(std::vector<uint8_t> &payload, const std::vector<uint32_t> &receivers)
    {
        potr_packet pkt;
        payload.assign(1U, kQuery);
        if (!receivers.empty())
        {
            payload.push_back((uint8_t)receivers.size());
        }
        for (uint32_t receiver : receivers)
        {
            const size_t offset = payload.size();
            payload.resize(offset + POTR_IDENTITY_SIZE, 0U);
            payload[offset + POTR_IDENTITY_UTC_SEC_OFF + 7U] = (uint8_t)ctx.session_ts.tv_sec;
            payload[offset + POTR_IDENTITY_ID_OFF + 3U] = (uint8_t)receiver;
            payload[offset + POTR_IDENTITY_UTC_NSEC_OFF + 7U] = (uint8_t)ctx.session_ts.tv_nsec;
        }
        memset(&pkt, 0, sizeof(pkt));
        pkt.flags = POTR_FLAG_FLOW_CONTROL;
        pkt.session_id = kSenderSessionId;
        pkt.session_tv_sec = (int64_t)sender_ts.tv_sec;
        pkt.session_tv_nsec = (int32_t)sender_ts.tv_nsec;
        pkt.ack_num = 256U;
        pkt.payload = payload.data();
        pkt.payload_size = (uint16_t)payload.size();
        return pkt;
    }

    // 相手の window_size を反映する (N:1 モード以外)。
    void tell_window_size(uint32_t window_size)
    {
        potr_internal_flow_control_on_window_size(&ctx, POTR_PEER_NA, kSenderSessionId, &sender_ts, window_size);
    }

    // 送出の記録を消す。
    void clear_records()
    {
        states.clear();
        limits.clear();
        sendto_count = 0;
        destinations.clear();
    }
};

// 受信バッファーの幅を、既定の Linux と Windows の大きさ、割合の指定で求めることの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, receive_buffer_width_examples)
{
    // Arrange
    // Pre-Assert
    // Act
    // [手順] - 212992 [byte]、100%、max_payload 1376 で幅を求める。
    uint64_t width_linux = flow_receive_buffer_width((uint64_t)kLinuxDefaultBuffer, 100U, 1376U);
    // [手順] - 65536 [byte]、100%、max_payload 1376 で幅を求める。
    uint64_t width_windows = flow_receive_buffer_width((uint64_t)kWindowsDefaultBuffer, 100U, 1376U);
    // [手順] - 212992 [byte]、50%、max_payload 1376 で幅を求める。
    uint64_t width_half = flow_receive_buffer_width((uint64_t)kLinuxDefaultBuffer, 50U, 1376U);
    // [手順] - 212992 [byte]、100%、max_payload 100 で幅を求める。
    uint64_t width_small_payload = flow_receive_buffer_width((uint64_t)kLinuxDefaultBuffer, 100U, 100U);
    // Assert
    EXPECT_EQ(42U, width_linux);         // [確認_正常系] - 212992 ÷ (2 × (96 + 1376 + 16) + 2048) = 42 であること。
    EXPECT_EQ(13U, width_windows);       // [確認_正常系] - 65536 ÷ 5024 = 13 であること。
    EXPECT_EQ(21U, width_half);          // [確認_正常系] - 106496 ÷ 5024 = 21 であること。
    EXPECT_EQ(86U, width_small_payload); // [確認_正常系] - 212992 ÷ (2 × (96 + 100 + 16) + 2048) = 86 であること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// 容量が 0 の受信側が、資源を生成し、最初の通知と、範囲の半分を受信したときの更新を送出することの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, zero_capacity_receiver_notifies_first_and_updates)
{
    // Arrange
    // [状態] - 容量 0、OS の受信バッファー 212992 [byte] で start する (幅 41)。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    int actual_ret_admit =
        admit(1000000U);            // [手順] - 容量 0 の受信側で、1000000 [byte] を指定して admit() を呼び出す。
    received(POTR_PEER_NA, 10U, 0); // [手順] - 次に受信する通番 10 で、PING の受理として on_received を呼び出す。
    received(POTR_PEER_NA, 30U); // [手順] - 次に受信する通番 30 (範囲 41 のうち 20 を受信) で on_received を呼び出す。
    size_t count_at_30 = states.size();
    received(POTR_PEER_NA,
             31U); // [手順] - 次に受信する通番 31 (範囲の半分を超える 21 を受信) で on_received を呼び出す。
    // Assert
    EXPECT_NE(nullptr, ctx.flow_control); // [確認_正常系] - 容量 0 でも資源を生成すること。
    EXPECT_EQ(POTR_OK, actual_ret_admit); // [確認_正常系] - 占有量を数えず POTR_OK を返すこと。
    EXPECT_EQ(1U, count_at_30);           // [確認_正常系] - 範囲の半分に満たない間は更新しないこと。
    // [確認_正常系] - 最初の通知と更新がどちらも解除の状態であること。
    EXPECT_EQ((std::vector<uint8_t>{kResume, kResume}), states);
    EXPECT_EQ((std::vector<uint32_t>{51U, 72U}), limits); // [確認_正常系] - 送出上限が 10 + 41 と 31 + 41 であること。
    EXPECT_EQ(2, sendto_count);                           // [確認_正常系] - 2 回送出すること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// 容量が 0 の受信側は、相手が送出上限まで送り終えた時点で、抑制の要求ではなく更新を送出することの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, zero_capacity_receiver_updates_at_send_limit_without_request)
{
    // Arrange
    // [状態] - 容量 0、幅 41 で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(POTR_PEER_NA, 10U, 0); // [状態] - 次に受信する通番 10 で、送出上限 51 を知らせる。
    clear_records();
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 52U); // [手順] - 次に受信する通番 52 (送出上限以上) で on_received を呼び出す。
    potr_internal_flow_control_tick(
        &ctx, flow_test_monotonic_add_ms(now_at, 1000)); // [手順] - 再送周期より後の時刻で tick を呼び出す。
    // Assert
    // [確認_正常系] - 抑制の要求ではなく、解除の状態の更新を送出すること。
    EXPECT_EQ(std::vector<uint8_t>{kResume}, states);
    EXPECT_EQ(std::vector<uint32_t>{93U}, limits); // [確認_正常系] - 送出上限が 52 + 41 であること。
    EXPECT_EQ(1, sendto_count);                    // [確認_正常系] - tick で要求を再送しないこと。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// 容量を設定した受信側が、占有量による許可数と受信バッファーの幅の小さいほうを使うことの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, capacity_receiver_uses_smaller_allowance)
{
    // Arrange
    ctx.flow_control_config.capacity = 10000000U;
    // [状態] - 容量 10000000 (要求のしきい値 8000000、占有量 0 で許可数 5715)、幅 41 で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 10U, 0); // [手順] - 次に受信する通番 10 で、最初の通知を送出させる。
    int actual_ret_admit =
        admit(7999000U);           // [手順] - 7999000 [byte] を指定して admit() を呼び出す (占有量による許可数 1)。
    received(POTR_PEER_NA, 5U, 0); // [手順] - 次に受信する通番を 5 へ戻し、送出上限を知らせ直させる。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_admit); // [確認_正常系] - admit() の戻り値が POTR_OK であること。
    // [確認_正常系] - 送出上限が 10 + min(5715, 41) と 5 + min(1, 41) であること。
    EXPECT_EQ((std::vector<uint32_t>{51U, 6U}), limits);
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// 受信バッファーの幅の割合が 0 で容量も 0 の unicast 受信側が、大きさを取得せず、window_size だけで送出上限を知らせることの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, disabled_receive_buffer_uses_window_size_only)
{
    // Arrange
    // [状態] - unicast 受信者で容量 0、受信バッファーの幅の割合を 0、window_size を 256 にする。
    ctx.flow_control_config.receive_buffer_percent = 0U;
    ctx.flow_control_config.window_limited = 1U;
    // Pre-Assert
    // Act
    int actual_ret = potr_internal_flow_control_start(&ctx); // [手順] - start を呼び出す。
    tell_window_size(256U);                                  // [手順] - 相手の window_size の 256 を反映する。
    received(POTR_PEER_NA, 10U, 0);                          // [手順] - 次に受信する通番 10 で on_received を呼び出す。
    received(POTR_PEER_NA, 11U, 1); // [手順] - 同じセッションで 2 回目の on_received を呼び出す。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                   // [確認_正常系] - start が POTR_OK であること。
    EXPECT_EQ(0, receive_buffer_query_count);         // [確認_正常系] - OS の受信バッファーの大きさを取得しないこと。
    EXPECT_NE(nullptr, ctx.flow_control);             // [確認_正常系] - 送出上限を知らせるために資源を生成すること。
    EXPECT_EQ(std::vector<uint8_t>{kResume}, states); // [確認_正常系] - 状態「解除」を 1 回だけ送出すること。
    EXPECT_EQ(std::vector<uint32_t>{265U}, limits);   // [確認_正常系] - 送出上限が 10 + 255 であること。
    EXPECT_EQ(1, sendto_count);                       // [確認_正常系] - 1 回だけ送出すること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// OS の受信バッファーの大きさを取得できなかった場合に、受信バッファーの幅を使わず、window_size と容量による許可数を使うことの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, query_failure_does_not_use_receive_buffer)
{
    // Arrange
    // [状態] - cplat_socket_get_receive_buffer_size() を失敗させ、window_size を 256 にする。
    receive_buffer_query_fails = 1;
    ctx.flow_control_config.window_limited = 1U;
    // Pre-Assert
    // Act
    int actual_ret_zero = potr_internal_flow_control_start(&ctx); // [手順] - 容量 0 で start を呼び出す。
    tell_window_size(256U);
    received(POTR_PEER_NA, 10U, 0); // [手順] - 相手の window_size の 256 を反映し、on_received を呼び出す。
    std::vector<uint8_t> states_zero = states;
    std::vector<uint32_t> limits_zero = limits;
    potr_internal_flow_control_stop(&ctx);
    clear_records();
    ctx.flow_control_config.capacity = 100000U;
    int actual_ret_capacity = potr_internal_flow_control_start(&ctx); // [手順] - 容量 100000 で start を呼び出す。
    tell_window_size(256U);
    received(POTR_PEER_NA, 10U, 0); // [手順] - 相手の window_size の 256 を反映し、on_received を呼び出す。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_zero);                   // [確認_正常系] - 容量 0 の start が POTR_OK であること。
    EXPECT_EQ(std::vector<uint8_t>{kResume}, states_zero); // [確認_正常系] - 容量 0 でも解除の状態を送出すること。
    // [確認_正常系] - 容量 0 の送出上限が 10 + 255 であること。
    EXPECT_EQ(std::vector<uint32_t>{265U}, limits_zero);
    EXPECT_EQ(POTR_OK, actual_ret_capacity); // [確認_正常系] - 容量を設定した start が POTR_OK であること。
    // [確認_正常系] - 送出上限が 10 + 占有量による許可数 58 であること。
    EXPECT_EQ(std::vector<uint32_t>{68U}, limits);
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// 経路が複数ある場合に、最も小さい OS の受信バッファーの大きさを使うことの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, smallest_buffer_among_paths_is_used)
{
    // Arrange
    ctx.n_path = 2;
    buffer_sizes[0] = kLinuxDefaultBuffer;
    buffer_sizes[1] = kWindowsDefaultBuffer;
    // [状態] - 経路 2 本の OS の受信バッファーを 212992 と 65536 [byte] にして start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 10U, 0); // [手順] - 次に受信する通番 10 で on_received を呼び出す。
    // Assert
    EXPECT_EQ(2, receive_buffer_query_count);      // [確認_正常系] - 経路ごとに大きさを取得すること。
    EXPECT_EQ(std::vector<uint32_t>{22U}, limits); // [確認_正常系] - 送出上限が 10 + 12 (65536 の幅) であること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// N:1 サーバーで、受信バッファーの全体の幅を送信中のピア数で割り、送信中のピアがない場合は 1 として計算することの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, multi_peer_divides_width_by_peer_count)
{
    // Arrange
    enable_multi_peer(4);
    // [状態] - N:1 モードで接続中のピアを 4 つにして start する (全体の幅 41、送信中のピア 0)。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    received(10U, 10U, 0); // [手順] - ピア 10 について、PING の受理 (送信中にならない) で on_received を呼び出す。
    received(10U, 11U, 1); // [手順] - ピア 10 について、DATA の受理で送信中のピアを 1 にする。
    received(11U, 10U, 1); // [手順] - ピア 11 について、DATA の受理で送信中のピアを 2 にする。
    // Assert
    // [確認_正常系] - 送出上限が、送信中 0 の PING 時の 10 + 41 (51) と、送信中 2 の 10 + 41 ÷ 2 (30) であること。
    EXPECT_EQ((std::vector<uint32_t>{51U, 30U}), limits);
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// 受信報告に載せる送出上限と許可数の上限を、送信者を採用した後に返し、それ以外では返さないことの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, report_limit_after_adoption)
{
    // Arrange
    uint32_t limit_none = 99U;
    uint32_t max_none = 99U;
    uint32_t limit_adopted = 0U;
    uint32_t max_adopted = 0U;
    uint32_t limit_disabled = 99U;
    uint32_t max_disabled = 99U;
    int held_disabled = potr_internal_flow_control_report_limit(&ctx, &limit_disabled, &max_disabled);
    // [状態] - 資源を生成する前 (フロー制御パケットを送出しない受信側) に report_limit を呼び出す。
    // [状態] - 容量 0、幅 41 で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    int held_none = potr_internal_flow_control_report_limit(&ctx, &limit_none, &max_none);
    // [手順] - 送信者を採用する前に report_limit を呼び出す。
    received(POTR_PEER_NA, 10U, 0);
    int held_adopted = potr_internal_flow_control_report_limit(&ctx, &limit_adopted, &max_adopted);
    // [手順] - 次に受信する通番 10 で採用した後に report_limit を呼び出す。
    int held_null_limit = potr_internal_flow_control_report_limit(&ctx, nullptr, &max_none);
    // [手順] - send_limit、max_allowance、ctx を順に NULL にして report_limit を呼び出す。
    int held_null_max = potr_internal_flow_control_report_limit(&ctx, &limit_none, nullptr);
    int held_null_ctx = potr_internal_flow_control_report_limit(nullptr, &limit_none, &max_none);
    // Assert
    EXPECT_EQ(0, held_disabled);   // [確認_正常系] - 資源がない受信側では送出上限がないこと。
    EXPECT_EQ(0U, limit_disabled); // [確認_正常系] - 資源がない受信側で送出上限に 0 を格納すること。
    EXPECT_EQ(0U, max_disabled);   // [確認_正常系] - 資源がない受信側で許可数の上限に 0 を格納すること。
    EXPECT_EQ(0, held_none);       // [確認_正常系] - 採用前は送出上限がないこと。
    EXPECT_EQ(0U, max_none);       // [確認_正常系] - 採用前は許可数の上限が 0 であること。
    EXPECT_EQ(1, held_adopted);    // [確認_正常系] - 採用後は送出上限があること。
    EXPECT_EQ(51U, limit_adopted); // [確認_正常系] - 送出上限が 10 + 41 であること。
    EXPECT_EQ(41U, max_adopted);   // [確認_正常系] - 許可数の上限が幅 41 であること。
    EXPECT_EQ(0, held_null_limit); // [確認_異常系] - send_limit が NULL で 0 であること。
    EXPECT_EQ(0, held_null_max);   // [確認_異常系] - max_allowance が NULL で 0 であること。
    EXPECT_EQ(0, held_null_ctx);   // [確認_異常系] - ctx が NULL で 0 であること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// multicast と broadcast の受信者のどれもが、採用した時点で送出上限を知らせ、最初の更新を範囲の前半の中で送出することの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, shared_receiver_notifies_and_spreads_first_update)
{
    // Arrange
    // [状態] - 容量 0、幅 41 の受信者を、セッション識別子を変えて種別ごとに 200 個用意する。
    const potr_type types[2] = {POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST};
    std::vector<uint32_t> first_positions[2];
    int out_of_range_count = 0;
    int first_notice_count = 0;
    int early_update_count = 0;
    int second_update_count = 0;
    // Pre-Assert
    // Act
    // [手順] - 次に受信する通番 10 で採用し、1 個ずつ受信して、最初の更新と 2 回目の更新の位置を記録する。
    for (size_t t = 0U; t < 2U; t++)
    {
        ctx.service.type = types[t];
        for (uint32_t n = 0U; n < 200U; n++)
        {
            ctx.session_id = 0x1000U + n;
            clear_records();
            // [状態確認] - start の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
            received(POTR_PEER_NA, 10U, 0);
            first_notice_count += (limits == std::vector<uint32_t>{51U}) ? 1 : 0;
            uint32_t position = 0U;
            while (position < 41U && limits.size() < 2U)
            {
                position++;
                received(POTR_PEER_NA, 10U + position);
            }
            first_positions[t].push_back(position);
            out_of_range_count += (position < 1U || position > 20U) ? 1 : 0;
            for (uint32_t i = 1U; i <= 21U; i++)
            {
                received(POTR_PEER_NA, 10U + position + i);
                early_update_count += (i == 20U && limits.size() != 2U) ? 1 : 0;
            }
            second_update_count += (limits.size() == 3U) ? 1 : 0;
            potr_internal_flow_control_stop(&ctx);
        }
        std::sort(first_positions[t].begin(), first_positions[t].end());
        first_positions[t].erase(std::unique(first_positions[t].begin(), first_positions[t].end()),
                                 first_positions[t].end());
    }
    // Assert
    EXPECT_EQ(400, first_notice_count); // [確認_正常系] - 採用した時点で、どの受信者も送出上限 10 + 41 を知らせること。
    // [確認_正常系] - 最初の更新が、1 個目から範囲の半分の 20 個目までの間であること。
    EXPECT_EQ(0, out_of_range_count);
    // [確認_正常系] - multicast で、最初の更新の位置が 10 通り以上に分かれること。
    EXPECT_LE(10U, first_positions[0].size());
    // [確認_正常系] - broadcast で、最初の更新の位置が 10 通り以上に分かれること。
    EXPECT_LE(10U, first_positions[1].size());
    EXPECT_EQ(0, early_update_count); // [確認_正常系] - 2 回目の更新を、範囲の半分より前に送出しないこと。
    // [確認_正常系] - 2 回目の更新を、範囲の半分 (21 個) を受信した時点で送出すること。
    EXPECT_EQ(400, second_update_count);
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// multicast の受信者が、容量を設定していれば抑制の要求と解除を送出し、その後も更新を続けることの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, multicast_receiver_requests_resumes_and_updates)
{
    // Arrange
    enable_multicast_receiver();
    ctx.flow_control_config.capacity = 1000U;
    ctx.global.max_payload = 100U;
    // [状態] - multicast の受信者で、容量 1000、要求 80%、解除 60%、max_payload 100 で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(POTR_PEER_NA, 10U, 0); // [状態] - 次に受信する通番 10 で送信者を採用する (最初の送出上限 19)。
    // Pre-Assert
    // Act
    for (int i = 0; i < 9; i++)
    {
        admit(100U);
    }
    // [手順] - 100 [byte] を指定して admit() を 9 回呼び出す (占有量 900)。
    for (int i = 0; i < 4; i++)
    {
        potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 100U);
    }
    // [手順] - 100 [byte] を 4 回 release する (占有量 500)。
    received(POTR_PEER_NA, 40U); // [手順] - 次に受信する通番 40 (送出上限以上) で on_received を呼び出す。
    // Assert
    // [確認_正常系] - 最初の通知、抑制の要求、解除、更新の順に送出すること。
    EXPECT_EQ((std::vector<uint8_t>{kResume, kSuppress, kResume, kResume}), states);
    // [確認_正常系] - 送出上限が 10 + 9、10 + 0、10 + 4、40 + 4 であること。
    EXPECT_EQ((std::vector<uint32_t>{19U, 10U, 14U, 44U}), limits);
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// multicast と broadcast の受信者が、自身を載せた問い合わせのたびにその時点の状態と送出上限を 1 回送出し、自身のない問い合わせには応答しないことの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, shared_receiver_answers_only_addressed_query)
{
    // Arrange
    // [状態] - 容量 1000 (要求 80%)、max_payload 100 (許可数 9) の受信者とする。
    const potr_type types[2] = {POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST};
    std::vector<uint8_t> included_payload;
    std::vector<uint8_t> excluded_payload;
    std::vector<uint8_t> plain_payload;
    size_t count_excluded[2] = {};
    std::vector<uint8_t> actual_states[2];
    std::vector<uint32_t> actual_limits[2];
    ctx.flow_control_config.capacity = 1000U;
    ctx.global.max_payload = 100U;
    // Pre-Assert
    // Act
    // [手順] - 自身のない問い合わせ 2 種類、自身を載せた問い合わせ 2 回、抑制の要求の発生、自身を載せた問い合わせの順に行う。
    for (size_t t = 0U; t < 2U; t++)
    {
        ctx.service.type = types[t];
        // [状態確認] - start の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
        received(POTR_PEER_NA, 10U, 0);
        clear_records();
        potr_packet included = make_query(included_payload, {0x99U, kOwnSessionId});
        potr_packet excluded = make_query(excluded_payload, {0x99U, 0x98U});
        potr_packet plain = make_query(plain_payload, {});
        potr_internal_flow_control_on_packet(&ctx, nullptr, &excluded);
        potr_internal_flow_control_on_packet(&ctx, nullptr, &plain);
        count_excluded[t] = states.size();
        potr_internal_flow_control_on_packet(&ctx, nullptr, &included);
        potr_internal_flow_control_on_packet(&ctx, nullptr, &included);
        admit(850U);
        potr_internal_flow_control_on_packet(&ctx, nullptr, &included);
        actual_states[t] = states;
        actual_limits[t] = limits;
        potr_internal_flow_control_stop(&ctx);
    }
    // Assert
    for (size_t t = 0U; t < 2U; t++)
    {
        EXPECT_EQ(0U, count_excluded[t]); // [確認_異常系 回数=2] - 自身のない問い合わせには応答しないこと。
        // [確認_正常系 回数=2] - 問い合わせのたびに 1 回応答し、抑制の要求中は抑制の要求で応答すること。
        EXPECT_EQ((std::vector<uint8_t>{kResume, kResume, kSuppress, kSuppress}), actual_states[t]);
        // [確認_正常系 回数=2] - 送出上限が 10 + 9 と、抑制の要求中の 10 + 0 であること。
        EXPECT_EQ((std::vector<uint32_t>{19U, 19U, 10U, 10U}), actual_limits[t]);
    }
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// multicast と broadcast の受信者が、容量も受信バッファーの幅も使わない構成で、「上限なし」ではなく window_size による送出上限を知らせることの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, multicast_and_broadcast_receivers_do_not_send_unlimited)
{
    // Arrange
    // [状態] - 容量 0、受信バッファーの幅の割合 0、window_size 256 の受信者とする。
    const potr_type types[2] = {POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST};
    std::vector<uint8_t> actual_states[2];
    std::vector<uint32_t> actual_limits[2];
    ctx.flow_control_config.receive_buffer_percent = 0U;
    ctx.flow_control_config.window_limited = 1U;
    // Pre-Assert
    // Act
    // [手順] - 相手の window_size の 64 を反映し、次に受信する通番 10 で on_received を呼び出す。
    for (size_t t = 0U; t < 2U; t++)
    {
        ctx.service.type = types[t];
        clear_records();
        // [状態確認] - start の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
        tell_window_size(64U);
        received(POTR_PEER_NA, 10U, 0);
        actual_states[t] = states;
        actual_limits[t] = limits;
        potr_internal_flow_control_stop(&ctx);
    }
    // Assert
    for (size_t t = 0U; t < 2U; t++)
    {
        // [確認_正常系 回数=2] - 状態「解除」を 1 回送出すること。
        EXPECT_EQ(std::vector<uint8_t>{kResume}, actual_states[t]);
        // [確認_正常系 回数=2] - 送出上限が 10 + 63 であること。
        EXPECT_EQ(std::vector<uint32_t>{73U}, actual_limits[t]);
    }
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// 問い合わせに対して、解除と抑制の要求の 2 通りの状態と送出上限を 1 回返送することの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, query_responds_with_resume_and_suppress)
{
    // Arrange
    uint8_t query_payload[POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE] = {kQuery};
    potr_packet query = {};
    query.flags = POTR_FLAG_FLOW_CONTROL;
    query.session_id = 1U;
    query.session_tv_sec = (int64_t)sender_ts.tv_sec;
    query.session_tv_nsec = (int32_t)sender_ts.tv_nsec;
    query.payload = query_payload;
    query.payload_size = POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE;
    ctx.peer_session_known = 1;
    ctx.peer_session_id = 1U;
    ctx.peer_session_ts = sender_ts;
    ctx.flow_control_config.capacity = 1000U;
    ctx.flow_control_config.suppress_percent = 80U;
    ctx.flow_control_config.resume_percent = 50U;
    ctx.flow_control_config.receive_buffer_percent = 0U;
    ctx.global.max_payload = 100U;
    // [状態確認] - potr_internal_flow_control_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(POTR_PEER_NA, 20U, 0); // [状態] - 容量 1000、要求なし、次に受信する通番 20 の状態にする (許可数 9)。
    clear_records();
    // Pre-Assert
    // Act
    potr_internal_flow_control_on_packet(&ctx, nullptr, &query); // [手順] - 要求なしの状態で問い合わせを受ける。
    std::vector<uint8_t> states_resume = states;
    std::vector<uint32_t> limits_resume = limits;
    // [手順] - 要求のしきい値 (800) を超えて抑制の要求中へ遷移させる。
    // [状態確認] - admit() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, admit(850U));
    clear_records();
    potr_internal_flow_control_on_packet(&ctx, nullptr, &query); // [手順] - 抑制の要求中の状態で問い合わせを受ける。
    // Assert
    EXPECT_EQ(std::vector<uint8_t>{kResume}, states_resume); // [確認_正常系] - 要求なしの応答が状態「解除」であること。
    // [確認_正常系] - 要求なしの送出上限が 20 + 9 = 29 であること。
    EXPECT_EQ(std::vector<uint32_t>{29U}, limits_resume);
    // [確認_正常系] - 抑制の要求中の応答が状態「抑制の要求」であること。
    EXPECT_EQ(std::vector<uint8_t>{kSuppress}, states);
    // [確認_正常系] - 抑制の要求中の送出上限が 20 + 0 = 20 であること。
    EXPECT_EQ(std::vector<uint32_t>{20U}, limits);
    EXPECT_EQ(1, sendto_count); // [確認_正常系] - 応答を 1 回送出すること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// 問い合わせに対して、要求なしの状態で解除と送出上限を 1 回返送し、採用していないセッションの問い合わせを受理しないことの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, query_responds_resume_and_ignores_other_sessions)
{
    // Arrange
    uint8_t query_payload[POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE] = {kQuery};
    potr_packet adopted = {};
    potr_packet other_id = {};
    potr_packet other_ts = {};
    adopted.flags = POTR_FLAG_FLOW_CONTROL;
    adopted.session_id = 1U;
    adopted.session_tv_sec = (int64_t)sender_ts.tv_sec;
    adopted.session_tv_nsec = (int32_t)sender_ts.tv_nsec;
    adopted.payload = query_payload;
    adopted.payload_size = POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE;
    other_id = adopted;
    other_id.session_id = 2U;
    other_ts = adopted;
    other_ts.session_tv_nsec = (int32_t)sender_ts.tv_nsec + 1;
    // [状態確認] - potr_internal_flow_control_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(POTR_PEER_NA, 10U, 0); // [状態] - 幅 41、次に受信する通番 10 で採用する (送出上限 51)。
    clear_records();
    // Pre-Assert
    // Act
    ctx.peer_session_known = 0;
    potr_internal_flow_control_on_packet(&ctx, nullptr,
                                         &adopted); // [手順] - 相手セッション未採用の状態で問い合わせを受ける。
    ctx.peer_session_known = 1;
    ctx.peer_session_id = 1U;
    ctx.peer_session_ts = sender_ts;
    potr_internal_flow_control_on_packet(&ctx, nullptr, &other_id); // [手順] - session_id が異なる問い合わせを受ける。
    potr_internal_flow_control_on_packet(&ctx, nullptr, &other_ts); // [手順] - session_ts が異なる問い合わせを受ける。
    size_t count_before_adopted = states.size();
    potr_internal_flow_control_on_packet(&ctx, nullptr,
                                         &adopted); // [手順] - 採用しているセッションからの問い合わせを受ける。
    // Assert
    EXPECT_EQ(0U, count_before_adopted); // [確認_異常系] - 未採用および他セッションの問い合わせには応答しないこと。
    // [確認_正常系] - 採用しているセッションには状態「解除」で応答すること。
    EXPECT_EQ(std::vector<uint8_t>{kResume}, states);
    EXPECT_EQ(std::vector<uint32_t>{51U}, limits); // [確認_正常系] - 送出上限が 10 + 41 = 51 であること。
    EXPECT_EQ(1, sendto_count);                    // [確認_正常系] - 1 回だけ送出すること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// TCP の送信側が「上限なし」を受けると、保持していた送出上限だけを解除し、解除の後は抑制しないことの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, sender_clears_limit_on_unlimited)
{
    // Arrange
    // [状態] - 解除で送出上限 10 を保持し、次の通番 10 で送出上限に達した状態にする。
    uint8_t resume_payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {kResume, 0U, 0U, 0U, 10U, 0U};
    uint8_t unlimited_payload[POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE] = {kUnlimited, 0U, 0U, 0U, 0U};
    potr_packet resume_pkt = {};
    potr_packet unlimited_pkt = {};
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.send_window.next_seq = 10U;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    resume_pkt.flags = POTR_FLAG_FLOW_CONTROL;
    resume_pkt.payload = resume_payload;
    resume_pkt.payload_size = POTR_FLOW_CONTROL_PAYLOAD_SIZE;
    unlimited_pkt.flags = POTR_FLAG_FLOW_CONTROL;
    unlimited_pkt.payload = unlimited_payload;
    unlimited_pkt.payload_size = POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE;
    potr_internal_flow_control_on_packet(&ctx, nullptr, &resume_pkt);
    // Pre-Assert
    // Act
    cplat_timespan wait_span = flow_test_timespan_from_ms(0);
    uint32_t allowance = 0U;
    int suppressed_before = potr_internal_flow_control_suppressed(&ctx, now_at, &wait_span, &allowance);
    // [手順] - 「上限なし」を受ける前に、抑制の判定を行う。
    potr_internal_flow_control_on_packet(&ctx, nullptr, &unlimited_pkt); // [手順] - 状態「上限なし」を受ける。
    // [手順] - 「上限なし」を受けた後に、抑制の判定を行う。
    int suppressed = potr_internal_flow_control_suppressed(&ctx, now_at, &wait_span, &allowance);
    // Assert
    // [確認_正常系] - 送出上限の状態が「上限なし (通知済み)」になること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNLIMITED, cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE));
    // [確認_正常系] - 抑制の要求がないまま変わらないこと。
    EXPECT_EQ(0U, flow_test_optional_to_ms(flow_test_atomic_optional_time_load(&ctx.flow_request_expire_at)));
    EXPECT_EQ(1, suppressed_before);  // [確認_正常系] - 「上限なし」を受ける前は、送出上限によって抑制すること。
    EXPECT_EQ(0, suppressed);         // [確認_正常系] - 「上限なし」を受けた後は、抑制しないこと。
    EXPECT_EQ(UINT32_MAX, allowance); // [確認_正常系] - 送出可能数が UINT32_MAX であること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// 受信側が最後の DATA 受理から有効期限の半分以上途切れた後の DATA で更新を送出し、未満および TCP では送出しないことの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, receiver_updates_after_half_lifetime_idle_gap)
{
    // Arrange
    // [状態] - unicast 受信者、幅 41、有効期限 1000 [ms] (半分は 500 [ms]) で start する。
    // [状態確認] - potr_internal_flow_control_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    now_at = flow_test_monotonic_from_ms(1000U);
    received(POTR_PEER_NA, 10U, 1); // [状態] - 時刻 1000 に初回 DATA を受理する (送出上限 51 を初回送出)。
    clear_records();
    // Pre-Assert
    // Act
    now_at = flow_test_monotonic_from_ms(1499U);
    received(POTR_PEER_NA, 11U, 1); // [手順] - 半分未満 (499 [ms] 後) に次の DATA を受理する。
    size_t count_before_half = states.size();
    now_at = flow_test_monotonic_from_ms(1999U);
    received(POTR_PEER_NA, 12U, 1); // [手順] - 前回受理 (1499) からちょうど 500 [ms] 後に DATA を受理する。
    std::vector<uint8_t> udp_states = states;
    std::vector<uint32_t> udp_limits = limits;
    potr_internal_flow_control_stop(&ctx);
    clear_records();
    ctx.service.type = POTR_TYPE_TCP;
    ctx.flow_control_config.capacity = 100000U;
    ctx.flow_control_config.receive_buffer_percent = 0U;
    ctx.tcp_conn_fd[0] = 5;
    cplat_local_lock_create(&ctx.tcp_send_mutex[0]);
    ON_CALL(mock_porter, potr_internal_tcp_send_all_locked(_, _, _, _, _, _))
        .WillByDefault(Return(
            POTR_OK)); // [状態] - potr_internal_tcp_send_all_locked() から POTR_OK を返すように既定動作を設定する。
    // [状態確認] - potr_internal_flow_control_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // [手順] - TCP 受信側では有効期限の半分以上たっても途中更新を送出しないことを確認する。
    now_at = flow_test_monotonic_from_ms(1000U);
    received(POTR_PEER_NA, 10U, 1);
    clear_records();
    now_at = flow_test_monotonic_from_ms(2000U);
    received(POTR_PEER_NA, 11U, 1);
    size_t tcp_count = states.size();
    cplat_local_lock_dispose(ctx.tcp_send_mutex[0]);
    ctx.tcp_send_mutex[0] = nullptr;
    // Assert
    EXPECT_EQ(0U, count_before_half); // [確認_正常系] - 半分未満 (499 [ms]) では更新を送出しないこと。
    // [確認_正常系] - ちょうど半分 (500 [ms]) で更新を送出すること。
    EXPECT_EQ(std::vector<uint8_t>{kResume}, udp_states);
    EXPECT_EQ(std::vector<uint32_t>{53U}, udp_limits); // [確認_正常系] - 送出上限が 12 + 41 = 53 であること。
    EXPECT_EQ(0U, tcp_count);                          // [確認_正常系] - TCP では途絶による更新を送出しないこと。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// コンテキストの flow_receive_buffer_width が開始と終了に追従することの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, context_width_tracks_flow_control)
{
    // Arrange
    enable_multicast_receiver();
    // [状態] - multicast 受信者で Linux 既定の受信バッファー (幅 41) で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    uint32_t width_after_start = ctx.flow_receive_buffer_width;
    // Pre-Assert
    // Act
    potr_internal_flow_control_stop(&ctx); // [手順] - stop を呼び出す。
    // Assert
    EXPECT_EQ(41U, width_after_start);            // [確認_正常系] - 開始後に幅 41 が設定されること。
    EXPECT_EQ(0U, ctx.flow_receive_buffer_width); // [確認_正常系] - stop 後に幅が 0 に戻ること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// 許可数の上限が、幅だけ・容量だけ・両方・どちらもなしの各構成で仕様どおり決まり、占有量が変わっても変わらないことの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, report_limit_max_allowance_by_configuration_and_occupancy)
{
    // Arrange
    // [状態] - 構成を順に切り替えて potr_internal_flow_control_report_limit() の出力を採取する。
    uint32_t limit_width_only = 0U;
    uint32_t max_width_only = 0U;
    uint32_t limit_cap_only = 0U;
    uint32_t max_cap_only = 0U;
    uint32_t limit_mid_occ = 0U;
    uint32_t max_mid_occ = 0U;
    uint32_t limit_high_occ = 0U;
    uint32_t max_high_occ = 0U;
    uint32_t limit_refused = 99U;
    uint32_t max_refused = 99U;
    uint32_t limit_both_cap_smaller = 0U;
    uint32_t max_both_cap_smaller = 0U;
    uint32_t limit_both_width_smaller = 0U;
    uint32_t max_both_width_smaller = 0U;
    uint32_t limit_neither = 99U;
    uint32_t max_neither = 99U;
    // Pre-Assert
    // Act
    // 1. 幅だけ (容量 0、OS の受信バッファー幅 41)
    // [状態確認] - potr_internal_flow_control_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // [手順] - 幅だけの構成で採用後に report_limit を呼ぶ。
    received(POTR_PEER_NA, 10U, 0);
    int held_width_only = potr_internal_flow_control_report_limit(&ctx, &limit_width_only, &max_width_only);
    potr_internal_flow_control_stop(&ctx);

    // 2. 容量だけ (容量 10000、要求 80% = 8000、max_payload 1400 -> 最大許可数 8000 ÷ 1400 + 1 = 6)
    ctx.flow_control_config.capacity = 10000U;
    ctx.flow_control_config.receive_buffer_percent = 0U;
    // [状態確認] - potr_internal_flow_control_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // [手順] - 容量だけの構成で、占有量 0・5000・8500 (しきい値超過)・容量超過 (refused) の順に report_limit を呼ぶ。
    received(POTR_PEER_NA, 10U, 0);
    int held_cap_only = potr_internal_flow_control_report_limit(&ctx, &limit_cap_only, &max_cap_only);
    int ret_admit_mid = potr_internal_flow_control_admit(&ctx, POTR_PEER_NA, kSenderSessionId, &sender_ts, 5000U);
    int held_mid_occ = potr_internal_flow_control_report_limit(&ctx, &limit_mid_occ, &max_mid_occ);
    int ret_admit_high = potr_internal_flow_control_admit(&ctx, POTR_PEER_NA, kSenderSessionId, &sender_ts, 3500U);
    int held_high_occ = potr_internal_flow_control_report_limit(&ctx, &limit_high_occ, &max_high_occ);
    int ret_admit_over = potr_internal_flow_control_admit(&ctx, POTR_PEER_NA, kSenderSessionId, &sender_ts, 2000U);
    int held_refused = potr_internal_flow_control_report_limit(&ctx, &limit_refused, &max_refused);
    potr_internal_flow_control_stop(&ctx);

    // 3. 両方 (幅 41、容量から決まる最大許可数 6 -> 小さいほうの 6)
    ctx.flow_control_config.capacity = 10000U;
    ctx.flow_control_config.receive_buffer_percent = 100U;
    // [状態確認] - potr_internal_flow_control_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // [手順] - 両方ありで容量側が小さい構成で report_limit を呼ぶ。
    received(POTR_PEER_NA, 10U, 0);
    int held_both_cap_smaller =
        potr_internal_flow_control_report_limit(&ctx, &limit_both_cap_smaller, &max_both_cap_smaller);
    potr_internal_flow_control_stop(&ctx);

    // 4. 両方 (幅 41、容量 200000 -> 要求 160000 -> 最大許可数 115 -> 小さいほうの 41)
    ctx.flow_control_config.capacity = 200000U;
    ctx.flow_control_config.receive_buffer_percent = 100U;
    // [状態確認] - potr_internal_flow_control_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // [手順] - 両方ありで幅側が小さい構成で report_limit を呼ぶ。
    received(POTR_PEER_NA, 10U, 0);
    int held_both_width_smaller =
        potr_internal_flow_control_report_limit(&ctx, &limit_both_width_smaller, &max_both_width_smaller);
    potr_internal_flow_control_stop(&ctx);

    // 5. どちらもなし (容量 0、幅の割合 0 -> 上限なしモード)
    ctx.flow_control_config.capacity = 0U;
    ctx.flow_control_config.receive_buffer_percent = 0U;
    // [状態確認] - potr_internal_flow_control_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // [手順] - どちらもなしの構成で report_limit を呼ぶ。
    received(POTR_PEER_NA, 10U, 0);
    int held_neither = potr_internal_flow_control_report_limit(&ctx, &limit_neither, &max_neither);
    potr_internal_flow_control_stop(&ctx);

    // Assert
    EXPECT_EQ(1, held_width_only);      // [確認_正常系] - 幅だけで送出上限ありになること。
    EXPECT_EQ(51U, limit_width_only);   // [確認_正常系] - 幅だけで送出上限が 10 + 41 であること。
    EXPECT_EQ(41U, max_width_only);     // [確認_正常系] - 幅だけで許可数の上限が 41 であること。
    EXPECT_EQ(1, held_cap_only);        // [確認_正常系] - 容量だけで送出上限ありになること。
    EXPECT_EQ(16U, limit_cap_only);     // [確認_正常系] - 容量だけで占有量 0 の送出上限が 10 + 6 であること。
    EXPECT_EQ(6U, max_cap_only);        // [確認_正常系] - 容量だけで許可数の上限が 6 であること。
    EXPECT_EQ(POTR_OK, ret_admit_mid);  // [確認_正常系] - 占有量 5000 の加算が成功すること。
    EXPECT_EQ(1, held_mid_occ);         // [確認_正常系] - 占有量 5000 でも送出上限ありになること。
    EXPECT_EQ(13U, limit_mid_occ);      // [確認_正常系] - 占有量 5000 で送出上限が 10 + 3 に減ること。
    EXPECT_EQ(6U, max_mid_occ);         // [確認_正常系] - 占有量 5000 でも許可数の上限が 6 のままであること。
    EXPECT_EQ(POTR_OK, ret_admit_high); // [確認_正常系] - 占有量 8500 の加算が成功すること。
    EXPECT_EQ(1, held_high_occ);        // [確認_正常系] - しきい値超過でも送出上限ありになること。
    EXPECT_EQ(10U, limit_high_occ); // [確認_正常系] - しきい値超過で許可数 0 (送出上限 = next_seq = 10) になること。
    EXPECT_EQ(6U, max_high_occ);    // [確認_正常系] - 許可数 0 の間も許可数の上限が 6 のままであること。
    EXPECT_EQ(POTR_ERR_FULL, ret_admit_over); // [確認_正常系] - 容量超過で POTR_ERR_FULL になること。
    EXPECT_EQ(0, held_refused);               // [確認_正常系] - 容量超過 (refused) で送出上限なしになること。
    EXPECT_EQ(0U, limit_refused);             // [確認_正常系] - 容量超過で送出上限が 0 になること。
    EXPECT_EQ(0U, max_refused);               // [確認_正常系] - 容量超過で許可数の上限が 0 になること。
    EXPECT_EQ(1, held_both_cap_smaller);      // [確認_正常系] - 両方あり (容量側が小) で送出上限ありになること。
    EXPECT_EQ(16U, limit_both_cap_smaller);   // [確認_正常系] - 両方あり (容量側が小) で送出上限が 10 + 6 であること。
    EXPECT_EQ(6U, max_both_cap_smaller);      // [確認_正常系] - 両方あり (容量側が小) で許可数の上限が 6 であること。
    EXPECT_EQ(1, held_both_width_smaller);    // [確認_正常系] - 両方あり (幅側が小) で送出上限ありになること。
    EXPECT_EQ(51U, limit_both_width_smaller); // [確認_正常系] - 両方あり (幅側が小) で送出上限が 10 + 41 であること。
    EXPECT_EQ(41U, max_both_width_smaller);   // [確認_正常系] - 両方あり (幅側が小) で許可数の上限が 41 であること。
    EXPECT_EQ(0, held_neither);               // [確認_正常系] - どちらもなしで送出上限なしになること。
    EXPECT_EQ(0U, limit_neither);             // [確認_正常系] - どちらもなしで送出上限が 0 になること。
    EXPECT_EQ(0U, max_neither);               // [確認_正常系] - どちらもなしで許可数の上限が 0 になること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// multicast と broadcast の送信者が、受信者の送出上限で止まっている間だけ 10 [ms] から 2 倍ずつ
// (上限 flow_control_request_interval) で問い合わせを送出し、抑制の要求だけや解除後は送出せず間隔を戻すことの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, multicast_stalled_queries_with_backoff_and_resets)
{
    // Arrange
    // [状態] - multicast 送信者、再送周期 200 [ms] とする。
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.role = POTR_ROLE_SENDER;
    ctx.n_path = 1;
    ctx.flow_control_config.request_interval = flow_test_timespan_from_ms(200);
    ctx.flow_control_config.request_lifetime = flow_test_timespan_from_ms(1000);
    cplat_atomic_store_i32(&ctx.flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
    int mock_suppressed = 1;
    int mock_limit_stalled = 1;
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    uint32_t allowance = 0U;
    std::vector<size_t> built_counts;
    ON_CALL(mock_porter, potr_internal_receiver_flow_suppressed(_, _, _, _, _, _))
        .WillByDefault(
            [&](potr_context *c, cplat_monotonic_time t, uint32_t, size_t *tracked,
                potr_internal_optional_monotonic_time *until_at, uint32_t *) -> int
            {
                *tracked = 1U;
                *until_at = mock_suppressed
                                ? potr_internal_optional_monotonic_time_some(flow_test_monotonic_add_ms(t, 1000))
                                : potr_internal_optional_monotonic_time_none();
                c->flow_receiver_limit_stalled = mock_limit_stalled;
                return mock_suppressed;
            }); // [状態] - 受信者管理表の判定結果 (送出上限停止、抑制要求のみ、解除) を制御する。
    ON_CALL(mock_porter, potr_internal_receiver_query_list(_, _, _, _, _))
        .WillByDefault(
            [](const potr_context *, cplat_monotonic_time, uint32_t, potr_internal_packet_session_hdr *list,
               size_t) -> size_t
            {
                list[0] = {};
                list[0].session_id = 1U;
                return 1U;
            }); // [状態] - 問い合わせに載せる受信者 1 個を返す。
    ON_CALL(mock_porter, potr_internal_packet_build_flow_control_query(_, _, _, _, _, _, _))
        .WillByDefault(
            [&](potr_packet *packet, const potr_internal_packet_session_hdr *, uint8_t *payload, uint32_t, uint32_t,
                const potr_internal_packet_session_hdr *, size_t count)
            {
                built_counts.push_back(count);
                memset(packet, 0, POTR_PACKET_HEADER_SIZE);
                payload[0] = kQuery;
                packet->payload = payload;
                packet->payload_size = cplat_hton16((uint16_t)1U);
                return POTR_OK;
            }); // [状態] - 問い合わせの組み立て回数と受信者の数を記録する。
    // Pre-Assert
    // Act
    int sup_0 = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span, &allowance);
    cplat_timespan wait_0 = wait_span;
    int sent_0 = sendto_count;
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1009U), &wait_span, &allowance);
    int sent_9 = sendto_count;
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1010U), &wait_span, &allowance);
    cplat_timespan wait_10 = wait_span;
    int sent_10 = sendto_count;
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1029U), &wait_span, &allowance);
    int sent_29 = sendto_count;
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1030U), &wait_span, &allowance);
    cplat_timespan wait_30 = wait_span;
    int sent_30 = sendto_count;
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1070U), &wait_span, &allowance);
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1150U), &wait_span, &allowance);
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1310U), &wait_span, &allowance);
    int sent_before_cap = sendto_count;
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1509U), &wait_span, &allowance);
    int sent_cap_before = sendto_count;
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1510U), &wait_span, &allowance);
    int sent_cap = sendto_count;
    // [手順] - 送出上限で止まり続け、10, 20, 40, 80, 160, 200 [ms] (上限) で問い合わせを送出することを確認する。
    mock_limit_stalled = 0;
    int sup_suppress_only =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1600U), &wait_span, &allowance);
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1800U), &wait_span, &allowance);
    int sent_suppress_only = sendto_count;
    // [手順] - 抑制の要求だけで止まっている状態に切り替え、同じ間隔で送出し続けることを確認する。
    mock_limit_stalled = 1;
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2000U), &wait_span, &allowance);
    cplat_timespan wait_after_switch = wait_span;
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2010U), &wait_span, &allowance);
    int sent_after_switch = sendto_count;
    // [手順] - 止まったまま、止まる理由が送出上限に変わっても、間隔が変わらないことを確認する。
    mock_suppressed = 0;
    // [手順] - 停止解除後に間隔が元に戻ることと、broadcast でも同様に 10 [ms] 後に送出することを確認する。
    mock_limit_stalled = 0;
    int sup_open =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2015U), &wait_span, &allowance);
    mock_suppressed = 1;
    mock_limit_stalled = 1;
    ctx.service.type = POTR_TYPE_BROADCAST;
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2100U), &wait_span, &allowance);
    cplat_timespan wait_broadcast = wait_span;
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2110U), &wait_span, &allowance);
    int sent_broadcast = sendto_count;
    // Assert
    EXPECT_EQ(1, sup_0);                              // [確認_正常系] - 送出上限で抑制を返すこと。
    EXPECT_EQ(10, flow_test_timespan_to_ms(wait_0));  // [確認_正常系] - 最初の問い合わせまでの 10 [ms] を返すこと。
    EXPECT_EQ(0, sent_0);                             // [確認_正常系] - 止まった直後は送出しないこと。
    EXPECT_EQ(0, sent_9);                             // [確認_正常系] - 10 [ms] 未満では送出しないこと。
    EXPECT_EQ(1, sent_10);                            // [確認_正常系] - 10 [ms] 後に 1 回目の問い合わせを送出すること。
    EXPECT_EQ(20, flow_test_timespan_to_ms(wait_10)); // [確認_正常系] - 次の間隔が 2 倍の 20 [ms] になること。
    EXPECT_EQ(1, sent_29);                            // [確認_正常系] - 20 [ms] 未満では 2 回目を送出しないこと。
    EXPECT_EQ(2, sent_30);                            // [確認_正常系] - さらに 20 [ms] 後に 2 回目を送出すること。
    EXPECT_EQ(40, flow_test_timespan_to_ms(wait_30)); // [確認_正常系] - 次の間隔が 40 [ms] になること。
    EXPECT_EQ(5, sent_before_cap);                    // [確認_正常系] - 40, 80, 160 [ms] 後に計 5 回送出すること。
    EXPECT_EQ(5, sent_cap_before);                    // [確認_正常系] - 上限 200 [ms] 未満では 6 回目を送出しないこと。
    EXPECT_EQ(6, sent_cap);                           // [確認_正常系] - 上限 200 [ms] 後に 6 回目を送出すること。
    EXPECT_EQ(1, sup_suppress_only);                  // [確認_正常系] - 抑制の要求だけでも抑制を返すこと。
    EXPECT_EQ(7, sent_suppress_only); // [確認_正常系] - 抑制の要求だけでも、200 [ms] 後に 7 回目を送出すること。
    // [確認_正常系] - 止まる理由が変わっても間隔を戻さず、確認し直すまでの上限 50 [ms] を返すこと。
    EXPECT_EQ(50, flow_test_timespan_to_ms(wait_after_switch));
    EXPECT_EQ(8, sent_after_switch); // [確認_正常系] - 7 回目の 200 [ms] 後に 8 回目を送出すること。
    EXPECT_EQ(0, sup_open);          // [確認_正常系] - 停止解除時は 0 を返すこと。
    // [確認_正常系] - broadcast でも再停止時は 10 [ms] に戻ること。
    EXPECT_EQ(10, flow_test_timespan_to_ms(wait_broadcast));
    EXPECT_EQ(9, sent_broadcast);       // [確認_正常系] - broadcast でも 10 [ms] 後に問い合わせを送出すること。
    EXPECT_EQ(9U, built_counts.size()); // [確認_正常系] - 受信者 1 個の問い合わせを 9 回組み立てること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// 相手の値が変わると、受信バッファーの幅と占有量による許可数を求め直し、次の更新から使うことの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, payload_limit_change_updates_width_and_occupancy_allowance)
{
    // Arrange
    uint32_t limit = 0U;
    uint32_t max_occupancy = 0U;
    uint32_t max_occupancy_before = 0U;
    ctx.role = POTR_ROLE_RECEIVER;
    // [状態] - 自局の上限が 1,400 の unicast の受信者を、相手の値が分からない状態で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    const uint32_t width_unknown = ctx.flow_receive_buffer_width;
    received(POTR_PEER_NA, 10U, 0); // [状態] - 次に受信する通番 10 で、最初の送出上限を知らせる。

    // Pre-Assert

    // Act
    cplat_atomic_store_u32(&ctx.peer_payload_limit, 576U, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_flow_control_on_payload_limit(&ctx, nullptr); // [手順] - 相手の値を 576 にして反映する。
    const uint32_t width_small = ctx.flow_receive_buffer_width;
    const size_t notified_by_change = limits.size();
    received(POTR_PEER_NA, 40U, 1); // [手順] - 次に受信する通番 40 まで受信を進める。
    cplat_atomic_store_u32(&ctx.peer_payload_limit, 9000U, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_flow_control_on_payload_limit(
        &ctx, nullptr); // [手順] - 相手の値を、自局の上限より大きい 9,000 にして反映する。
    const uint32_t width_large = ctx.flow_receive_buffer_width;
    potr_internal_flow_control_stop(&ctx);
    ctx.flow_control_config.capacity = 10000U;
    ctx.flow_control_config.receive_buffer_percent = 0U;
    cplat_atomic_store_u32(&ctx.peer_payload_limit, 0U, CPLAT_MEMORY_ORDER_RELEASE);
    // [手順] - 容量 10,000 (要求のしきい値 8,000) だけを使う構成で、相手の値が分からない状態で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(POTR_PEER_NA, 10U, 0);
    (void)potr_internal_flow_control_report_limit(&ctx, &limit, &max_occupancy_before);
    cplat_atomic_store_u32(&ctx.peer_payload_limit, 576U, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_flow_control_on_payload_limit(&ctx, nullptr); // [手順] - 相手の値を 576 にして反映する。
    (void)potr_internal_flow_control_report_limit(&ctx, &limit, &max_occupancy);

    // Assert
    EXPECT_EQ(41U, width_unknown); // [確認_正常系] - 値が分からない間は、自局の上限の 1,400 で求めた幅 41 であること。
    EXPECT_EQ(62U, width_small);   // [確認_正常系] - 576 で求め直した幅 62 になること。
    EXPECT_EQ(1U, notified_by_change); // [確認_正常系] - 反映だけでは、送出上限を知らせ直さないこと。
    ASSERT_LE(2U, limits.size());      // [確認_正常系] - 受信を進めると、送出上限を更新すること。
    EXPECT_EQ(51U, limits[0]);         // [確認_正常系] - 最初の送出上限が、求め直す前の 10 + 41 であること。
    EXPECT_EQ(102U, limits[1]);        // [確認_正常系] - 次の更新が、求め直した幅による 40 + 62 であること。
    EXPECT_EQ(41U, width_large); // [確認_正常系] - 自局の上限より大きい値では、自局の上限で求めた幅 41 に戻ること。
    EXPECT_EQ(
        6U,
        max_occupancy_before); // [確認_正常系] - 値が分からない間の許可数の上限が 8,000 ÷ 1,400 + 1 = 6 であること。
    EXPECT_EQ(14U, max_occupancy); // [確認_正常系] - 576 では、許可数の上限が 8,000 ÷ 576 + 1 = 14 になること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]

// 自局の NIC の MTU で上限が小さくなった受信側では、開いた時点から、その上限で幅を求めることの確認
// [サブ手順参照 名前=potrFlowControlBufferTest.SetUp]
TEST_F(potrFlowControlBufferTest, width_uses_own_limit_from_mtu)
{
    // Arrange
    // [状態] - max_payload が 1,400、MTU から求めた上限が 576 の unicast の受信者とする。
    cplat_atomic_store_u32(&ctx.mtu_payload_limit, 576U, CPLAT_MEMORY_ORDER_RELEASE);

    // Pre-Assert

    // Act
    const int actual_ret = potr_internal_flow_control_start(&ctx); // [手順] - start する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                // [確認_正常系] - start の戻り値が POTR_OK であること。
    EXPECT_EQ(62U, ctx.flow_receive_buffer_width); // [確認_正常系] - 576 で求めた幅 62 であること。
}
// [サブ手順参照 名前=potrFlowControlBufferTest.TearDown]
