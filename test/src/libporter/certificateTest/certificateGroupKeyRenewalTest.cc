/**
 *******************************************************************************
 *  @file           certificateGroupKeyRenewalTest.cc
 *  @brief          グループ鍵を替えるスレッドについて、外した受信者の扱いと、時計や乱数を取得できない場合のやり直しを検証します。
 *
 *  証明書の検証と UDP の送出は mock_porter の mock で置き換えます。スレッド、待機、時計は実際のものを使います。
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
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/potr_context.h>
#include <porter/potr_flow_control.h>
#include <porter/protocol/receiver_report.h>
#include <porter/security/certificate.h>
#include <porter/security/group_key_renewal.h>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>

using namespace testing;

namespace
{

/** 外される受信者のセッションの識別子。 */
constexpr uint32_t kLeavingSession = 1U;

/** 残る受信者のセッションの識別子。 */
constexpr uint32_t kStayingSession = 2U;

/** 外される受信者が知らせた送出上限。次に割り当てる通番と同じ値とし、送出を止めさせる。 */
constexpr uint32_t kReachedLimit = 10U;

/** 配布の期限とする health_timeout [秒]。KEY の再送とやり直しの間隔は、その 1/10 の 100 ミリ秒になる。 */
constexpr int64_t kHealthTimeoutSec = 1;

/** 認証セッションの代わりに渡す値。mock だけが受け取り、参照しない。 */
potr_internal_auth_session *fakeSession(uint32_t number)
{
    return reinterpret_cast<potr_internal_auth_session *>(static_cast<uintptr_t>(0x1000U) * number);
}

} // namespace

class certificateGroupKeyRenewalTest : public Test
{
  protected:
    // [サブ手順 名前=certificateGroupKeyRenewalTest.SetUp]
    void SetUp() override
    {
        ctx = static_cast<potr_context *>(std::calloc(1U, sizeof(potr_context)));
        ASSERT_NE(nullptr, ctx); // [状態確認] - コンテキストを確保できること。
        ctx->service.auth = POTR_AUTH_CERT;
        ctx->service.type = POTR_TYPE_MULTICAST;
        ctx->service.service_id = 42;
        ctx->global.max_payload = 1400U;
        ctx->role = POTR_ROLE_SENDER;
        ctx->n_path = 1;
        ctx->sock[0] = static_cast<cplat_socket>(7);
        ctx->health_timeout.control = POTR_TIME_CONTROL_VALUE;
        ctx->health_timeout.value = cplat_timespan{kHealthTimeoutSec, 0};
        ctx->group_key_renew_interval.control = POTR_TIME_CONTROL_DISABLED;
        ctx->flow_control_config.request_lifetime = cplat_timespan{60, 0};
        ctx->group_keys.current.number = 1U;
        potr_internal_tx_session_init(&ctx->tx_session);

        // [状態] - いまの鍵の番号が 1、health_timeout が 1 秒で、周期では鍵を替えない、証明書方式の multicast の送信者を用意する。
        // [状態確認] - certificate_mutex を作成できること。
        ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx->certificate_mutex));

        // [状態確認] - callback_mutex を作成できること。
        ASSERT_EQ(CPLAT_OK, cplat_local_lock_create(&ctx->callback_mutex));
    }
    // [サブ手順終了]

    // [サブ手順 名前=certificateGroupKeyRenewalTest.TearDown]
    void TearDown() override
    {
        if (ctx == nullptr)
        {
            return;
        }

        // [手順] - 鍵を替えるスレッドを止め、受信者の管理表、ロック、コンテキストを破棄する。
        potr_internal_group_key_renewal_stop(ctx);
        potr_internal_group_key_renewal_dispose(ctx);

        while (ctx->receivers != nullptr)
        {
            potr_internal_receiver *receiver = ctx->receivers;

            ctx->receivers = receiver->next;
            potr_internal_certificate_state_dispose(&receiver->certificate);
            cplat_free(receiver);
        }

        cplat_local_lock_dispose(ctx->callback_mutex);
        cplat_local_lock_dispose(ctx->certificate_mutex);
        std::free(ctx);
        ctx = nullptr;
    }
    // [サブ手順終了]

    // [サブ手順 名前=certificateGroupKeyRenewalTest.AddReceiver]
    void AddReceiver(uint32_t session_id, uint32_t send_limit)
    {
        cplat_monotonic_time now = {};
        potr_internal_receiver *receiver = static_cast<potr_internal_receiver *>(cplat_calloc(1U, sizeof(*receiver)));

        ASSERT_NE(nullptr, receiver);                        // [状態確認] - 受信者の領域を確保できること。
        ASSERT_EQ(CPLAT_OK, cplat_monotonic_time_now(&now)); // [状態確認] - 単調時刻を取得できること。

        // [状態] - 鍵を確立し、送出上限 send_limit を知らせた受信者を加える。
        receiver->session_id = session_id;
        receiver->active = 1;
        receiver->last_report_at = now;
        receiver->flow_last_packet_at = now;
        receiver->flow_limit_received_at = now;
        receiver->flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | static_cast<uint64_t>(send_limit);
        receiver->certificate.session = fakeSession(session_id);
        receiver->certificate.established = 1;
        receiver->certificate.destination[0].address = 0x0100007FU;
        receiver->certificate.destination[0].port = 0x3930U;
        potr_internal_tx_session_init(&receiver->certificate.transmit);
        receiver->next = ctx->receivers;
        ctx->receivers = receiver;
    }
    // [サブ手順終了]

    /** セッションの識別子が一致する受信者を返します。 */
    potr_internal_receiver *Find(uint32_t session_id) const
    {
        potr_internal_receiver *receiver = ctx->receivers;

        while (receiver != nullptr && receiver->session_id != session_id)
        {
            receiver = receiver->next;
        }

        return receiver;
    }

    /** 次に割り当てる通番が kReachedLimit の DATA の送出を、いま止めるかを返します。 */
    int IsSuppressed() const
    {
        cplat_monotonic_time now = {};
        size_t tracked = 0U;
        uint32_t allowance = 0U;
        potr_internal_optional_monotonic_time until = potr_internal_optional_monotonic_time_none();

        (void)cplat_monotonic_time_now(&now);

        return potr_internal_receiver_flow_suppressed(ctx, now, kReachedLimit, &tracked, &until, &allowance);
    }

    /** ロックを取って調べた条件が真になるまで、最長で 10 秒待ちます。 */
    bool WaitUntil(const std::function<bool()> &condition) const
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        bool result = false;

        while (!result && std::chrono::steady_clock::now() < deadline)
        {
            (void)cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
            result = condition();
            cplat_local_lock_unlock(ctx->certificate_mutex);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        return result;
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context *ctx = nullptr;
};

namespace
{

/** 受信者の認証の状態を消す原因です。 */
struct ReleaseCase
{
    const char *name;
    int is_silent; /**< 返信のないまま配布の期限が過ぎた場合は 1、証明書の検証で不合格になった場合は 0。 */
    int _pad;
};

void PrintTo(const ReleaseCase &, std::ostream *);
void PrintTo(const ReleaseCase &value, std::ostream *output)
{
    *output << value.name;
}

/** 時計または乱数の取得に失敗する箇所です。 */
struct FailureCase
{
    const char *name;
    int failing_clock_call; /**< 鍵を替えることを求めた後に、時計の取得を失敗させる呼び出しの順番。0 は失敗させない。 */
    int fails_random;       /**< 乱数の取得を 1 回失敗させる場合は 1。 */
    int wakes_early;        /**< やり直しの間隔をおく待機を、1 回目だけ合図なしですぐに戻す場合は 1。 */
    int _pad;
};

void PrintTo(const FailureCase &, std::ostream *);
void PrintTo(const FailureCase &value, std::ostream *output)
{
    *output << value.name;
}

} // namespace

class certificateGroupKeyReleaseTest : public certificateGroupKeyRenewalTest, public WithParamInterface<ReleaseCase>
{
};

// 次に鍵を替えるとき、証明書の検証で不合格の受信者と、返信のないまま配布の期限が過ぎた受信者の、認証の状態を消し、その時点で、その受信者の送出上限が残りの受信者への送信を止めなくなることの確認
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_P(certificateGroupKeyReleaseTest, released_receiver_does_not_stop_sending)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupKeyRenewalTest.SetUp 回数=PARAM]
    // [サブ手順参照 名前=certificateGroupKeyRenewalTest.AddReceiver 回数=PARAM]
    // [状態確認] - AddReceiver() で致命的な失敗がないこと。
    ASSERT_NO_FATAL_FAILURE(AddReceiver(kLeavingSession, kReachedLimit));

    // [サブ手順参照 名前=certificateGroupKeyRenewalTest.AddReceiver 回数=PARAM]
    // [状態確認] - AddReceiver() で致命的な失敗がないこと。
    ASSERT_NO_FATAL_FAILURE(AddReceiver(kStayingSession, 1000U));

    if (GetParam().is_silent != 0)
    {
        // [状態] - 期限切れの場合は、一方の受信者の返信がないまま、配布の期限が過ぎた状態にする。
        ctx->group_keys.next.number = 2U;
        ctx->group_key_renewal.distributing = 1;

        // [状態確認] - 配布の期限を、いまの時刻に設定できること。
        ASSERT_EQ(CPLAT_OK, cplat_monotonic_time_now(&ctx->group_key_renewal.deadline));
        Find(kLeavingSession)->certificate.key_number_waiting = 2U;
    }

    // [状態] - potr_internal_auth_session_reverify() から、期限切れの場合は合格、ほかの場合は不合格を、外される受信者について返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_reverify(fakeSession(kLeavingSession)))
        .WillByDefault(Return((GetParam().is_silent != 0) ? POTR_OK : POTR_ERR_PROTOCOL));

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - 待っている送信スレッドを起こす potr_internal_send_queue_wake_flow() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(&ctx->send_queue)).Times(1);

    // Act
    const int suppressed_before = IsSuppressed();
    const int start_ret = potr_internal_group_key_renewal_start(ctx); // [手順] - 鍵を替えるスレッドを始める。
    potr_internal_group_key_renewal_request(ctx);                     // [手順] - 鍵を替えることを求める。

    // [手順] - 外される受信者の認証の状態が消えるまで待つ。
    const bool released = WaitUntil([this] { return Find(kLeavingSession)->certificate.established == 0; });
    const int suppressed_after = IsSuppressed();
    potr_internal_group_key_renewal_stop(ctx); // [手順] - 鍵を替えるスレッドを止める。

    // Assert
    // [確認_正常系 回数=PARAM] - 消す前は、外される受信者の送出上限で送出を止めること。
    EXPECT_EQ(1, suppressed_before);
    EXPECT_EQ(POTR_OK, start_ret);  // [確認_正常系 回数=PARAM] - start_ret が POTR_OK であること。
    EXPECT_TRUE(released);          // [確認_正常系 回数=PARAM] - 外される受信者の認証の状態が消えること。
    EXPECT_EQ(0, suppressed_after); // [確認_正常系 回数=PARAM] - 消した時点で、送出を止めなくなること。

    // [確認_正常系 回数=PARAM] - 外された受信者が、活動中でなくなること。
    EXPECT_EQ(0, Find(kLeavingSession)->active);

    // [確認_正常系 回数=PARAM] - 残る受信者が、活動中のままであること。
    EXPECT_EQ(1, Find(kStayingSession)->active);

    // [確認_正常系 回数=PARAM] - 外された受信者の送出上限を捨てること。
    EXPECT_EQ(0U, Find(kLeavingSession)->flow_send_limit);

    // [確認_正常系 回数=PARAM] - 残る受信者の送出上限を保持したままであること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_HELD | UINT64_C(1000), Find(kStayingSession)->flow_send_limit);
}
// [サブ手順参照 名前=certificateGroupKeyRenewalTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(Causes, certificateGroupKeyReleaseTest,
                         Values(ReleaseCase{"rejected", 0, 0}, ReleaseCase{"silent", 1, 0}),
                         [](const TestParamInfo<ReleaseCase> &param_info)
                         { return std::string(param_info.param.name); });

// 認証の失敗の数が停止基準に達した返信を受けて、受信者の認証の状態を消した時点で、その受信者の送出上限が残りの受信者への送信を止めなくなることの確認
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_F(certificateGroupKeyRenewalTest, receiver_released_by_forged_acknowledgements_does_not_stop_sending)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupKeyRenewalTest.SetUp]
    const uint8_t payload[POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE + POTR_CRYPTO_TAG_SIZE] = {};
    const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
    const cplat_ipv4_endpoint sender = {};
    int suppressed[3] = {};

    // [サブ手順参照 名前=certificateGroupKeyRenewalTest.AddReceiver 回数=2]
    // [状態確認] - AddReceiver() で致命的な失敗がないこと。
    ASSERT_NO_FATAL_FAILURE(AddReceiver(kLeavingSession, kReachedLimit));

    // [状態確認] - AddReceiver() で致命的な失敗がないこと。
    ASSERT_NO_FATAL_FAILURE(AddReceiver(kStayingSession, 1000U));
    potr_internal_receiver *leaving = Find(kLeavingSession);
    leaving->certificate.peer_known = 1;

    /* 識別子の末尾 4 バイトは、ネットワーク バイト オーダーのセッション識別子。 */
    leaving->certificate.peer_identity[sizeof(leaving->certificate.peer_identity) - 1U] =
        static_cast<uint8_t>(kLeavingSession);

    // [状態] - 一方の受信者について、認証の失敗による停止基準を 2 回にする。
    potr_internal_auth_failure_init(&leaving->certificate.auth_failures, 2U);

    // [状態] - cplat_crypto_decrypt() から CPLAT_ERR_AUTHENTICATION_FAILED を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_crypto_decrypt(_, _, _, _, _, _, _, _))
        .WillByDefault(Return(CPLAT_ERR_AUTHENTICATION_FAILED));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 待っている送信スレッドを起こす potr_internal_send_queue_wake_flow() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(&ctx->send_queue)).Times(1);

    // Act
    suppressed[0] = IsSuppressed();

    for (int i = 1; i <= 2; i++)
    {
        potr_packet packet = {};

        packet.service_id = 42;
        packet.session_id = kLeavingSession;
        packet.flags = POTR_FLAG_KEY_ACK | POTR_FLAG_ENCRYPTED;
        packet.payload = payload;
        packet.payload_size = sizeof(payload);
        packet.tx_counter = static_cast<uint64_t>(i);

        // [手順] - 認証に合格しない返信を、2 回受信する。
        (void)potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);
        suppressed[i] = IsSuppressed();
    }

    // Assert
    EXPECT_EQ(1, suppressed[0]);                    // [確認_正常系] - 受信の前は、送出上限で送出を止めること。
    EXPECT_EQ(1, suppressed[1]);                    // [確認_正常系] - 1 回目の失敗の後も、送出を止めること。
    EXPECT_EQ(0, suppressed[2]);                    // [確認_異常系] - 停止基準に達した時点で、送出を止めなくなること。
    EXPECT_EQ(0, leaving->certificate.established); // [確認_異常系] - 失敗が続いた受信者の認証の状態が消えること。
    EXPECT_EQ(0, leaving->active);                  // [確認_異常系] - 失敗が続いた受信者が、活動中でなくなること。
    EXPECT_EQ(1, Find(kStayingSession)->active);    // [確認_正常系] - 残る受信者が、活動中のままであること。
}
// [サブ手順参照 名前=certificateGroupKeyRenewalTest.TearDown]

class certificateGroupKeyRestartTest : public certificateGroupKeyRenewalTest, public WithParamInterface<potr_type>
{
};

// 送出上限に達した受信者が鍵の確立をやり直し、失敗しても、残りの受信者への送信が止まらないことの確認
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_P(certificateGroupKeyRestartTest, failed_restart_does_not_stop_sending)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupKeyRenewalTest.SetUp 回数=PARAM]
    uint8_t client_hello[64] = {};
    const uint8_t wire_header[POTR_PACKET_HEADER_SIZE] = {};
    const cplat_ipv4_endpoint sender = {};
    ctx->service.type = GetParam(); // [状態] - 通信種別を、multicast または broadcast とする。

    // [サブ手順参照 名前=certificateGroupKeyRenewalTest.AddReceiver 回数=PARAM]
    // [状態確認] - AddReceiver() で致命的な失敗がないこと。
    ASSERT_NO_FATAL_FAILURE(AddReceiver(kLeavingSession, kReachedLimit));

    // [サブ手順参照 名前=certificateGroupKeyRenewalTest.AddReceiver 回数=PARAM]
    // [状態確認] - AddReceiver() で致命的な失敗がないこと。
    ASSERT_NO_FATAL_FAILURE(AddReceiver(kStayingSession, 1000U));
    potr_internal_receiver *restarted = Find(kLeavingSession);

    /* DTLS のレコードの種別 22 (ハンドシェイク) と、メッセージの種別 1 (ClientHello)。epoch は 0 のままとする。 */
    client_hello[0] = 22U;
    client_hello[13] = 1U;
    potr_packet packet = {};
    packet.service_id = 42;
    packet.session_id = kLeavingSession;
    packet.flags = POTR_FLAG_HANDSHAKE;
    packet.payload = client_hello;
    packet.payload_size = sizeof(client_hello); // [状態] - 送出上限に達した受信者からの ClientHello を用意する。

    // [状態] - potr_internal_auth_session_create() から新しい認証セッションを返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_create(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(fakeSession(3U)), Return(POTR_OK)));

    // [状態] - potr_internal_auth_session_receive() から、認証の失敗として POTR_ERR_PROTOCOL を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_auth_session_receive(fakeSession(3U), _, _, _))
        .WillByDefault(Return(POTR_ERR_PROTOCOL));

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - 待っている送信スレッドを起こす potr_internal_send_queue_wake_flow() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(&ctx->send_queue)).Times(1);

    // Act
    const int suppressed_before = IsSuppressed();

    // [手順] - 受信者の ClientHello を受信し、鍵の確立をやり直させて、失敗させる。
    (void)potr_internal_certificate_receive(ctx, &packet, wire_header, &sender, 0);
    const int suppressed_after = IsSuppressed();

    // Assert
    EXPECT_EQ(1, suppressed_before);             // [確認_正常系 回数=PARAM] - 受信の前は、送出上限で送出を止めること。
    EXPECT_EQ(1, restarted->certificate.failed); // [確認_異常系 回数=PARAM] - 鍵の確立のやり直しに失敗していること。
    EXPECT_EQ(0, suppressed_after);              // [確認_異常系 回数=PARAM] - 失敗した後も、送出を止めないこと。
    EXPECT_EQ(0U, restarted->flow_send_limit);   // [確認_異常系 回数=PARAM] - やり直した受信者の送出上限を捨てること。
    EXPECT_EQ(1, Find(kStayingSession)->active); // [確認_正常系 回数=PARAM] - 残る受信者が、活動中のままであること。
}
// [サブ手順参照 名前=certificateGroupKeyRenewalTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(Types, certificateGroupKeyRestartTest, Values(POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST),
                         [](const TestParamInfo<potr_type> &param_info)
                         {
                             return std::string((param_info.param == POTR_TYPE_MULTICAST) ? "multicast" : "broadcast");
                         });

class certificateGroupKeyRetryTest : public certificateGroupKeyRenewalTest, public WithParamInterface<FailureCase>
{
};

// 時計または乱数の取得に 1 回失敗しても、次の周期や求めを待たずに、間隔をおいてやり直し、新しい鍵を配ることの確認。待機が合図なしで早く戻った場合も、間隔をおくこと
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_P(certificateGroupKeyRetryTest, distribution_is_retried_after_failure)
{
    // Arrange
    // [サブ手順参照 名前=certificateGroupKeyRenewalTest.SetUp 回数=PARAM]
    std::mutex mutex;
    int clock_calls = 0;
    int random_calls = 0;
    int is_counting = 0;
    std::chrono::steady_clock::time_point failed_at;
    std::chrono::steady_clock::time_point sent_at;
    int sent_count = 0;
    int early_wakes = 0;

    // [サブ手順参照 名前=certificateGroupKeyRenewalTest.AddReceiver 回数=PARAM]
    // [状態確認] - AddReceiver() で致命的な失敗がないこと。
    ASSERT_NO_FATAL_FAILURE(AddReceiver(kStayingSession, 1000U));

    // [状態] - cplat_condvar_wait() が、param.wakes_early が 1 なら、失敗の後の 1 回目だけ、合図がないまますぐに CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_wait(_, _, _))
        .WillByDefault(
            [&](cplat_condvar *cv, cplat_local_lock *mtx, const cplat_timespan timeout)
            {
                {
                    std::lock_guard<std::mutex> lock(mutex);

                    if (GetParam().wakes_early != 0 && early_wakes == 0 &&
                        failed_at != std::chrono::steady_clock::time_point())
                    {
                        early_wakes++;
                        return static_cast<int>(CPLAT_OK);
                    }
                }
                return delegate_real_cplat_condvar_wait(cv, mtx, timeout);
            });

    // [状態] - cplat_monotonic_time_now() が、数え始めてから param.failing_clock_call 回目だけ失敗するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                std::lock_guard<std::mutex> lock(mutex);

                clock_calls += is_counting;
                if (is_counting != 0 && clock_calls == GetParam().failing_clock_call)
                {
                    failed_at = std::chrono::steady_clock::now();
                    return static_cast<int>(CPLAT_ERR_UNKNOWN);
                }
                return delegate_real_cplat_monotonic_time_now(out);
            });

    // [状態] - cplat_random_bytes() が、param.fails_random が 1 なら 1 回目だけ失敗するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_random_bytes(_, _))
        .WillByDefault(
            [&](void *out, size_t size)
            {
                std::lock_guard<std::mutex> lock(mutex);

                random_calls++;
                if (GetParam().fails_random != 0 && random_calls == 1)
                {
                    failed_at = std::chrono::steady_clock::now();
                    return static_cast<int>(CPLAT_ERR_UNKNOWN);
                }
                return delegate_real_cplat_random_bytes(out, size);
            });

    // [状態] - potr_internal_udp_sendto() が、最初の送出の時刻を残して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .WillByDefault(
            [&](Unused, Unused, Unused, Unused, Unused, Unused)
            {
                std::lock_guard<std::mutex> lock(mutex);

                if (sent_count == 0)
                {
                    sent_at = std::chrono::steady_clock::now();
                }
                sent_count++;
                return POTR_OK;
            });

    // [状態確認] - potr_internal_group_key_renewal_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_group_key_renewal_start(ctx));

    // Pre-Assert

    // Act
    {
        std::lock_guard<std::mutex> lock(mutex);
        is_counting = 1;
    }

    potr_internal_group_key_renewal_request(ctx); // [手順] - 鍵を替えることを 1 回だけ求める。

    // [手順] - 新しい鍵を載せた KEY を送るまで待つ。
    const bool sent = WaitUntil(
        [&]
        {
            std::lock_guard<std::mutex> lock(mutex);
            return sent_count != 0;
        });
    potr_internal_group_key_renewal_stop(ctx); // [手順] - 鍵を替えるスレッドを止める。
    const auto waited_ms = std::chrono::duration_cast<std::chrono::milliseconds>(sent_at - failed_at).count();

    // Assert
    EXPECT_TRUE(sent); // [確認_正常系 回数=PARAM] - 10 秒以内に KEY を送ること。

    // [確認_正常系 回数=PARAM] - 待機を合図なしで戻した回数が、param.wakes_early であること。
    EXPECT_EQ(GetParam().wakes_early, early_wakes);

    // [確認_正常系 回数=PARAM] - 受信者に配る鍵の番号が 2 であること。
    EXPECT_EQ(2U, Find(kStayingSession)->certificate.key_number_waiting);

    // [確認_正常系 回数=PARAM] - 失敗から KEY の送出までの時間が、やり直しの間隔 (100 [ms]) から計時の誤差 10 [ms] を引いた値以上であること。
    EXPECT_LE(90, waited_ms);
}
// [サブ手順参照 名前=certificateGroupKeyRenewalTest.TearDown 回数=PARAM]

INSTANTIATE_TEST_SUITE_P(
    Failures, certificateGroupKeyRetryTest,
    Values(FailureCase{"clock_at_start", 1, 0, 0, 0}, FailureCase{"clock_at_verification", 2, 0, 0, 0},
           FailureCase{"clock_at_distribution", 3, 0, 0, 0}, FailureCase{"clock_at_sending", 4, 0, 0, 0},
           FailureCase{"random", 0, 1, 0, 0}, FailureCase{"clock_with_early_wake", 1, 0, 1, 0}),
    [](const TestParamInfo<FailureCase> &param_info) { return std::string(param_info.param.name); });
