#include <cplat/base/platform.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/clock/utc_time.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include "thread_recv_validate.h"
#include <array>
#include <cstring>
#include <iterator>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace testing;

// 平文の封緘と開封でペイロードとヘッダーを保持することの確認
TEST(packetSealTest, plaintext_round_trip)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session session = {};
    potr_internal_packet_session_hdr identity = {17, 23, 41, 0U, 7};
    uint8_t payload[] = {1, 2, 3, 4};
    uint8_t wire[128] = {};
    potr_packet packet = {};
    potr_packet opened = {};
    size_t wire_size = sizeof(wire);
    potr_internal_tx_session_init(&session);
    // [状態確認] - 平文 DATA の構築が成功すること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&packet, &identity, 9, payload, sizeof(payload), 256U));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 平文では暗号化を呼ばないこと。
    EXPECT_CALL(mock_cplat, cplat_crypto_encrypt(_, _, _, _, _, _, _, _)).Times(0);
    // Act
    int actual_ret_seal = potr_internal_packet_seal(&session, &packet, nullptr, wire, &wire_size);
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&opened, wire, wire_size)); // [状態確認] - 封緘結果を解析できること。
    // [手順] - 平文を封緘して開封する。
    int actual_ret_open = potr_internal_packet_open(&opened, wire, nullptr, nullptr, 0);
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_seal); // [確認_正常系] - 封緘が成功すること。
    EXPECT_EQ(POTR_OK, actual_ret_open); // [確認_正常系] - 開封が成功すること。
    // [確認_正常系] - ヘッダー長が 96 [byte]であること。
    EXPECT_EQ(POTR_PACKET_HEADER_SIZE + sizeof(payload), wire_size);
    EXPECT_EQ(96U, POTR_PACKET_HEADER_SIZE); // [確認_正常系] - ヘッダー定数が 96 であること。
    EXPECT_EQ(0U, opened.tx_counter); // [確認_正常系] - 最初の送出通番が 0 であること。
    EXPECT_EQ(9U, opened.seq_num);    // [確認_正常系] - DATA 通番を保持すること。
    EXPECT_EQ(0, std::memcmp(payload, opened.payload, sizeof(payload))); // [確認_正常系] - 平文が一致すること。
}

// 暗号化の封緘と開封で平文へ復元できることの確認
TEST(packetSealTest, encrypted_round_trip)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session session = {};
    potr_internal_packet_session_hdr identity = {17, 23, 41, 0U, 7};
    uint8_t payload[] = {1, 2, 3, 4};
    uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t wire[128] = {};
    uint8_t plaintext[32] = {};
    potr_packet packet = {};
    potr_packet opened = {};
    size_t wire_size = sizeof(wire);
    potr_internal_tx_session_init(&session);
    // [状態確認] - 暗号化対象の DATA を構築できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&packet, &identity, 9, payload, sizeof(payload), 256U));
    // Pre-Assert
    // Act
    int actual_ret_seal = potr_internal_packet_seal(&session, &packet, key, wire, &wire_size);
    // [状態確認] - 暗号化したワイヤーを解析できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&opened, wire, wire_size));
    // [手順] - 暗号化して開封する。
    int actual_ret_open = potr_internal_packet_open(&opened, wire, key, plaintext, sizeof(plaintext));
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_seal);            // [確認_正常系] - 暗号化が成功すること。
    EXPECT_EQ(POTR_OK, actual_ret_open);            // [確認_正常系] - 認証と復号が成功すること。
    EXPECT_EQ(sizeof(payload), opened.payload_size); // [確認_正常系] - 認証タグを除いた長さになること。
    EXPECT_EQ(0, std::memcmp(payload, opened.payload, sizeof(payload))); // [確認_正常系] - 平文が復元されること。
    EXPECT_EQ(POTR_FLAG_DATA, opened.flags);                      // [確認_正常系] - 認証後に暗号化フラグを除くこと。
    EXPECT_EQ(sizeof(payload), cplat_ntoh16(packet.payload_size)); // [確認_正常系] - 封緘元は平文のままであること。
}

// 平文と暗号化の既定最大ペイロードを含む IPv4 UDP データグラム長の確認
TEST(packetSealTest, default_max_payload_fits_ipv4_udp_datagram)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session plaintext_session = {};
    potr_internal_tx_session encrypted_session = {};
    potr_internal_packet_session_hdr identity = {17, 23, 41, 0U, 7};
    std::vector<uint8_t> plaintext_payload(POTR_DEFAULT_MAX_PAYLOAD, 0x5aU);
    std::vector<uint8_t> encrypted_payload(POTR_DEFAULT_MAX_PAYLOAD - POTR_CRYPTO_TAG_SIZE, 0x5aU);
    uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
    std::array<uint8_t, POTR_PACKET_HEADER_SIZE + POTR_DEFAULT_MAX_PAYLOAD> plaintext_wire = {};
    std::array<uint8_t, POTR_PACKET_HEADER_SIZE + POTR_DEFAULT_MAX_PAYLOAD> encrypted_wire = {};
    potr_packet plaintext_packet = {};
    potr_packet encrypted_packet = {};
    size_t plaintext_wire_len = plaintext_wire.size();
    size_t encrypted_wire_len = encrypted_wire.size();
    potr_internal_tx_session_init(&plaintext_session);
    potr_internal_tx_session_init(&encrypted_session);
    // [状態確認] - 既定上限の平文 DATA を構築できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&plaintext_packet, &identity, 9, plaintext_payload.data(),
                                                         plaintext_payload.size(), 256U));
    // [状態確認] - 認証タグ分を差し引いた暗号化 DATA を構築できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&encrypted_packet, &identity, 10, encrypted_payload.data(),
                                                         encrypted_payload.size(), 256U));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 96 [byte]の AAD を指定して暗号化が 1 回呼ばれること。
    // [Pre-Assert手順] - cplat_crypto_encrypt() から製品 (prod) の処理へ委譲する。
    EXPECT_CALL(mock_cplat, cplat_crypto_encrypt(_, _, _, _, _, _, _, POTR_PACKET_HEADER_SIZE))
        .WillOnce(
            [](uint8_t *out, size_t *dst_size, const uint8_t *in, size_t src_size, const uint8_t *actual_key,
               const uint8_t *nonce, const uint8_t *aad, size_t aad_size)
            {
                return delegate_real_cplat_crypto_encrypt(out, dst_size, in, src_size, actual_key, nonce, aad,
                                                          aad_size);
            });
    // Act
    // [手順] - 平文 1,376 [byte]と暗号化平文 1,360 [byte]を封緘する。
    int plaintext_result = potr_internal_packet_seal(&plaintext_session, &plaintext_packet, nullptr,
                                                     plaintext_wire.data(), &plaintext_wire_len);
    int encrypted_result = potr_internal_packet_seal(&encrypted_session, &encrypted_packet, key, encrypted_wire.data(),
                                                     &encrypted_wire_len);
    // Assert
    EXPECT_EQ(POTR_OK, plaintext_result); // [確認_正常系] - 平文パケットの封緘が成功すること。
    // [確認_正常系] - ヘッダーと既定最大ペイロードの合計長になること。
    EXPECT_EQ(POTR_PACKET_HEADER_SIZE + POTR_DEFAULT_MAX_PAYLOAD, plaintext_wire_len);
    EXPECT_EQ(1472U, plaintext_wire_len); // [確認_正常系] - 平文パケットのワイヤー長が 1,472 [byte]であること。
    // [確認_正常系] - IPv4 と UDP のヘッダーを加えた長さが、Ethernet の MTU の 1,500 [byte]であること。
    EXPECT_EQ(1500U, plaintext_wire_len + 28U);
    EXPECT_EQ(POTR_OK, encrypted_result); // [確認_正常系] - 暗号化パケットの封緘が成功すること。
    EXPECT_EQ(POTR_PACKET_HEADER_SIZE + (POTR_DEFAULT_MAX_PAYLOAD - POTR_CRYPTO_TAG_SIZE) + POTR_CRYPTO_TAG_SIZE,
              encrypted_wire_len);        // [確認_正常系] - ヘッダー、暗号化平文、認証タグの合計長になること。
    EXPECT_EQ(1472U, encrypted_wire_len); // [確認_正常系] - 暗号化パケットのワイヤー長が 1,472 [byte]であること。
    // [確認_正常系] - IPv4 と UDP のヘッダーを加えた長さが、Ethernet の MTU の 1,500 [byte]であること。
    EXPECT_EQ(1500U, encrypted_wire_len + 28U);
}

// PING、経路複製、再送、制御パケットのすべてで nonce を更新することの確認
TEST(packetSealTest, counters_and_nonces_are_unique_for_every_emission)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session session = {};
    potr_internal_packet_session_hdr identity = {17, 23, 41, 0U, 7};
    const uint16_t flags[] = {POTR_FLAG_PING, POTR_FLAG_PING,   POTR_FLAG_DATA, POTR_FLAG_DATA,   POTR_FLAG_DATA,
                              POTR_FLAG_NACK, POTR_FLAG_REJECT, POTR_FLAG_FIN,  POTR_FLAG_FIN_ACK};
    uint8_t payload[] = {1, 2, 3, 4};
    uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
    std::set<std::array<uint8_t, POTR_CRYPTO_NONCE_SIZE>> nonces;
    std::vector<uint64_t> counters;
    int actual_ret[9] = {};
    potr_internal_tx_session_init(&session);
    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_crypto_encrypt() が、POTR_PACKET_HEADER_SIZE の長さの AAD を指定して 9 回呼び出されること。
    // [Pre-Assert手順] - cplat_crypto_encrypt() から、nonce を控えて製品 (prod) の処理へ委譲する。
    EXPECT_CALL(mock_cplat, cplat_crypto_encrypt(_, _, _, _, _, _, _, POTR_PACKET_HEADER_SIZE))
        .Times(9)
        .WillRepeatedly(
            [&](uint8_t *out, size_t *dst_size, const uint8_t *in, size_t src_size, const uint8_t *actual_key,
                const uint8_t *nonce, const uint8_t *aad, size_t aad_size)
            {
                std::array<uint8_t, POTR_CRYPTO_NONCE_SIZE> saved = {};
                std::memcpy(saved.data(), nonce, saved.size());
                nonces.insert(saved);
                uint64_t counter = 0;
                for (size_t i = 4; i < saved.size(); i++)
                {
                    counter = (counter << 8) | saved[i];
                }
                counters.push_back(counter);
                // [Pre-Assert確認_正常系 回数=9] - nonce の先頭がワイヤーの session_id であること。
                EXPECT_EQ(0, std::memcmp(nonce, aad + 16, 4));
                // [Pre-Assert確認_正常系 回数=9] - nonce の後半がワイヤーの tx_counter であること。
                EXPECT_EQ(0, std::memcmp(nonce + 4, aad + 48, 8));
                return delegate_real_cplat_crypto_encrypt(out, dst_size, in, src_size, actual_key, nonce, aad,
                                                          aad_size);
            });
    // Act
    for (size_t i = 0; i < 9; i++)
    {
        potr_packet packet = {};
        uint8_t wire[128] = {};
        size_t wire_size = sizeof(wire);
        // [状態確認] - 同じ next_seq を持つ送出元を構築できること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_build_ping(&packet, &identity, 42, 256U, payload, sizeof(payload)));
        packet.flags = cplat_hton16(flags[i]);
        if (i >= 5)
        {
            packet.payload_size = 0;
            packet.payload = nullptr;
        }
        // [手順] - 同じセッションで PING 2 回、DATA の経路複製と再送、各制御パケットを封緘する。
        actual_ret[i] = potr_internal_packet_seal(&session, &packet, key, wire, &wire_size);
    }
    // Assert
    EXPECT_EQ(9U, nonces.size());   // [確認_正常系] - 同じ鍵で nonce が 9 個すべて異なること。
    ASSERT_EQ(9U, counters.size()); // [確認_正常系] - すべての採番を収集できること。
    for (size_t i = 0; i < 9; i++)
    {
        EXPECT_EQ(POTR_OK, actual_ret[i]); // [確認_正常系 回数=9] - 各送出の封緘が成功すること。
        EXPECT_EQ(i, counters[i]);         // [確認_正常系 回数=9] - 送出ごとに通番が 1 増えること。
    }
}

// 経路複製と再送の封緘ごとに送信時刻を取り直すことの確認
TEST(packetSealTest, clocks_are_sampled_for_each_path_and_retransmission)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session session = {};
    potr_packet packet = {};
    potr_packet emitted[3] = {};
    uint8_t payload = 1;
    packet.protocol_version = cplat_hton32(POTR_PROTOCOL_VERSION);
    packet.payload_size = cplat_hton16(1);
    packet.payload = &payload;
    int64_t seconds = 10;
    uint64_t nanoseconds = 1000;
    ON_CALL(mock_cplat, cplat_utc_time_now(_))
        .WillByDefault(
            [&](cplat_utc_time *out)
            {
                out->tv_sec = seconds++;
                out->tv_nsec = 123;
                return CPLAT_OK;
            }); // [状態] - 呼び出しごとに実時刻の秒部を進める。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                out->tv_sec = static_cast<int64_t>(nanoseconds / 1000000000U);
                out->tv_nsec = (int64_t)(nanoseconds % 1000000000U);
                nanoseconds += 100;
                return CPLAT_OK;
            }); // [状態] - 起点と各送出の単調増加時計を 100 [ns] ずつ進める。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 実時刻を送出ごとに合計 3 回取得すること。
    EXPECT_CALL(mock_cplat, cplat_utc_time_now(_)).Times(3);
    // [Pre-Assert確認_正常系] - 起点と送出ごとに単調増加時計を合計 4 回取得すること。
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_)).Times(4);
    // Act
    // [手順] - 同じ平文から経路複製 2 回と再送 1 回の封緘を行う。
    potr_internal_tx_session_init(&session);
    for (size_t i = 0; i < 3; i++)
    {
        uint8_t wire[128] = {};
        size_t wire_size = sizeof(wire);
        // [状態確認] - 各経路と再送の封緘が成功すること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_seal(&session, &packet, nullptr, wire, &wire_size));
        // [状態確認] - 時刻を解析できること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&emitted[i], wire, wire_size));
    }
    // Assert
    for (size_t i = 0; i < 3; i++)
    {
        EXPECT_EQ(10 + static_cast<int64_t>(i), emitted[i].tx_tv_sec); // [確認_正常系 回数=3] - 実時刻を更新すること。
        EXPECT_EQ(123, emitted[i].tx_tv_nsec); // [確認_正常系 回数=3] - 実時刻のナノ秒部を保持すること。
        // [確認_正常系 回数=3] - emitted[i].time_state が POTR_TIME_STATE_TX_UTC_VALID | POTR_TIME_STATE_ELAPSED_VALID と一致すること。
        EXPECT_EQ(POTR_TIME_STATE_TX_UTC_VALID | POTR_TIME_STATE_ELAPSED_VALID, emitted[i].time_state);
        EXPECT_EQ(0, emitted[i].elapsed_sec); // [確認_正常系 回数=3] - emitted[i].elapsed_sec が 0 であること。
        EXPECT_EQ((i + 1) * 100, emitted[i].elapsed_nsec); // [確認_正常系 回数=3] - 起点からの差分を格納すること。
    }
}

// 時計取得失敗時も既定値で送出を続けることの確認
TEST(packetSealTest, clock_failures_use_sentinels)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session session = {};
    potr_packet packet = {};
    potr_packet emitted[3] = {};
    packet.protocol_version = cplat_hton32(POTR_PROTOCOL_VERSION);
    int actual_ret[3] = {};
    // [状態] - 送出時の実時刻は取得に失敗する。
    ON_CALL(mock_cplat, cplat_utc_time_now(_)).WillByDefault(Return(CPLAT_ERR_UNKNOWN));
    // Pre-Assert
    // [Pre-Assert確認_異常系] - 起点 2 回と送出 3 回の時計取得が呼ばれること。
    // [Pre-Assert手順] - 起点の失敗、送出時計の失敗、起点より前の値を順に用意する。
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillOnce(Return(CPLAT_ERR_UNKNOWN))
        .WillOnce(DoAll(SetArgPointee<0>(cplat_monotonic_time{0, 100}), Return(CPLAT_OK)))
        .WillOnce(DoAll(SetArgPointee<0>(cplat_monotonic_time{0, 200}), Return(CPLAT_OK)))
        .WillOnce(Return(CPLAT_ERR_UNKNOWN))
        .WillOnce(DoAll(SetArgPointee<0>(cplat_monotonic_time{0, 199}), Return(CPLAT_OK)));
    // Act
    // [手順] - 起点失敗、送出時計失敗、時計逆行の各状態で封緘する。
    potr_internal_tx_session_init(&session);
    for (size_t i = 0; i < 3; i++)
    {
        if (i == 1)
        {
            potr_internal_tx_session_init(&session);
        }
        uint8_t wire[128] = {};
        size_t wire_size = sizeof(wire);
        actual_ret[i] = potr_internal_packet_seal(&session, &packet, nullptr, wire, &wire_size);
        // [状態確認] - 既定値を含む送出結果を解析できること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&emitted[i], wire, wire_size));
    }
    // Assert
    for (size_t i = 0; i < 3; i++)
    {
        EXPECT_EQ(POTR_OK, actual_ret[i]);     // [確認_正常系 回数=3] - 時計取得失敗時も封緘が成功すること。
        EXPECT_EQ(0, emitted[i].time_state);   // [確認_異常系 回数=3] - 欠測状態を通知すること。
        EXPECT_EQ(0, emitted[i].tx_tv_sec);    // [確認_異常系 回数=3] - emitted[i].tx_tv_sec が 0 であること。
        EXPECT_EQ(0, emitted[i].tx_tv_nsec);   // [確認_異常系 回数=3] - emitted[i].tx_tv_nsec が 0 であること。
        EXPECT_EQ(0, emitted[i].elapsed_sec);  // [確認_異常系 回数=3] - emitted[i].elapsed_sec が 0 であること。
        EXPECT_EQ(0, emitted[i].elapsed_nsec); // [確認_異常系 回数=3] - emitted[i].elapsed_nsec が 0 であること。
    }
}

// 不正な単調増加時刻を経過時間へ変換しないことの確認
TEST(packetSealTest, malformed_monotonic_times_use_sentinel)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session session = {};
    potr_packet packet = {};
    packet.protocol_version = cplat_hton32(POTR_PROTOCOL_VERSION);
    // [状態] - 実時刻の取得は失敗する。
    ON_CALL(mock_cplat, cplat_utc_time_now(_)).WillByDefault(Return(CPLAT_ERR_UNKNOWN));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 起点の取得と送出の時計取得を 3 組行うこと。
    // [Pre-Assert手順] - 負のナノ秒、範囲外のナノ秒、送出時刻より後の時刻を起点に設定する。
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillOnce(DoAll(SetArgPointee<0>(cplat_monotonic_time{0, -1}), Return(CPLAT_OK)))
        .WillOnce(DoAll(SetArgPointee<0>(cplat_monotonic_time{0, 100}), Return(CPLAT_OK)))
        .WillOnce(DoAll(SetArgPointee<0>(cplat_monotonic_time{0, 1000000000}), Return(CPLAT_OK)))
        .WillOnce(DoAll(SetArgPointee<0>(cplat_monotonic_time{0, 100}), Return(CPLAT_OK)))
        .WillOnce(DoAll(SetArgPointee<0>(cplat_monotonic_time{INT64_MAX, 0}), Return(CPLAT_OK)))
        .WillOnce(DoAll(SetArgPointee<0>(cplat_monotonic_time{0, 100}), Return(CPLAT_OK)));

    // Act
    uint8_t wire[128] = {};
    size_t wire_size = sizeof(wire);
    uint32_t actual_time_state[3] = {};
    for (size_t i = 0; i < 3; i++)
    {
        potr_packet emitted = {};
        potr_internal_tx_session_init(&session);
        // [状態確認] - potr_internal_packet_seal() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_seal(&session, &packet, nullptr, wire, &wire_size));
        // [状態確認] - potr_internal_packet_parse() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&emitted, wire, wire_size));
        actual_time_state[i] = emitted.time_state;
    }

    // Assert
    for (size_t i = 0; i < 3; i++)
    {
        EXPECT_EQ(0U, actual_time_state[i]); // [確認_異常系 回数=3] - 不正な時計値を欠測として通知すること。
    }
}

// 通番、時刻、自局の上限、鍵の番号の書き換えを認証で検出することの確認
TEST(packetSealTest, header_tampering_fails_authentication)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session session = {};
    potr_packet packet = {};
    uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t wire[128] = {};
    size_t wire_size = sizeof(wire);
    const size_t offsets[] = {33, 34, 43, 47, 55, 63, 71, 79, 87, 95};
    int actual_ret[10] = {};
    packet.protocol_version = cplat_hton32(POTR_PROTOCOL_VERSION);
    potr_internal_tx_session_init(&session);
    // [状態確認] - 認証タグだけを持つパケットの準備が成功すること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_seal(&session, &packet, key, wire, &wire_size));
    // Pre-Assert
    // Act
    for (size_t i = 0; i < 10; i++)
    {
        std::array<uint8_t, 128> tampered = {};
        std::memcpy(tampered.data(), wire, wire_size);
        tampered[offsets[i]] ^= 1;
        potr_packet opened = {};
        uint8_t plaintext[1] = {};
        // [状態確認] - 改ざん後のヘッダーを解析できること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&opened, tampered.data(), wire_size));

        // [手順] - max_receive_payload、key_number、member_id、tx_counter_high、tx_counter、UTC、経過時間、session_tv_nsec を書き換えて開封する。
        actual_ret[i] = potr_internal_packet_open(&opened, tampered.data(), key, plaintext, sizeof(plaintext));
    }
    // Assert
    for (int actual : actual_ret)
    {
        EXPECT_EQ(POTR_ERR_PROTOCOL, actual); // [確認_異常系 回数=10] - 各ヘッダー改ざんが認証失敗になること。
    }
}

// 4096 通番の窓が重複と窓外を拒否し、窓内の逆順を受理することの確認
TEST(packetSealTest, replay_window_handles_reordering_and_large_advances)
{
    // Arrange
    potr_internal_replay_window window = {};
    potr_packet packet = {};
    const uint64_t counters[] = {0, 0, 4095, 1, 1, 4096, 0, 5000, 904, 905, 4999, 5000};
    const int expected[] = {POTR_OK, POTR_ERR_PROTOCOL, POTR_OK, POTR_OK, POTR_ERR_PROTOCOL, POTR_OK, POTR_ERR_PROTOCOL,
                            POTR_OK, POTR_ERR_PROTOCOL, POTR_OK, POTR_OK, POTR_ERR_PROTOCOL};
    int actual_ret[12] = {};
    packet.session_id = 1;
    // Pre-Assert
    // Act
    // [手順] - 窓境界、順序逆転、4096 個を超える進行と重複を順に検査する。
    for (size_t i = 0; i < 12; i++)
    {
        packet.tx_counter = counters[i];
        actual_ret[i] = potr_internal_replay_window_accept(&window, &packet);
    }
    // Assert
    for (size_t i = 0; i < 12; i++)
    {
        EXPECT_EQ(expected[i], actual_ret[i]); // [確認_正常系 回数=12] - 各通番の受理と破棄が期待どおりであること。
    }
    EXPECT_EQ(5000U, window.highest.lo); // [確認_正常系] - 最大通番を保持すること。
    EXPECT_EQ(0U, window.highest.hi);    // [確認_正常系] - 最大通番の上位 64 ビットが 0 であること。
}

// 相手セッション変更で記録を初期化し、旧セッションを受理しないことの確認
TEST(packetSealTest, replay_window_resets_for_new_session)
{
    // Arrange
    potr_internal_replay_window window = {};
    potr_packet packet = {};
    int actual_ret[5] = {};
    // Pre-Assert
    // Act
    // [手順] - 識別子と開始時刻の更新で同じ通番を受信し、最後に旧セッションを受信する。
    packet.tx_counter = 1000;
    actual_ret[0] = potr_internal_replay_window_accept(&window, &packet);
    packet.session_id = 1;
    packet.tx_counter = 0;
    actual_ret[1] = potr_internal_replay_window_accept(&window, &packet);
    actual_ret[2] = potr_internal_replay_window_accept(&window, &packet);
    packet.session_tv_sec = 1;
    packet.session_id = 0;
    actual_ret[3] = potr_internal_replay_window_accept(&window, &packet);
    packet.session_tv_sec = 0;
    actual_ret[4] = potr_internal_replay_window_accept(&window, &packet);
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret[0]);           // [確認_正常系] - 最初のセッションを受理すること。
    EXPECT_EQ(POTR_OK, actual_ret[1]);           // [確認_正常系] - 識別子更新後の通番 0 を受理すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret[2]); // [確認_異常系] - 同一セッションの重複は破棄すること。
    EXPECT_EQ(POTR_OK, actual_ret[3]);           // [確認_正常系] - 開始時刻更新後の通番 0 を受理すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret[4]); // [確認_異常系] - 旧セッションでは窓を戻さないこと。
}

// 平文パケットではリプレイの検査と記録を行わないことの確認
TEST(packetSealTest, plaintext_does_not_change_replay_window)
{
    // Arrange
    potr_internal_replay_window window = {};
    potr_internal_replay_window before = window;
    potr_packet packet = {};
    uint8_t header[POTR_PACKET_HEADER_SIZE] = {};
    int actual_ret[2] = {};
    // Pre-Assert
    // Act
    // [手順] - 同じ平文パケットを 2 回受信する。
    actual_ret[0] = thread_recv_replay_packet(&window, &packet, header);
    actual_ret[1] = thread_recv_replay_packet(&window, &packet, header);
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret[0]);                           // [確認_正常系] - 初回を受理すること。
    EXPECT_EQ(POTR_OK, actual_ret[1]);                           // [確認_正常系] - 同じ平文通番も受理すること。
    EXPECT_EQ(0, std::memcmp(&before, &window, sizeof(window))); // [確認_正常系] - 窓を変更しないこと。
}

// 複数スレッドで採番しても送出通番が重複しないことの確認
TEST(packetSealTest, concurrent_sealing_does_not_duplicate_counters)
{
    // Arrange
    potr_internal_tx_session session = {};
    potr_internal_packet_session_hdr identity = {17, 23, 41, 0U, 7};
    potr_packet packet = {};
    uint8_t payload = 1;
    std::array<std::thread, 4> workers;
    uint64_t counters[4][64] = {};
    int failures[4] = {};
    potr_internal_tx_session_init(&session);
    // [状態確認] - 並行送出元の PING が構築できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_ping(&packet, &identity, 42, 256U, &payload, 1));
    // Pre-Assert
    // Act
    for (size_t thread = 0; thread < 4; thread++)
    {
        workers[thread] = std::thread(
            [&, thread]
            {
                for (size_t i = 0; i < 64; i++)
                {
                    uint8_t wire[128] = {};
                    size_t wire_size = sizeof(wire);
                    potr_packet opened = {};
                    if (potr_internal_packet_seal(&session, &packet, nullptr, wire, &wire_size) != POTR_OK ||
                        potr_internal_packet_parse(&opened, wire, wire_size) != POTR_OK)
                    {
                        failures[thread]++;
                    }
                    counters[thread][i] = opened.tx_counter;
                }
            });
    }
    for (auto &worker : workers)
    {
        worker.join();
    }
    // [手順] - 4 スレッドから各 64 回封緘する。
    std::set<uint64_t> unique;
    for (const auto &row : counters)
    {
        unique.insert(std::begin(row), std::end(row));
    }
    // Assert
    for (int failure : failures)
    {
        EXPECT_EQ(0, failure); // [確認_正常系 回数=4] - 各スレッドで封緘と解析の失敗がないこと。
    }
    EXPECT_EQ(256U, unique.size()); // [確認_正常系] - 256 回の通番がすべて異なること。
    EXPECT_EQ(0U, session.next_counter_hi); // [確認_正常系] - session.next_counter_hi が 0 であること。
    // [確認_正常系] - session.next_counter_lo が 256 であること。(送出した回数だけ番号が進むことの確認)
    EXPECT_EQ(256U, session.next_counter_lo);
}

// 128 ビットの上限に達した送出番号を消費せず、通知継続不能の経路で送信を禁止することの確認 (AC-28)
TEST(packetSealTest, counter_exhaustion_stops_session_without_wrapping)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_packet packet = {};
    uint8_t wire[128] = {};
    size_t wire_size = sizeof(wire);
    packet.protocol_version = cplat_hton32(POTR_PROTOCOL_VERSION);
    ctx.tx_session.next_counter_hi = UINT64_MAX;
    ctx.tx_session.next_counter_lo = UINT64_MAX - 1U;
    // [状態確認] - 最後の有効な 128 ビット番号 (UINT128_MAX - 1) を採番できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_seal(&ctx.tx_session, &packet, nullptr, wire, &wire_size));
    std::array<uint8_t, 128> before = {};
    std::memcpy(before.data(), wire, sizeof(wire));
    // Pre-Assert
    // [Pre-Assert確認_異常系] - 枯渇時に実時刻を取得しないこと。
    EXPECT_CALL(mock_cplat, cplat_utc_time_now(_)).Times(0);
    // [Pre-Assert確認_異常系] - 枯渇時に単調増加時計を取得しないこと。
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_)).Times(0);
    // [Pre-Assert確認_異常系] - 枯渇時に暗号化を行わないこと。
    EXPECT_CALL(mock_cplat, cplat_crypto_encrypt(_, _, _, _, _, _, _, _)).Times(0);
    // [Pre-Assert確認_異常系] - 送信待機を切断理由で 1 回解除すること。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_abort(&ctx.send_queue, POTR_ERR_DISCONNECTED)).Times(1);
    // Act
    // [手順] - 128 ビット上限に達したセッションを封緘する。
    int actual_ret = potr_internal_packet_seal_for_context(&ctx, &ctx.tx_session, &packet, wire, &wire_size);
    // Assert
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret); // [確認_異常系] - 送出を禁止すること。
    // [確認_異常系] - ctx.tx_session.next_counter_hi が UINT64_MAX であること。
    EXPECT_EQ(UINT64_MAX, ctx.tx_session.next_counter_hi);
    // [確認_異常系] - ctx.tx_session.next_counter_lo が UINT64_MAX であること。(番号を 0 に戻さないことの確認)
    EXPECT_EQ(UINT64_MAX, ctx.tx_session.next_counter_lo);
    // [確認_異常系] - 以降のサービス送信を切断として拒否すること。
    EXPECT_EQ(POTR_ERR_DISCONNECTED, cplat_atomic_load_i32(&ctx.fatal_error, CPLAT_MEMORY_ORDER_RELAXED));
    EXPECT_EQ(0, std::memcmp(before.data(), wire, sizeof(wire))); // [確認_異常系] - 出力ワイヤーを変更しないこと。
}

// サービスの封緘が、宛先の種類によらず、そのたびの自局の上限をヘッダーへ載せることの確認 (AC-30)
TEST(packetSealTest, seals_current_payload_limit_for_every_destination)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    potr_packet packet = {};
    ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
    ctx.service.encrypt_enabled = 1;
    ctx.global.max_payload = 1376U;
    peer.member_id = 2U;
    packet.protocol_version = cplat_hton32(POTR_PROTOCOL_VERSION);
    packet.max_receive_payload = cplat_hton16(99U);
    potr_internal_tx_session_init(&ctx.tx_session);
    // [状態] - 自局の上限が 1376 で、控えのパケットに別の値 99 が残っているサービスを用意する。
    const auto limit_of = [](const std::array<uint8_t, 128> &wire)
    { return static_cast<unsigned int>((wire[32] << 8) | wire[33]); };

    // Pre-Assert

    // Act
    std::array<uint8_t, 128> service_wire = {};
    std::array<uint8_t, 128> peer_wire = {};
    std::array<uint8_t, 128> resent_wire = {};
    size_t service_size = service_wire.size();
    size_t peer_size = peer_wire.size();
    size_t resent_size = resent_wire.size();
    // [手順] - サービスの宛先と、GROUP の相手宛てに封緘する。
    int service_ret =
        potr_internal_packet_seal_for_context(&ctx, &ctx.tx_session, &packet, service_wire.data(), &service_size);
    int peer_ret = potr_internal_packet_seal_for_group_peer(&ctx, &peer, &packet, peer_wire.data(), &peer_size);
    ctx.global.max_payload = 700U; // [手順] - 自局の上限を 700 に変える。
    // [手順] - 同じパケットを、再送と同じく封緘し直す。
    int resent_ret =
        potr_internal_packet_seal_for_context(&ctx, &ctx.tx_session, &packet, resent_wire.data(), &resent_size);

    // Assert
    EXPECT_EQ(POTR_OK, service_ret); // [確認_正常系] - サービスの宛先への封緘の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, peer_ret);    // [確認_正常系] - GROUP の相手宛ての封緘の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, resent_ret);  // [確認_正常系] - 封緘し直しの戻り値が POTR_OK であること。
    // [確認_正常系] - サービスの宛先のヘッダーが 1376 であること。
    EXPECT_EQ(1376U, limit_of(service_wire));
    EXPECT_EQ(1376U, limit_of(peer_wire)); // [確認_正常系] - GROUP の相手宛てのヘッダーが 1376 であること。
    // [確認_正常系] - 封緘し直したヘッダーが、変えた後の 700 であること。
    EXPECT_EQ(700U, limit_of(resent_wire));
}

// N:1 の 128 ビット通番枯渇が対象ピアの切断要求となり、別ピアの送信を止めないことの確認
TEST(packetSealTest, multi_peer_exhaustion_requests_only_peer_disconnect)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    potr_packet packet = {};
    uint8_t wire[128] = {};
    size_t wire_size = sizeof(wire);
    ctx.is_multi_peer = 1;
    peer.tx_session.next_counter_hi = UINT64_MAX;
    peer.tx_session.next_counter_lo = UINT64_MAX;
    // Pre-Assert
    // [Pre-Assert確認_異常系] - サービス全体の送信待機を解除しないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_abort(_, _)).Times(0);
    // Act
    // [手順] - ピア固有の送出通番の枯渇を検出する。
    int actual_ret = potr_internal_packet_seal_for_context(&ctx, &peer.tx_session, &packet, wire, &wire_size);
    // Assert
    EXPECT_EQ(POTR_ERR_DISCONNECTED, actual_ret); // [確認_異常系] - 当該セッションの送出を拒否すること。
    // [確認_異常系] - 呼び出し元が論理切断するための要求を設定すること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&peer.tx_session.exhausted, CPLAT_MEMORY_ORDER_RELAXED));
    // [確認_正常系] - 別ピアが使うサービスを停止しないこと。
    EXPECT_EQ(POTR_OK, cplat_atomic_load_i32(&ctx.fatal_error, CPLAT_MEMORY_ORDER_RELAXED));
}

// 欠測した送信時刻メタデータを正規形で送出し、受信できることの確認
TEST(packetSealTest, missing_time_metadata_is_zero_and_accepted)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session session = {};
    potr_packet packet = {};
    uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t wire[128] = {};
    uint8_t plaintext[1] = {};
    size_t wire_size = sizeof(wire);
    packet.protocol_version = cplat_hton32(POTR_PROTOCOL_VERSION);

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_utc_time_now() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_utc_time_now() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_utc_time_now(_)).WillOnce(Return(CPLAT_ERR_UNKNOWN));
    // [Pre-Assert確認_異常系] - cplat_monotonic_time_now() が 1 回呼び出されること。
    // [Pre-Assert手順] - cplat_monotonic_time_now() から CPLAT_ERR_UNKNOWN を返す。
    EXPECT_CALL(mock_cplat, cplat_monotonic_time_now(_)).WillOnce(Return(CPLAT_ERR_UNKNOWN));

    // Act
    // [状態確認] - 欠測時刻を含む認証済みパケットを作成できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_seal(&session, &packet, key, wire, &wire_size));
    // [状態確認] - 欠測メタデータを解析できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&packet, wire, wire_size));
    // Pre-Assert_2
    // Act_2
    // [手順] - 認証済みの制御パケットを開封する。
    int actual_ret = potr_internal_packet_open(&packet, wire, key, plaintext, sizeof(plaintext));
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);    // [確認_正常系] - 欠測メタデータを含むパケットを受理すること。
    EXPECT_EQ(0U, packet.time_state);  // [確認_正常系] - packet.time_state が 0 であること。
    EXPECT_EQ(0, packet.tx_tv_sec);    // [確認_正常系] - packet.tx_tv_sec が 0 であること。
    EXPECT_EQ(0, packet.tx_tv_nsec);   // [確認_正常系] - packet.tx_tv_nsec が 0 であること。
    EXPECT_EQ(0, packet.elapsed_sec);  // [確認_正常系] - packet.elapsed_sec が 0 であること。
    EXPECT_EQ(0, packet.elapsed_nsec); // [確認_正常系] - packet.elapsed_nsec が 0 であること。
}

// セッション採用時は認証直後の通番を保持し、追跡再開時は異なるセッションへ初期化することの確認
TEST(packetSealTest, preparing_session_preserves_authenticated_packet_and_resets_different_session)
{
    // Arrange
    potr_internal_replay_window window = {};
    potr_packet packet = {};
    packet.session_tv_sec = 10;
    // [状態確認] - 認証直後に記録した通番を用意できること。
    ASSERT_EQ(POTR_OK, potr_internal_replay_window_accept(&window, &packet));
    // Pre-Assert
    // Act
    // [手順] - 採用済みセッションを準備し、追跡再開時に異なるセッションへ切り替える。
    potr_internal_replay_window_prepare(&window, &packet);
    int actual_ret_same = potr_internal_replay_window_accept(&window, &packet);
    packet.session_tv_sec = 1;
    potr_internal_replay_window_prepare(&window, &packet);
    int actual_ret_new = potr_internal_replay_window_accept(&window, &packet);
    int actual_ret_duplicate = potr_internal_replay_window_accept(&window, &packet);
    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_same); // [確認_異常系] - 採用時に初回の受信記録を失わないこと。
    EXPECT_EQ(POTR_OK, actual_ret_new); // [確認_正常系] - 追跡を再開するセッションの時刻が小さくても受理すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_duplicate); // [確認_異常系] - 初期化後も重複を拒否すること。
}

// 送出上限を相乗りした暗号化 DATA で ack_num と POTR_FLAG_SEND_LIMIT が AAD として保護されることの確認
TEST(packetSealTest, encrypted_data_send_limit_protects_ack_num_and_flags)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session session = {};
    potr_internal_packet_session_hdr identity = {17, 23, 41, 0U, 7};
    uint8_t payload[] = {0x11U, 0x22U, 0x33U, 0x44U};
    uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t wire[128] = {};
    uint8_t tampered_ack[128] = {};
    uint8_t tampered_flags[128] = {};
    uint8_t plaintext[32] = {};
    potr_packet packet = {};
    potr_packet opened_ok = {};
    potr_packet opened_bad_ack = {};
    potr_packet opened_bad_flags = {};
    size_t wire_size = sizeof(wire);
    potr_internal_tx_session_init(&session);
    // [状態確認] - DATA パケットを構築できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&packet, &identity, 9U, payload, sizeof(payload), 256U));
    // [状態] - POTR_FLAG_SEND_LIMIT と送出上限 0x12345678 を設定する。
    packet.flags = (uint16_t)(packet.flags | cplat_hton16(POTR_FLAG_SEND_LIMIT));
    packet.ack_num = cplat_hton32(0x12345678U);
    // Pre-Assert
    // Act
    int actual_ret_seal = potr_internal_packet_seal(&session, &packet, key, wire, &wire_size);
    // [状態確認] - potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&opened_ok, wire, wire_size));
    int actual_ret_open = potr_internal_packet_open(&opened_ok, wire, key, plaintext, sizeof(plaintext));
    // [手順] - 改ざん前の暗号化 DATA を開封する。
    std::memcpy(tampered_ack, wire, wire_size);
    tampered_ack[27] ^= 0x01U; // [状態] - ヘッダー内の ack_num (オフセット 24..27) を 1 ビット改ざんする。
    // [状態確認] - potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&opened_bad_ack, tampered_ack, wire_size));
    int actual_ret_bad_ack =
        potr_internal_packet_open(&opened_bad_ack, tampered_ack, key, plaintext, sizeof(plaintext));
    std::memcpy(tampered_flags, wire, wire_size);
    tampered_flags[28] ^= 0x10U; // [状態] - ヘッダー内の flags (オフセット 28..29) の POTR_FLAG_SEND_LIMIT を反転する。
    // [状態確認] - potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&opened_bad_flags, tampered_flags, wire_size));
    // [手順] - ack_num と flags をそれぞれ改ざんして開封を試みる。
    int actual_ret_bad_flags =
        potr_internal_packet_open(&opened_bad_flags, tampered_flags, key, plaintext, sizeof(plaintext));
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_seal); // [確認_正常系] - 暗号化に成功すること。
    EXPECT_EQ(POTR_OK, actual_ret_open); // [確認_正常系] - 改ざん前の開封に成功すること。
    // [確認_正常系] - 復号後に POTR_FLAG_ENCRYPTED のみが外れ、POTR_FLAG_SEND_LIMIT が残ること。
    EXPECT_EQ((uint16_t)(POTR_FLAG_DATA | POTR_FLAG_SEND_LIMIT), opened_ok.flags);
    EXPECT_EQ(0x12345678U, opened_ok.ack_num); // [確認_正常系] - 送出上限が復元されること。
    EXPECT_EQ(0, std::memcmp(payload, opened_ok.payload, sizeof(payload))); // [確認_正常系] - 平文が一致すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_bad_ack);   // [確認_異常系] - ack_num の改ざんで認証に失敗すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret_bad_flags); // [確認_異常系] - flags の改ざんで認証に失敗すること。
}

// PSK セッション鍵導出が決定的で、サービス ID・メンバー ID・セッション・宛先種別の違いで別鍵を導出することの確認
TEST(packetSealTest, psk_derive_session_key_separates_context_and_is_deterministic)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    uint8_t psk[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t k_base[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t k_same[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t k_svc[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t k_sender[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t k_session[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t k_shared[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t k_dest[POTR_CRYPTO_KEY_SIZE] = {};
    std::memset(psk, 0x42, sizeof(psk));

    // Pre-Assert

    // Act
    const potr_internal_u128 gen0 = {0U, 0U};
    const potr_internal_u128 gen1 = {0U, 1U};
    uint8_t k_gen1[POTR_CRYPTO_KEY_SIZE] = {};
    // [手順] - 基準の条件を指定して potr_internal_psk_derive_session_key() を呼び出す。
    // [状態確認] - potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(psk, 1001, 1U, 10, 20, 30U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 2U, gen0, k_base));
    // [手順] - 基準と同じ条件をもう一度指定して potr_internal_psk_derive_session_key() を呼び出す。
    // [状態確認] - potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(psk, 1001, 1U, 10, 20, 30U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 2U, gen0, k_same));
    // [手順] - サービス ID だけを 1002 に変えて potr_internal_psk_derive_session_key() を呼び出す。
    // [状態確認] - potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(psk, 1002, 1U, 10, 20, 30U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 2U, gen0, k_svc));
    // [手順] - 送信者のメンバー ID だけを 9 に変えて potr_internal_psk_derive_session_key() を呼び出す。
    // [状態確認] - potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(psk, 1001, 9U, 10, 20, 30U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 2U, gen0, k_sender));
    // [手順] - セッション識別子だけを 31 に変えて potr_internal_psk_derive_session_key() を呼び出す。
    // [状態確認] - potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(psk, 1001, 1U, 10, 20, 31U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 2U, gen0, k_session));
    // [手順] - 宛先の種別を共有に、宛先のメンバー ID を 0 に変えて potr_internal_psk_derive_session_key() を呼び出す。
    // [状態確認] - potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(psk, 1001, 1U, 10, 20, 30U,
                                                            POTR_INTERNAL_PSK_DEST_SHARED, 0U, gen0, k_shared));
    // [手順] - 宛先のメンバー ID だけを 3 に変えて potr_internal_psk_derive_session_key() を呼び出す。
    // [状態確認] - potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(psk, 1001, 1U, 10, 20, 30U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 3U, gen0, k_dest));
    // [手順] - 鍵の世代だけを 1 に変えて potr_internal_psk_derive_session_key() を呼び出す。
    // [状態確認] - potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(psk, 1001, 1U, 10, 20, 30U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 2U, gen1, k_gen1));

    // Assert
    // [確認_正常系] - k_same が k_base と一致すること。(同じ条件から同じ鍵を導出することの確認)
    EXPECT_EQ(0, std::memcmp(k_base, k_same, sizeof(k_base)));
    // [確認_正常系] - k_svc が k_base と一致しないこと。(サービス ID が鍵に反映されることの確認)
    EXPECT_NE(0, std::memcmp(k_base, k_svc, sizeof(k_base)));
    // [確認_正常系] - k_sender が k_base と一致しないこと。(送信者のメンバー ID が鍵に反映されることの確認)
    EXPECT_NE(0, std::memcmp(k_base, k_sender, sizeof(k_base)));
    // [確認_正常系] - k_session が k_base と一致しないこと。(セッション識別子が鍵に反映されることの確認)
    EXPECT_NE(0, std::memcmp(k_base, k_session, sizeof(k_base)));
    // [確認_正常系] - k_shared が k_base と一致しないこと。(宛先の種別が鍵に反映されることの確認)
    EXPECT_NE(0, std::memcmp(k_base, k_shared, sizeof(k_base)));
    // [確認_正常系] - k_dest が k_base と一致しないこと。(宛先のメンバー ID が鍵に反映されることの確認)
    EXPECT_NE(0, std::memcmp(k_base, k_dest, sizeof(k_base)));
    // [確認_正常系] - k_gen1 が k_base と一致しないこと。(鍵の世代が鍵に反映されることの確認)
    EXPECT_NE(0, std::memcmp(k_base, k_gen1, sizeof(k_base)));
    // [確認_正常系] - psk が k_base と一致しないこと。(事前共有鍵をそのまま使わないことの確認)
    EXPECT_NE(0, std::memcmp(k_base, psk, sizeof(k_base)));
    // [確認_正常系] - multicast の POTR_ROLE_SENDER が送るパケットに対する potr_internal_psk_packet_dest() の戻り値が POTR_INTERNAL_PSK_DEST_SHARED であること。
    EXPECT_EQ(POTR_INTERNAL_PSK_DEST_SHARED, potr_internal_psk_packet_dest(POTR_TYPE_MULTICAST, POTR_ROLE_SENDER, 1));
    // [確認_正常系] - multicast の POTR_ROLE_RECEIVER が受けるパケットに対する potr_internal_psk_packet_dest() の戻り値が POTR_INTERNAL_PSK_DEST_SHARED であること。
    EXPECT_EQ(POTR_INTERNAL_PSK_DEST_SHARED, potr_internal_psk_packet_dest(POTR_TYPE_MULTICAST, POTR_ROLE_RECEIVER, 0));
    // [確認_正常系] - multicast の POTR_ROLE_RECEIVER が送るパケットに対する potr_internal_psk_packet_dest() の戻り値が POTR_INTERNAL_PSK_DEST_UNICAST であること。
    EXPECT_EQ(POTR_INTERNAL_PSK_DEST_UNICAST, potr_internal_psk_packet_dest(POTR_TYPE_MULTICAST, POTR_ROLE_RECEIVER, 1));
    // [確認_正常系] - multicast の POTR_ROLE_SENDER が受けるパケットに対する potr_internal_psk_packet_dest() の戻り値が POTR_INTERNAL_PSK_DEST_UNICAST であること。
    EXPECT_EQ(POTR_INTERNAL_PSK_DEST_UNICAST, potr_internal_psk_packet_dest(POTR_TYPE_MULTICAST, POTR_ROLE_SENDER, 0));
}

// HKDF info の固定長バイト列 (PSK 78 B、CERT 79 B、GROUP 80 B) が最終仕様と一致することの確認 (AC-17 / AC-28)
TEST(packetSealTest, hkdf_info_matches_exact_spec_bytes)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    uint8_t secret[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t out[POTR_CRYPTO_KEY_SIZE] = {};
    std::memset(secret, 0x33, sizeof(secret));
    const potr_internal_u128 gen = {UINT64_C(0x00000123456789AB), UINT64_C(0xCDEF0123456789AB)};
    std::vector<uint8_t> psk_info;
    std::vector<uint8_t> cert_info;
    std::vector<uint8_t> group_info;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_hkdf_sha256() が、長さ POTR_CRYPTO_KEY_SIZE の出力と入力鍵、空のソルトを指定して 3 回呼び出されること。
    // [Pre-Assert手順] - cplat_hkdf_sha256() から、渡された info を控えて製品 (prod) の処理へ委譲する。
    EXPECT_CALL(mock_cplat, cplat_hkdf_sha256(_, POTR_CRYPTO_KEY_SIZE, _, POTR_CRYPTO_KEY_SIZE, nullptr, 0U, _, _))
        .Times(3)
        .WillOnce(
            [&](uint8_t *ko, size_t ks, const uint8_t *ik, size_t iks, const uint8_t *s, size_t ss, const uint8_t *info,
                size_t is)
            {
                psk_info.assign(info, info + is);
                return delegate_real_cplat_hkdf_sha256(ko, ks, ik, iks, s, ss, info, is);
            })
        .WillOnce(
            [&](uint8_t *ko, size_t ks, const uint8_t *ik, size_t iks, const uint8_t *s, size_t ss, const uint8_t *info,
                size_t is)
            {
                cert_info.assign(info, info + is);
                return delegate_real_cplat_hkdf_sha256(ko, ks, ik, iks, s, ss, info, is);
            })
        .WillOnce(
            [&](uint8_t *ko, size_t ks, const uint8_t *ik, size_t iks, const uint8_t *s, size_t ss, const uint8_t *info,
                size_t is)
            {
                group_info.assign(info, info + is);
                return delegate_real_cplat_hkdf_sha256(ko, ks, ik, iks, s, ss, info, is);
            });

    // Act
    // [手順] - 宛先の種別にユニキャストを指定して potr_internal_psk_derive_session_key() を呼び出す。
    // [状態確認] - potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(secret, 1001, 1U, 10, 20, 30U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 2U, gen, out));
    // [手順] - 宛先の種別にユニキャストを指定して potr_internal_cert_derive_session_key() を呼び出す。
    // [状態確認] - potr_internal_cert_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_cert_derive_session_key(secret, 1001, 1U, 10, 20, 30U,
                                                             POTR_INTERNAL_PSK_DEST_UNICAST, 2U, gen, out));
    // [手順] - 宛先の種別に共有を指定して potr_internal_group_derive_session_key() を呼び出す。
    // [状態確認] - potr_internal_group_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_group_derive_session_key(secret, 1001, 1U, 10, 20, 30U,
                                                              POTR_INTERNAL_PSK_DEST_SHARED, 2U, gen, out));

    // Assert
    const std::vector<uint8_t> expected_suffix_unicast = {
        0x00, 0x00, 0x00, 0x08,                         // protocol_version = 8
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0xE9, // service_id = 1001
        0x00, 0x00, 0x00, 0x01,                         // sender_member_id = 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0A, // session_tv_sec = 10
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x14, // session_tv_nsec = 20
        0x00, 0x00, 0x00, 0x1E,                         // session_id = 30
        0x01,                                           // dest_kind = 1 (unicast)
        0x00, 0x00, 0x00, 0x02,                         // dest_member_id = 2
        0x00, 0x00, 0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, // key_generation high
        0xCD, 0xEF, 0x01, 0x23, 0x45, 0x67, 0x89, 0xAB  // key_generation low
    };
    const std::vector<uint8_t> expected_suffix_shared = {
        0x00, 0x00, 0x00, 0x08,                         // protocol_version = 8
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0xE9, // service_id = 1001
        0x00, 0x00, 0x00, 0x01,                         // sender_member_id = 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0A, // session_tv_sec = 10
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x14, // session_tv_nsec = 20
        0x00, 0x00, 0x00, 0x1E,                         // session_id = 30
        0x02,                                           // dest_kind = 2 (shared)
        0x00, 0x00, 0x00, 0x00,                         // dest_member_id = 0 (forced for shared)
        0x00, 0x00, 0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, // key_generation high
        0xCD, 0xEF, 0x01, 0x23, 0x45, 0x67, 0x89, 0xAB  // key_generation low
    };
    // [状態確認] - expected_suffix_unicast が 57 [byte] であること。(方式名を除く部分の期待値の長さの確認)
    ASSERT_EQ(57U, expected_suffix_unicast.size());
    // [状態確認] - expected_suffix_shared が 57 [byte] であること。(方式名を除く部分の期待値の長さの確認)
    ASSERT_EQ(57U, expected_suffix_shared.size());

    // PSK info: 78 bytes
    std::vector<uint8_t> expected_psk(reinterpret_cast<const uint8_t *>("porter-psk-session-v8"),
                                      reinterpret_cast<const uint8_t *>("porter-psk-session-v8") + 21U);
    expected_psk.insert(expected_psk.end(), expected_suffix_unicast.begin(), expected_suffix_unicast.end());
    EXPECT_EQ(expected_psk, psk_info); // [確認_正常系] - PSK info が仕様どおりの 78 バイトであること。

    // CERT info: 79 bytes
    std::vector<uint8_t> expected_cert(reinterpret_cast<const uint8_t *>("porter-cert-session-v8"),
                                       reinterpret_cast<const uint8_t *>("porter-cert-session-v8") + 22U);
    expected_cert.insert(expected_cert.end(), expected_suffix_unicast.begin(), expected_suffix_unicast.end());
    EXPECT_EQ(expected_cert, cert_info); // [確認_正常系] - CERT info が仕様どおりの 79 バイトであること。

    // GROUP info: 80 bytes
    std::vector<uint8_t> expected_group(reinterpret_cast<const uint8_t *>("porter-group-session-v8"),
                                        reinterpret_cast<const uint8_t *>("porter-group-session-v8") + 23U);
    expected_group.insert(expected_group.end(), expected_suffix_shared.begin(), expected_suffix_shared.end());
    EXPECT_EQ(expected_group, group_info); // [確認_正常系] - GROUP info が仕様どおりの 80 バイトであること。
}

// 2^23 世代境界と 2^96 折り返し境界をまたいで送受信でき、RFC 9000 A.3 復元と窓が動作することの確認 (AC-28)
TEST(packetSealTest, generation_and_96bit_wrap_boundaries_round_trip_and_reorder)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session tx = {};
    potr_internal_replay_window window = {};
    potr_internal_seal_key_spec spec = {};
    potr_internal_packet_session_hdr id = {1001, 100, 77U, 1U, 200};
    potr_packet base_pkt = {};
    uint8_t payload[] = {0xAA, 0xBB, 0xCC, 0xDD};
    std::memset(spec.secret, 0x55, sizeof(spec.secret));
    spec.kind = POTR_INTERNAL_SEAL_KEY_PSK;
    spec.dest_kind = POTR_INTERNAL_PSK_DEST_UNICAST;
    spec.service_id = 1001;
    spec.sender_member_id = 1U;
    spec.dest_member_id = 2U;
    spec.session_tv_sec = 100;
    spec.session_tv_nsec = 200;
    spec.session_id = 77U;
    potr_internal_tx_session_init(&tx);
    // [状態] - 封緘する平文のパケットを構築する。
    // [状態確認] - potr_internal_packet_build_packed() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&base_pkt, &id, 1U, payload, sizeof(payload), 256U));

    // Pre-Assert

    // Act & Assert
    // 1. 2^23 - 1 と 2^23 の境界 (鍵の世代 0 -> 1)
    tx.next_counter_hi = 0U;
    tx.next_counter_lo = (UINT64_C(1) << 23) - 1U;
    uint8_t wire_before[128] = {};
    uint8_t wire_after[128] = {};
    size_t size_before = sizeof(wire_before);
    size_t size_after = sizeof(wire_after);
    // [確認_正常系] - 番号 2^23 - 1 を割り当てる potr_internal_packet_seal_derived() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_seal_derived(&tx, &base_pkt, &spec, wire_before, &size_before));
    // [確認_正常系] - 番号 2^23 を割り当てる potr_internal_packet_seal_derived() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_seal_derived(&tx, &base_pkt, &spec, wire_after, &size_after));

    // 順序を逆転させて受信 (2^23 を先、2^23 - 1 を後)
    potr_packet p_after = {};
    potr_packet p_before = {};
    uint8_t plain[32] = {};
    // [状態確認] - 境界後のパケットに対する potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&p_after, wire_after, size_after));
    // [状態確認] - 境界前のパケットに対する potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&p_before, wire_before, size_before));
    EXPECT_EQ(UINT64_C(1) << 23, p_after.tx_counter);       // [確認_正常系] - 境界後の番号が 2^23 であること。
    EXPECT_EQ((UINT64_C(1) << 23) - 1U, p_before.tx_counter); // [確認_正常系] - 境界前の番号が 2^23 - 1 であること。

    uint8_t rx_key[POTR_CRYPTO_KEY_SIZE] = {};
    potr_internal_u128 exp = potr_internal_replay_window_expected(&window, &p_after);
    potr_internal_u128 full_after = potr_internal_u128_reconstruct(exp, p_after.tx_counter_high, p_after.tx_counter);
    // [確認_正常系] - 復元した境界後の番号の鍵の世代が 1 であること。
    EXPECT_EQ(1U, potr_internal_u128_key_generation(full_after).lo);
    // [状態確認] - 境界後の番号の世代を指定した potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(spec.secret, 1001, 1U, 100, 200, 77U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 2U,
                                                            potr_internal_u128_key_generation(full_after), rx_key));
    // [確認_正常系] - 境界後のパケットに対する potr_internal_packet_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_open(&p_after, wire_after, rx_key, plain, sizeof(plain)));
    // [確認_正常系] - 境界後のパケットに対する potr_internal_replay_window_accept_full() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_replay_window_accept_full(&window, &p_after, full_after));

    // 境界前のパケットも窓内で復元・復号・受理できること
    exp = potr_internal_replay_window_expected(&window, &p_before);
    potr_internal_u128 full_before = potr_internal_u128_reconstruct(exp, p_before.tx_counter_high, p_before.tx_counter);
    // [確認_正常系] - 復元した境界前の番号の鍵の世代が 0 であること。
    EXPECT_EQ(0U, potr_internal_u128_key_generation(full_before).lo);
    // [状態確認] - 境界前の番号の世代を指定した potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(spec.secret, 1001, 1U, 100, 200, 77U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 2U,
                                                            potr_internal_u128_key_generation(full_before), rx_key));
    // [確認_正常系] - 境界前のパケットに対する potr_internal_packet_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_open(&p_before, wire_before, rx_key, plain, sizeof(plain)));
    // [確認_正常系] - 境界前のパケットに対する potr_internal_replay_window_accept_full() の戻り値が POTR_OK であること。(順序が逆転しても窓の中なら受理することの確認)
    EXPECT_EQ(POTR_OK, potr_internal_replay_window_accept_full(&window, &p_before, full_before));

    // 2. 2^96 - 1 と 2^96 の境界 (ヘッダーは 0 へ戻るが完全な番号と世代は増え続ける)
    tx.next_counter_hi = UINT64_C(0xFFFFFFFF);
    tx.next_counter_lo = UINT64_MAX;
    uint8_t wire_pre_wrap[128] = {};
    uint8_t wire_post_wrap[128] = {};
    size_t sz_pre = sizeof(wire_pre_wrap);
    size_t sz_post = sizeof(wire_post_wrap);
    // [確認_正常系] - 番号 2^96 - 1 を割り当てる potr_internal_packet_seal_derived() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_seal_derived(&tx, &base_pkt, &spec, wire_pre_wrap, &sz_pre));
    // [確認_正常系] - 番号 2^96 を割り当てる potr_internal_packet_seal_derived() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_seal_derived(&tx, &base_pkt, &spec, wire_post_wrap, &sz_post));
    // [確認_正常系] - tx.next_counter_hi が 0x100000000 であること。(2^96 を超えても番号が増え続けることの確認)
    EXPECT_EQ(UINT64_C(0x100000000), tx.next_counter_hi);
    EXPECT_EQ(1U, tx.next_counter_lo); // [確認_正常系] - tx.next_counter_lo が 1 であること。

    potr_packet p_pre = {};
    potr_packet p_post = {};
    // [状態確認] - 番号 2^96 - 1 のパケットに対する potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&p_pre, wire_pre_wrap, sz_pre));
    // [状態確認] - 番号 2^96 のパケットに対する potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&p_post, wire_post_wrap, sz_post));
    EXPECT_EQ(UINT32_MAX, p_pre.tx_counter_high); // [確認_正常系] - p_pre.tx_counter_high が UINT32_MAX であること。
    EXPECT_EQ(UINT64_MAX, p_pre.tx_counter);      // [確認_正常系] - p_pre.tx_counter が UINT64_MAX であること。
    EXPECT_EQ(0U, p_post.tx_counter_high); // [確認_正常系] - 2^96 でヘッダー番号が 0 に戻ること。
    EXPECT_EQ(0U, p_post.tx_counter);      // [確認_正常系] - p_post.tx_counter が 0 であること。

    // 受信側で 2^96 - 1 を受理した後、ヘッダー 0 のパケットを 2^96 として復元・復号・受理
    potr_internal_u128 pre_full = {UINT64_C(0xFFFFFFFF), UINT64_MAX};
    potr_internal_u128 post_full = {UINT64_C(0x100000000), 0U};
    potr_internal_replay_window wrap_win = {};
    // [状態確認] - 番号 2^96 - 1 の世代を指定した potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(spec.secret, 1001, 1U, 100, 200, 77U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 2U,
                                                            potr_internal_u128_key_generation(pre_full), rx_key));
    // [確認_正常系] - 番号 2^96 - 1 のパケットに対する potr_internal_packet_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_open(&p_pre, wire_pre_wrap, rx_key, plain, sizeof(plain)));
    // [確認_正常系] - 番号 2^96 - 1 のパケットに対する potr_internal_replay_window_accept_full() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_replay_window_accept_full(&wrap_win, &p_pre, pre_full));

    potr_internal_u128 expected = potr_internal_replay_window_expected(&wrap_win, &p_post);
    potr_internal_u128 reconstructed = potr_internal_u128_reconstruct(expected, p_post.tx_counter_high, p_post.tx_counter);
    EXPECT_EQ(post_full.hi, reconstructed.hi); // [確認_正常系] - reconstructed.hi が post_full.hi と一致すること。
    // [確認_正常系] - reconstructed.lo が post_full.lo と一致すること。(ヘッダーの番号 0 を 2^96 として復元することの確認)
    EXPECT_EQ(post_full.lo, reconstructed.lo);
    // [状態確認] - 番号 2^96 の世代を指定した potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(spec.secret, 1001, 1U, 100, 200, 77U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 2U,
                                                            potr_internal_u128_key_generation(reconstructed), rx_key));
    // [確認_正常系] - 番号 2^96 のパケットに対する potr_internal_packet_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_open(&p_post, wire_post_wrap, rx_key, plain, sizeof(plain)));
    // [確認_正常系] - 番号 2^96 のパケットに対する potr_internal_replay_window_accept_full() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_replay_window_accept_full(&wrap_win, &p_post, reconstructed));

    // 一巡前に採取したパケット (0, 0) の再送は、別世代の鍵のため照合失敗かつ窓も変わらないこと
    potr_packet replay_old = {};
    // [状態確認] - 一巡前に採取したパケットに対する potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&replay_old, wire_before, size_before));
    potr_internal_u128 replay_exp = potr_internal_replay_window_expected(&wrap_win, &replay_old);
    potr_internal_u128 replay_full = potr_internal_u128_reconstruct(replay_exp, replay_old.tx_counter_high, replay_old.tx_counter);
    // [状態確認] - 一巡前のパケットから復元した番号の世代を指定した potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(spec.secret, 1001, 1U, 100, 200, 77U,
                                                            POTR_INTERNAL_PSK_DEST_UNICAST, 2U,
                                                            potr_internal_u128_key_generation(replay_full), rx_key));
    int auth_failed = 0;
    // [確認_異常系] - 一巡前のパケットに対する potr_internal_packet_open_ex() の戻り値が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, potr_internal_packet_open_ex(&replay_old, wire_before, rx_key, plain, sizeof(plain), &auth_failed));
    EXPECT_EQ(1, auth_failed); // [確認_異常系] - 一巡前の再送が照合失敗として区別されること。
    // [確認_異常系] - wrap_win.highest.hi が post_full.hi と一致すること。
    EXPECT_EQ(post_full.hi, wrap_win.highest.hi);
    // [確認_異常系] - wrap_win.highest.lo が post_full.lo と一致すること。(照合に失敗しても窓を変えないことの確認)
    EXPECT_EQ(post_full.lo, wrap_win.highest.lo);

    // 2^96 直後のパケットに対して、逆順で届いた 2^96 - 1 を復元できること
    potr_internal_u128 back_reconstructed = potr_internal_u128_reconstruct(
        potr_internal_u128_add(post_full, {0U, 1U}), UINT32_MAX, UINT64_MAX);
    // [確認_正常系] - back_reconstructed.hi が pre_full.hi と一致すること。
    EXPECT_EQ(pre_full.hi, back_reconstructed.hi);
    // [確認_正常系] - back_reconstructed.lo が pre_full.lo と一致すること。
    EXPECT_EQ(pre_full.lo, back_reconstructed.lo);

    // 期限切れの記録から開始した窓は記録の番号以下を拒否し、より大きい番号を受け入れること
    potr_internal_replay_window exp_win = {};
    potr_internal_replay_window_init_from_released(&exp_win, 77U, 100, 200, pre_full);
    potr_packet eq_pkt = {};
    eq_pkt.session_id = 77U;
    eq_pkt.session_tv_sec = 100;
    eq_pkt.session_tv_nsec = 200;
    // [確認_異常系] - 記録と同じ番号を指定した potr_internal_replay_window_accept_full() の戻り値が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, potr_internal_replay_window_accept_full(&exp_win, &eq_pkt, pre_full));
    // [確認_正常系] - 記録より 1 大きい番号を指定した potr_internal_replay_window_accept_full() の戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_OK, potr_internal_replay_window_accept_full(&exp_win, &eq_pkt, post_full));
}

// 複数スレッドが 2^23 世代境界をまたいで同時封緘しても番号と鍵の世代が一致することの確認 (AC-28)
TEST(packetSealTest, concurrent_sealing_across_generation_boundary_matches_keys)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session session = {};
    potr_internal_seal_key_spec spec = {};
    potr_internal_packet_session_hdr id = {1001, 10, 55U, 1U, 20};
    potr_packet packet = {};
    uint8_t payload = 0x42;
    std::memset(spec.secret, 0x77, sizeof(spec.secret));
    spec.kind = POTR_INTERNAL_SEAL_KEY_PSK;
    spec.dest_kind = POTR_INTERNAL_PSK_DEST_UNICAST;
    spec.service_id = 1001;
    spec.sender_member_id = 1U;
    spec.dest_member_id = 2U;
    spec.session_tv_sec = 10;
    spec.session_tv_nsec = 20;
    spec.session_id = 55U;
    potr_internal_tx_session_init(&session);
    session.next_counter_hi = 0U;
    session.next_counter_lo = (UINT64_C(1) << 23) - 32U;
    // [状態] - 4 スレッドで共用する平文のパケットを構築する。
    // [状態確認] - potr_internal_packet_build_packed() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&packet, &id, 1U, &payload, 1U, 256U));

    std::array<std::thread, 4> workers;
    std::vector<std::vector<uint8_t>> wires[4];
    int failures[4] = {};

    // Pre-Assert

    // Act
    // [手順] - 4 スレッドから同時に、それぞれ 16 回 potr_internal_packet_seal_derived() を呼び出し、全スレッドの終了まで待機する。
    for (size_t t = 0; t < 4; t++)
    {
        wires[t].resize(16);
        workers[t] = std::thread(
            [&, t]
            {
                for (size_t i = 0; i < 16; i++)
                {
                    wires[t][i].resize(128);
                    size_t ws = wires[t][i].size();
                    if (potr_internal_packet_seal_derived(&session, &packet, &spec, wires[t][i].data(), &ws) != POTR_OK)
                    {
                        failures[t]++;
                    }
                    else
                    {
                        wires[t][i].resize(ws);
                    }
                }
            });
    }
    for (auto &w : workers)
    {
        w.join();
    }

    // Assert
    std::set<uint64_t> counters;
    for (size_t t = 0; t < 4; t++)
    {
        EXPECT_EQ(0, failures[t]); // [確認_正常系 回数=4] - 全スレッドで封緘が成功すること。
        for (size_t i = 0; i < 16; i++)
        {
            potr_packet parsed = {};
            uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
            uint8_t plain[8] = {};
            // [状態確認] - 封緘したパケットに対する potr_internal_packet_parse() の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&parsed, wires[t][i].data(), wires[t][i].size()));
            counters.insert(parsed.tx_counter);
            potr_internal_u128 full = {parsed.tx_counter_high, parsed.tx_counter};
            // [状態確認] - パケットの番号の世代を指定した potr_internal_psk_derive_session_key() の戻り値が POTR_OK であること。
            ASSERT_EQ(POTR_OK, potr_internal_psk_derive_session_key(spec.secret, 1001, 1U, 10, 20, 55U,
                                                                    POTR_INTERNAL_PSK_DEST_UNICAST, 2U,
                                                                    potr_internal_u128_key_generation(full), key));
            // [確認_正常系 回数=64] - 番号の世代の鍵を指定した potr_internal_packet_open() の戻り値が POTR_OK であること。(番号と鍵の世代が食い違わないことの確認)
            EXPECT_EQ(POTR_OK, potr_internal_packet_open(&parsed, wires[t][i].data(), key, plain, sizeof(plain)));
        }
    }
    EXPECT_EQ(64U, counters.size()); // [確認_正常系] - 64 パケットすべてが異なる送出番号であること。
}

// 認証失敗の警告 (基準の 2^-16 倍から 2 倍ごと 16 件) と停止、リセット、非照合失敗の除外の確認 (AC-29)
TEST(packetSealTest, auth_failure_warnings_threshold_stop_and_reset)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_auth_failure_state st = {};
    const uint64_t threshold = UINT64_C(1) << 36;
    potr_internal_auth_failure_init(&st, threshold);

    // Pre-Assert

    // Act & Assert
    // 警告の境界: threshold >> 16 (= 2^20) の直前は NONE、丁度は WARN、以降 2 倍ごとに WARN (計 16 回)
    st.count = (UINT64_C(1) << 20) - 2U;
    // [確認_正常系] - 失敗の数が 2^20 - 1 になる potr_internal_auth_failure_record() の戻り値が POTR_INTERNAL_AUTH_FAIL_NONE であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_FAIL_NONE, potr_internal_auth_failure_record(&st, "psk", 1001));
    // [確認_異常系] - 失敗の数が 2^20 になる potr_internal_auth_failure_record() の戻り値が POTR_INTERNAL_AUTH_FAIL_WARN であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_FAIL_WARN, potr_internal_auth_failure_record(&st, "psk", 1001));
    // [確認_異常系] - st.next_warn が 2^21 であること。(次の警告が 2 倍の数になることの確認)
    EXPECT_EQ(UINT64_C(1) << 21, st.next_warn);

    // 最後の警告 (2^35) の直前と丁度
    st.count = (UINT64_C(1) << 35) - 1U;
    st.next_warn = UINT64_C(1) << 35;
    // [確認_異常系] - 失敗の数が 2^35 になる potr_internal_auth_failure_record() の戻り値が POTR_INTERNAL_AUTH_FAIL_WARN であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_FAIL_WARN, potr_internal_auth_failure_record(&st, "psk", 1001));
    EXPECT_EQ(0U, st.next_warn); // [確認_異常系] - st.next_warn が 0 であること。(以降は警告しないことの確認)

    // 停止基準の直前は NONE、丁度で STOPPED、以後は ALREADY_STOPPED
    st.count = threshold - 2U;
    // [確認_正常系] - 失敗の数が停止基準の 1 つ手前になる potr_internal_auth_failure_record() の戻り値が POTR_INTERNAL_AUTH_FAIL_NONE であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_FAIL_NONE, potr_internal_auth_failure_record(&st, "psk", 1001));
    // [確認_正常系] - 停止基準の 1 つ手前での potr_internal_auth_failure_is_stopped() の戻り値が 0 であること。
    EXPECT_EQ(0, potr_internal_auth_failure_is_stopped(&st));
    // [確認_異常系] - 失敗の数が停止基準に達する potr_internal_auth_failure_record() の戻り値が POTR_INTERNAL_AUTH_FAIL_STOPPED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_FAIL_STOPPED, potr_internal_auth_failure_record(&st, "psk", 1001));
    // [確認_異常系] - 停止基準に達した後の potr_internal_auth_failure_is_stopped() の戻り値が 1 であること。
    EXPECT_EQ(1, potr_internal_auth_failure_is_stopped(&st));
    // [確認_異常系] - 停止した後の potr_internal_auth_failure_record() の戻り値が POTR_INTERNAL_AUTH_FAIL_ALREADY_STOPPED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_FAIL_ALREADY_STOPPED, potr_internal_auth_failure_record(&st, "psk", 1001));

    // 停止中は thread_recv_authenticate_packet が復号を試みず即座に拒否すること
    potr_context ctx = {};
    potr_packet pkt = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE + POTR_CRYPTO_TAG_SIZE] = {};
    uint8_t recv_buf[256] = {};
    ctx.service.encrypt_enabled = 1;
    ctx.recv_crypto_buf = recv_buf;
    ctx.recv_payload_capacity = sizeof(recv_buf);
    potr_internal_auth_failure_init(&ctx.auth_failures, threshold);
    ctx.auth_failures.count = threshold - 1U;
    ctx.auth_failures.next_warn = 0U;
    // [状態] - ctx の認証失敗の数を停止基準に到達させる。
    // [状態確認] - 停止基準に達する potr_internal_auth_failure_record() の戻り値が POTR_INTERNAL_AUTH_FAIL_STOPPED であること。
    EXPECT_EQ(POTR_INTERNAL_AUTH_FAIL_STOPPED, potr_internal_auth_failure_record(&ctx.auth_failures, "psk", 1001));

    // Pre-Assert_2
    // [Pre-Assert確認_異常系] - cplat_crypto_decrypt() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_crypto_decrypt(_, _, _, _, _, _, _, _)).Times(0);

    // Act & Assert
    pkt.flags = POTR_FLAG_DATA | POTR_FLAG_ENCRYPTED;
    pkt.payload_size = POTR_CRYPTO_TAG_SIZE;
    pkt.payload = wire + POTR_PACKET_HEADER_SIZE;
    // [確認_異常系] - 停止中の thread_recv_authenticate_packet() の戻り値が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, thread_recv_authenticate_packet(&ctx, &pkt, wire, "test", -1));

    // 形式不正 (平文、タグ長不足、鍵 NULL) では auth_failed_out が 0 のままで数えないこと
    int auth_failed = 1;
    potr_packet bad_pkt = {};
    bad_pkt.flags = POTR_FLAG_DATA;
    // [確認_異常系] - 平文のパケットに対する potr_internal_packet_open_ex() の戻り値が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL,
              potr_internal_packet_open_ex(&bad_pkt, wire, ctx.service.encrypt_key, recv_buf, sizeof(recv_buf),
                                             &auth_failed));
    EXPECT_EQ(0, auth_failed); // [確認_正常系] - 形式不正は照合失敗として数えないこと。

    // リセットで 0 に戻り再び受け入れること
    potr_internal_auth_failure_init(&st, threshold);
    // [確認_正常系] - 初期化し直した後の potr_internal_auth_failure_is_stopped() の戻り値が 0 であること。
    EXPECT_EQ(0, potr_internal_auth_failure_is_stopped(&st));
    EXPECT_EQ(0U, st.count); // [確認_正常系] - st.count が 0 であること。
    // [確認_正常系] - st.next_warn が 2^20 であること。(最初の警告の数に戻ることの確認)
    EXPECT_EQ(UINT64_C(1) << 20, st.next_warn);
}

// 認証の失敗の数が、基準の 2^-16 倍から 2 倍になるたびに警告を 1 件ずつ、基準でエラーを 1 件だけ出力することの確認 (AC-29)
TEST(packetSealTest, auth_failure_log_is_written_each_time_count_doubles)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    constexpr unsigned int kThresholdBits = 44U; /* 局の数が 130 (256 に切り上げ) の名簿の基準 */
    constexpr unsigned int kFirstWarnBits = kThresholdBits - 16U;
    const uint64_t threshold = UINT64_C(1) << kThresholdBits;
    potr_internal_auth_failure_state state = {};
    std::vector<potr_internal_auth_fail_action> before;
    std::vector<potr_internal_auth_fail_action> reached;
    std::vector<uint64_t> next_warn;
    std::vector<uint64_t> expected_next_warn;
    potr_internal_auth_failure_init(&state, threshold); // [状態] - 基準が 2^44 の計数を、0 から始める。

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 2^28 から 2^43 までの件数と基準を含む WARNING と、最後の ERROR のほかに、出力しないこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(0);
    {
        InSequence order;
        for (unsigned int bits = kFirstWarnBits; bits < kThresholdBits; bits++)
        {
            const std::string text = "auth[service_id=1001 secret=psk]: authentication failures reached " +
                                     std::to_string(UINT64_C(1) << bits) + " (threshold=" + std::to_string(threshold) +
                                     ")";
            // [Pre-Assert確認_異常系 回数=16] - 件数が 2 倍になるたびに、件数と基準を含む WARNING を 1 回出力すること。
            EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr, HasSubstr(text)))
                .Times(1);
        }
        // [Pre-Assert確認_異常系] - 基準に達した時点で、受信を止めることを示す ERROR を 1 回出力すること。
        EXPECT_CALL(mock_cplat,
                    cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, nullptr,
                                           HasSubstr("authentication failures reached threshold " +
                                                     std::to_string(threshold) + ", stopping receive")))
            .Times(1);
    }

    // Act
    for (unsigned int bits = kFirstWarnBits; bits <= kThresholdBits; bits++)
    {
        state.count = (UINT64_C(1) << bits) - 2U;
        // [手順] - 件数を 2 のべきの 2 件前に置き、potr_internal_auth_failure_record() を 2 回呼び出す。
        before.push_back(potr_internal_auth_failure_record(&state, "psk", 1001));
        reached.push_back(potr_internal_auth_failure_record(&state, "psk", 1001));
        next_warn.push_back(state.next_warn);
        expected_next_warn.push_back((bits + 1U < kThresholdBits) ? (UINT64_C(1) << (bits + 1U)) : 0U);
    }

    // Assert
    std::vector<potr_internal_auth_fail_action> expected_reached(16U, POTR_INTERNAL_AUTH_FAIL_WARN);
    expected_reached.push_back(POTR_INTERNAL_AUTH_FAIL_STOPPED);
    // [確認_正常系] - before の 17 件が、すべて POTR_INTERNAL_AUTH_FAIL_NONE であること。(2 のべきの直前では記録しないことの確認)
    EXPECT_EQ(std::vector<potr_internal_auth_fail_action>(17U, POTR_INTERNAL_AUTH_FAIL_NONE), before);
    // [確認_異常系] - reached が、16 件の POTR_INTERNAL_AUTH_FAIL_WARN と 1 件の POTR_INTERNAL_AUTH_FAIL_STOPPED であること。
    EXPECT_EQ(expected_reached, reached);
    EXPECT_EQ(expected_next_warn, next_warn); // [確認_正常系] - next_warn が expected_next_warn と一致すること。
}

// 照合の失敗を、ヘッダーの世代、一巡、セッション、メンバー ID によらず 1 つの計数へ合算し、照合しないパケットを数えないことの確認 (AC-29)
TEST(packetSealTest, auth_failures_of_every_generation_are_counted_together)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_context ctx = {};
    uint8_t recv_buf[64] = {};
    std::array<uint8_t, POTR_PACKET_HEADER_SIZE + POTR_CRYPTO_TAG_SIZE> wire = {};
    const potr_internal_u128 counters[] = {{0U, 0U},
                                           {0U, (UINT64_C(1) << 23) - 1U},
                                           {0U, UINT64_C(1) << 23},
                                           {0U, UINT64_MAX},
                                           {UINT32_MAX, UINT64_MAX}};
    std::vector<int> results;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.service.encrypt_enabled = 1;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.recv_crypto_buf = recv_buf;
    ctx.recv_payload_capacity = sizeof(recv_buf);
    // [状態] - 事前共有鍵で暗号化する片方向の受信役を用意し、停止の基準を 11 件にする。
    potr_internal_auth_failure_init(&ctx.auth_failures, 11U);
    const auto receive = [&](uint16_t flags, const potr_internal_u128 &counter, uint32_t identity)
    {
        potr_packet packet = {};
        packet.flags = flags;
        packet.session_id = identity;
        packet.member_id = identity;
        packet.tx_counter_high = static_cast<uint32_t>(counter.hi);
        packet.tx_counter = counter.lo;
        packet.payload = wire.data() + POTR_PACKET_HEADER_SIZE;
        packet.payload_size = POTR_CRYPTO_TAG_SIZE;
        return thread_recv_authenticate_packet(&ctx, &packet, wire.data(), "test", -1);
    }; // [状態] - 認証タグが一致しないパケットを、番号と送信者の識別を指定して渡すラムダ receive() を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_hkdf_sha256() が、11 個のパケットで 1 回ずつ、合計 11 回呼び出されること。(世代が離れていても、鍵の導出が 1 回であることの確認)
    EXPECT_CALL(mock_cplat, cplat_hkdf_sha256(_, _, _, _, _, _, _, _)).Times(11);

    // Act
    for (const uint32_t identity : {1U, 2U})
    {
        for (const potr_internal_u128 &counter : counters)
        {
            // [手順] - 識別が違う 2 つの送信者を名乗り、世代と一巡の境界の番号を持つパケットを渡す。
            results.push_back(receive(POTR_FLAG_DATA | POTR_FLAG_ENCRYPTED, counter, identity));
        }
    }
    const uint64_t counted = ctx.auth_failures.count;
    // [手順] - 暗号化していない形式のパケットを渡す。
    const int malformed_ret = receive(POTR_FLAG_DATA, counters[0], 1U);

    // Assert
    // [確認_異常系] - results の 10 件が、すべて POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(std::vector<int>(10U, POTR_ERR_PROTOCOL), results);
    EXPECT_EQ(10U, counted); // [確認_正常系] - counted が 10 であること。(世代と送信者によらず合算することの確認)
    EXPECT_EQ(POTR_ERR_PROTOCOL, malformed_ret); // [確認_異常系] - malformed_ret が POTR_ERR_PROTOCOL であること。
    // [確認_正常系] - ctx.auth_failures.count が 10 のままであること。(照合しなかったパケットを数えないことの確認)
    EXPECT_EQ(10U, ctx.auth_failures.count);
}

namespace
{

/* 送出番号の下位 96 ビットと、セッションの識別子を持つ、受け入れたパケットを作る。 */
potr_packet accepted_packet(uint32_t session_id, uint32_t counter_high, uint64_t counter_low)
{
    potr_packet packet = {};

    packet.session_id = session_id;
    packet.tx_counter_high = counter_high;
    packet.tx_counter = counter_low;

    return packet;
}

/* 番号 counter を示す NACK のペイロードを、session が送った番号へ戻す。戻り値は結果コードである。 */
int resolve_nack_counter(potr_internal_tx_session *session, uint32_t counter_high, uint64_t counter_low,
                         potr_internal_u128 *counter_out)
{
    potr_packet nack = {};
    potr_internal_packet_session_hdr identity = {};
    uint8_t payload[POTR_NACK_PAYLOAD_SIZE] = {};
    const uint8_t bitmap[POTR_NACK_BITMAP_SIZE] = {0x01U};
    const int build_result =
        potr_internal_packet_build_nack(&nack, &identity, 1U, payload, counter_high, counter_low, bitmap);

    if (build_result != POTR_OK)
    {
        return build_result;
    }

    nack.payload_size = cplat_ntoh16(nack.payload_size);

    return potr_internal_tx_session_resolve_nack(session, &nack, counter_out);
}

} // namespace

// 受け入れたパケットの最大の送出番号を、順不同、96 ビットの一巡、セッションの切り替わりで正しく記録することの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST(packetSealTest, accepted_counter_keeps_highest_for_each_session)
{
    // Arrange
    potr_internal_accepted_counter record = {};
    potr_packet packet = accepted_packet(1U, UINT32_MAX, UINT64_MAX - 1U);
    std::vector<std::pair<uint64_t, uint64_t>> highest;

    // Pre-Assert

    // Act
    potr_internal_accepted_counter_note(&record, &packet); // [手順] - 96 ビットの最大値の 1 つ手前の番号を受け入れる。
    highest.emplace_back(record.highest.hi, record.highest.lo);
    packet = accepted_packet(1U, 0U, 2U);
    potr_internal_accepted_counter_note(&record, &packet); // [手順] - 一巡した後の番号 2 を受け入れる。
    highest.emplace_back(record.highest.hi, record.highest.lo);
    packet = accepted_packet(1U, UINT32_MAX, UINT64_MAX);
    potr_internal_accepted_counter_note(&record, &packet); // [手順] - 一巡する前の番号を、遅れて受け入れる。
    highest.emplace_back(record.highest.hi, record.highest.lo);
    packet = accepted_packet(2U, 0U, 7U);
    potr_internal_accepted_counter_note(&record, &packet); // [手順] - 別のセッションの番号 7 を受け入れる。
    highest.emplace_back(record.highest.hi, record.highest.lo);
    potr_internal_accepted_counter_note(nullptr, &packet); // [手順] - 記録先を指定せずに呼び出す。

    // Assert
    const std::vector<std::pair<uint64_t, uint64_t>> expected = {
        {UINT64_C(0xFFFFFFFF), UINT64_MAX - 1U}, {UINT64_C(0x100000000), 2U}, {UINT64_C(0x100000000), 2U}, {0U, 7U}};

    // [確認_正常系] - 一巡を超えて増え、遅れて届いた番号では戻らず、セッションが替わると始め直すこと。
    EXPECT_EQ(expected, highest);
    EXPECT_EQ(2U, record.session_id); // [確認_正常系] - record.session_id が 2 であること。
}

// NACK の番号を、送信側の現在の番号を基準に戻し、まだ使っていない番号と長さの違うペイロードを拒否することの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST(packetSealTest, nack_counter_is_resolved_against_used_counters)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session session = {};
    potr_internal_u128 used = {};
    potr_internal_u128 wrapped = {};
    potr_internal_u128 before_wrap = {};
    potr_internal_u128 ignored = {};
    potr_packet short_nack = {};
    uint8_t payload[POTR_NACK_PAYLOAD_SIZE + 1U] = {};
    // 正しい大きさより 1 [byte] 短い NACK のペイロードの大きさ。
    constexpr size_t kShortNackPayloadSize = POTR_NACK_PAYLOAD_SIZE - 1U;
    potr_internal_tx_session_init(&session);
    nack_bitmap_set(payload + POTR_NACK_OFF_BITMAP, 0U); // [状態] - 最初の番号を求めるビット列を用意する。
    session.next_counter_lo = 100U; // [状態] - 番号 0 から 99 を使ったセッションを用意する。

    // Pre-Assert

    // Act
    const int used_ret = resolve_nack_counter(&session, 0U, 99U, &used);       // [手順] - 最後に使った番号を渡す。
    const int unused_ret = resolve_nack_counter(&session, 0U, 100U, &ignored); // [手順] - 次に使う番号を渡す。
    session.next_counter_hi = UINT64_C(0x100000000);
    session.next_counter_lo = 5U; // [手順] - 番号を 2^96 + 4 まで使ったことにする。

    // [手順] - 一巡した後の最後の番号、一巡する前の番号、一巡した後の次の番号を渡す。
    const int wrapped_ret = resolve_nack_counter(&session, 0U, 4U, &wrapped);
    const int before_ret = resolve_nack_counter(&session, UINT32_MAX, UINT64_MAX, &before_wrap);
    const int wrapped_unused_ret = resolve_nack_counter(&session, 0U, 5U, &ignored);

    // [手順] - ペイロードが 43 バイトと 45 バイトの NACK を渡す。
    short_nack.payload = payload;
    short_nack.payload_size = static_cast<uint16_t>(kShortNackPayloadSize);
    const int short_ret = potr_internal_tx_session_resolve_nack(&session, &short_nack, &ignored);
    short_nack.payload_size = static_cast<uint16_t>(POTR_NACK_PAYLOAD_SIZE + 1U);
    const int long_ret = potr_internal_tx_session_resolve_nack(&session, &short_nack, &ignored);

    // Assert
    EXPECT_EQ(POTR_OK, used_ret);                    // [確認_正常系] - used_ret が POTR_OK であること。
    EXPECT_EQ(99U, used.lo);                         // [確認_正常系] - used.lo が 99 であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, unused_ret);        // [確認_異常系] - unused_ret が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_OK, wrapped_ret);                 // [確認_正常系] - wrapped_ret が POTR_OK であること。
    EXPECT_EQ(UINT64_C(0x100000000), wrapped.hi);    // [確認_正常系] - wrapped.hi が 2^32 であること。
    EXPECT_EQ(4U, wrapped.lo);                       // [確認_正常系] - wrapped.lo が 4 であること。
    EXPECT_EQ(POTR_OK, before_ret);                  // [確認_正常系] - before_ret が POTR_OK であること。
    EXPECT_EQ(UINT64_C(0xFFFFFFFF), before_wrap.hi); // [確認_正常系] - before_wrap.hi が 2^32 - 1 であること。
    EXPECT_EQ(UINT64_MAX, before_wrap.lo);           // [確認_正常系] - before_wrap.lo が 2^64 - 1 であること。

    // [確認_異常系] - wrapped_unused_ret が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, wrapped_unused_ret);
    EXPECT_EQ(POTR_ERR_PROTOCOL, short_ret); // [確認_異常系] - short_ret が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, long_ret);  // [確認_異常系] - long_ret が POTR_ERR_PROTOCOL であること。
}

// 暗号化した NACK のペイロードを開封でき、認証タグだけの NACK はペイロードを持たないことの確認
TEST(packetSealTest, encrypted_nack_round_trip)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    potr_internal_tx_session session = {};
    potr_internal_packet_session_hdr identity = {17, 23, 41, 0U, 7};
    uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t payload[POTR_NACK_PAYLOAD_SIZE] = {};
    const uint8_t bitmap[POTR_NACK_BITMAP_SIZE] = {0x03U, 0x80U};
    int open_ret[2] = {};
    uint16_t opened_size[2] = {};
    std::vector<uint8_t> opened_payload;
    potr_internal_tx_session_init(&session);

    // Pre-Assert

    // Act
    for (size_t i = 0U; i < 2U; i++)
    {
        potr_packet packet = {};
        potr_packet opened = {};
        uint8_t wire[256] = {};
        uint8_t plaintext[POTR_NACK_PAYLOAD_SIZE] = {};
        size_t wire_size = sizeof(wire);

        // [状態確認] - potr_internal_packet_build_nack() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_build_nack(&packet, &identity, 3U, payload, 0xA1A2A3A4U, 77U, bitmap));

        if (i == 1U)
        {
            packet.payload = nullptr;
            packet.payload_size = 0U;
        }

        // [状態確認] - potr_internal_packet_seal() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_seal(&session, &packet, key, wire, &wire_size));

        // [状態確認] - potr_internal_packet_parse() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&opened, wire, wire_size));

        // [手順] - 44 バイトのペイロードを持つ NACK と、認証タグだけの NACK を開封する。
        open_ret[i] = potr_internal_packet_open(&opened, wire, key, plaintext, sizeof(plaintext));
        opened_size[i] = opened.payload_size;

        if (i == 0U)
        {
            opened_payload.assign(plaintext, plaintext + sizeof(plaintext));
        }
    }

    // Assert
    EXPECT_EQ(POTR_OK, open_ret[0]); // [確認_正常系] - open_ret[0] が POTR_OK であること。
    EXPECT_EQ(44U, opened_size[0]);  // [確認_正常系] - opened_size[0] が 44 であること。

    // [確認_正常系] - 開封したペイロードが、封緘の前と一致すること。
    EXPECT_EQ(std::vector<uint8_t>(payload, payload + sizeof(payload)), opened_payload);
    EXPECT_EQ(0U, opened_size[1]); // [確認_異常系] - 認証タグだけの NACK のペイロード長が 0 で、番号を持たないこと。
}
