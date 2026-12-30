/**
 *******************************************************************************
 *  @file           potrFlowControlTest.cc
 *  @brief          受信側の占有量の管理と抑制の要求の送出、送信側の要求の反映と判定を検証します。
 *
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
#include <porter/potr_peer_table.h>
#include <porter/protocol/packet.h>
#include <cplat/net/byteorder.h>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <atomic>
#include <chrono>
#include <thread>
extern "C"
{
#include "thread_recv_session.h"
#include "potr_flow_control.inject.h"
}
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

static cplat_monotonic_time flow_test_atomic_time_load(const potr_internal_atomic_monotonic_time *source)
{
    cplat_monotonic_time value = {0, 0};
    int ret = potr_internal_monotonic_atomic_time_load(source, &value);
    if (ret != CPLAT_OK)
    {
        std::abort();
    }
    return value;
}

static void flow_test_atomic_time_store(potr_internal_atomic_monotonic_time *target, cplat_monotonic_time value)
{
    int ret = potr_internal_monotonic_atomic_time_store(target, value);
    if (ret != CPLAT_OK)
    {
        std::abort();
    }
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

static void flow_test_atomic_optional_time_store(potr_internal_atomic_optional_monotonic_time *target,
                                                 potr_internal_optional_monotonic_time value)
{
    int ret = potr_internal_atomic_optional_monotonic_time_store(target, value);
    if (ret != CPLAT_OK)
    {
        std::abort();
    }
}

namespace
{
const uint8_t kSuppress = (uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS;
const uint8_t kResume = (uint8_t)POTR_FLOW_CONTROL_STATE_RESUME;
const uint8_t kCapacity = (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY;
const uint8_t kTrace = (uint8_t)POTR_FLOW_CONTROL_REASON_TRACE;
const uint8_t kNoSendLimit = (uint8_t)POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT;
const uint8_t kTraceWithoutLimit = (uint8_t)(POTR_FLOW_CONTROL_REASON_TRACE | POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT);
// 送出上限 0x0000012C (300) を載せた、抑制の要求 (理由は容量) と解除のペイロード
const uint8_t kSuppressPayload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {kSuppress, 0x00U, 0x00U, 0x01U, 0x2CU, kCapacity};
const uint8_t kResumePayload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {kResume, 0x00U, 0x00U, 0x01U, 0x2CU, 0x00U};

// 送信側が保持している、相手の要求と送出上限の状態
struct request_state
{
    uint64_t expire_ms;   // 要求の期限 [ms]。要求なしは 0
    uint64_t send_limit;  // 送出上限の状態と値
    uint64_t received_ms; // 送出上限を受けた時刻 [ms]
    uint32_t reasons;     // 要求の理由
    uint32_t padding;     // 構造体の末尾を 8 バイト境界にそろえるためのパディング
};
} // namespace

class potrFlowControlTest : public Test
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx;
    cplat_monotonic_time now_at = flow_test_monotonic_from_ms(1000U);
    std::vector<uint8_t> states;        // フロー制御パケットの組み立てで渡された状態の履歴
    std::vector<uint32_t> limits;       // フロー制御パケットの組み立てで渡された送出上限の履歴
    std::vector<uint8_t> sent_reasons;  // フロー制御パケットの組み立てで渡された理由の履歴
    std::vector<potr_peer_id> find_ids; // potr_internal_peer_find_by_id() に渡されたピア識別子の履歴
    int sendto_count = 0;               // potr_internal_udp_sendto() の呼び出し回数
    int sendto_result = POTR_OK;        // potr_internal_udp_sendto() が返す値
    cplat_ipv4_endpoint last_dest = {}; // 直近の送出先
    uint32_t last_session_id = 0U;      // 直近に組み立てたパケットのセッション識別子
    uint32_t allowance = 0U;            // suppressed が返した、送出上限までに送出できる数
    potr_internal_peer_context *peer10 = nullptr;
    potr_internal_peer_context *peer11 = nullptr;
    cplat_utc_time session_ts = {};

    // [サブ手順 名前=potrFlowControlTest.SetUp]
    void SetUp() override
    {
        memset(&ctx, 0, sizeof(ctx));
        cplat_local_lock_create(&ctx.flow_limit_mutex);
        cplat_local_lock_create(
            &ctx.send_window_mutex); // [状態] - サービスの生存中に常にある、送信ウィンドウの排他を作る。
        ctx.service.type = POTR_TYPE_UNICAST;
        ctx.service.service_id = 1;
        ctx.service.src_port = 5000;
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.n_path = 1;
        ctx.sock[0] = 5;
        ctx.src_addr_resolved[0] = 0x0100007FU;
        ctx.dest_addr[0].address = 0x0200007FU;
        ctx.dest_addr[0].port = cplat_hton16(6000);
        ctx.flow_control_config.capacity = 1000U;
        ctx.flow_control_config.suppress_percent = 80U;
        ctx.flow_control_config.resume_percent = 60U;
        ctx.flow_control_config.request_interval = flow_test_timespan_from_ms(200);
        ctx.flow_control_config.request_lifetime = flow_test_timespan_from_ms(1000);
        ctx.global.max_payload =
            100U; // [状態] - 許可数の計算に使う max_payload を 100 にする (要求のしきい値 800 で許可数 9)。
        session_ts.tv_sec = 100;
        session_ts.tv_nsec = 5;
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
                    last_dest = *dest;
                    return sendto_result;
                }); // [状態] - 送出回数と宛先を記録して sendto_result (既定は成功) を返す。
        ON_CALL(mock_porter, potr_internal_packet_build_flow_control(_, _, _, _, _, _))
            .WillByDefault(
                [this](potr_packet *packet, const potr_internal_packet_session_hdr *shdr, uint8_t *payload,
                       uint8_t state, uint32_t send_limit, uint8_t reasons)
                {
                    states.push_back(state);
                    limits.push_back(send_limit);
                    sent_reasons.push_back(reasons);
                    last_session_id = shdr->session_id;
                    memset(payload, 0, POTR_FLOW_CONTROL_PAYLOAD_SIZE);
                    payload[0] = state;
                    memset(packet, 0, POTR_PACKET_HEADER_SIZE);
                    packet->payload = payload;
                    packet->payload_size = cplat_hton16((uint16_t)POTR_FLOW_CONTROL_PAYLOAD_SIZE);
                    return POTR_OK;
                }); // [状態] - 状態、送出上限、理由を記録し、封緘できる最小のパケットを組み立てて POTR_OK を返す。
        ON_CALL(mock_porter, potr_internal_peer_find_by_id(_, _))
            .WillByDefault(
                [this](const potr_context *, potr_peer_id id) -> potr_internal_peer_context *
                {
                    find_ids.push_back(id);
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
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrFlowControlTest.TearDown]
    void TearDown() override
    {
        potr_internal_flow_control_stop(&ctx);
        if (ctx.peers_mutex != nullptr)
        {
            cplat_local_lock_dispose(ctx.peers_mutex);
            ctx.peers_mutex = nullptr;
        }
        cplat_local_lock_dispose(ctx.flow_limit_mutex);
        ctx.flow_limit_mutex = nullptr;
        cplat_local_lock_dispose(ctx.send_window_mutex);
        ctx.send_window_mutex = nullptr;
        cplat_local_lock_dispose(peer10->send_window_mutex);
        cplat_local_lock_dispose(peer11->send_window_mutex);
        delete peer10;
        delete peer11;
    }
    // [サブ手順終了]

    // N:1 モードの構成にする。
    void enable_multi_peer()
    {
        ctx.is_multi_peer = 1;
        ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1;
        cplat_local_lock_create(&ctx.peers_mutex);
    }

    // admit を呼び出す。N:1 モードでは呼び出し元の契約に従い peers_mutex を保持する。
    int admit(potr_peer_id peer_id, size_t size, uint32_t session_id = 1U, const cplat_utc_time *ts = nullptr)
    {
        int ret;

        if (ts == nullptr)
        {
            ts = &session_ts;
        }
        if (ctx.is_multi_peer)
        {
            (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
        }
        ret = potr_internal_flow_control_admit(&ctx, peer_id, session_id, ts, size);
        if (ctx.is_multi_peer)
        {
            cplat_local_lock_unlock(ctx.peers_mutex);
        }
        return ret;
    }

    // size [byte] を count 回 admit する。戻り値の履歴を返す。
    std::vector<int> admit_repeat(potr_peer_id peer_id, size_t size, int count)
    {
        std::vector<int> rets;
        for (int i = 0; i < count; i++)
        {
            rets.push_back(admit(peer_id, size));
        }
        return rets;
    }

    int refused(potr_peer_id peer_id, uint32_t session_id, const cplat_utc_time *ts)
    {
        return potr_internal_flow_control_refused(&ctx, peer_id, session_id, ts);
    }

    // on_received を呼び出す。N:1 モードでは呼び出し元の契約に従い peers_mutex を保持する。
    void received(potr_peer_id peer_id, uint32_t next_seq, int data_packet = 1, uint32_t session_id = 1U,
                  size_t expanded_size = 0U, const cplat_utc_time *ts = nullptr)
    {
        if (ts == nullptr)
        {
            ts = &session_ts;
        }
        if (ctx.is_multi_peer)
        {
            (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
        }
        potr_internal_flow_control_on_received(&ctx, peer_id, session_id, ts, next_seq, data_packet, expanded_size);
        if (ctx.is_multi_peer)
        {
            cplat_local_lock_unlock(ctx.peers_mutex);
        }
    }

    // 相手の要求と送出上限の状態を読み取る。peer が nullptr なら 1:1、それ以外はそのピアの状態を返す。
    request_state load_request_state(const potr_internal_peer_context *peer)
    {
        request_state state = {};
        if (peer != nullptr)
        {
            state.expire_ms = flow_test_optional_to_ms(peer->flow_request_expire_at);
            state.send_limit = peer->flow_send_limit;
            state.received_ms = flow_test_monotonic_to_ms(peer->flow_limit_received_at);
            state.reasons = peer->flow_request_reasons;
            return state;
        }
        state.expire_ms = flow_test_optional_to_ms(flow_test_atomic_optional_time_load(&ctx.flow_request_expire_at));
        state.send_limit = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
        state.received_ms = flow_test_monotonic_to_ms(flow_test_atomic_time_load(&ctx.flow_limit_received_at));
        state.reasons = (uint32_t)cplat_atomic_load_i32(&ctx.flow_request_reasons, CPLAT_MEMORY_ORDER_ACQUIRE);
        return state;
    }

    // 送出の記録を消す。
    void clear_records()
    {
        states.clear();
        limits.clear();
        sent_reasons.clear();
        sendto_count = 0;
    }

    static potr_packet make_packet(const uint8_t *payload, uint16_t size = (uint16_t)POTR_FLOW_CONTROL_PAYLOAD_SIZE)
    {
        potr_packet pkt;
        memset(&pkt, 0, sizeof(pkt));
        pkt.payload = payload;
        pkt.payload_size = size;
        return pkt;
    }
};

// 容量が 0 の場合は資源を生成せず、0 以外の場合は生成することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, start_creates_resource_only_when_capacity_is_set)
{
    // Arrange
    potr_context disabled;
    memset(&disabled, 0, sizeof(disabled));
    // [状態] - 容量が 0 のコンテキストを用意する。
    // Pre-Assert
    // Act
    int actual_ret_disabled = potr_internal_flow_control_start(&disabled); // [手順] - 容量 0 で start を呼び出す。
    int actual_ret_enabled = potr_internal_flow_control_start(&ctx);       // [手順] - 容量 1000 で start を呼び出す。
    int actual_ret_null = potr_internal_flow_control_start(nullptr); // [手順] - ctx を NULL にして start を呼び出す。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_disabled);   // [確認_正常系] - 容量 0 で POTR_OK であること。
    EXPECT_EQ(nullptr, disabled.flow_control); // [確認_正常系] - 容量 0 で flow_control が NULL のままであること。
    EXPECT_EQ(POTR_OK, actual_ret_enabled);    // [確認_正常系] - 容量 1000 で POTR_OK であること。
    EXPECT_NE(nullptr, ctx.flow_control);      // [確認_正常系] - 容量 1000 で flow_control が NULL でないこと。
    // [確認_異常系] - ctx が NULL で POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, actual_ret_null);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// フロー制御が無効の場合に、admit が POTR_OK、refused が 0 を返し、release と tick が何もしないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, disabled_is_noop)
{
    // Arrange
    ctx.flow_control = nullptr;
    // [状態] - flow_control が NULL (無効) のままにする。
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .Times(0); // [Pre-Assert確認_異常系] - potr_internal_udp_sendto() が呼び出されないこと。
    // Act
    int actual_ret_admit = admit(POTR_PEER_NA, 5000U);            // [手順] - 容量を超える長さで admit() を呼び出す。
    int actual_refused = refused(POTR_PEER_NA, 1U, &session_ts);  // [手順] - refused() を呼び出す。
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 100U); // [手順] - release を呼び出す。
    potr_internal_flow_control_tick(&ctx, flow_test_monotonic_from_ms(99999U)); // [手順] - tick を呼び出す。
    received(POTR_PEER_NA, 10U);                                                // [手順] - on_received を呼び出す。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_admit); // [確認_正常系] - admit() の戻り値が POTR_OK であること。
    EXPECT_EQ(0, actual_refused);         // [確認_正常系] - refused() の戻り値が 0 であること。
    EXPECT_TRUE(states.empty());          // [確認_正常系] - フロー制御パケットを組み立てないこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 占有量が 80% ちょうどまでは要求せず、801 で 1 回だけ要求することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppress_request_at_threshold_boundary)
{
    // Arrange
    // [状態] - 容量 1000、要求 80%、解除 60% で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    std::vector<int> rets =
        admit_repeat(POTR_PEER_NA, 100U, 8); // [手順] - 100 [byte] を指定して admit() を 8 回呼び出す (占有量 800)。
    size_t states_at_800 = states.size();
    int sendto_at_800 = sendto_count;
    int actual_ret_over = admit(POTR_PEER_NA, 1U); // [手順] - 1 [byte] を指定して admit() を呼び出す (占有量 801)。
    // Assert
    EXPECT_EQ(std::vector<int>(8, POTR_OK), rets); // [確認_正常系] - 8 回とも POTR_OK であること。
    EXPECT_EQ(0U, states_at_800);                  // [確認_正常系] - 占有量 800 までは状態を組み立てないこと。
    EXPECT_EQ(0, sendto_at_800);                   // [確認_正常系] - 占有量 800 までは送出しないこと。
    EXPECT_EQ(POTR_OK, actual_ret_over); // [確認_正常系] - 占有量 801 の admit() の戻り値が POTR_OK であること。
    EXPECT_EQ(std::vector<uint8_t>{kSuppress}, states); // [確認_正常系] - 抑制の要求を 1 回だけ組み立てること。
    EXPECT_EQ(1, sendto_count);                         // [確認_正常系] - 1 回送出すること。
    EXPECT_EQ(cplat_hton16(5000), last_dest.port);      // [確認_正常系] - 送出先のポートが src_port であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 要求中にさらに admit しても、要求を重ねて送出しないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, request_is_not_repeated_while_requesting)
{
    // Arrange
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    admit_repeat(POTR_PEER_NA, 100U,
                 9); // [手順] - 100 [byte] を指定して admit() を 9 回呼び出し (占有量 900)、要求を発生させる。
    size_t states_after_request = states.size();
    admit_repeat(POTR_PEER_NA, 10U, 5); // [手順] - 10 [byte] を指定して admit() をさらに 5 回呼び出す。
    // Assert
    EXPECT_EQ(1U, states_after_request); // [確認_正常系] - 最初の要求が 1 回であること。
    // [確認_正常系] - 要求中の admit() の呼び出しで状態を追加しないこと。
    EXPECT_EQ(std::vector<uint8_t>{kSuppress}, states);
    EXPECT_EQ(1, sendto_count); // [確認_正常系] - 送出が 1 回のままであること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 占有量が 60% ちょうどまでは解除せず、599 で 1 回だけ解除することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, resume_at_threshold_boundary)
{
    // Arrange
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    admit_repeat(POTR_PEER_NA, 100U, 9); // [状態] - 占有量 900 にして要求中にする。
    states.clear();
    sendto_count = 0;
    // Pre-Assert
    // Act
    for (int i = 0; i < 3; i++)
    {
        potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 100U);
    }
    // [手順] - 100 [byte] を 3 回 release する (占有量 600)。
    size_t states_at_600 = states.size();
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 1U); // [手順] - 1 [byte] を release する (占有量 599)。
    size_t states_at_599 = states.size();
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA,
                                       1U); // [手順] - さらに 1 [byte] を release する (占有量 598)。
    // Assert
    EXPECT_EQ(0U, states_at_600); // [確認_正常系] - 占有量 600 では解除を送出しないこと。
    EXPECT_EQ(1U, states_at_599); // [確認_正常系] - 占有量 599 で状態を 1 回組み立てること。
    // [確認_正常系] - 状態が解除であり、以後の release で追加しないこと。
    EXPECT_EQ(std::vector<uint8_t>{kResume}, states);
    EXPECT_EQ(1, sendto_count); // [確認_正常系] - 解除の送出が 1 回であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 要求中は再送周期の経過後に tick が要求を再送し、経過前と要求なしの間は送出しないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, tick_resends_request_after_interval)
{
    // Arrange
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    potr_internal_flow_control_tick(&ctx,
                                    flow_test_monotonic_from_ms(5000U)); // [状態] - 要求していない間に tick を呼ぶ。
    size_t states_without_request = states.size();
    now_at = flow_test_monotonic_from_ms(1000U);
    admit_repeat(POTR_PEER_NA, 100U, 9); // [状態] - 時刻 1000 で占有量 900 にして要求を発生させる (次の再送は 1200)。
    // Pre-Assert
    // Act
    potr_internal_flow_control_tick(
        &ctx, flow_test_monotonic_from_ms(1199U)); // [手順] - 再送周期の 1 [ms] 前に tick を呼ぶ。
    size_t states_before = states.size();
    potr_internal_flow_control_tick(&ctx,
                                    flow_test_monotonic_from_ms(1200U)); // [手順] - 再送周期ちょうどで tick を呼ぶ。
    size_t states_at_interval = states.size();
    potr_internal_flow_control_tick(
        &ctx, flow_test_monotonic_from_ms(1399U)); // [手順] - 次の再送周期の 1 [ms] 前に tick を呼ぶ。
    size_t states_after_resend = states.size();
    // Assert
    EXPECT_EQ(0U, states_without_request); // [確認_正常系] - 要求していない間の tick は送出しないこと。
    EXPECT_EQ(1U, states_before);          // [確認_正常系] - 再送周期の前は再送しないこと。
    EXPECT_EQ(2U, states_at_interval);     // [確認_正常系] - 再送周期の経過後に 1 回再送すること。
    EXPECT_EQ(2U, states_after_resend);    // [確認_正常系] - 再送後の次の周期までは再送しないこと。
    // [確認_正常系] - 再送した状態が抑制の要求であること。
    EXPECT_EQ((std::vector<uint8_t>{kSuppress, kSuppress}), states);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 容量ちょうどまでは受け入れ、1 [byte] 超えると POTR_ERR_FULL と refused 1 になることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, capacity_boundary)
{
    // Arrange
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    admit_repeat(POTR_PEER_NA, 100U, 9); // [手順] - 占有量 900 にする。
    int actual_ret_exact =
        admit(POTR_PEER_NA, 100U); // [手順] - 100 [byte] を指定して admit() を呼び出す (占有量 1000)。
    int refused_after_exact = refused(POTR_PEER_NA, 1U, &session_ts);
    int actual_ret_over = admit(POTR_PEER_NA, 1U); // [手順] - 容量を 1 [byte] 超える admit() を呼び出す。
    int refused_after_over = refused(POTR_PEER_NA, 1U, &session_ts);
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_exact); // [確認_正常系] - ちょうど容量になる admit() の戻り値が POTR_OK であること。
    EXPECT_EQ(0, refused_after_exact);    // [確認_正常系] - ちょうど容量では refused() の戻り値が 0 であること。
    // [確認_異常系] - 容量を超える admit() の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(POTR_ERR_FULL, actual_ret_over);
    EXPECT_EQ(1, refused_after_over); // [確認_異常系] - 容量超過の後に refused() の戻り値が 1 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 容量超過の admit が占有量に加算されず、解除のしきい値を下回ると refused が 0 に戻ることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, refused_clears_below_resume_threshold)
{
    // Arrange
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    admit_repeat(POTR_PEER_NA, 100U, 9); // [状態] - 占有量 900 にする。
    int actual_ret_over =
        admit(POTR_PEER_NA, 101U); // [状態] - 101 [byte] を指定して admit() を呼び出し、容量超過にする (加算されない)。
    ASSERT_EQ(POTR_ERR_FULL, actual_ret_over); // [状態確認] - admit() の戻り値が POTR_ERR_FULL であること。
    // Pre-Assert
    // Act
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 300U); // [手順] - 300 [byte] を release する (占有量 600)。
    int refused_at_600 = refused(POTR_PEER_NA, 1U, &session_ts);
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 1U); // [手順] - 1 [byte] を release する (占有量 599)。
    int refused_at_599 = refused(POTR_PEER_NA, 1U, &session_ts);
    // Assert
    // [確認_正常系] - 占有量 600 (解除のしきい値ちょうど) では refused() の戻り値が 1 のままであること。
    EXPECT_EQ(1, refused_at_600);
    // [確認_正常系] - 占有量 599 で refused() の戻り値が 0 に戻ること。(超過した 101 [byte] を加算していれば 599 にならず、0 に戻らないことの確認)
    EXPECT_EQ(0, refused_at_599);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 片方向 UDP では、要求していなくても容量超過で要求を送出し、tick で再送が続くことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, oneway_udp_requests_on_overflow_and_keeps_resending)
{
    // Arrange
    // [状態] - 片方向 UDP (POTR_TYPE_UNICAST) の既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    now_at = flow_test_monotonic_from_ms(1000U);
    // Pre-Assert
    // Act
    int actual_ret =
        admit(POTR_PEER_NA, 1001U); // [手順] - 占有量 0 のまま容量を超える 1001 [byte] を指定して admit() を呼び出す。
    size_t states_after_admit = states.size();
    potr_internal_flow_control_tick(&ctx,
                                    flow_test_monotonic_from_ms(1200U)); // [手順] - 再送周期の経過後に tick を呼ぶ。
    potr_internal_flow_control_tick(
        &ctx, flow_test_monotonic_from_ms(1400U)); // [手順] - さらに再送周期の経過後に tick を呼ぶ。
    // Assert
    EXPECT_EQ(POTR_ERR_FULL, actual_ret); // [確認_異常系] - admit() の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(1U, states_after_admit);    // [確認_正常系] - 容量超過の時点で要求を 1 回送出すること。
    // [確認_正常系] - tick ごとに要求を再送すること。
    EXPECT_EQ((std::vector<uint8_t>{kSuppress, kSuppress, kSuppress}), states);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 双方向 UDP では、容量超過の後は tick で再送しないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, bidir_udp_stops_requesting_after_overflow)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    // [状態] - 双方向 UDP にする (返送先は dest_addr[0])。
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    now_at = flow_test_monotonic_from_ms(1000U);
    // Pre-Assert
    // Act
    admit_repeat(POTR_PEER_NA, 100U, 9); // [手順] - 占有量 900 にして要求を発生させる。
    size_t states_after_request = states.size();
    int actual_ret = admit(POTR_PEER_NA, 101U); // [手順] - 容量を超える 101 [byte] を指定して admit() を呼び出す。
    potr_internal_flow_control_tick(&ctx,
                                    flow_test_monotonic_from_ms(1200U)); // [手順] - 再送周期の経過後に tick を呼ぶ。
    potr_internal_flow_control_tick(
        &ctx, flow_test_monotonic_from_ms(5000U)); // [手順] - さらに十分に経過してから tick を呼ぶ。
    // Assert
    EXPECT_EQ(1U, states_after_request);           // [確認_正常系] - 容量超過の前に要求を 1 回送出していること。
    EXPECT_EQ(POTR_ERR_FULL, actual_ret);          // [確認_異常系] - admit() の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(1U, states.size());                  // [確認_正常系] - 容量超過の後は tick で再送しないこと。
    EXPECT_EQ(cplat_hton16(6000), last_dest.port); // [確認_正常系] - 送出先が dest_addr[0] であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードで占有量がピアごとに数えられ、要求と tick の再送が該当するピア宛になることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, multi_peer_counts_occupancy_per_peer)
{
    // Arrange
    enable_multi_peer();
    // [状態] - N:1 モード (POTR_TYPE_UNICAST_BIDIR_N1) にし、peers_mutex を生成する。
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    now_at = flow_test_monotonic_from_ms(1000U);
    // Pre-Assert
    // Act
    admit(11U, 700U); // [手順] - ピア 11 と 700 [byte] を指定して admit() を呼び出す。
    admit(10U, 801U); // [手順] - ピア 10 と 801 [byte] を指定して admit() を呼び出す (要求のしきい値超過)。
    size_t states_after_peer10 = states.size();
    std::vector<potr_peer_id> find_after_peer10 = find_ids;
    uint32_t session_after_peer10 = last_session_id;
    admit(
        11U,
        100U); // [手順] - ピア 11 と 100 [byte] を指定して admit() を呼び出す (ピア 11 は 800 で、しきい値を超えない)。
    size_t states_after_peer11 = states.size();
    potr_internal_flow_control_tick(
        &ctx, flow_test_monotonic_from_ms(
                  1200U)); // [手順] - 再送周期の経過後に tick を呼ぶ (peers_mutex は呼び出し元で保持しない)。
    std::vector<potr_peer_id> find_after_tick = find_ids;
    potr_internal_flow_control_release(&ctx, 10U,
                                       202U); // [手順] - ピア 10 から 202 [byte] を release する (占有量 599)。
    // Assert
    EXPECT_EQ(1U, states_after_peer10); // [確認_正常系] - ピア 10 の admit() だけが要求を送出すること。
    // [確認_正常系] - ピア 11 とピア 10 の記録を作るときの検索の後は、送出先の検索がピア 10 だけであること。
    EXPECT_EQ((std::vector<potr_peer_id>{11U, 10U, 10U}), find_after_peer10);
    EXPECT_EQ(0x1010U, session_after_peer10); // [確認_正常系] - ピア 10 のセッション識別子で組み立てること。
    EXPECT_EQ(1U, states_after_peer11);       // [確認_正常系] - ピア 11 の admit() は要求を送出しないこと。
    // [確認_正常系] - tick の再送がピア 10 宛だけであること。
    EXPECT_EQ((std::vector<potr_peer_id>{11U, 10U, 10U, 10U}), find_after_tick);
    // [確認_正常系] - 要求、再送、解除の順で送出すること。
    EXPECT_EQ((std::vector<uint8_t>{kSuppress, kSuppress, kResume}), states);
    // [確認_正常系] - 解除もピア 10 宛であること。
    EXPECT_EQ((std::vector<potr_peer_id>{11U, 10U, 10U, 10U, 10U}), find_ids);
    EXPECT_EQ(cplat_hton16(7010), last_dest.port); // [確認_正常系] - 送出先がピア 10 の dest_addr であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードで容量超過した相手を、ピア識別子またはセッション識別子で照合することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, multi_peer_refused_matches_peer_or_session)
{
    // Arrange
    enable_multi_peer();
    // [状態] - N:1 モードにし、peers_mutex を生成する。
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    cplat_utc_time other_ts = {};
    other_ts.tv_sec = 101;
    other_ts.tv_nsec = 5;
    // Pre-Assert
    // Act
    int actual_ret = admit(
        10U, 1001U, 77U,
        &session_ts); // [手順] - ピア 10 (セッション 77) と容量を超える 1001 [byte] を指定して admit() を呼び出す。
    int refused_same_peer = refused(10U, 0U, &other_ts);       // [手順] - 同じ peer_id で別のセッションを照合する。
    int refused_same_session = refused(12U, 77U, &session_ts); // [手順] - 別の peer_id で同じセッションを照合する。
    int refused_other_session_id =
        refused(12U, 78U, &session_ts); // [手順] - 別の peer_id と別のセッション識別子で照合する。
    int refused_other_session_ts =
        refused(12U, 77U, &other_ts); // [手順] - 別の peer_id と別のセッション開始時刻で照合する。
    // Assert
    EXPECT_EQ(POTR_ERR_FULL, actual_ret);   // [確認_異常系] - admit() の戻り値が POTR_ERR_FULL であること。
    EXPECT_EQ(1, refused_same_peer);        // [確認_正常系] - 同じ peer_id で 1 であること。
    EXPECT_EQ(1, refused_same_session);     // [確認_正常系] - 同じセッション識別子とセッション開始時刻で 1 であること。
    EXPECT_EQ(0, refused_other_session_id); // [確認_正常系] - 別のセッション識別子で 0 であること。
    EXPECT_EQ(0, refused_other_session_ts); // [確認_正常系] - 別のセッション開始時刻で 0 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 抑制の要求で期限が「現在時刻 + 有効期限」になり、解除で 0 に戻り、送信スレッドを起こすことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, on_packet_updates_context_expiry)
{
    // Arrange
    now_at = flow_test_monotonic_from_ms(5000U);
    potr_packet suppress = make_packet(kSuppressPayload);
    potr_packet resume = make_packet(kResumePayload);
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(_))
        .Times(2); // [Pre-Assert確認_正常系] - potr_internal_send_queue_wake_flow() が 2 回呼び出されること。
    // Act
    potr_internal_flow_control_on_packet(&ctx, nullptr, &suppress); // [手順] - 抑制の要求 (送出上限 300) を渡す。
    uint64_t expire_after_suppress =
        flow_test_optional_to_ms(flow_test_atomic_optional_time_load(&ctx.flow_request_expire_at));
    uint64_t limit_after_suppress = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    now_at = flow_test_monotonic_from_ms(5100U);
    potr_internal_flow_control_on_packet(&ctx, nullptr, &resume); // [手順] - 時刻 5100 に解除 (送出上限 300) を渡す。
    uint64_t expire_after_resume =
        flow_test_optional_to_ms(flow_test_atomic_optional_time_load(&ctx.flow_request_expire_at));
    uint64_t limit_after_resume = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    uint64_t received_after_resume = flow_test_monotonic_to_ms(flow_test_atomic_time_load(&ctx.flow_limit_received_at));
    // Assert
    EXPECT_EQ(6000U, expire_after_suppress); // [確認_正常系] - 期限が 5000 + 1000 であること。
    // [確認_正常系] - 抑制の要求の送出上限 300 を保持すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 300U, limit_after_suppress);
    EXPECT_EQ(0U, expire_after_resume); // [確認_正常系] - 解除で期限が 0 になること。
    // [確認_正常系] - 解除でも送出上限を上書きすること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 300U, limit_after_resume);
    EXPECT_EQ(5100U, received_after_resume); // [確認_正常系] - 最後に受けた時刻 5100 を記録すること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// peer を渡した場合に、peer 側だけが更新されることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, on_packet_updates_peer_expiry_only)
{
    // Arrange
    now_at = flow_test_monotonic_from_ms(5000U);
    flow_test_atomic_optional_time_store(&ctx.flow_request_expire_at,
                                         potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(777U)));
    // [状態] - コンテキスト側の期限を 777 にする。
    potr_packet suppress = make_packet(kSuppressPayload);
    potr_packet resume = make_packet(kResumePayload);
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(_))
        .Times(2); // [Pre-Assert確認_正常系] - potr_internal_send_queue_wake_flow() が 2 回呼び出されること。
    // Act
    potr_internal_flow_control_on_packet(&ctx, peer10, &suppress); // [手順] - peer を指定して抑制の要求を渡す。
    uint64_t peer_after_suppress = flow_test_optional_to_ms(peer10->flow_request_expire_at);
    potr_internal_flow_control_on_packet(&ctx, peer10, &resume); // [手順] - peer を指定して解除を渡す。
    uint64_t peer_after_resume = flow_test_optional_to_ms(peer10->flow_request_expire_at);
    uint64_t ctx_expire = flow_test_optional_to_ms(flow_test_atomic_optional_time_load(&ctx.flow_request_expire_at));
    uint64_t ctx_limit = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    // Assert
    EXPECT_EQ(6000U, peer_after_suppress); // [確認_正常系] - peer の期限が 5000 + 1000 であること。
    EXPECT_EQ(0U, peer_after_resume);      // [確認_正常系] - 解除で peer の期限が 0 になること。
    // [確認_正常系] - peer の送出上限が 300 であること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 300U, peer10->flow_send_limit);
    // [確認_正常系] - peer に受けた時刻を記録すること。
    EXPECT_EQ(5000U, flow_test_monotonic_to_ms(peer10->flow_limit_received_at));
    EXPECT_EQ(777U, ctx_expire); // [確認_正常系] - コンテキスト側の期限が変わらないこと。
    EXPECT_EQ(0U, ctx_limit);    // [確認_正常系] - コンテキスト側の送出上限が変わらないこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 不正なパケットで状態が変わらず、送信スレッドも起こさないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, on_packet_ignores_malformed_packets)
{
    // Arrange
    const uint8_t undefined_zero[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {0U, 0U, 0U, 0U, 1U};
    const uint8_t undefined_three[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {3U, 0U, 0U, 0U, 1U};
    potr_packet cases[7];
    cases[0] = make_packet(kSuppressPayload, 1U); // ペイロード長が 1 (送出上限なし)
    cases[1] = make_packet(kSuppressPayload, 5U); // ペイロード長が 5 (理由なし)
    cases[2] = make_packet(undefined_zero);       // 状態が 0
    cases[3] = make_packet(undefined_three); // 状態が 3 (監視対象の一覧。multicast と broadcast の受信者以外は破棄する)
    cases[4] = make_packet(kSuppressPayload);
    cases[4].seq_num = 1U; // seq_num が 0 でない
    cases[5] = make_packet(kSuppressPayload);
    cases[5].ack_num = 1U;           // ack_num が 0 でない
    cases[6] = make_packet(nullptr); // ペイロードが NULL
    uint64_t ctx_expires[7] = {};
    uint64_t peer_expires[7] = {};
    flow_test_atomic_optional_time_store(&ctx.flow_request_expire_at,
                                         potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(777U)));
    potr_internal_optional_monotonic_time_set(&peer10->flow_request_expire_at, flow_test_monotonic_from_ms(888U));
    // [状態] - コンテキスト側の期限を 777、peer 側を 888 にし、7 種類の不正なパケットを用意する。
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(_))
        .Times(0); // [Pre-Assert確認_異常系] - potr_internal_send_queue_wake_flow() が呼び出されないこと。
    // Act
    for (size_t i = 0; i < 7; i++)
    {
        potr_internal_flow_control_on_packet(&ctx, nullptr, &cases[i]);
        potr_internal_flow_control_on_packet(&ctx, peer10, &cases[i]);
        ctx_expires[i] = flow_test_optional_to_ms(flow_test_atomic_optional_time_load(&ctx.flow_request_expire_at));
        peer_expires[i] = flow_test_optional_to_ms(peer10->flow_request_expire_at);
    }
    // [手順] - 7 種類のパケットを peer なしと peer ありの両方で渡し、期限を記録する (ループ 7 回)。
    // Assert
    for (size_t i = 0; i < 7; i++)
    {
        EXPECT_EQ(777U, ctx_expires[i]);  // [確認_異常系] - コンテキスト側の期限が変わらないこと。(確認 7 回)
        EXPECT_EQ(888U, peer_expires[i]); // [確認_異常系] - peer 側の期限が変わらないこと。(確認 7 回)
    }
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 双方向で、期限が now より後で相手が生きている場合に、抑制して wait_span が 1 以上 50 以下になることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_bidir_active)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_timespan wait_far = flow_test_timespan_from_ms(0);
    cplat_timespan wait_near = flow_test_timespan_from_ms(0);
    // [状態] - 双方向の送信者で、相手が生きている状態にする。
    // Pre-Assert
    // Act
    flow_test_atomic_optional_time_store(
        &ctx.flow_request_expire_at, potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(2000U)));
    int actual_far = potr_internal_flow_control_suppressed(
        &ctx, flow_test_monotonic_from_ms(1000U), &wait_far,
        &allowance); // [手順] - 期限が 1000 [ms] 先の状態で suppressed を呼び出す。
    flow_test_atomic_optional_time_store(
        &ctx.flow_request_expire_at, potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(1010U)));
    int actual_near =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_near,
                                              &allowance); // [手順] - 期限が 10 [ms] 先の状態で suppressed を呼び出す。
    // Assert
    EXPECT_EQ(1, actual_far);                           // [確認_正常系] - 遠い期限で 1 であること。
    EXPECT_EQ(50, flow_test_timespan_to_ms(wait_far));  // [確認_正常系] - wait_span が上限の 50 であること。
    EXPECT_EQ(1, actual_near);                          // [確認_正常系] - 近い期限で 1 であること。
    EXPECT_EQ(10, flow_test_timespan_to_ms(wait_near)); // [確認_正常系] - wait_span が残り時間の 10 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 双方向で、期限が now 以下の場合に抑制しないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_bidir_expired)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    // [状態] - 双方向の送信者で、相手が生きている状態にする。
    // Pre-Assert
    // Act
    flow_test_atomic_optional_time_store(
        &ctx.flow_request_expire_at, potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(1000U)));
    int actual_equal =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span,
                                              &allowance); // [手順] - 期限が now と同じ状態で suppressed を呼び出す。
    flow_test_atomic_optional_time_store(&ctx.flow_request_expire_at,
                                         potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(999U)));
    int actual_past =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span,
                                              &allowance); // [手順] - 期限が now より前の状態で suppressed を呼び出す。
    // Assert
    EXPECT_EQ(0, actual_equal); // [確認_正常系] - 期限が now と同じで 0 であること。
    EXPECT_EQ(0, actual_past);  // [確認_正常系] - 期限が now より前で 0 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 双方向で、相手が切断と判定されている場合に抑制せず、期限を 0 へ戻すことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_bidir_dead_peer_clears_request)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.health_alive, 0, CPLAT_MEMORY_ORDER_RELEASE);
    flow_test_atomic_optional_time_store(
        &ctx.flow_request_expire_at, potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(2000U)));
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    // [状態] - 双方向の送信者で、相手が切断と判定され、期限が先の状態にする。
    // Pre-Assert
    // Act
    int actual_ret = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span,
                                                           &allowance); // [手順] - suppressed を呼び出す。
    uint64_t expire_after = flow_test_optional_to_ms(flow_test_atomic_optional_time_load(&ctx.flow_request_expire_at));
    // Assert
    EXPECT_EQ(0, actual_ret);    // [確認_正常系] - 0 であること。
    EXPECT_EQ(0U, expire_after); // [確認_正常系] - 期限が 0 へ戻ること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 双方向で、close の開始後は抑制しないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_bidir_close_requested)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    flow_test_atomic_optional_time_store(
        &ctx.flow_request_expire_at, potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(2000U)));
    cplat_atomic_store_i32(&ctx.close_requested, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    // [状態] - 期限が先で相手が生きていても、close が開始された状態にする。
    // Pre-Assert
    // Act
    int actual_ret = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span,
                                                           &allowance); // [手順] - suppressed を呼び出す。
    // Assert
    EXPECT_EQ(0, actual_ret); // [確認_正常系] - 0 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// multicast で、要求の可能性がない (flow_request_pending が 0) 場合に、管理表を走査せず 0 を返すことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_oneway_without_pending_skips_scan)
{
    // Arrange
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.flow_request_pending, 0, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    // [状態] - multicast の送信者で、flow_request_pending を 0 にする。
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_receiver_flow_suppressed(_, _, _, _, _))
        .Times(0); // [Pre-Assert確認_異常系] - potr_internal_receiver_flow_suppressed() が呼び出されないこと。
    // Act
    int actual_ret = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span,
                                                           &allowance); // [手順] - suppressed を呼び出す。
    // Assert
    EXPECT_EQ(0, actual_ret); // [確認_正常系] - 0 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 片方向 UDP で、受信者の管理表が抑制を返し、要求が残っている場合に 1 を返し、flow_request_pending が 1 のままであることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_oneway_requesting_keeps_pending)
{
    // Arrange
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    // [状態] - 片方向 UDP の送信者で、flow_request_pending を 1 にする。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_receiver_flow_suppressed() が now_at = 1000 で 1 回呼び出されること。
    // [Pre-Assert手順] - 要求中の受信者が 1 台あり、抑制 (期限 1030) を返す。
    EXPECT_CALL(mock_porter, potr_internal_receiver_flow_suppressed(_, _, _, _, _))
        .WillOnce(
            [](potr_context *context, cplat_monotonic_time, uint32_t, size_t *requesting,
               potr_internal_optional_monotonic_time *until_at)
            {
                context->flow_receiver_limit_stalled = 1;
                *requesting = 1U;
                *until_at = potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(1030U));
                return 1;
            });
    // Act
    int actual_ret = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span,
                                                           &allowance); // [手順] - suppressed を呼び出す。
    int pending = cplat_atomic_load_i32(&ctx.flow_request_pending, CPLAT_MEMORY_ORDER_ACQUIRE);
    // Assert
    EXPECT_EQ(1, actual_ret); // [確認_正常系] - 1 であること。
    // [確認_正常系] - 最初の再問い合わせ予定が受信者の期限までの残り 30 [ms] より早いため、その間隔を待つこと。
    EXPECT_EQ(static_cast<int64_t>(POTR_FLOW_QUERY_INITIAL_INTERVAL_MS), flow_test_timespan_to_ms(wait_span));
    EXPECT_EQ(1, pending); // [確認_正常系] - flow_request_pending が 1 のままであること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 片方向 UDP で、受信者の管理表が抑制せず requesting が 0 の場合に 0 を返し、flow_request_pending が 0 になることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_oneway_no_requesting_clears_pending)
{
    // Arrange
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    // [状態] - 片方向 UDP の送信者で、flow_request_pending を 1 にする。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_receiver_flow_suppressed() が 1 回呼び出されること。
    // [Pre-Assert手順] - 要求中の受信者がなく、抑制しない (0) を返す。
    EXPECT_CALL(mock_porter, potr_internal_receiver_flow_suppressed(_, _, _, _, _))
        .WillOnce(
            [](potr_context *, cplat_monotonic_time, uint32_t, size_t *requesting,
               potr_internal_optional_monotonic_time *until_at)
            {
                *requesting = 0U;
                *until_at = potr_internal_optional_monotonic_time_none();
                return 0;
            });
    // Act
    int actual_ret = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span,
                                                           &allowance); // [手順] - suppressed を呼び出す。
    int pending = cplat_atomic_load_i32(&ctx.flow_request_pending, CPLAT_MEMORY_ORDER_ACQUIRE);
    // Assert
    EXPECT_EQ(0, actual_ret); // [確認_正常系] - 0 であること。
    EXPECT_EQ(0, pending);    // [確認_正常系] - flow_request_pending が 0 になること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 片方向 UDP で、抑制しないが要求中の受信者が残っている場合に 0 を返し、flow_request_pending が 1 のままであることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_oneway_requesting_below_condition_keeps_pending)
{
    // Arrange
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    // [状態] - 片方向 UDP の送信者で、flow_request_pending を 1 にする。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_receiver_flow_suppressed() が 1 回呼び出されること。
    // [Pre-Assert手順] - 要求中の受信者が 2 台あり、抑制の条件には達しない (0) を返す。
    EXPECT_CALL(mock_porter, potr_internal_receiver_flow_suppressed(_, _, _, _, _))
        .WillOnce(
            [](potr_context *, cplat_monotonic_time, uint32_t, size_t *requesting,
               potr_internal_optional_monotonic_time *until_at)
            {
                *requesting = 2U;
                *until_at = potr_internal_optional_monotonic_time_none();
                return 0;
            });
    // Act
    int actual_ret = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span,
                                                           &allowance); // [手順] - suppressed を呼び出す。
    int pending = cplat_atomic_load_i32(&ctx.flow_request_pending, CPLAT_MEMORY_ORDER_ACQUIRE);
    // Assert
    EXPECT_EQ(0, actual_ret); // [確認_正常系] - 0 であること。
    EXPECT_EQ(1, pending);    // [確認_正常系] - flow_request_pending が 1 のままであること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードでは suppressed が常に 0 を返すことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_multi_peer_is_always_zero)
{
    // Arrange
    enable_multi_peer();
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    flow_test_atomic_optional_time_store(
        &ctx.flow_request_expire_at, potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(2000U)));
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    // [状態] - N:1 モードで、期限が先で相手が生きている状態にする。
    // Pre-Assert
    // Act
    int actual_ret = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span,
                                                           &allowance); // [手順] - suppressed を呼び出す。
    // Assert
    EXPECT_EQ(0, actual_ret); // [確認_正常系] - 0 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// RAW 系の通信種別では suppressed が常に 0 を返すことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_raw_types_are_always_zero)
{
    // Arrange
    potr_type types[] = {POTR_TYPE_UNICAST_RAW, POTR_TYPE_MULTICAST_RAW, POTR_TYPE_BROADCAST_RAW};
    int actual_rets[3] = {};
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.flow_request_pending, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    flow_test_atomic_optional_time_store(
        &ctx.flow_request_expire_at, potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(2000U)));
    // [状態] - 要求が残り、期限が先で相手が生きている状態にする (ループ 3 回)。
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_receiver_flow_suppressed(_, _, _, _, _))
        .Times(0); // [Pre-Assert確認_異常系] - potr_internal_receiver_flow_suppressed() が呼び出されないこと。
    // Act
    for (size_t i = 0; i < 3; i++)
    {
        ctx.service.type = types[i];
        actual_rets[i] =
            potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span, &allowance);
    }
    // [手順] - RAW 系の 3 種別で suppressed を呼び出し、戻り値を記録する。
    // Assert
    for (size_t i = 0; i < 3; i++)
    {
        EXPECT_EQ(0, actual_rets[i]); // [確認_正常系] - 戻り値が 0 であること。(確認 3 回)
    }
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードで、期限が先で相手が生きており close 前の場合に peer_state が 1 を返し、deferred を返すことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, peer_state_active)
{
    // Arrange
    enable_multi_peer();
    potr_internal_optional_monotonic_time_set(&peer10->flow_request_expire_at, flow_test_monotonic_from_ms(1500U));
    peer10->flow_deferred_entries = 3;
    cplat_atomic_store_i32(&peer10->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    int deferred = -1;
    // [状態] - N:1 モードで、ピア 10 の期限が先、相手が生きている、保留が 3 件の状態にする。
    // Pre-Assert
    // Act
    int actual_ret = potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U), &deferred,
                                                           nullptr); // [手順] - ピア 10 で peer_state を呼び出す。
    // Assert
    EXPECT_EQ(1, actual_ret);                              // [確認_正常系] - 1 であること。
    EXPECT_EQ(3, deferred);                                // [確認_正常系] - deferred がピアの保留件数 3 であること。
    EXPECT_EQ((std::vector<potr_peer_id>{10U}), find_ids); // [確認_正常系] - ピア 10 を検索したこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードで、期限切れ、切断、close 開始、ピアなしのいずれでも peer_state が 0 を返すことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, peer_state_inactive_cases)
{
    // Arrange
    enable_multi_peer();
    int deferred_expired = -1;
    int deferred_dead = -1;
    int deferred_closing = -1;
    int deferred_missing = -1;
    peer10->flow_deferred_entries = 2;
    // [状態] - N:1 モードにし、ピア 10 の保留を 2 件にする。
    // Pre-Assert
    // Act
    potr_internal_optional_monotonic_time_set(&peer10->flow_request_expire_at, flow_test_monotonic_from_ms(1000U));
    cplat_atomic_store_i32(&peer10->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    int actual_expired =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U), &deferred_expired,
                                              nullptr); // [手順] - 期限が now と同じ状態で呼び出す。
    potr_internal_optional_monotonic_time_set(&peer10->flow_request_expire_at, flow_test_monotonic_from_ms(1500U));
    cplat_atomic_store_i32(&peer10->health_alive, 0, CPLAT_MEMORY_ORDER_RELEASE);
    int actual_dead =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U), &deferred_dead,
                                              nullptr); // [手順] - health_alive が 0 の状態で呼び出す。
    cplat_atomic_store_i32(&peer10->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&ctx.close_requested, 1, CPLAT_MEMORY_ORDER_RELEASE);
    int actual_closing =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U), &deferred_closing,
                                              nullptr); // [手順] - close_requested が 1 の状態で呼び出す。
    cplat_atomic_store_i32(&ctx.close_requested, 0, CPLAT_MEMORY_ORDER_RELEASE);
    int actual_missing =
        potr_internal_flow_control_peer_state(&ctx, 99U, flow_test_monotonic_from_ms(1000U), &deferred_missing,
                                              nullptr); // [手順] - 存在しないピア 99 で呼び出す。
    // Assert
    EXPECT_EQ(0, actual_expired);   // [確認_正常系] - 期限切れで 0 であること。
    EXPECT_EQ(2, deferred_expired); // [確認_正常系] - 期限切れでも deferred がピアの保留件数であること。
    EXPECT_EQ(0, actual_dead);      // [確認_正常系] - health_alive が 0 で 0 であること。
    EXPECT_EQ(2, deferred_dead);    // [確認_正常系] - health_alive が 0 でも deferred がピアの保留件数であること。
    EXPECT_EQ(0, actual_closing);   // [確認_正常系] - close_requested が 1 で 0 であること。
    EXPECT_EQ(2, deferred_closing); // [確認_正常系] - close_requested が 1 でも deferred がピアの保留件数であること。
    EXPECT_EQ(0, actual_missing);   // [確認_正常系] - ピアが見つからない場合に 0 であること。
    EXPECT_EQ(0, deferred_missing); // [確認_正常系] - ピアが見つからない場合に deferred が 0 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードでない場合に peer_state が 0 を返し、deferred が 0 になることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, peer_state_without_multi_peer)
{
    // Arrange
    int deferred = -1;
    // [状態] - N:1 モードでない状態にする (deferred は -1 で初期化する)。
    // Pre-Assert
    // Act
    int actual_ret = potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U), &deferred,
                                                           nullptr); // [手順] - peer_state を呼び出す。
    // Assert
    EXPECT_EQ(0, actual_ret); // [確認_正常系] - 0 であること。
    EXPECT_EQ(0, deferred);   // [確認_正常系] - deferred が 0 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 採用後の最初の呼び出しで、解除の状態と送出上限 (次に受信する通番 + 許可数) を 1 回だけ送出することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, on_received_first_notification_carries_send_limit)
{
    // Arrange
    // [状態] - 容量 1000、要求 80%、解除 60%、max_payload 100 で start する (要求のしきい値 800、許可数 9)。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 10U, 0); // [手順] - 次に受信する通番 10 で、PING の受理として on_received を呼び出す。
    received(POTR_PEER_NA, 11U, 0); // [手順] - 次に受信する通番 11 で、もう一度 PING の受理として呼び出す。
    // Assert
    EXPECT_EQ(std::vector<uint8_t>{kResume}, states); // [確認_正常系] - 状態が解除のパケットを 1 回だけ組み立てること。
    EXPECT_EQ(std::vector<uint32_t>{19U}, limits);    // [確認_正常系] - 送出上限が 10 + 9 であること。
    EXPECT_EQ(1, sendto_count);                       // [確認_正常系] - 1 回送出すること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 許可数が、占有量が 0、しきい値の前、しきい値ちょうど、しきい値の超過で正しく計算されることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, send_allowance_by_occupancy)
{
    // Arrange
    const size_t occupancies[4] = {0U, 750U, 800U, 801U};
    const uint32_t expected_limits[4] = {19U, 11U, 11U, 10U};
    const uint8_t expected_states[4] = {kResume, kResume, kResume, kSuppress};
    uint32_t actual_limits[4] = {};
    uint8_t actual_states[4] = {};
    size_t actual_counts[4] = {};
    // [状態] - 占有量 0、750、800、801 の 4 通りを用意する (ループ 4 回)。
    // Pre-Assert
    // Act
    for (size_t i = 0; i < 4; i++)
    {
        // [状態確認] - potr_internal_flow_control_start() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
        if (occupancies[i] != 0U)
        {
            admit(POTR_PEER_NA, occupancies[i]);
        }
        clear_records();
        received(POTR_PEER_NA, 10U);
        actual_counts[i] = limits.size();
        actual_limits[i] = limits.empty() ? 0U : limits.back();
        actual_states[i] = states.empty() ? 0U : states.back();
        potr_internal_flow_control_stop(&ctx);
    }
    // [手順] - start、占有量の admit()、次に受信する通番 10 での on_received、stop を順に行い、送出の記録を取る。
    // Assert
    for (size_t i = 0; i < 4; i++)
    {
        EXPECT_EQ(1U, actual_counts[i]); // [確認_正常系] - 送出上限を 1 回送出すること。(確認 4 回)
        // [確認_正常系] - 送出上限が 10 + 許可数 (9、1、1、0) であること。(確認 4 回)
        EXPECT_EQ(expected_limits[i], actual_limits[i]);
        // [確認_正常系] - しきい値以下は解除、しきい値の超過 (要求中) は抑制の要求であること。(確認 4 回)
        EXPECT_EQ(expected_states[i], actual_states[i]);
    }
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 前回知らせた範囲の半分以上を受信した DATA パケットで、送出上限の更新を送出することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, update_after_half_of_notified_range)
{
    // Arrange
    // [状態] - 既定の構成で start する (許可数 9)。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(POTR_PEER_NA, 0U); // [状態] - 次に受信する通番 0 で、送出上限 9 を知らせる。
    // Pre-Assert
    // Act
    for (uint32_t next_seq = 1U; next_seq <= 4U; next_seq++)
    {
        received(POTR_PEER_NA, next_seq);
    }
    // [手順] - 次に受信する通番 1 から 4 で、DATA パケットの処理として on_received を呼び出す (ループ 4 回)。
    size_t count_before_half = limits.size();
    received(POTR_PEER_NA, 5U); // [手順] - 次に受信する通番 5 (範囲 9 の半分以上) で呼び出す。
    for (uint32_t next_seq = 6U; next_seq <= 9U; next_seq++)
    {
        received(POTR_PEER_NA, next_seq);
    }
    // [手順] - 次に受信する通番 6 から 9 で呼び出す (更新後の範囲の半分に満たない。ループ 4 回)。
    // Assert
    EXPECT_EQ(1U, count_before_half);                    // [確認_正常系] - 範囲の半分に満たない間は更新しないこと。
    EXPECT_EQ((std::vector<uint32_t>{9U, 14U}), limits); // [確認_正常系] - 通番 5 で送出上限 5 + 9 へ更新すること。
    EXPECT_EQ((std::vector<uint8_t>{kResume, kResume}), states); // [確認_正常系] - 更新の状態が解除であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 占有量が解除のしきい値以上の間は更新せず、送出上限まで送り終えた時点で抑制の要求へ遷移することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, request_at_send_limit_when_occupancy_at_resume_threshold)
{
    // Arrange
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    admit(POTR_PEER_NA, 600U);  // [状態] - 占有量を解除のしきい値ちょうどの 600 にする (許可数 3)。
    received(POTR_PEER_NA, 0U); // [状態] - 次に受信する通番 0 で、送出上限 3 を知らせる。
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 1U); // [手順] - 次に受信する通番 1 で呼び出す。
    received(POTR_PEER_NA, 2U); // [手順] - 次に受信する通番 2 (範囲の半分以上) で呼び出す。
    size_t count_at_half = limits.size();
    received(POTR_PEER_NA, 3U); // [手順] - 次に受信する通番 3 (送出上限まで送り終えた) で呼び出す。
    std::vector<uint8_t> states_at_limit = states;
    potr_internal_flow_control_tick(&ctx,
                                    flow_test_monotonic_from_ms(1200U)); // [手順] - 再送周期の経過後に tick を呼ぶ。
    // Assert
    EXPECT_EQ(1U, count_at_half); // [確認_正常系] - 占有量が解除のしきい値以上の間は、半分を受信しても更新しないこと。
    // [確認_正常系] - 送り終えた時点で抑制の要求を送出すること。
    EXPECT_EQ((std::vector<uint8_t>{kResume, kSuppress}), states_at_limit);
    // [確認_正常系] - 要求中へ遷移したため、tick で抑制の要求を再送すること。
    EXPECT_EQ((std::vector<uint8_t>{kResume, kSuppress, kSuppress}), states);
    // [確認_正常系] - 抑制の要求と再送にも送出上限 3 + 3 を載せること。
    EXPECT_EQ((std::vector<uint32_t>{3U, 6U, 6U}), limits);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 送出上限まで送り終えた時点で、占有量が解除のしきい値を下回っていれば更新を送出することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, update_at_send_limit_when_occupancy_below_resume_threshold)
{
    // Arrange
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    admit(POTR_PEER_NA, 500U);  // [状態] - 占有量を 500 にする (許可数 4)。
    received(POTR_PEER_NA, 0U); // [状態] - 次に受信する通番 0 で、送出上限 4 を知らせる。
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 4U); // [手順] - 次に受信する通番 4 (送出上限まで送り終えた) で呼び出す。
    // Assert
    EXPECT_EQ((std::vector<uint8_t>{kResume, kResume}), states); // [確認_正常系] - 更新 (状態は解除) を送出すること。
    EXPECT_EQ((std::vector<uint32_t>{4U, 8U}), limits);          // [確認_正常系] - 送出上限が 4 + 4 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// DATA パケットの処理でない呼び出し (data_packet が 0) では、最初の送出だけを行い、更新しないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, non_data_call_does_not_update)
{
    // Arrange
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 0U, 0); // [手順] - 次に受信する通番 0 で、PING の受理として呼び出す。
    received(POTR_PEER_NA, 9U, 0); // [手順] - 次に受信する通番 9 (送出上限ちょうど) で、PING の受理として呼び出す。
    // Assert
    EXPECT_EQ(std::vector<uint32_t>{9U}, limits); // [確認_正常系] - 最初の送出上限 9 だけを送出すること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 抑制の要求と解除のパケットにも、その時点の送出上限を載せることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, request_and_resume_carry_send_limit)
{
    // Arrange
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(POTR_PEER_NA, 20U, 0); // [状態] - 次に受信する通番 20 で、送出上限 29 を知らせる。
    // Pre-Assert
    // Act
    admit_repeat(POTR_PEER_NA, 100U, 9);                          // [手順] - 占有量 900 にして抑制の要求を発生させる。
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 301U); // [手順] - 301 [byte] を release する (占有量 599)。
    // Assert
    // [確認_正常系] - 最初、要求、解除の順に送出すること。
    EXPECT_EQ((std::vector<uint8_t>{kResume, kSuppress, kResume}), states);
    // [確認_正常系] - 要求は 20 + 0、解除は 20 + ((800 - 599) ÷ 100 + 1) の送出上限を載せること。
    EXPECT_EQ((std::vector<uint32_t>{29U, 20U, 23U}), limits);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 最初の送出に失敗した場合は、tick が成功するまで送出し直すことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, tick_retries_first_notification_until_sent)
{
    // Arrange
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    sendto_result = POTR_ERR_IO; // [状態] - potr_internal_udp_sendto() を失敗させる。
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 0U, 0); // [手順] - 次に受信する通番 0 で呼び出す (送出は失敗する)。
    potr_internal_flow_control_tick(&ctx,
                                    flow_test_monotonic_from_ms(5000U)); // [手順] - tick を呼ぶ (送出は失敗する)。
    int count_after_failures = sendto_count;
    sendto_result = CPLAT_OK;
    potr_internal_flow_control_tick(&ctx,
                                    flow_test_monotonic_from_ms(5200U)); // [手順] - 送出を成功させて tick を呼ぶ。
    potr_internal_flow_control_tick(&ctx, flow_test_monotonic_from_ms(5400U)); // [手順] - もう一度 tick を呼ぶ。
    // Assert
    EXPECT_EQ(2, count_after_failures); // [確認_異常系] - 失敗の間は、呼び出しと tick のたびに送出を試みること。
    EXPECT_EQ(3, sendto_count);         // [確認_正常系] - 成功した後の tick では送出しないこと。
    EXPECT_EQ((std::vector<uint32_t>{9U, 9U, 9U}), limits); // [確認_正常系] - 同じ送出上限で送出し直すこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 相手のセッションの変更と、次に受信する通番の後退で、送出上限を知らせ直すことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, renotify_on_session_change_and_backward_sequence)
{
    // Arrange
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(POTR_PEER_NA, 0U, 0, 1U); // [状態] - セッション 1、次に受信する通番 0 で、送出上限 9 を知らせる。
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 100U, 1, 2U); // [手順] - セッション 2、次に受信する通番 100 で呼び出す。
    received(POTR_PEER_NA, 50U, 1, 2U);  // [手順] - 同じセッションで、次に受信する通番 50 (後退) で呼び出す。
    // Assert
    // [確認_正常系] - セッションの変更と通番の後退のそれぞれで、新しい送出上限を知らせること。
    EXPECT_EQ((std::vector<uint32_t>{9U, 109U, 59U}), limits);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 容量超過で受信を再開しない相手には、送出上限を知らせないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, refused_account_is_not_notified)
{
    // Arrange
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // [状態] - 容量を超える admit() の呼び出しで、受信を再開しない状態にする。
    // [状態確認] - admit() の戻り値が POTR_ERR_FULL であること。
    ASSERT_EQ(POTR_ERR_FULL, admit(POTR_PEER_NA, 1001U));
    clear_records();
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 10U); // [手順] - on_received を呼び出す。
    // Assert
    EXPECT_TRUE(states.empty()); // [確認_正常系] - フロー制御パケットを組み立てないこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードで、PING だけを受けて解放されたピアの記録を、tick が解放することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, multi_peer_tick_frees_account_of_released_peer)
{
    // Arrange
    enable_multi_peer();
    // [状態] - N:1 モードにし、peers_mutex を生成する。
    // [状態] - 既定の構成で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    received(12U, 0U, 0); // [状態] - 存在しないピア 12 の PING を受理する (送出先がなく送出しない)。
    // Pre-Assert
    // Act
    potr_internal_flow_control_tick(&ctx, flow_test_monotonic_from_ms(1000U)); // [手順] - tick を呼ぶ。
    size_t find_after_first = find_ids.size();
    potr_internal_flow_control_tick(&ctx, flow_test_monotonic_from_ms(1200U)); // [手順] - もう一度 tick を呼ぶ。
    // Assert
    // [確認_正常系] - 記録を作るとき、最初の通知、最初の tick でピア 12 を検索し、2 回目の tick では検索しないこと。
    EXPECT_EQ((std::vector<potr_peer_id>{12U, 12U, 12U}), find_ids);
    EXPECT_EQ(3U, find_after_first); // [確認_正常系] - 最初の tick の時点で検索が 3 回であること。
    EXPECT_TRUE(states.empty());     // [確認_正常系] - フロー制御パケットを組み立てないこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 双方向で、送出上限の手前では抑制せずに送出できる数を返し、送出上限で抑制することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_bidir_send_limit)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    flow_test_atomic_time_store(&ctx.flow_limit_received_at, flow_test_monotonic_from_ms(900U));
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 103U, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    // [状態] - 双方向の送信者で、相手が生きており、要求なしで送出上限 103 (時刻 900 に受けた) を保持する。
    // Pre-Assert
    // Act
    ctx.send_window.next_seq = 100U;
    int actual_below = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span,
                                                             &allowance); // [手順] - 次の通番 100 で呼び出す。
    uint32_t allowance_below = allowance;
    ctx.send_window.next_seq = 103U;
    int actual_reached = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span,
                                                               &allowance); // [手順] - 次の通番 103 で呼び出す。
    // Assert
    EXPECT_EQ(0, actual_below);     // [確認_正常系] - 送出上限の手前では抑制しないこと。
    EXPECT_EQ(3U, allowance_below); // [確認_正常系] - 送出できる数が 103 − 100 であること。
    EXPECT_EQ(1, actual_reached);   // [確認_正常系] - 送出上限に達したら抑制すること。
    // [確認_正常系] - 最初の問い合わせまでの 10 [ms] を待機上限とすること。
    EXPECT_EQ(10, flow_test_timespan_to_ms(wait_span));
    // [確認_正常系] - 止まった時点 1000 を記録すること。
    EXPECT_EQ(1000U, flow_test_optional_to_ms(ctx.flow_limit_stalled_at));
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 双方向で、送出上限で止まった時点から有効期限が経過すると相手なしへ遷移し、次のパケットを受けると未通知へ戻ることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_bidir_send_limit_expires_after_lifetime)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_window.next_seq = 103U;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    flow_test_atomic_time_store(&ctx.flow_limit_received_at, flow_test_monotonic_from_ms(900U));
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 103U, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    // [状態] - 次の通番が送出上限 103 に達した状態で、時刻 1000 に止まる (有効期限 1000 [ms])。
    // [状態確認] - suppressed の戻り値が 1 であること。
    ASSERT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span, &allowance));
    // Pre-Assert
    // Act
    int actual_before = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1999U), &wait_span,
                                                              &allowance); // [手順] - 時刻 1999 に呼び出す。
    int actual_expired = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2000U), &wait_span,
                                                               &allowance); // [手順] - 時刻 2000 に呼び出す。
    uint32_t allowance_expired = allowance;
    uint64_t limit_after_expired = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    flow_test_atomic_time_store(&ctx.flow_limit_received_at, flow_test_monotonic_from_ms(2100U));
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 103U, CPLAT_MEMORY_ORDER_RELEASE);
    int actual_again =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2100U), &wait_span, &allowance);
    // [手順] - 時刻 2100 に同じ送出上限のパケットを受けた状態で、時刻 2100 に呼び出す。
    // Assert
    EXPECT_EQ(1, actual_before);  // [確認_正常系] - 有効期限の経過前は抑制を続けること。
    EXPECT_EQ(0, actual_expired); // [確認_正常系] - 止まった時点から有効期限が経過したら再開すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, limit_after_expired); // [確認_正常系] - 「相手なし」へ遷移すること。
    EXPECT_EQ(UINT32_MAX, allowance_expired); // [確認_正常系] - 破棄した送出上限は上限なしとして扱うこと。
    EXPECT_EQ(1, actual_again); // [確認_正常系] - 次のフロー制御パケットを受けたら、再び送出上限に従うこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 双方向で、送出上限に達していても、相手を切断と判定した場合は相手なしへ戻し、close の開始後は無視することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, suppressed_bidir_send_limit_dead_peer_and_close)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_window.next_seq = 103U;
    flow_test_atomic_time_store(&ctx.flow_limit_received_at, flow_test_monotonic_from_ms(900U));
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    // [状態] - 双方向の送信者で、次の通番を 103 にする。
    // Pre-Assert
    // Act
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 103U, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&ctx.close_requested, 1, CPLAT_MEMORY_ORDER_RELEASE);
    int actual_closing =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span, &allowance);
    // [手順] - 送出上限に達し、close が開始された状態で呼び出す。
    cplat_atomic_store_i32(&ctx.close_requested, 0, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&ctx.health_alive, 0, CPLAT_MEMORY_ORDER_RELEASE);
    int actual_dead =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span, &allowance);
    // [手順] - 送出上限に達し、相手を切断と判定した状態で呼び出す。
    uint64_t limit_after_dead = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    // Assert
    EXPECT_EQ(0, actual_closing); // [確認_正常系] - close の開始後は送出上限を無視すること。
    EXPECT_EQ(0, actual_dead);    // [確認_正常系] - 相手を切断と判定した場合は抑制しないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, limit_after_dead); // [確認_正常系] - 「相手なし」へ戻すこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードで、ピアごとの送出上限で抑制し、有効期限の経過と切断で相手なしへ遷移することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, peer_state_send_limit)
{
    // Arrange
    enable_multi_peer();
    int deferred = -1;
    peer10->send_window.next_seq = 5U;
    peer10->flow_limit_received_at = flow_test_monotonic_from_ms(900U);
    cplat_atomic_store_i32(&peer10->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - N:1 モードで、ピア 10 の次の通番を 5、相手が生きている状態にする。
    // Pre-Assert
    // Act
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 6U;
    int actual_below = potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U), &deferred,
                                                             nullptr); // [手順] - 送出上限 6 で呼び出す。
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 5U;
    int actual_reached = potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U), &deferred,
                                                               nullptr); // [手順] - 送出上限 5 で呼び出す。
    int actual_expired =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(2000U), &deferred, nullptr);
    // [手順] - 止まった時点 1000 から有効期限 1000 [ms] が経過した時刻 2000 に呼び出す。
    uint64_t limit_after_expiry = peer10->flow_send_limit;
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 5U;
    peer10->flow_limit_received_at = flow_test_monotonic_from_ms(2500U);
    cplat_atomic_store_i32(&peer10->health_alive, 0, CPLAT_MEMORY_ORDER_RELEASE);
    int actual_dead =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(2500U), &deferred, nullptr);
    // [手順] - 新しい送出上限 5 を受けた後、相手を切断と判定した状態で呼び出す。
    // Assert
    EXPECT_EQ(0, actual_below);   // [確認_正常系] - 送出上限の手前では抑制しないこと。
    EXPECT_EQ(1, actual_reached); // [確認_正常系] - 送出上限に達したら抑制すること。
    EXPECT_EQ(0, actual_expired); // [確認_正常系] - 有効期限が経過したら抑制しないこと。
    // [確認_正常系] - 有効期限の経過で「相手なし」へ遷移すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, limit_after_expiry);
    EXPECT_EQ(0, actual_dead); // [確認_正常系] - 相手を切断と判定した場合は抑制しないこと。
    // [確認_正常系] - 切断の判定で「相手なし」へ遷移すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, peer10->flow_send_limit);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードで、ピアの送出上限までに送出できる数を出力し、ロックを取らない判定の記録があっても使わないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, peer_state_reports_allowance)
{
    // Arrange
    enable_multi_peer();
    int deferred = -1;
    uint32_t allowance_unlimited = 0U;
    uint32_t allowance_held = 0U;
    uint32_t allowance_reached = 0U;
    uint32_t allowance_missing = 0U;
    peer10->send_window.next_seq = 5U;
    peer10->flow_limit_received_at = flow_test_monotonic_from_ms(900U);
    potr_internal_optional_monotonic_time_set(&peer10->flow_last_data_send_at, flow_test_monotonic_from_ms(950U));
    cplat_atomic_store_i32(&peer10->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - N:1 モードで、ピア 10 の次の通番を 5、最後の DATA の送出を 950 [ms]、相手が生きている状態にする。
    // Pre-Assert
    // Act
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_UNLIMITED;
    int actual_unlimited = potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U),
                                                                 &deferred, &allowance_unlimited);
    // [手順] - 送出上限なしで呼び出す。
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 8U;
    (void)potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U), &deferred, nullptr);
    // [手順] - 送出上限 8 で、送出できる数を求めずに呼び出し、ロックを取らない判定の記録を作る。
    int actual_held = potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U), &deferred,
                                                            &allowance_held);
    // [手順] - 送出上限 8 で、送出できる数を求めて呼び出す。
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 5U;
    int actual_reached = potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U), &deferred,
                                                               &allowance_reached);
    // [手順] - 送出上限 5 (次の通番と同じ) で呼び出す。
    int actual_missing = potr_internal_flow_control_peer_state(&ctx, 99U, flow_test_monotonic_from_ms(1000U), &deferred,
                                                               &allowance_missing);
    // [手順] - 存在しないピア 99 で呼び出す。
    // Assert
    EXPECT_EQ(0, actual_unlimited);             // [確認_正常系] - 送出上限なしでは抑制しないこと。
    EXPECT_EQ(UINT32_MAX, allowance_unlimited); // [確認_正常系] - 送出上限なしでは UINT32_MAX を出力すること。
    EXPECT_EQ(0, actual_held);                  // [確認_正常系] - 送出上限の手前では抑制しないこと。
    EXPECT_EQ(3U, allowance_held); // [確認_正常系] - 記録があっても、送出上限 8 と次の通番 5 の差 3 を出力すること。
    EXPECT_EQ(1, actual_reached);  // [確認_正常系] - 送出上限に達したら抑制すること。
    EXPECT_EQ(UINT32_MAX, allowance_reached); // [確認_正常系] - 抑制する場合は UINT32_MAX を出力すること。
    EXPECT_EQ(0, actual_missing);             // [確認_正常系] - 存在しないピアは抑制しないこと。
    EXPECT_EQ(UINT32_MAX, allowance_missing); // [確認_正常系] - 存在しないピアでは UINT32_MAX を出力すること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 送出上限の判定で、上限なし・相手なし・未通知、循環をまたぐ比較、止まった時刻の記録が正しいことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, flow_send_limit_judge_cases)
{
    // Arrange
    potr_internal_optional_monotonic_time unset_at = potr_internal_optional_monotonic_time_none();
    potr_internal_optional_monotonic_time stalled_at =
        potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(777U));
    cplat_monotonic_time until_at = flow_test_monotonic_from_ms(0U);
    uint32_t judged_allowance = 0U;
    // [状態] - 止まった時刻の格納先を 777 で初期化する。
    // Pre-Assert
    // Act
    potr_internal_send_limit_state actual_unlimited = flow_send_limit_judge(
        POTR_FLOW_SEND_LIMIT_UNLIMITED, unset_at, &stalled_at, 10U, flow_test_monotonic_from_ms(1000U),
        flow_test_timespan_from_ms(1000), &until_at, &judged_allowance);
    // [手順] - 状態「上限なし」で判定する。
    potr_internal_optional_monotonic_time stalled_after_none = stalled_at;
    uint32_t allowance_none = judged_allowance;
    potr_internal_send_limit_state actual_no_peer = flow_send_limit_judge(
        POTR_FLOW_SEND_LIMIT_NO_PEER, unset_at, &stalled_at, 10U, flow_test_monotonic_from_ms(1000U),
        flow_test_timespan_from_ms(1000), &until_at, &judged_allowance);
    // [手順] - 状態「相手なし」で判定する。
    potr_internal_send_limit_state actual_unnotified_open = flow_send_limit_judge(
        POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 10U, unset_at, &stalled_at, 13U, flow_test_monotonic_from_ms(1000U),
        flow_test_timespan_from_ms(1000), &until_at, &judged_allowance);
    uint32_t allowance_unnotified = judged_allowance;
    // [手順] - 状態「未通知」(基準 10、初期の幅 4 で上限 14)、次の通番 13 で判定する。
    potr_internal_send_limit_state actual_unnotified_reached = flow_send_limit_judge(
        POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 10U, unset_at, &stalled_at, 14U, flow_test_monotonic_from_ms(1000U),
        flow_test_timespan_from_ms(1000), &until_at, &judged_allowance);
    // [手順] - 状態「未通知」(基準 10、上限 14)、次の通番 14 で判定する。
    potr_internal_optional_monotonic_time_clear(&stalled_at);
    potr_internal_send_limit_state actual_wrap = flow_send_limit_judge(
        POTR_FLOW_SEND_LIMIT_HELD | 2U, unset_at, &stalled_at, 0xFFFFFFFFU, flow_test_monotonic_from_ms(1000U),
        flow_test_timespan_from_ms(1000), &until_at, &judged_allowance);
    // [手順] - 送出上限 2、次の通番 0xFFFFFFFF (循環の直前) で判定する。
    uint32_t allowance_wrap = judged_allowance;
    potr_internal_send_limit_state actual_reached = flow_send_limit_judge(
        POTR_FLOW_SEND_LIMIT_HELD | 2U, unset_at, &stalled_at, 3U, flow_test_monotonic_from_ms(1000U),
        flow_test_timespan_from_ms(1000), &until_at, &judged_allowance);
    // [手順] - 送出上限 2、次の通番 3 (送出上限を 1 超えた) で判定する。
    // Assert
    EXPECT_EQ(POTR_SEND_LIMIT_OPEN, actual_unlimited); // [確認_正常系] - 上限なしは POTR_SEND_LIMIT_OPEN であること。
    EXPECT_EQ(POTR_SEND_LIMIT_OPEN, actual_no_peer);   // [確認_正常系] - 相手なしは POTR_SEND_LIMIT_OPEN であること。
    // [確認_正常系] - 止まった時刻を未設定へ戻すこと。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&stalled_after_none));
    EXPECT_EQ(UINT32_MAX, allowance_none);                   // [確認_正常系] - 送出できる数が UINT32_MAX であること。
    EXPECT_EQ(POTR_SEND_LIMIT_OPEN, actual_unnotified_open); // [確認_正常系] - 初期の幅の手前では OPEN であること。
    EXPECT_EQ(1U, allowance_unnotified);                     // [確認_正常系] - 残り 1 パケットであること。
    // [確認_正常系] - 初期の幅に達したら REACHED であること。
    EXPECT_EQ(POTR_SEND_LIMIT_REACHED, actual_unnotified_reached);
    EXPECT_EQ(POTR_SEND_LIMIT_OPEN, actual_wrap); // [確認_正常系] - 循環をまたぐ手前の通番では上限に達していないこと。
    EXPECT_EQ(3U, allowance_wrap);                // [確認_正常系] - 送出できる数が 3 (0xFFFFFFFF、0、1) であること。
    EXPECT_EQ(POTR_SEND_LIMIT_REACHED, actual_reached);     // [確認_正常系] - 送出上限を超えた通番で上限に達すること。
    EXPECT_EQ(1000U, flow_test_optional_to_ms(stalled_at)); // [確認_正常系] - 止まった時刻 1000 を記録すること。
    EXPECT_EQ(2000U, flow_test_monotonic_to_ms(until_at));  // [確認_正常系] - 破棄する時刻が 1000 + 1000 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードで、フロー制御パケットを受けたピアを、要求または送出上限を保持しているピアの数へ 1 回だけ数えることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, peer_tracking_counts_each_peer_once_on_packet)
{
    // Arrange
    enable_multi_peer();
    now_at = flow_test_monotonic_from_ms(5000U);
    potr_packet suppress = make_packet(kSuppressPayload);
    potr_packet resume = make_packet(kResumePayload);
    int idle_before = potr_internal_flow_control_peers_idle(&ctx);
    // [状態] - N:1 モードで、どのピアからもフロー制御パケットを受けていない状態にする。
    // Pre-Assert
    // Act
    potr_internal_flow_control_on_packet(&ctx, peer10, &suppress); // [手順] - ピア 10 から抑制の要求を受ける。
    int32_t count_after_first = cplat_atomic_load_i32(&ctx.flow_tracked_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    potr_internal_flow_control_on_packet(&ctx, peer10, &resume); // [手順] - ピア 10 から解除 (送出上限つき) を受ける。
    int32_t count_after_resume = cplat_atomic_load_i32(&ctx.flow_tracked_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    potr_internal_flow_control_on_packet(&ctx, peer11, &suppress); // [手順] - ピア 11 から抑制の要求を受ける。
    int32_t count_after_second = cplat_atomic_load_i32(&ctx.flow_tracked_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    int idle_after = potr_internal_flow_control_peers_idle(&ctx);
    // Assert
    EXPECT_EQ(1, idle_before);          // [確認_正常系] - 受ける前は、ピアの判定を省ける状態であること。
    EXPECT_EQ(1, count_after_first);    // [確認_正常系] - ピア 10 を 1 として数えること。
    EXPECT_EQ(1, count_after_resume);   // [確認_正常系] - 送出上限を保持するピア 10 を、二重に数えないこと。
    EXPECT_EQ(2, count_after_second);   // [確認_正常系] - ピア 11 を加えて 2 として数えること。
    EXPECT_EQ(1, peer10->flow_tracked); // [確認_正常系] - ピア 10 を数えている印が付くこと。
    EXPECT_EQ(1, peer11->flow_tracked); // [確認_正常系] - ピア 11 を数えている印が付くこと。
    EXPECT_EQ(0, idle_after);           // [確認_正常系] - 受けた後は、ピアの判定を省けない状態であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードで、要求の期限の経過と送出上限の破棄の両方を経たピアを、数から外すことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, peer_tracking_returns_to_zero_after_request_expiry_and_limit_discard)
{
    // Arrange
    enable_multi_peer();
    now_at = flow_test_monotonic_from_ms(5000U);
    potr_packet suppress = make_packet(kSuppressPayload);
    int deferred = -1;
    peer10->send_window.next_seq = 300U;
    cplat_atomic_store_i32(&peer10->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_flow_control_on_packet(&ctx, peer10, &suppress);
    // [状態] - 時刻 5000 にピア 10 から抑制の要求 (期限 6000、送出上限 300) を受け、次の通番を 300 (送出上限に到達) にする。
    // Pre-Assert
    // Act
    int actual_requesting =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(5500U), &deferred, nullptr);
    // [手順] - 要求の期限内の時刻 5500 に判定する (送出上限で止まった時点を 5500 と記録する)。
    int32_t count_requesting = cplat_atomic_load_i32(&ctx.flow_tracked_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    int actual_limited =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(6000U), &deferred, nullptr);
    // [手順] - 要求の期限 6000 に判定する (送出上限は止まった時点 5500 から有効期限内)。
    uint64_t expire_after_expiry = flow_test_optional_to_ms(peer10->flow_request_expire_at);
    int32_t count_limited = cplat_atomic_load_i32(&ctx.flow_tracked_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    int actual_discarded =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(6500U), &deferred, nullptr);
    // [手順] - 止まった時点 5500 から有効期限 1000 [ms] が経過した時刻 6500 に判定する。
    int32_t count_discarded = cplat_atomic_load_i32(&ctx.flow_tracked_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    // Assert
    EXPECT_EQ(1, actual_requesting);    // [確認_正常系] - 要求の期限内は抑制すること。
    EXPECT_EQ(1, count_requesting);     // [確認_正常系] - 要求を保持する間は 1 として数えること。
    EXPECT_EQ(1, actual_limited);       // [確認_正常系] - 要求の期限の経過後も、送出上限に達している間は抑制すること。
    EXPECT_EQ(0U, expire_after_expiry); // [確認_正常系] - 期限が経過した要求を、要求なし (0) へ戻すこと。
    EXPECT_EQ(1, count_limited);        // [確認_正常系] - 送出上限を保持する間は 1 のままであること。
    EXPECT_EQ(0, actual_discarded);     // [確認_正常系] - 送出上限の破棄の後は抑制しないこと。
    EXPECT_EQ(0, count_discarded); // [確認_正常系] - 要求と送出上限をどちらも持たないピアを数から外し、0 へ戻すこと。
    EXPECT_EQ(0, peer10->flow_tracked); // [確認_正常系] - ピア 10 を数えている印が外れること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードで、切断と判定したピアの要求と送出上限を取り消し、数から外すことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, peer_tracking_returns_to_zero_on_dead_peer)
{
    // Arrange
    enable_multi_peer();
    now_at = flow_test_monotonic_from_ms(5000U);
    potr_packet suppress = make_packet(kSuppressPayload);
    int deferred = -1;
    potr_internal_flow_control_on_packet(&ctx, peer10, &suppress);
    cplat_atomic_store_i32(&peer10->health_alive, 0, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - 時刻 5000 にピア 10 から抑制の要求を受け、その後に相手を切断と判定した状態にする。
    // Pre-Assert
    // Act
    int32_t count_before = cplat_atomic_load_i32(&ctx.flow_tracked_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    int actual_ret = potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(5500U), &deferred,
                                                           nullptr); // [手順] - 時刻 5500 に判定する。
    int32_t count_after = cplat_atomic_load_i32(&ctx.flow_tracked_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    // Assert
    EXPECT_EQ(1, count_before); // [確認_正常系] - 切断の判定の前は 1 として数えていること。
    EXPECT_EQ(0, actual_ret);   // [確認_正常系] - 切断と判定したピアは抑制しないこと。
    EXPECT_EQ(0, count_after);  // [確認_正常系] - 要求と送出上限を取り消したピアを数から外し、0 へ戻すこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 数の反映 (sync) と解放時の除外 (untrack) が、同じピアを二重に数えず、二重に外さないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, peer_sync_and_untrack_keep_count_consistent)
{
    // Arrange
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 5U;
    // [状態] - ピア 10 が送出上限を保持し、まだ数えていない状態にする。
    // Pre-Assert
    // Act
    potr_internal_flow_control_peer_sync(&ctx, peer10); // [手順] - 数へ反映する。
    potr_internal_flow_control_peer_sync(&ctx, peer10); // [手順] - 状態を変えずにもう一度反映する。
    int32_t count_synced = cplat_atomic_load_i32(&ctx.flow_tracked_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_UNLIMITED;
    potr_internal_optional_monotonic_time_clear(&peer10->flow_request_expire_at);
    potr_internal_flow_control_peer_sync(&ctx, peer10); // [手順] - 上限なし (通知済み) へ戻した後に反映する。
    int32_t count_cleared = cplat_atomic_load_i32(&ctx.flow_tracked_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    potr_internal_optional_monotonic_time_set(&peer10->flow_request_expire_at, flow_test_monotonic_from_ms(2000U));
    potr_internal_flow_control_peer_sync(&ctx, peer10);    // [手順] - 抑制の要求を保持した後に反映する。
    potr_internal_flow_control_peer_untrack(&ctx, peer10); // [手順] - ピアの解放と同じく数から外す。
    potr_internal_flow_control_peer_untrack(&ctx, peer10); // [手順] - もう一度外す。
    int32_t count_untracked = cplat_atomic_load_i32(&ctx.flow_tracked_peers, CPLAT_MEMORY_ORDER_ACQUIRE);
    // Assert
    EXPECT_EQ(1, count_synced);         // [確認_正常系] - 2 回反映しても 1 であること。
    EXPECT_EQ(0, count_cleared);        // [確認_正常系] - 要求と送出上限をどちらも持たなくなったら 0 へ戻すこと。
    EXPECT_EQ(0, count_untracked);      // [確認_正常系] - 解放で 0 へ戻し、2 回外しても負にならないこと。
    EXPECT_EQ(0, peer10->flow_tracked); // [確認_正常系] - ピア 10 を数えている印が外れていること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 初期の幅: 最初の通知まで 4 パケットで止まり、送出上限と上限なしのどちらでも解け、TCP では問い合わせを送出しないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, initial_width_blocks_at_four_and_unblocks_on_limit_or_unlimited)
{
    // Arrange
    const uint8_t unlimited_payload[POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE] = {
        (uint8_t)POTR_FLOW_CONTROL_STATE_UNLIMITED, 0U, 0U, 0U, 0U};
    potr_packet resume = make_packet(kResumePayload);
    potr_packet unlimited = make_packet(unlimited_payload, (uint16_t)POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE);
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - TCP 送信者で、未通知 (基準通番 0、初期の幅 4) の状態にする。
    // Pre-Assert
    // Act
    ctx.send_window.next_seq = 3U;
    int before_limit =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span, &allowance);
    uint32_t allowance_before = allowance;
    ctx.send_window.next_seq = 4U;
    int at_limit_first =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span, &allowance);
    cplat_timespan wait_tcp = wait_span;
    int at_limit_after_10ms =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1010U), &wait_span, &allowance);
    int sent_on_tcp = sendto_count;
    // [手順] - 次の通番 3 と 4 で判定し、TCP では 10 [ms] 経過しても問い合わせを送出しないことを確認する。
    potr_internal_flow_control_on_packet(&ctx, nullptr, &resume);
    int after_resume =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1020U), &wait_span, &allowance);
    // [手順] - 送出上限 300 の解除パケットを受理して判定する。
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 4U, CPLAT_MEMORY_ORDER_RELEASE);
    ctx.send_window.next_seq = 8U;
    int re_stalled =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1030U), &wait_span, &allowance);
    potr_internal_flow_control_on_packet(&ctx, nullptr, &unlimited);
    int after_unlimited =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1040U), &wait_span, &allowance);
    uint32_t allowance_unlimited = allowance;
    // [手順] - 未通知 (基準 4、上限 8) で止まった後、上限なしパケットを受理して判定する。
    // Assert
    EXPECT_EQ(0, before_limit);      // [確認_正常系] - 3 パケット目までは止まらないこと。
    EXPECT_EQ(1U, allowance_before); // [確認_正常系] - 残り 1 パケットであること。
    EXPECT_EQ(1, at_limit_first);    // [確認_正常系] - 4 パケットで止まること。
    // [確認_正常系] - TCP は問い合わせを行わず通常の待機上限であること。
    EXPECT_EQ(50, flow_test_timespan_to_ms(wait_tcp));
    EXPECT_EQ(1, at_limit_after_10ms);          // [確認_正常系] - 10 [ms] 後も止まり続けること。
    EXPECT_EQ(0, sent_on_tcp);                  // [確認_正常系] - TCP は問い合わせを送出しないこと。
    EXPECT_EQ(0, after_resume);                 // [確認_正常系] - 送出上限の通知で解けること。
    EXPECT_EQ(1, re_stalled);                   // [確認_正常系] - 未通知へ戻すと再び 4 パケットで止まること。
    EXPECT_EQ(0, after_unlimited);              // [確認_正常系] - 上限なしの通知でも解けること。
    EXPECT_EQ(UINT32_MAX, allowance_unlimited); // [確認_正常系] - 上限なしの送出可能数が UINT32_MAX であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 双方向 UDP で、止まっている間に 10 ms 後から 2 倍ずつ上限まで問い合わせを送出し、解けると元に戻り、抑制の要求だけでは送出しないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, query_backoff_reset_and_suppress_only_no_query)
{
    // Arrange
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_window.next_seq = 4U;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - 双方向 UDP 送信者で未通知 (上限 4) に達し、再送周期上限 200 [ms] の状態にする。
    // Pre-Assert
    // Act
    // Assert
    // [確認_正常系] - 1000 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    EXPECT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span, &allowance));
    // Act_2
    int count_at_start = sendto_count;
    // Assert_2
    // +10 ms -> 1 回目
    // [確認_正常系] - 1010 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    EXPECT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1010U), &wait_span, &allowance));
    // Act_3
    int count_10 = sendto_count;
    // Assert_3
    // +19 ms -> まだ
    // [確認_正常系] - 1029 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    EXPECT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1029U), &wait_span, &allowance));
    // Act_4
    int count_29 = sendto_count;
    // Assert_4
    // +20 ms -> 2 回目
    // [確認_正常系] - 1030 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    EXPECT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1030U), &wait_span, &allowance));
    // Act_5
    int count_30 = sendto_count;
    // Assert_5
    // +40 ms -> 3 回目
    // [確認_正常系] - 1070 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    EXPECT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1070U), &wait_span, &allowance));
    // +80 ms -> 4 回目
    // [確認_正常系] - 1150 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    EXPECT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1150U), &wait_span, &allowance));
    // +160 ms -> 5 回目
    // [確認_正常系] - 1310 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    EXPECT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1310U), &wait_span, &allowance));
    // +200 ms (上限) -> 6 回目
    // [確認_正常系] - 1510 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    EXPECT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1510U), &wait_span, &allowance));
    // Act_6
    int count_cap = sendto_count;
    // [手順] - 10, 20, 40, 80, 160, 200 [ms] の間隔で問い合わせを送出させる。
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 10U, CPLAT_MEMORY_ORDER_RELEASE);
    // Assert_6
    // [確認_正常系] - 1520 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 0 であること。
    EXPECT_EQ(0,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1520U), &wait_span, &allowance));
    // Act_7
    // [手順] - 送出上限を進めて止まりを解き、間隔を元に戻させる。
    flow_test_atomic_optional_time_store(
        &ctx.flow_request_expire_at, potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(2000U)));
    // Assert_7
    // [確認_正常系] - 1530 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    EXPECT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1530U), &wait_span, &allowance));
    // [確認_正常系] - 1550 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    EXPECT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1550U), &wait_span, &allowance));
    // Act_8
    int count_suppress_only = sendto_count;
    // [手順] - 抑制の要求だけで止まっている間に 20 [ms] 進める。
    flow_test_atomic_optional_time_store(&ctx.flow_request_expire_at, potr_internal_optional_monotonic_time_none());
    ctx.send_window.next_seq = 10U;
    // Assert_8
    // [確認_正常系] - 1600 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    EXPECT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1600U), &wait_span, &allowance));
    // Act_9
    cplat_timespan wait_after_reset = wait_span;
    // Assert_9
    // [確認_正常系] - 1610 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    EXPECT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1610U), &wait_span, &allowance));
    // Act_10
    // [手順] - 再び送出上限に達した 10 [ms] 後に問い合わせが送出されることを確認する。
    // Assert_10
    EXPECT_EQ(0, count_at_start);      // [確認_正常系] - 止まり始めた直後は問い合わせを送出しないこと。
    EXPECT_EQ(1, count_10);            // [確認_正常系] - 10 [ms] 後に 1 回目の問い合わせを送出すること。
    EXPECT_EQ(1, count_29);            // [確認_正常系] - 20 [ms] 未満では 2 回目を送出しないこと。
    EXPECT_EQ(2, count_30);            // [確認_正常系] - さらに 20 [ms] 後に 2 回目を送出すること。
    EXPECT_EQ(6, count_cap);           // [確認_正常系] - 上限 200 [ms] で 6 回送出すること。
    EXPECT_EQ(6, count_suppress_only); // [確認_正常系] - 抑制の要求だけでは問い合わせを送出しないこと。
    // [確認_正常系] - 解けた後は最初の間隔 10 [ms] に戻ること。
    EXPECT_EQ(10, flow_test_timespan_to_ms(wait_after_reset));
    EXPECT_EQ(7, sendto_count); // [確認_正常系] - 再停止の 10 [ms] 後に 7 回目を送出すること。
    // [確認_正常系] - 送出状態が「問い合わせ」であること。
    EXPECT_EQ((uint8_t)POTR_FLOW_CONTROL_STATE_QUERY, states.back());
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 双方向 UDP で、相手から何らかのパケットが届いている間は破棄せず、届かない場合だけ相手なしへ遷移し、再到着で未通知へ戻り問い合わせを送出することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, udp_expiry_keeps_limit_with_packets_and_recovers_from_no_peer)
{
    // Arrange
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    potr_packet ping = {};
    ping.flags = POTR_FLAG_PING;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_window.next_seq = 10U;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 10U, CPLAT_MEMORY_ORDER_RELEASE);
    flow_test_atomic_time_store(&ctx.flow_limit_received_at, flow_test_monotonic_from_ms(1000U));
    // [状態] - 時刻 1000 に送出上限 10 で止める (有効期限 1000 [ms])。
    // [状態確認] - potr_internal_flow_control_suppressed() の戻り値が 1 であること。
    ASSERT_EQ(1,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span, &allowance));
    // Pre-Assert
    // Act
    now_at = flow_test_monotonic_from_ms(1800U);
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &ping); // [手順] - 時刻 1800 に相手から PING を受ける。
    int still_held =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2500U), &wait_span, &allowance);
    // [手順] - 元の期限 (2000) を過ぎた時刻 2500 に判定する (PING 到着 1800 から 700 [ms])。
    int expired =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2800U), &wait_span, &allowance);
    // [手順] - PING 到着 1800 から有効期限 1000 [ms] 経過した時刻 2800 に判定する。
    uint64_t state_no_peer = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    int sendto_before_recovery = sendto_count;
    ctx.send_window.next_seq = 30U;
    now_at = flow_test_monotonic_from_ms(3000U);
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &ping);
    // [手順] - 相手なし状態で次の通番 30 のときに相手から PING を受ける。
    uint64_t state_recovered = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    // Assert
    EXPECT_EQ(1, still_held); // [確認_正常系] - パケットが届いている間は破棄しないこと。
    EXPECT_EQ(0, expired);    // [確認_正常系] - 何も届かずに有効期限が経過したら破棄すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, state_no_peer); // [確認_正常系] - 「相手なし」へ遷移すること。
    // [確認_正常系] - パケット到着で「その時点の通番 30 を基準とする未通知」へ戻ること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 30U, state_recovered);
    // [確認_正常系] - 未通知へ戻ると同時に問い合わせを 1 回送出すること。
    EXPECT_EQ(sendto_before_recovery + 1, sendto_count);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 片方向 unicast の送信側が、受信者未登録の間に初期の幅で止まり、問い合わせを送出し、有効期限後に相手なしへ遷移することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, unicast_oneway_initial_width_query_and_no_peer)
{
    // Arrange
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_window.next_seq = 4U;
    // [状態] - 片方向 unicast 送信者、受信者未登録 (flow_request_pending == 0)、次の通番 4 にする。
    // Pre-Assert
    // Act
    int stalled =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span, &allowance);
    cplat_timespan wait_initial = wait_span;
    int queried =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1010U), &wait_span, &allowance);
    int expired =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2000U), &wait_span, &allowance);
    uint64_t state_after = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    // [手順] - 時刻 1000 で初期の幅に到達し、1010 で問い合わせ、2000 で有効期限を経過させる。
    // Assert
    EXPECT_EQ(1, stalled); // [確認_正常系] - 初期の幅 4 で止まること。
    // [確認_正常系] - 最初の問い合わせまでの 10 [ms] を返すこと。
    EXPECT_EQ(10, flow_test_timespan_to_ms(wait_initial));
    EXPECT_EQ(1, queried);                                // [確認_正常系] - 10 [ms] 後も止まり続けること。
    EXPECT_EQ(1, sendto_count);                           // [確認_正常系] - 問い合わせを 1 回送出すること。
    EXPECT_EQ(0, expired);                                // [確認_正常系] - 有効期限の経過後は止まらないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, state_after); // [確認_正常系] - 「相手なし」へ遷移すること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードで、未通知の初期の幅、問い合わせ送出、相手パケットによる保持、相手なしからの復帰がピアごとに動くことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, multi_peer_initial_width_query_and_no_peer_recovery)
{
    // Arrange
    enable_multi_peer();
    int deferred = -1;
    potr_packet ping = {};
    ping.flags = POTR_FLAG_PING;
    peer10->peer_id = 10U;
    peer10->send_window.next_seq = 4U;
    cplat_atomic_store_i32(&peer10->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - N:1 ピア 10 が未通知 (基準 0、初期の幅 4)、次の通番 4、生存中の状態にする。
    // Pre-Assert
    // Act
    int stalled =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U), &deferred, nullptr);
    int queried =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1010U), &deferred, nullptr);
    int sent_after_10 = sendto_count;
    now_at = flow_test_monotonic_from_ms(1800U);
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    potr_internal_flow_control_on_peer_packet(&ctx, peer10, &ping);
    cplat_local_lock_unlock(ctx.peers_mutex);
    int kept = potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(2500U), &deferred, nullptr);
    int expired =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(2800U), &deferred, nullptr);
    uint64_t state_no_peer = peer10->flow_send_limit;
    int sent_before_recovery = sendto_count;
    peer10->send_window.next_seq = 20U;
    now_at = flow_test_monotonic_from_ms(3000U);
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    potr_internal_flow_control_on_peer_packet(&ctx, peer10, &ping);
    cplat_local_lock_unlock(ctx.peers_mutex);
    // [手順] - 未通知で停止、10 [ms] 後に問い合わせ、PING で保持、有効期限後に相手なし、PING 再到着で復帰を確認する。
    // Assert
    EXPECT_EQ(1, stalled);       // [確認_正常系] - 初期の幅 4 で止まること。
    EXPECT_EQ(1, queried);       // [確認_正常系] - 10 [ms] 後も止まり続けること。
    EXPECT_EQ(1, sent_after_10); // [確認_正常系] - 10 [ms] 後に問い合わせを 1 回送出すること。
    EXPECT_EQ(0, kept);          // [確認_正常系] - 未通知では PING が届いても停止開始からの期限で破棄すること。
    EXPECT_EQ(0, expired);       // [確認_正常系] - 何も届かずに有効期限が経過したら破棄すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, state_no_peer); // [確認_正常系] - 「相手なし」へ遷移すること。
    // [確認_正常系] - パケット再到着で次の通番 20 を基準とする未通知へ戻ること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 20U, peer10->flow_send_limit);
    EXPECT_EQ(sent_before_recovery + 1, sendto_count); // [確認_正常系] - 復帰時に問い合わせを送出すること。
    EXPECT_EQ(1, peer10->flow_tracked);                // [確認_正常系] - 未通知へ戻ったピアが追跡対象に戻ること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 送信が途切れた後の許可の短縮で、上限ありの小さいほうを採り、上限あり以外の状態を変えないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, flow_send_limit_clamp_initial_cases)
{
    // Arrange
    // Pre-Assert
    // Act
    uint64_t clamped = flow_send_limit_clamp_initial(POTR_FLOW_SEND_LIMIT_HELD | 100U, 10U);
    uint64_t kept_smaller = flow_send_limit_clamp_initial(POTR_FLOW_SEND_LIMIT_HELD | 12U, 10U);
    uint64_t wrapped = flow_send_limit_clamp_initial(POTR_FLOW_SEND_LIMIT_HELD | 50U, 0xFFFFFFFEU);
    uint64_t unnotified = flow_send_limit_clamp_initial(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 0U, 10U);
    uint64_t unlimited = flow_send_limit_clamp_initial(POTR_FLOW_SEND_LIMIT_UNLIMITED, 10U);
    uint64_t no_peer = flow_send_limit_clamp_initial(POTR_FLOW_SEND_LIMIT_NO_PEER, 10U);
    // [手順] - 各状態と通番で flow_send_limit_clamp_initial() を呼び出す。
    // Assert
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 14U, clamped); // [確認_正常系] - 10 + 4 と 100 の小さいほう 14 になること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 12U, kept_smaller); // [確認_正常系] - 12 < 14 のため 12 のままであること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 2U, wrapped); // [確認_正常系] - 循環をまたぐ 0xFFFFFFFE + 4 = 2 になること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 0U, unnotified); // [確認_正常系] - 未通知は変えないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNLIMITED, unlimited);        // [確認_正常系] - 上限なしは変えないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, no_peer);            // [確認_正常系] - 相手なしは変えないこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 送信が途切れた後の許可: 双方向 UDP と N:1 で有効期限ちょうどから短縮し、未満と TCP では短縮しないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, idle_send_reduces_allowance_on_udp_and_not_tcp)
{
    // Arrange
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    int deferred = -1;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_window.next_seq = 10U;
    potr_internal_optional_monotonic_time_set(&ctx.flow_last_data_send_at, flow_test_monotonic_from_ms(1000U));
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 100U, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - 双方向 UDP 送信者で最終 DATA 送出 1000、有効期限 1000、次の通番 10、送出上限 100 にする。
    // Pre-Assert
    // Act
    // Assert
    // [確認_正常系] - 1999 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 0 であること。
    EXPECT_EQ(0,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1999U), &wait_span, &allowance));
    // Act_2
    uint64_t limit_before = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    // Assert_2
    // [確認_正常系] - 2000 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 0 であること。
    EXPECT_EQ(0,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2000U), &wait_span, &allowance));
    // Act_3
    uint64_t limit_at_boundary = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    uint32_t allowance_after = allowance;
    // [手順] - 有効期限の 1 [ms] 前 (1999) とちょうど (2000) で判定する。
    ctx.service.type = POTR_TYPE_TCP;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 100U, CPLAT_MEMORY_ORDER_RELEASE);
    // Assert_3
    // [確認_正常系] - 5000 [ms] で判定した potr_internal_flow_control_suppressed() の戻り値が 0 であること。
    EXPECT_EQ(0,
              potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(5000U), &wait_span, &allowance));
    // Act_4
    uint64_t limit_tcp = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    // [手順] - TCP では有効期限経過後も短縮しないことを確認する。
    enable_multi_peer();
    peer10->peer_id = 10U;
    peer10->send_window.next_seq = 20U;
    potr_internal_optional_monotonic_time_set(&peer10->flow_last_data_send_at, flow_test_monotonic_from_ms(1000U));
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 100U;
    cplat_atomic_store_i32(&peer10->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    // Assert_4
    // [確認_正常系] - ピア 10 を 1999 [ms] で判定した potr_internal_flow_control_peer_state() の戻り値が 0 であること。
    EXPECT_EQ(0,
              potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1999U), &deferred, nullptr));
    // Act_5
    uint64_t peer_before = peer10->flow_send_limit;
    // Assert_5
    // [確認_正常系] - ピア 10 を 2000 [ms] で判定した potr_internal_flow_control_peer_state() の戻り値が 0 であること。
    EXPECT_EQ(0,
              potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(2000U), &deferred, nullptr));
    // Act_6
    uint64_t peer_after = peer10->flow_send_limit;
    // [手順] - N:1 ピア 10 で有効期限の 1 [ms] 前とちょうどで判定する。
    // Assert_6
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 100U, limit_before); // [確認_正常系] - 有効期限未満では短縮しないこと。
    // [確認_正常系] - 有効期限ちょうどで 10 + 4 へ短縮すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 14U, limit_at_boundary);
    EXPECT_EQ(4U, allowance_after);                           // [確認_正常系] - 許可数が初期の幅 4 になること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 100U, limit_tcp);   // [確認_正常系] - TCP では短縮しないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 100U, peer_before); // [確認_正常系] - N:1 で有効期限未満は短縮しないこと。
    // [確認_正常系] - N:1 で有効期限ちょうどで 20 + 4 へ短縮すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 24U, peer_after);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 逆方向の DATA への相乗り送出: 送出上限の取得、「前回知らせた範囲」の更新による更新パケット抑止、抑制/解除の継続、対象外構成の確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, piggyback_limit_updates_range_and_respects_mode)
{
    // Arrange
    uint32_t limit = 999U;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_RECEIVER;
    // [状態] - 双方向 UDP 受信側 (容量 1000、要求しきい値 800、解除しきい値 600、max_payload 100 -> 許可数 9)。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx)); // [状態確認] - 資源の生成に成功すること。
    // Pre-Assert
    // Act
    int before_seq = potr_internal_flow_control_piggyback_limit(&ctx, POTR_PEER_NA, &limit);
    uint32_t limit_before_seq = limit;
    // [手順] - まだ通番を受け取っていない状態で相乗りを試みる。
    potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, 1U, &session_ts, 10U, 0, 0U);
    int sent_after_initial = sendto_count;
    // [手順] - 初回 PING で next_seq=10 を登録する (notified_base=10, notified_limit=19)。
    potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, 1U, &session_ts, 11U, 1, 0U);
    potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, 1U, &session_ts, 12U, 1, 0U);
    potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, 1U, &session_ts, 13U, 1, 0U);
    potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, 1U, &session_ts, 14U, 1, 0U);
    int sent_before_piggyback = sendto_count;
    // [手順] - 4 個受信 (14 - 10 = 4 < 9/2) で更新パケットはまだ出ない。
    int piggybacked = potr_internal_flow_control_piggyback_limit(&ctx, POTR_PEER_NA, &limit);
    potr_internal_flow_control_piggyback_complete(&ctx, POTR_PEER_NA, limit, 1);
    uint32_t limit_piggybacked = limit;
    // [手順] - 逆方向 DATA に相乗りする (notified_base=14, notified_limit=23 に更新される)。
    potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, 1U, &session_ts, 15U, 1, 0U);
    int sent_after_fifth_data = sendto_count;
    // [手順] - 5 個目の DATA (next_seq=15) を処理しても、前回知らせた範囲が 14..23 に更新済みのため更新パケットが出ないこと。
    // Assert
    // [確認_正常系] - potr_internal_flow_control_admit() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_flow_control_admit(&ctx, POTR_PEER_NA, 1U, &session_ts, 850U));
    // Act_2
    int sent_after_suppress = sendto_count;
    potr_internal_flow_control_release(&ctx, POTR_PEER_NA, 300U);
    int sent_after_resume = sendto_count;
    // [手順] - 抑制の要求と解除は従来どおりフロー制御パケットで送出されることを確認する。
    // Assert_2
    EXPECT_EQ(0, before_seq);         // [確認_正常系] - 通番未受領の間は相乗りしないこと。
    EXPECT_EQ(0U, limit_before_seq);  // [確認_正常系] - 相乗りしない場合は 0 を格納すること。
    EXPECT_EQ(1, sent_after_initial); // [確認_正常系] - 初回通知はフロー制御パケット 1 回であること。
    // [確認_正常系] - 範囲の半分未満の受信では更新パケットを送出しないこと。
    EXPECT_EQ(sent_after_initial, sent_before_piggyback);
    EXPECT_EQ(1, piggybacked);         // [確認_正常系] - 通番受領後は相乗りできること。
    EXPECT_EQ(23U, limit_piggybacked); // [確認_正常系] - 14 + 9 = 23 が相乗りされること。
    // [確認_正常系] - DATA 相乗りで前回知らせた範囲が更新され、5 個目の DATA で更新パケットを送出しないこと。
    EXPECT_EQ(sent_before_piggyback, sent_after_fifth_data);
    // [確認_正常系] - 抑制の要求はフロー制御パケットで送出されること。
    EXPECT_EQ(sent_after_fifth_data + 1, sent_after_suppress);
    EXPECT_EQ(sent_after_suppress + 1, sent_after_resume); // [確認_正常系] - 解除はフロー制御パケットで送出されること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 対象外種別 (片方向・TCP) と上限なし構成では相乗りせず、fc->mutex も取得しないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, piggyback_limit_skips_non_bidir_and_unlimited_without_lock)
{
    // Arrange
    uint32_t limit = 77U;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.role = POTR_ROLE_RECEIVER;
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx)); // [状態確認] - unicast で資源を生成できること。
    potr_internal_flow_control_on_received(&ctx, POTR_PEER_NA, 1U, &session_ts, 10U, 0, 0U);
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 相乗り対象外の通信種別ではロックを取得しないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(_, _)).Times(0);
    // Act
    int ret_unicast = potr_internal_flow_control_piggyback_limit(&ctx, POTR_PEER_NA, &limit);
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    int ret_tcp = potr_internal_flow_control_piggyback_limit(&ctx, POTR_PEER_NA, &limit);
    // [手順] - unicast と tcp_bidir で相乗りを呼び出す。
    // Assert
    EXPECT_EQ(0, ret_unicast); // [確認_正常系] - 片方向 unicast では相乗りしないこと。
    EXPECT_EQ(0, ret_tcp);     // [確認_正常系] - TCP では相乗りしないこと。
    EXPECT_EQ(0U, limit);      // [確認_正常系] - 対象外では 0 を格納すること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 逆方向の DATA への相乗り受理: 未通知からの初回通知、先へ進む値の更新、古い値・同値・フラグなし・上限なしの無視 (1:1 と N:1)
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, piggyback_receive_advances_only_and_ignores_stale_or_unflagged)
{
    // Arrange
    potr_packet pkt = {};
    int wake_count = 0;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 0U, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態] - 1:1 双方向 UDP で未通知状態にする。
    ON_CALL(mock_porter, potr_internal_send_queue_wake_flow(&ctx.send_queue))
        .WillByDefault([&](potr_internal_send_queue *) { wake_count++; });
    // Pre-Assert
    // Act
    pkt.flags = (uint16_t)(POTR_FLAG_DATA | POTR_FLAG_SEND_LIMIT);
    pkt.ack_num = 50U;
    now_at = flow_test_monotonic_from_ms(2000U);
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &pkt);
    uint64_t after_first = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    int wake_after_first = wake_count;
    // [手順] - 未通知状態で送出上限 50 の相乗り DATA を受理する。
    pkt.ack_num = 45U;
    now_at = flow_test_monotonic_from_ms(2100U);
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &pkt);
    uint64_t after_stale = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    pkt.ack_num = 50U;
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &pkt);
    uint64_t after_equal = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    int wake_after_ignored = wake_count;
    // [手順] - 再送などの古い値 (45) と同値 (50) を受理する。
    pkt.flags = POTR_FLAG_DATA;
    pkt.ack_num = 999U;
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &pkt);
    uint64_t after_unflagged = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    // [手順] - POTR_FLAG_SEND_LIMIT が立っていない DATA は ack_num を無視する。
    pkt.flags = (uint16_t)(POTR_FLAG_DATA | POTR_FLAG_SEND_LIMIT);
    pkt.ack_num = 60U;
    now_at = flow_test_monotonic_from_ms(2200U);
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &pkt);
    uint64_t after_advance = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    // [手順] - 先へ進む値 (60) を受理する。
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 0xFFFFFFFEU, CPLAT_MEMORY_ORDER_RELEASE);
    pkt.ack_num = 5U;
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &pkt);
    uint64_t after_wrap = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    // [手順] - 循環をまたいで先へ進む値 (0xFFFFFFFE -> 5) を受理する。
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELEASE);
    pkt.ack_num = 100U;
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &pkt);
    uint64_t after_unlimited = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    // [手順] - 上限なし状態では相乗り DATA で上書きしない。
    enable_multi_peer();
    peer10->peer_id = 10U;
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 0U;
    pkt.flags = (uint16_t)(POTR_FLAG_DATA | POTR_FLAG_SEND_LIMIT);
    pkt.ack_num = 70U;
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    potr_internal_flow_control_on_peer_packet(&ctx, peer10, &pkt);
    uint64_t peer_first = peer10->flow_send_limit;
    pkt.ack_num = 65U;
    potr_internal_flow_control_on_peer_packet(&ctx, peer10, &pkt);
    uint64_t peer_stale = peer10->flow_send_limit;
    pkt.ack_num = 80U;
    potr_internal_flow_control_on_peer_packet(&ctx, peer10, &pkt);
    uint64_t peer_advance = peer10->flow_send_limit;
    cplat_local_lock_unlock(ctx.peers_mutex);
    // [手順] - N:1 ピアでも初回受理、古い値の無視、先へ進む値の更新を確認する。
    // Assert
    // [確認_正常系] - 未通知から初回通知として 50 を保持すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 50U, after_first);
    EXPECT_EQ(1, wake_after_first);                          // [確認_正常系] - 初回通知で送信スレッドを起こすこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 50U, after_stale); // [確認_正常系] - 古い値 45 を無視すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 50U, after_equal); // [確認_正常系] - 同値 50 を無視すること。
    // [確認_正常系] - 無視したパケットでは送信スレッドを起こさないこと。
    EXPECT_EQ(wake_after_first, wake_after_ignored);
    // [確認_正常系] - フラグなしの ack_num を無視すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 50U, after_unflagged);
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 60U, after_advance);  // [確認_正常系] - 先へ進む 60 へ更新すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 5U, after_wrap);      // [確認_正常系] - 循環をまたぐ 5 へ更新すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNLIMITED, after_unlimited); // [確認_正常系] - 上限なしを上書きしないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 70U, peer_first);     // [確認_正常系] - N:1 で未通知から 70 を保持すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 70U, peer_stale);     // [確認_正常系] - N:1 で古い値 65 を無視すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 80U, peer_advance);   // [確認_正常系] - N:1 で先へ進む 80 へ更新すること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 圧縮した DATA の展開後の大きさの最大値が max_payload より大きい場合に許可数が小さくなり、max_payload 以下では変わらないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, compressed_data_expanded_size_reduces_allowance_only_above_max_payload)
{
    // Arrange
    uint32_t report_below = 0U;
    uint32_t report_exact = 0U;
    uint32_t report_above = 0U;
    uint32_t report_after_smaller = 0U;
    uint32_t max_below = 0U;
    uint32_t max_exact = 0U;
    uint32_t max_above = 0U;
    uint32_t max_after_smaller = 0U;
    // [状態] - 容量 1000、要求 80% (800 [byte])、max_payload 100 [byte] で start する (既定の許可数 800 ÷ 100 + 1 = 9)。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 10U, 1, 1U, 80U);
    int held_below = potr_internal_flow_control_report_limit(&ctx, &report_below, &max_below);
    // [手順] - max_payload (100) 未満の展開後サイズ 80 [byte] を受信する。
    received(POTR_PEER_NA, 11U, 1, 1U, 100U);
    int held_exact = potr_internal_flow_control_report_limit(&ctx, &report_exact, &max_exact);
    // [手順] - max_payload (100) ちょうどの展開後サイズ 100 [byte] を受信する。
    received(POTR_PEER_NA, 12U, 1, 1U, 400U);
    int held_above = potr_internal_flow_control_report_limit(&ctx, &report_above, &max_above);
    // [手順] - max_payload を超える展開後サイズ 400 [byte] を受信する (許可数 800 ÷ 400 + 1 = 3)。
    received(POTR_PEER_NA, 13U, 1, 1U, 50U);
    int held_after_smaller = potr_internal_flow_control_report_limit(&ctx, &report_after_smaller, &max_after_smaller);
    // [手順] - より小さい 50 [byte] を受信しても、同一セッション内の最大値 400 [byte] が維持されることを確認する。
    // Assert
    EXPECT_EQ(1, held_below);         // [確認_正常系] - 80 [byte] 受信後に送出上限が取得できること。
    EXPECT_EQ(19U, report_below);     // [確認_正常系] - max_payload 未満では 10 + 9 = 19 で変わらないこと。
    EXPECT_EQ(9U, max_below);         // [確認_正常系] - max_payload 未満では許可数の上限が 9 であること。
    EXPECT_EQ(1, held_exact);         // [確認_正常系] - 100 [byte] 受信後に送出上限が取得できること。
    EXPECT_EQ(20U, report_exact);     // [確認_正常系] - max_payload ちょうどでは 11 + 9 = 20 で変わらないこと。
    EXPECT_EQ(9U, max_exact);         // [確認_正常系] - max_payload ちょうどでは許可数の上限が 9 であること。
    EXPECT_EQ(1, held_above);         // [確認_正常系] - 400 [byte] 受信後に送出上限が取得できること。
    EXPECT_EQ(15U, report_above);     // [確認_正常系] - 400 [byte] により許可数が 3 へ減り、12 + 3 = 15 になること。
    EXPECT_EQ(3U, max_above);         // [確認_正常系] - 400 [byte] により許可数の上限が 3 へ減ること。
    EXPECT_EQ(1, held_after_smaller); // [確認_正常系] - 50 [byte] 受信後も送出上限が取得できること。
    EXPECT_EQ(16U, report_after_smaller); // [確認_正常系] - 最大値 400 [byte] が維持され、13 + 3 = 16 になること。
    EXPECT_EQ(3U, max_after_smaller);     // [確認_正常系] - 最大値 400 [byte] が維持され、許可数の上限が 3 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// セッションの変更 (session_id または session_ts の変更) で展開後の大きさの最大値が 0 に戻ることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, compressed_data_max_size_resets_on_session_change)
{
    // Arrange
    cplat_utc_time next_ts = session_ts;
    next_ts.tv_sec += 1;
    // [状態] - 容量 1000、要求 80% (800 [byte])、max_payload 100 [byte] で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 10U, 1, 1U, 400U);
    // [手順] - セッション 1 で展開後サイズ 400 [byte] を受信する (初回通知: 10 + 3 = 13)。
    received(POTR_PEER_NA, 20U, 1, 2U, 0U);
    // [手順] - session_id を 2 へ変えて受信する (最大値が 0 に戻り、初回通知: 20 + 9 = 29)。
    received(POTR_PEER_NA, 21U, 1, 2U, 800U);
    // [手順] - セッション 2 で展開後サイズ 800 [byte] を受信する (最大値 800、許可数 2)。
    received(POTR_PEER_NA, 30U, 1, 2U, 0U, &next_ts);
    // [手順] - session_ts を変えて受信する (最大値が 0 に戻り、初回通知: 30 + 9 = 39)。
    // Assert
    // [確認_正常系] - セッション 1 は許可数 3、session_id 変更後と session_ts 変更後は最大値が 0 に戻り許可数 9 になること。
    EXPECT_EQ((std::vector<uint32_t>{13U, 29U, 39U}), limits);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// N:1 モードで、展開後の大きさの最大値がピアごとに独立して保持・リセットされることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, multi_peer_compressed_data_max_size_is_independent_per_peer)
{
    // Arrange
    enable_multi_peer();
    // [状態] - N:1 モード、容量 1000、要求 80% (800 [byte])、max_payload 100 [byte] で start する。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    uint32_t piggy_p10_before = 0U;
    uint32_t piggy_p11_before = 0U;
    uint32_t piggy_p10_after_reset = 0U;
    uint32_t piggy_p11_after_reset = 0U;
    // Pre-Assert
    // Act
    received(10U, 10U, 1, 1U, 400U);
    // [手順] - ピア 10 (セッション 1) で展開後サイズ 400 [byte] を受信する (許可数 3、送出上限 13)。
    received(11U, 10U, 1, 1U, 50U);
    // [手順] - ピア 11 (セッション 1) で max_payload 以下の 50 [byte] を受信する (許可数 9、送出上限 19)。
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    int held_p10_before = potr_internal_flow_control_piggyback_limit(&ctx, 10U, &piggy_p10_before);
    int held_p11_before = potr_internal_flow_control_piggyback_limit(&ctx, 11U, &piggy_p11_before);
    cplat_local_lock_unlock(ctx.peers_mutex);
    // [手順] - 各ピアの相乗り送出上限を取得する。
    received(10U, 20U, 1, 2U, 0U);
    // [手順] - ピア 10 だけセッションを 2 へ変更する (ピア 10 の最大値だけ 0 に戻り許可数 9)。
    received(11U, 11U, 1, 1U, 800U);
    // [手順] - ピア 11 で展開後サイズ 800 [byte] を受信する (ピア 11 の許可数 2)。
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    int held_p10_after = potr_internal_flow_control_piggyback_limit(&ctx, 10U, &piggy_p10_after_reset);
    int held_p11_after = potr_internal_flow_control_piggyback_limit(&ctx, 11U, &piggy_p11_after_reset);
    cplat_local_lock_unlock(ctx.peers_mutex);
    // [手順] - セッション変更後の各ピアの相乗り送出上限を取得する。
    // Assert
    EXPECT_EQ(1, held_p10_before);    // [確認_正常系] - ピア 10 の送出上限が取得できること。
    EXPECT_EQ(13U, piggy_p10_before); // [確認_正常系] - ピア 10 は 400 [byte] により 10 + 3 = 13 であること。
    EXPECT_EQ(1, held_p11_before);    // [確認_正常系] - ピア 11 の送出上限が取得できること。
    EXPECT_EQ(19U, piggy_p11_before); // [確認_正常系] - ピア 11 はピア 10 の影響を受けず 10 + 9 = 19 であること。
    EXPECT_EQ(1, held_p10_after);     // [確認_正常系] - セッション変更後のピア 10 の送出上限が取得できること。
    // [確認_正常系] - ピア 10 はセッション変更で最大値が 0 に戻り 20 + 9 = 29 であること。
    EXPECT_EQ(29U, piggy_p10_after_reset);
    EXPECT_EQ(1, held_p11_after);          // [確認_正常系] - ピア 11 の送出上限が取得できること。
    EXPECT_EQ(13U, piggy_p11_after_reset); // [確認_正常系] - ピア 11 は 800 [byte] により 11 + 2 = 13 であること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// UDP の未通知ではパケットが届いていても停止開始から有効期限で相手なしへ移ることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, udp_unnotified_activity_does_not_extend_deadline)
{
    // Arrange
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_window.next_seq = 4U;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_timespan wait_span = flow_test_timespan_from_ms(0);
    int expired[2] = {};
    uint64_t states_after[2] = {};
    const potr_type types[] = {POTR_TYPE_UNICAST, POTR_TYPE_UNICAST_BIDIR};
    // [状態] - UDP のハンドル側 2 経路で初期幅を使い切る。
    // Pre-Assert
    // Act
    for (size_t i = 0U; i < 2U; i++)
    {
        ctx.service.type = types[i];
        potr_internal_optional_monotonic_time_clear(&ctx.flow_limit_stalled_at);
        cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED, CPLAT_MEMORY_ORDER_RELEASE);
        (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span, &allowance);
        flow_test_atomic_time_store(&ctx.flow_last_packet_at, flow_test_monotonic_from_ms(1999U));
        flow_test_atomic_time_store(&ctx.flow_limit_received_at, flow_test_monotonic_from_ms(1999U));
        expired[i] =
            potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2000U), &wait_span, &allowance);
        states_after[i] = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    }
    // [手順] - 最初の通知を受けずにパケット受信時刻だけを更新し、停止開始から 1000 [ms] で判定する。
    // Assert
    for (size_t i = 0U; i < 2U; i++)
    {
        EXPECT_EQ(0, expired[i]); // [確認_正常系] - 受信の継続によらず停止を解くこと。(確認 2 回)
        EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, states_after[i]); // [確認_正常系] - 相手なしへ移ること。(確認 2 回)
    }
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 期限判定に使う時刻の読み取り後に同値通知が入った場合、相手なしへの比較交換をやめることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, expiry_rechecks_both_timestamps_after_limit_lock)
{
    // Arrange
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_window.next_seq = 300U;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    const potr_type types[] = {POTR_TYPE_UNICAST, POTR_TYPE_UNICAST, POTR_TYPE_UNICAST_BIDIR, POTR_TYPE_UNICAST_BIDIR};
    int suppressed[4] = {};
    uint64_t states_after[4] = {};
    cplat_timespan wait_span = flow_test_timespan_from_ms(0);
    // [状態] - 2 通信種別と、通知時刻だけ・パケット時刻だけを更新する 4 条件を用意する。
    // Pre-Assert
    // Act
    for (size_t i = 0U; i < 4U; i++)
    {
        ctx.service.type = types[i];
        potr_internal_optional_monotonic_time_set(&ctx.flow_limit_stalled_at, flow_test_monotonic_from_ms(1000U));
        cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 300U, CPLAT_MEMORY_ORDER_RELEASE);
        flow_test_atomic_time_store(&ctx.flow_limit_received_at, flow_test_monotonic_from_ms(1000U));
        flow_test_atomic_time_store(&ctx.flow_last_packet_at, flow_test_monotonic_from_ms(1000U));
        // [状態] - cplat_local_lock_lock() から、i が偶数なら flow_limit_received_at を、奇数なら flow_last_packet_at を 2000 [ms] に更新し、送出上限を HELD | 300 に書き込んで CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_lock(ctx.flow_limit_mutex, _))
            .WillByDefault(
                [&](cplat_local_lock *, cplat_timespan)
                {
                    if (i % 2U == 0U)
                    {
                        flow_test_atomic_time_store(&ctx.flow_limit_received_at, flow_test_monotonic_from_ms(2000U));
                    }
                    else
                    {
                        flow_test_atomic_time_store(&ctx.flow_last_packet_at, flow_test_monotonic_from_ms(2000U));
                    }
                    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 300U,
                                           CPLAT_MEMORY_ORDER_RELEASE);
                    return CPLAT_OK;
                });
        // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_unlock(ctx.flow_limit_mutex)).WillByDefault(Return());
        suppressed[i] =
            potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2000U), &wait_span, &allowance);
        states_after[i] = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    }
    // [手順] - 古い時刻を読んだ後の通知と共通のロック取得時に、受信側と同じ順序で時刻と同値上限を書き込む。
    // Assert
    for (size_t i = 0U; i < 4U; i++)
    {
        EXPECT_EQ(1, suppressed[i]); // [確認_正常系 回数=4] - 通知の競合を検出した判定では制限を外さないこと。
        // [確認_正常系 回数=4] - 同値の新しい通知を消さないこと。
        EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 300U, states_after[i]);
    }
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 逆方向の初回 DATA より先に受けた TCP の上限なしを維持し、後続 6 DATA で初期幅に止まらないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, tcp_first_reverse_data_keeps_unlimited_notification)
{
    // Arrange
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_window.next_seq = 1U;
    ctx.peer_session_known = 0;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    slot.peer_session_id = &ctx.peer_session_id;
    slot.peer_session_ts = &ctx.peer_session_ts;
    slot.peer_session_known = &ctx.peer_session_known;
    slot.recv_gap = &ctx.recv_gap;
    slot.pending_fin = &ctx.pending_fin;
    slot.fin_target_seq = &ctx.fin_target_seq;
    slot.recv_window = &ctx.recv_window;
    const uint8_t unlimited_payload[POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE] = {POTR_FLOW_CONTROL_STATE_UNLIMITED};
    potr_packet notification = {};
    notification.flags = POTR_FLAG_FLOW_CONTROL;
    notification.payload = unlimited_payload;
    notification.payload_size = POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE;
    potr_packet data = {};
    data.flags = POTR_FLAG_DATA;
    data.session_id = 42U;
    data.session_tv_sec = 100;
    int waits[6] = {};
    cplat_timespan wait_span = flow_test_timespan_from_ms(0);
    // [状態] - 自分の DATA 1 個を送出済みで、相手の受信セッションはまだ採用していない。
    // Pre-Assert
    // Act
    potr_internal_flow_control_on_packet(&ctx, nullptr, &notification);
    int adopted = thread_recv_session_adopt(&slot, &data);
    uint64_t retained = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    for (size_t i = 0U; i < 6U; i++)
    {
        ctx.send_window.next_seq = (uint32_t)i + 1U;
        waits[i] =
            potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1001U), &wait_span, &allowance);
    }
    // [手順] - 相手の上限なし通知、相手の初回 DATA 採用、後続 6 DATA の送出判定を順に行う。
    // Assert
    EXPECT_EQ(1, adopted);                               // [確認_正常系] - 相手の初回 DATA でセッションを採用すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNLIMITED, retained); // [確認_正常系] - 採用時に上限なしを取り消さないこと。
    for (size_t i = 0U; i < 6U; i++)
    {
        EXPECT_EQ(0, waits[i]); // [確認_正常系] - 後続 DATA は初期幅で止まらないこと。(確認 6 回)
    }
    potr_internal_window_dispose(&ctx.recv_window);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 未通知の期限切れ (相手なし) から、送出上限のないパケットで未通知 (現在通番) へ戻り、振動せず通知で回復することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, udp_unnotified_no_peer_recovers_and_does_not_oscillate)
{
    // Arrange
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.send_window.next_seq = 4U;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    now_at = flow_test_monotonic_from_ms(1000U);
    potr_packet ping_no_limit = {};
    ping_no_limit.flags = POTR_FLAG_PING;
    potr_packet notified = {};
    notified.flags = POTR_FLAG_FLOW_CONTROL;
    notified.payload = kResumePayload;
    notified.payload_size = POTR_FLOW_CONTROL_PAYLOAD_SIZE;
    cplat_timespan wait_span = flow_test_timespan_from_ms(0);
    // [状態] - unicast_bidir と unicast_bidir_n1 ピアで、最初の 4 DATA が失われた状態を模擬する。
    // Pre-Assert
    // Act
    potr_internal_optional_monotonic_time_clear(&ctx.flow_limit_stalled_at);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED, CPLAT_MEMORY_ORDER_RELEASE);
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1000U), &wait_span, &allowance);
    now_at = flow_test_monotonic_from_ms(1999U);
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &ping_no_limit);
    int bidir_expired =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2000U), &wait_span, &allowance);
    now_at = flow_test_monotonic_from_ms(2001U);
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &ping_no_limit);
    uint64_t bidir_state_after_return = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    uint64_t bidir_stalled_after_return = flow_test_optional_to_ms(ctx.flow_limit_stalled_at);
    uint32_t bidir_reopened_allowance = 0U;
    int bidir_reopened = potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2001U), &wait_span,
                                                               &bidir_reopened_allowance);
    ctx.send_window.next_seq = 8U;
    int bidir_restopped =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2010U), &wait_span, &allowance);
    now_at = flow_test_monotonic_from_ms(2015U);
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &ping_no_limit);
    int bidir_no_oscillation =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(3009U), &wait_span, &allowance);
    now_at = flow_test_monotonic_from_ms(3009U);
    potr_internal_flow_control_on_packet(&ctx, nullptr, &notified);
    int bidir_recovered =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(3009U), &wait_span, &allowance);

    enable_multi_peer();
    int deferred = -1;
    peer10->peer_id = 10U;
    peer10->send_window.next_seq = 4U;
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_UNNOTIFIED;
    cplat_atomic_store_i32(&peer10->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    now_at = flow_test_monotonic_from_ms(1000U);
    (void)potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1000U), &deferred, nullptr);
    now_at = flow_test_monotonic_from_ms(1999U);
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    potr_internal_flow_control_on_peer_packet(&ctx, peer10, &ping_no_limit);
    cplat_local_lock_unlock(ctx.peers_mutex);
    int n1_expired =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(2000U), &deferred, nullptr);
    now_at = flow_test_monotonic_from_ms(2001U);
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    potr_internal_flow_control_on_peer_packet(&ctx, peer10, &ping_no_limit);
    cplat_local_lock_unlock(ctx.peers_mutex);
    uint64_t n1_state_after_return = peer10->flow_send_limit;
    uint64_t n1_stalled_after_return = flow_test_optional_to_ms(peer10->flow_limit_stalled_at);
    int n1_reopened =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(2001U), &deferred, nullptr);
    peer10->send_window.next_seq = 8U;
    int n1_restopped =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(2010U), &deferred, nullptr);
    now_at = flow_test_monotonic_from_ms(2015U);
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    potr_internal_flow_control_on_peer_packet(&ctx, peer10, &ping_no_limit);
    cplat_local_lock_unlock(ctx.peers_mutex);
    int n1_no_oscillation =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(3009U), &deferred, nullptr);
    now_at = flow_test_monotonic_from_ms(3009U);
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    potr_internal_flow_control_on_packet(&ctx, peer10, &notified);
    cplat_local_lock_unlock(ctx.peers_mutex);
    int n1_recovered =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(3009U), &deferred, nullptr);
    // [手順] - 期限切れ→上限なしパケットで未通知 (基準 4) へ復帰→追加 DATA 4 個→再停止後に新期限直前まで振動しないこと→通知で回復を確認する。
    // Assert
    EXPECT_EQ(0, bidir_expired); // [確認_正常系] - unicast_bidir が初期幅の停止期限で相手なしへ移ること。
    // [確認_正常系] - unicast_bidir が復帰時に現在通番 4 を基準とする未通知へ戻ること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 4U, bidir_state_after_return);
    // [確認_正常系] - unicast_bidir の復帰直後の停止開始時刻が 0 であること。
    EXPECT_EQ(0U, bidir_stalled_after_return);
    EXPECT_EQ(0, bidir_reopened); // [確認_正常系] - unicast_bidir が新しい初期幅で追加の DATA を送出できること。
    // [確認_正常系] - unicast_bidir の復帰後の許可数が初期の幅 (4) であること。
    EXPECT_EQ(POTR_FLOW_INITIAL_WIDTH, bidir_reopened_allowance);
    EXPECT_EQ(1, bidir_restopped);      // [確認_正常系] - unicast_bidir が新しい初期幅を使い切ると再び止まること。
    EXPECT_EQ(1, bidir_no_oscillation); // [確認_正常系] - unicast_bidir が新期限直前まで振動せず止まり続けること。
    EXPECT_EQ(0, bidir_recovered);      // [確認_正常系] - unicast_bidir が相手の通知で回復すること。
    EXPECT_EQ(0, n1_expired);           // [確認_正常系] - N:1 ピアが初期幅の停止期限で相手なしへ移ること。
    // [確認_正常系] - N:1 ピアが復帰時に現在通番 4 を基準とする未通知へ戻ること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 4U, n1_state_after_return);
    EXPECT_EQ(0U, n1_stalled_after_return); // [確認_正常系] - N:1 ピアの復帰直後の停止開始時刻が 0 であること。
    EXPECT_EQ(0, n1_reopened);              // [確認_正常系] - N:1 ピアが新しい初期幅で追加の DATA を送出できること。
    EXPECT_EQ(1, n1_restopped);             // [確認_正常系] - N:1 ピアが新しい初期幅を使い切ると再び止まること。
    EXPECT_EQ(1, n1_no_oscillation);        // [確認_正常系] - N:1 ピアが新期限直前まで振動せず止まり続けること。
    EXPECT_EQ(0, n1_recovered);             // [確認_正常系] - N:1 ピアが相手の通知で回復すること。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// TCP 受信側が DATA 受信に伴い、解除または抑制の要求と送出上限を cplat_socket_send_all で送出することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, tcp_receiver_on_received_sends_resume_and_suppress_with_limit)
{
    // Arrange
    int send_all_count = 0;
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.tcp_conn_fd[0] = (cplat_socket)7;
    // [状態確認] - TCP 送信用ロックを生成できること。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx.tcp_send_mutex[0]));
    ON_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, const void *, size_t, size_t *, cplat_error *)
            {
                send_all_count++;
                return POTR_OK;
            }); // [状態] - TCP 経路の potr_internal_tcp_send_all_locked() 呼び出し回数を記録して成功を返す。
    // [状態] - 容量 1000、要求 80%、解除 60%、max_payload 100 の TCP 受信側を開始する (許可数 9)。
    // [状態確認] - start の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 1U, 1);
    int send_all_after_resume = send_all_count;
    std::vector<uint8_t> states_resume = states;
    std::vector<uint32_t> limits_resume = limits;
    // [手順] - 占有量 0 で DATA 受信 (next_seq=1) を通知する。
    potr_internal_flow_control_stop(&ctx);
    clear_records();
    send_all_count = 0;
    // [状態確認] - 抑制の要求の検証用に再度 start できること。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Assert
    EXPECT_EQ(POTR_OK, admit(POTR_PEER_NA, 850U)); // [確認_正常系] - admit() の戻り値が POTR_OK であること。
    // Act_2
    clear_records();
    send_all_count = 0;
    received(POTR_PEER_NA, 1U, 1);
    int send_all_after_suppress = send_all_count;
    std::vector<uint8_t> states_suppress = states;
    std::vector<uint32_t> limits_suppress = limits;
    // [手順] - 占有量 850 (要求しきい値超過) の状態で DATA 受信 (next_seq=1) を通知する。
    // Assert_2
    EXPECT_EQ(1, send_all_after_resume); // [確認_正常系] - 解除通知が cplat_socket_send_all() で 1 回送出されること。
    EXPECT_EQ(0, sendto_count);          // [確認_正常系] - UDP の cplat_socket_sendto() は使わないこと。
    // [確認_正常系] - しきい値以下では状態が解除 (RESUME) であること。
    EXPECT_EQ(std::vector<uint8_t>{kResume}, states_resume);
    EXPECT_EQ(std::vector<uint32_t>{10U}, limits_resume); // [確認_正常系] - 送出上限が 1 + 9 = 10 であること。
    // [確認_正常系] - 抑制の要求が cplat_socket_send_all() で 1 回送出されること。
    EXPECT_EQ(1, send_all_after_suppress);
    // [確認_正常系] - しきい値超過では状態が抑制の要求 (SUPPRESS) であること。
    EXPECT_EQ(std::vector<uint8_t>{kSuppress}, states_suppress);
    EXPECT_EQ(std::vector<uint32_t>{1U}, limits_suppress); // [確認_正常系] - 要求中の送出上限が 1 + 0 = 1 であること。
    // Cleanup
    potr_internal_flow_control_stop(&ctx);
    cplat_local_lock_dispose(ctx.tcp_send_mutex[0]);
    ctx.tcp_send_mutex[0] = nullptr;
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 送出上限を使わない TCP 受信側が DATA 受信に伴い「上限なし」を 1 回だけ送出することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, tcp_receiver_without_limit_sends_unlimited_once)
{
    // Arrange
    int send_all_count = 0;
    ctx.service.type = POTR_TYPE_TCP;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.flow_control_config.capacity = 0U;
    ctx.flow_control_config.receive_buffer_percent = 0U;
    ctx.tcp_conn_fd[0] = (cplat_socket)7;
    // [状態確認] - TCP 送信用ロックを生成できること。
    ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx.tcp_send_mutex[0]));
    ON_CALL(mock_porter, potr_internal_tcp_send_all_locked(&ctx, 0, _, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, const void *, size_t, size_t *, cplat_error *)
            {
                send_all_count++;
                return POTR_OK;
            }); // [状態] - TCP 経路の potr_internal_tcp_send_all_locked() 呼び出し回数を記録して成功を返す。
    // [状態] - 容量 0・受信バッファー上限なしの TCP 受信側を開始する。
    // [状態確認] - 上限なし通知用の資源が生成され POTR_OK を返すこと。
    ASSERT_EQ(POTR_OK, potr_internal_flow_control_start(&ctx));
    // Pre-Assert
    // Act
    received(POTR_PEER_NA, 1U, 1);
    received(POTR_PEER_NA, 2U, 1);
    // [手順] - 同じセッションで DATA 受信を 2 回続けて通知する。
    // Assert
    EXPECT_EQ(1, send_all_count); // [確認_正常系] - cplat_socket_send_all() で 1 回だけ送出されること。
    EXPECT_EQ(0, sendto_count);   // [確認_正常系] - UDP の cplat_socket_sendto() は使わないこと。
    // [確認_正常系] - 状態が上限なし (UNLIMITED) のパケットを 1 回だけ組み立てること。
    EXPECT_EQ(std::vector<uint8_t>{(uint8_t)POTR_FLOW_CONTROL_STATE_UNLIMITED}, states);
    EXPECT_EQ(std::vector<uint32_t>{0U}, limits); // [確認_正常系] - 上限なしの送出上限の欄が 0 であること。
    // Cleanup
    potr_internal_flow_control_stop(&ctx);
    cplat_local_lock_dispose(ctx.tcp_send_mutex[0]);
    ctx.tcp_send_mutex[0] = nullptr;
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 期限切れ遷移のロック取得後に通知が到着しても、遷移と通知受理が同じロックで直列化されることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, expiry_and_same_value_notification_are_serialized)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_window.next_seq = 300U;
    potr_internal_optional_monotonic_time_set(&ctx.flow_limit_stalled_at, flow_test_monotonic_from_ms(1000U));
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 300U, CPLAT_MEMORY_ORDER_RELEASE);
    flow_test_atomic_time_store(&ctx.flow_limit_received_at, flow_test_monotonic_from_ms(1000U));
    flow_test_atomic_time_store(&ctx.flow_last_packet_at, flow_test_monotonic_from_ms(1000U));
    now_at = flow_test_monotonic_from_ms(2000U);
    const auto expiry_thread = std::this_thread::get_id();
    std::atomic<int> expiry_locked{0};
    std::atomic<int> notification_attempted{0};
    std::atomic<int> notification_acquired{0};
    uint64_t state_before_expiry_unlock = 0U;
    int acquired_before_expiry_unlock = -1;
    potr_packet pkt = {};
    pkt.flags = POTR_FLAG_FLOW_CONTROL;
    pkt.payload = kResumePayload;
    pkt.payload_size = sizeof(kResumePayload);
    ON_CALL(mock_cplat, cplat_local_lock_lock(ctx.flow_limit_mutex, _))
        .WillByDefault(
            [&](cplat_local_lock *lock, cplat_timespan timeout)
            {
                bool expiring = std::this_thread::get_id() == expiry_thread;
                if (!expiring)
                {
                    notification_attempted.store(1);
                }
                (void)delegate_real_cplat_local_lock_lock(lock, timeout);
                if (expiring)
                {
                    expiry_locked.store(1);
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
                    while (notification_attempted.load() == 0 && std::chrono::steady_clock::now() < deadline)
                    {
                        std::this_thread::yield();
                    }
                }
                else
                {
                    notification_acquired.store(1);
                }
                return CPLAT_OK;
            }); // [状態] - 期限切れ側が実ロックを取得した直後に、通知側にも同じロックの取得を試みさせる。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(ctx.flow_limit_mutex))
        .WillByDefault(
            [&](cplat_local_lock *lock)
            {
                if (std::this_thread::get_id() == expiry_thread)
                {
                    state_before_expiry_unlock =
                        cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
                    acquired_before_expiry_unlock = notification_acquired.load();
                }
                delegate_real_cplat_local_lock_unlock(lock);
            }); // [状態] - 期限切れ側のロック解放直前に、状態と通知側が取得できたかを記録する。
    cplat_timespan wait_span = flow_test_timespan_from_ms(0);
    // Pre-Assert
    // Act
    std::thread receiver(
        [&]()
        {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (expiry_locked.load() == 0 && std::chrono::steady_clock::now() < deadline)
            {
                std::this_thread::yield();
            }
            potr_internal_flow_control_on_packet(&ctx, nullptr, &pkt);
        });
    (void)potr_internal_flow_control_suppressed(&ctx, now_at, &wait_span, &allowance);
    receiver.join();
    // [手順] - 期限切れ遷移と同値の解除通知を別スレッドから同時に実行する。
    // Assert
    EXPECT_EQ(1, notification_attempted.load()); // [確認_正常系] - 遷移中に通知側がロック取得を試みたこと。
    EXPECT_EQ(0, acquired_before_expiry_unlock); // [確認_正常系] - 遷移側が解放するまで通知側は取得できないこと。
    // [確認_正常系] - ロック内で期限切れへ遷移したこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, state_before_expiry_unlock);
    EXPECT_EQ(1, notification_acquired.load()); // [確認_正常系] - 解放後に通知側が取得できること。
    // [確認_正常系] - 直後の同値通知が最後に保持されること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 300U,
              cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 相乗り上限が同値または過去の通番なら、専用ロックを取らず上限を保持することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, unchanged_piggyback_limit_does_not_lock)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 300U, CPLAT_MEMORY_ORDER_RELEASE);
    potr_packet pkt = {};
    pkt.flags = POTR_FLAG_DATA | POTR_FLAG_SEND_LIMIT;
    // [状態] - 上限 300 を保持し、DATA に同値と過去の上限を載せる。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 上限が進まない DATA では通知・期限切れ用ロックを取得しないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.flow_limit_mutex, _)).Times(0);
    // Act
    pkt.ack_num = 300U;
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &pkt);
    pkt.ack_num = 299U;
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &pkt);
    // [手順] - 同値と過去の相乗り上限を順に受理する。
    // Assert
    // [確認_正常系] - 保持している送出上限を戻さないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 300U,
              cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 非通知パケットの時刻更新が「相手なし」への比較交換の後でも、元の上限を復元することの確認。
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, expiry_restores_limit_when_packet_arrives_after_transition)
{
    // Arrange
    const potr_type types[] = {POTR_TYPE_UNICAST, POTR_TYPE_UNICAST_BIDIR};
    int expired[2] = {};
    uint64_t restored[2] = {};
    // [状態] - 1 対 1 の 2 経路で、上限 300 の期限切れ比較交換の直後を再現する。
    // Pre-Assert
    // Act
    for (size_t i = 0U; i < 2U; i++)
    {
        ctx.service.type = types[i];
        cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_NO_PEER, CPLAT_MEMORY_ORDER_SEQ_CST);
        flow_test_atomic_time_store(&ctx.flow_limit_received_at, flow_test_monotonic_from_ms(1000U));
        flow_test_atomic_time_store(&ctx.flow_last_packet_at, flow_test_monotonic_from_ms(2000U));
        expired[i] =
            potr_test_finish_limit_expiry(&ctx, POTR_FLOW_SEND_LIMIT_HELD | 300U, flow_test_monotonic_from_ms(1000U),
                                          flow_test_monotonic_from_ms(1000U));
        restored[i] = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    }
    // [手順] - 書き換え後に受信時刻だけを更新し、ロック内の再確認を実行する。
    // Assert
    for (size_t i = 0U; i < 2U; i++)
    {
        EXPECT_EQ(0, expired[i]); // [確認_正常系 回数=2] - 非通知パケットの到着で期限切れを取り消すこと。
        // [確認_正常系 回数=2] - 通番を含め、書き換え前の状態をそのまま復元すること。
        EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 300U, restored[i]);
    }
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 期限切れ後の再確認は、通知時刻の更新も検出し、無更新なら相手なしを維持することの確認。
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, expiry_rechecks_notification_time_and_preserves_unnotified_base)
{
    // Arrange
    const uint64_t original = POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 296U;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_NO_PEER, CPLAT_MEMORY_ORDER_SEQ_CST);
    flow_test_atomic_time_store(&ctx.flow_limit_received_at, flow_test_monotonic_from_ms(2000U));
    flow_test_atomic_time_store(&ctx.flow_last_packet_at, flow_test_monotonic_from_ms(1000U));
    // [状態] - 基準通番 296 の未通知から相手なしへ移り、通知時刻が更新された状態を用意する。
    // Pre-Assert
    // Act
    int cancelled = potr_test_finish_limit_expiry(&ctx, original, flow_test_monotonic_from_ms(1000U),
                                                  flow_test_monotonic_from_ms(1000U));
    uint64_t restored = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_NO_PEER, CPLAT_MEMORY_ORDER_SEQ_CST);
    int expired = potr_test_finish_limit_expiry(&ctx, original, flow_test_monotonic_from_ms(2000U),
                                                flow_test_monotonic_from_ms(1000U));
    // [手順] - 通知時刻が変わった場合と変わらない場合を再確認する。
    // Assert
    EXPECT_EQ(0, cancelled);       // [確認_正常系] - 通知時刻の変化でも期限切れを取り消すこと。
    EXPECT_EQ(original, restored); // [確認_正常系] - 未通知の基準通番を失わないこと。
    EXPECT_EQ(1, expired);         // [確認_正常系] - 時刻が変わらない場合は期限切れが確定すること。
    // [確認_正常系] - 受信がなければ相手なしを保持すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 受信側が相手なしを見た後、期限切れ側が復元した上限を、復帰処理が未通知で上書きしないことの確認。
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, packet_recovery_rechecks_state_after_expiry_rollback)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.send_window.next_seq = 300U;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_NO_PEER, CPLAT_MEMORY_ORDER_SEQ_CST);
    potr_packet ping = {};
    ping.flags = POTR_FLAG_PING;
    ON_CALL(mock_cplat, cplat_local_lock_lock(ctx.send_window_mutex, _))
        .WillByDefault(
            [&](cplat_local_lock *lock, cplat_timespan timeout)
            {
                (void)delegate_real_cplat_local_lock_lock(lock, timeout);
                cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 300U,
                                       CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_OK;
            }); // [状態] - 受信側が相手なしを見た後、通番を読む時点で期限切れ側が上限 300 を復元する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 復元済みなら問い合わせを重ねないこと。
    EXPECT_CALL(mock_porter, potr_internal_packet_build_flow_control(_, _, _, _, _, _)).Times(0);
    // Act
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &ping);
    // [手順] - PING の時刻更新と、相手なしからの復帰処理を実行する。
    // Assert
    // [確認_正常系] - ロック取得後の比較交換が復元を検出して上書きしないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 300U,
              cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE));
    // [確認_正常系] - 状態を確認する前に受信時刻を記録すること。
    EXPECT_EQ(flow_test_monotonic_to_ms(now_at),
              flow_test_monotonic_to_ms(flow_test_atomic_time_load(&ctx.flow_last_packet_at)));
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 送出上限まで余裕があるピアは、パケット送出後の記録からロックを取らず確認できることの確認。
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, ready_peer_cache_load_preserves_full_width_time_and_rejects_invalid_fields)
{
    // Arrange
    const potr_peer_id peer_id = 10U;
    const cplat_monotonic_time maximum = {INT64_MAX, 999999999};
    cplat_monotonic_time actual = {0, 0};
    enable_multi_peer();
    auto store = [&](cplat_monotonic_time value)
    {
        (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
        potr_internal_flow_peer_ready_cache_store(&ctx, peer_id, value);
        cplat_local_lock_unlock(ctx.peers_mutex);
    };

    // Act
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    cplat_atomic_store_u64(&ctx.flow_peer_ready[peer_id & (POTR_FLOW_PEER_READY_CACHE_COUNT - 1U)].sequence, 1U,
                           CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_local_lock_unlock(ctx.peers_mutex);
    // Assert
    // [確認_正常系] - 書き込み途中の状態を読んだ potr_internal_flow_peer_ready_cache_load() の戻り値が 0 であること。(不完全な時刻の組を採用しないことの確認)
    EXPECT_EQ(0, potr_internal_flow_peer_ready_cache_load(&ctx, peer_id, &actual));
    // Act_2
    store(maximum);
    // Assert_2
    // [確認_正常系] - 保存した最大の時刻を読んだ potr_internal_flow_peer_ready_cache_load() の戻り値が 1 であること。
    ASSERT_EQ(1, potr_internal_flow_peer_ready_cache_load(&ctx, peer_id, &actual));
    EXPECT_EQ(INT64_MAX, actual.tv_sec);  // [確認_正常系] - actual.tv_sec が INT64_MAX であること。
    EXPECT_EQ(999999999, actual.tv_nsec); // [確認_正常系] - actual.tv_nsec が 999999999 であること。

    store(cplat_monotonic_time{-1, 0});
    // [確認_正常系] - 秒部が -1 の時刻を保存した後の potr_internal_flow_peer_ready_cache_load() の戻り値が 0 であること。(不正な秒部を拒否することの確認)
    EXPECT_EQ(0, potr_internal_flow_peer_ready_cache_load(&ctx, peer_id, &actual));
    store(cplat_monotonic_time{0, 1000000000});
    // [確認_正常系] - ナノ秒部が 1000000000 の時刻を保存した後の potr_internal_flow_peer_ready_cache_load() の戻り値が 0 であること。(不正なナノ秒部を拒否することの確認)
    EXPECT_EQ(0, potr_internal_flow_peer_ready_cache_load(&ctx, peer_id, &actual));
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 複数の書き手と読者が cache snapshot を部分的な値として受け取らないことの確認。
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, ready_peer_cache_load_returns_only_complete_time_pairs_during_concurrent_writes)
{
    // Arrange
    const potr_peer_id peer_id = 10U;
    const cplat_monotonic_time first = {INT64_C(4294967296), 111111111};
    const cplat_monotonic_time second = {INT64_MAX - 1, 888888888};
    std::atomic<bool> start{false};
    std::atomic<int> writers_remaining{2};
    std::atomic<int> invalid_pairs{0};

    enable_multi_peer();
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    potr_internal_flow_peer_ready_cache_store(&ctx, peer_id, first);
    cplat_local_lock_unlock(ctx.peers_mutex);
    auto writer = [&](cplat_monotonic_time value)
    {
        while (!start.load(std::memory_order_acquire))
        {
            std::this_thread::yield();
        }
        for (uint32_t i = 0U; i < 50000U; ++i)
        {
            if (cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity()) != CPLAT_OK)
            {
                invalid_pairs.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            potr_internal_flow_peer_ready_cache_store(&ctx, peer_id, value);
            cplat_local_lock_unlock(ctx.peers_mutex);
        }
        writers_remaining.fetch_sub(1, std::memory_order_release);
    };
    auto reader = [&]()
    {
        uint32_t reads = 0U;
        while (!start.load(std::memory_order_acquire))
        {
            std::this_thread::yield();
        }
        do
        {
            cplat_monotonic_time actual = {0, 0};
            if (potr_internal_flow_peer_ready_cache_load(&ctx, peer_id, &actual) != 0 &&
                !((actual.tv_sec == first.tv_sec && actual.tv_nsec == first.tv_nsec) ||
                  (actual.tv_sec == second.tv_sec && actual.tv_nsec == second.tv_nsec)))
            {
                invalid_pairs.fetch_add(1, std::memory_order_relaxed);
            }
            reads++;
        } while (writers_remaining.load(std::memory_order_acquire) != 0 || reads < 10000U);
    };

    // Act
    std::thread first_writer(writer, first);
    std::thread second_writer(writer, second);
    std::thread first_reader(reader);
    std::thread second_reader(reader);
    start.store(true, std::memory_order_release);
    first_writer.join();
    second_writer.join();
    first_reader.join();
    second_reader.join();

    // Assert
    // [確認_正常系] - invalid_pairs が 0 であること。(部分的な時刻の組を受け取らないことの確認)
    EXPECT_EQ(0, invalid_pairs.load(std::memory_order_relaxed));
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

TEST_F(potrFlowControlTest, ready_peer_cache_avoids_lock_until_deadline)
{
    // Arrange
    enable_multi_peer();
    peer10->peer_id = 10U;
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 300U;
    peer10->send_window.next_seq = 100U;
    potr_internal_optional_monotonic_time_set(&peer10->flow_last_data_send_at, flow_test_monotonic_from_ms(1000U));
    (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
    potr_internal_flow_control_peer_sync(&ctx, peer10);
    cplat_local_lock_unlock(ctx.peers_mutex);
    int deferred = -1;
    // [状態] - 上限 300、次通番 100、最後の DATA 送出 1000 [ms] の記録を公開する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 有効な記録があればピア表のロックを取らないこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.peers_mutex, _)).Times(0);
    // Act
    int blocked =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1999U), &deferred, nullptr);
    // [手順] - 有効期限の直前に送出可否を調べる。
    // Assert
    EXPECT_EQ(0, blocked);  // [確認_正常系] - 上限まで余裕があるピアを止めないこと。
    EXPECT_EQ(0, deferred); // [確認_正常系] - 保留がないこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 上限到達、保留、切断、キャッシュの衝突、期限切れでは省略せずロック下で確認することの確認。
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, ready_peer_cache_invalidates_on_limit_defer_disconnect_and_expiry)
{
    // Arrange
    enable_multi_peer();
    peer10->peer_id = 10U;
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 300U;
    peer10->send_window.next_seq = 299U;
    potr_internal_optional_monotonic_time_set(&peer10->flow_last_data_send_at, flow_test_monotonic_from_ms(1000U));
    cplat_atomic_store_i32(&peer10->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    int deferred = -1;
    // [状態] - 残り 1 パケット、有効期限 2000 [ms] のピアを用意する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 衝突、上限到達、保留、期限切れの 4 回でロックを取ること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.peers_mutex, _)).Times(4);
    // [Pre-Assert確認_正常系] - 対象のピアがある上限到達、保留、期限切れの 3 回で、ピアの次通番をロックの下で読むこと。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(peer10->send_window_mutex, _)).Times(3);
    // Act
    potr_internal_flow_control_peer_sync(&ctx, peer10);
    int collided = potr_internal_flow_control_peer_state(&ctx, 10U + POTR_FLOW_PEER_READY_CACHE_COUNT,
                                                         flow_test_monotonic_from_ms(1001U), &deferred, nullptr);
    peer10->send_window.next_seq = 300U;
    potr_internal_flow_control_peer_sync(&ctx, peer10);
    int at_limit =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1001U), &deferred, nullptr);
    peer10->send_window.next_seq = 299U;
    potr_internal_optional_monotonic_time_clear(&peer10->flow_limit_stalled_at);
    peer10->flow_deferred_entries = 1;
    potr_internal_flow_control_peer_sync(&ctx, peer10);
    (void)potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1001U), &deferred, nullptr);
    int held = deferred;
    peer10->flow_deferred_entries = 0;
    potr_internal_flow_control_peer_sync(&ctx, peer10);
    (void)potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(2000U), &deferred, nullptr);
    potr_internal_flow_control_peer_untrack(&ctx, peer10);
    // [手順] - 別のピア識別子、上限到達、保留、期限到達、切断の順に記録を確認する。
    // Assert
    EXPECT_EQ(0, collided); // [確認_正常系] - 同じ添字の別のピアの記録を利用しないこと。
    EXPECT_EQ(1, at_limit); // [確認_正常系] - 最後の許可を使うと停止すること。
    EXPECT_EQ(1, held);     // [確認_正常系] - 保留が残っていることを省略せず返すこと。
    // [確認_正常系] - 切断で送出可能の記録を消すこと。
    EXPECT_EQ(0, potr_internal_flow_peer_ready_cache_contains(&ctx, 10U, flow_test_monotonic_from_ms(2000U)));
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// DATA 未送出の 1 対 1 と N 対 1 で、最初の通知からの期限を後続通知が延ばさないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, never_sent_data_clamps_from_first_limit_without_extending_origin)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.send_window.next_seq = 10U;
    peer10->send_window.next_seq = 10U;
    peer10->peer_id = 10U;
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 10U;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 10U, CPLAT_MEMORY_ORDER_RELEASE);
    potr_packet notification = {};
    notification.flags = POTR_FLAG_FLOW_CONTROL;
    notification.payload = kResumePayload;
    notification.payload_size = POTR_FLOW_CONTROL_PAYLOAD_SIZE;
    cplat_timespan wait_span = flow_test_timespan_from_ms(0);
    int deferred = -1;
    // [状態] - DATA 未送出の両経路に、未通知から上限 300 を知らせる。
    // Pre-Assert
    // Act
    now_at = flow_test_monotonic_from_ms(1000U);
    potr_internal_flow_control_on_packet(&ctx, nullptr, &notification);
    potr_internal_flow_control_on_packet(&ctx, peer10, &notification);
    const uint8_t advanced_payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {kResume, 0U, 0U, 1U, 0x90U, 0U};
    notification.payload = advanced_payload;
    now_at = flow_test_monotonic_from_ms(1900U);
    potr_internal_flow_control_on_packet(&ctx, nullptr, &notification);
    potr_internal_flow_control_on_packet(&ctx, peer10, &notification);
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(1999U), &wait_span, &allowance);
    uint64_t before = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    (void)potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2000U), &wait_span, &allowance);
    uint64_t after = cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
    enable_multi_peer();
    potr_internal_flow_control_peer_sync(&ctx, peer10);
    int ready = potr_internal_flow_peer_ready_cache_contains(&ctx, 10U, flow_test_monotonic_from_ms(1999U));
    (void)potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(1999U), &deferred, nullptr);
    uint64_t peer_before = peer10->flow_send_limit;
    (void)potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(2000U), &deferred, nullptr);
    // [手順] - 最初の通知から 900 [ms] 後に再通知し、999 [ms] と 1000 [ms] で両経路を判定する。
    // Assert
    // [確認_正常系] - flow_test_atomic_time_load(&ctx.flow_first_limit_at) が 1000U であること。(ハンドルの起点を後続通知で延ばさないことの確認)
    EXPECT_EQ(1000U, flow_test_optional_to_ms(flow_test_atomic_optional_time_load(&ctx.flow_first_limit_at)));
    // [確認_正常系] - peer10->flow_first_limit_at が 1000U であること。(ピアの起点を後続通知で延ばさないことの確認)
    EXPECT_EQ(1000U, flow_test_optional_to_ms(peer10->flow_first_limit_at));
    // [確認_正常系] - before が POTR_FLOW_SEND_LIMIT_HELD | 400U であること。(1 対 1 は期限直前まで保持することの確認)
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 400U, before);
    // [確認_正常系] - after が POTR_FLOW_SEND_LIMIT_HELD | 14U であること。(1 対 1 は期限で残り 4 に縮めることの確認)
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 14U, after);
    // [確認_正常系] - peer_before が POTR_FLOW_SEND_LIMIT_HELD | 400U であること。(N 対 1 は期限直前まで保持することの確認)
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 400U, peer_before);
    // [確認_正常系] - peer10->flow_send_limit が POTR_FLOW_SEND_LIMIT_HELD | 14U であること。(N 対 1 も期限で縮めることの確認)
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 14U, peer10->flow_send_limit);
    // [確認_正常系] - ready が 0 であること。(DATA 未送出のピアに送出可能の記録を作らないことの確認)
    EXPECT_EQ(0, ready);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 期限切れの比較交換後に新しい UDP セッションと PING を採用しても、取り消しが未通知を消さないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, expiry_rollback_preserves_new_session_unnotified_limit)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.send_window.next_seq = 300U;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_HELD | 300U, CPLAT_MEMORY_ORDER_RELEASE);
    flow_test_atomic_time_store(&ctx.flow_limit_received_at, flow_test_monotonic_from_ms(1000U));
    flow_test_atomic_time_store(&ctx.flow_last_packet_at, flow_test_monotonic_from_ms(1000U));
    thread_recv_slot slot = {};
    slot.ctx = &ctx;
    slot.peer_session_id = &ctx.peer_session_id;
    slot.peer_session_ts = &ctx.peer_session_ts;
    slot.peer_session_known = &ctx.peer_session_known;
    slot.recv_gap = &ctx.recv_gap;
    slot.pending_fin = &ctx.pending_fin;
    slot.fin_target_seq = &ctx.fin_target_seq;
    slot.frag_buf_size = &ctx.frag_buf_size;
    slot.frag_packet_count = &ctx.frag_packet_count;
    slot.frag_compressed = &ctx.frag_compressed;
    slot.recv_window = &ctx.recv_window;
    slot.send_window = &ctx.send_window;
    slot.send_window_mutex = ctx.send_window_mutex;
    potr_packet ping = {};
    ping.flags = POTR_FLAG_PING;
    ping.session_id = 42U;
    ping.session_tv_sec = 100;
    uint64_t expected = POTR_FLOW_SEND_LIMIT_HELD | 300U;
    // [状態] - 旧上限 300、次通番 300 の期限切れ遷移を用意する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - セッションの採用と取り消しが共通のロックを取得すること。
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.flow_limit_mutex, _)).Times(2);
    // [Pre-Assert確認_正常系] - セッションの採用で、送信ウィンドウのロックを 2 回取得すること。(渡した再送の取り消しと、次通番の読み取り)
    EXPECT_CALL(mock_cplat, cplat_local_lock_lock(ctx.send_window_mutex, _)).Times(2);
    // Act
    int exchanged = cplat_atomic_compare_exchange_u64(&ctx.flow_send_limit, &expected, POTR_FLOW_SEND_LIMIT_NO_PEER,
                                                      CPLAT_MEMORY_ORDER_SEQ_CST);
    int adopted = thread_recv_session_adopt(&slot, &ping);
    now_at = flow_test_monotonic_from_ms(2000U);
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &ping);
    int expired = potr_test_finish_limit_expiry(&ctx, POTR_FLOW_SEND_LIMIT_HELD | 300U,
                                                flow_test_monotonic_from_ms(1000U), flow_test_monotonic_from_ms(1000U));
    // [手順] - 相手なしへの比較交換、新セッション採用、PING の時刻更新、期限切れ再確認の順で実行する。
    // Assert
    EXPECT_EQ(1, exchanged); // [確認_正常系] - exchanged が 1 であること。(相手なしへの比較交換に成功することの確認)
    EXPECT_EQ(1, adopted);   // [確認_正常系] - adopted が 1 であること。(新しいセッションを採用することの確認)
    // [確認_正常系] - expired が 0 であること。(到着した PING により期限切れを取り消すことの確認)
    EXPECT_EQ(0, expired);
    // [確認_正常系] - cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE) が POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 300U であること。(古い上限で上書きせず、新セッションの初期の幅を維持することの確認)
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 300U,
              cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE));
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 相手なしから相乗り上限を受理した場合も、最初の時刻を後続の上限更新で延ばさないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, piggyback_after_no_peer_keeps_first_limit_origin)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_NO_PEER, CPLAT_MEMORY_ORDER_RELEASE);
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_NO_PEER;
    potr_packet data = {};
    data.flags = POTR_FLAG_DATA | POTR_FLAG_SEND_LIMIT;
    data.ack_num = 300U;
    // [状態] - 両経路とも相手なしで DATA を一度も送出していない状態とする。
    // Pre-Assert
    // Act
    now_at = flow_test_monotonic_from_ms(1000U);
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &data);
    potr_internal_flow_control_on_peer_packet(&ctx, peer10, &data);
    now_at = flow_test_monotonic_from_ms(1900U);
    data.ack_num = 400U;
    potr_internal_flow_control_on_peer_packet(&ctx, nullptr, &data);
    potr_internal_flow_control_on_peer_packet(&ctx, peer10, &data);
    // [手順] - 相手なしから最初の相乗り上限と、900 [ms] 後に進んだ相乗り上限を受理する。
    // Assert
    // [確認_正常系] - flow_test_atomic_time_load(&ctx.flow_first_limit_at) が 1000U であること。(ハンドルの縮小の起点を延ばさないことの確認)
    EXPECT_EQ(1000U, flow_test_optional_to_ms(flow_test_atomic_optional_time_load(&ctx.flow_first_limit_at)));
    // [確認_正常系] - peer10->flow_first_limit_at が 1000U であること。(ピアの縮小の起点を延ばさないことの確認)
    EXPECT_EQ(1000U, flow_test_optional_to_ms(peer10->flow_first_limit_at));
    // [確認_正常系] - cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE) が POTR_FLOW_SEND_LIMIT_HELD | 400U であること。(ハンドルの上限自体は進めることの確認)
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 400U,
              cplat_atomic_load_u64(&ctx.flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE));
    // [確認_正常系] - peer10->flow_send_limit が POTR_FLOW_SEND_LIMIT_HELD | 400U であること。(ピアの上限自体は進めることの確認)
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 400U, peer10->flow_send_limit);
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 有効状態付きの単調時刻が、未設定と秒 0・ナノ秒 0 の時刻を区別することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, optional_monotonic_time_distinguishes_unset_from_zero_time)
{
    // Arrange
    potr_internal_optional_monotonic_time none = potr_internal_optional_monotonic_time_none();
    potr_internal_optional_monotonic_time zero_time =
        potr_internal_optional_monotonic_time_some(cplat_monotonic_time{0, 0});
    potr_internal_optional_monotonic_time target = potr_internal_optional_monotonic_time_none();
    cplat_monotonic_time got = {9, 9};
    cplat_monotonic_time got_after_clear = {8, 8};
    // [状態] - 未設定の値、秒 0・ナノ秒 0 の設定済みの値、操作対象を用意する。
    // Pre-Assert
    // Act
    bool none_is_set = potr_internal_optional_monotonic_time_is_set(&none);
    bool zero_is_set = potr_internal_optional_monotonic_time_is_set(&zero_time);
    potr_internal_optional_monotonic_time_set(&target, cplat_monotonic_time{5, 7});
    bool get_after_set = potr_internal_optional_monotonic_time_get(&target, &got);
    potr_internal_optional_monotonic_time_clear(&target);
    bool get_after_clear = potr_internal_optional_monotonic_time_get(&target, &got_after_clear);
    // [手順] - 判定、設定、取り出し、未設定への変更を順に行う。
    // Assert
    EXPECT_FALSE(none_is_set);             // [確認_正常系] - none が未設定であること。
    EXPECT_TRUE(zero_is_set);              // [確認_正常系] - some({0, 0}) が設定済みであること。
    EXPECT_EQ(0, zero_time.value.tv_sec);  // [確認_正常系] - some({0, 0}) の秒部が 0 であること。
    EXPECT_EQ(0, zero_time.value.tv_nsec); // [確認_正常系] - some({0, 0}) のナノ秒部が 0 であること。
    EXPECT_TRUE(get_after_set);            // [確認_正常系] - set の後の get が true であること。
    EXPECT_EQ(5, got.tv_sec);              // [確認_正常系] - get が設定した秒部 5 を返すこと。
    EXPECT_EQ(7, got.tv_nsec);             // [確認_正常系] - get が設定したナノ秒部 7 を返すこと。
    EXPECT_FALSE(get_after_clear);         // [確認_正常系] - clear() の後の get() の戻り値が false であること。
    EXPECT_EQ(8, got_after_clear.tv_sec);  // [確認_正常系] - 未設定の get が出力を変更しないこと (秒部)。
    EXPECT_EQ(8, got_after_clear.tv_nsec); // [確認_正常系] - 未設定の get が出力を変更しないこと (ナノ秒部)。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// seqlock の有効状態付き単調時刻が、有効状態を値と一緒に保持することの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, atomic_optional_monotonic_time_keeps_state_with_value)
{
    // Arrange
    potr_internal_atomic_optional_monotonic_time target;
    memset(&target, 0, sizeof(target));
    potr_internal_optional_monotonic_time loaded_none =
        potr_internal_optional_monotonic_time_some(cplat_monotonic_time{1, 1});
    potr_internal_optional_monotonic_time loaded_zero = potr_internal_optional_monotonic_time_none();
    potr_internal_optional_monotonic_time loaded_cleared =
        potr_internal_optional_monotonic_time_some(cplat_monotonic_time{1, 1});
    potr_internal_optional_monotonic_time loaded_after_reject = potr_internal_optional_monotonic_time_none();
    // [状態] - ゼロ初期化した seqlock と、読み取り先を用意する。
    // Pre-Assert
    // Act
    int store_none =
        potr_internal_atomic_optional_monotonic_time_store(&target, potr_internal_optional_monotonic_time_none());
    int load_none = potr_internal_atomic_optional_monotonic_time_load(&target, &loaded_none);
    int store_zero = potr_internal_atomic_optional_monotonic_time_store(
        &target, potr_internal_optional_monotonic_time_some(cplat_monotonic_time{0, 0}));
    int load_zero = potr_internal_atomic_optional_monotonic_time_load(&target, &loaded_zero);
    int store_value = potr_internal_atomic_optional_monotonic_time_store(
        &target, potr_internal_optional_monotonic_time_some(cplat_monotonic_time{5, 7}));
    int store_cleared =
        potr_internal_atomic_optional_monotonic_time_store(&target, potr_internal_optional_monotonic_time_none());
    int load_cleared = potr_internal_atomic_optional_monotonic_time_load(&target, &loaded_cleared);
    int store_kept = potr_internal_atomic_optional_monotonic_time_store(
        &target, potr_internal_optional_monotonic_time_some(cplat_monotonic_time{5, 7}));
    int store_rejected = potr_internal_atomic_optional_monotonic_time_store(
        &target, potr_internal_optional_monotonic_time_some(cplat_monotonic_time{-1, 0}));
    int store_rejected_nsec = potr_internal_atomic_optional_monotonic_time_store(
        &target, potr_internal_optional_monotonic_time_some(cplat_monotonic_time{1, 1000000000}));
    int load_after_reject = potr_internal_atomic_optional_monotonic_time_load(&target, &loaded_after_reject);
    // [手順] - 未設定、秒 0・ナノ秒 0、{5, 7} の後の未設定、範囲外の値の格納と読み取りを順に行う。
    // Assert
    EXPECT_EQ(CPLAT_OK, store_none);         // [確認_正常系] - 未設定の格納が CPLAT_OK であること。
    EXPECT_EQ(CPLAT_OK, load_none);          // [確認_正常系] - 未設定の読み取りが CPLAT_OK であること。
    EXPECT_FALSE(loaded_none.is_set);        // [確認_正常系] - 未設定を格納して読むと未設定であること。
    EXPECT_EQ(CPLAT_OK, store_zero);         // [確認_正常系] - some({0, 0}) の格納が CPLAT_OK であること。
    EXPECT_EQ(CPLAT_OK, load_zero);          // [確認_正常系] - some({0, 0}) の読み取りが CPLAT_OK であること。
    EXPECT_TRUE(loaded_zero.is_set);         // [確認_正常系] - some({0, 0}) を格納して読むと設定済みであること。
    EXPECT_EQ(0, loaded_zero.value.tv_sec);  // [確認_正常系] - 読んだ秒部が 0 であること。
    EXPECT_EQ(0, loaded_zero.value.tv_nsec); // [確認_正常系] - 読んだナノ秒部が 0 であること。
    EXPECT_EQ(CPLAT_OK, store_value);        // [確認_正常系] - {5, 7} の格納が CPLAT_OK であること。
    EXPECT_EQ(CPLAT_OK, store_cleared);      // [確認_正常系] - 未設定の格納が CPLAT_OK であること。
    EXPECT_EQ(CPLAT_OK, load_cleared);       // [確認_正常系] - 未設定の読み取りが CPLAT_OK であること。
    EXPECT_FALSE(loaded_cleared.is_set);     // [確認_正常系] - {5, 7} の後に未設定を格納して読むと未設定であること。
    EXPECT_EQ(CPLAT_OK, store_kept);         // [確認_正常系] - {5, 7} の再格納が CPLAT_OK であること。
    // [確認_異常系] - 負の秒部の格納が CPLAT_ERR_OUT_OF_RANGE であること。
    EXPECT_EQ(CPLAT_ERR_OUT_OF_RANGE, store_rejected);
    // [確認_異常系] - 範囲外のナノ秒部の格納が CPLAT_ERR_OUT_OF_RANGE であること。
    EXPECT_EQ(CPLAT_ERR_OUT_OF_RANGE, store_rejected_nsec);
    EXPECT_EQ(CPLAT_OK, load_after_reject);          // [確認_正常系] - 拒否の後の読み取りが CPLAT_OK であること。
    EXPECT_TRUE(loaded_after_reject.is_set);         // [確認_異常系] - 拒否した格納が有効状態を変えないこと。
    EXPECT_EQ(5, loaded_after_reject.value.tv_sec);  // [確認_異常系] - 拒否した格納が秒部を変えないこと。
    EXPECT_EQ(7, loaded_after_reject.value.tv_nsec); // [確認_異常系] - 拒否した格納がナノ秒部を変えないこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 送出可能な状態の記録を無効にすると、そのピアの判定だけが不一致になることの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, flow_peer_ready_cache_invalidate_makes_entry_miss)
{
    // Arrange
    const cplat_monotonic_time now = flow_test_monotonic_from_ms(1000U);
    potr_internal_flow_peer_ready_cache_store(&ctx, 10U, flow_test_monotonic_from_ms(2000U));
    potr_internal_flow_peer_ready_cache_store(&ctx, 11U, flow_test_monotonic_from_ms(2000U));
    // [状態] - ピア 10 と 11 の記録に、現在より後の期限を格納する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - ピア 10 の判定が 1 であること。
    EXPECT_EQ(1, potr_internal_flow_peer_ready_cache_contains(&ctx, 10U, now));
    // Act
    potr_internal_flow_peer_ready_cache_invalidate(&ctx, 10U); // [手順] - ピア 10 の記録を無効にする。
    // Assert
    // [確認_正常系] - ピア 10 の判定が 0 であること。
    EXPECT_EQ(0, potr_internal_flow_peer_ready_cache_contains(&ctx, 10U, now));
    // [確認_正常系] - 別のピア 11 の判定が 1 のままであること。
    EXPECT_EQ(1, potr_internal_flow_peer_ready_cache_contains(&ctx, 11U, now));
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 送出上限を運ばない印が立っている要求と解除で、要求だけを反映し、保持している送出上限と受けた時刻を変えないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, on_packet_without_send_limit_keeps_held_limit)
{
    // Arrange
    const uint8_t trace_payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {kSuppress, 0U, 0U, 0U, 0U, kTraceWithoutLimit};
    const uint8_t resume_payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {kResume, 0U, 0U, 0U, 0U, kNoSendLimit};
    potr_packet suppress = make_packet(kSuppressPayload);
    potr_packet trace = make_packet(trace_payload);
    potr_packet resume = make_packet(resume_payload);
    request_state actual_suppress[2] = {};
    request_state actual_resume[2] = {};
    potr_internal_peer_context *targets[2] = {nullptr, peer10};
    // [状態] - 1:1 とピア 10 の 2 条件で、送出上限 300 の要求と、送出上限を運ばない要求 (理由は通信記録) と解除を用意する。
    // Pre-Assert
    // Act
    for (size_t i = 0U; i < 2U; i++)
    {
        now_at = flow_test_monotonic_from_ms(5000U);
        potr_internal_flow_control_on_packet(&ctx, targets[i], &suppress);
        now_at = flow_test_monotonic_from_ms(5100U);
        potr_internal_flow_control_on_packet(&ctx, targets[i], &trace);
        actual_suppress[i] = load_request_state(targets[i]);
        now_at = flow_test_monotonic_from_ms(5200U);
        potr_internal_flow_control_on_packet(&ctx, targets[i], &resume);
        actual_resume[i] = load_request_state(targets[i]);
    }
    // [手順] - 時刻 5000 に送出上限 300 の要求、5100 に送出上限を運ばない要求、5200 に送出上限を運ばない解除を受ける。
    // Assert
    for (size_t i = 0U; i < 2U; i++)
    {
        EXPECT_EQ(6100U,
                  actual_suppress[i].expire_ms); // [確認_正常系] - 要求の期限が 5100 + 1000 であること。(確認 2 回)
        // [確認_正常系] - 最後に受けた理由の組を保持すること。(確認 2 回)
        EXPECT_EQ(kTraceWithoutLimit, actual_suppress[i].reasons);
        // [確認_正常系] - 要求の後も送出上限 300 が変わらないこと。(確認 2 回)
        EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 300U, actual_suppress[i].send_limit);
        // [確認_正常系] - 送出上限を受けた時刻が 5000 のままであること。(確認 2 回)
        EXPECT_EQ(5000U, actual_suppress[i].received_ms);
        EXPECT_EQ(0U, actual_resume[i].expire_ms); // [確認_正常系] - 解除で要求なしへ戻ること。(確認 2 回)
        // [確認_正常系] - 解除で理由の組が 0 へ戻ること。(確認 2 回)
        EXPECT_EQ(0U, actual_resume[i].reasons);
        // [確認_正常系] - 解除の後も送出上限 300 が変わらないこと。(確認 2 回)
        EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 300U, actual_resume[i].send_limit);
        // [確認_正常系] - 解除の後も送出上限を受けた時刻が 5000 のままであること。(確認 2 回)
        EXPECT_EQ(5000U, actual_resume[i].received_ms);
    }
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 理由と送出上限の組み合わせが意味を持たないパケットを破棄し、要求、理由の組、送出上限を変えないことの確認
// potr-req: id=POTR-TRACE-FUNC-053; uuid=14f3f632-2d03-4a88-be1e-d2765e089c92
TEST_F(potrFlowControlTest, on_packet_discards_invalid_reasons)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTest.SetUp]
    const uint8_t payloads[9][POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {
        {kSuppress, 0U, 0U, 0U, 9U, 0U},                 // 理由のない要求
        {kSuppress, 0U, 0U, 0U, 0U, kNoSendLimit},       // 送出上限を運ばない印だけの要求
        {kSuppress, 0U, 0U, 0U, 0U, 0x81U},              // 容量と、送出上限を運ばない印の両方がある要求
        {kSuppress, 0U, 0U, 0U, 0U, 0x83U},              // 容量、通信記録、送出上限を運ばない印がある要求
        {kSuppress, 0U, 0U, 0U, 9U, kTraceWithoutLimit}, // 送出上限を運ばない印があるのに、送出上限の欄が 0 でない要求
        {kSuppress, 0U, 0U, 0U, 9U, 0x05U},              // 定義していないビットがある要求
        {kResume, 0U, 0U, 0U, 9U, kCapacity},            // 容量の理由が残っている解除
        {kResume, 0U, 0U, 0U, 9U, kTrace},               // 通信記録の理由が残っている解除
        {kResume, 0U, 0U, 0U, 9U, kNoSendLimit},         // 送出上限を運ばない印があるのに、送出上限の欄が 0 でない解除
    };
    potr_packet suppress = make_packet(kSuppressPayload);
    potr_packet cases[10];
    request_state actual[2][10] = {};
    potr_internal_peer_context *targets[2] = {nullptr, peer10};
    for (size_t i = 0U; i < 9U; i++)
    {
        cases[i] = make_packet(payloads[i]);
    }
    cases[9] = make_packet(kSuppressPayload, 5U); // 理由の 1 バイトがない要求
    now_at = flow_test_monotonic_from_ms(5000U);
    potr_internal_flow_control_on_packet(&ctx, nullptr, &suppress);
    potr_internal_flow_control_on_packet(&ctx, peer10, &suppress);
    now_at = flow_test_monotonic_from_ms(5100U);
    // [状態] - 1:1 とピア 10 が、時刻 5000 に要求 (理由は容量、送出上限 300) を受けた状態にし、破棄する 10 種類のパケットを用意する。
    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(_))
        .Times(0); // [Pre-Assert確認_異常系] - potr_internal_send_queue_wake_flow() が呼び出されないこと。
    // Act
    for (size_t t = 0U; t < 2U; t++)
    {
        for (size_t i = 0U; i < 10U; i++)
        {
            potr_internal_flow_control_on_packet(&ctx, targets[t], &cases[i]);
            actual[t][i] = load_request_state(targets[t]);
        }
    }
    // [手順] - 時刻 5100 に、10 種類のパケットを 1:1 とピア 10 へ順に渡し、そのたびに状態を記録する。
    // Assert
    for (size_t t = 0U; t < 2U; t++)
    {
        for (size_t i = 0U; i < 10U; i++)
        {
            SCOPED_TRACE(testing::Message() << "target=" << t << " case=" << i);
            // [確認_異常系] - 要求の期限が変わらないこと。(確認 20 回)
            EXPECT_EQ(6000U, actual[t][i].expire_ms);
            EXPECT_EQ(kCapacity, actual[t][i].reasons); // [確認_異常系] - 理由の組が変わらないこと。(確認 20 回)
            // [確認_異常系] - 送出上限が変わらないこと。(確認 20 回)
            EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 300U, actual[t][i].send_limit);
            // [確認_異常系] - 送出上限を受けた時刻が変わらないこと。(確認 20 回)
            EXPECT_EQ(5000U, actual[t][i].received_ms);
        }
    }
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 「上限なし」が送出上限だけを更新し、有効な要求と理由の組を取り消さず、要求による抑制が続くことの確認
// potr-req: id=POTR-TRACE-FUNC-059; uuid=2a1265db-304f-4a76-8d37-10b32e4b73bd
TEST_F(potrFlowControlTest, on_packet_unlimited_keeps_valid_request)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTest.SetUp]
    const uint8_t unlimited_payload[POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE] = {
        (uint8_t)POTR_FLOW_CONTROL_STATE_UNLIMITED, 0U, 0U, 0U, 0U};
    potr_packet suppress = make_packet(kSuppressPayload);
    potr_packet unlimited = make_packet(unlimited_payload, (uint16_t)POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE);
    request_state actual[2] = {};
    potr_internal_peer_context *targets[2] = {nullptr, peer10};
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    int deferred = -1;
    enable_multi_peer();
    peer10->peer_id = 10U;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&peer10->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    now_at = flow_test_monotonic_from_ms(5000U);
    // [状態] - 1:1 とピア 10 の相手が生存中で、時刻 5000 に要求 (理由は容量、送出上限 300) を受ける状態にする。
    // Pre-Assert
    // Act
    for (size_t i = 0U; i < 2U; i++)
    {
        potr_internal_flow_control_on_packet(&ctx, targets[i], &suppress);
        potr_internal_flow_control_on_packet(&ctx, targets[i], &unlimited);
        actual[i] = load_request_state(targets[i]);
    }
    // [手順] - 要求に続けて「上限なし」を受ける。
    int peer_suppressed =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(5500U), &deferred, nullptr);
    int peer_after_expiry =
        potr_internal_flow_control_peer_state(&ctx, 10U, flow_test_monotonic_from_ms(6000U), &deferred, nullptr);
    ctx.is_multi_peer = 0;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    int suppressed =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(5500U), &wait_span, &allowance);
    int after_expiry =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(6000U), &wait_span, &allowance);
    // [手順] - ピア 10 と 1:1 のそれぞれで、要求の期限の前 (5500) と期限 (6000) に判定する。
    // Assert
    for (size_t i = 0U; i < 2U; i++)
    {
        EXPECT_EQ(6000U, actual[i].expire_ms);   // [確認_正常系] - 要求の期限が変わらないこと。(確認 2 回)
        EXPECT_EQ(kCapacity, actual[i].reasons); // [確認_正常系] - 理由の組が変わらないこと。(確認 2 回)
        // [確認_正常系] - 送出上限が「上限なし (通知済み)」になること。(確認 2 回)
        EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNLIMITED, actual[i].send_limit);
    }
    EXPECT_EQ(1, peer_suppressed);   // [確認_正常系] - ピア 10 で、要求の期限の前は抑制が続くこと。
    EXPECT_EQ(0, peer_after_expiry); // [確認_正常系] - ピア 10 で、要求の期限が経過すると抑制しないこと。
    EXPECT_EQ(1, suppressed);        // [確認_正常系] - 1:1 で、要求の期限の前は抑制が続くこと。
    EXPECT_EQ(0, after_expiry);      // [確認_正常系] - 1:1 で、要求の期限が経過すると抑制しないこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 期限の経過と切断の判定で要求を取り消すとき、理由の組も 0 へ戻すことの確認
// potr-req: id=POTR-TRACE-FUNC-061; uuid=4407788d-17e5-46ef-a665-e0c329509b3a
TEST_F(potrFlowControlTest, request_expiry_and_dead_peer_clear_reasons)
{
    // Arrange
    // [サブ手順参照 名前=potrFlowControlTest.SetUp]
    const uint8_t trace_payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {kSuppress, 0U, 0U, 1U, 0x2CU, kTrace};
    potr_packet trace = make_packet(trace_payload);
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    int deferred = -1;
    request_state before[2] = {};
    request_state peer_actual[2] = {};
    request_state ctx_actual[2] = {};
    const cplat_monotonic_time judge_times[2] = {flow_test_monotonic_from_ms(6000U),
                                                 flow_test_monotonic_from_ms(5500U)};
    const int alive[2] = {1, 0};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    peer10->peer_id = 10U;
    now_at = flow_test_monotonic_from_ms(5000U);
    // [状態] - 要求 (理由は通信記録) を受けた後の、期限の経過 (相手は生存中) と切断の判定 (期限の前) の 2 条件を用意する。
    // Pre-Assert
    // Act
    for (size_t i = 0U; i < 2U; i++)
    {
        cplat_atomic_store_i32(&ctx.health_alive, alive[i], CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_flow_control_on_packet(&ctx, nullptr, &trace);
        before[i] = load_request_state(nullptr);
        (void)potr_internal_flow_control_suppressed(&ctx, judge_times[i], &wait_span, &allowance);
        ctx_actual[i] = load_request_state(nullptr);
    }
    // [手順] - 1:1 で、要求を受けた後に抑制の判定を行う。
    enable_multi_peer();
    for (size_t i = 0U; i < 2U; i++)
    {
        cplat_atomic_store_i32(&peer10->health_alive, alive[i], CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_flow_control_on_packet(&ctx, peer10, &trace);
        (void)potr_internal_flow_control_peer_state(&ctx, 10U, judge_times[i], &deferred, nullptr);
        peer_actual[i] = load_request_state(peer10);
    }
    // [手順] - N:1 のピア 10 で、要求を受けた後に抑制の判定を行う。
    // Assert
    for (size_t i = 0U; i < 2U; i++)
    {
        EXPECT_EQ(kTrace, before[i].reasons);    // [確認_正常系] - 判定の前は理由の組を保持すること。(確認 2 回)
        EXPECT_EQ(0U, ctx_actual[i].expire_ms);  // [確認_正常系] - 1:1 で要求なしへ戻ること。(確認 2 回)
        EXPECT_EQ(0U, ctx_actual[i].reasons);    // [確認_正常系] - 1:1 で理由の組が 0 へ戻ること。(確認 2 回)
        EXPECT_EQ(0U, peer_actual[i].expire_ms); // [確認_正常系] - ピア 10 で要求なしへ戻ること。(確認 2 回)
        EXPECT_EQ(0U, peer_actual[i].reasons);   // [確認_正常系] - ピア 10 で理由の組が 0 へ戻ること。(確認 2 回)
    }
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 期限が経過した要求を取り消す直前に、受信スレッドが新しい要求を反映した場合に、新しい要求と理由の組を取り消さないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, request_expiry_rechecks_deadline_after_lock)
{
    // Arrange
    cplat_timespan wait_span = flow_test_timespan_from_ms(-1);
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&ctx.flow_request_reasons, kCapacity, CPLAT_MEMORY_ORDER_RELEASE);
    flow_test_atomic_optional_time_store(
        &ctx.flow_request_expire_at, potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(1000U)));
    // [状態] - 1:1 の送信者で、期限 1000 の要求 (理由は容量) を保持する状態にする。
    // [状態] - cplat_local_lock_lock() から、期限 3000 の新しい要求 (理由は通信記録) を反映して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(ctx.flow_limit_mutex, _))
        .WillByDefault(
            [&](cplat_local_lock *, cplat_timespan)
            {
                flow_test_atomic_optional_time_store(
                    &ctx.flow_request_expire_at,
                    potr_internal_optional_monotonic_time_some(flow_test_monotonic_from_ms(3000U)));
                cplat_atomic_store_i32(&ctx.flow_request_reasons, kTrace, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_OK;
            });
    // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(ctx.flow_limit_mutex)).WillByDefault(Return());
    // Pre-Assert
    // Act
    int suppressed =
        potr_internal_flow_control_suppressed(&ctx, flow_test_monotonic_from_ms(2000U), &wait_span, &allowance);
    request_state actual = load_request_state(nullptr);
    // [手順] - 期限を読んだ後、排他の取得までの間に新しい要求が反映される順で、時刻 2000 に判定する。
    // Assert
    EXPECT_EQ(1, suppressed);           // [確認_正常系] - 新しい要求によって抑制が続くこと。
    EXPECT_EQ(3000U, actual.expire_ms); // [確認_正常系] - 新しい要求の期限を取り消さないこと。
    EXPECT_EQ(kTrace, actual.reasons);  // [確認_正常系] - 新しい要求の理由の組を取り消さないこと。
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]

// 「相手なし」のときに、送出上限を運ばない要求を受けると未通知へ戻して問い合わせを送出し、破棄する要求では戻さないことの確認
// [サブ手順参照 名前=potrFlowControlTest.SetUp]
TEST_F(potrFlowControlTest, no_peer_recovers_on_request_without_send_limit)
{
    // Arrange
    const uint8_t trace_payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {kSuppress, 0U, 0U, 0U, 0U, kTraceWithoutLimit};
    const uint8_t invalid_payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {kSuppress, 0U, 0U, 0U, 0U, 0x83U};
    potr_packet trace = make_packet(trace_payload);
    potr_packet invalid = make_packet(invalid_payload);
    potr_internal_peer_context *targets[2] = {nullptr, peer10};
    request_state after_invalid[2] = {};
    request_state after_trace[2] = {};
    int sent_after_invalid[2] = {};
    int sent_after_trace[2] = {};
    trace.flags = POTR_FLAG_FLOW_CONTROL;
    invalid.flags = POTR_FLAG_FLOW_CONTROL;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_window.next_seq = 30U;
    peer10->send_window.next_seq = 30U;
    cplat_atomic_store_i32(&ctx.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_i32(&peer10->health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_NO_PEER, CPLAT_MEMORY_ORDER_RELEASE);
    peer10->flow_send_limit = POTR_FLOW_SEND_LIMIT_NO_PEER;
    now_at = flow_test_monotonic_from_ms(3000U);
    // [状態] - 1:1 とピア 10 が「相手なし」で、次の通番が 30 の状態にする。
    // Pre-Assert
    // Act
    for (size_t i = 0U; i < 2U; i++)
    {
        if (targets[i] != nullptr)
        {
            enable_multi_peer();
            (void)cplat_local_lock_lock(ctx.peers_mutex, cplat_timespan_infinity());
        }
        clear_records();
        potr_internal_flow_control_on_peer_packet(&ctx, targets[i], &invalid);
        potr_internal_flow_control_on_packet(&ctx, targets[i], &invalid);
        after_invalid[i] = load_request_state(targets[i]);
        sent_after_invalid[i] = sendto_count;
        potr_internal_flow_control_on_peer_packet(&ctx, targets[i], &trace);
        potr_internal_flow_control_on_packet(&ctx, targets[i], &trace);
        after_trace[i] = load_request_state(targets[i]);
        sent_after_trace[i] = sendto_count;
        if (targets[i] != nullptr)
        {
            cplat_local_lock_unlock(ctx.peers_mutex);
        }
    }
    // [手順] - 破棄する要求 (理由 0x83) と、送出上限を運ばない要求 (理由 0x82) を、受信スレッドと同じ順で反映する。
    // Assert
    for (size_t i = 0U; i < 2U; i++)
    {
        // [確認_異常系] - 破棄する要求では「相手なし」のままであること。(確認 2 回)
        EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, after_invalid[i].send_limit);
        EXPECT_EQ(0, sent_after_invalid[i]); // [確認_異常系] - 破棄する要求では問い合わせを送出しないこと。(確認 2 回)
        // [確認_正常系] - 次の通番 30 を基準とする未通知へ戻ること。(確認 2 回)
        EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 30U, after_trace[i].send_limit);
        EXPECT_EQ(1, sent_after_trace[i]); // [確認_正常系] - 問い合わせを 1 回送出すること。(確認 2 回)
        // [確認_正常系] - 要求の期限が 3000 + 1000 であること。(確認 2 回)
        EXPECT_EQ(4000U, after_trace[i].expire_ms);
        // [確認_正常系] - 理由の組を保持すること。(確認 2 回)
        EXPECT_EQ(kTraceWithoutLimit, after_trace[i].reasons);
    }
}
// [サブ手順参照 名前=potrFlowControlTest.TearDown]
