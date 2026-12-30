#include <cplat/base/macro.h>
#include <cplat/base/platform.h>

#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/porter_type.h>
#include <porter/protocol/packet.h>

#if defined(PLATFORM_LINUX)
    #include <arpa/inet.h>
#elif defined(PLATFORM_WINDOWS)
    #include <cplat/base/windows_sdk.h>
#endif /* PLATFORM_ */

#include <string.h>
#include <vector>

using namespace testing;

class packetTest : public Test
{
  protected:
    static uint64_t hton64_test(uint64_t v)
    {
        uint32_t hi = htonl((uint32_t)(v >> 32));
        uint32_t lo = htonl((uint32_t)(v & 0xFFFFFFFFUL));
        return ((uint64_t)lo << 32) | (uint64_t)hi;
    }

    static void write_u16_be(uint8_t *buf, size_t offset, uint16_t value)
    {
        uint16_t nbo = htons(value);
        memcpy(buf + offset, &nbo, sizeof(nbo));
    }

    static void write_u32_be(uint8_t *buf, size_t offset, uint32_t value)
    {
        uint32_t nbo = htonl(value);
        memcpy(buf + offset, &nbo, sizeof(nbo));
    }

    static void write_i64_be(uint8_t *buf, size_t offset, int64_t value)
    {
        uint64_t nbo = hton64_test((uint64_t)value);
        memcpy(buf + offset, &nbo, sizeof(nbo));
    }

    static void build_wire_packet(uint8_t *buf, uint32_t protocol_version)
    {
        memset(buf, 0, POTR_PACKET_HEADER_SIZE);
        write_i64_be(buf, 0, 42);
        write_i64_be(buf, 8, 1000);
        write_u32_be(buf, 16, 1234U);
        write_u32_be(buf, 20, 9U);
        write_u32_be(buf, 24, 0U);
        write_u16_be(buf, 28, POTR_FLAG_PING);
        write_u16_be(buf, 30, 0U);
        write_u32_be(buf, 32, 0U);
        write_u32_be(buf, 36, protocol_version);
        write_i64_be(buf, 88, 5678);
    }
};

// potr_internal_packet_build_packed が現行プロトコル バージョンをヘッダーへ設定することの確認
TEST_F(packetTest, potr_internal_packet_build_packed_sets_protocol_version)
{
    // Arrange
    potr_packet pkt = {};
    potr_internal_packet_session_hdr shdr = {};
    uint8_t payload[1] = {0xAB}; // [状態] - 1 バイトのペイロード 0xAB を用意する。

    shdr.service_id = 42;
    shdr.session_tv_sec = 1000;
    shdr.session_id = 1234U;
    shdr.session_tv_nsec = 5678; // [状態] - セッション ヘッダーを service_id=42、session_id=1234 などで初期化する。

    // Pre-Assert

    // Act
    // [手順] - 1 バイトのペイロードを指定して potr_internal_packet_build_packed() を呼び出す。
    int actual_ret = potr_internal_packet_build_packed(&pkt, &shdr, 9U, payload, sizeof(payload));

    // Assert
    // [確認_正常系] - potr_internal_packet_build_packed() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, actual_ret);
    // [確認_正常系] - pkt.protocol_version に対する ntohl() の戻り値が POTR_PROTOCOL_VERSION であること。(ワイヤー上の protocol_version が現行バージョンであることの確認)
    EXPECT_EQ(POTR_PROTOCOL_VERSION, ntohl(pkt.protocol_version));
}

// potr_internal_packet_parse が現行プロトコル バージョンのパケットを受理することの確認
TEST_F(packetTest, potr_internal_packet_parse_accepts_current_protocol_version)
{
    // Arrange
    uint8_t wire[POTR_PACKET_HEADER_SIZE];
    potr_packet pkt;

    build_wire_packet(wire, POTR_PROTOCOL_VERSION); // [状態] - 現行バージョンの wire パケットを組み立てる。

    // Pre-Assert

    // Act
    // [手順] - wire パケットを指定して potr_internal_packet_parse() を呼び出す。
    int actual_ret = potr_internal_packet_parse(&pkt, wire, sizeof(wire));

    // Assert
    // [確認_正常系] - 現行プロトコル バージョンに対する potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, actual_ret);
    // [確認_正常系] - pkt.service_id が 42 であること。(service_id 42 が復元されたことの確認)
    EXPECT_EQ(42, pkt.service_id);
    // [確認_正常系] - pkt.protocol_version が POTR_PROTOCOL_VERSION であること。
    EXPECT_EQ(POTR_PROTOCOL_VERSION, pkt.protocol_version);
}

// potr_internal_packet_parse が異なるプロトコル バージョンのパケットを拒否することの確認
// potr-req: id=POTR-TRACE-COMP-001; uuid=80e2f860-cb2b-4f93-84f2-4c156130725e
TEST_F(packetTest, potr_internal_packet_parse_rejects_different_protocol_version)
{
    // Arrange
    uint8_t wire[POTR_PACKET_HEADER_SIZE];
    potr_packet pkt;

    build_wire_packet(wire, POTR_PROTOCOL_VERSION + 1U); // [状態] - 現行バージョン + 1 の wire パケットを組み立てる。

    // Pre-Assert

    // Act
    // [手順] - wire パケットを指定して potr_internal_packet_parse() を呼び出す。
    int actual_ret = potr_internal_packet_parse(&pkt, wire, sizeof(wire));

    // Assert
    // [確認_異常系] - 現行と異なるプロトコル バージョンに対する potr_internal_packet_parse() の戻り値が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret);
}

// potr_internal_packet_parse がバージョン 0 のパケットを拒否することの確認
TEST_F(packetTest, potr_internal_packet_parse_rejects_version_zero)
{
    // Arrange
    uint8_t wire[POTR_PACKET_HEADER_SIZE];
    potr_packet pkt;

    build_wire_packet(wire, 0U); // [状態] - protocol_version が 0 の wire パケットを組み立てる。

    // Pre-Assert

    // Act
    // [手順] - wire パケットを指定して potr_internal_packet_parse() を呼び出す。
    int actual_ret = potr_internal_packet_parse(&pkt, wire, sizeof(wire));

    // Assert
    // [確認_異常系] - プロトコル バージョン 0 に対する potr_internal_packet_parse() の戻り値が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret);
}

// 外側ヘッダーの長さと最大ペイロードがワイヤー仕様に一致することの確認
TEST_F(packetTest, wire_layout_matches_protocol)
{
    // Arrange
    // Pre-Assert
    // Act
    size_t header_size = POTR_PACKET_HEADER_SIZE; // [手順] - 外側ヘッダーの長さを取得する。
    // Assert
    EXPECT_EQ(96U, header_size);          // [確認_正常系] - ヘッダー長が 96 であること。
    EXPECT_EQ(7U, POTR_PROTOCOL_VERSION); // [確認_正常系] - プロトコル版が 7 であること。
    EXPECT_EQ(65411U, POTR_MAX_PAYLOAD);  // [確認_正常系] - 最大ペイロードが 65411 であること。
    EXPECT_EQ(8U, POTR_MAX_PATH);         // [確認_正常系] - 最大経路数が 8 であること。
}

// build が送出情報と予約領域をゼロで符号化し parse が復号することの確認
TEST_F(packetTest, builds_zero_transmission_fields)
{
    // Arrange
    potr_packet packet;
    potr_packet parsed = {};
    potr_internal_packet_session_hdr session = {};
    uint8_t payload = 0xAB;
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE + 1U];
    memset(&packet, 0xFF, sizeof(packet)); // [状態] - 出力領域を非ゼロにする。
    // Pre-Assert
    // Act
    int built = potr_internal_packet_build_packed(&packet, &session, 1U, &payload, 1U);
    // [手順] - DATA パケットを構築する。
    build_wire_packet(wire, POTR_PROTOCOL_VERSION);
    write_u16_be(wire, 30U, 1U);
    wire[POTR_PACKET_HEADER_SIZE] = payload;
    int decoded = potr_internal_packet_parse(&parsed, wire, sizeof(wire));
    // [手順] - 構築したワイヤー データを解析する。
    // Assert
    EXPECT_EQ(POTR_OK, built);           // [確認_正常系] - build の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, decoded);         // [確認_正常系] - parse の戻り値が POTR_OK であること。
    EXPECT_EQ(0U, parsed.member_id);       // [確認_正常系] - メンバー ID が 0 であること。
    EXPECT_EQ(0U, parsed.tx_counter_high); // [確認_正常系] - 送出番号上位 32 ビットが 0 であること。
    EXPECT_EQ(0U, parsed.tx_counter);      // [確認_正常系] - 送出通番が 0 であること。
    EXPECT_EQ(0, parsed.tx_tv_sec);      // [確認_正常系] - 送出秒部が 0 であること。
    EXPECT_EQ(0, parsed.tx_tv_nsec);     // [確認_正常系] - 送出ナノ秒部が 0 であること。
    EXPECT_EQ(0U, parsed.time_state);    // [確認_正常系] - 時刻情報の状態が未設定であること。
    EXPECT_EQ(0, parsed.elapsed_sec);    // [確認_正常系] - 経過秒が 0 であること。
    EXPECT_EQ(0, parsed.elapsed_nsec);   // [確認_正常系] - 経過ナノ秒が 0 であること。
    EXPECT_EQ(0xABU, parsed.payload[0]); // [確認_正常系] - ペイロードが復元されること。
}

// parse が送出情報を NBO から復号し、time_state と数値欄の整合を検査することの確認
TEST_F(packetTest, parses_transmission_fields_with_valid_state)
{
    // Arrange
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE];
    potr_packet parsed = {};
    build_wire_packet(wire, POTR_PROTOCOL_VERSION);
    write_u32_be(wire, 32, POTR_TIME_STATE_TX_UTC_VALID | POTR_TIME_STATE_ELAPSED_VALID);
    write_u32_be(wire, 40, 0x01020304U);
    write_u32_be(wire, 44, 0x05060708U);
    write_i64_be(wire, 48, INT64_C(0x123456789ABCDEF));
    write_i64_be(wire, 56, -123456789);
    write_i64_be(wire, 64, 987654321);
    write_i64_be(wire, 72, INT64_C(0x23456789ABCDEF0));
    write_i64_be(wire, 80, 123456789);
    write_i64_be(wire, 88, 5678);
    // [状態] - 送出 UTC 時刻と有限の経過時間を NBO で設定する。
    // Pre-Assert
    // Act
    int actual_ret = potr_internal_packet_parse(&parsed, wire, sizeof(wire));
    // [手順] - 96 バイトのヘッダーを解析する。
    // Assert
    ASSERT_EQ(POTR_OK, actual_ret);                            // [確認_正常系] - 有効な時刻状態と数値欄を受理すること。
    EXPECT_EQ(0x01020304U, parsed.member_id);                  // [確認_正常系] - メンバー ID が復元されること。
    EXPECT_EQ(0x05060708U, parsed.tx_counter_high);            // [確認_正常系] - 送出番号上位 32 ビットが復元されること。
    EXPECT_EQ(UINT64_C(0x123456789ABCDEF), parsed.tx_counter); // [確認_正常系] - 送出番号下位 64 ビットが復元されること。
    EXPECT_EQ(-123456789, parsed.tx_tv_sec);                   // [確認_正常系] - 符号付きの送出秒部が復元されること。
    EXPECT_EQ(987654321, parsed.tx_tv_nsec);                   // [確認_正常系] - 送出ナノ秒部が復元されること。
    // [確認_正常系] - 時刻状態が復元されること。
    EXPECT_EQ(POTR_TIME_STATE_TX_UTC_VALID | POTR_TIME_STATE_ELAPSED_VALID, parsed.time_state);
    EXPECT_EQ(INT64_C(0x23456789ABCDEF0), parsed.elapsed_sec); // [確認_正常系] - 経過秒が復元されること。
    EXPECT_EQ(123456789, parsed.elapsed_nsec);                 // [確認_正常系] - 経過ナノ秒が復元されること。
    EXPECT_EQ(5678, parsed.session_tv_nsec);                   // [確認_正常系] - セッション開始時刻ナノ秒部が復元されること。
    EXPECT_EQ(wire + 96, parsed.payload); // [確認_正常系] - ペイロード位置がオフセット 96 であること。
}

// parse が、送信者の「自局の上限」を 0 と 64 未満を含むどの値でも受け付け、隣の time_state と取り違えないことの確認 (AC-30)
TEST_F(packetTest, parses_max_receive_payload_beside_time_state)
{
    // Arrange
    const uint16_t values[] = {0U, 63U, 64U, 1376U, UINT16_MAX}; // [状態] - 上限の値を 5 通り用意する。
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE];

    // Pre-Assert

    // Act
    for (uint16_t value : values)
    {
        potr_packet parsed = {};
        build_wire_packet(wire, POTR_PROTOCOL_VERSION);
        write_u16_be(wire, 32, value);
        wire[POTR_PKT_OFF_TIME_STATE] = POTR_TIME_STATE_ELAPSED_VALID;
        int actual_ret =
            potr_internal_packet_parse(&parsed, wire, sizeof(wire)); // [手順] - 値を載せたヘッダーを解析する。

        // Assert
        EXPECT_EQ(POTR_OK,
                  actual_ret); // [確認_正常系 回数=5] - potr_internal_packet_parse() の戻り値が POTR_OK であること。
        EXPECT_EQ(value, parsed.max_receive_payload); // [確認_正常系 回数=5] - 上限の値が復元されること。
        // [確認_正常系 回数=5] - time_state が、上限の値の影響を受けずに復元されること。
        EXPECT_EQ(POTR_TIME_STATE_ELAPSED_VALID, parsed.time_state);
    }
}

// parse が、time_state の定義されていないビットを拒否することの確認
TEST_F(packetTest, rejects_undefined_time_state_bits)
{
    // Arrange
    const uint8_t values[] = {0x04U, 0x10U, 0x80U}; // [状態] - 定義されていないビットを 3 通り用意する。
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE];

    // Pre-Assert

    // Act
    for (uint8_t value : values)
    {
        potr_packet parsed = {};
        build_wire_packet(wire, POTR_PROTOCOL_VERSION);
        wire[POTR_PKT_OFF_TIME_STATE] = value;
        int actual_ret =
            potr_internal_packet_parse(&parsed, wire, sizeof(wire)); // [手順] - ビットを立てたヘッダーを解析する。

        // Assert
        // [確認_異常系 回数=3] - potr_internal_packet_parse() の戻り値が POTR_ERR_PROTOCOL であること。
        EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret);
    }
}

// parse が、鍵の番号を隣の時刻状態と分けて復元し、平文のパケットでは 0 以外を拒否することの確認
TEST_F(packetTest, key_number_is_separate_and_zero_for_plaintext)
{
    // Arrange
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE];
    potr_packet encrypted = {};
    potr_packet plaintext = {};
    build_wire_packet(wire, POTR_PROTOCOL_VERSION);
    wire[POTR_PKT_OFF_KEY_NUMBER] = 0xA5U; // [状態] - オフセット 34 の鍵の番号を 0xA5 にしたヘッダーを用意する。

    // Pre-Assert

    // Act
    int plaintext_ret = potr_internal_packet_parse(&plaintext, wire, sizeof(wire)); // [手順] - 平文として解析する。
    write_u16_be(wire, POTR_PKT_OFF_FLAGS, POTR_FLAG_PING | POTR_FLAG_ENCRYPTED);

    // [手順] - 暗号化の印を付けて解析する。
    int encrypted_ret = potr_internal_packet_parse(&encrypted, wire, sizeof(wire));

    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, plaintext_ret); // [確認_異常系] - plaintext_ret が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_OK, encrypted_ret);           // [確認_正常系] - encrypted_ret が POTR_OK であること。
    EXPECT_EQ(0xA5U, encrypted.key_number);      // [確認_正常系] - encrypted.key_number が 0xA5 であること。
    EXPECT_EQ(0U, encrypted.time_state);         // [確認_正常系] - encrypted.time_state が 0 であること。
}

// NACK が、受け入れた最大の送出番号を、12 バイトのネットワーク バイト オーダーで載せることの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_F(packetTest, build_nack_carries_accepted_counter)
{
    // Arrange
    potr_packet packet = {};
    potr_internal_packet_session_hdr session = {};
    uint8_t payload[POTR_NACK_PAYLOAD_SIZE] = {};
    const std::vector<uint8_t> expected = {0x01U, 0x02U, 0x03U, 0x04U, 0x11U, 0x12U,
                                           0x13U, 0x14U, 0x15U, 0x16U, 0x17U, 0x18U};

    // Pre-Assert

    // Act
    // [手順] - 通番 9 と、96 ビットの番号 0x01020304_1112131415161718 を指定して NACK を構築する。
    int actual_ret =
        potr_internal_packet_build_nack(&packet, &session, 9U, payload, 0x01020304U, UINT64_C(0x1112131415161718));

    // [手順] - ペイロードの格納先に NULL を指定して NACK を構築する。
    int null_ret = potr_internal_packet_build_nack(&packet, &session, 9U, nullptr, 0U, 0U);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);             // [確認_正常系] - actual_ret が POTR_OK であること。
    EXPECT_EQ(9U, ntohl(packet.ack_num));       // [確認_正常系] - 要求する通番が 9 であること。
    EXPECT_EQ(12U, ntohs(packet.payload_size)); // [確認_正常系] - ペイロード長が 12 であること。
    EXPECT_EQ(payload, packet.payload);         // [確認_正常系] - ペイロードが、渡した格納先を指すこと。

    // [確認_正常系] - 上位 32 ビット、下位 64 ビットの順に、ネットワーク バイト オーダーで格納すること。
    EXPECT_EQ(expected, std::vector<uint8_t>(payload, payload + sizeof(payload)));

    // [確認_異常系] - null_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_ret);
}

// parse が、NACK のペイロードと鍵の番号を持たない版 6 のパケットを、版の不一致として拒否することの確認
TEST_F(packetTest, rejects_protocol_version_six)
{
    // Arrange
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE];
    potr_packet parsed = {};
    build_wire_packet(wire, 6U); // [状態] - protocol_version を 6 にする。

    // Pre-Assert

    // Act
    int actual_ret = potr_internal_packet_parse(&parsed, wire, sizeof(wire)); // [手順] - ヘッダーを解析する。

    // Assert
    EXPECT_EQ(7U, POTR_PROTOCOL_VERSION);     // [確認_正常系] - 現在の版が 7 であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret); // [確認_異常系] - actual_ret が POTR_ERR_PROTOCOL であること。
}

// parse が、フロー制御パケットを持たない版 2 のパケットを拒否することの確認
TEST_F(packetTest, rejects_protocol_version_two)
{
    // Arrange
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE];
    potr_packet parsed = {};
    build_wire_packet(wire, 2U); // [状態] - protocol_version を 2 にする。
    // Pre-Assert
    // Act
    int version_ret = potr_internal_packet_parse(&parsed, wire, sizeof(wire));
    // [手順] - 88 バイトで解析する。
    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, version_ret); // [確認_異常系] - 版 2 のパケットを拒否すること。
}

// フロー制御パケットの構築で、種別、状態、送出上限、理由のペイロード、通番が設定されることの確認
TEST_F(packetTest, build_flow_control_sets_flag_state_and_send_limit)
{
    // Arrange
    potr_packet packet;
    potr_internal_packet_session_hdr session = {};
    uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE];
    const uint8_t expected_payload[6] = {(uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS, 0x12U, 0x34U, 0x56U, 0x78U, 0x03U};
    session.service_id = 42;
    session.session_id = 7U;
    memset(&packet, 0xFF, sizeof(packet));  // [状態] - 出力領域を非ゼロにする。
    memset(payload, 0xEE, sizeof(payload)); // [状態] - ペイロードの格納先を非ゼロにする。
    // Pre-Assert
    // Act
    int actual_ret = potr_internal_packet_build_flow_control(
        &packet, &session, payload, POTR_FLOW_CONTROL_STATE_SUPPRESS, 0x12345678U,
        (uint8_t)(POTR_FLOW_CONTROL_REASON_CAPACITY | POTR_FLOW_CONTROL_REASON_TRACE));
    // [手順] - 状態を「抑制の要求」、送出上限を 0x12345678、理由を容量と通信記録として potr_internal_packet_build_flow_control() を呼び出す。
    // Assert
    ASSERT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 戻り値が POTR_OK であること。
    // [確認_正常系] - flags が POTR_FLAG_FLOW_CONTROL であること。
    EXPECT_EQ(htons(POTR_FLAG_FLOW_CONTROL), packet.flags);
    EXPECT_EQ(htons(6U), packet.payload_size); // [確認_正常系] - ペイロード長が 6 バイトであること。
    EXPECT_EQ(payload, packet.payload);       // [確認_正常系] - ペイロードが格納先を指すこと。
    // [確認_正常系] - ペイロードが、状態 1 バイト、ネットワーク バイト オーダーの送出上限 4 バイト、理由 1 バイトの順であること。
    EXPECT_EQ(0, memcmp(expected_payload, payload, sizeof(payload)));
    EXPECT_EQ(0U, packet.seq_num); // [確認_正常系] - seq_num が 0 であること。
    EXPECT_EQ(0U, packet.ack_num); // [確認_正常系] - ack_num が 0 であること。
    // [確認_正常系] - protocol_version が現行の版であること。
    EXPECT_EQ(htonl(POTR_PROTOCOL_VERSION), packet.protocol_version);
    EXPECT_EQ(0U, packet.tx_counter); // [確認_正常系] - 送出通番が 0 であること。
}

// フロー制御パケットの構築が、定義されていない状態の値と NULL の格納先を拒否することの確認
TEST_F(packetTest, build_flow_control_rejects_undefined_state)
{
    // Arrange
    potr_packet packet = {};
    potr_internal_packet_session_hdr session = {};
    uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {};
    // Pre-Assert
    // Act
    int undefined_zero_ret = potr_internal_packet_build_flow_control(&packet, &session, payload,
                                                                     static_cast<potr_flow_control_state>(0), 0U, 0U);
    int undefined_three_ret = potr_internal_packet_build_flow_control(&packet, &session, payload,
                                                                      static_cast<potr_flow_control_state>(3), 0U, 0U);
    int null_ret =
        potr_internal_packet_build_flow_control(&packet, &session, nullptr, POTR_FLOW_CONTROL_STATE_RESUME, 0U, 0U);
    int resume_ret = potr_internal_packet_build_flow_control(&packet, &session, payload, POTR_FLOW_CONTROL_STATE_RESUME,
                                                             0xFFFFFFFFU, 0U);
    // [手順] - 状態が 0、3、格納先が NULL、「解除」(送出上限 0xFFFFFFFF) の場合でそれぞれ構築する。
    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, undefined_zero_ret); // [確認_異常系] - 状態 0 を拒否すること。
    // [確認_異常系] - 状態 3 (監視対象の一覧は専用の関数で構築する) を拒否すること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, undefined_three_ret);
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_ret); // [確認_異常系] - 格納先が NULL の場合を拒否すること。
    EXPECT_EQ(POTR_OK, resume_ret);                 // [確認_正常系] - 状態「解除」の戻り値が POTR_OK であること。
    EXPECT_EQ((uint8_t)POTR_FLOW_CONTROL_STATE_RESUME, payload[0]); // [確認_正常系] - 先頭が状態「解除」であること。
    EXPECT_EQ(0xFFU, payload[4]); // [確認_正常系] - 送出上限の最下位バイトが格納されること。
}

// 開封済みのフロー制御パケットから状態、送出上限、理由を取り出し、構築と往復で一致することの確認
TEST_F(packetTest, flow_control_payload_decode_round_trip)
{
    // Arrange
    potr_packet built;
    potr_packet received;
    potr_internal_packet_session_hdr session = {};
    uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE];
    potr_flow_control_state state = {};
    uint32_t send_limit = 0U;
    uint8_t reasons = 0xFFU;
    // [状態] - 状態「解除」、送出上限 0xFFFFFFFE (通番の循環の直前)、理由 0 でパケットを構築する。
    // [状態確認] - 構築の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_flow_control(&built, &session, payload,
                                                               POTR_FLOW_CONTROL_STATE_RESUME, 0xFFFFFFFEU, 0U));
    memset(&received, 0, sizeof(received));
    received.payload = built.payload;
    // [状態] - 開封後と同じく、ペイロード長をホスト バイト オーダーにする。
    received.payload_size = ntohs(built.payload_size);
    // Pre-Assert
    // Act
    // [手順] - 状態、送出上限、理由を取り出す。
    int actual_ret = flow_control_payload_decode(&received, &state, &send_limit, &reasons);
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                   // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_FLOW_CONTROL_STATE_RESUME, state); // [確認_正常系] - 状態が「解除」であること。
    EXPECT_EQ(0xFFFFFFFEU, send_limit);               // [確認_正常系] - 送出上限が構築した値と一致すること。
    EXPECT_EQ(0U, reasons);                           // [確認_正常系] - 理由が 0 であること。
}

// 長さが 6 バイトでない抑制の要求、不正な状態、0 でない通番、NULL のペイロードを破棄することの確認
TEST_F(packetTest, flow_control_payload_decode_rejects_malformed)
{
    // Arrange
    const uint8_t valid[7] = {(uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS,  0U, 0U, 0U, 1U,
                              (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY, 0U};
    const uint8_t state_zero[6] = {0U, 0U, 0U, 0U, 1U, (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY};
    const uint8_t state_three[6] = {3U, 0U, 0U, 0U, 1U, (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY};
    potr_packet cases[8];
    int actual_rets[8] = {};
    potr_flow_control_state state = {};
    uint32_t send_limit = 0U;
    uint8_t reasons = 0U;
    for (size_t i = 0; i < 8; i++)
    {
        memset(&cases[i], 0, sizeof(cases[i]));
        cases[i].payload = valid;
        cases[i].payload_size = 6U;
    }
    cases[0].payload_size = 1U;     // 状態だけ
    cases[1].payload_size = 7U;     // 長すぎる
    cases[2].payload = state_zero;  // 状態が 0
    cases[3].payload = state_three; // 状態が 3
    cases[4].seq_num = 1U;          // seq_num が 0 でない
    cases[5].ack_num = 1U;          // ack_num が 0 でない
    cases[6].payload = nullptr;     // ペイロードが NULL
    cases[7].payload_size = 5U;     // 版 5 の形式 (理由の 1 バイトがない)
    // [状態] - 8 種類の不正なパケットを用意する (ループ 8 回)。
    // Pre-Assert
    // Act
    for (size_t i = 0; i < 8; i++)
    {
        actual_rets[i] = flow_control_payload_decode(&cases[i], &state, &send_limit, &reasons);
    }
    // [手順] - 8 種類のパケットで状態、送出上限、理由を取り出し、戻り値を記録する。
    // Assert
    for (size_t i = 0; i < 8; i++)
    {
        // [確認_異常系] - 戻り値が POTR_ERR_PROTOCOL であること。(確認 8 回)
        EXPECT_EQ(POTR_ERR_PROTOCOL, actual_rets[i]);
    }
}

// 抑制の要求と解除のそれぞれで、理由の 1 バイトの 256 通りのうち、意味を持つ組み合わせだけを組み立て、取り出すことの確認
// potr-req: id=POTR-TRACE-FUNC-053; uuid=14f3f632-2d03-4a88-be1e-d2765e089c92
TEST_F(packetTest, flow_control_reasons_accept_only_meaningful_combinations)
{
    // Arrange
    potr_internal_packet_session_hdr session = {};
    const potr_flow_control_state states[2] = {POTR_FLOW_CONTROL_STATE_SUPPRESS, POTR_FLOW_CONTROL_STATE_RESUME};
    const uint32_t limits[2] = {0U, 1U};
    std::vector<uint32_t> accepted_build;
    std::vector<uint32_t> accepted_decode;
    // 受理する組み合わせ。値は「状態 × 0x1000 + 送出上限 × 0x100 + 理由」とする。
    const std::vector<uint32_t> expected = {
        0x1001U, 0x1002U, 0x1003U, 0x1082U, // 抑制の要求、送出上限の欄が 0
        0x1101U, 0x1102U, 0x1103U,          // 抑制の要求、送出上限の欄が 1
        0x2000U, 0x2080U,                   // 解除、送出上限の欄が 0
        0x2100U,                            // 解除、送出上限の欄が 1
    };
    // [状態] - 状態 2 通り、送出上限の欄 2 通り、理由 256 通りの、1024 通りの組み合わせを用意する。
    // Pre-Assert
    // Act
    for (const potr_flow_control_state state : states)
    {
        for (const uint32_t limit : limits)
        {
            for (uint32_t reasons = 0U; reasons <= 0xFFU; reasons++)
            {
                const uint32_t key = (static_cast<uint32_t>(state) * 0x1000U) + (limit * 0x100U) + reasons;
                uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {};
                uint8_t received_payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {
                    static_cast<uint8_t>(state),  0U, 0U, 0U, static_cast<uint8_t>(limit),
                    static_cast<uint8_t>(reasons)};
                potr_packet built = {};
                potr_packet received = {};
                potr_flow_control_state decoded_state = {};
                uint32_t decoded_limit = 0xFFFFFFFFU;
                uint8_t decoded_reasons = 0U;
                if (potr_internal_packet_build_flow_control(&built, &session, payload, state, limit,
                                                            static_cast<uint8_t>(reasons)) == POTR_OK)
                {
                    accepted_build.push_back(key);
                }
                received.payload = received_payload;
                received.payload_size = POTR_FLOW_CONTROL_PAYLOAD_SIZE;
                if (flow_control_payload_decode(&received, &decoded_state, &decoded_limit, &decoded_reasons) ==
                        POTR_OK &&
                    decoded_state == state && decoded_limit == limit && decoded_reasons == reasons)
                {
                    accepted_decode.push_back(key);
                }
            }
        }
    }
    // [手順] - 組み合わせごとに、組み立てと取り出しを行い、成功した組み合わせを記録する (ループ 1024 回)。
    // Assert
    EXPECT_EQ(expected, accepted_build); // [確認_正常系] - 組み立てに成功するのが、意味を持つ 10 通りだけであること。
    // [確認_正常系] - 取り出しに成功するのが同じ 10 通りだけで、取り出した値が元の値と一致すること。
    EXPECT_EQ(expected, accepted_decode);
}

// フロー制御パケットの形式の検査が、5 種の状態の正しい形式を受理し、理由、長さ、状態の不正を拒否することの確認
TEST_F(packetTest, flow_control_is_well_formed_covers_every_state)
{
    // Arrange
    const uint8_t suppress[6] = {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_SUPPRESS), 0U, 0U, 0U, 1U,
                                 static_cast<uint8_t>(POTR_FLOW_CONTROL_REASON_CAPACITY)};
    const uint8_t no_reason[6] = {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_SUPPRESS), 0U, 0U, 0U, 1U, 0U};
    const uint8_t resume[6] = {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_RESUME), 0U, 0U, 0U, 1U, 0U};
    const uint8_t query[1] = {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_QUERY)};
    const uint8_t unlimited[5] = {static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_UNLIMITED), 0U, 0U, 0U, 0U};
    const uint8_t undefined[6] = {6U, 0U, 0U, 0U, 1U, 0U};
    uint8_t monitor[POTR_FLOW_CONTROL_MONITOR_HEADER_SIZE + POTR_FLOW_CONTROL_MONITOR_ENTRY_SIZE] = {
        static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_MONITOR), 1U};
    struct Case
    {
        const uint8_t *payload;
        size_t size;
        int expected;
        int padding; // 構造体の末尾を 8 バイト境界にそろえるためのパディング
    };
    const Case cases[] = {
        {suppress, sizeof(suppress), 1, 0},    // 抑制の要求
        {resume, sizeof(resume), 1, 0},        // 解除
        {monitor, sizeof(monitor), 1, 0},      // 監視対象の一覧
        {query, sizeof(query), 1, 0},          // 問い合わせ
        {unlimited, sizeof(unlimited), 1, 0},  // 上限なし
        {no_reason, sizeof(no_reason), 0, 0},  // 理由のない要求
        {suppress, 5U, 0, 0},                  // 理由の 1 バイトがない要求
        {monitor, sizeof(monitor) - 1U, 0, 0}, // 長さが台数に合わない監視対象の一覧
        {undefined, sizeof(undefined), 0, 0},  // 定義していない状態
        {nullptr, 0U, 0, 0},                   // ペイロードがない
    };
    const size_t case_count = CPLAT_COUNTOF(cases);
    int actual[CPLAT_COUNTOF(cases)] = {};
    // [状態] - 正しい形式の 5 種類と、不正な形式の 5 種類のパケットを用意する。
    // Pre-Assert
    // Act
    for (size_t i = 0U; i < case_count; i++)
    {
        potr_packet packet = {};
        packet.payload = cases[i].payload;
        packet.payload_size = static_cast<uint16_t>(cases[i].size);
        actual[i] = flow_control_is_well_formed(&packet);
    }
    // [手順] - 10 種類のパケットの形式を検査する (ループ 10 回)。
    // Assert
    for (size_t i = 0U; i < case_count; i++)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(cases[i].expected, actual[i]); // [確認_正常系] - 条件ごとの期待値と一致すること。(確認 10 回)
    }
}

// parse が版 1 のヘッダーと、版 1 を指定した十分な長さのパケットを拒否することの確認
TEST_F(packetTest, rejects_protocol_version_one)
{
    // Arrange
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE];
    potr_packet parsed = {};
    build_wire_packet(wire, 1U); // [状態] - protocol_version を 1 にする。
    // Pre-Assert
    // Act
    int short_ret = potr_internal_packet_parse(&parsed, wire, 40U);
    int version_ret = potr_internal_packet_parse(&parsed, wire, sizeof(wire));
    // [手順] - 40 バイトと 88 バイトでそれぞれ解析する。
    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, short_ret);   // [確認_異常系] - 40 バイトのパケットを拒否すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, version_ret); // [確認_異常系] - 版 1 のパケットを拒否すること。
}

// NBO の送出情報を wire の各フィールドへ設定して復号できることの確認
TEST_F(packetTest, transmission_fields_round_trip)
{
    // Arrange
    potr_packet decoded = {};
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE];
    build_wire_packet(wire, POTR_PROTOCOL_VERSION);
    write_u32_be(wire, 32U, POTR_TIME_STATE_TX_UTC_VALID | POTR_TIME_STATE_ELAPSED_VALID);
    write_i64_be(wire, 48U, INT64_C(0x123456789ABCDEF0));
    write_i64_be(wire, 56U, INT64_C(-123456789012));
    write_i64_be(wire, 64U, 123456789);
    write_i64_be(wire, 72U, INT64_C(0x123456789));
    write_i64_be(wire, 80U, 987654321);
    // [状態] - 時刻状態と各数値欄をネットワーク バイト オーダーで設定する。
    // Pre-Assert
    // Act
    int actual_ret = potr_internal_packet_parse(&decoded, wire, sizeof(wire));
    // [手順] - 固定長ヘッダーを解析する。
    // Assert
    ASSERT_EQ(POTR_OK, actual_ret);                              // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_EQ(UINT64_C(0x123456789ABCDEF0), decoded.tx_counter); // [確認_正常系] - 送出通番が復元されること。
    EXPECT_EQ(INT64_C(-123456789012), decoded.tx_tv_sec);        // [確認_正常系] - 送出 UTC 秒が復元されること。
    EXPECT_EQ(123456789, decoded.tx_tv_nsec);                    // [確認_正常系] - 送出 UTC ナノ秒が復元されること。
    EXPECT_EQ(INT64_C(0x123456789), decoded.elapsed_sec);        // [確認_正常系] - 経過秒が復元されること。
    EXPECT_EQ(987654321, decoded.elapsed_nsec);                  // [確認_正常系] - 経過ナノ秒が復元されること。
}

// 制御パケットの build が送出情報と予約領域をゼロ初期化することの確認
TEST_F(packetTest, control_builders_clear_transmission_fields)
{
    // Arrange
    potr_packet packets[5];
    potr_internal_packet_session_hdr session = {};
    uint8_t nack_payload[POTR_NACK_PAYLOAD_SIZE];
    int results[5];
    memset(packets, 0xFF, sizeof(packets)); // [状態] - 各出力領域を非ゼロにする。
    // Pre-Assert
    // Act
    results[0] = potr_internal_packet_build_nack(&packets[0], &session, 1U, nack_payload, 0U, 0U);
    results[1] = potr_internal_packet_build_ping(&packets[1], &session, 1U, nullptr, 0U);
    results[2] = potr_internal_packet_build_reject(&packets[2], &session, 1U);
    results[3] = potr_internal_packet_build_fin(&packets[3], &session);
    results[4] = potr_internal_packet_build_fin_ack(&packets[4], &session, 1U);
    // [手順] - NACK、PING、REJECT、FIN、FIN_ACK を構築する。
    // Assert
    for (size_t i = 0; i < 5U; i++)
    {
        EXPECT_EQ(POTR_OK, results[i]);        // [確認_正常系 回数=5] - build の戻り値が POTR_OK であること。
        EXPECT_EQ(0U, packets[i].tx_counter);  // [確認_正常系 回数=5] - 送出通番が 0 であること。
        EXPECT_EQ(0, packets[i].tx_tv_sec);    // [確認_正常系 回数=5] - 送出秒部が 0 であること。
        EXPECT_EQ(0, packets[i].tx_tv_nsec);   // [確認_正常系 回数=5] - 送出ナノ秒部が 0 であること。
        EXPECT_EQ(0U, packets[i].key_number);  // [確認_正常系 回数=5] - 鍵の番号が 0 であること。
        EXPECT_EQ(0U, packets[i].time_state);  // [確認_正常系 回数=5] - 時刻状態が未設定であること。
        EXPECT_EQ(0, packets[i].elapsed_sec);  // [確認_正常系 回数=5] - 経過秒が 0 であること。
        EXPECT_EQ(0, packets[i].elapsed_nsec); // [確認_正常系 回数=5] - 経過ナノ秒が 0 であること。
    }
}

// 監視対象の一覧のパケットを構築し、状態、台数、受信者のセッション識別子を格納し、解析と往復で一致することの確認
TEST_F(packetTest, build_flow_control_list_round_trip)
{
    // Arrange
    potr_packet packet;
    potr_packet received;
    potr_internal_packet_session_hdr session = {};
    potr_internal_packet_session_hdr receivers[2] = {};
    potr_internal_packet_session_hdr decoded[2] = {};
    uint8_t payload[POTR_FLOW_CONTROL_MONITOR_PAYLOAD_MAX];
    const uint8_t expected_first[POTR_FLOW_CONTROL_MONITOR_ENTRY_SIZE] = {
        0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U, 0x00U, 0x00U,
        0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x09U, 0xA1U, 0xA2U, 0xA3U, 0xA4U};
    size_t count = 0U;
    session.service_id = 42;
    session.session_id = 7U;
    // [状態] - 2 台の受信者のセッション識別子を用意する。
    receivers[0].session_tv_sec = 0x0102030405060708LL;
    receivers[0].session_id = 0xA1A2A3A4U;
    receivers[0].session_tv_nsec = 9;
    receivers[1].session_tv_sec = 100;
    receivers[1].session_id = 0x55U;
    receivers[1].session_tv_nsec = 999999999;
    memset(&packet, 0xFF, sizeof(packet));  // [状態] - 出力領域を非ゼロにする。
    memset(payload, 0xEE, sizeof(payload)); // [状態] - ペイロードの格納先を非ゼロにする。
    // Pre-Assert
    // Act
    int actual_ret = potr_internal_packet_build_flow_control_list(&packet, &session, payload, receivers, 2U);
    // [手順] - 2 台の一覧で potr_internal_packet_build_flow_control_list() を呼び出す。
    memset(&received, 0, sizeof(received));
    received.payload = packet.payload;
    // [手順] - 開封後と同じく、ペイロード長をホスト バイト オーダーにする。
    received.payload_size = ntohs(packet.payload_size);
    int decode_ret = flow_control_monitor_decode(&received, &count); // [手順] - 台数を取り出す。
    flow_control_monitor_entry(&received, 0U, &decoded[0]);
    flow_control_monitor_entry(&received, 1U, &decoded[1]);
    // [手順] - 2 台分の受信者のセッション識別子を取り出す。
    // Assert
    ASSERT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 戻り値が POTR_OK であること。
    // [確認_正常系] - flags が POTR_FLAG_FLOW_CONTROL であること。
    EXPECT_EQ(htons(POTR_FLAG_FLOW_CONTROL), packet.flags);
    EXPECT_EQ(htons(42U), packet.payload_size); // [確認_正常系] - ペイロード長が 2 + 20 × 2 バイトであること。
    EXPECT_EQ(payload, packet.payload);        // [確認_正常系] - ペイロードが格納先を指すこと。
    EXPECT_EQ((uint8_t)POTR_FLOW_CONTROL_STATE_MONITOR, payload[0]); // [確認_正常系] - 先頭が状態 3 であること。
    EXPECT_EQ(2U, payload[1]); // [確認_正常系] - 次の 1 バイトが台数 2 であること。
    // [確認_正常系] - 1 台目が UTC 秒 8 バイト、UTC ナノ秒 8 バイト、session_id 4 バイトのネットワーク バイト オーダーであること。
    EXPECT_EQ(0, memcmp(expected_first, payload + 2, sizeof(expected_first)));
    EXPECT_EQ(0U, packet.seq_num);           // [確認_正常系] - seq_num が 0 であること。
    EXPECT_EQ(0U, packet.ack_num);           // [確認_正常系] - ack_num が 0 であること。
    EXPECT_EQ(htonl(7U), packet.session_id); // [確認_正常系] - 送信者自身のセッション識別子であること。
    EXPECT_EQ(POTR_OK, decode_ret);          // [確認_正常系] - 解析の戻り値が POTR_OK であること。
    EXPECT_EQ(2U, count);                    // [確認_正常系] - 台数が 2 であること。
    // [確認_正常系] - 1 台目の session_tv_sec が一致すること。
    EXPECT_EQ(receivers[0].session_tv_sec, decoded[0].session_tv_sec);
    EXPECT_EQ(receivers[0].session_id, decoded[0].session_id); // [確認_正常系] - 1 台目の session_id が一致すること。
    // [確認_正常系] - 1 台目の session_tv_nsec が一致すること。
    EXPECT_EQ(receivers[0].session_tv_nsec, decoded[0].session_tv_nsec);
    // [確認_正常系] - 2 台目の session_tv_sec が一致すること。
    EXPECT_EQ(receivers[1].session_tv_sec, decoded[1].session_tv_sec);
    EXPECT_EQ(receivers[1].session_id, decoded[1].session_id); // [確認_正常系] - 2 台目の session_id が一致すること。
    // [確認_正常系] - 2 台目の session_tv_nsec が一致すること。
    EXPECT_EQ(receivers[1].session_tv_nsec, decoded[1].session_tv_nsec);
}

// 監視対象の一覧の構築が、台数が範囲外の場合と NULL の引数を拒否することの確認
TEST_F(packetTest, build_flow_control_list_rejects_invalid_arguments)
{
    // Arrange
    potr_packet packet = {};
    potr_internal_packet_session_hdr session = {};
    potr_internal_packet_session_hdr receivers[POTR_FLOW_CONTROL_MONITORED_RECEIVER_MAX + 1U] = {};
    uint8_t payload[POTR_FLOW_CONTROL_MONITOR_PAYLOAD_MAX + POTR_FLOW_CONTROL_MONITOR_ENTRY_SIZE] = {};
    // Pre-Assert
    // Act
    int zero_ret = potr_internal_packet_build_flow_control_list(&packet, &session, payload, receivers, 0U);
    int over_ret = potr_internal_packet_build_flow_control_list(&packet, &session, payload, receivers,
                                                                POTR_FLOW_CONTROL_MONITORED_RECEIVER_MAX + 1U);
    int max_ret = potr_internal_packet_build_flow_control_list(&packet, &session, payload, receivers,
                                                               POTR_FLOW_CONTROL_MONITORED_RECEIVER_MAX);
    int null_receivers_ret = potr_internal_packet_build_flow_control_list(&packet, &session, payload, nullptr, 1U);
    int null_payload_ret = potr_internal_packet_build_flow_control_list(&packet, &session, nullptr, receivers, 1U);
    // [手順] - 台数 0、65、64、受信者の配列が NULL、格納先が NULL の場合でそれぞれ構築する。
    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, zero_ret); // [確認_異常系] - 台数 0 を拒否すること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, over_ret); // [確認_異常系] - 台数 65 を拒否すること。
    EXPECT_EQ(POTR_OK, max_ret);                    // [確認_正常系] - 台数 64 を受け付けること。
    // [確認_正常系] - 台数 64 のペイロード長が 2 + 20 × 64 バイトであること。
    EXPECT_EQ(htons((uint16_t)POTR_FLOW_CONTROL_MONITOR_PAYLOAD_MAX), packet.payload_size);
    // [確認_異常系] - 受信者の配列が NULL の場合を拒否すること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_receivers_ret);
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_payload_ret); // [確認_異常系] - 格納先が NULL の場合を拒否すること。
}

// 状態、台数、長さ、seq_num、ack_num が不正な監視対象の一覧を解析で拒否することの確認
TEST_F(packetTest, flow_control_monitor_decode_rejects_malformed)
{
    // Arrange
    uint8_t valid[POTR_FLOW_CONTROL_MONITOR_HEADER_SIZE + POTR_FLOW_CONTROL_MONITOR_ENTRY_SIZE] = {
        (uint8_t)POTR_FLOW_CONTROL_STATE_MONITOR, 1U};
    uint8_t wrong_state[sizeof(valid)] = {(uint8_t)POTR_FLOW_CONTROL_STATE_RESUME, 1U};
    uint8_t zero_count[POTR_FLOW_CONTROL_MONITOR_HEADER_SIZE] = {(uint8_t)POTR_FLOW_CONTROL_STATE_MONITOR, 0U};
    uint8_t over_count[POTR_FLOW_CONTROL_MONITOR_HEADER_SIZE] = {(uint8_t)POTR_FLOW_CONTROL_STATE_MONITOR, 65U};
    potr_packet cases[7];
    size_t count = 0U;
    memset(cases, 0, sizeof(cases));
    cases[0].payload = wrong_state;
    cases[0].payload_size = (uint16_t)sizeof(wrong_state); // 状態が 3 でない
    cases[1].payload = zero_count;
    cases[1].payload_size = (uint16_t)sizeof(zero_count); // 台数が 0
    cases[2].payload = over_count;
    cases[2].payload_size =
        (uint16_t)(POTR_FLOW_CONTROL_MONITOR_HEADER_SIZE + POTR_FLOW_CONTROL_MONITOR_ENTRY_SIZE * 65U);
    // 台数が 65
    cases[3].payload = valid;
    cases[3].payload_size = (uint16_t)(sizeof(valid) - 1U); // 長さが台数に合わない
    cases[4].payload = valid;
    cases[4].payload_size = (uint16_t)sizeof(valid);
    cases[4].seq_num = 1U; // seq_num が 0 でない
    cases[5].payload = valid;
    cases[5].payload_size = (uint16_t)sizeof(valid);
    cases[5].ack_num = 1U; // ack_num が 0 でない
    cases[6].payload = nullptr;
    cases[6].payload_size = (uint16_t)sizeof(valid); // ペイロードが NULL
    potr_packet accepted = {};
    accepted.payload = valid;
    accepted.payload_size = (uint16_t)sizeof(valid);
    int actual_rets[7] = {};
    // [状態] - 7 種類の不正な一覧と、正しい 1 台の一覧を用意する (ループ 7 回)。
    // Pre-Assert
    // Act
    for (size_t i = 0; i < 7; i++)
    {
        actual_rets[i] = flow_control_monitor_decode(&cases[i], &count);
    }
    // [手順] - 7 種類の不正な一覧を順に解析する。
    int accepted_ret = flow_control_monitor_decode(&accepted, &count); // [手順] - 正しい 1 台の一覧を解析する。
    // Assert
    for (size_t i = 0; i < 7; i++)
    {
        // [確認_異常系] - 不正な一覧を POTR_ERR_PROTOCOL とすること。(確認 7 回)
        EXPECT_EQ(POTR_ERR_PROTOCOL, actual_rets[i]);
    }
    EXPECT_EQ(POTR_OK, accepted_ret); // [確認_正常系] - 正しい一覧を受け付けること。
    EXPECT_EQ(1U, count);             // [確認_正常系] - 台数が 1 であること。
}

// parse が、旧版の版 3 のパケットを拒否することの確認
TEST_F(packetTest, rejects_protocol_version_three)
{
    // Arrange
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE];
    potr_packet parsed = {};
    build_wire_packet(wire, 3U); // [状態] - protocol_version を 3 にする。
    // Pre-Assert
    // Act
    int version_ret = potr_internal_packet_parse(&parsed, wire, sizeof(wire));
    // [手順] - 88 バイトで解析する。
    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, version_ret); // [確認_異常系] - 版 3 のパケットを拒否すること。
}

// 状態 4 (問い合わせ) のフロー制御パケットの構築と解析が往復で一致し、不正な形式を拒否することの確認
TEST_F(packetTest, flow_control_query_build_and_decode)
{
    // Arrange
    potr_packet built;
    potr_packet received;
    potr_internal_packet_session_hdr session = {};
    uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE];
    uint8_t bad_len_payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE] = {
        (uint8_t)POTR_FLOW_CONTROL_STATE_QUERY, 0U, 0U, 0U, 0U, 0U};
    potr_flow_control_state state = {};
    uint32_t send_limit = 99U;
    uint8_t reasons = 0xFFU;
    uint8_t bad_reasons = 0U;
    potr_flow_control_state bad_state = {};
    uint32_t bad_limit = 0U;
    session.service_id = 42;
    session.session_id = 7U;
    memset(&built, 0xFF, sizeof(built));
    memset(payload, 0xEE, sizeof(payload));
    // [状態] - 出力領域とペイロード格納先を非ゼロにする。
    // Pre-Assert
    // Act
    int build_ok =
        potr_internal_packet_build_flow_control(&built, &session, payload, POTR_FLOW_CONTROL_STATE_QUERY, 0U, 0U);
    // [手順] - 状態「問い合わせ」、送出上限 0 で構築する。
    int build_nonzero =
        potr_internal_packet_build_flow_control(&built, &session, payload, POTR_FLOW_CONTROL_STATE_QUERY, 1U, 0U);
    // [手順] - 状態「問い合わせ」、送出上限 1 で構築する。
    int build_reasons = potr_internal_packet_build_flow_control(
        &built, &session, payload, POTR_FLOW_CONTROL_STATE_QUERY, 0U, (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY);
    // [手順] - 状態「問い合わせ」に、理由を付けて構築する。
    memset(&received, 0, sizeof(received));
    received.payload = built.payload;
    received.payload_size = ntohs(built.payload_size);
    int decode_ok = flow_control_payload_decode(&received, &state, &send_limit, &reasons);
    // [手順] - 構築したパケットを解析する。
    potr_packet bad_len = {};
    bad_len.payload = bad_len_payload;
    bad_len.payload_size = POTR_FLOW_CONTROL_PAYLOAD_SIZE;
    int decode_bad_len = flow_control_payload_decode(&bad_len, &bad_state, &bad_limit, &bad_reasons);
    // [手順] - 問い合わせのペイロード長が 6 バイトのパケットを解析する。
    // Assert
    ASSERT_EQ(POTR_OK, build_ok); // [確認_正常系] - 状態「問い合わせ」の構築が POTR_OK であること。
    // [確認_正常系] - flags が POTR_FLAG_FLOW_CONTROL であること。
    EXPECT_EQ(htons(POTR_FLAG_FLOW_CONTROL), built.flags);
    EXPECT_EQ(htons(1U), built.payload_size); // [確認_正常系] - ペイロード長が 1 バイトであること。
    // [確認_正常系] - ペイロード先頭が状態 4 であること。
    EXPECT_EQ((uint8_t)POTR_FLOW_CONTROL_STATE_QUERY, payload[0]);
    // [確認_異常系] - 問い合わせで送出上限が 0 でない構築を拒否すること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, build_nonzero);
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, build_reasons); // [確認_異常系] - 問い合わせで理由を付けた構築を拒否すること。
    EXPECT_EQ(POTR_OK, decode_ok);                   // [確認_正常系] - 解析が POTR_OK であること。
    EXPECT_EQ(POTR_FLOW_CONTROL_STATE_QUERY, state); // [確認_正常系] - 状態が 4 であること。
    EXPECT_EQ(0U, send_limit);                       // [確認_正常系] - 送出上限が 0 であること。
    EXPECT_EQ(0U, reasons);                          // [確認_正常系] - 理由が 0 であること。
    // [確認_異常系] - ペイロード長が 1 バイトでない問い合わせを拒否すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, decode_bad_len);
}

// 状態 5 (上限なし) のフロー制御パケットの構築と解析が往復で一致し、不正な形式を拒否することの確認
TEST_F(packetTest, flow_control_unlimited_build_and_decode)
{
    // Arrange
    potr_packet built;
    potr_packet received;
    potr_internal_packet_session_hdr session = {};
    uint8_t payload[POTR_FLOW_CONTROL_PAYLOAD_SIZE];
    const uint8_t expected_payload[5] = {(uint8_t)POTR_FLOW_CONTROL_STATE_UNLIMITED, 0U, 0U, 0U, 0U};
    const uint8_t with_reasons_payload[6] = {(uint8_t)POTR_FLOW_CONTROL_STATE_UNLIMITED, 0U, 0U, 0U, 0U, 0U};
    const uint8_t nonzero_limit_payload[5] = {(uint8_t)POTR_FLOW_CONTROL_STATE_UNLIMITED, 0U, 0U, 0U, 1U};
    const uint8_t undefined_six_payload[6] = {6U, 0U, 0U, 0U, 0U, 0U};
    potr_flow_control_state state = {};
    uint32_t send_limit = 99U;
    uint8_t reasons = 0xFFU;
    uint8_t bad_reasons = 0U;
    potr_flow_control_state bad_state = {};
    uint32_t bad_limit = 0U;
    session.service_id = 42;
    session.session_id = 7U;
    memset(&built, 0xFF, sizeof(built));
    memset(payload, 0xEE, sizeof(payload));
    // [状態] - 出力領域とペイロード格納先を非ゼロにする。
    // Pre-Assert
    // Act
    int build_ok =
        potr_internal_packet_build_flow_control(&built, &session, payload, POTR_FLOW_CONTROL_STATE_UNLIMITED, 0U, 0U);
    // [手順] - 状態「上限なし」、送出上限 0 で構築する。
    int build_nonzero =
        potr_internal_packet_build_flow_control(&built, &session, payload, POTR_FLOW_CONTROL_STATE_UNLIMITED, 1U, 0U);
    // [手順] - 状態「上限なし」、送出上限 1 で構築する。
    int build_six = potr_internal_packet_build_flow_control(&built, &session, payload,
                                                            static_cast<potr_flow_control_state>(6), 0U, 0U);
    // [手順] - 未定義の状態 6 で構築する。
    memset(&received, 0, sizeof(received));
    received.payload = built.payload;
    received.payload_size = ntohs(built.payload_size);
    int decode_ok = flow_control_payload_decode(&received, &state, &send_limit, &reasons);
    // [手順] - 構築したパケットを解析する。
    potr_packet nonzero_pkt = {};
    nonzero_pkt.payload = nonzero_limit_payload;
    nonzero_pkt.payload_size = 5U;
    int decode_nonzero = flow_control_payload_decode(&nonzero_pkt, &bad_state, &bad_limit, &bad_reasons);
    // [手順] - 送出上限の欄が 0 でない「上限なし」パケットを解析する。
    potr_packet short_pkt = {};
    short_pkt.payload = expected_payload;
    short_pkt.payload_size = 1U;
    int decode_short = flow_control_payload_decode(&short_pkt, &bad_state, &bad_limit, &bad_reasons);
    // [手順] - ペイロード長が 1 バイトの「上限なし」パケットを解析する。
    potr_packet with_reasons_pkt = {};
    with_reasons_pkt.payload = with_reasons_payload;
    with_reasons_pkt.payload_size = 6U;
    int decode_with_reasons = flow_control_payload_decode(&with_reasons_pkt, &bad_state, &bad_limit, &bad_reasons);
    // [手順] - 理由の 1 バイトを加えた 6 バイトの「上限なし」パケットを解析する。
    potr_packet six_pkt = {};
    six_pkt.payload = undefined_six_payload;
    six_pkt.payload_size = 6U;
    int decode_six = flow_control_payload_decode(&six_pkt, &bad_state, &bad_limit, &bad_reasons);
    // [手順] - 未定義の状態 6 のパケットを解析する。
    // Assert
    ASSERT_EQ(POTR_OK, build_ok); // [確認_正常系] - 状態「上限なし」の構築が POTR_OK であること。
    // [確認_正常系] - flags が POTR_FLAG_FLOW_CONTROL であること。
    EXPECT_EQ(htons(POTR_FLAG_FLOW_CONTROL), built.flags);
    EXPECT_EQ(htons(5U), built.payload_size); // [確認_正常系] - ペイロード長が 5 バイトであること。
    // [確認_正常系] - ペイロードが状態 5 と送出上限 0 の 5 バイトであること。
    EXPECT_EQ(0, memcmp(expected_payload, payload, sizeof(expected_payload)));
    // [確認_異常系] - 上限なしで送出上限が 0 でない構築を拒否すること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, build_nonzero);
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, build_six);     // [確認_異常系] - 未定義の状態 6 の構築を拒否すること。
    EXPECT_EQ(POTR_OK, decode_ok);                       // [確認_正常系] - 解析が POTR_OK であること。
    EXPECT_EQ(POTR_FLOW_CONTROL_STATE_UNLIMITED, state); // [確認_正常系] - 状態が 5 であること。
    EXPECT_EQ(0U, send_limit);                           // [確認_正常系] - 送出上限が 0 であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, decode_nonzero);        // [確認_異常系] - 送出上限が 0 でない上限なしを拒否すること。
    EXPECT_EQ(0U, reasons);                              // [確認_正常系] - 理由が 0 であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, decode_short); // [確認_異常系] - ペイロード長が 1 バイトの上限なしを拒否すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, decode_with_reasons); // [確認_異常系] - 理由の欄がある上限なしを拒否すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, decode_six);   // [確認_異常系] - 未定義の状態 6 を拒否すること。
}
