#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/potr_flow_control.h>
#include <porter/protocol/receiver_report.h>
#include <ostream>
#include <string>
#include "thread_recv_validate.h"

// 認証失敗とローカル障害を区別し、失敗した平文を公開しないことの確認
TEST(threadRecvValidateTest, classifies_crypto_errors_without_publishing_plaintext)
{
    // Arrange
    NiceMock<Mock_cplat> mock;
    potr_context ctx = {};
    uint8_t ciphertext[POTR_CRYPTO_TAG_SIZE] = {};
    uint8_t plaintext[32] = {};
    uint8_t header[POTR_PACKET_HEADER_SIZE] = {};
    ctx.recv_crypto_buf = plaintext;
    ctx.recv_payload_capacity = sizeof(plaintext);
    ctx.service.encrypt_enabled = 1;
    int actual[6] = {};
    potr_packet packets[6] = {};
    for (int i = 0; i < 6; ++i)
    {
        packets[i].flags = static_cast<uint16_t>(POTR_FLAG_ENCRYPTED | (i < 3 ? POTR_FLAG_DATA : POTR_FLAG_FIN));
        packets[i].payload = ciphertext;
        packets[i].payload_size = sizeof(ciphertext);
    } // [状態] - DATA と制御パケットをそれぞれ 3 件用意する。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 復号が合計 6 回呼ばれること。
    // [Pre-Assert手順] - 認証失敗、メモリ不足、内部失敗を順番に返す。
    EXPECT_CALL(mock, cplat_crypto_decrypt(_, _, _, _, _, _, _, _))
        .WillOnce(Return(CPLAT_ERR_AUTHENTICATION_FAILED))
        .WillOnce(Return(CPLAT_ERR_OUT_OF_MEMORY))
        .WillOnce(Return(CPLAT_ERR_UNKNOWN))
        .WillOnce(Return(CPLAT_ERR_AUTHENTICATION_FAILED))
        .WillOnce(Return(CPLAT_ERR_OUT_OF_MEMORY))
        .WillOnce(Return(CPLAT_ERR_UNKNOWN));

    // Act
    for (int i = 0; i < 6; ++i)
    {
        actual[i] = thread_recv_authenticate_packet(&ctx, &packets[i], header, "test",
                                                    -1); // [手順] - 両形式のエラーを処理する。
    }

    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual[0]); // [確認_異常系] - 認証失敗を通信エラーへ変換すること。
    // [確認_異常系] - メモリ不足を受けた DATA パケットへの thread_recv_authenticate_packet() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, actual[1]);
    // [確認_異常系] - 内部失敗を受けた DATA パケットへの thread_recv_authenticate_packet() の戻り値が POTR_ERR_UNKNOWN であること。
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual[2]);
    // [確認_異常系] - 認証失敗を受けた制御パケットへの thread_recv_authenticate_packet() の戻り値が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual[3]);
    // [確認_異常系] - メモリ不足を受けた制御パケットへの thread_recv_authenticate_packet() の戻り値が POTR_ERR_OUT_OF_MEMORY であること。
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, actual[4]);
    // [確認_異常系] - 内部失敗を受けた制御パケットへの thread_recv_authenticate_packet() の戻り値が POTR_ERR_UNKNOWN であること。
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual[5]);
    for (const auto &packet : packets)
    {
        EXPECT_EQ(ciphertext, packet.payload);             // [確認_異常系 回数=6] - 失敗した復号出力を公開しないこと。
        EXPECT_EQ(sizeof(ciphertext), packet.payload_size); // [確認_異常系 回数=6] - 元の長さを保持すること。
    }
}

// 復号の出力先の容量に、送信用の領域の長さではなく、受信容量を渡すことの確認
TEST(threadRecvValidateTest, decrypts_with_receive_capacity)
{
    // Arrange
    NiceMock<Mock_cplat> mock;
    potr_context ctx = {};
    uint8_t ciphertext[POTR_CRYPTO_TAG_SIZE + 4U] = {};
    uint8_t plaintext[32] = {};
    uint8_t header[POTR_PACKET_HEADER_SIZE] = {};
    potr_packet packet = {};
    size_t actual_capacity = 0U;
    // [状態] - 受信容量が 32、送信用の領域の長さが 8 のサービスで、暗号化した DATA を 1 件用意する。
    ctx.recv_crypto_buf = plaintext;
    ctx.recv_payload_capacity = sizeof(plaintext);
    ctx.crypto_buf_size = 8U;
    ctx.service.encrypt_enabled = 1;
    packet.flags = static_cast<uint16_t>(POTR_FLAG_ENCRYPTED | POTR_FLAG_DATA);
    packet.payload = ciphertext;
    packet.payload_size = sizeof(ciphertext);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 復号が、recv_crypto_buf を出力先に指定して 1 回呼ばれること。
    // [Pre-Assert手順] - 渡された出力先の容量を残し、平文の長さを 4 にして CPLAT_OK を返す。
    EXPECT_CALL(mock, cplat_crypto_decrypt(plaintext, _, _, _, _, _, _, _))
        .WillOnce(
            [&](auto, size_t *dst_len, auto...)
            {
                actual_capacity = *dst_len;
                *dst_len = 4U;
                return CPLAT_OK;
            });

    // Act
    // [手順] - 暗号化した DATA を検査する。
    int actual_ret = thread_recv_authenticate_packet(&ctx, &packet, header, "test", -1);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);       // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_EQ(32U, actual_capacity);      // [確認_正常系] - 復号の出力先の容量が、受信容量の 32 であること。
    EXPECT_EQ(plaintext, packet.payload); // [確認_正常系] - ペイロードが復号の出力先を指すこと。
    EXPECT_EQ(4U, packet.payload_size);   // [確認_正常系] - ペイロードの長さが平文の長さの 4 であること。
}

// ローカルの契約不整合を受信データの認証失敗と区別することの確認
TEST(threadRecvValidateTest, classifies_local_argument_capacity_and_range_errors)
{
    // Arrange
    NiceMock<Mock_cplat> mock;
    potr_context ctx = {};
    uint8_t payload[POTR_CRYPTO_TAG_SIZE] = {};
    uint8_t plaintext[32] = {};
    uint8_t header[POTR_PACKET_HEADER_SIZE] = {};
    ctx.recv_crypto_buf = plaintext;
    ctx.recv_payload_capacity = sizeof(plaintext);
    const int failures[] = {CPLAT_ERR_INVALID_ARGUMENT, CPLAT_ERR_BUFFER_TOO_SMALL, CPLAT_ERR_OUT_OF_RANGE};
    int actual[6] = {}; // [状態] - DATA と制御パケットに対して各エラーを試す。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 復号を合計 6 回試すこと。
    // [Pre-Assert手順] - 引数不正、容量不足、範囲外を返す。
    EXPECT_CALL(mock, cplat_crypto_decrypt(_, _, _, _, _, _, _, _))
        .WillOnce(Return(failures[0]))
        .WillOnce(Return(failures[1]))
        .WillOnce(Return(failures[2]))
        .WillOnce(Return(failures[0]))
        .WillOnce(Return(failures[1]))
        .WillOnce(Return(failures[2]));

    // Act
    for (int i = 0; i < 6; ++i)
    {
        potr_packet packet = {};
        packet.flags = static_cast<uint16_t>(POTR_FLAG_ENCRYPTED | (i < 3 ? POTR_FLAG_DATA : POTR_FLAG_FIN));
        packet.payload = payload;
        packet.payload_size = sizeof(payload);
        actual[i] = thread_recv_authenticate_packet(&ctx, &packet, header, "test", -1); // [手順] - 各不整合を処理する。
    }

    // Assert
    for (int result : actual)
    {
        EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, result); // [確認_異常系 回数=6] - ローカルの契約不整合として分類すること。
    }
}

// タグ長が不足する受信データを backend 呼び出し前に拒否することの確認
TEST(threadRecvValidateTest, rejects_malformed_payload_lengths_before_decryption)
{
    // Arrange
    NiceMock<Mock_cplat> mock;
    potr_context ctx = {};
    constexpr size_t kShortPayloadSize = POTR_CRYPTO_TAG_SIZE - 1U;
    uint8_t payload[kShortPayloadSize] = {};
    uint8_t header[POTR_PACKET_HEADER_SIZE] = {};
    potr_packet data = {};
    data.flags = POTR_FLAG_ENCRYPTED | POTR_FLAG_DATA;
    data.payload = payload;
    data.payload_size = sizeof(payload);
    potr_packet control = data;
    control.flags = POTR_FLAG_ENCRYPTED | POTR_FLAG_FIN; // [状態] - 両形式のタグを 1 バイト不足させる。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 不正な受信長で復号を呼ばないこと。
    EXPECT_CALL(mock, cplat_crypto_decrypt(_, _, _, _, _, _, _, _)).Times(0);

    // Act
    int data_ret = thread_recv_authenticate_packet(&ctx, &data, header, "test", -1);
    int control_ret =
        thread_recv_authenticate_packet(&ctx, &control, header, "test", -1); // [手順] - 受信形式を検査する。

    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, data_ret);    // [確認_異常系] - DATA の形式不正を通知すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, control_ret); // [確認_異常系] - 制御パケットの形式不正を通知すること。
}

// グループ鍵で保護したパケットの認証では失敗だけを記録し、合格は、再送攻撃の検査の前であるため記録しないことの確認
// potr-req: id=POTR-SECURITY-FUNC-020; uuid=4d4c5eac-4047-4837-a347-5b8a7d9b7e27
TEST(threadRecvValidateTest, group_key_packet_is_noted_only_when_authentication_fails)
{
    // Arrange
    NiceMock<Mock_cplat> mock;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    uint8_t ciphertext[POTR_CRYPTO_TAG_SIZE + 4U] = {};
    uint8_t plaintext[32] = {};
    uint8_t header[POTR_PACKET_HEADER_SIZE] = {};
    potr_packet packets[2] = {};
    ctx.recv_crypto_buf = plaintext;
    ctx.recv_payload_capacity = sizeof(plaintext);
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.service.auth = POTR_AUTH_CERT;
    ctx.role = POTR_ROLE_RECEIVER;

    for (potr_packet &packet : packets)
    {
        packet.flags = static_cast<uint16_t>(POTR_FLAG_ENCRYPTED | POTR_FLAG_DATA);
        packet.key_number = 3U;
        packet.payload = ciphertext;
        packet.payload_size = sizeof(ciphertext);
    } // [状態] - 証明書方式の multicast の受信者が、番号 3 の鍵で保護した DATA を 2 件受け取る条件を用意する。

    // [状態] - potr_internal_certificate_key() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_certificate_key(_, _, _, _, _, _)).WillByDefault(Return(POTR_OK));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 復号が 2 回呼ばれること。
    // [Pre-Assert手順] - 1 回目は平文の長さを 4 にして CPLAT_OK を、2 回目は認証失敗を返す。
    EXPECT_CALL(mock, cplat_crypto_decrypt(_, _, _, _, _, _, _, _))
        .WillOnce(DoAll(SetArgPointee<1>(4U), Return(CPLAT_OK)))
        .WillOnce(Return(CPLAT_ERR_AUTHENTICATION_FAILED));

    // [Pre-Assert確認_正常系] - 合格を指定した potr_internal_certificate_note_group_key() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_certificate_note_group_key(_, _, 1)).Times(0);

    // [Pre-Assert確認_異常系] - 不合格を指定した potr_internal_certificate_note_group_key() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_certificate_note_group_key(&ctx, 3U, 0)).Times(1);

    // Act
    // [手順] - 認証に合格する DATA と、合格しない DATA を、順に検査する。
    const int accepted_ret = thread_recv_authenticate_packet(&ctx, &packets[0], header, "test", -1);
    const int failed_ret = thread_recv_authenticate_packet(&ctx, &packets[1], header, "test", -1);

    // Assert
    EXPECT_EQ(POTR_OK, accepted_ret);         // [確認_正常系] - accepted_ret が POTR_OK であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, failed_ret); // [確認_異常系] - failed_ret が POTR_ERR_PROTOCOL であること。
}

namespace
{

/** 状態を消すときの時計の結果です。 */
struct ReleaseCase
{
    const char *name;
    int fails_clock; /**< 時計の取得に失敗する場合は 1。 */
    int _pad;
};

void PrintTo(const ReleaseCase &, std::ostream *);
void PrintTo(const ReleaseCase &value, std::ostream *output)
{
    *output << value.name;
}

} // namespace

class threadRecvValidateReleaseTest : public TestWithParam<ReleaseCase>
{
};

// 認証の失敗の数が停止基準に達して、送信者が受信者の認証の状態を消した時点で、その受信者の送出上限が残りの受信者への送信を止めなくなることの確認
// potr-req: id=POTR-SECURITY-FUNC-017; uuid=51aa870b-c12e-43ab-967f-038b0c618785
TEST_P(threadRecvValidateReleaseTest, receiver_released_by_failures_does_not_stop_sending)
{
    // Arrange
    NiceMock<Mock_cplat> mock;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_receiver receivers[2] = {};
    int certificate_lock = 0;
    int callback_lock = 0;
    const cplat_monotonic_time now = {100, 0};
    uint8_t ciphertext[POTR_CRYPTO_TAG_SIZE + 4U] = {};
    uint8_t plaintext[32] = {};
    uint8_t header[POTR_PACKET_HEADER_SIZE] = {};
    int suppressed[3] = {};
    size_t tracked = 0U;
    potr_internal_optional_monotonic_time until = potr_internal_optional_monotonic_time_none();
    ctx.recv_crypto_buf = plaintext;
    ctx.recv_payload_capacity = sizeof(plaintext);
    ctx.service.type = POTR_TYPE_MULTICAST;
    ctx.service.auth = POTR_AUTH_CERT;
    ctx.role = POTR_ROLE_SENDER;
    ctx.global.max_payload = 1400U;
    ctx.certificate_mutex = reinterpret_cast<cplat_local_lock *>(&certificate_lock);
    ctx.callback_mutex = reinterpret_cast<cplat_local_lock *>(&callback_lock);
    ctx.flow_control_config.request_lifetime = cplat_timespan{60, 0};
    ctx.flow_control_config.monitored_receiver_count = 2U;

    for (uint32_t i = 0U; i < 2U; i++)
    {
        receivers[i].session_id = i + 1U;
        receivers[i].active = 1;
        receivers[i].last_report_at = now;
        receivers[i].flow_last_packet_at = now;
        receivers[i].flow_limit_received_at = now;
        receivers[i].flow_monitored = 1;
        receivers[i].flow_margin_known = 1;
        receivers[i].flow_report_max_allowance = 42U;
        receivers[i].flow_send_limit = POTR_FLOW_SEND_LIMIT_HELD | ((i == 0U) ? 10U : 1000U);
        receivers[i].certificate.established = 1;
        potr_internal_auth_failure_init(&receivers[i].certificate.auth_failures, 2U);
    }

    receivers[0].next = &receivers[1];
    ctx.receivers = &receivers[0];

    // [状態] - 証明書方式の multicast の送信者に、次に送る通番 10 を送出上限とするセッション 1 と、余裕のあるセッション 2 の受信者を登録し、停止基準を 2 回にする。
    // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock, cplat_local_lock_lock(_, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock, cplat_local_lock_unlock(_)).WillByDefault(Return());

    // [状態] - cplat_monotonic_time_now() から、param の結果を返すように既定動作を設定する。
    ON_CALL(mock, cplat_monotonic_time_now(_))
        .WillByDefault(
            [now](cplat_monotonic_time *out)
            {
                *out = (GetParam().fails_clock != 0) ? cplat_monotonic_time{0, 0} : now;
                return (GetParam().fails_clock != 0) ? CPLAT_ERR_UNKNOWN : CPLAT_OK;
            });

    // [状態] - potr_internal_certificate_key() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_certificate_key(_, _, _, _, _, _)).WillByDefault(Return(POTR_OK));

    // [状態] - cplat_crypto_decrypt() から CPLAT_ERR_AUTHENTICATION_FAILED を返すように既定動作を設定する。
    ON_CALL(mock, cplat_crypto_decrypt(_, _, _, _, _, _, _, _)).WillByDefault(Return(CPLAT_ERR_AUTHENTICATION_FAILED));

    // Pre-Assert
    // [Pre-Assert確認_異常系 回数=PARAM] - セッション 1 の認証の状態を消す potr_internal_certificate_state_dispose() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_certificate_state_dispose(&receivers[0].certificate)).Times(1);

    // [Pre-Assert確認_正常系 回数=PARAM] - 待っている送信スレッドを起こす potr_internal_send_queue_wake_flow() が 1 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_wake_flow(&ctx.send_queue)).Times(1);

    // Act
    suppressed[0] = potr_internal_receiver_flow_suppressed(&ctx, now, 10U, &tracked, &until);

    for (int i = 1; i <= 2; i++)
    {
        potr_packet packet = {};

        packet.session_id = 1U;
        packet.flags = static_cast<uint16_t>(POTR_FLAG_ENCRYPTED | POTR_FLAG_REPORT);
        packet.payload = ciphertext;
        packet.payload_size = sizeof(ciphertext);

        // [手順] - セッション 1 を名乗る、認証に合格しない受信報告を、2 回検査する。
        (void)thread_recv_authenticate_packet(&ctx, &packet, header, "test", -1);
        suppressed[i] = potr_internal_receiver_flow_suppressed(&ctx, now, 10U, &tracked, &until);
    }

    // Assert
    EXPECT_EQ(1, suppressed[0]);       // [確認_正常系 回数=PARAM] - 検査の前は、送出上限で送出を止めること。
    EXPECT_EQ(1, suppressed[1]);       // [確認_正常系 回数=PARAM] - 1 回目の失敗の後も、送出を止めること。
    EXPECT_EQ(0, suppressed[2]);       // [確認_異常系 回数=PARAM] - 停止基準に達した時点で、送出を止めなくなること。
    EXPECT_EQ(0, receivers[0].active); // [確認_異常系 回数=PARAM] - セッション 1 の受信者が、活動中でなくなること。
    EXPECT_EQ(1, receivers[1].active); // [確認_正常系 回数=PARAM] - セッション 2 の受信者が、活動中のままであること。

    // [確認_異常系 回数=PARAM] - セッション 1 の受信者が離脱した時刻が、最後の受信報告と同じ時刻であること。
    EXPECT_EQ(now.tv_sec, receivers[0].retired_at.tv_sec);
}

INSTANTIATE_TEST_SUITE_P(Clocks, threadRecvValidateReleaseTest,
                         Values(ReleaseCase{"clock_available", 0, 0}, ReleaseCase{"clock_failure", 1, 0}),
                         [](const TestParamInfo<ReleaseCase> &param_info)
                         { return std::string(param_info.param.name); });
