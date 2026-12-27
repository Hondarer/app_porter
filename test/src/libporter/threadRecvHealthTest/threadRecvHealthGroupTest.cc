/**
 *******************************************************************************
 *  @file           threadRecvHealthGroupTest.cc
 *  @brief          GROUP の相手の監視の期限について、接続中でない相手の解放と、未送信の DATA の扱いを検証します。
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
#include <ostream>
#include <string>

using namespace testing;

namespace
{

/** 監視の期限 [ms]。 */
constexpr int64_t kTimeoutMs = 1000;

/** 監視の起点の時刻 [ms]。 */
constexpr int64_t kOriginMs = 5000;

/** ピアが破棄の世代として持つ初期値。 */
constexpr uint64_t kDropEpoch = 10U;

/** ミリ秒単位の値を単調時刻へ変換します。 */
cplat_monotonic_time monotonicMs(int64_t milliseconds)
{
    return cplat_monotonic_time{milliseconds / 1000, (milliseconds % 1000) * 1000000};
}

/** 期限切れの扱いを確かめる認証の方式。 */
struct AuthCase
{
    const char *name;
    potr_auth auth;
    int _pad;
};

void PrintTo(const AuthCase &, std::ostream *);
void PrintTo(const AuthCase &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", auth: " << static_cast<int>(p.auth);
}

} // namespace

class threadRecvHealthGroupTest : public Test
{
  protected:
    // [サブ手順 名前=threadRecvHealthGroupTest.SetUp]
    void SetUp() override
    {
        now = monotonicMs(kOriginMs);
        ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
        ctx.service.auth = POTR_AUTH_PSK;
        ctx.is_multi_peer = 1;
        ctx.peers = &peer;
        ctx.max_peers = 1;
        ctx.n_peers = 1;
        ctx.certificate_mutex = reinterpret_cast<cplat_local_lock *>(0x200);
        ctx.health_timeout.control = POTR_TIME_CONTROL_VALUE;
        ctx.health_timeout.value = cplat_timespan{kTimeoutMs / 1000, 0};
        peer.peer_id = 9U;
        peer.active = 1;
        peer.member_id = 3U;
        peer.recv_allocated = 1;
        peer.peer_session_known = 1;
        peer.peer_session_id = 42U;
        peer.peer_session_ts = cplat_utc_time{2000, 0};
        peer.replay_window.highest = potr_internal_u128{0U, 77U};
        peer.send_drop_epoch = kDropEpoch;
        potr_internal_optional_monotonic_time_set(&peer.last_recv_at, monotonicMs(kOriginMs));
        // [状態] - 監視の期限が 1 秒で、5 秒の時点を最後の受信とする、接続中でない範囲の端局 (ピア ID 9) を 1 つ持つ GROUP を用意する。

        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = now;
                    return CPLAT_OK;
                }); // [状態] - cplat_monotonic_time_now() から、テストが進める時刻を返すように既定動作を設定する。
        // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
            .WillByDefault(Return(CPLAT_OK));
        ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
            .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から何もせずに戻るように既定動作を設定する。
    }
    // [サブ手順終了]

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    cplat_monotonic_time now = {};
};

// 欠番による切断の後に受信がない範囲の端局を、最後の受信から監視の期限で解放することの確認
// [サブ手順参照 名前=threadRecvHealthGroupTest.SetUp]
TEST_F(threadRecvHealthGroupTest, range_peer_not_connected_is_released_on_timeout)
{
    // Arrange

    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_peer_free(_, _))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_peer_free() が呼び出されないこと。

    // Act
    now = monotonicMs(kOriginMs + kTimeoutMs - 1);
    thread_recv_health_check_peers(&ctx); // [手順] - 期限の 1 ミリ秒前に、監視の期限を判定する。

    // Assert

    // Pre-Assert_2
    // [Pre-Assert確認_正常系] - potr_internal_group_record_released_session() が期限切れ、メンバー ID 3、セッション 42 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_group_record_released_session(&ctx, POTR_INTERNAL_RELEASED_EXPIRED, 3U, 42U,
                                                                         &peer.peer_session_ts, _, _))
        .Times(1);
    // [Pre-Assert確認_正常系] - potr_internal_peer_free() がピア ID 9 のピアを指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(&ctx, &peer))
        .Times(1);

    // Act_2
    now = monotonicMs(kOriginMs + kTimeoutMs);
    thread_recv_health_check_peers(&ctx); // [手順] - 期限に達した時点で、監視の期限を判定する。

    // Assert_2
    // [確認_正常系] - peer.send_drop_epoch が 11 であること。(未送信の DATA を捨てることの確認)
    EXPECT_EQ(kDropEpoch + 1U, peer.send_drop_epoch);
}

// unicast_bidir_n1 では、接続中でないピアを、これまでどおり監視の期限の対象としないことの確認
// [サブ手順参照 名前=threadRecvHealthGroupTest.SetUp]
TEST_F(threadRecvHealthGroupTest, n1_peer_not_connected_is_kept_as_before)
{
    // Arrange
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR_N1; // [状態] - 通信種別を unicast_bidir_n1 にする。

    // Pre-Assert
    EXPECT_CALL(mock_porter, potr_internal_peer_free(_, _))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_peer_free() が呼び出されないこと。

    // Act
    now = monotonicMs(kOriginMs + kTimeoutMs * 2);
    thread_recv_health_check_peers(&ctx); // [手順] - 期限の 2 倍が過ぎた時点で、監視の期限を判定する。

    // Assert
    // [確認_正常系] - peer.last_recv_at が設定済みであること。(状態を変更しないことの確認)
    EXPECT_TRUE(potr_internal_optional_monotonic_time_is_set(&peer.last_recv_at));
}

// 残りの DATA を待って FIN を保留中の相手が期限を過ぎたら、期限切れではなく FIN として終えることの確認
// [サブ手順参照 名前=threadRecvHealthGroupTest.SetUp]
TEST_F(threadRecvHealthGroupTest, pending_fin_is_fired_on_timeout)
{
    // Arrange
    peer.pending_fin = 1;
    peer.fin_target_seq = 55U; // [状態] - 目標通番 55 の FIN を保留中にする。
    cplat_atomic_store_i32(&peer.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE); // [状態] - ピアを接続中にする。

    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_正常系] - FIN の発火より前に、potr_internal_recv_release_held() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_recv_release_held(&ctx, &peer)).Times(1);
    EXPECT_CALL(mock_porter, thread_recv_fin_fire(_, 55U))
        .Times(1); // [Pre-Assert確認_正常系] - thread_recv_fin_fire() が目標通番 55 を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_group_record_released_session(_, _, _, _, _, _, _))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_group_record_released_session() が呼び出されないこと。

    // Act
    now = monotonicMs(kOriginMs + kTimeoutMs);
    thread_recv_health_check_peers(&ctx); // [手順] - 期限に達した時点で、監視の期限を判定する。

    // Assert
    // [確認_正常系] - peer.send_drop_epoch が 10 のままであること。(期限切れの後始末を重ねて行わないことの確認)
    EXPECT_EQ(kDropEpoch, peer.send_drop_epoch);
}

class threadRecvHealthGroupAuthTest : public threadRecvHealthGroupTest, public WithParamInterface<AuthCase>
{
};

// 相手の期限切れで、待たせていた DATA を渡し終えてから、切断を通知し、受信の状態を解放することの確認 (AC-10)
// [サブ手順参照 名前=threadRecvHealthGroupTest.SetUp]
TEST_P(threadRecvHealthGroupAuthTest, held_data_is_released_before_disconnect)
{
    // Arrange
    ctx.n_path = 1;
    ctx.sock[0] = CPLAT_INVALID_SOCKET; // [状態] - ソケットに、読み終えていないパケットが残っていない状態にする。
    ctx.service.auth = GetParam().auth; // [状態] - 認証の方式を param.auth にする。
    peer.is_fixed = 1;                  // [状態] - 固定の相手とする。
    cplat_atomic_store_i32(&peer.health_alive, 1, CPLAT_MEMORY_ORDER_RELEASE); // [状態] - ピアを接続中にする。
    peer.dest_addr[0].address = 1U;
    potr_internal_optional_monotonic_time_set(&peer.path_last_recv_at[0], monotonicMs(kOriginMs));
    // [状態] - 経路 0 の最後の受信も、監視の起点と同じ時刻とする。
    // [状態] - thread_recv_set_path_ping_state() から、状態が変わったことを表す 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_set_path_ping_state(_, _)).WillByDefault(Return(1));

    // Pre-Assert
    InSequence sequence;
    // [Pre-Assert確認_正常系] - 最初に、待たせていた DATA を 1 回だけ渡し終えること。
    EXPECT_CALL(mock_porter, potr_internal_recv_release_held(&ctx, &peer)).Times(1);
    // [Pre-Assert確認_正常系] - 次に、経路の期限切れを 1 回だけ反映すること。
    EXPECT_CALL(mock_porter, thread_recv_sync_path_state(_)).Times(1);
    // [Pre-Assert確認_正常系] - 次に、全経路の切断を 1 回だけ通知すること。
    EXPECT_CALL(mock_porter, thread_recv_disconnect_peer_all_paths(&ctx, &peer)).Times(1);
    // [Pre-Assert確認_正常系] - 最後に、受信の状態を 1 回だけ解放すること。
    EXPECT_CALL(mock_porter, potr_internal_peer_release_recv_state(&peer)).Times(1);

    // Act
    now = monotonicMs(kOriginMs + kTimeoutMs - 1);
    thread_recv_health_check_peers(&ctx); // [手順] - 期限の 1 ミリ秒前に、監視の期限を判定する。
    now = monotonicMs(kOriginMs + kTimeoutMs);
    thread_recv_health_check_peers(&ctx); // [手順] - 期限に達した時点で、監視の期限を判定する。

    // Assert
}

// 固定の相手の期限切れで、認証の方式によらず、鍵と未送信の DATA を残すことの確認 (AC-12)
// [サブ手順参照 名前=threadRecvHealthGroupTest.SetUp]
TEST_P(threadRecvHealthGroupAuthTest, fixed_peer_timeout_keeps_keys_and_unsent_data)
{
    // Arrange
    const AuthCase &param = GetParam();
    ctx.service.auth = param.auth;    // [状態] - 認証の方式を param.auth にする。
    peer.is_fixed = 1;                // [状態] - ピアを固定の相手にする。
    peer.certificate.established = 1; // [状態] - 鍵を確立済みにする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_group_mark_fixed_released() がピアと期限切れの種別を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_group_mark_fixed_released(&ctx, &peer, POTR_INTERNAL_RELEASED_EXPIRED, _))
        .Times(1);
    // [Pre-Assert確認_正常系] - potr_internal_peer_release_recv_state() がピアを指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_peer_release_recv_state(&peer)).Times(1);
    EXPECT_CALL(mock_porter, potr_internal_certificate_state_dispose(_))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_certificate_state_dispose() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_peer_free(_, _))
        .Times(0); // [Pre-Assert確認_正常系] - potr_internal_peer_free() が呼び出されないこと。

    // Act
    now = monotonicMs(kOriginMs + kTimeoutMs);
    thread_recv_health_check_peers(&ctx); // [手順] - 期限に達した時点で、監視の期限を判定する。

    // Assert
    // [確認_正常系] - peer.send_drop_epoch が 10 のままであること。(未送信の DATA を捨てないことの確認)
    EXPECT_EQ(kDropEpoch, peer.send_drop_epoch);
    EXPECT_EQ(1, peer.certificate.established); // [確認_正常系] - peer.certificate.established が 1 であること。
}

INSTANTIATE_TEST_SUITE_P(AuthModes, threadRecvHealthGroupAuthTest,
                         Values(AuthCase{"psk", POTR_AUTH_PSK, 0}, AuthCase{"cert", POTR_AUTH_CERT, 0}),
                         [](const TestParamInfo<AuthCase> &param_info) { return std::string(param_info.param.name); });

// 切断した相手のセッション、受け取った最大の番号、範囲の端局の記録を、時間では忘れないことの確認 (AC-11)
// [サブ手順参照 名前=threadRecvHealthGroupTest.SetUp]
TEST_F(threadRecvHealthGroupTest, released_state_is_not_forgotten_by_time)
{
    // Arrange
    potr_internal_released_session_entry record = {};
    record.active = 1;
    record.kind = POTR_INTERNAL_RELEASED_CLOSED;
    record.expire_at = monotonicMs(kOriginMs + kTimeoutMs);
    ctx.group_released = &record; // [状態] - 6 秒に監視の期限が過ぎる、範囲の端局の FIN の記録を用意する。
    peer.is_fixed = 1;
    peer.released_kind = POTR_INTERNAL_RELEASED_EXPIRED;
    peer.released_expire_at = monotonicMs(kOriginMs + kTimeoutMs);
    potr_internal_optional_monotonic_time_clear(&peer.last_recv_at);
    // [状態] - ピアを、期限切れで切断し、6 秒に監視の期限が過ぎる固定の相手にする。

    // Pre-Assert

    // Act
    now = monotonicMs(kOriginMs + kTimeoutMs * 100);
    thread_recv_health_check_peers(&ctx); // [手順] - 期限の 100 倍が過ぎた時点で、監視の期限を判定する。

    // Assert
    EXPECT_EQ(1, record.active);                   // [確認_正常系] - record.active が 1 であること。
    EXPECT_EQ(1, peer.peer_session_known);         // [確認_正常系] - peer.peer_session_known が 1 であること。
    EXPECT_EQ(77U, peer.replay_window.highest.lo); // [確認_正常系] - peer.replay_window.highest.lo が 77 であること。
}
