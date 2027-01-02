/**
 *******************************************************************************
 *  @file           receiverReportTest.cc
 *  @brief          受信報告の登録、期限、上限とリプレイ記録を検証します。
 *
 *******************************************************************************
 */
#include <cplat/base/macro.h>
#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <porter/protocol/receiver_report.h>
#include <atomic>
#include <cstring>
#include <cstdlib>
#include <thread>
using namespace testing;

static cplat_monotonic_time MonoMs(uint64_t milliseconds)
{
    cplat_monotonic_time value = {0, 0};
    EXPECT_EQ(CPLAT_OK,
              cplat_monotonic_time_from_parts(static_cast<int64_t>(milliseconds / 1000U),
                                              static_cast<int64_t>((milliseconds % 1000U) * 1000000U), &value));
    return value;
}

static cplat_timespan SpanMs(uint64_t milliseconds)
{
    cplat_timespan value = {0, 0};
    EXPECT_EQ(CPLAT_OK, cplat_timespan_from_milliseconds(static_cast<int64_t>(milliseconds), &value));
    return value;
}

static bool SameSpan(cplat_timespan left, cplat_timespan right)
{
    int order = 0;
    return cplat_timespan_compare(&left, &right, &order) == CPLAT_OK && order == 0;
}

// 単調時刻の原子的な保持が、非負の秒の全範囲を保存し、範囲外の値の保存を拒んで直前の値を保つことの確認
TEST(receiverReportTest, atomic_monotonic_time_keeps_full_nonnegative_seconds_range)
{
    // Arrange
    potr_internal_atomic_monotonic_time stored = {};
    cplat_monotonic_time maximum = {INT64_MAX, 999999999};
    cplat_monotonic_time actual = {0, 0};
    cplat_monotonic_time invalid = {-1, 0};

    // Pre-Assert

    // Act & Assert
    // [確認_正常系] - potr_internal_monotonic_atomic_time_store() の戻り値が CPLAT_OK であること。
    EXPECT_EQ(CPLAT_OK, potr_internal_monotonic_atomic_time_store(&stored, maximum));
    // [確認_正常系] - potr_internal_monotonic_atomic_time_load() の戻り値が CPLAT_OK であること。
    EXPECT_EQ(CPLAT_OK, potr_internal_monotonic_atomic_time_load(&stored, &actual));
    EXPECT_EQ(INT64_MAX, actual.tv_sec);  // [確認_正常系] - actual.tv_sec が INT64_MAX であること。
    EXPECT_EQ(999999999, actual.tv_nsec); // [確認_正常系] - actual.tv_nsec が 999999999 であること。
    // [確認_異常系] - potr_internal_monotonic_atomic_time_store() の戻り値が CPLAT_ERR_OUT_OF_RANGE であること。
    EXPECT_EQ(CPLAT_ERR_OUT_OF_RANGE, potr_internal_monotonic_atomic_time_store(&stored, invalid));
    // [確認_正常系] - potr_internal_monotonic_atomic_time_load() の戻り値が CPLAT_OK であること。
    EXPECT_EQ(CPLAT_OK, potr_internal_monotonic_atomic_time_load(&stored, &actual));
    // [確認_正常系] - actual.tv_sec が INT64_MAX であること。(失敗した保存が直前の値を保つことの確認)
    EXPECT_EQ(INT64_MAX, actual.tv_sec);
    EXPECT_EQ(999999999, actual.tv_nsec); // [確認_正常系] - actual.tv_nsec が 999999999 であること。

    invalid = {0, -1};
    // [確認_異常系] - potr_internal_monotonic_atomic_time_store() の戻り値が CPLAT_ERR_OUT_OF_RANGE であること。
    EXPECT_EQ(CPLAT_ERR_OUT_OF_RANGE, potr_internal_monotonic_atomic_time_store(&stored, invalid));
    invalid = {0, 1000000000};
    // [確認_異常系] - potr_internal_monotonic_atomic_time_store() の戻り値が CPLAT_ERR_OUT_OF_RANGE であること。
    EXPECT_EQ(CPLAT_ERR_OUT_OF_RANGE, potr_internal_monotonic_atomic_time_store(&stored, invalid));
}

// 複数の読者が、同時更新中も公開済みの単調時刻の組だけを読み取ることの確認
TEST(receiverReportTest, atomic_monotonic_time_load_returns_only_complete_pairs_during_concurrent_writes)
{
    // Arrange
    potr_internal_atomic_monotonic_time stored = {};
    const cplat_monotonic_time first = {INT64_C(4294967296), 111111111};
    const cplat_monotonic_time second = {INT64_MAX - 1, 888888888};
    std::atomic<bool> start{false};
    std::atomic<int> writers_remaining{2};
    std::atomic<int> invalid_pairs{0};

    // [状態確認] - potr_internal_monotonic_atomic_time_store() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, potr_internal_monotonic_atomic_time_store(&stored, first));
    auto writer = [&](cplat_monotonic_time value)
    {
        while (!start.load(std::memory_order_acquire))
        {
            std::this_thread::yield();
        }
        for (uint32_t i = 0U; i < 50000U; ++i)
        {
            if (potr_internal_monotonic_atomic_time_store(&stored, value) != CPLAT_OK)
            {
                invalid_pairs.fetch_add(1, std::memory_order_relaxed);
            }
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
            if (potr_internal_monotonic_atomic_time_load(&stored, &actual) != CPLAT_OK ||
                !((actual.tv_sec == first.tv_sec && actual.tv_nsec == first.tv_nsec) ||
                  (actual.tv_sec == second.tv_sec && actual.tv_nsec == second.tv_nsec)))
            {
                invalid_pairs.fetch_add(1, std::memory_order_relaxed);
            }
            reads++;
        } while (writers_remaining.load(std::memory_order_acquire) != 0 || reads < 10000U);
    };

    std::thread first_writer(writer, first);
    std::thread second_writer(writer, second);
    std::thread first_reader(reader);
    std::thread second_reader(reader);
    // Act
    start.store(true, std::memory_order_release);
    first_writer.join();
    second_writer.join();
    first_reader.join();
    second_reader.join();

    // Assert
    // [確認_正常系] - invalid_pairs.load() の戻り値が 0 であること。
    EXPECT_EQ(0, invalid_pairs.load(std::memory_order_relaxed));
}

static bool SameTime(cplat_monotonic_time left, cplat_monotonic_time right)
{
    int order = 0;
    return cplat_monotonic_time_compare(&left, &right, &order) == CPLAT_OK && order == 0;
}

static bool operator==(uint64_t milliseconds, cplat_monotonic_time right)
{
    return SameTime(MonoMs(milliseconds), right);
}

static bool SameTime(cplat_monotonic_time left, potr_internal_optional_monotonic_time right)
{
    return potr_internal_optional_monotonic_time_is_set(&right) && SameTime(left, right.value);
}

static bool operator==(uint64_t milliseconds, potr_internal_optional_monotonic_time right)
{
    return SameTime(MonoMs(milliseconds), right);
}

static potr_time_setting SettingMs(uint64_t milliseconds)
{
    potr_time_setting value = {};
    value.control = POTR_TIME_CONTROL_VALUE;
    value.value = SpanMs(milliseconds);
    return value;
}

static potr_time_setting DisabledTime(void)
{
    potr_time_setting value = {};
    value.control = POTR_TIME_CONTROL_DISABLED;
    return value;
}

static uint64_t RemainingMs(cplat_monotonic_time deadline, cplat_monotonic_time now)
{
    cplat_timespan remaining = {0, 0};
    int64_t milliseconds = 0;
    int order = 0;
    if (cplat_monotonic_time_compare(&deadline, &now, &order) != CPLAT_OK || order <= 0 ||
        cplat_monotonic_time_difference(&deadline, &now, &remaining) != CPLAT_OK ||
        cplat_timespan_to_milliseconds(&remaining, &milliseconds) != CPLAT_OK || milliseconds <= 0)
    {
        return 0U;
    }
    return static_cast<uint64_t>(milliseconds);
}

/* 期限が未設定の場合は 0 を返します。 */
static uint64_t RemainingMs(potr_internal_optional_monotonic_time deadline, cplat_monotonic_time now)
{
    if (!potr_internal_optional_monotonic_time_is_set(&deadline))
    {
        return 0U;
    }
    return RemainingMs(deadline.value, now);
}

// 受信者ごとにグループの経路の和を取り、全受信者の到達を要求することの確認
TEST(receiverReportTest, register_update_and_require_every_receiver)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_packet packet = {};
    uint8_t states[POTR_MAX_PATH] = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    uint64_t now_ms = 1000;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.service.max_peers = 2;
    ctx.service.path_group[0] = 1;
    ctx.service.path_group[1] = 1;
    ctx.service.path_group[2] = 3;
    ctx.n_path = 3;
    ctx.health_timeout = SettingMs(100);
    packet.flags = POTR_FLAG_REPORT;
    packet.payload = states;
    packet.payload_size = POTR_MAX_PATH;
    packet.session_id = 1;
    states[0] = POTR_PING_STATE_NORMAL;
    states[2] = POTR_PING_STATE_NORMAL;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 報告の到着時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    uint8_t groups_before = 0;
    uint8_t groups_after = 0;
    // Pre-Assert
    // Act
    // [手順] - 2 受信者を登録し、片方だけをグループ 1 不達へ更新する。
    int actual_ret_first = potr_internal_receiver_accept(&ctx, &packet, wire);
    groups_before = potr_internal_receiver_groups_locked(&ctx, MonoMs(now_ms));
    packet.session_id = 2;
    states[0] = POTR_PING_STATE_ABNORMAL;
    states[1] = POTR_PING_STATE_NORMAL;
    int actual_ret_second = potr_internal_receiver_accept(&ctx, &packet, wire);
    uint8_t groups_with_distinct_paths = potr_internal_receiver_groups_locked(&ctx, MonoMs(now_ms));
    states[1] = POTR_PING_STATE_ABNORMAL;
    now_ms++;
    int actual_ret_update = potr_internal_receiver_accept(&ctx, &packet, wire);
    groups_after = potr_internal_receiver_groups_locked(&ctx, MonoMs(now_ms));
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_first);  // [確認_正常系] - 1 者目を登録できること。
    EXPECT_EQ(POTR_OK, actual_ret_second); // [確認_正常系] - 別経路で同じグループに届く 2 者目を登録できること。
    EXPECT_EQ(POTR_OK, actual_ret_update); // [確認_正常系] - 既存受信者の報告を更新できること。
    EXPECT_EQ(5U, groups_before);          // [確認_正常系] - グループ 1 と 3 が到達可能であること。
    // [確認_正常系] - 各受信者が異なる経路で届いても同じグループを到達可能とすること。
    EXPECT_EQ(5U, groups_with_distinct_paths);
    EXPECT_EQ(4U, groups_after);       // [確認_正常系] - 1 者だけが不達になったグループを除外すること。
    EXPECT_EQ(1, ctx.report_received); // [確認_正常系] - 報告の受信済み状態を保持すること。
    // Cleanup
    while (ctx.receivers != nullptr)
    {
        auto *receiver = ctx.receivers;
        ctx.receivers = receiver->next;
        std::free(receiver);
    }
}

// 上限では新規を破棄し、離脱した最古エントリを再利用することの確認
TEST(receiverReportTest, limit_expiry_and_oldest_entry_reuse)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_packet packet = {};
    uint8_t states[POTR_MAX_PATH] = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    uint64_t now_ms = 1000;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.service.max_peers = 2;
    ctx.service.path_group[0] = 1;
    ctx.service.path_group[1] = 1;
    ctx.service.path_group[2] = 3;
    ctx.n_path = 3;
    ctx.health_timeout = SettingMs(100);
    packet.flags = POTR_FLAG_REPORT;
    packet.payload = states;
    packet.payload_size = POTR_MAX_PATH;
    packet.session_id = 1;
    states[0] = POTR_PING_STATE_NORMAL;
    states[2] = POTR_PING_STATE_NORMAL;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 報告の到着時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    potr_internal_receiver *first = nullptr;
    potr_internal_receiver *second = nullptr;
    // Pre-Assert
    // Act
    // [手順] - 上限まで登録し、上限超過、先頭登録者の期限切れ、新規登録を順に処理する。
    int actual_ret_first = potr_internal_receiver_accept(&ctx, &packet, wire);
    first = ctx.receivers;
    packet.session_id = 2;
    now_ms += 50;
    int actual_ret_second = potr_internal_receiver_accept(&ctx, &packet, wire);
    second = ctx.receivers;
    packet.session_id = 3;
    int actual_ret_full = potr_internal_receiver_accept(&ctx, &packet, wire);
    now_ms = 1100;
    uint8_t groups_after_expiry = potr_internal_receiver_groups_locked(&ctx, MonoMs(now_ms));
    int actual_ret_reuse = potr_internal_receiver_accept(&ctx, &packet, wire);
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_first);      // [確認_正常系] - 1 者目を受理すること。
    EXPECT_EQ(POTR_OK, actual_ret_second);     // [確認_正常系] - 2 者目を受理すること。
    EXPECT_EQ(POTR_ERR_FULL, actual_ret_full); // [確認_異常系] - 全員が報告中なら上限超過を破棄すること。
    EXPECT_EQ(5U, groups_after_expiry);        // [確認_正常系] - 期限内の受信者だけで判定すること。
    EXPECT_EQ(POTR_OK, actual_ret_reuse);      // [確認_正常系] - 離脱済みの領域を再利用できること。
    ASSERT_NE(nullptr, first);                 // [確認_正常系] - 再利用対象が存在すること。
    EXPECT_EQ(3U, first->session_id);          // [確認_正常系] - 最古の離脱済みエントリを再利用すること。
    EXPECT_EQ(second, ctx.receivers);          // [確認_正常系] - 期限内のエントリを維持すること。
    EXPECT_EQ(first, second->next);            // [確認_正常系] - 管理件数を増やさないこと。
    // Cleanup
    while (ctx.receivers != nullptr)
    {
        auto *receiver = ctx.receivers;
        ctx.receivers = receiver->next;
        std::free(receiver);
    }
}

// 離脱者を到達判定から外し、同じセッションの再送報告を破棄することの確認
TEST(receiverReportTest, departed_receiver_excluded_but_replay_retained)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_packet packet = {};
    uint8_t states[POTR_MAX_PATH] = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    uint64_t now_ms = 1000;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.service.max_peers = 2;
    ctx.service.path_group[0] = 1;
    ctx.service.path_group[1] = 1;
    ctx.service.path_group[2] = 3;
    ctx.n_path = 3;
    ctx.health_timeout = SettingMs(100);
    packet.flags = POTR_FLAG_REPORT;
    packet.payload = states;
    packet.payload_size = POTR_MAX_PATH;
    packet.session_id = 1;
    states[0] = POTR_PING_STATE_NORMAL;
    states[2] = POTR_PING_STATE_NORMAL;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 報告の到着時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    uint16_t encrypted = cplat_hton16(POTR_FLAG_ENCRYPTED | POTR_FLAG_REPORT);
    std::memcpy(wire + POTR_PACKET_FLAGS_OFFSET, &encrypted, sizeof(encrypted));
    packet.tx_counter = 10;
    // Pre-Assert
    // Act
    // [手順] - 一方を更新し、他方の期限切れ後に同じ通番の報告を再受信する。
    int actual_ret_first = potr_internal_receiver_accept(&ctx, &packet, wire);
    packet.session_id = 2;
    states[0] = POTR_PING_STATE_ABNORMAL;
    now_ms += 10;
    int actual_ret_second = potr_internal_receiver_accept(&ctx, &packet, wire);
    packet.session_id = 1;
    states[0] = POTR_PING_STATE_NORMAL;
    packet.tx_counter++;
    now_ms = 1090;
    int actual_ret_refresh = potr_internal_receiver_accept(&ctx, &packet, wire);
    uint8_t groups_with_both = potr_internal_receiver_groups_locked(&ctx, MonoMs(now_ms));
    now_ms = 1110;
    uint8_t groups_without_departed = potr_internal_receiver_groups_locked(&ctx, MonoMs(now_ms));
    packet.session_id = 2;
    packet.tx_counter = 10;
    int actual_ret_replay = potr_internal_receiver_accept(&ctx, &packet, wire);
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_first);            // [確認_正常系] - 最初の認証済み報告を受理すること。
    EXPECT_EQ(POTR_OK, actual_ret_second);           // [確認_正常系] - 別受信者の同じ通番を受理すること。
    EXPECT_EQ(POTR_OK, actual_ret_refresh);          // [確認_正常系] - 1 者目の更新を受理すること。
    EXPECT_EQ(4U, groups_with_both);                 // [確認_正常系] - 報告中の不達者を判定に含めること。
    EXPECT_EQ(5U, groups_without_departed);          // [確認_正常系] - 離脱者を判定から外すこと。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_replay); // [確認_異常系] - 離脱後も保持した通番でリプレイを破棄すること。
    // Cleanup
    while (ctx.receivers != nullptr)
    {
        auto *receiver = ctx.receivers;
        ctx.receivers = receiver->next;
        std::free(receiver);
    }
}

// NACK と REPORT が同一受信者のリプレイ窓を共用することの確認
TEST(receiverReportTest, nack_and_report_share_replay_window)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_packet packet = {};
    uint8_t states[POTR_MAX_PATH] = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    uint64_t now_ms = 1000;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.service.max_peers = 2;
    ctx.service.path_group[0] = 1;
    ctx.service.path_group[1] = 1;
    ctx.service.path_group[2] = 3;
    ctx.n_path = 3;
    ctx.health_timeout = SettingMs(100);
    packet.flags = POTR_FLAG_REPORT;
    packet.payload = states;
    packet.payload_size = POTR_MAX_PATH;
    packet.session_id = 1;
    states[0] = POTR_PING_STATE_NORMAL;
    states[2] = POTR_PING_STATE_NORMAL;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 報告の到着時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    uint16_t encrypted = cplat_hton16(POTR_FLAG_ENCRYPTED);
    std::memcpy(wire + POTR_PACKET_FLAGS_OFFSET, &encrypted, sizeof(encrypted));
    packet.tx_counter = 5;
    // Pre-Assert
    // Act
    // [手順] - REPORT と同じ送出通番の NACK、および次の通番の NACK を検査する。
    int actual_ret_report = potr_internal_receiver_accept(&ctx, &packet, wire);
    packet.flags = POTR_FLAG_NACK;
    packet.payload_size = 0;
    packet.payload = nullptr;
    int actual_ret_duplicate = potr_internal_receiver_accept(&ctx, &packet, wire);
    packet.tx_counter++;
    int actual_ret_nack = potr_internal_receiver_accept(&ctx, &packet, wire);
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_report);              // [確認_正常系] - REPORT を受理すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_duplicate); // [確認_異常系] - 種別が違っても同じ通番を破棄すること。
    EXPECT_EQ(POTR_OK, actual_ret_nack);                // [確認_正常系] - 次の通番の NACK を受理すること。
    ASSERT_NE(nullptr, ctx.receivers);                  // [確認_正常系] - 管理エントリが存在すること。
    EXPECT_EQ(nullptr, ctx.receivers->next);            // [確認_正常系] - 種別ごとに別エントリを作らないこと。
    // Cleanup
    while (ctx.receivers != nullptr)
    {
        auto *receiver = ctx.receivers;
        ctx.receivers = receiver->next;
        std::free(receiver);
    }
}

// 形式不正の報告ではエントリを作らないことの確認
TEST(receiverReportTest, malformed_report_does_not_register)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_packet packet = {};
    uint8_t states[POTR_MAX_PATH] = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    uint64_t now_ms = 1000;
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.service.max_peers = 2;
    ctx.service.path_group[0] = 1;
    ctx.service.path_group[1] = 1;
    ctx.service.path_group[2] = 3;
    ctx.n_path = 3;
    ctx.health_timeout = SettingMs(100);
    packet.flags = POTR_FLAG_REPORT;
    packet.payload = states;
    packet.payload_size = POTR_MAX_PATH;
    packet.session_id = 1;
    states[0] = POTR_PING_STATE_NORMAL;
    states[2] = POTR_PING_STATE_NORMAL;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 報告の到着時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    // Pre-Assert
    // Act
    // [手順] - ペイロード長、経路状態、送出上限がない (seq_num が 0) のに ack_num が 0 でない報告を順に検査する。
    packet.payload_size--;
    int actual_ret_short_payload = potr_internal_receiver_accept(&ctx, &packet, wire);
    packet.payload_size = POTR_MAX_PATH;
    states[0] = 255;
    int actual_ret_state = potr_internal_receiver_accept(&ctx, &packet, wire);
    states[0] = POTR_PING_STATE_NORMAL;
    packet.seq_num = 0;
    packet.ack_num = 1;
    int actual_ret_ack_without_limit = potr_internal_receiver_accept(&ctx, &packet, wire);
    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_short_payload); // [確認_異常系] - 長さ不正を破棄すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_state);         // [確認_異常系] - 未定義の経路状態を破棄すること。
    // [確認_異常系] - seq_num が 0 (送出上限なし) で ack_num が 0 でない報告を破棄すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_ack_without_limit);
    EXPECT_EQ(nullptr, ctx.receivers); // [確認_異常系] - 不正報告を登録しないこと。
    // Cleanup
    while (ctx.receivers != nullptr)
    {
        auto *receiver = ctx.receivers;
        ctx.receivers = receiver->next;
        std::free(receiver);
    }
}

namespace
{
// 受信者の一覧へ、指定した状態の受信者を 1 件追加する。次の番号まで受け取り、処理も終えた状態にする。
potr_internal_receiver *AddReceiver(potr_context *ctx, int active, uint64_t now_ms, uint64_t expire_ms)
{
    auto *receiver = static_cast<potr_internal_receiver *>(std::calloc(1, sizeof(potr_internal_receiver)));
    receiver->active = active;
    receiver->last_report_at = active ? MonoMs(now_ms) : MonoMs(0);
    potr_internal_optional_monotonic_time_set(&receiver->flow_request_expires_at, MonoMs(expire_ms));
    receiver->delivery.is_notified = 1;
    receiver->delivery.confirmed_seq = ctx->send_window.next_seq;
    receiver->next = ctx->receivers;
    ctx->receivers = receiver;
    return receiver;
}

// すべての受信者を、next_seq の手前まで受け取り、処理も終えた状態にする。
void FinishReceiving(potr_context *ctx, uint32_t next_seq)
{
    for (potr_internal_receiver *receiver = ctx->receivers; receiver != nullptr; receiver = receiver->next)
    {
        receiver->delivery.is_notified = 1;
        receiver->delivery.confirmed_seq = next_seq;
    }
}

// 次に割り当てる通番の DATA の送出を止めるかを判定する。範囲までの残りを使わないテストで呼ぶ。
int JudgeSuppressed(potr_context *ctx, cplat_monotonic_time now, uint32_t next_seq, size_t *tracked,
                    potr_internal_optional_monotonic_time *until)
{
    uint32_t allowance = 0U;

    return potr_internal_receiver_flow_suppressed(ctx, now, next_seq, tracked, until, &allowance);
}

// 受信者に送出上限を保持させる。
void HoldSendLimit(potr_internal_receiver *receiver, uint32_t send_limit, uint64_t received_ms)
{
    receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | (uint64_t)send_limit;
    receiver->flow_limit_received_at = MonoMs(received_ms);
}

// 受信者の一覧を解放する。
void FreeReceivers(potr_context *ctx)
{
    while (ctx->receivers != nullptr)
    {
        auto *receiver = ctx->receivers;
        ctx->receivers = receiver->next;
        std::free(receiver);
    }
}
} // namespace

// 抑制の要求で期限を記録し、解除で要求なしへ戻すことの確認
TEST(receiverReportTest, flow_control_suppress_records_expiry_and_resume_clears)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_packet packet = {};
    uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {(uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS, 0U, 0U, 0x01U, 0x00U,
                                                       (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY};
    uint8_t &state = payload[0]; // 先頭 1 バイトが状態、続く 4 バイトが送出上限 (256)、最後の 1 バイトが理由
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    uint64_t now_ms = 1000;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.flow_control_config.request_lifetime = SpanMs(300);
    packet.flags = POTR_FLAG_FLOW_CONTROL;
    packet.payload = payload;
    packet.payload_size = POTR_FLOW_CONTROL_PAYLOAD_SIZE;
    packet.session_id = 1;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 要求の到着時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    potr_internal_optional_monotonic_time expire_after_suppress = potr_internal_optional_monotonic_time_none();
    // Pre-Assert
    // Act
    // [手順] - 受信報告を受けていない受信者から、抑制の要求を受理する。
    int actual_ret_suppress = potr_internal_receiver_accept(&ctx, &packet, wire);
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_suppress); // [確認_正常系] - 抑制の要求を受理すること。
    ASSERT_NE(nullptr, ctx.receivers);       // [確認_正常系] - 受信報告を受けていない受信者の記録が作られること。
    // [確認_正常系] - 期限が現在時刻に有効期限を加えた値になること。
    EXPECT_TRUE(SameTime(MonoMs(1300U), ctx.receivers->flow_request_expires_at));
    EXPECT_EQ(0, ctx.receivers->active); // [確認_正常系] - 要求だけでは活動中にならないこと。
    // [確認_正常系] - 抑制の要求に載った送出上限 256 を保持すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 256U, ctx.receivers->flow_send_limit);
    // [確認_正常系] - 受理した時刻を記録すること。
    EXPECT_TRUE(SameTime(MonoMs(1000U), ctx.receivers->flow_limit_received_at));
    // Arrange_2
    expire_after_suppress = ctx.receivers->flow_request_expires_at;
    state = POTR_FLOW_CONTROL_STATE_RESUME;
    payload[3] = 0x02U;                       // [状態] - 解除に載せる送出上限を 512 にする。
    payload[POTR_FLOW_CTRL_OFF_REASONS] = 0U; // [状態] - 解除の理由を 0 にする。
    now_ms = 1100;
    // Act_2
    // [手順] - 同じ受信者から、解除を受理する。
    int actual_ret_resume = potr_internal_receiver_accept(&ctx, &packet, wire);
    // Assert_2
    EXPECT_TRUE(SameTime(MonoMs(1300U), expire_after_suppress)); // [確認_正常系] - 解除の前の期限が記録されていること。
    EXPECT_EQ(POTR_OK, actual_ret_resume);                       // [確認_正常系] - 解除を受理すること。
    // [確認_正常系] - 期限が未設定 (要求なし) へ戻ること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&ctx.receivers->flow_request_expires_at));
    // [確認_正常系] - 解除でも、送出上限を 512 へ上書きすること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 512U, ctx.receivers->flow_send_limit);
    // [確認_正常系] - 受理した時刻を更新すること。
    EXPECT_TRUE(SameTime(MonoMs(1100U), ctx.receivers->flow_limit_received_at));
    EXPECT_EQ(nullptr, ctx.receivers->next); // [確認_正常系] - 同じ受信者の記録を更新し、増やさないこと。
    // Cleanup
    FreeReceivers(&ctx);
}

// 形式不正のフロー制御パケットを破棄することの確認
TEST(receiverReportTest, malformed_flow_control_is_rejected)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_packet packet = {};
    uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {(uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS, 0U, 0U, 0x01U, 0x00U,
                                                       (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY};
    uint8_t &state = payload[0]; // 先頭 1 バイトが状態、続く 4 バイトが送出上限 (256)、最後の 1 バイトが理由
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    uint64_t now_ms = 1000;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.flow_control_config.request_lifetime = SpanMs(300);
    packet.flags = POTR_FLAG_FLOW_CONTROL;
    packet.payload = payload;
    packet.payload_size = POTR_FLOW_CONTROL_PAYLOAD_SIZE;
    packet.session_id = 1;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 要求の到着時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    // Pre-Assert
    // Act
    // [手順] - ペイロード長 (短い、長い)、状態 0、未定義の状態、ペイロードの不正を順に検査する。
    packet.payload_size = 1;
    int actual_ret_short_payload = potr_internal_receiver_accept(&ctx, &packet, wire);
    packet.payload_size = 7;
    int actual_ret_long_payload = potr_internal_receiver_accept(&ctx, &packet, wire);
    packet.payload_size = POTR_FLOW_CONTROL_PAYLOAD_SIZE;
    state = 0;
    int actual_ret_state_zero = potr_internal_receiver_accept(&ctx, &packet, wire);
    state = 3;
    int actual_ret_state_undefined = potr_internal_receiver_accept(&ctx, &packet, wire);
    state = POTR_FLOW_CONTROL_STATE_SUPPRESS;
    packet.payload = nullptr;
    int actual_ret_null_payload = potr_internal_receiver_accept(&ctx, &packet, wire);
    // Assert
    // [確認_異常系] - ペイロード長が 1 (6 未満) のパケットを破棄すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_short_payload);
    // [確認_異常系] - ペイロード長が 7 (6 超) のパケットを破棄すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_long_payload);
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_state_zero); // [確認_異常系] - 状態 0 を破棄すること。
    // [確認_異常系] - 定義していない状態 3 を破棄すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_state_undefined);
    // [確認_異常系] - ペイロードが NULL のパケットを破棄すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_null_payload);
    EXPECT_EQ(nullptr, ctx.receivers); // [確認_異常系] - 不正なパケットで受信者を登録しないこと。
    // Cleanup
    FreeReceivers(&ctx);
}

// unicast は有効な要求が 1 つあれば抑制し、期限切れでは抑制しないことの確認
TEST(receiverReportTest, flow_suppressed_unicast_valid_and_expired)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    size_t requesting = 99;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    potr_internal_receiver *receiver = AddReceiver(&ctx, 1, now_ms, 1300);
    receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_UNLIMITED;
    size_t requesting_expired = 99;
    potr_internal_optional_monotonic_time until_expired = potr_internal_optional_monotonic_time_none();
    // Pre-Assert
    // Act
    // [手順] - 期限が現在時刻より後の要求が 1 つある状態で判定する。
    int actual_valid = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting, &until_ms);
    // Assert
    EXPECT_EQ(1, actual_valid); // [確認_正常系] - 有効な要求が 1 つあれば抑制すること。
    EXPECT_EQ(1U, requesting);  // [確認_正常系] - 要求中の受信者数が 1 であること。
    EXPECT_EQ(1300U, until_ms); // [確認_正常系] - 最も早い期限が要求の期限であること。
    // Arrange_2
    potr_internal_optional_monotonic_time_set(&receiver->flow_request_expires_at, MonoMs(now_ms));
    // Act_2
    // [手順] - 要求の期限が現在時刻と等しい状態で判定する。
    int actual_expired = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting_expired, &until_expired);
    // Assert_2
    EXPECT_EQ(0, actual_expired);      // [確認_正常系] - 期限切れの要求では抑制しないこと。
    EXPECT_EQ(0U, requesting_expired); // [確認_正常系] - 要求中の受信者数が 0 であること。
    // [確認_正常系] - 期限が未設定であること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&until_expired));
    // Cleanup
    FreeReceivers(&ctx);
}

// multicast で 1 台でも要求中であれば抑制することの確認
TEST(receiverReportTest, flow_suppressed_multicast_count_threshold)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    size_t requesting_one = 99;
    potr_internal_optional_monotonic_time until_one = potr_internal_optional_monotonic_time_none();
    size_t requesting_two = 99;
    potr_internal_optional_monotonic_time until_two = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    potr_internal_receiver *receivers[10] = {};
    for (int i = 0; i < 10; i++)
    {
        receivers[i] = AddReceiver(&ctx, 1, now_ms, 0);
    }
    potr_internal_optional_monotonic_time_set(&receivers[0]->flow_request_expires_at, MonoMs(1300));
    // Pre-Assert
    // Act
    // [手順] - 活動中 10 台のうち 1 台、続いて 2 台が要求中の状態で判定する。
    int actual_one = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting_one, &until_one);
    potr_internal_optional_monotonic_time_set(&receivers[1]->flow_request_expires_at, MonoMs(1300));
    int actual_two = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting_two, &until_two);
    // Assert
    EXPECT_EQ(1, actual_one);      // [確認_正常系] - 要求中 1 台で抑制すること。
    EXPECT_EQ(1U, requesting_one); // [確認_正常系] - 要求中の受信者数が 1 であること。
    EXPECT_EQ(1, actual_two);      // [確認_正常系] - 要求中 2 台でも抑制すること。
    EXPECT_EQ(2U, requesting_two); // [確認_正常系] - 要求中の受信者数が 2 であること。
    // Cleanup
    FreeReceivers(&ctx);
}

// multicast で活動中 1 台でも 3 台のうち 1 台でも、要求中があれば抑制することの確認
TEST(receiverReportTest, flow_suppressed_multicast_active_below_count)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    size_t requesting = 99;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    size_t requesting_partial = 99;
    potr_internal_optional_monotonic_time until_partial = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    potr_internal_receiver *receiver = AddReceiver(&ctx, 1, now_ms, 1300);
    // Pre-Assert
    // Act
    // [手順] - 活動中 1 台の受信者が要求中の状態で判定する。
    int actual_all = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting, &until_ms);
    // Assert
    EXPECT_EQ(1, actual_all);   // [確認_正常系] - 要求中 1 台で抑制すること。
    EXPECT_EQ(1U, requesting);  // [確認_正常系] - 要求中の受信者数が 1 であること。
    EXPECT_EQ(1300U, until_ms); // [確認_正常系] - 最も早い期限が要求の期限であること。
    // Arrange_2
    potr_internal_optional_monotonic_time_clear(&receiver->flow_request_expires_at);
    AddReceiver(&ctx, 1, now_ms, 0);
    AddReceiver(&ctx, 1, now_ms, 0);
    potr_internal_optional_monotonic_time_set(&ctx.receivers->flow_request_expires_at, MonoMs(1300));
    // Act_2
    // [手順] - 活動中 3 台のうち 1 台だけが要求中の状態で判定する。
    int actual_partial = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting_partial, &until_partial);
    // Assert_2
    EXPECT_EQ(1, actual_partial);      // [確認_正常系] - 活動中 3 台のうち 1 台の要求でも抑制すること。
    EXPECT_EQ(1U, requesting_partial); // [確認_正常系] - 要求中の受信者数が 1 であること。
    // Cleanup
    FreeReceivers(&ctx);
}

// multicast で活動中 3 台のうち 2 台または 3 台が要求中の場合に抑制することの確認
TEST(receiverReportTest, flow_suppressed_multicast_count_exceeds_active)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    size_t requesting_two = 99;
    potr_internal_optional_monotonic_time until_two = potr_internal_optional_monotonic_time_none();
    size_t requesting_three = 99;
    potr_internal_optional_monotonic_time until_three = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    potr_internal_receiver *receivers[3] = {};
    for (int i = 0; i < 3; i++)
    {
        receivers[i] = AddReceiver(&ctx, 1, now_ms, 0);
    }
    potr_internal_optional_monotonic_time_set(&receivers[0]->flow_request_expires_at, MonoMs(1300));
    potr_internal_optional_monotonic_time_set(&receivers[1]->flow_request_expires_at, MonoMs(1300));
    // Pre-Assert
    // Act
    // [手順] - 活動中 3 台のうち 2 台、続いて 3 台が要求中の状態で判定する。
    int actual_two = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting_two, &until_two);
    potr_internal_optional_monotonic_time_set(&receivers[2]->flow_request_expires_at, MonoMs(1300));
    int actual_three = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting_three, &until_three);
    // Assert
    EXPECT_EQ(1, actual_two);        // [確認_正常系] - 要求中 2 台で抑制すること。
    EXPECT_EQ(2U, requesting_two);   // [確認_正常系] - 要求中の受信者数が 2 であること。
    EXPECT_EQ(1, actual_three);      // [確認_正常系] - 活動中の全員 (3 台) の要求で抑制すること。
    EXPECT_EQ(3U, requesting_three); // [確認_正常系] - 要求中の受信者数が 3 であること。
    // Cleanup
    FreeReceivers(&ctx);
}

// multicast で活動中 10 台のうち 4 台または 5 台が要求中の場合に抑制することの確認
TEST(receiverReportTest, flow_suppressed_multicast_percent_threshold)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    size_t requesting_four = 99;
    potr_internal_optional_monotonic_time until_four = potr_internal_optional_monotonic_time_none();
    size_t requesting_five = 99;
    potr_internal_optional_monotonic_time until_five = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    potr_internal_receiver *receivers[10] = {};
    for (int i = 0; i < 10; i++)
    {
        receivers[i] = AddReceiver(&ctx, 1, now_ms, 0);
    }
    for (int i = 0; i < 4; i++)
    {
        potr_internal_optional_monotonic_time_set(&receivers[i]->flow_request_expires_at, MonoMs(1300));
    }
    // Pre-Assert
    // Act
    // [手順] - 活動中 10 台のうち 4 台、続いて 5 台が要求中の状態で判定する。
    int actual_four = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting_four, &until_four);
    potr_internal_optional_monotonic_time_set(&receivers[4]->flow_request_expires_at, MonoMs(1300));
    int actual_five = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting_five, &until_five);
    // Assert
    EXPECT_EQ(1, actual_four);      // [確認_正常系] - 要求中 4 台で抑制すること。
    EXPECT_EQ(4U, requesting_four); // [確認_正常系] - 要求中の受信者数が 4 であること。
    EXPECT_EQ(1, actual_five);      // [確認_正常系] - 要求中 5 台でも抑制すること。
    EXPECT_EQ(5U, requesting_five); // [確認_正常系] - 要求中の受信者数が 5 であること。
    // Cleanup
    FreeReceivers(&ctx);
}

// broadcast でも要求中の受信者がいれば抑制し、要求中の数を返すことの確認
TEST(receiverReportTest, flow_suppressed_broadcast_without_condition)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    size_t requesting = 99;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_BROADCAST;
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    AddReceiver(&ctx, 1, now_ms, 1300);
    AddReceiver(&ctx, 1, now_ms, 1400);
    // Pre-Assert
    // Act
    // [手順] - broadcast で、要求中の受信者が 2 台いる状態を判定する。
    int actual_ret = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting, &until_ms);
    // Assert
    EXPECT_EQ(1, actual_ret);  // [確認_正常系] - 要求中の受信者がいれば抑制すること。
    EXPECT_EQ(2U, requesting); // [確認_正常系] - 要求中の受信者数を返すこと。
    // Cleanup
    FreeReceivers(&ctx);
}

// 受信報告を受けていない受信者でも、有効な要求があれば抑制することの確認
TEST(receiverReportTest, flow_suppressed_counts_requesting_inactive_receivers)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    size_t requesting = 99;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    AddReceiver(&ctx, 0, now_ms, 1300);
    AddReceiver(&ctx, 0, now_ms, 1300);
    // Pre-Assert
    // Act
    // [手順] - 受信報告を受けていない 2 台が有効な要求を送ってきている状態を判定する。
    int actual_ret = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting, &until_ms);
    // Assert
    EXPECT_EQ(1, actual_ret);  // [確認_正常系] - 要求中の受信者がいれば抑制すること。
    EXPECT_EQ(2U, requesting); // [確認_正常系] - 要求中の受信者数が 2 であること。
    // Cleanup
    FreeReceivers(&ctx);
}

// until_ms が有効な要求のうち最も早い期限であることの確認
TEST(receiverReportTest, flow_suppressed_until_is_earliest_expiry)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    size_t requesting = 99;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    AddReceiver(&ctx, 1, now_ms, 1500);
    AddReceiver(&ctx, 1, now_ms, 1200);
    // Pre-Assert
    // Act
    // [手順] - 期限が 1500 と 1200 の 2 台が要求中の状態を判定する。
    int actual_ret = JudgeSuppressed(&ctx, MonoMs(now_ms), 0U, &requesting, &until_ms);
    // Assert
    EXPECT_EQ(1, actual_ret);   // [確認_正常系] - 有効な要求があるため抑制すること。
    EXPECT_EQ(2U, requesting);  // [確認_正常系] - 要求中の受信者数が 2 であること。
    EXPECT_EQ(1200U, until_ms); // [確認_正常系] - 早い方の期限 1200 を返すこと。
    // Cleanup
    FreeReceivers(&ctx);
}

// 引数が NULL の場合は 0 を返すことの確認
TEST(receiverReportTest, flow_suppressed_null_arguments_return_zero)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    size_t requesting = 99;
    uint32_t allowance = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    AddReceiver(&ctx, 1, now_ms, 1300);
    // Pre-Assert
    // Act
    // [手順] - ctx、tracked (要求または送出上限を保持している受信者数の格納先)、until_ms、allowance を順に NULL にして判定する。
    int actual_ctx =
        potr_internal_receiver_flow_suppressed(nullptr, MonoMs(now_ms), 0U, &requesting, &until_ms, &allowance);
    int actual_requesting =
        potr_internal_receiver_flow_suppressed(&ctx, MonoMs(now_ms), 0U, nullptr, &until_ms, &allowance);
    int actual_until =
        potr_internal_receiver_flow_suppressed(&ctx, MonoMs(now_ms), 0U, &requesting, nullptr, &allowance);
    int actual_allowance =
        potr_internal_receiver_flow_suppressed(&ctx, MonoMs(now_ms), 0U, &requesting, &until_ms, nullptr);
    // Assert
    EXPECT_EQ(0, actual_ctx);        // [確認_異常系] - ctx が NULL なら 0 を返すこと。
    EXPECT_EQ(0, actual_requesting); // [確認_異常系] - tracked が NULL なら 0 を返すこと。
    EXPECT_EQ(0, actual_until);      // [確認_異常系] - until_ms が NULL なら 0 を返すこと。
    EXPECT_EQ(0, actual_allowance);  // [確認_異常系] - allowance が NULL なら 0 を返すこと。
    // Cleanup
    FreeReceivers(&ctx);
}

// unicast で、送出上限に達していない間は抑制せず、達したら抑制し、止まった時点を記録することの確認
TEST(receiverReportTest, flow_suppressed_unicast_send_limit_reached)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    size_t tracked_below = 99;
    potr_internal_optional_monotonic_time until_below = potr_internal_optional_monotonic_time_none();
    size_t tracked_reached = 99;
    potr_internal_optional_monotonic_time until_reached = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.health_timeout = DisabledTime();
    ctx.flow_control_config.request_lifetime = SpanMs(300);
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    potr_internal_receiver *receiver = AddReceiver(&ctx, 1, now_ms, 0);
    HoldSendLimit(receiver, 100U, 900U); // [状態] - 要求なしで、送出上限 100 (時刻 900 に受理) を保持する。
    // Pre-Assert
    // Act
    // [手順] - 次の通番が 99 (送出上限の 1 つ手前) の状態で判定する。
    int actual_below = JudgeSuppressed(&ctx, MonoMs(now_ms), 99U, &tracked_below, &until_below);
    // [手順] - 次の通番が 100 (送出上限ちょうど) の状態で判定する。
    int actual_reached = JudgeSuppressed(&ctx, MonoMs(now_ms), 100U, &tracked_reached, &until_reached);
    // Assert
    EXPECT_EQ(0, actual_below);   // [確認_正常系] - 送出上限の手前では抑制しないこと。
    EXPECT_EQ(1U, tracked_below); // [確認_正常系] - 送出上限を保持している受信者を 1 として返すこと。
    // [確認_正常系] - 「止める状態」の受信者がないため未設定であること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&until_below));
    EXPECT_EQ(1, actual_reached);    // [確認_正常系] - 送出上限に達したら抑制すること。
    EXPECT_EQ(1U, tracked_reached);  // [確認_正常系] - 送出上限を保持している受信者を 1 として返すこと。
    EXPECT_EQ(1300U, until_reached); // [確認_正常系] - 止まった時点 1000 に有効期限 300 を加えた時刻を返すこと。
    // [確認_正常系] - 止まった時点を記録すること。
    EXPECT_TRUE(SameTime(MonoMs(1000U), receiver->flow_limit_stalled_at));
    // Cleanup
    FreeReceivers(&ctx);
}

// 送出上限で止まった時点から有効期限が経過すると送出上限を破棄し、その前に届いたパケットで期限が延びることの確認
TEST(receiverReportTest, flow_suppressed_send_limit_expires_after_lifetime)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    size_t tracked = 99;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.health_timeout = DisabledTime();
    ctx.flow_control_config.request_lifetime = SpanMs(300);
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    potr_internal_receiver *receiver = AddReceiver(&ctx, 1, 1000U, 0);
    HoldSendLimit(receiver, 100U, 900U); // [状態] - 送出上限 100 (時刻 900 に受理) を保持する。
    int actual_stall = JudgeSuppressed(&ctx, MonoMs(1000U), 100U, &tracked, &until_ms);
    // [状態] - 時刻 1000 に送出上限で止まる。
    // [状態確認] - 判定の戻り値が 1 (抑制) であること。
    ASSERT_EQ(1, actual_stall);
    // Pre-Assert
    // Act
    int actual_before = JudgeSuppressed(&ctx, MonoMs(1299U), 100U, &tracked, &until_ms);
    // [手順] - 止まった時点から 299 [ms] 後に判定する。
    receiver->flow_limit_received_at = MonoMs(1200);
    int actual_extended = JudgeSuppressed(&ctx, MonoMs(1300U), 100U, &tracked, &until_ms);
    potr_internal_optional_monotonic_time until_extended = until_ms;
    // [手順] - 時刻 1200 に同じ送出上限のフロー制御パケットを受理した後、時刻 1300 に判定する。
    int actual_expired = JudgeSuppressed(&ctx, MonoMs(1500U), 100U, &tracked, &until_ms);
    // [手順] - 受理した時刻 1200 から有効期限 300 [ms] が経過した時刻 1500 に判定する。
    size_t tracked_expired = tracked;
    // Assert
    EXPECT_EQ(1, actual_before);      // [確認_正常系] - 有効期限の経過前は抑制を続けること。
    EXPECT_EQ(1, actual_extended);    // [確認_正常系] - 止まった後に受理したパケットで抑制を続けること。
    EXPECT_EQ(1500U, until_extended); // [確認_正常系] - 破棄の時刻が受理した時刻 1200 + 300 になること。
    EXPECT_EQ(0, actual_expired);     // [確認_正常系] - 有効期限の経過後は抑制しないこと。
    // [確認_正常系] - 有効期限経過後に「相手なし」へ遷移すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, receiver->flow_send_limit);
    EXPECT_EQ(0U, tracked_expired); // [確認_正常系] - 破棄の後は、保持している受信者を数えないこと。
    // Cleanup
    FreeReceivers(&ctx);
}

// 送出上限の比較が、通番の循環をまたいでも正しいことの確認
TEST(receiverReportTest, flow_suppressed_send_limit_wraps_sequence)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    size_t tracked = 99;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    uint32_t next_seqs[4] = {0xFFFFFFFEU, 0xFFFFFFFFU, 4U, 5U};
    int expected[4] = {0, 0, 0, 1};
    int actual[4] = {};
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.health_timeout = DisabledTime();
    ctx.flow_control_config.request_lifetime = SpanMs(300);
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    potr_internal_receiver *receiver = AddReceiver(&ctx, 1, now_ms, 0);
    HoldSendLimit(receiver, 5U, now_ms); // [状態] - 循環した後の通番 5 を送出上限として保持する (ループ 4 回)。
    // Pre-Assert
    // Act
    // [手順] - 次の通番を 0xFFFFFFFE、0xFFFFFFFF、4、5 として判定する。
    for (size_t i = 0; i < 4; i++)
    {
        potr_internal_optional_monotonic_time_clear(&receiver->flow_limit_stalled_at);
        actual[i] = JudgeSuppressed(&ctx, MonoMs(now_ms), next_seqs[i], &tracked, &until_ms);
    }
    // Assert
    for (size_t i = 0; i < 4; i++)
    {
        // [確認_正常系] - 循環の前と送出上限の手前では抑制せず、送出上限ちょうどで抑制すること。(確認 4 回)
        EXPECT_EQ(expected[i], actual[i]);
    }
    // Cleanup
    FreeReceivers(&ctx);
}

// multicast の判定で、送出上限に達した受信者を「止める状態」として扱い、最も早い期限を返すことの確認
TEST(receiverReportTest, flow_suppressed_multicast_counts_send_limit_reached)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    size_t tracked_one = 99;
    potr_internal_optional_monotonic_time until_one = potr_internal_optional_monotonic_time_none();
    size_t tracked_two = 99;
    potr_internal_optional_monotonic_time until_two = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.health_timeout = DisabledTime();
    ctx.flow_control_config.request_lifetime = SpanMs(300);
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    // [状態] - 活動中 3 台のうち 1 台が要求中、1 台が送出上限 50 を保持する。
    AddReceiver(&ctx, 1, now_ms, 1500);                                // 要求中の受信者
    potr_internal_receiver *limited = AddReceiver(&ctx, 1, now_ms, 0); // 送出上限を保持する受信者
    AddReceiver(&ctx, 1, now_ms, 0);                                   // 要求も送出上限もない受信者
    HoldSendLimit(limited, 50U, now_ms);
    // Pre-Assert
    // Act
    // [手順] - 次の通番 49 (送出上限の手前) で判定する。
    int actual_one = JudgeSuppressed(&ctx, MonoMs(now_ms), 49U, &tracked_one, &until_one);
    // [手順] - 次の通番 50 (送出上限ちょうど) で判定する。
    int actual_two = JudgeSuppressed(&ctx, MonoMs(now_ms), 50U, &tracked_two, &until_two);
    // Assert
    EXPECT_EQ(1, actual_one);    // [確認_正常系] - 要求中の 1 台がいるため抑制すること。
    EXPECT_EQ(2U, tracked_one);  // [確認_正常系] - 要求中と送出上限の保持の 2 台を返すこと。
    EXPECT_EQ(1500U, until_one); // [確認_正常系] - 送出上限の手前では要求の期限 1500 を返すこと。
    EXPECT_EQ(1, actual_two);    // [確認_正常系] - 送出上限に達した受信者を含めて抑制すること。
    EXPECT_EQ(1300U, until_two); // [確認_正常系] - 送出上限の破棄の時刻 1300 が、要求の期限 1500 より早いため返すこと。
    // Cleanup
    FreeReceivers(&ctx);
}

namespace
{
// multicast の送信者の構成にする。
void SetupSharedSender(potr_context *ctx)
{
    ctx->service.type = POTR_TYPE_MULTICAST;
    ctx->role = POTR_ROLE_SENDER;
    ctx->global.max_payload = 1400U;
    ctx->global.window_size = 256U;
    ctx->health_timeout = SettingMs(1000U);
    ctx->flow_control_config.request_lifetime = SpanMs(300U);
}

// 受信報告を 1 件受理させる。seq_num が 0 でない場合は許可数の上限、ack_num を送出上限として載せる。
int AcceptReport(potr_context *ctx, uint32_t session_id, uint32_t seq_num, uint32_t ack_num)
{
    uint8_t states[POTR_MAX_PATH] = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    potr_packet packet = {};

    packet.flags = POTR_FLAG_REPORT;
    packet.payload = states;
    packet.payload_size = POTR_MAX_PATH;
    packet.session_id = session_id;
    packet.seq_num = seq_num;
    packet.ack_num = ack_num;
    return potr_internal_receiver_accept(ctx, &packet, wire);
}

// フロー制御パケット (状態、送出上限、理由) を 1 件受理させる。
int AcceptFlowControlWithReasons(potr_context *ctx, uint32_t session_id, uint8_t state, uint32_t send_limit,
                                 uint8_t reasons)
{
    uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {state,
                                                       (uint8_t)(send_limit >> 24),
                                                       (uint8_t)(send_limit >> 16),
                                                       (uint8_t)(send_limit >> 8),
                                                       (uint8_t)send_limit,
                                                       reasons};
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    potr_packet packet = {};

    packet.flags = POTR_FLAG_FLOW_CONTROL;
    packet.payload = payload;
    packet.payload_size = POTR_FLOW_CONTROL_PAYLOAD_SIZE;

    // 「上限なし」は理由の欄を持たない。
    if (state == (uint8_t)POTR_FLOW_CONTROL_STATE_UNLIMITED)
    {
        packet.payload_size = POTR_FLOW_CONTROL_UNLIMITED_PAYLOAD_SIZE;
    }

    packet.session_id = session_id;
    return potr_internal_receiver_accept(ctx, &packet, wire);
}

// 抑制の理由が容量だけの受信者の、フロー制御パケット (状態と送出上限) を 1 件受理させる。
int AcceptFlowControl(potr_context *ctx, uint32_t session_id, uint8_t state, uint32_t send_limit)
{
    uint8_t reasons = 0U;

    if (state == (uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS)
    {
        reasons = (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY;
    }

    return AcceptFlowControlWithReasons(ctx, session_id, state, send_limit, reasons);
}

// セッション識別子が一致する受信者を返す。
potr_internal_receiver *FindReceiver(potr_context *ctx, uint32_t session_id)
{
    for (potr_internal_receiver *receiver = ctx->receivers; receiver != nullptr; receiver = receiver->next)
    {
        if (receiver->session_id == session_id)
        {
            return receiver;
        }
    }
    return nullptr;
}
} // namespace

// 片方向 UDP の送信者が、問い合わせと、TCP でだけ使う「上限なし」を破棄し、保持している送出上限と要求を変えないことの確認
// potr-req: id=POTR-TRACE-FUNC-059; uuid=2a1265db-304f-4a76-8d37-10b32e4b73bd
TEST(receiverReportTest, flow_control_query_and_unlimited_are_rejected)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000;
    uint8_t query_payload[POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE] = {(uint8_t)POTR_FLOW_CONTROL_STATE_QUERY};
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE] = {};
    potr_packet query = {};
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.role = POTR_ROLE_SENDER;
    ctx.flow_control_config.request_lifetime = SpanMs(1000U);
    query.flags = POTR_FLAG_FLOW_CONTROL;
    query.session_id = 1U;
    query.ack_num = 256U;
    query.payload = query_payload;
    query.payload_size = POTR_FLOW_CONTROL_QUERY_PAYLOAD_SIZE;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 受理の時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    // [状態確認] - AcceptFlowControl() の戻り値が POTR_OK であること。
    // [状態] - 受信者 1 の抑制の要求と送出上限 50 を登録する。
    ASSERT_EQ(POTR_OK, AcceptFlowControl(&ctx, 1U, (uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS, 50U));
    // Pre-Assert
    // Act
    // [手順] - 問い合わせパケットを potr_internal_receiver_accept() に渡す。
    int query_ret = potr_internal_receiver_accept(&ctx, &query, wire);
    // [手順] - 状態「上限なし」(送出上限 0) を potr_internal_receiver_accept() に渡す。
    int unlimited_ret = AcceptFlowControl(&ctx, 1U, (uint8_t)POTR_FLOW_CONTROL_STATE_UNLIMITED, 0U);
    // Assert
    // [確認_異常系] - 送信者宛の問い合わせを POTR_ERR_PROTOCOL で破棄すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, query_ret);
    // [確認_異常系] - 状態「上限なし」を POTR_ERR_PROTOCOL で破棄すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, unlimited_ret);
    ASSERT_NE(nullptr, ctx.receivers); // [確認_正常系] - 受信者 1 の記録があること。
    // [確認_正常系] - 送出上限が 50 のまま変わらないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 50U, ctx.receivers->flow_send_limit);
    // [確認_正常系] - 抑制の要求の期限が 2000 のまま変わらないこと。
    EXPECT_TRUE(SameTime(MonoMs(2000U), ctx.receivers->flow_request_expires_at));
    // [確認_正常系] - 要求の理由の組が変わらないこと。
    EXPECT_EQ((uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY, ctx.receivers->flow_request_reasons);
    // Cleanup
    FreeReceivers(&ctx);
}

// 片方向 unicast で、上限ありの状態で受信報告の受理中は破棄せず、無応答で相手なしへ遷移し、再到着で未通知へ戻して問い合わせを送出することの確認
TEST(receiverReportTest, unicast_last_packet_keeps_limit_and_no_peer_recovers_with_query)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000U;
    uint8_t report_payload[POTR_MAX_PATH] = {};
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE] = {};
    potr_packet report_with_limit = {};
    potr_packet report = {};
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.global.window_size = 256U;
    ctx.role = POTR_ROLE_SENDER;
    ctx.flow_control_config.request_lifetime = SpanMs(500U);
    ctx.send_window.next_seq = 10U;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 10U, CPLAT_MEMORY_ORDER_RELAXED);
    report_with_limit.flags = POTR_FLAG_REPORT;
    report_with_limit.session_id = 1U;
    report_with_limit.seq_num = 1U;
    report_with_limit.ack_num = 14U;
    report_with_limit.payload = report_payload;
    report_with_limit.payload_size = POTR_MAX_PATH;
    report.flags = POTR_FLAG_REPORT;
    report.session_id = 1U;
    report.payload = report_payload;
    report.payload_size = POTR_MAX_PATH;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 受理の時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 相手なしからの復帰時に問い合わせを 1 回送出すること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_send_query(&ctx, nullptr)).Times(1);
    // Act
    // [確認_正常系] - potr_internal_receiver_accept() の戻り値が POTR_OK であること。
    // [手順] - 時刻 1000、次の通番 10 で送出上限 14 付きの初回 REPORT を受理する (上限あり: 14)。
    ASSERT_EQ(POTR_OK, potr_internal_receiver_accept(&ctx, &report_with_limit, wire));
    uint64_t state_initial = ctx.receivers->flow_send_limit;
    int stalled = JudgeSuppressed(&ctx, MonoMs(1000U), 14U, &tracked, &until_ms);
    now_ms = 1400U;
    // [確認_正常系] - potr_internal_receiver_accept() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_receiver_accept(&ctx, &report, wire));
    int kept = JudgeSuppressed(&ctx, MonoMs(1700U), 14U, &tracked, &until_ms);
    // [手順] - 時刻 1400 に送出上限なしの REPORT を受理し、元の期限 (1500) 後の時刻 1700 で判定する。
    int expired = JudgeSuppressed(&ctx, MonoMs(1900U), 14U, &tracked, &until_ms);
    uint64_t state_no_peer = ctx.receivers->flow_send_limit;
    // [手順] - 1400 から有効期限 500 [ms] 後の時刻 1900 で相手なしへ遷移させる。
    ctx.send_window.next_seq = 40U;
    now_ms = 2100U;
    // [確認_正常系] - potr_internal_receiver_accept() の戻り値が POTR_OK であること。
    // [手順] - 相手なし状態で次の通番 40 のときに REPORT を再受理する。
    ASSERT_EQ(POTR_OK, potr_internal_receiver_accept(&ctx, &report, wire));
    // Assert
    // [確認_正常系] - 初回 REPORT で上限あり (14) になること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 14U, state_initial);
    EXPECT_EQ(1, stalled); // [確認_正常系] - 送出上限 14 に達した通番 14 で止まること。
    EXPECT_EQ(1, kept);    // [確認_正常系] - 上限ありの状態で REPORT 到着中は破棄しないこと。
    EXPECT_EQ(0, expired); // [確認_正常系] - 無応答で有効期限経過後に破棄すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, state_no_peer); // [確認_正常系] - 「相手なし」へ遷移すること。
    // [確認_正常系] - 再到着でその時点の通番 40 を基準とする未通知へ戻ること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 40U, ctx.receivers->flow_send_limit);
    // Cleanup
    FreeReceivers(&ctx);
}

// 片方向 unicast で、最後の DATA 送出から有効期限以上途切れた場合に保持中の送出上限を初期の幅へ短縮することの確認
TEST(receiverReportTest, unicast_idle_send_clamps_limit_at_lifetime)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.global.window_size = 256U;
    ctx.role = POTR_ROLE_SENDER;
    ctx.flow_control_config.request_lifetime = SpanMs(500U);
    potr_internal_optional_monotonic_time_set(&ctx.flow_last_data_send_at, MonoMs(1000));
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    // [状態] - 受信者 1 が送出上限 100、最終 DATA 送出 1000、有効期限 500 [ms] の状態にする。
    potr_internal_receiver *receiver = AddReceiver(&ctx, 1, 1000U, 0);
    HoldSendLimit(receiver, 100U, 1000U);
    // Pre-Assert
    // Act
    int before = JudgeSuppressed(&ctx, MonoMs(1499U), 10U, &tracked, &until_ms);
    // [手順] - 有効期限未満 (1499) とちょうど (1500) に、次の通番 10 で判定する。
    uint64_t limit_before = receiver->flow_send_limit;
    int at_boundary = JudgeSuppressed(&ctx, MonoMs(1500U), 10U, &tracked, &until_ms);
    uint64_t limit_after = receiver->flow_send_limit;
    // Assert
    EXPECT_EQ(0, before);                                      // [確認_正常系] - 1499 では抑制しないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 100U, limit_before); // [確認_正常系] - 有効期限未満では短縮しないこと。
    EXPECT_EQ(0, at_boundary); // [確認_正常系] - 1500 では初期の幅 4 の手前のため抑制しないこと。
    // [確認_正常系] - 有効期限ちょうどで 10 + 4 = 14 へ短縮すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 14U, limit_after);
    // Cleanup
    FreeReceivers(&ctx);
}

// unicast で受信報告の送出上限が未通知の初回通知として機能し、保持中は先へ進んだ場合だけ更新されることの確認
TEST(receiverReportTest, unicast_report_recovers_send_limit_only_when_advancing)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000U;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.role = POTR_ROLE_SENDER;
    ctx.flow_control_config.request_lifetime = SpanMs(500U);
    ctx.send_window.next_seq = 10U;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 10U, CPLAT_MEMORY_ORDER_RELAXED);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 受理の時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 送出上限付きの受信報告では問い合わせを送出しないこと。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_send_query(_, _)).Times(0);
    // Act
    int ret_first = AcceptReport(&ctx, 1U, 1U, 50U);
    uint64_t limit_first = ctx.receivers != nullptr ? ctx.receivers->flow_send_limit : 0U;
    cplat_monotonic_time received_first = ctx.receivers != nullptr ? ctx.receivers->flow_limit_received_at : MonoMs(0);
    int pending_first = cplat_atomic_load_i32(&ctx.flow_request_pending, CPLAT_MEMORY_ORDER_RELAXED);
    // [手順] - 未通知の初回受信報告で送出上限 50 を受理する。
    now_ms = 1100U;
    int ret_older = AcceptReport(&ctx, 1U, 1U, 40U);
    int ret_same = AcceptReport(&ctx, 1U, 1U, 50U);
    uint64_t limit_after_stale = ctx.receivers != nullptr ? ctx.receivers->flow_send_limit : 0U;
    cplat_monotonic_time received_after_stale =
        ctx.receivers != nullptr ? ctx.receivers->flow_limit_received_at : MonoMs(0);
    // [手順] - 保持中の 50 より古い 40 と同じ 50 の受信報告を受理する。
    now_ms = 1200U;
    int ret_advance = AcceptReport(&ctx, 1U, 1U, 80U);
    uint64_t limit_after_advance = ctx.receivers != nullptr ? ctx.receivers->flow_send_limit : 0U;
    cplat_monotonic_time received_after_advance =
        ctx.receivers != nullptr ? ctx.receivers->flow_limit_received_at : MonoMs(0);
    // [手順] - 先へ進んだ 80 の受信報告を受理する。
    ctx.receivers->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | 0xFFFFFFF0U;
    now_ms = 1300U;
    int ret_wrap_advance = AcceptReport(&ctx, 1U, 1U, 0x10U);
    uint64_t limit_after_wrap = ctx.receivers != nullptr ? ctx.receivers->flow_send_limit : 0U;
    now_ms = 1400U;
    int ret_wrap_older = AcceptReport(&ctx, 1U, 1U, 0xFFFFFFF8U);
    uint64_t limit_after_wrap_older = ctx.receivers != nullptr ? ctx.receivers->flow_send_limit : 0U;
    // [手順] - 通番の循環をまたぐ前進 (0xFFFFFFF0 -> 0x10) と後退 (0x10 -> 0xFFFFFFF8) を受理する。
    int ret_no_limit_report = AcceptReport(&ctx, 2U, 0U, 0U);
    // [手順] - 受信者 2 で送出上限なし受信報告、未通知からの送出上限付き受信報告、相手なしからの送出上限付き受信報告を受理する。
    uint64_t limit_after_no_limit_report = FindReceiver(&ctx, 2U)->flow_send_limit;
    int ret_existing_unnotified = AcceptReport(&ctx, 2U, 1U, 60U);
    uint64_t limit_after_existing_unnotified = FindReceiver(&ctx, 2U)->flow_send_limit;
    FindReceiver(&ctx, 2U)->flow_send_limit = POTR_FLOW_SEND_LIMIT_NO_PEER;
    int ret_from_no_peer_with_limit = AcceptReport(&ctx, 2U, 1U, 70U);
    uint64_t limit_after_no_peer_with_limit = FindReceiver(&ctx, 2U)->flow_send_limit;
    // Assert
    EXPECT_EQ(POTR_OK, ret_first); // [確認_正常系] - 初回の受信報告を受理すること。
    // [確認_正常系] - 未通知から最初の通知として 50 を保持すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 50U, limit_first);
    EXPECT_EQ(1000U, received_first); // [確認_正常系] - 受理時刻 1000 を記録すること。
    EXPECT_EQ(1, pending_first);      // [確認_正常系] - flow_request_pending を 1 にすること。
    EXPECT_EQ(POTR_OK, ret_older);    // [確認_正常系] - 古い送出上限の受信報告も受理すること。
    EXPECT_EQ(POTR_OK, ret_same);     // [確認_正常系] - 同じ送出上限の受信報告も受理すること。
    // [確認_正常系] - 古い値や同じ値で送出上限を上書きしないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 50U, limit_after_stale);
    EXPECT_EQ(1000U, received_after_stale); // [確認_正常系] - 更新しない場合は受理時刻を変えないこと。
    EXPECT_EQ(POTR_OK, ret_advance);        // [確認_正常系] - 先へ進んだ受信報告を受理すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 80U, limit_after_advance); // [確認_正常系] - 先へ進んだ 80 へ更新すること。
    EXPECT_EQ(1200U, received_after_advance); // [確認_正常系] - 更新した時刻 1200 を記録すること。
    EXPECT_EQ(POTR_OK, ret_wrap_advance);     // [確認_正常系] - 循環をまたぐ前進を受理すること。
    // [確認_正常系] - 循環をまたぐ前進で 0x10 へ更新すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 0x10U, limit_after_wrap);
    EXPECT_EQ(POTR_OK, ret_wrap_older); // [確認_正常系] - 循環をまたぐ古い値も受理すること。
    // [確認_正常系] - 循環をまたぐ古い値で戻さないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 0x10U, limit_after_wrap_older);
    EXPECT_EQ(POTR_OK, ret_no_limit_report); // [確認_正常系] - 送出上限なしの受信報告を受理すること。
    // [確認_正常系] - 送出上限なしの受信報告を「上限なし」として扱わず未通知のままとすること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 10U, limit_after_no_limit_report);
    // [確認_正常系] - 未通知の既存受信者への送出上限付き受信報告を受理すること。
    EXPECT_EQ(POTR_OK, ret_existing_unnotified);
    // [確認_正常系] - 未通知の既存受信者が最初の通知として 60 を保持すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 60U, limit_after_existing_unnotified);
    // [確認_正常系] - 相手なしからの送出上限付き受信報告を受理すること。
    EXPECT_EQ(POTR_OK, ret_from_no_peer_with_limit);
    // [確認_正常系] - 相手なしから送出上限 70 を保持すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 70U, limit_after_no_peer_with_limit);
    // Cleanup
    FreeReceivers(&ctx);
}

// multicast のすべての受信者で、未保持なら受信報告の送出上限を保持し、保持中なら先へ進んだ受信報告だけで更新することの確認
TEST(receiverReportTest, multicast_report_recovers_send_limit_only_when_advancing)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000U;
    SetupSharedSender(&ctx);
    ctx.send_window.next_seq = 100U;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 受理の時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    // [状態] - 単一スレッドのテストとして排他操作を置換する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    // Pre-Assert
    // Act
    int ret_init_1 = AcceptReport(&ctx, 1U, 1U, 110U);
    int ret_init_2 = AcceptReport(&ctx, 2U, 1U, 180U);
    uint64_t limit_before_fc = FindReceiver(&ctx, 1U)->flow_send_limit;
    // [手順] - 受信者 1 と受信者 2 の初回受信報告を受理する。
    int ret_fc = AcceptFlowControl(&ctx, 1U, (uint8_t)POTR_FLOW_CONTROL_STATE_RESUME, 120U);
    // [手順] - 受信者 1 からフロー制御パケットで送出上限 120 を受理する。
    cplat_atomic_store_i32(&ctx.flow_request_pending, 0, CPLAT_MEMORY_ORDER_RELAXED);
    now_ms = 1100U;
    int ret_older = AcceptReport(&ctx, 1U, 1U, 115U);
    int ret_same = AcceptReport(&ctx, 1U, 1U, 120U);
    uint64_t limit_after_stale = FindReceiver(&ctx, 1U)->flow_send_limit;
    cplat_monotonic_time received_after_stale = FindReceiver(&ctx, 1U)->flow_limit_received_at;
    // [手順] - 受信者 1 から古い 115 と同じ 120 の受信報告を受理する。
    now_ms = 1200U;
    int ret_advance = AcceptReport(&ctx, 1U, 1U, 135U);
    uint64_t limit_after_advance = FindReceiver(&ctx, 1U)->flow_send_limit;
    cplat_monotonic_time received_after_advance = FindReceiver(&ctx, 1U)->flow_limit_received_at;
    int pending_after_advance = cplat_atomic_load_i32(&ctx.flow_request_pending, CPLAT_MEMORY_ORDER_RELAXED);
    // [手順] - 受信者 1 から先へ進んだ 135 の受信報告を受理する。
    int ret_other = AcceptReport(&ctx, 2U, 1U, 200U);
    // [手順] - 受信者 2 から送出上限 200 の受信報告を受理する。
    uint64_t limit_other = FindReceiver(&ctx, 2U)->flow_send_limit;
    // Assert
    EXPECT_EQ(POTR_OK, ret_init_1); // [確認_正常系] - 受信者 1 の初回受信報告を受理すること。
    EXPECT_EQ(POTR_OK, ret_init_2); // [確認_正常系] - 受信者 2 の初回受信報告を受理すること。
    // [確認_正常系] - 送出上限を保持していない受信者は、受信報告の送出上限 110 を保持すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 110U, limit_before_fc);
    EXPECT_EQ(POTR_OK, ret_fc);    // [確認_正常系] - フロー制御パケットを受理すること。
    EXPECT_EQ(POTR_OK, ret_older); // [確認_正常系] - 古い送出上限の受信報告を受理すること。
    EXPECT_EQ(POTR_OK, ret_same);  // [確認_正常系] - 同じ送出上限の受信報告を受理すること。
    // [確認_正常系] - 古い値や同じ値で送出上限を上書きしないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 120U, limit_after_stale);
    EXPECT_EQ(1000U, received_after_stale); // [確認_正常系] - 更新しない場合は受理時刻を変えないこと。
    EXPECT_EQ(POTR_OK, ret_advance);        // [確認_正常系] - 先へ進んだ受信報告を受理すること。
    // [確認_正常系] - 送出上限が 135 へ更新されること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 135U, limit_after_advance);
    EXPECT_EQ(1200U, received_after_advance); // [確認_正常系] - 更新時刻 1200 を記録すること。
    EXPECT_EQ(1, pending_after_advance);      // [確認_正常系] - flow_request_pending を 1 にすること。
    EXPECT_EQ(POTR_OK, ret_other);            // [確認_正常系] - 受信者 2 の受信報告を受理すること。
    // [確認_正常系] - 受信者 2 の送出上限も、受信者 1 とは別に 200 を保持すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 200U, limit_other);
    // Cleanup
    FreeReceivers(&ctx);
}

// unicast で新しい受信者を作る際、ハンドル側が未通知なら基準通番を引き継ぎ、相手なしなら現在の通番を基準にすることの確認
TEST(receiverReportTest, unicast_new_receiver_inherits_handle_initial_base_seq)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000U;
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.global.window_size = 256U;
    ctx.role = POTR_ROLE_SENDER;
    ctx.flow_control_config.request_lifetime = SpanMs(500U);
    // [状態] - ハンドル側が未通知 (基準 10) で、すでに初期の幅 4 個を送出して next_seq が 14 に進んだ状態とする。
    ctx.send_window.next_seq = 14U;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 10U, CPLAT_MEMORY_ORDER_RELAXED);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 受理の時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - ハンドル側が相手なしから復帰するときだけ問い合わせを 1 回送出すること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_send_query(&ctx, nullptr)).Times(1);
    // Act
    int ret_report = AcceptReport(&ctx, 1U, 0U, 0U);
    uint64_t limit_from_unnotified = FindReceiver(&ctx, 1U)->flow_send_limit;
    int stalled_at_14 = JudgeSuppressed(&ctx, MonoMs(now_ms), 14U, &tracked, &until_ms);
    // [手順] - 送出上限のない受信報告を受理し、基準 10 が引き継がれて通番 14 で止まることを確認する。
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_NO_PEER, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.send_window.next_seq = 30U;
    int ret_from_no_peer = AcceptReport(&ctx, 2U, 0U, 0U);
    uint64_t limit_from_no_peer = FindReceiver(&ctx, 2U)->flow_send_limit;
    // [手順] - ハンドル側が相手なし、next_seq が 30 の状態で新しい受信者 2 の受信報告を受理する。
    ctx.send_window.next_seq = 50U;
    // [手順] - ハンドル側が上限なし、next_seq が 50 の状態で新しい受信者 3 の NACK を受理する。
    potr_packet nack = {};
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE] = {};
    nack.flags = POTR_FLAG_NACK;
    nack.session_id = 3U;
    int ret_after_unlimited = potr_internal_receiver_accept(&ctx, &nack, wire);
    uint64_t limit_after_unlimited = FindReceiver(&ctx, 3U)->flow_send_limit;
    // Assert
    EXPECT_EQ(POTR_OK, ret_report); // [確認_正常系] - 受信者 1 の受信報告を受理すること。
    // [確認_正常系] - ハンドル側の未通知の基準 10 を引き継ぎ、14 へ進めないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 10U, limit_from_unnotified);
    EXPECT_EQ(1, stalled_at_14);          // [確認_正常系] - 通番 14 で初期の幅 (10 + 4) に達して止まること。
    EXPECT_EQ(POTR_OK, ret_from_no_peer); // [確認_正常系] - 受信者 2 の受信報告を受理すること。
    // [確認_正常系] - ハンドル側が相手なしだった場合は、その時点の通番 30 を基準にすること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 30U, limit_from_no_peer);
    EXPECT_EQ(POTR_OK, ret_after_unlimited); // [確認_正常系] - 受信者 3 の NACK を受理すること。
    // [確認_正常系] - ハンドル側が上限なしだった場合は、その時点の通番 50 を基準にすること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 50U, limit_after_unlimited);
    // Cleanup
    FreeReceivers(&ctx);
}

namespace
{
// 除外する数の上限の計算の入力と期待値の組
struct excluded_limit_case
{
    size_t active;
    size_t excluded_count; // 構造体に詰め物が入らないよう size_t で持ち、呼び出しで uint32_t へ変換する
    size_t excluded_percent;
    size_t expected;
};

// multicast の送信者で、除外と猶予時間を設定する。
void SetupExclusionSender(potr_context *ctx, uint32_t excluded_count, uint32_t excluded_percent, uint32_t grace_ms)
{
    SetupSharedSender(ctx);
    ctx->flow_control_config.excluded_receiver_count = excluded_count;
    ctx->flow_control_config.excluded_receiver_percent = excluded_percent;
    ctx->flow_control_config.grace = SpanMs(grace_ms);
}
} // namespace

// 除外する数の上限の表 (既定値、両方無効、片方無効、活動中 − 1 の上限) を確認する
TEST(receiverReportTest, excluded_limit_cases)
{
    // Arrange
    // [状態] - 15 通りの入力を用意する (ループ 15 回)。
    const excluded_limit_case cases[] = {
        {0U, 1U, 10U, 0U},    // 活動中 0 (既定) → 0
        {1U, 1U, 10U, 0U},    // 活動中 1 (既定) → 0
        {3U, 1U, 10U, 1U},    // 活動中 3 (既定) → 1
        {10U, 1U, 10U, 1U},   // 活動中 10 (既定) → 1
        {50U, 1U, 10U, 5U},   // 活動中 50 (既定) → 5
        {100U, 1U, 10U, 10U}, // 活動中 100 (既定) → 10
        {10U, 0U, 0U, 0U},    // 両方が無効 → 0
        {3U, 0U, 10U, 0U},    // 台数が無効、割合 10% で活動中 3 → 切り捨て 0
        {10U, 0U, 10U, 1U},   // 台数が無効、割合 10% で活動中 10 → 1
        {50U, 0U, 10U, 5U},   // 台数が無効、割合 10% で活動中 50 → 5
        {1U, 3U, 0U, 0U},     // 割合が無効、台数 3 で活動中 1 → 0
        {2U, 3U, 0U, 1U},     // 割合が無効、台数 3 で活動中 2 → 活動中 − 1 = 1
        {3U, 3U, 0U, 2U},     // 割合が無効、台数 3 で活動中 3 → 活動中 − 1 = 2
        {5U, 3U, 0U, 3U},     // 割合が無効、台数 3 で活動中 5 → 3
        {100U, 3U, 0U, 3U},   // 割合が無効、台数 3 で活動中 100 → 3
    };
    const size_t case_count = CPLAT_COUNTOF(cases);
    size_t actual[CPLAT_COUNTOF(cases)] = {};
    // Pre-Assert
    // Act
    // [手順] - 入力ごとに flow_excluded_limit() を呼び出し、上限を記録する。
    for (size_t i = 0; i < case_count; i++)
    {
        actual[i] = flow_excluded_limit(cases[i].active, (uint32_t)cases[i].excluded_count,
                                        (uint32_t)cases[i].excluded_percent);
    }
    // Assert
    for (size_t i = 0; i < case_count; i++)
    {
        EXPECT_EQ(cases[i].expected, actual[i]); // [確認_正常系] - 除外する数の上限が期待値であること。(確認 15 回)
    }
}

// 猶予時間の直前では除外されず、達した時点で除外されて、送信者が再開することの確認
TEST(receiverReportTest, flow_suppressed_excludes_at_grace_boundary_and_resumes)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000U;
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    // [状態] - 活動中 3 台 (上限 1)、猶予時間 200 [ms] の構成にする。
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.send_window.next_seq = 100U;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 受理の時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 1U, 1U, 110U)); // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 2U, 1U, 130U)); // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 3U, 1U, 150U)); // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    // [状態確認] - AcceptFlowControl() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, AcceptFlowControl(&ctx, 1U, (uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS, 100U));
    FinishReceiving(&ctx, 100U); // [状態] - すべての受信者を、送ったデータの受け取りと処理を終えた状態にする。
    // [状態] - 受信者 1 が止める状態 (抑制要求 + 送出上限到達) である。
    // Pre-Assert
    // Act
    int sup_0 = JudgeSuppressed(&ctx, MonoMs(1000U), 100U, &tracked, &until_ms);
    potr_internal_optional_monotonic_time until_0 = until_ms;
    int sup_50 = JudgeSuppressed(&ctx, MonoMs(1050U), 100U, &tracked, &until_ms);
    int sup_100 = JudgeSuppressed(&ctx, MonoMs(1100U), 100U, &tracked, &until_ms);
    int sup_150 = JudgeSuppressed(&ctx, MonoMs(1150U), 100U, &tracked, &until_ms);
    int sup_199 = JudgeSuppressed(&ctx, MonoMs(1199U), 100U, &tracked, &until_ms);
    potr_internal_optional_monotonic_time until_199 = until_ms;
    int excluded_at_199 = FindReceiver(&ctx, 1U)->flow_excluded;
    // [手順] - 50 [ms] 刻みで 199 [ms] まで進める。
    int sup_200 = JudgeSuppressed(&ctx, MonoMs(1200U), 100U, &tracked, &until_ms);
    size_t tracked_200 = tracked;
    potr_internal_optional_monotonic_time until_200 = until_ms;
    // [手順] - 猶予時間ちょうど (200 [ms]) で判定する。
    now_ms = 1210U;
    // [手順] - 除外後の受信者 1 からさらに抑制の要求を受けて判定する。
    int ret_sup_after = AcceptFlowControl(&ctx, 1U, (uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS, 100U);
    int sup_after = JudgeSuppressed(&ctx, MonoMs(1210U), 100U, &tracked, &until_ms);
    // Assert
    EXPECT_EQ(1, sup_0);           // [確認_正常系] - 1 台が止める状態で抑制すること。
    EXPECT_EQ(1200U, until_0);     // [確認_正常系] - 猶予時間に達する時刻 1200 を返すこと。
    EXPECT_EQ(1, sup_50);          // [確認_正常系] - 50 [ms] 経過時は抑制を続けること。
    EXPECT_EQ(1, sup_100);         // [確認_正常系] - 100 [ms] 経過時は抑制を続けること。
    EXPECT_EQ(1, sup_150);         // [確認_正常系] - 150 [ms] 経過時は抑制を続けること。
    EXPECT_EQ(1, sup_199);         // [確認_正常系] - 猶予時間の直前 (199 [ms]) は抑制を続けること。
    EXPECT_EQ(1200U, until_199);   // [確認_正常系] - 直前の until_ms が 1200 であること。
    EXPECT_EQ(0, excluded_at_199); // [確認_正常系] - 猶予時間の直前では除外されないこと。
    EXPECT_EQ(0, sup_200);         // [確認_正常系] - 猶予時間に達して除外されると送信者が再開すること。
    EXPECT_EQ(3U, tracked_200);    // [確認_正常系] - 除外中の受信者も tracked に数えること。
    // [確認_正常系] - 再開時は until_ms が未設定であること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&until_200));
    EXPECT_EQ(1, FindReceiver(&ctx, 1U)->flow_excluded); // [確認_正常系] - 受信者 1 が除外されること。
    // [確認_正常系] - 除外を解く条件を判定するため、除外中も受信者 1 の送出上限を保持すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 100U, FindReceiver(&ctx, 1U)->flow_send_limit);
    EXPECT_EQ(POTR_OK, ret_sup_after); // [確認_正常系] - 除外後の抑制要求パケット自体は受理すること。
    EXPECT_EQ(0, sup_after);           // [確認_正常系] - 除外中の受信者の抑制要求は止める判定に使わないこと。
    // Cleanup
    FreeReceivers(&ctx);
}

// 積算が止めていた間に増え、止めていない間に経過時間 ÷ 9 で減って 0 を下回らず、150 ms 以上の停止区間も加算することの確認
TEST(receiverReportTest, flow_suppressed_accum_increases_decays_and_counts_delayed_wakeup)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    // [状態] - 活動中 3 台、猶予時間 200 [ms] で受信者 1 が抑制要求中とする。
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    potr_internal_receiver *r1 = AddReceiver(&ctx, 1, 1000U, 5000U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    // Pre-Assert
    // Act
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1050U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1090U), 0U, &tracked, &until_ms);
    cplat_timespan accum_after_90 = r1->flow_stall_accum;
    // [手順] - 90 [ms] の間、止める状態で判定する。
    potr_internal_optional_monotonic_time_clear(&r1->flow_request_expires_at);
    int sup_released = JudgeSuppressed(&ctx, MonoMs(1180U), 0U, &tracked, &until_ms);
    cplat_timespan accum_after_decay_90 = r1->flow_stall_accum;
    size_t tracked_with_accum = tracked;
    // [手順] - 止める状態を解き、90 [ms] 進めて判定する (止めていた 90 [ms] を加算)。
    for (uint64_t t = 1181U; t <= 1189U; t++)
    {
        (void)JudgeSuppressed(&ctx, MonoMs(t), 0U, &tracked, &until_ms);
    }
    cplat_timespan accum_after_9x1ms = r1->flow_stall_accum;
    // [手順] - 1 [ms] 刻みで 9 回進める。
    (void)JudgeSuppressed(&ctx, MonoMs(11189U), 0U, &tracked, &until_ms);
    cplat_timespan accum_at_floor = r1->flow_stall_accum;
    size_t tracked_at_zero = tracked;
    // [手順] - 十分に時間を進めて積算が 0 で止まることを確認する。
    potr_internal_optional_monotonic_time_set(&r1->flow_request_expires_at, MonoMs(20000));
    // [手順] - 止める状態で 90 [ms] 積算した後、許容上限 (150U) だけ間隔を空けて判定する。
    (void)JudgeSuppressed(&ctx, MonoMs(12000U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(12090U), 0U, &tracked, &until_ms);
    cplat_timespan accum_before_gap = r1->flow_stall_accum;
    (void)JudgeSuppressed(&ctx, MonoMs(12090U + 150U), 0U, &tracked, &until_ms);
    cplat_timespan accum_after_gap = r1->flow_stall_accum;
    // Assert
    // [確認_正常系] - 90 [ms] 止めた後の積算が 90 [ms] であること。
    EXPECT_TRUE(SameSpan(SpanMs(90U), accum_after_90));
    EXPECT_EQ(0, sup_released); // [確認_正常系] - 解除後は抑制しないこと。
    // [確認_正常系] - 解除を検出するまで止めていた 90 [ms] も加算し、180 [ms] 相当になること。
    EXPECT_TRUE(SameSpan(SpanMs(180U), accum_after_decay_90));
    EXPECT_EQ(1U, tracked_with_accum); // [確認_正常系] - 積算が 0 でない間は tracked に数えること。
    // [確認_正常系] - 止めていない間は、経過した 9 [ms] と同じだけ減ること。
    EXPECT_TRUE(SameSpan(SpanMs(171U), accum_after_9x1ms));
    EXPECT_TRUE(SameSpan(cplat_timespan_zero(), accum_at_floor)); // [確認_正常系] - 積算が 0 を下回らないこと。
    EXPECT_EQ(0U, tracked_at_zero); // [確認_正常系] - 積算が 0 に戻ると tracked が 0 になること。
    // [確認_正常系] - 間隔を空ける前の積算が 90 [ms] 相当であること。
    EXPECT_TRUE(SameSpan(SpanMs(90U), accum_before_gap));
    // [確認_正常系] - 150 [ms] 空いても停止時間を加算し、猶予時間で除外すること。
    EXPECT_TRUE(SameSpan(SpanMs(200U), accum_after_gap));
    // Cleanup
    FreeReceivers(&ctx);
}

// 除外する数の上限を超えて除外せず積算を猶予時間で保持することと、上限 0 (1 台または両方無効) では除外しないことの確認
TEST(receiverReportTest, flow_suppressed_respects_excluded_limit_and_zero_limit)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    // [状態] - 活動中 3 台 (上限 1) で、2 台が止める状態とする。
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    potr_internal_receiver *r1 = AddReceiver(&ctx, 1, 1000U, 5000U);
    potr_internal_receiver *r2 = AddReceiver(&ctx, 1, 1000U, 5000U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    // Pre-Assert
    // Act
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1100U), 0U, &tracked, &until_ms);
    int sup_at_grace = JudgeSuppressed(&ctx, MonoMs(1200U), 0U, &tracked, &until_ms);
    int sup_after_grace = JudgeSuppressed(&ctx, MonoMs(1250U), 0U, &tracked, &until_ms);
    int excluded_sum = r1->flow_excluded + r2->flow_excluded;
    potr_internal_receiver *kept = r1->flow_excluded ? r2 : r1;
    cplat_timespan kept_accum = kept->flow_stall_accum;
    // [手順] - 猶予時間 200 [ms] とさらに 50 [ms] 進める。
    FreeReceivers(&ctx);

    // Arrange_2
    ctx = {};
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.health_timeout = DisabledTime();
    potr_internal_receiver *solo = AddReceiver(&ctx, 1, 1000U, 5000U);
    // Act_2
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1100U), 0U, &tracked, &until_ms);
    int sup_solo = JudgeSuppressed(&ctx, MonoMs(1200U), 0U, &tracked, &until_ms);
    int solo_excluded = solo->flow_excluded;
    // [手順] - 活動中 1 台 (上限 0) で猶予時間まで進める。
    FreeReceivers(&ctx);

    // Arrange_3
    ctx = {};
    SetupExclusionSender(&ctx, 0U, 0U, 200U);
    ctx.health_timeout = DisabledTime();
    potr_internal_receiver *dis = AddReceiver(&ctx, 1, 1000U, 5000U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    // Act_3
    // [手順] - 活動中 3 台、除外設定の両方が無効 (上限 0) で猶予時間まで進める。
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1100U), 0U, &tracked, &until_ms);
    int sup_disabled = JudgeSuppressed(&ctx, MonoMs(1200U), 0U, &tracked, &until_ms);
    int disabled_excluded = dis->flow_excluded;
    // Assert
    EXPECT_EQ(1, sup_at_grace);    // [確認_正常系] - 上限 1 に達しても残る 1 台で抑制を続けること。
    EXPECT_EQ(1, sup_after_grace); // [確認_正常系] - さらに時間が経過しても抑制を続けること。
    EXPECT_EQ(0, excluded_sum);    // [確認_正常系] - 停止数 2 が上限 1 を超えるため誰も除外しないこと。
    // [確認_正常系] - 全体が遅い間は積算が 0 のままであること。
    EXPECT_TRUE(SameSpan(cplat_timespan_zero(), kept_accum));
    EXPECT_EQ(1, sup_solo);          // [確認_正常系] - 活動中 1 台 (上限 0) では抑制を続けること。
    EXPECT_EQ(0, solo_excluded);     // [確認_正常系] - 活動中 1 台では除外しないこと。
    EXPECT_EQ(1, sup_disabled);      // [確認_正常系] - 両方が無効 (上限 0) では抑制を続けること。
    EXPECT_EQ(0, disabled_excluded); // [確認_正常系] - 両方が無効では除外しないこと。
    // Cleanup
    FreeReceivers(&ctx);
}

// 同時停止数が上限を超える場合は、積算の大小や管理表の順によらず除外しないことの確認
TEST(receiverReportTest, flow_suppressed_global_slow_prevents_exclusion_regardless_of_order)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    SetupExclusionSender(&ctx, 1U, 0U, 100U);
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態] - 管理表の先頭が r_first、次が r_second になるように追加する (AddReceiver() は先頭挿入)。
    AddReceiver(&ctx, 1, 1000U, 0U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    potr_internal_receiver *r_second = AddReceiver(&ctx, 1, 1000U, 5000U); // 先に止めるが管理表では後ろ
    potr_internal_receiver *r_first = AddReceiver(&ctx, 1, 1000U, 0U);     // 管理表では先頭
    // Pre-Assert
    // Act
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1020U), 0U, &tracked, &until_ms);
    potr_internal_optional_monotonic_time_set(&r_first->flow_request_expires_at, MonoMs(5000));
    (void)JudgeSuppressed(&ctx, MonoMs(1090U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1130U), 0U, &tracked, &until_ms);
    int first_ex_by_accum = r_first->flow_excluded;
    int second_ex_by_accum = r_second->flow_excluded;
    // [手順] - 同じ判定 (t=1130) で r_second (130 ms) と r_first (110 ms) の両方が 100 [ms] を超える。
    FreeReceivers(&ctx);

    // Arrange_2
    ctx = {};
    SetupExclusionSender(&ctx, 1U, 0U, 100U);
    ctx.health_timeout = DisabledTime();
    AddReceiver(&ctx, 1, 1000U, 0U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    potr_internal_receiver *r_tail = AddReceiver(&ctx, 1, 1000U, 5000U);
    potr_internal_receiver *r_head = AddReceiver(&ctx, 1, 1000U, 5000U);
    // Act_2
    // [手順] - 同じ積算 (100 [ms]) で同時に達した場合に、管理表の先頭側が選ばれることを確認する。
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1050U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1100U), 0U, &tracked, &until_ms);
    int head_ex_by_list = r_head->flow_excluded;
    int tail_ex_by_list = r_tail->flow_excluded;
    // Assert
    EXPECT_EQ(0, first_ex_by_accum);  // [確認_正常系] - 積算が小さい r_first は除外されないこと。
    EXPECT_EQ(0, second_ex_by_accum); // [確認_正常系] - 積算が大きくても同時停止数が上限を超えるため除外しないこと。
    EXPECT_EQ(0, head_ex_by_list);    // [確認_正常系] - 管理表の先頭でも全体が遅い間は除外されないこと。
    EXPECT_EQ(0, tail_ex_by_list);    // [確認_正常系] - 積算が同じ場合は管理表の後ろ側が除外されないこと。
    // Cleanup
    FreeReceivers(&ctx);
}

// 全体が遅くない状態 (停止数 <= 除外上限) で、猶予時間に達した受信者が残り枠より多い場合に、積算が大きい順、同じなら管理表の順で除外することの確認
TEST(receiverReportTest, flow_suppressed_exclusion_tie_break_order)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    // [状態] - 活動中 5 台 (除外上限 2)、非停止の除外済み 1 台 (残り枠 1)、管理表の先頭が r_first、次が r_second。
    SetupExclusionSender(&ctx, 2U, 0U, 100U);
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    AddReceiver(&ctx, 1, 1000U, 0U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    potr_internal_receiver *r_already = AddReceiver(&ctx, 1, 1000U, 0U);
    r_already->flow_excluded = 1;
    potr_internal_receiver *r_second = AddReceiver(&ctx, 1, 1000U, 5000U); // 先に止めるが管理表では後ろ
    potr_internal_receiver *r_first = AddReceiver(&ctx, 1, 1000U, 0U);     // 管理表では先頭
    // Pre-Assert
    // Act
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1020U), 0U, &tracked, &until_ms);
    potr_internal_optional_monotonic_time_set(&r_first->flow_request_expires_at, MonoMs(5000));
    (void)JudgeSuppressed(&ctx, MonoMs(1090U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1130U), 0U, &tracked, &until_ms);
    int first_ex_by_accum = r_first->flow_excluded;
    int second_ex_by_accum = r_second->flow_excluded;
    // [手順] - 停止数 2 <= 上限 2 のまま、同じ判定 (t=1130) で r_second (130 ms) と r_first (110 ms) の両方が 100 [ms] を超える。
    FreeReceivers(&ctx);

    // Arrange_2
    ctx = {};
    SetupExclusionSender(&ctx, 2U, 0U, 100U);
    ctx.health_timeout = DisabledTime();
    AddReceiver(&ctx, 1, 1000U, 0U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    potr_internal_receiver *r_already2 = AddReceiver(&ctx, 1, 1000U, 0U);
    r_already2->flow_excluded = 1;
    potr_internal_receiver *r_tail = AddReceiver(&ctx, 1, 1000U, 5000U);
    potr_internal_receiver *r_head = AddReceiver(&ctx, 1, 1000U, 5000U);
    // Act_2
    // [手順] - 停止数 2 <= 上限 2 で同じ積算 (100 [ms]) に同時に達した場合に、残り 1 枠へ管理表の先頭側が選ばれることを確認する。
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1050U), 0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1100U), 0U, &tracked, &until_ms);
    int head_ex_by_list = r_head->flow_excluded;
    int tail_ex_by_list = r_tail->flow_excluded;
    // Assert
    EXPECT_EQ(0, first_ex_by_accum);  // [確認_正常系] - 積算が小さい r_first は除外されないこと。
    EXPECT_EQ(1, second_ex_by_accum); // [確認_正常系] - 積算が大きい (先に達した) r_second が除外されること。
    EXPECT_EQ(1, head_ex_by_list);    // [確認_正常系] - 積算が同じ場合は管理表の先頭側が除外されること。
    EXPECT_EQ(0, tail_ex_by_list);    // [確認_正常系] - 積算が同じ場合は管理表の後ろ側が除外されないこと。
    // Cleanup
    FreeReceivers(&ctx);
}

// 除外を解く条件 (猶予時間の 10 倍の境界、途中での数え直し、期限切れでの数え直し、通番循環、解いた時点の積算 0) の確認
TEST(receiverReportTest, flow_suppressed_unexclude_boundary_reset_and_wrap)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000U;
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    // [状態] - 活動中 3 台、猶予時間 100 [ms] (解除条件は 1000 [ms]) で受信者 1 を除外する。
    SetupExclusionSender(&ctx, 1U, 10U, 100U);
    ctx.health_timeout = SettingMs(2000);
    ctx.send_window.next_seq = 100U;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 受理の時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 1U, 1U, 100U)); // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 2U, 1U, 150U)); // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 3U, 1U, 160U)); // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    // [状態確認] - AcceptFlowControl() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, AcceptFlowControl(&ctx, 1U, (uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS, 100U));
    FinishReceiving(&ctx, 100U); // [状態] - すべての受信者を、送ったデータの受け取りと処理を終えた状態にする。
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 100U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1100U), 100U, &tracked, &until_ms);
    potr_internal_receiver *r1 = FindReceiver(&ctx, 1U);
    ASSERT_NE(nullptr, r1); // [状態確認] - FindReceiver() の戻り値が nullptr 以外であること。
    // [状態確認] - r1->flow_excluded が 1 であること。
    // [状態確認] - 受信者 1 が除外されていること。
    ASSERT_EQ(1, r1->flow_excluded);
    // Pre-Assert
    // Act
    now_ms = 1500U;
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 1U, 1U, 200U)); // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    (void)JudgeSuppressed(&ctx, MonoMs(1500U), 100U, &tracked, &until_ms);
    int pending_started = r1->flow_unexclude_pending;
    // [手順] - 受信報告の送出上限 200 (> next_seq 100) で数え始めさせる。
    (void)JudgeSuppressed(&ctx, MonoMs(2000U), 200U, &tracked, &until_ms);
    int pending_reset_seq = r1->flow_unexclude_pending;
    // [手順] - 途中で next_seq が 200 (送出上限以下) になり、数え直すことを確認する。
    now_ms = 2100U;
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 1U, 1U, 300U)); // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    (void)JudgeSuppressed(&ctx, MonoMs(2100U), 200U, &tracked, &until_ms);
    // [手順] - 送出上限 300 (> 200) で時刻 2100 から再び数え始める。
    (void)JudgeSuppressed(&ctx, MonoMs(3099U), 200U, &tracked, &until_ms);
    int excluded_at_999 = r1->flow_excluded;
    // [手順] - 999 [ms] 経過 (10 倍の 1 [ms] 手前) で判定する。
    (void)JudgeSuppressed(&ctx, MonoMs(3100U), 200U, &tracked, &until_ms);
    // [手順] - ちょうど 1000 [ms] (猶予時間の 10 倍) で判定する。
    int excluded_at_1000 = r1->flow_excluded;
    cplat_timespan accum_after_unexclude = r1->flow_stall_accum;

    // Arrange_2
    // 期限切れでの数え直しと、通番循環をまたぐ解除を確認する。
    r1->flow_excluded = 1;
    r1->flow_stall_accum = SpanMs(100U);
    r1->flow_unexclude_pending = 0;
    r1->flow_send_limit = 0U;
    now_ms = 4000U;
    ctx.send_window.next_seq = 0xFFFFFFF0U;
    // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 1U, 1U, 0x10U));
    // Act_2
    (void)JudgeSuppressed(&ctx, MonoMs(4000U), 0xFFFFFFF0U, &tracked, &until_ms);
    int pending_wrap = r1->flow_unexclude_pending;
    (void)JudgeSuppressed(&ctx, MonoMs(6000U), 0xFFFFFFF0U, &tracked, &until_ms);
    int excluded_after_inactive = r1->flow_excluded;
    int pending_after_inactive = r1->flow_unexclude_pending;
    // [手順] - 受信報告の有効期限 (2000 [ms]) が切れた時刻 6000 で判定し、活動中でないため数え直すことを確認する。
    now_ms = 6100U;
    // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 1U, 1U, 0x10U));
    // [手順] - 再び活動中にしてから 1000 [ms] 維持し、循環をまたいだ比較で除外が解けることを確認する。
    (void)JudgeSuppressed(&ctx, MonoMs(6100U), 0xFFFFFFF0U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(7100U), 0xFFFFFFF0U, &tracked, &until_ms);
    int excluded_after_wrap_unexclude = r1->flow_excluded;
    // Assert
    EXPECT_EQ(1, pending_started);   // [確認_正常系] - 送出上限が次の通番より先にあれば数え始めること。
    EXPECT_EQ(0, pending_reset_seq); // [確認_正常系] - 途中で送出上限が次の通番以下になったら数え直すこと。
    EXPECT_EQ(1, excluded_at_999);   // [確認_正常系] - 猶予時間の 10 倍の直前 (999 [ms]) では解かないこと。
    EXPECT_EQ(0, excluded_at_1000);  // [確認_正常系] - 猶予時間の 10 倍 (1000 [ms]) で除外を解くこと。
    // [確認_正常系] - 除外を解いた時点で積算が 0 になること。
    EXPECT_TRUE(SameSpan(cplat_timespan_zero(), accum_after_unexclude));
    EXPECT_EQ(1, pending_wrap);                  // [確認_正常系] - 通番循環をまたいでも先にあると判定すること。
    EXPECT_EQ(0, excluded_after_inactive);       // [確認_正常系] - 受信報告の有効期限切れで除外を解くこと。
    EXPECT_EQ(0, pending_after_inactive);        // [確認_正常系] - 活動中でなくなったら数え直すこと。
    EXPECT_EQ(0, excluded_after_wrap_unexclude); // [確認_正常系] - 循環をまたぐ比較で 10 倍の継続後に除外を解くこと。
    // Cleanup
    FreeReceivers(&ctx);
}

// セッションが変わった受信者が新しい受信者として扱われる (積算 0、除外なし) ことの確認
TEST(receiverReportTest, session_change_starts_with_zero_accum_and_not_excluded)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000U;
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    SetupExclusionSender(&ctx, 1U, 10U, 100U);
    ctx.send_window.next_seq = 100U;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 受理の時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 1U, 1U, 100U)); // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 2U, 1U, 150U)); // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 3U, 1U, 160U)); // [状態確認] - AcceptReport() の戻り値が POTR_OK であること。
    // [状態確認] - AcceptFlowControl() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, AcceptFlowControl(&ctx, 1U, (uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS, 100U));
    FinishReceiving(&ctx, 100U); // [状態] - すべての受信者を、送ったデータの受け取りと処理を終えた状態にする。
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 100U, &tracked, &until_ms);
    (void)JudgeSuppressed(&ctx, MonoMs(1100U), 100U, &tracked, &until_ms);
    // [状態] - セッション 1 が除外された状態にする。
    // [状態確認] - セッション 1 が除外されていること。
    ASSERT_EQ(1, FindReceiver(&ctx, 1U)->flow_excluded);
    // Pre-Assert
    // Act
    // [手順] - セッションが変わった受信者 (session_id = 4) の受信報告を受理する。
    now_ms = 1200U;
    int ret_new = AcceptReport(&ctx, 4U, 1U, 120U);
    potr_internal_receiver *r_new = FindReceiver(&ctx, 4U);
    // Assert
    EXPECT_EQ(POTR_OK, ret_new); // [確認_正常系] - 新しいセッションの受信報告を受理すること。
    ASSERT_NE(nullptr, r_new);   // [確認_正常系] - 新しいセッションのエントリが作られること。
    // [確認_正常系] - 新しいセッションの積算が 0 であること。
    EXPECT_TRUE(SameSpan(cplat_timespan_zero(), r_new->flow_stall_accum));
    EXPECT_EQ(0, r_new->flow_excluded);          // [確認_正常系] - 新しいセッションが除外されていないこと。
    EXPECT_EQ(0, r_new->flow_unexclude_pending); // [確認_正常系] - 解除待ち時刻が未設定であること。
    // Cleanup
    FreeReceivers(&ctx);
}

// 1 台の連続停止と 2 台の交互停止のいずれでも有限の時間で除外され送信者が再開することの確認
TEST(receiverReportTest, flow_suppressed_resolves_in_finite_time_continuous_and_alternating)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態] - 活動中 3 台、猶予時間 200 [ms] で 1 台が止める状態を続ける。
    potr_internal_receiver *slow = AddReceiver(&ctx, 1, 1000U, 100000U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    // Pre-Assert
    // Act
    uint64_t t = 1000U;
    int sup = 1;
    int steps = 0;
    while (steps < 20)
    {
        sup = JudgeSuppressed(&ctx, MonoMs(t), 0U, &tracked, &until_ms);
        if (sup == 0)
        {
            break;
        }
        uint64_t remaining = RemainingMs(until_ms, MonoMs(t));
        uint64_t step = (remaining != 0U && remaining < (uint64_t)POTR_INTERNAL_FLOW_RECHECK_MS)
                            ? remaining
                            : (uint64_t)POTR_INTERNAL_FLOW_RECHECK_MS;
        t += step;
        steps++;
    }
    int continuous_excluded = slow->flow_excluded;
    int continuous_sup = sup;
    uint64_t continuous_end_ms = t;
    // [手順] - until_ms と再判定周期に従って時刻を進め、有限回で除外・再開することを確認する。
    FreeReceivers(&ctx);

    // Arrange_2
    // [状態] - 活動中 3 台で、r1 (40 [ms] 停止) と r2 (10 [ms] 停止) が交互に止める状態になる。
    ctx = {};
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.health_timeout = DisabledTime();
    potr_internal_receiver *r1 = AddReceiver(&ctx, 1, 1000U, 0U);
    potr_internal_receiver *r2 = AddReceiver(&ctx, 1, 1000U, 0U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    // Act_2
    t = 1000U;
    // [手順] - r1 と r2 が交互に止める状態を繰り返し、積算が猶予時間に達する r1 が除外されることを確認する。
    int alt_excluded = 0;
    for (int cycle = 0; cycle < 20 && !alt_excluded; cycle++)
    {
        potr_internal_optional_monotonic_time_set(&r1->flow_request_expires_at, MonoMs(t + 1000U));
        potr_internal_optional_monotonic_time_clear(&r2->flow_request_expires_at);
        (void)JudgeSuppressed(&ctx, MonoMs(t), 0U, &tracked, &until_ms);
        t += 40U;
        (void)JudgeSuppressed(&ctx, MonoMs(t), 0U, &tracked, &until_ms);
        if (r1->flow_excluded)
        {
            alt_excluded = 1;
            break;
        }
        potr_internal_optional_monotonic_time_clear(&r1->flow_request_expires_at);
        potr_internal_optional_monotonic_time_set(&r2->flow_request_expires_at, MonoMs(t + 1000U));
        (void)JudgeSuppressed(&ctx, MonoMs(t), 0U, &tracked, &until_ms);
        t += 10U;
        (void)JudgeSuppressed(&ctx, MonoMs(t), 0U, &tracked, &until_ms);
    }
    int r2_excluded = r2->flow_excluded;
    // Assert
    EXPECT_EQ(0, continuous_sup);        // [確認_正常系] - 連続停止の受信者が除外され送信者が再開すること。
    EXPECT_EQ(1, continuous_excluded);   // [確認_正常系] - 連続停止の受信者が除外されること。
    EXPECT_EQ(1200U, continuous_end_ms); // [確認_正常系] - ちょうど猶予時間 200 [ms] 後の時刻 1200 で再開すること。
    EXPECT_EQ(1, alt_excluded);          // [確認_正常系] - 交互停止でも積算が猶予時間に達する r1 が除外されること。
    EXPECT_EQ(0, r2_excluded);           // [確認_正常系] - 停止時間が短い r2 は除外されないこと。
    // Cleanup
    FreeReceivers(&ctx);
}

/** 全体が遅い間の積算を、一対多の種別ごとに確かめるテストです。 */
class receiverReportAllSlowTest : public testing::TestWithParam<potr_type>
{
};

// 2 台同時停止中は全員の積算を経過時間だけ減らし、1 台に戻った次の区間から積算することの確認
TEST_P(receiverReportAllSlowTest, all_slow_decays_accum_and_restarts_single_receiver)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.service.type = GetParam();
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態] - 上限 1、積算 150 [ms] と 50 [ms] の停止 2 台と、積算 160 [ms] の健全な受信者を用意する。
    auto *first = AddReceiver(&ctx, 1, 1000U, 5000U);
    auto *second = AddReceiver(&ctx, 1, 1000U, 5000U);
    auto *healthy = AddReceiver(&ctx, 1, 1000U, 0U);
    first->flow_stall_accum = SpanMs(150U);
    second->flow_stall_accum = SpanMs(50U);
    healthy->flow_stall_accum = SpanMs(160U);
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    // Pre-Assert
    // Act
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
    // [手順] - 全体停止を 100 [ms] と、続けて 200 [ms] の計 300 [ms] 続け、1 台だけに戻してから猶予時間の直前と境界で判定する。
    potr_internal_optional_monotonic_time all_slow_until = until_ms;
    (void)JudgeSuppressed(&ctx, MonoMs(1100U), 0U, &tracked, &until_ms);
    cplat_timespan first_decayed = first->flow_stall_accum;
    cplat_timespan second_decayed = second->flow_stall_accum;
    cplat_timespan healthy_decayed = healthy->flow_stall_accum;
    int both_stopped = JudgeSuppressed(&ctx, MonoMs(1300U), 0U, &tracked, &until_ms);
    cplat_timespan first_end = first->flow_stall_accum;
    int excluded_all_slow = first->flow_excluded + second->flow_excluded;
    potr_internal_optional_monotonic_time_clear(&second->flow_request_expires_at);
    (void)JudgeSuppressed(&ctx, MonoMs(1300U), 0U, &tracked, &until_ms);
    int before_grace = JudgeSuppressed(&ctx, MonoMs(1499U), 0U, &tracked, &until_ms);
    int at_grace = JudgeSuppressed(&ctx, MonoMs(1500U), 0U, &tracked, &until_ms);
    // Assert
    // [確認_正常系] - 全体が遅い間は積算による早い起床を指定しないこと。
    EXPECT_TRUE(SameTime(MonoMs(5000U), all_slow_until));
    EXPECT_EQ(1, both_stopped); // [確認_正常系] - 2 台が止める状態では抑制を続けること。
    // [確認_正常系] - 1 台目の積算が、経過した 100 [ms] だけ減ること。
    EXPECT_TRUE(SameSpan(SpanMs(50U), first_decayed));
    // [確認_正常系] - 2 台目の積算が、0 を下回らないこと。
    EXPECT_TRUE(SameSpan(cplat_timespan_zero(), second_decayed));
    // [確認_正常系] - 健全な受信者の積算も、同じだけ減ること。
    EXPECT_TRUE(SameSpan(SpanMs(60U), healthy_decayed));
    // [確認_正常系] - 続く 200 [ms] で、1 台目の積算が 0 になること。
    EXPECT_TRUE(SameSpan(cplat_timespan_zero(), first_end));
    EXPECT_EQ(0, excluded_all_slow);    // [確認_正常系] - 全体停止中は誰も除外しないこと。
    EXPECT_EQ(1, before_grace);         // [確認_正常系] - 単独停止から 199 [ms] では待つこと。
    EXPECT_EQ(0, at_grace);             // [確認_正常系] - 単独停止から 200 [ms] で再開すること。
    EXPECT_EQ(1, first->flow_excluded); // [確認_正常系] - 残った 1 台だけを除外すること。
    FreeReceivers(&ctx);
}

INSTANTIATE_TEST_SUITE_P(Types, receiverReportAllSlowTest, testing::Values(POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST),
                         [](const testing::TestParamInfo<potr_type> &param_info)
                         { return param_info.param == POTR_TYPE_MULTICAST ? "multicast" : "broadcast"; });

// 除外中の受信者も、抑制要求または REPORT の送出上限が止める状態なら全体停止数に含めることの確認
TEST(receiverReportTest, excluded_receiver_stopping_uses_request_or_report_limit)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態] - 抑制要求、同値上限、後退上限、先の上限、上限なしの 5 条件を用意する。
    struct Case
    {
        uint64_t request;
        int known;
        uint32_t limit;
        uint64_t accum_ms;
    };
    const Case cases[] = {
        {5000U, 0, 0U, 0U}, {0U, 1, 100U, 0U}, {0U, 1, 99U, 0U}, {0U, 1, 101U, 200U}, {0U, 0, 0U, 200U}};
    cplat_timespan actual_accum[5] = {};
    int actual_excluded[5] = {};
    // Pre-Assert
    // Act
    // [手順] - 各条件で別の 1 台を 200 [ms] 止め、積算と除外の有無を記録する。
    for (size_t i = 0U; i < 5U; i++)
    {
        potr_context ctx = {};
        SetupExclusionSender(&ctx, 1U, 10U, 200U);
        ctx.health_timeout = DisabledTime();
        auto *excluded = AddReceiver(&ctx, 1, 1000U, cases[i].request);
        excluded->flow_excluded = 1;
        if (cases[i].known != 0)
        {
            HoldSendLimit(excluded, cases[i].limit, 1000U);
        }
        auto *slow = AddReceiver(&ctx, 1, 1000U, 5000U);
        AddReceiver(&ctx, 1, 1000U, 0U);
        size_t tracked = 0U;
        potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
        FinishReceiving(&ctx, 100U); // [状態] - すべての受信者を、送ったデータの受け取りと処理を終えた状態にする。
        (void)JudgeSuppressed(&ctx, MonoMs(1000U), 100U, &tracked, &until_ms);
        (void)JudgeSuppressed(&ctx, MonoMs(1200U), 100U, &tracked, &until_ms);
        actual_accum[i] = slow->flow_stall_accum;
        actual_excluded[i] = slow->flow_excluded;
        FreeReceivers(&ctx);
    }
    // Assert
    for (size_t i = 0U; i < 5U; i++)
    {
        // [確認_正常系] - 除外中の停止状態に応じた積算であること。(確認 5 回)
        EXPECT_TRUE(SameSpan(SpanMs(cases[i].accum_ms), actual_accum[i]));
        // [確認_正常系] - 除外上限 1 に達しているため新しく除外しないこと。(確認 5 回)
        EXPECT_EQ(0, actual_excluded[i]);
    }
}

// 全員の抑制要求が続く場合と、すでに猶予時間に達した項目がある場合も新しく除外しないことの確認
TEST(receiverReportTest, all_receivers_stopping_never_excludes_even_at_grace)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態] - 全員が抑制要求中で、1 台はすでに猶予時間の積算を持つ。
    auto *first = AddReceiver(&ctx, 1, 1000U, 10000U);
    auto *second = AddReceiver(&ctx, 1, 1000U, 10000U);
    auto *third = AddReceiver(&ctx, 1, 1000U, 10000U);
    first->flow_stall_accum = SpanMs(200U);
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    // Pre-Assert
    // Act
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
    // [手順] - 全員の停止を 50 [ms] 続けて積算を記録し、猶予時間より長い計 2000 [ms] まで続ける。
    (void)JudgeSuppressed(&ctx, MonoMs(1050U), 0U, &tracked, &until_ms);
    cplat_timespan first_decayed = first->flow_stall_accum;
    int suppressed = JudgeSuppressed(&ctx, MonoMs(3000U), 0U, &tracked, &until_ms);
    // Assert
    EXPECT_EQ(1, suppressed); // [確認_正常系] - 全員の停止を受け入れて待つこと。
    // [確認_正常系] - 誰も除外されないこと。
    EXPECT_EQ(0, first->flow_excluded + second->flow_excluded + third->flow_excluded);
    // [確認_正常系] - 到達済みの積算が、経過した 50 [ms] だけ減ること。
    EXPECT_TRUE(SameSpan(SpanMs(150U), first_decayed));
    // [確認_正常系] - 停止が続くと、到達済みの積算が 0 になること。
    EXPECT_TRUE(SameSpan(cplat_timespan_zero(), first->flow_stall_accum));
    // [確認_正常系] - 他の積算を加算しないこと。
    EXPECT_TRUE(SameSpan(cplat_timespan_zero(), second->flow_stall_accum));
    // [確認_正常系] - SameSpan() の戻り値が true であること。
    EXPECT_TRUE(SameSpan(cplat_timespan_zero(), third->flow_stall_accum));
    FreeReceivers(&ctx);
}

// 40 ms 停止と 20 ms 送出を繰り返しても解除直前の停止を失わず、猶予時間で除外することの確認
TEST(receiverReportTest, short_stops_accumulate_using_previous_state)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態] - 3 台中の 1 台だけが短い停止を繰り返す。
    auto *slow = AddReceiver(&ctx, 1, 1000U, 0U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    cplat_timespan accum[5] = {};
    // Pre-Assert
    // Act
    for (uint64_t cycle = 0U; cycle < 5U; cycle++)
    {
        uint64_t start_ms = 1000U + cycle * 60U;
        potr_internal_optional_monotonic_time_set(&slow->flow_request_expires_at, MonoMs(5000));
        (void)JudgeSuppressed(&ctx, MonoMs(start_ms), 0U, &tracked, &until_ms);
        potr_internal_optional_monotonic_time_clear(&slow->flow_request_expires_at);
        (void)JudgeSuppressed(&ctx, MonoMs(start_ms + 40U), 0U, &tracked, &until_ms);
        (void)JudgeSuppressed(&ctx, MonoMs(start_ms + 60U), 0U, &tracked, &until_ms);
        accum[cycle] = slow->flow_stall_accum;
    }
    // [手順] - 5 周期を記録し、6 周期目の猶予時間の境界を確認する。
    potr_internal_optional_monotonic_time_set(&slow->flow_request_expires_at, MonoMs(5000));
    (void)JudgeSuppressed(&ctx, MonoMs(1300U), 0U, &tracked, &until_ms);
    int before_grace = JudgeSuppressed(&ctx, MonoMs(1399U), 0U, &tracked, &until_ms);
    int at_grace = JudgeSuppressed(&ctx, MonoMs(1400U), 0U, &tracked, &until_ms);
    // Assert
    for (size_t cycle = 0U; cycle < 5U; cycle++)
    {
        cplat_timespan expected = SpanMs((cycle + 1U) * (40U - 20U));
        // [確認_正常系 回数=5] - accum[cycle].tv_sec が expected.tv_sec と一致すること。
        EXPECT_EQ(expected.tv_sec, accum[cycle].tv_sec) << cycle;
        // [確認_正常系 回数=5] - accum[cycle].tv_nsec が expected.tv_nsec と一致すること。(1 周期で 20 [ms] ずつ増えることの確認)
        EXPECT_EQ(expected.tv_nsec, accum[cycle].tv_nsec) << cycle;
    }
    EXPECT_EQ(1, before_grace);        // [確認_正常系] - 猶予時間の直前は待つこと。
    EXPECT_EQ(0, at_grace);            // [確認_正常系] - 猶予時間に達した判定で再開すること。
    EXPECT_EQ(1, slow->flow_excluded); // [確認_正常系] - 短い停止の積算で除外すること。
    FreeReceivers(&ctx);
}

// 報告の期限切れで除外を解き、別の受信者を除外でき、同一セッションの再開にも除外を引き継がないことの確認
TEST(receiverReportTest, inactive_exclusion_releases_budget_and_same_session_rejoins)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.health_timeout = SettingMs(1000);
    uint64_t now_ms = 1000U;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に now_ms ミリ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ASSERT_EQ(POTR_OK, AcceptReport(&ctx, 1U, 1U, 10U)); // [状態確認] - 除外する受信者を登録できること。
    // [状態] - 除外中の受信者は時刻 2000 で期限切れ、他の 2 台は活動中とする。
    auto *expired = FindReceiver(&ctx, 1U);
    expired->flow_excluded = 1;
    expired->flow_stall_accum = SpanMs(200U);
    expired->flow_unexclude_pending = 1;
    expired->flow_unexclude_since_at = MonoMs(1000);
    auto *slow = AddReceiver(&ctx, 1, 1900U, 5000U);
    AddReceiver(&ctx, 1, 1900U, 0U);
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    // Pre-Assert
    // Act
    (void)JudgeSuppressed(&ctx, MonoMs(1900U), 0U, &tracked, &until_ms);
    // [手順] - 期限切れを検出し、別の受信者を除外した後、同じセッションの報告を再び受理する。
    (void)potr_internal_receiver_groups_locked(&ctx, MonoMs(2000U));
    int expired_exclusion = expired->flow_excluded;
    cplat_timespan expired_accum = expired->flow_stall_accum;
    cplat_monotonic_time expired_timer = expired->flow_unexclude_since_at;
    int expired_pending = expired->flow_unexclude_pending;
    (void)JudgeSuppressed(&ctx, MonoMs(2100U), 0U, &tracked, &until_ms);
    now_ms = 2101U;
    int accepted = AcceptReport(&ctx, 1U, 1U, 10U);
    // Assert
    EXPECT_EQ(0, expired_exclusion);                             // [確認_正常系] - 期限切れの時点で除外を解くこと。
    EXPECT_TRUE(SameSpan(cplat_timespan_zero(), expired_accum)); // [確認_正常系] - 期限切れの積算が 0 であること。
    EXPECT_EQ(0U, expired_timer);                                // [確認_正常系] - 解除用の開始時刻が 0 であること。
    EXPECT_EQ(0, expired_pending);                               // [確認_正常系] - 解除用の計時が停止していること。
    EXPECT_EQ(1, slow->flow_excluded);    // [確認_正常系] - 空いた除外上限を別の受信者に使えること。
    EXPECT_EQ(POTR_OK, accepted);         // [確認_正常系] - 同一セッションの報告を受理すること。
    EXPECT_EQ(1, expired->active);        // [確認_正常系] - 同じ項目が再び活動中になること。
    EXPECT_EQ(0, expired->flow_excluded); // [確認_正常系] - 再開後は除外していないこと。
    FreeReceivers(&ctx);
}

// 最初の DATA 4 個を失った後も REPORT だけで期限を延ばさず、新しい初期幅から通知へ回復することの確認
TEST(receiverReportTest, unnotified_reports_cannot_extend_initial_stop_lifetime)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.flow_control_config.request_lifetime = SpanMs(1000U);
    ctx.send_window.next_seq = 4U;
    uint64_t now_ms = 1000U;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に now_ms ミリ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態] - 初期 DATA 4 個を送出済みで、相手はセッションを採用していないため上限なしの REPORT を送る。
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    // Pre-Assert
    // Act
    int first_report = AcceptReport(&ctx, 1U, 0U, 0U);
    // [手順] - REPORT を続けても期限で相手なしへ移し、次の REPORT で基準 4 に戻し、追加 DATA と最初の通知を模擬する。
    auto *receiver = FindReceiver(&ctx, 1U);
    int stopped = JudgeSuppressed(&ctx, MonoMs(1000U), 4U, &tracked, &until_ms);
    now_ms = 1999U;
    int ongoing_report = AcceptReport(&ctx, 1U, 0U, 0U);
    int at_expiry = JudgeSuppressed(&ctx, MonoMs(2000U), 4U, &tracked, &until_ms);
    uint64_t no_peer = receiver->flow_send_limit;
    now_ms = 2001U;
    int recovery_report = AcceptReport(&ctx, 1U, 0U, 0U);
    uint64_t recovery_limit = receiver->flow_send_limit;
    potr_internal_optional_monotonic_time recovery_stalled = receiver->flow_limit_stalled_at;
    int reopened = JudgeSuppressed(&ctx, MonoMs(2001U), 4U, &tracked, &until_ms);
    int restopped = JudgeSuppressed(&ctx, MonoMs(2010U), 8U, &tracked, &until_ms);
    potr_internal_optional_monotonic_time new_deadline = until_ms;
    ctx.send_window.next_seq = 8U;
    now_ms = 2011U;
    int notified_report = AcceptReport(&ctx, 1U, 1U, 20U);
    int notified_open = JudgeSuppressed(&ctx, MonoMs(2011U), 8U, &tracked, &until_ms);
    // Assert
    EXPECT_EQ(POTR_OK, first_report);                 // [確認_正常系] - 最初の REPORT を受理すること。
    EXPECT_EQ(1, stopped);                            // [確認_正常系] - 最初の初期幅で止まること。
    EXPECT_EQ(POTR_OK, ongoing_report);               // [確認_正常系] - 停止中の REPORT を受理すること。
    EXPECT_EQ(0, at_expiry);                          // [確認_正常系] - REPORT が続いても有効期限で再開すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_NO_PEER, no_peer); // [確認_正常系] - 相手なしへ移ること。
    EXPECT_EQ(POTR_OK, recovery_report);              // [確認_正常系] - 復帰契機の REPORT を受理すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 4U, recovery_limit); // [確認_正常系] - その時点の通番を基準に戻ること。
    // [確認_正常系] - 復帰時に停止開始時刻を未設定へ戻すこと。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&recovery_stalled));
    EXPECT_EQ(0, reopened);                             // [確認_正常系] - 新しい初期幅で追加の DATA を送れること。
    EXPECT_EQ(1, restopped);                            // [確認_正常系] - 新しい初期幅を使い切ると待つこと。
    EXPECT_TRUE(SameTime(MonoMs(3010U), new_deadline)); // [確認_正常系] - 次の停止開始から新しく有効期限を数えること。
    EXPECT_EQ(POTR_OK, notified_report);                // [確認_正常系] - 相手の採用後の最初の通知を受理すること。
    EXPECT_EQ(0, notified_open);                        // [確認_正常系] - 通知によって停止が解けること。
    FreeReceivers(&ctx);
}

// multicast で、同じ送出上限の受信報告や NACK が届き続ける間は有効期限後も破棄せず止まり続け、
// 何も届かない場合だけ有効期限後に破棄し、破棄後の受信報告で送出上限を保持し直すことの確認
TEST(receiverReportTest, multicast_limit_expiry_uses_last_packet_and_reholds_on_report)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000U;
    uint8_t wire[POTR_PACKET_HEADER_SIZE] = {};
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    // [状態] - multicast 送信者 (有効期限 500 [ms]、除外無効、次の通番 100) を用意する。
    SetupSharedSender(&ctx);
    ctx.flow_control_config.request_lifetime = SpanMs(500U);
    ctx.flow_control_config.excluded_receiver_count = 0U;
    ctx.flow_control_config.excluded_receiver_percent = 0U;
    ctx.health_timeout = SettingMs(10000);
    ctx.send_window.next_seq = 100U;
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 受理時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // Pre-Assert
    // Act
    int ret_first = AcceptReport(&ctx, 1U, 42U, 100U);
    auto *r1 = FindReceiver(&ctx, 1U);
    int sup_initial = JudgeSuppressed(&ctx, MonoMs(1000U), 100U, &tracked, &until_ms);
    // [手順] - 時刻 1000 に送出上限 100 の受信報告を受理し、送出上限 100 で止まることを確認する。
    now_ms = 1300U;
    int ret_same_report = AcceptReport(&ctx, 1U, 42U, 100U);
    int sup_after_same_report = JudgeSuppressed(&ctx, MonoMs(1600U), 100U, &tracked, &until_ms);
    uint64_t limit_after_same_report = r1 != nullptr ? r1->flow_send_limit : 0U;
    // [手順] - 時刻 1300 に同じ送出上限 100 の受信報告を受け、元の有効期限 (1500) を過ぎた時刻 1600 で判定する。
    now_ms = 1700U;
    potr_packet nack = {};
    nack.flags = POTR_FLAG_NACK;
    nack.session_id = 1U;
    int ret_nack = potr_internal_receiver_accept(&ctx, &nack, wire);
    int sup_after_nack = JudgeSuppressed(&ctx, MonoMs(2100U), 100U, &tracked, &until_ms);
    uint64_t limit_after_nack = r1 != nullptr ? r1->flow_send_limit : 0U;
    // [手順] - 時刻 1700 に NACK を受け、時刻 2100 (1700 + 500 = 2200 未満) で判定する。
    int sup_at_expiry = JudgeSuppressed(&ctx, MonoMs(2200U), 100U, &tracked, &until_ms);
    uint64_t limit_at_expiry = r1 != nullptr ? r1->flow_send_limit : 99U;
    int silent_at_expiry = r1 != nullptr ? r1->flow_silent : -1;
    // [手順] - 何も届かないまま時刻 2200 (1700 + 500) に達した時点で判定し、破棄されることを確認する。
    cplat_atomic_store_i32(&ctx.flow_request_pending, 0, CPLAT_MEMORY_ORDER_RELAXED);
    now_ms = 2300U;
    int ret_rehold = AcceptReport(&ctx, 1U, 42U, 100U);
    uint64_t limit_after_rehold = r1 != nullptr ? r1->flow_send_limit : 0U;
    int pending_after_rehold = cplat_atomic_load_i32(&ctx.flow_request_pending, CPLAT_MEMORY_ORDER_RELAXED);
    int sup_after_rehold = JudgeSuppressed(&ctx, MonoMs(2300U), 100U, &tracked, &until_ms);
    // [手順] - 破棄後の時刻 2300 に送出上限 100 の受信報告を受け、保持し直して再び止まることを確認する。
    now_ms = 2350U;
    // [手順] - 保持し直した後に古い値 95 を無視し、先へ進んだ値 120 で更新することを確認する。
    int ret_older = AcceptReport(&ctx, 1U, 42U, 95U);
    uint64_t limit_after_older = r1 != nullptr ? r1->flow_send_limit : 0U;
    now_ms = 2360U;
    int ret_advance = AcceptReport(&ctx, 1U, 42U, 120U);
    uint64_t limit_after_advance = r1 != nullptr ? r1->flow_send_limit : 0U;
    // Assert
    EXPECT_EQ(POTR_OK, ret_first);       // [確認_正常系] - 初回受信報告を受理すること。
    EXPECT_EQ(1, sup_initial);           // [確認_正常系] - 送出上限 100 で止まること。
    EXPECT_EQ(POTR_OK, ret_same_report); // [確認_正常系] - 同じ送出上限の受信報告を受理すること。
    // [確認_正常系] - 同じ送出上限の受信報告が届き続ける間は有効期限後も止まり続けること。
    EXPECT_EQ(1, sup_after_same_report);
    // [確認_正常系] - 同じ送出上限の受信報告で送出上限が破棄されないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 100U, limit_after_same_report);
    EXPECT_EQ(POTR_OK, ret_nack); // [確認_正常系] - NACK を受理すること。
    EXPECT_EQ(1, sup_after_nack); // [確認_正常系] - NACK が届いている間も有効期限後も止まり続けること。
    // [確認_正常系] - NACK で送出上限が破棄されないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 100U, limit_after_nack);
    EXPECT_EQ(0, sup_at_expiry);    // [確認_正常系] - 何も届かない場合は有効期限の後に止まらなくなること。
    EXPECT_EQ(0U, limit_at_expiry); // [確認_正常系] - 有効期限の後に送出上限を破棄 (0) すること。
    EXPECT_EQ(1, silent_at_expiry); // [確認_正常系] - 何も届かなくなった相手として記録すること。
    EXPECT_EQ(POTR_OK, ret_rehold); // [確認_正常系] - 破棄後の受信報告を受理すること。
    // [確認_正常系] - 破棄後の受信報告で送出上限 100 を保持し直すこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 100U, limit_after_rehold);
    EXPECT_EQ(1, pending_after_rehold); // [確認_正常系] - 保持し直しで flow_request_pending を 1 にすること。
    EXPECT_EQ(1, sup_after_rehold);     // [確認_正常系] - 保持し直した送出上限 100 で再び止まること。
    EXPECT_EQ(POTR_OK, ret_older);      // [確認_正常系] - 古い値の受信報告を受理すること。
    // [確認_正常系] - 保持中は古い値 95 で上書きしないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 100U, limit_after_older);
    EXPECT_EQ(POTR_OK, ret_advance); // [確認_正常系] - 先へ進んだ値の受信報告を受理すること。
    // [確認_正常系] - 保持中に先へ進んだ値 120 で更新すること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 120U, limit_after_advance);
    // Cleanup
    FreeReceivers(&ctx);
}

// DATA 未送出の unicast も最初の受信報告から期限を数え、更新通知で延長しないことの確認
TEST(receiverReportTest, unicast_never_sent_clamps_from_first_report)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000U;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.global.window_size = 256U;
    ctx.role = POTR_ROLE_SENDER;
    ctx.flow_control_config.request_lifetime = SpanMs(500U);
    ctx.send_window.next_seq = 10U;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 10U, CPLAT_MEMORY_ORDER_RELAXED);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に now_ms ミリ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態] - 未通知で DATA を一度も送っていない unicast の通知時刻を制御する。
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    // Pre-Assert
    // Act
    int first = AcceptReport(&ctx, 1U, 1U, 50U);
    now_ms = 1400U;
    int updated = AcceptReport(&ctx, 1U, 1U, 100U);
    ASSERT_NE(nullptr, ctx.receivers); // [状態確認] - ctx.receivers が nullptr 以外であること。
    // [手順] - 初回と 400 [ms] 後の更新報告を受理し、499 [ms] と 500 [ms] で判定する。
    (void)JudgeSuppressed(&ctx, MonoMs(1499U), 10U, &tracked, &until_ms);
    uint64_t before = ctx.receivers->flow_send_limit;
    (void)JudgeSuppressed(&ctx, MonoMs(1500U), 10U, &tracked, &until_ms);
    // Assert
    EXPECT_EQ(POTR_OK, first); // [確認_正常系] - first が POTR_OK であること。(初回の報告を受理することの確認)
    // [確認_正常系] - updated が POTR_OK であること。(上限を進める報告を受理することの確認)
    EXPECT_EQ(POTR_OK, updated);
    // [確認_正常系] - ctx.receivers->flow_first_limit_at が 1000U であること。(起点を更新報告で延ばさないことの確認)
    EXPECT_TRUE(SameTime(MonoMs(1000U), ctx.receivers->flow_first_limit_at));
    // [確認_正常系] - before が POTR_FLOW_SEND_LIMIT_HELD | 100U であること。(期限直前では大きい許可を保持することの確認)
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 100U, before);
    // [確認_正常系] - ctx.receivers->flow_send_limit が POTR_FLOW_SEND_LIMIT_HELD | 14U であること。(最初の報告から期限に達した時点で残り 4 に縮めることの確認)
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 14U, ctx.receivers->flow_send_limit);
    // Cleanup
    FreeReceivers(&ctx);
}

namespace
{
const uint8_t kSuppressState = (uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS;
const uint8_t kResumeState = (uint8_t)POTR_FLOW_CONTROL_STATE_RESUME;
const uint8_t kReasonCapacity = (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY;
const uint8_t kReasonTrace = (uint8_t)POTR_FLOW_CONTROL_REASON_TRACE;
const uint8_t kReasonNoSendLimit = (uint8_t)POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT;
const uint8_t kReasonBoth = (uint8_t)(POTR_FLOW_CONTROL_REASON_CAPACITY | POTR_FLOW_CONTROL_REASON_TRACE);
const uint8_t kReasonTraceWithoutLimit =
    (uint8_t)(POTR_FLOW_CONTROL_REASON_TRACE | POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT);
} // namespace

// 送出上限を運ばない要求で保持中の送出上限を変えず、送出上限を保持していない受信者は未通知とし、相手なしからの復帰では問い合わせを送出することの確認
TEST(receiverReportTest, request_without_send_limit_keeps_limit_or_restarts_unnotified)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint64_t now_ms = 1000U;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.global.window_size = 256U;
    ctx.role = POTR_ROLE_SENDER;
    ctx.flow_control_config.request_lifetime = SpanMs(500U);
    ctx.send_window.next_seq = 10U;
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 10U, CPLAT_MEMORY_ORDER_RELAXED);
    // [状態] - 片方向 unicast の送信者で、受信者は未登録、次の通番 10 を基準とする未通知の状態にする。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 受理の時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 相手なしからの復帰で、問い合わせを 1 回だけ送出すること。
    EXPECT_CALL(mock_porter, potr_internal_flow_control_send_query(&ctx, nullptr)).Times(1);
    // Act
    int ret_first = AcceptFlowControlWithReasons(&ctx, 1U, kSuppressState, 0U, kReasonTraceWithoutLimit);
    potr_internal_receiver *receiver = ctx.receivers;
    ASSERT_NE(nullptr, receiver); // [状態確認] - 受信者 1 が登録されること。
    uint64_t limit_first = receiver->flow_send_limit;
    uint8_t reasons_first = receiver->flow_request_reasons;
    // [手順] - 新しい受信者の最初のパケットとして、時刻 1000 に送出上限を運ばない要求を受理する。
    now_ms = 1100U;
    int ret_resume = AcceptFlowControlWithReasons(&ctx, 1U, kResumeState, 14U, 0U);
    now_ms = 1200U;
    int ret_second = AcceptFlowControlWithReasons(&ctx, 1U, kSuppressState, 0U, kReasonTraceWithoutLimit);
    uint64_t limit_second = receiver->flow_send_limit;
    cplat_monotonic_time received_second = receiver->flow_limit_received_at;
    potr_internal_optional_monotonic_time expires_second = receiver->flow_request_expires_at;
    // [手順] - 時刻 1100 に送出上限 14 の解除、1200 に送出上限を運ばない要求を受理する。
    receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_NO_PEER;
    // [手順] - 相手なしになった受信者から、次の通番が 40 の時点で、送出上限を運ばない要求を受理する。
    ctx.send_window.next_seq = 40U;
    now_ms = 5000U;
    int ret_recovered = AcceptFlowControlWithReasons(&ctx, 1U, kSuppressState, 0U, kReasonTraceWithoutLimit);
    // Assert
    EXPECT_EQ(POTR_OK, ret_first); // [確認_正常系] - 送出上限を運ばない要求を受理すること。
    // [確認_正常系] - 次の通番 10 を基準とする未通知から始まること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 10U, limit_first);
    EXPECT_EQ(kReasonTraceWithoutLimit, reasons_first); // [確認_正常系] - 理由の組を保持すること。
    EXPECT_EQ(POTR_OK, ret_resume);                     // [確認_正常系] - 解除を受理すること。
    EXPECT_EQ(POTR_OK, ret_second);                     // [確認_正常系] - 2 回目の要求を受理すること。
    // [確認_正常系] - 保持中の送出上限 14 が変わらないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 14U, limit_second);
    // [確認_正常系] - 送出上限を受けた時刻が 1100 のままであること。
    EXPECT_TRUE(SameTime(MonoMs(1100U), received_second));
    // [確認_正常系] - 要求の期限が 1200 + 500 であること。
    EXPECT_TRUE(SameTime(MonoMs(1700U), expires_second));
    EXPECT_EQ(POTR_OK, ret_recovered); // [確認_正常系] - 相手なしになった受信者の要求を受理すること。
    // [確認_正常系] - 次の通番 40 を基準とする未通知へ戻ること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED | 40U, receiver->flow_send_limit);
    // Cleanup
    FreeReceivers(&ctx);
}

// 理由と送出上限の組み合わせが意味を持たないパケットを POTR_ERR_PROTOCOL で破棄し、要求、理由の組、送出上限を変えないことの確認
// potr-req: id=POTR-TRACE-FUNC-053; uuid=14f3f632-2d03-4a88-be1e-d2765e089c92
TEST(receiverReportTest, invalid_reasons_are_rejected_without_changing_state)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    struct Case
    {
        uint32_t send_limit;
        uint8_t state;
        uint8_t reasons;
        uint8_t padding[2]; // 構造体の末尾を 4 バイト境界にそろえるためのパディング
    };
    const Case cases[] = {
        {9U, kSuppressState, 0U, {}},                       // 理由のない要求
        {0U, kSuppressState, kReasonNoSendLimit, {}},       // 送出上限を運ばない印だけの要求
        {0U, kSuppressState, 0x81U, {}},                    // 容量と、送出上限を運ばない印の両方がある要求
        {9U, kSuppressState, kReasonTraceWithoutLimit, {}}, // 送出上限を運ばない印と、0 でない送出上限がある要求
        {9U, kSuppressState, 0x41U, {}},                    // 定義していないビットがある要求
        {9U, kResumeState, kReasonTrace, {}},               // 理由が残っている解除
        {9U, kResumeState, kReasonNoSendLimit, {}},         // 送出上限を運ばない印と、0 でない送出上限がある解除
    };
    const size_t case_count = CPLAT_COUNTOF(cases);
    potr_context ctx = {};
    uint64_t now_ms = 1000U;
    int actual_rets[CPLAT_COUNTOF(cases)] = {};
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.role = POTR_ROLE_SENDER;
    ctx.flow_control_config.request_lifetime = SpanMs(500U);
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 受理の時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態確認] - 時刻 1000 に、受信者 1 の要求 (理由は容量、送出上限 50) を受理すること。
    ASSERT_EQ(POTR_OK, AcceptFlowControlWithReasons(&ctx, 1U, kSuppressState, 50U, kReasonCapacity));
    now_ms = 1100U;
    // Pre-Assert
    // Act
    // [手順] - 時刻 1100 に、同じ受信者から、組み合わせが意味を持たない 7 種類のパケットを受ける。
    for (size_t i = 0U; i < case_count; i++)
    {
        actual_rets[i] = AcceptFlowControlWithReasons(&ctx, 1U, cases[i].state, cases[i].send_limit, cases[i].reasons);
    }
    // Assert
    for (size_t i = 0U; i < case_count; i++)
    {
        // [確認_異常系] - POTR_ERR_PROTOCOL で破棄すること。(確認 7 回)
        EXPECT_EQ(POTR_ERR_PROTOCOL, actual_rets[i]);
    }
    ASSERT_NE(nullptr, ctx.receivers); // [確認_異常系] - 受信者 1 の記録があること。
    // [確認_異常系] - 要求の期限が 1500 のままであること。
    EXPECT_TRUE(SameTime(MonoMs(1500U), ctx.receivers->flow_request_expires_at));
    EXPECT_EQ(kReasonCapacity, ctx.receivers->flow_request_reasons); // [確認_異常系] - 理由の組が変わらないこと。
    // [確認_異常系] - 送出上限が変わらないこと。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 50U, ctx.receivers->flow_send_limit);
    // [確認_異常系] - 送出上限を受けた時刻が変わらないこと。
    EXPECT_TRUE(SameTime(MonoMs(1000U), ctx.receivers->flow_limit_received_at));
    // Cleanup
    FreeReceivers(&ctx);
}

// 解除と期限の経過で要求を取り消すとき、理由の組も 0 へ戻すことの確認
// potr-req: id=POTR-TRACE-FUNC-061; uuid=4407788d-17e5-46ef-a665-e0c329509b3a
TEST(receiverReportTest, request_cancellation_clears_reasons)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const potr_type types[2] = {POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST};
    uint64_t now_ms = 1000U;
    uint8_t reasons_held[2] = {};
    uint8_t reasons_resumed[2] = {};
    uint8_t reasons_expired[2] = {};
    int is_set_expired[2] = {};
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = MonoMs(now_ms);
                return CPLAT_OK;
            }); // [状態] - 受理の時刻を制御する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態] - 片方向 unicast と multicast の 2 種別の送信者を用意する。
    // Pre-Assert
    // Act
    for (size_t i = 0U; i < 2U; i++)
    {
        potr_context ctx = {};
        size_t tracked = 0U;
        potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
        SetupExclusionSender(&ctx, 1U, 10U, 200U);
        ctx.service.type = types[i];
        now_ms = 1000U;
        (void)AcceptFlowControlWithReasons(&ctx, 1U, kSuppressState, 50U, kReasonBoth);
        potr_internal_receiver *receiver = FindReceiver(&ctx, 1U);
        ASSERT_NE(nullptr, receiver); // [状態確認] - 受信者 1 が登録されること。
        reasons_held[i] = receiver->flow_request_reasons;
        (void)AcceptFlowControlWithReasons(&ctx, 1U, kResumeState, 50U, 0U);
        reasons_resumed[i] = receiver->flow_request_reasons;
        // [手順] - 時刻 1000 に、容量と通信記録を理由とする要求と、解除を受理する。
        (void)AcceptFlowControlWithReasons(&ctx, 1U, kSuppressState, 50U, kReasonTrace);
        (void)JudgeSuppressed(&ctx, MonoMs(1300U), 0U, &tracked, &until_ms);
        reasons_expired[i] = receiver->flow_request_reasons;
        is_set_expired[i] = potr_internal_optional_monotonic_time_is_set(&receiver->flow_request_expires_at);
        // [手順] - 時刻 1000 に通信記録だけを理由とする要求を受理し、有効期限 300 [ms] が経過した時刻 1300 に判定する。
        FreeReceivers(&ctx);
    }
    // Assert
    for (size_t i = 0U; i < 2U; i++)
    {
        EXPECT_EQ(kReasonBoth, reasons_held[i]); // [確認_正常系] - 受理した理由の組を保持すること。(確認 2 回)
        EXPECT_EQ(0U, reasons_resumed[i]);       // [確認_正常系] - 解除で理由の組が 0 へ戻ること。(確認 2 回)
        EXPECT_EQ(0U, reasons_expired[i]);       // [確認_正常系] - 期限の経過で理由の組が 0 へ戻ること。(確認 2 回)
        EXPECT_EQ(0, is_set_expired[i]);         // [確認_正常系] - 期限の経過で要求なしへ戻ること。(確認 2 回)
    }
}

// 理由が通信記録だけの要求で止まっている間は、送出上限に達していても積算を据え置いて除外せず、理由に容量が加わると積算を再開することの確認
// potr-req: id=POTR-TRACE-FUNC-057; uuid=9b22636c-f5eb-410f-b8c6-f6c10b2610b6
TEST(receiverReportTest, trace_only_request_holds_accumulation_and_never_excludes)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const int limit_reached[2] = {0, 1};
    int suppressed_held[2] = {};
    int suppressed_at_grace[2] = {};
    int suppressed_capacity[2] = {};
    int excluded_held[2] = {};
    int excluded_at_grace[2] = {};
    int excluded_capacity[2] = {};
    cplat_timespan accum_before[2] = {};
    cplat_timespan accum_held[2] = {};
    cplat_timespan accum_resumed[2] = {};
    potr_internal_optional_monotonic_time until_held[2] = {};
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態] - 活動中 3 台のうち 1 台が要求中で、その受信者が送出上限に達していない場合と達している場合の 2 条件を用意する。
    // Pre-Assert
    // Act
    for (size_t i = 0U; i < 2U; i++)
    {
        potr_context ctx = {};
        size_t tracked = 0U;
        potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
        SetupExclusionSender(&ctx, 1U, 10U, 200U);
        ctx.health_timeout = DisabledTime();
        ctx.flow_control_config.request_lifetime = SpanMs(100000U);
        potr_internal_receiver *slow = AddReceiver(&ctx, 1, 1000U, 100000U);
        AddReceiver(&ctx, 1, 1000U, 0U);
        AddReceiver(&ctx, 1, 1000U, 0U);
        if (limit_reached[i] != 0)
        {
            HoldSendLimit(slow, 0U, 1000U);
        }
        slow->flow_request_reasons = kReasonCapacity;
        (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
        (void)JudgeSuppressed(&ctx, MonoMs(1100U), 0U, &tracked, &until_ms);
        slow->flow_request_reasons = kReasonTrace;
        (void)JudgeSuppressed(&ctx, MonoMs(1100U), 0U, &tracked, &until_ms);
        accum_before[i] = slow->flow_stall_accum;
        until_held[i] = until_ms;
        // [手順] - 容量の要求で 100 [ms] 積算した後、理由を通信記録だけに変える。
        suppressed_held[i] = JudgeSuppressed(&ctx, MonoMs(2100U), 0U, &tracked, &until_ms);
        accum_held[i] = slow->flow_stall_accum;
        excluded_held[i] = slow->flow_excluded;
        // [手順] - 通信記録だけの要求を 1000 [ms] (猶予時間 200 [ms] の 5 倍) 続ける。
        slow->flow_request_reasons = kReasonBoth;
        (void)JudgeSuppressed(&ctx, MonoMs(2100U), 0U, &tracked, &until_ms);
        (void)JudgeSuppressed(&ctx, MonoMs(2199U), 0U, &tracked, &until_ms);
        accum_resumed[i] = slow->flow_stall_accum;
        // [手順] - 理由に容量を加えて 99 [ms] 続ける。
        slow->flow_request_reasons = kReasonTrace;
        suppressed_at_grace[i] = JudgeSuppressed(&ctx, MonoMs(2200U), 0U, &tracked, &until_ms);
        excluded_at_grace[i] = slow->flow_excluded;
        // [手順] - 積算が猶予時間に達した時点で、理由を通信記録だけに戻す。
        slow->flow_request_reasons = kReasonCapacity;
        suppressed_capacity[i] = JudgeSuppressed(&ctx, MonoMs(2200U), 0U, &tracked, &until_ms);
        excluded_capacity[i] = slow->flow_excluded;
        // [手順] - 同じ時刻に、理由を容量だけに変える。
        FreeReceivers(&ctx);
    }
    // Assert
    for (size_t i = 0U; i < 2U; i++)
    {
        // [確認_正常系] - 容量の要求の間に 100 [ms] 積算すること。(確認 2 回)
        EXPECT_TRUE(SameSpan(SpanMs(100U), accum_before[i]));
        // [確認_正常系] - 通信記録だけの要求の間は、積算による早い起床を指定しないこと。(確認 2 回)
        EXPECT_TRUE(SameTime(MonoMs(100000U), until_held[i]));
        EXPECT_EQ(1, suppressed_held[i]); // [確認_正常系] - 通信記録だけの要求でも送出を止めること。(確認 2 回)
        // [確認_正常系] - 通信記録だけの要求の間は、積算を加算も減算もしないこと。(確認 2 回)
        EXPECT_TRUE(SameSpan(SpanMs(100U), accum_held[i]));
        EXPECT_EQ(0, excluded_held[i]); // [確認_正常系] - 通信記録だけの要求の間は除外しないこと。(確認 2 回)
        // [確認_正常系] - 理由に容量が加わると、積算を再開すること。(確認 2 回)
        EXPECT_TRUE(SameSpan(SpanMs(199U), accum_resumed[i]));
        // [確認_正常系] - 積算が猶予時間に達していても、理由が通信記録だけなら除外しないこと。(確認 2 回)
        EXPECT_EQ(0, excluded_at_grace[i]);
        EXPECT_EQ(1, suppressed_at_grace[i]); // [確認_正常系] - 除外しない間は送出を止めること。(確認 2 回)
        EXPECT_EQ(1, excluded_capacity[i]);   // [確認_正常系] - 理由が容量になると除外すること。(確認 2 回)
        EXPECT_EQ(0, suppressed_capacity[i]); // [確認_正常系] - 除外によって送出を再開すること。(確認 2 回)
    }
}

// 理由が通信記録だけの要求で止まっている受信者を、除外中の受信者も含めて「全体が遅い間」の判定の数に含めないことの確認
// potr-req: id=POTR-TRACE-FUNC-057; uuid=9b22636c-f5eb-410f-b8c6-f6c10b2610b6
TEST(receiverReportTest, trace_only_receivers_are_not_counted_as_all_slow)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    const uint8_t excluded_reasons[2] = {kReasonTrace, kReasonBoth};
    cplat_timespan accum_with_excluded[2] = {};
    potr_context ctx = {};
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.health_timeout = DisabledTime();
    ctx.flow_control_config.request_lifetime = SpanMs(100000U);
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態] - 活動中 4 台 (除外上限 1) で、1 台は容量、2 台は通信記録だけを理由に止まり、そのうち 1 台は送出上限にも達している状態にする。
    potr_internal_receiver *slow = AddReceiver(&ctx, 1, 1000U, 100000U);
    potr_internal_receiver *tracing = AddReceiver(&ctx, 1, 1000U, 100000U);
    potr_internal_receiver *tracing_at_limit = AddReceiver(&ctx, 1, 1000U, 100000U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    slow->flow_request_reasons = kReasonCapacity;
    tracing->flow_request_reasons = kReasonTrace;
    tracing_at_limit->flow_request_reasons = kReasonTraceWithoutLimit;
    HoldSendLimit(tracing_at_limit, 0U, 1000U);
    // Pre-Assert
    // Act
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
    potr_internal_optional_monotonic_time until_first = until_ms;
    (void)JudgeSuppressed(&ctx, MonoMs(1199U), 0U, &tracked, &until_ms);
    int excluded_before = slow->flow_excluded;
    int suppressed_at_grace = JudgeSuppressed(&ctx, MonoMs(1200U), 0U, &tracked, &until_ms);
    int excluded_at_grace = slow->flow_excluded;
    int excluded_tracing = tracing->flow_excluded + tracing_at_limit->flow_excluded;
    // [手順] - 猶予時間 200 [ms] の直前と、ちょうどの時刻に判定する。
    FreeReceivers(&ctx);
    // [手順] - 除外中の受信者の要求の理由が、通信記録だけの場合と容量を含む場合のそれぞれで、別の 1 台を容量の要求で 100 [ms] 止める。
    for (size_t i = 0U; i < 2U; i++)
    {
        ctx = {};
        SetupExclusionSender(&ctx, 1U, 10U, 200U);
        ctx.health_timeout = DisabledTime();
        potr_internal_receiver *excluded = AddReceiver(&ctx, 1, 1000U, 100000U);
        potr_internal_receiver *counted = AddReceiver(&ctx, 1, 1000U, 100000U);
        AddReceiver(&ctx, 1, 1000U, 0U);
        excluded->flow_excluded = 1;
        excluded->flow_request_reasons = excluded_reasons[i];
        counted->flow_request_reasons = kReasonCapacity;
        (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
        (void)JudgeSuppressed(&ctx, MonoMs(1100U), 0U, &tracked, &until_ms);
        accum_with_excluded[i] = counted->flow_stall_accum;
        FreeReceivers(&ctx);
    }
    // Assert
    // [確認_正常系] - 容量で止まっている受信者の積算が猶予時間に達する時刻 1200 を、次の判定の時刻に含めること。
    EXPECT_TRUE(SameTime(MonoMs(1200U), until_first));
    EXPECT_EQ(0, excluded_before);     // [確認_正常系] - 猶予時間未満では除外しないこと。
    EXPECT_EQ(1, excluded_at_grace);   // [確認_正常系] - 猶予時間に達した時点で、容量の受信者を除外すること。
    EXPECT_EQ(0, excluded_tracing);    // [確認_正常系] - 通信記録だけの受信者は除外しないこと。
    EXPECT_EQ(1, suppressed_at_grace); // [確認_正常系] - 通信記録だけの受信者の要求によって、送出を止め続けること。
    // [確認_正常系] - 除外中の受信者の理由が通信記録だけなら、全体が遅いと判定せず 100 [ms] 積算すること。
    EXPECT_TRUE(SameSpan(SpanMs(100U), accum_with_excluded[0]));
    // [確認_正常系] - 除外中の受信者の理由に容量を含むなら、従来どおり全体が遅いと判定して積算しないこと。
    EXPECT_TRUE(SameSpan(cplat_timespan_zero(), accum_with_excluded[1]));
}

// 理由に容量を含む要求では、通信記録の理由が加わっていても、従来と同じ時間で除外することの確認
// potr-req: id=POTR-TRACE-FUNC-058; uuid=04acb995-fe4b-4be0-9b9d-afc181294cff
TEST(receiverReportTest, request_including_capacity_accumulates_and_excludes)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    SetupExclusionSender(&ctx, 1U, 10U, 200U);
    ctx.health_timeout = DisabledTime();
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    // [状態] - 活動中 2 台のうち 1 台が、容量と通信記録の両方を理由に止まっている状態にする。
    potr_internal_receiver *slow = AddReceiver(&ctx, 1, 1000U, 100000U);
    AddReceiver(&ctx, 1, 1000U, 0U);
    slow->flow_request_reasons = kReasonBoth;
    // Pre-Assert
    // Act
    (void)JudgeSuppressed(&ctx, MonoMs(1000U), 0U, &tracked, &until_ms);
    // [手順] - 猶予時間 200 [ms] の直前と、ちょうどの時刻に判定する。
    int before_grace = JudgeSuppressed(&ctx, MonoMs(1199U), 0U, &tracked, &until_ms);
    int at_grace = JudgeSuppressed(&ctx, MonoMs(1200U), 0U, &tracked, &until_ms);
    // Assert
    EXPECT_EQ(1, before_grace);        // [確認_正常系] - 猶予時間未満では送出を止めること。
    EXPECT_EQ(0, at_grace);            // [確認_正常系] - 猶予時間に達した時点で送出を再開すること。
    EXPECT_EQ(1, slow->flow_excluded); // [確認_正常系] - 容量を含む理由の受信者を除外すること。
    // Cleanup
    FreeReceivers(&ctx);
}

// 活動中から外した受信者の送出上限と抑制の要求を破棄し、残りの受信者だけで送出を判定し、受信報告が届けば活動中に戻すことの確認
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST(receiverReportTest, retired_receiver_no_longer_limits_sending_until_it_reports)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until_ms = potr_internal_optional_monotonic_time_none();
    SetupSharedSender(&ctx);
    ctx.send_window.next_seq = 100U;

    // [状態] - 単調時刻を 1000 [ms] とするように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(DoAll(SetArgPointee<0>(MonoMs(1000U)), Return(CPLAT_OK)));

    // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault(Return());
    AcceptReport(&ctx, 1U, 42U, 120U);
    AcceptReport(&ctx, 2U, 42U, 160U);
    AcceptFlowControl(&ctx, 1U, (uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS, 100U);
    AcceptReport(&ctx, 3U, 42U, 200U);

    // [状態] - 受信者 1 (送出上限 100、抑制の要求が有効) と、受信者 2 と 3 を用意する。
    potr_internal_receiver *retired = FindReceiver(&ctx, 1U);
    potr_internal_receiver *excluded = FindReceiver(&ctx, 3U);
    excluded->flow_excluded = 1; // [状態] - 受信者 3 を、除外中とする。
    const int notified_before = retired->delivery.is_notified;

    // Pre-Assert
    // Act
    const int suppressed_before = JudgeSuppressed(&ctx, MonoMs(1000U), 100U, &tracked, &until_ms);
    potr_internal_receiver_retire_locked(&ctx, retired, MonoMs(1100U));
    potr_internal_receiver_retire_locked(&ctx, excluded, MonoMs(1100U));
    const int suppressed_after = JudgeSuppressed(&ctx, MonoMs(1100U), 100U, &tracked, &until_ms);
    const potr_internal_receiver retired_state = *retired;
    const uint64_t other_limit = FindReceiver(&ctx, 2U)->flow_send_limit;
    const int excluded_after = excluded->flow_excluded;

    // [手順] - 受信者 1 と 3 を活動中から外し、前後で、次の通番 100 の送出を止めるかを判定する。
    AcceptReport(&ctx, 1U, 42U, 130U); // [手順] - 受信者 1 の受信報告を受理する。

    // Assert
    EXPECT_EQ(1, notified_before);                     // [確認_正常系] - 外す前は、受信者 1 が範囲を知らせていること。
    EXPECT_EQ(1, suppressed_before);                   // [確認_正常系] - 外す前は、送出を止めること。
    EXPECT_EQ(0, suppressed_after);                    // [確認_正常系] - 外した後は、送出を止めないこと。
    EXPECT_EQ(0, retired_state.active);                // [確認_正常系] - 受信者 1 が活動中でなくなること。
    EXPECT_EQ(0, retired_state.delivery.is_notified);  // [確認_正常系] - 受信者 1 が範囲を知らせた記録を消すこと。
    EXPECT_EQ(0U, retired_state.flow_send_limit);      // [確認_正常系] - 受信者 1 の送出上限を破棄すること。
    EXPECT_EQ(0U, retired_state.flow_request_reasons); // [確認_正常系] - 受信者 1 の要求の理由を消すこと。

    // [確認_正常系] - 受信者 1 が離脱した時刻を 1100 [ms] とすること。
    EXPECT_TRUE(SameTime(MonoMs(1100U), retired_state.retired_at));
    // [確認_正常系] - 残った受信者 2 の送出上限を保持したままであること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | 160U, other_limit);
    EXPECT_EQ(0, excluded_after);  // [確認_正常系] - 受信者 3 の除外を解くこと。
    EXPECT_EQ(1, retired->active); // [確認_正常系] - 受信報告を受けた受信者 1 が、活動中に戻ること。

    // Cleanup
    FreeReceivers(&ctx);
}
