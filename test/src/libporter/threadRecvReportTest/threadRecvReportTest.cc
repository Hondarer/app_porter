/**
 *******************************************************************************
 *  @file           threadRecvReportTest.cc
 *  @brief          受信報告の周期、ばらつきと暗号化を検証します。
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
#include "thread_recv_report.h"
#include <cstring>
#include <vector>
using namespace testing;

namespace
{
cplat_timespan SpanMs(int64_t milliseconds)
{
    return cplat_timespan{milliseconds / 1000, (milliseconds % 1000) * 1000000};
}

cplat_monotonic_time MonoMs(int64_t milliseconds)
{
    return cplat_monotonic_time{milliseconds / 1000, (milliseconds % 1000) * 1000000};
}

int64_t ToMs(cplat_timespan span)
{
    return span.tv_sec * 1000 + span.tv_nsec / 1000000;
}

int64_t ToMs(cplat_monotonic_time time)
{
    return time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

/* 未設定は 0 (予定なし) として扱います。 */
int64_t ToMs(potr_internal_optional_monotonic_time time)
{
    if (!potr_internal_optional_monotonic_time_is_set(&time))
    {
        return 0;
    }
    return ToMs(time.value);
}

void SetHealthInterval(potr_context &ctx, int64_t milliseconds)
{
    ctx.health_interval.control = POTR_TIME_CONTROL_VALUE;
    ctx.health_interval.value = SpanMs(milliseconds);
}
} // namespace

// 一対多の報告間隔が 100%〜150% の境界内に収まることの確認
TEST(threadRecvReportTest, randomized_intervals_include_bounds)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_context ctx = {};
    cplat_timespan interval[4] = {};
    int actual_ret[4] = {};
    uint32_t random_value = 0;
    SetHealthInterval(ctx, 100);
    ON_CALL(mock_cplat, cplat_random_bytes(_, _))
        .WillByDefault(
            [&](void *out, size_t size)
            {
                std::memcpy(out, &random_value, size);
                return CPLAT_OK;
            }); // [状態] - 乱数の下限と上限を指定できるようにする。
    // Pre-Assert
    // Act
    // [手順] - multicast と broadcast の下限と上限の間隔を取得する。
    ctx.service.type = POTR_TYPE_MULTICAST;
    actual_ret[0] = thread_recv_report_interval(&ctx, &interval[0]);
    random_value = 50000000U;
    actual_ret[1] = thread_recv_report_interval(&ctx, &interval[1]);
    ctx.service.type = POTR_TYPE_BROADCAST;
    random_value = 0;
    actual_ret[2] = thread_recv_report_interval(&ctx, &interval[2]);
    random_value = 50000000U;
    actual_ret[3] = thread_recv_report_interval(&ctx, &interval[3]);
    // Assert
    for (size_t i = 0; i < 4; i++)
    {
        EXPECT_EQ(POTR_OK, actual_ret[i]); // [確認_正常系 回数=4] - 間隔の決定が成功すること。
        EXPECT_GE(ToMs(interval[i]), 100); // [確認_正常系 回数=4] - 100% 以上であること。
        EXPECT_LE(ToMs(interval[i]), 150); // [確認_正常系 回数=4] - 150% 以下であること。
    }
    EXPECT_EQ(100, ToMs(interval[0])); // [確認_正常系] - 下限 100% を含むこと。
    EXPECT_EQ(150, ToMs(interval[1])); // [確認_正常系] - 上限 150% を含むこと。
}

// RAW、監視無効、送信者では受信報告を送らないことの確認
TEST(threadRecvReportTest, disabled_and_raw_do_not_send)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.role = POTR_ROLE_RECEIVER;
    SetHealthInterval(ctx, 100);
    int actual_ret[5] = {};
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 対象外の構成で受信報告を送出しないこと。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _)).Times(0);
    // Act
    // [手順] - RAW 3 種、監視無効、送信者に対して周期処理を行う。
    ctx.service.type = POTR_TYPE_UNICAST_RAW;
    actual_ret[0] = thread_recv_report_tick(&ctx, MonoMs(1000));
    ctx.service.type = POTR_TYPE_MULTICAST_RAW;
    actual_ret[1] = thread_recv_report_tick(&ctx, MonoMs(1000));
    ctx.service.type = POTR_TYPE_BROADCAST_RAW;
    actual_ret[2] = thread_recv_report_tick(&ctx, MonoMs(1000));
    ctx.service.type = POTR_TYPE_UNICAST;
    SetHealthInterval(ctx, 0);
    actual_ret[3] = thread_recv_report_tick(&ctx, MonoMs(1000));
    SetHealthInterval(ctx, 100);
    ctx.role = POTR_ROLE_SENDER;
    actual_ret[4] = thread_recv_report_tick(&ctx, MonoMs(1000));
    // Assert
    for (size_t i = 0; i < 5; i++)
    {
        EXPECT_EQ(POTR_OK, actual_ret[i]); // [確認_正常系 回数=5] - 対象外の周期処理は成功として戻ること。
    }
    EXPECT_EQ(0U, ToMs(ctx.next_report_at)); // [確認_正常系] - 報告の予定を作らないこと。
}

// 受信者の識別子と全経路状態を暗号化して予定時刻だけ送ることの確認
TEST(threadRecvReportTest, encrypted_report_at_each_deadline_on_all_paths)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    std::vector<std::vector<uint8_t>> emitted;
    std::vector<cplat_socket> paths;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.service.encrypt_enabled = 1;
    ctx.service.src_port = 4000;
    ctx.service.service_id = 9;
    ctx.session_id = 123;
    ctx.session_ts.tv_sec = 10;
    ctx.session_ts.tv_nsec = 20;
    SetHealthInterval(ctx, 100);
    ctx.n_path = 2;
    ctx.sock[0] = static_cast<cplat_socket>(7);
    ctx.sock[1] = static_cast<cplat_socket>(8);
    ctx.src_addr_resolved[0] = ctx.src_addr_resolved[1] = cplat_hton32(0x7f000001U);
    cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_NORMAL, CPLAT_MEMORY_ORDER_RELAXED);
    cplat_atomic_store_u8(&ctx.path_ping_state[1], POTR_PING_STATE_ABNORMAL, CPLAT_MEMORY_ORDER_RELAXED);
    potr_internal_tx_session_init(&ctx.tx_session);
    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が 4 回呼び出されること。(2 周期にそれぞれ 2 経路から送ることの確認)
    // [Pre-Assert手順] - potr_internal_udp_sendto() から、封緘したワイヤーと送出経路を保存して POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .Times(4)
        .WillRepeatedly(
            [&](potr_context *c, int path_idx, const void *wire, size_t size, const cplat_ipv4_endpoint *destination,
                cplat_error *)
            {
                const auto *bytes = static_cast<const uint8_t *>(wire);
                emitted.emplace_back(bytes, bytes + size);
                paths.push_back(c->sock[path_idx]);
                // [Pre-Assert確認_正常系 回数=4] - NACK と同じ送信元ポートを宛先とすること。
                EXPECT_EQ(cplat_hton16(4000), destination->port);
                return POTR_OK;
            });
    // Act
    // [手順] - 起動時、期限直前、1 周期目と 2 周期目で報告処理を行う。
    int actual_ret_start = thread_recv_report_tick(&ctx, MonoMs(1000));
    int actual_ret_early = thread_recv_report_tick(&ctx, MonoMs(1099));
    int actual_ret_first = thread_recv_report_tick(&ctx, MonoMs(1100));
    int actual_ret_second = thread_recv_report_tick(&ctx, MonoMs(1200));
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_start);                      // [確認_正常系] - 初回は予定時刻を設定すること。
    EXPECT_EQ(POTR_OK, actual_ret_early);                      // [確認_正常系] - 期限前の処理が成功すること。
    EXPECT_EQ(POTR_OK, actual_ret_first);                      // [確認_正常系] - 1 周期目に送出できること。
    EXPECT_EQ(POTR_OK, actual_ret_second);                     // [確認_正常系] - 2 周期目に送出できること。
    ASSERT_EQ(4U, emitted.size());                             // [確認_正常系] - 全送出を捕捉できること。
    EXPECT_EQ((std::vector<cplat_socket>{7, 8, 7, 8}), paths); // [確認_正常系] - 毎回全経路へ送ること。
    EXPECT_EQ(1300U, ToMs(ctx.next_report_at));                // [確認_正常系] - 次回は実効間隔後となること。
    for (size_t i = 0; i < 4; i++)
    {
        potr_packet packet = {};
        uint8_t plaintext[POTR_MAX_PATH] = {};
        uint8_t derived_key[POTR_CRYPTO_KEY_SIZE] = {};
        // [確認_正常系 回数=4] - REPORT のワイヤーを解析できること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&packet, emitted[i].data(), emitted[i].size()));
        // [確認_正常系 回数=4] - REPORT を暗号化していること。
        EXPECT_EQ(POTR_FLAG_REPORT | POTR_FLAG_ENCRYPTED, packet.flags);
        const potr_internal_u128 full_counter = {packet.tx_counter_high, packet.tx_counter};
        const potr_internal_u128 gen = potr_internal_u128_key_generation(full_counter);
        // [状態確認] - PSK セッション世代鍵を導出できること。(確認 4 回)
        ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(ctx.service.encrypt_key, packet.service_id,
                                                                packet.member_id, packet.session_tv_sec,
                                                                packet.session_tv_nsec, packet.session_id,
                                                                POTR_INTERNAL_PSK_DEST_UNICAST, 0U, gen, derived_key));
        // [確認_正常系 回数=4] - REPORT のペイロードを導出した世代鍵で開封できること。
        ASSERT_EQ(POTR_OK,
                  potr_internal_packet_open(&packet, emitted[i].data(), derived_key, plaintext, sizeof(plaintext)));
        EXPECT_EQ(123U, packet.session_id);           // [確認_正常系 回数=4] - 受信者自身のセッション識別子を使うこと。
        EXPECT_EQ(0U, packet.seq_num);                // [確認_正常系 回数=4] - 通番を 0 とすること。
        EXPECT_EQ(0U, packet.ack_num);                // [確認_正常系 回数=4] - 確認通番を 0 とすること。
        EXPECT_EQ(POTR_MAX_PATH, packet.payload_size);     // [確認_正常系 回数=4] - 全経路の状態を格納すること。
        EXPECT_EQ(POTR_PING_STATE_NORMAL, plaintext[0]);   // [確認_正常系 回数=4] - 正常な経路を報告すること。
        EXPECT_EQ(POTR_PING_STATE_ABNORMAL, plaintext[1]); // [確認_正常系 回数=4] - 不達の経路を報告すること。
        EXPECT_EQ(i, packet.tx_counter); // [確認_正常系 回数=4] - 各周期と経路で送出通番を更新すること。
    }
}

namespace
{
// ワイヤーの位置 offset から、ネットワーク バイト オーダーの 32 ビット値を読む。
uint32_t ReadWire32(const std::vector<uint8_t> &wire, size_t offset)
{
    return ((uint32_t)wire[offset] << 24) | ((uint32_t)wire[offset + 1U] << 16) | ((uint32_t)wire[offset + 2U] << 8) |
           (uint32_t)wire[offset + 3U];
}
} // namespace

// multicast の受信者が、送出上限がある場合は seq_num を許可数の上限、ack_num を送出上限とし、ない場合は 0 とすることの確認
TEST(threadRecvReportTest, multicast_report_carries_send_limit)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    std::vector<std::vector<uint8_t>> emitted;
    int limit_held = 1;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.service.src_port = 4000;
    ctx.service.service_id = 9;
    ctx.session_id = 123;
    SetHealthInterval(ctx, 100);
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(7);
    ctx.src_addr_resolved[0] = cplat_hton32(0x7f000001U);
    potr_internal_tx_session_init(&ctx.tx_session);
    // [状態] - 暗号化しない multicast の受信者で、経路 1 本とする。
    ON_CALL(mock_cplat, cplat_random_bytes(_, _))
        .WillByDefault(
            [](void *out, size_t size)
            {
                std::memset(out, 0, size);
                return CPLAT_OK;
            }); // [状態] - 報告間隔のばらつきを 0 にする。
    ON_CALL(mock_porter, potr_internal_flow_control_report_limit(_, _, _))
        .WillByDefault(
            [&](potr_context *, uint32_t *send_limit, uint32_t *max_allowance)
            {
                *send_limit = limit_held != 0 ? 0x12345678U : 0U;
                *max_allowance = limit_held != 0 ? 42U : 0U;
                return limit_held;
            }); // [状態] - limit_held が 1 の間は送出上限 0x12345678 と許可数の上限 42 を返し、0 の間は送出上限がないことを返す。
    ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                const auto *bytes = static_cast<const uint8_t *>(wire);
                emitted.emplace_back(bytes, bytes + size);
                return POTR_OK;
            }); // [状態] - 送出したワイヤーを保存する。
    // Pre-Assert
    // Act
    int actual_ret_start =
        thread_recv_report_tick(&ctx, MonoMs(1000)); // [手順] - 起動時の周期処理で、報告の予定を作る。
    int actual_ret_held =
        thread_recv_report_tick(&ctx, MonoMs(1100)); // [手順] - 送出上限がある状態で、1 周期目の報告を送る。
    limit_held = 0;
    int actual_ret_none =
        thread_recv_report_tick(&ctx, MonoMs(1200)); // [手順] - 送出上限がない状態で、2 周期目の報告を送る。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_start);        // [確認_正常系] - 起動時の周期処理が成功すること。
    EXPECT_EQ(POTR_OK, actual_ret_held);         // [確認_正常系] - 送出上限がある報告を送れること。
    EXPECT_EQ(POTR_OK, actual_ret_none);         // [確認_正常系] - 送出上限がない報告を送れること。
    ASSERT_EQ(2U, emitted.size());               // [確認_正常系] - 2 回送出すること。
    EXPECT_EQ(42U, ReadWire32(emitted[0], 20U)); // [確認_正常系] - 1 回目の seq_num が許可数の上限 (42) であること。
    EXPECT_EQ(0x12345678U, ReadWire32(emitted[0], 24U)); // [確認_正常系] - 1 回目の ack_num が送出上限であること。
    EXPECT_EQ(0U, ReadWire32(emitted[1], 20U)); // [確認_正常系] - 2 回目の seq_num が 0 (送出上限なし) であること。
    EXPECT_EQ(0U, ReadWire32(emitted[1], 24U)); // [確認_正常系] - 2 回目の ack_num が 0 であること。
    EXPECT_EQ(emitted[0].size(), emitted[1].size()); // [確認_正常系] - 報告の大きさが送出上限の有無で変わらないこと。
}

// unicast の受信者も、送出上限がある場合は seq_num を許可数の上限、ack_num を送出上限とし、ない場合は 0 とすることの確認
TEST(threadRecvReportTest, unicast_report_carries_send_limit)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    std::vector<std::vector<uint8_t>> emitted;
    int limit_held = 1;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.service.src_port = 4000;
    ctx.service.service_id = 9;
    SetHealthInterval(ctx, 100);
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(7);
    ctx.src_addr_resolved[0] = cplat_hton32(0x7f000001U);
    potr_internal_tx_session_init(&ctx.tx_session);
    // [状態] - 暗号化しない unicast の受信者で、経路 1 本とする。
    ON_CALL(mock_porter, potr_internal_flow_control_report_limit(_, _, _))
        .WillByDefault(
            [&](potr_context *, uint32_t *send_limit, uint32_t *max_allowance)
            {
                *send_limit = limit_held != 0 ? 0x12345678U : 0U;
                *max_allowance = limit_held != 0 ? 208U : 0U;
                return limit_held;
            }); // [状態] - limit_held が 1 の間は送出上限 0x12345678 と許可数の上限 208 を返し、0 の間は送出上限がないことを返す。
    ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                const auto *bytes = static_cast<const uint8_t *>(wire);
                emitted.emplace_back(bytes, bytes + size);
                return POTR_OK;
            }); // [状態] - 送出したワイヤーを保存する。
    // Pre-Assert
    // Act
    int actual_ret_start =
        thread_recv_report_tick(&ctx, MonoMs(1000)); // [手順] - 起動時の周期処理で、報告の予定を作る。
    int actual_ret_held =
        thread_recv_report_tick(&ctx, MonoMs(1100)); // [手順] - 送出上限がある状態で、1 周期目の報告を送る。
    limit_held = 0;
    int actual_ret_none =
        thread_recv_report_tick(&ctx, MonoMs(1200)); // [手順] - 送出上限がない状態で、2 周期目の報告を送る。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_start);         // [確認_正常系] - 起動時の周期処理が成功すること。
    EXPECT_EQ(POTR_OK, actual_ret_held);          // [確認_正常系] - 送出上限がある報告を送れること。
    EXPECT_EQ(POTR_OK, actual_ret_none);          // [確認_正常系] - 送出上限がない報告を送れること。
    ASSERT_EQ(2U, emitted.size());                // [確認_正常系] - 2 回送出すること。
    EXPECT_EQ(208U, ReadWire32(emitted[0], 20U)); // [確認_正常系] - 1 回目の seq_num が許可数の上限 (208) であること。
    EXPECT_EQ(0x12345678U, ReadWire32(emitted[0], 24U)); // [確認_正常系] - 1 回目の ack_num が送出上限であること。
    EXPECT_EQ(0U, ReadWire32(emitted[1], 20U)); // [確認_正常系] - 2 回目の seq_num が 0 (送出上限なし) であること。
    EXPECT_EQ(0U, ReadWire32(emitted[1], 24U)); // [確認_正常系] - 2 回目の ack_num が 0 であること。
    EXPECT_EQ(emitted[0].size(), emitted[1].size()); // [確認_正常系] - 報告の大きさが送出上限の有無で変わらないこと。
}

// multicast と broadcast の受信者が、送信者を採用した時に、周期の受信報告と同じ形式の報告を 1 回送り、周期の予定時刻を変更しないことの確認
// potr-req: id=POTR-DELIVERY-FUNC-018; uuid=7ec73e14-fe88-4e9c-994a-6d8990caa4ba
TEST(threadRecvReportTest, adoption_report_matches_periodic_format_and_keeps_schedule)
{
    // Arrange
    // [状態] - 宛先を共有する 2 種の受信者を用意する。
    for (const potr_type type : {POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST})
    {
        SCOPED_TRACE(static_cast<int>(type));
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        std::vector<std::vector<uint8_t>> emitted;
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.service.type = type;
        ctx.service.src_port = 4000;
        ctx.service.service_id = 9;
        ctx.session_id = 321;
        ctx.session_ts.tv_sec = 50;
        ctx.session_ts.tv_nsec = 60;
        SetHealthInterval(ctx, 500);
        ctx.n_path = 1;
        ctx.sock[0] = static_cast<cplat_socket>(7);
        ctx.src_addr_resolved[0] = cplat_hton32(0x7f000001U);
        cplat_atomic_store_u8(&ctx.path_ping_state[0], POTR_PING_STATE_NORMAL, CPLAT_MEMORY_ORDER_RELAXED);
        cplat_atomic_store_u8(&ctx.path_ping_state[1], POTR_PING_STATE_ABNORMAL, CPLAT_MEMORY_ORDER_RELAXED);
        potr_internal_tx_session_init(&ctx.tx_session);
        ON_CALL(mock_cplat, cplat_random_bytes(_, _))
            .WillByDefault(
                [](void *out, size_t size)
                {
                    std::memset(out, 0, size);
                    return CPLAT_OK;
                }); // [状態] - 周期の報告のばらつきを 0 にする。
        ON_CALL(mock_porter, potr_internal_flow_control_report_limit(_, _, _))
            .WillByDefault(
                [](potr_context *, uint32_t *send_limit, uint32_t *max_allowance)
                {
                    *send_limit = 0x11223344U;
                    *max_allowance = 84U;
                    return 1;
                }); // [状態] - 送出上限 0x11223344 と許可数の上限 84 を返す。
        ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
            .WillByDefault(
                [&](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
                {
                    const auto *bytes = static_cast<const uint8_t *>(wire);
                    emitted.emplace_back(bytes, bytes + size);
                    return POTR_OK;
                }); // [状態] - 送出したワイヤーを保存する。

        // Pre-Assert

        // Act
        const int init_ret = thread_recv_report_tick(&ctx, MonoMs(1000)); // [手順] - 周期の報告の予定を作る。
        const int adopt_ret = thread_recv_report_on_adopted(&ctx);        // [手順] - 送信者を採用した時の処理を行う。
        const size_t sent_on_adoption = emitted.size();
        const int64_t next_after_adoption = ToMs(ctx.next_report_at);
        // [手順] - 予定の時刻に、周期の処理を行う。
        const int periodic_ret = thread_recv_report_tick(&ctx, MonoMs(1500));

        // Assert
        EXPECT_EQ(POTR_OK, init_ret);         // [確認_正常系 回数=2] - 予定を作る処理が成功すること。
        EXPECT_EQ(POTR_OK, adopt_ret);        // [確認_正常系 回数=2] - 採用した時の処理が成功すること。
        EXPECT_EQ(POTR_OK, periodic_ret);     // [確認_正常系 回数=2] - 周期の処理が成功すること。
        EXPECT_EQ(1U, sent_on_adoption);      // [確認_正常系 回数=2] - 採用した時に 1 回だけ送ること。
        EXPECT_EQ(1500, next_after_adoption); // [確認_正常系 回数=2] - 周期の予定時刻が変わらないこと。
        ASSERT_EQ(2U, emitted.size());        // [確認_正常系 回数=2] - 周期の報告と合わせて 2 回送ること。

        for (const std::vector<uint8_t> &wire : emitted)
        {
            potr_packet packet = {};
            // [確認_正常系 回数=2*2] - 受信報告を解析できること。
            ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&packet, wire.data(), wire.size()));
            EXPECT_EQ(POTR_FLAG_REPORT, packet.flags); // [確認_正常系 回数=2*2] - 種別が REPORT であること。
            EXPECT_EQ(321U, packet.session_id);        // [確認_正常系 回数=2*2] - セッション識別子が一致すること。
            EXPECT_EQ(84U, packet.seq_num);            // [確認_正常系 回数=2*2] - 許可数の上限 (84) が一致すること。
            EXPECT_EQ(0x11223344U, packet.ack_num);    // [確認_正常系 回数=2*2] - 送出上限の値が一致すること。
            EXPECT_EQ(POTR_MAX_PATH, packet.payload_size); // [確認_正常系 回数=2*2] - ペイロード長が一致すること。
            // [確認_正常系 回数=2*2] - 経路 0 の状態が一致すること。
            EXPECT_EQ(POTR_PING_STATE_NORMAL, packet.payload[0]);
            // [確認_正常系 回数=2*2] - 経路 1 の状態が一致すること。
            EXPECT_EQ(POTR_PING_STATE_ABNORMAL, packet.payload[1]);
        }
    }
}

// unicast の受信者、送信者、受信報告が無効な構成では、送信者を採用した時の報告を送らないことの確認
TEST(threadRecvReportTest, adoption_report_is_limited_to_shared_destination_receivers)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.src_port = 4000;
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(7);
    ctx.src_addr_resolved[0] = cplat_hton32(0x7f000001U);
    potr_internal_tx_session_init(&ctx.tx_session);
    int actual_ret[3] = {};

    // [状態] - 報告を送れる経路を 1 本持つ局を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_udp_sendto() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _)).Times(0);

    // Act
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_UNICAST;
    SetHealthInterval(ctx, 1000);
    actual_ret[0] = thread_recv_report_on_adopted(&ctx); // [手順] - unicast の受信者で、採用した時の処理を行う。
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_MULTICAST;
    actual_ret[1] = thread_recv_report_on_adopted(&ctx); // [手順] - multicast の送信者で、同じ処理を行う。
    ctx.role = POTR_ROLE_RECEIVER;
    SetHealthInterval(ctx, 0);
    // [手順] - 受信報告が無効な multicast の受信者で、同じ処理を行う。
    actual_ret[2] = thread_recv_report_on_adopted(&ctx);

    // Assert
    for (const int ret : actual_ret)
    {
        EXPECT_EQ(POTR_OK, ret); // [確認_正常系 回数=3] - 対象外の構成では、成功として戻ること。
    }
}
