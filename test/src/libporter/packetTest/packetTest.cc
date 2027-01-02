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
#include <ostream>
#include <string>
#include <utility>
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
    int actual_ret = potr_internal_packet_build_packed(&pkt, &shdr, 9U, payload, sizeof(payload), 256U);

    // Assert
    // [確認_正常系] - potr_internal_packet_build_packed() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, actual_ret);
    EXPECT_EQ(256U, ntohl(pkt.ack_num)); // [確認_正常系] - ack_num に、渡した window_size の 256 が載ること。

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
    EXPECT_EQ(8U, POTR_PROTOCOL_VERSION); // [確認_正常系] - プロトコル版が 8 であること。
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
    int built = potr_internal_packet_build_packed(&packet, &session, 1U, &payload, 1U, 0U);

    // [手順] - DATA パケットを構築する。
    build_wire_packet(wire, POTR_PROTOCOL_VERSION);

    // [手順] - 構築したワイヤー データを解析する。
    write_u16_be(wire, 30U, 1U);
    wire[POTR_PACKET_HEADER_SIZE] = payload;
    int decoded = potr_internal_packet_parse(&parsed, wire, sizeof(wire));

    // Assert
    EXPECT_EQ(POTR_OK, built);             // [確認_正常系] - build の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, decoded);           // [確認_正常系] - parse の戻り値が POTR_OK であること。
    EXPECT_EQ(0U, parsed.member_id);       // [確認_正常系] - メンバー ID が 0 であること。
    EXPECT_EQ(0U, parsed.tx_counter_high); // [確認_正常系] - 送出番号上位 32 ビットが 0 であること。
    EXPECT_EQ(0U, parsed.tx_counter);      // [確認_正常系] - 送出通番が 0 であること。
    EXPECT_EQ(0, parsed.tx_tv_sec);        // [確認_正常系] - 送出秒部が 0 であること。
    EXPECT_EQ(0, parsed.tx_tv_nsec);       // [確認_正常系] - 送出ナノ秒部が 0 であること。
    EXPECT_EQ(0U, parsed.time_state);      // [確認_正常系] - 時刻情報の状態が未設定であること。
    EXPECT_EQ(0, parsed.elapsed_sec);      // [確認_正常系] - 経過秒が 0 であること。
    EXPECT_EQ(0, parsed.elapsed_nsec);     // [確認_正常系] - 経過ナノ秒が 0 であること。
    EXPECT_EQ(0xABU, parsed.payload[0]);   // [確認_正常系] - ペイロードが復元されること。
}

// parse が送出情報を NBO から復号し、time_state と数値欄の整合を検査することの確認
TEST_F(packetTest, parses_transmission_fields_with_valid_state)
{
    // Arrange
    // [状態] - 送出 UTC 時刻と有限の経過時間を NBO で設定する。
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

    // Pre-Assert
    // Act
    // [手順] - 96 バイトのヘッダーを解析する。
    int actual_ret = potr_internal_packet_parse(&parsed, wire, sizeof(wire));

    // Assert
    ASSERT_EQ(POTR_OK, actual_ret);                 // [確認_正常系] - 有効な時刻状態と数値欄を受理すること。
    EXPECT_EQ(0x01020304U, parsed.member_id);       // [確認_正常系] - メンバー ID が復元されること。
    EXPECT_EQ(0x05060708U, parsed.tx_counter_high); // [確認_正常系] - 送出番号上位 32 ビットが復元されること。

    // [確認_正常系] - 送出番号下位 64 ビットが復元されること。
    EXPECT_EQ(UINT64_C(0x123456789ABCDEF), parsed.tx_counter);
    EXPECT_EQ(-123456789, parsed.tx_tv_sec); // [確認_正常系] - 符号付きの送出秒部が復元されること。
    EXPECT_EQ(987654321, parsed.tx_tv_nsec); // [確認_正常系] - 送出ナノ秒部が復元されること。

    // [確認_正常系] - 時刻状態が復元されること。
    EXPECT_EQ(POTR_TIME_STATE_TX_UTC_VALID | POTR_TIME_STATE_ELAPSED_VALID, parsed.time_state);
    EXPECT_EQ(INT64_C(0x23456789ABCDEF0), parsed.elapsed_sec); // [確認_正常系] - 経過秒が復元されること。
    EXPECT_EQ(123456789, parsed.elapsed_nsec);                 // [確認_正常系] - 経過ナノ秒が復元されること。
    EXPECT_EQ(5678, parsed.session_tv_nsec); // [確認_正常系] - セッション開始時刻ナノ秒部が復元されること。
    EXPECT_EQ(wire + 96, parsed.payload);    // [確認_正常系] - ペイロード位置がオフセット 96 であること。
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

        // [手順] - 値を載せたヘッダーを解析する。
        int actual_ret = potr_internal_packet_parse(&parsed, wire, sizeof(wire));

        // Assert
        // [確認_正常系 回数=5] - potr_internal_packet_parse() の戻り値が POTR_OK であること。
        EXPECT_EQ(POTR_OK, actual_ret);
        EXPECT_EQ(value, parsed.max_receive_payload); // [確認_正常系 回数=5] - 上限の値が復元されること。

        // [確認_正常系 回数=5] - time_state が、上限の値の影響を受けずに復元されること。
        EXPECT_EQ(POTR_TIME_STATE_ELAPSED_VALID, parsed.time_state);
    }
}

// parse が、time_state の定義されていないビットを拒否することの確認
TEST_F(packetTest, rejects_undefined_time_state_bits)
{
    // Arrange
    const uint8_t values[] = {0x04U, 0x20U, 0x80U}; // [状態] - 定義されていないビットを 3 通り用意する。
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE];

    // Pre-Assert

    // Act
    for (uint8_t value : values)
    {
        potr_packet parsed = {};
        build_wire_packet(wire, POTR_PROTOCOL_VERSION);
        wire[POTR_PKT_OFF_TIME_STATE] = value;

        // [手順] - ビットを立てたヘッダーを解析する。
        int actual_ret = potr_internal_packet_parse(&parsed, wire, sizeof(wire));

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

// NACK が、受け入れた最大の送出番号の 12 バイトと、求める番号の 32 バイトのビット列を載せることの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
TEST_F(packetTest, build_nack_carries_accepted_counter_and_bitmap)
{
    // Arrange
    potr_packet packet = {};
    potr_internal_packet_session_hdr session = {};
    uint8_t payload[POTR_NACK_PAYLOAD_SIZE] = {};
    uint8_t bitmap[POTR_NACK_BITMAP_SIZE] = {};
    const uint8_t without_first[POTR_NACK_BITMAP_SIZE] = {0x02U};
    std::vector<uint8_t> expected = {0x01U, 0x02U, 0x03U, 0x04U, 0x11U, 0x12U,
                                     0x13U, 0x14U, 0x15U, 0x16U, 0x17U, 0x18U};
    expected.resize(44U, 0U);
    expected[12] = 0x81U; /* 位置 0 と 7 */
    expected[13] = 0x01U; /* 位置 8 */
    expected[43] = 0x80U; /* 位置 255 */

    for (size_t index : {0U, 7U, 8U, 255U})
    {
        nack_bitmap_set(bitmap, index); // [状態] - 位置 0、7、8、255 の番号を求めるビット列を用意する。
    }

    // Pre-Assert

    // Act
    // [手順] - 通番 9 と、96 ビットの番号 0x01020304_1112131415161718 と、ビット列を指定して NACK を構築する。
    int actual_ret = potr_internal_packet_build_nack(&packet, &session, 9U, payload, 0x01020304U,
                                                     UINT64_C(0x1112131415161718), bitmap);

    // [手順] - 格納先が NULL、ビット列が NULL、最初の番号を求めないビット列の場合で、それぞれ NACK を構築する。
    potr_packet unused = {};
    uint8_t unused_payload[POTR_NACK_PAYLOAD_SIZE] = {};
    int null_payload_ret = potr_internal_packet_build_nack(&unused, &session, 9U, nullptr, 0U, 0U, bitmap);
    int null_bitmap_ret = potr_internal_packet_build_nack(&unused, &session, 9U, unused_payload, 0U, 0U, nullptr);
    int without_first_ret =
        potr_internal_packet_build_nack(&unused, &session, 9U, unused_payload, 0U, 0U, without_first);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);             // [確認_正常系] - actual_ret が POTR_OK であること。
    EXPECT_EQ(9U, ntohl(packet.ack_num));       // [確認_正常系] - 要求する最初の通番が 9 であること。
    EXPECT_EQ(44U, ntohs(packet.payload_size)); // [確認_正常系] - ペイロード長が 44 であること。
    EXPECT_EQ(payload, packet.payload);         // [確認_正常系] - ペイロードが、渡した格納先を指すこと。

    // [確認_正常系] - 送出番号の上位 32 ビット、下位 64 ビット、下位のビットから並べたビット列の順に格納すること。
    EXPECT_EQ(expected, std::vector<uint8_t>(payload, payload + sizeof(payload)));

    // [確認_異常系] - null_payload_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_payload_ret);

    // [確認_異常系] - null_bitmap_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_bitmap_ret);

    // [確認_異常系] - without_first_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, without_first_ret);
}

// NACK と REJECT の形式の検査が、長さの違い、ペイロードのない形、最初の番号を求めないビット列を拒否することの確認
// potr-req: id=POTR-DELIVERY-FUNC-003; uuid=a7112d86-f721-45e9-aa27-adf0b87b6e7a
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_F(packetTest, nack_and_reject_forms_are_checked)
{
    // Arrange
    uint8_t valid[POTR_NACK_PAYLOAD_SIZE + 1U] = {};
    const uint8_t without_first[POTR_NACK_PAYLOAD_SIZE] = {};
    std::vector<int> nack_results;
    std::vector<int> reject_results;
    nack_bitmap_set(valid + POTR_NACK_OFF_BITMAP, 0U); // [状態] - 最初の番号だけを求めるペイロードを用意する。

    // Pre-Assert

    // Act
    // [手順] - NACK の長さを 0、12、43、44、45 バイトとして、形式を検査する。
    for (uint16_t size : std::vector<uint16_t>{0U, 12U, 43U, 44U, 45U})
    {
        potr_packet packet = {};
        packet.payload = valid;
        packet.payload_size = size;
        nack_results.push_back(nack_is_well_formed(&packet));
    }

    // [手順] - REJECT の長さを 0、19、20、21 バイトとして、形式を検査する。
    for (uint16_t size : std::vector<uint16_t>{0U, 19U, 20U, 21U})
    {
        potr_packet packet = {};
        packet.payload = valid;
        packet.payload_size = size;
        reject_results.push_back(reject_is_well_formed(&packet));
    }

    potr_packet unset = {};
    unset.payload_size = POTR_NACK_PAYLOAD_SIZE;
    const int nack_without_payload = nack_is_well_formed(&unset); // [手順] - ペイロードが NULL の形式を検査する。
    unset.payload_size = POTR_REJECT_PAYLOAD_SIZE;
    const int reject_without_payload = reject_is_well_formed(&unset);
    potr_packet missing_first = {};
    missing_first.payload = without_first;
    missing_first.payload_size = POTR_NACK_PAYLOAD_SIZE;

    // [手順] - 最初の番号を求めない NACK を検査する。
    const int nack_without_first = nack_is_well_formed(&missing_first);

    // Assert
    // [確認_正常系] - NACK で受理するのが 44 バイトだけであること。
    EXPECT_EQ((std::vector<int>{0, 0, 0, 1, 0}), nack_results);

    // [確認_正常系] - REJECT で受理するのが 20 バイトだけであること。
    EXPECT_EQ((std::vector<int>{0, 0, 1, 0}), reject_results);
    EXPECT_EQ(0, nack_without_payload);   // [確認_異常系] - ペイロードのない NACK を拒否すること。
    EXPECT_EQ(0, reject_without_payload); // [確認_異常系] - ペイロードのない REJECT を拒否すること。
    EXPECT_EQ(0, nack_without_first);     // [確認_異常系] - 最初の番号を求めない NACK を拒否すること。
}

// REJECT が、再送できない番号と、再送を求めた相手のセッション識別子を載せ、受けた側が自分宛てかを判定できることの確認
// potr-req: id=POTR-DELIVERY-FUNC-006; uuid=5dc200a9-d1ba-413e-8dea-f9f343c24b5d
TEST_F(packetTest, build_reject_carries_requester_identity)
{
    // Arrange
    potr_packet packet = {};
    potr_internal_packet_session_hdr session = {};
    potr_internal_packet_session_hdr requester = {};
    uint8_t payload[POTR_REJECT_PAYLOAD_SIZE] = {};
    const std::vector<uint8_t> expected = {0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U, 0x00U, 0x00U,
                                           0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x09U, 0xA1U, 0xA2U, 0xA3U, 0xA4U};
    requester.session_tv_sec = INT64_C(0x0102030405060708);
    requester.session_tv_nsec = 9;
    requester.session_id = 0xA1A2A3A4U; // [状態] - 再送を求めた相手のセッション識別子を用意する。
    const cplat_utc_time same = {INT64_C(0x0102030405060708), 9};
    const cplat_utc_time other_sec = {INT64_C(0x0102030405060709), 9};
    const cplat_utc_time other_nsec = {INT64_C(0x0102030405060708), 10};

    // Pre-Assert

    // Act
    // [手順] - 通番 0xFFFFFFFF の REJECT を構築する。
    const int actual_ret = potr_internal_packet_build_reject(&packet, &session, 0xFFFFFFFFU, payload, &requester);
    potr_packet unused = {};

    // [手順] - 格納先と、相手の識別子に NULL を指定して構築する。
    const int null_payload_ret = potr_internal_packet_build_reject(&unused, &session, 1U, nullptr, &requester);
    const int null_requester_ret = potr_internal_packet_build_reject(&unused, &session, 1U, payload, nullptr);

    // [手順] - 識別子、開始時刻の秒、ナノ秒のそれぞれが違うセッションと比べる。
    const std::vector<int> matches = {session_identity_matches(payload, 0xA1A2A3A4U, &same),
                                      session_identity_matches(payload, 0xA1A2A3A5U, &same),
                                      session_identity_matches(payload, 0xA1A2A3A4U, &other_sec),
                                      session_identity_matches(payload, 0xA1A2A3A4U, &other_nsec)};

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                   // [確認_正常系] - actual_ret が POTR_OK であること。
    EXPECT_EQ(htons(POTR_FLAG_REJECT), packet.flags); // [確認_正常系] - flags が POTR_FLAG_REJECT であること。
    EXPECT_EQ(0xFFFFFFFFU, ntohl(packet.ack_num));    // [確認_正常系] - 再送できない番号が 0xFFFFFFFF であること。
    EXPECT_EQ(20U, ntohs(packet.payload_size));       // [確認_正常系] - ペイロード長が 20 であること。

    // [確認_正常系] - UTC 秒、UTC ナノ秒、識別子の順に、ネットワーク バイト オーダーで格納すること。
    EXPECT_EQ(expected, std::vector<uint8_t>(payload, payload + sizeof(payload)));
    EXPECT_EQ((std::vector<int>{1, 0, 0, 0}), matches); // [確認_正常系] - すべてが同じセッションだけに一致すること。

    // [確認_異常系] - null_payload_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_payload_ret);

    // [確認_異常系] - null_requester_ret が POTR_ERR_INVALID_ARGUMENT であること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_requester_ret);
}

// parse が、直前の版 7 のパケットを、版の不一致として拒否することの確認
TEST_F(packetTest, rejects_protocol_version_seven)
{
    // Arrange
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE];
    potr_packet parsed = {};
    build_wire_packet(wire, 7U); // [状態] - protocol_version を 7 にする。

    // Pre-Assert

    // Act
    int actual_ret = potr_internal_packet_parse(&parsed, wire, sizeof(wire)); // [手順] - ヘッダーを解析する。

    // Assert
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
    // [手順] - 88 バイトで解析する。
    int version_ret = potr_internal_packet_parse(&parsed, wire, sizeof(wire));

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
    // [手順] - 状態を「抑制の要求」、送出上限を 0x12345678、理由を容量と通信記録、次に受け取る番号を 0xFFFFFFFE、受け取り始めの番号を 5 として potr_internal_packet_build_flow_control() を呼び出す。
    int actual_ret = potr_internal_packet_build_flow_control(
        &packet, &session, payload, POTR_FLOW_CONTROL_STATE_SUPPRESS, 0x12345678U,
        (uint8_t)(POTR_FLOW_CONTROL_REASON_CAPACITY | POTR_FLOW_CONTROL_REASON_TRACE), 0xFFFFFFFEU, 5U);

    // Assert
    ASSERT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 戻り値が POTR_OK であること。

    // [確認_正常系] - flags が POTR_FLAG_FLOW_CONTROL であること。
    EXPECT_EQ(htons(POTR_FLAG_FLOW_CONTROL), packet.flags);
    EXPECT_EQ(htons(6U), packet.payload_size); // [確認_正常系] - ペイロード長が 6 バイトであること。
    EXPECT_EQ(payload, packet.payload);        // [確認_正常系] - ペイロードが格納先を指すこと。

    // [確認_正常系] - ペイロードが、状態 1 バイト、ネットワーク バイト オーダーの送出上限 4 バイト、理由 1 バイトの順であること。
    EXPECT_EQ(0, memcmp(expected_payload, payload, sizeof(payload)));
    EXPECT_EQ(htonl(0xFFFFFFFEU), packet.seq_num); // [確認_正常系] - seq_num が、次に受け取る番号であること。
    EXPECT_EQ(htonl(5U), packet.ack_num);          // [確認_正常系] - ack_num が、受け取り始めの番号であること。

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
    // [手順] - 状態が 0、3、4 (問い合わせ)、格納先が NULL、「解除」(送出上限 0xFFFFFFFF) の場合でそれぞれ構築する。
    int undefined_zero_ret = potr_internal_packet_build_flow_control(
        &packet, &session, payload, static_cast<potr_flow_control_state>(0), 0U, 0U, 0U, 0U);
    int undefined_three_ret = potr_internal_packet_build_flow_control(
        &packet, &session, payload, static_cast<potr_flow_control_state>(3), 0U, 0U, 0U, 0U);
    int query_ret = potr_internal_packet_build_flow_control(&packet, &session, payload, POTR_FLOW_CONTROL_STATE_QUERY,
                                                            0U, 0U, 0U, 0U);
    int null_ret = potr_internal_packet_build_flow_control(&packet, &session, nullptr, POTR_FLOW_CONTROL_STATE_RESUME,
                                                           0U, 0U, 0U, 0U);
    int resume_ret = potr_internal_packet_build_flow_control(&packet, &session, payload, POTR_FLOW_CONTROL_STATE_RESUME,
                                                             0xFFFFFFFFU, 0U, 0U, 0U);

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, undefined_zero_ret);  // [確認_異常系] - 状態 0 を拒否すること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, undefined_three_ret); // [確認_異常系] - 状態 3 を拒否すること。

    // [確認_異常系] - 状態 4 (問い合わせは専用の関数で構築する) を拒否すること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, query_ret);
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
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_flow_control(
                           &built, &session, payload, POTR_FLOW_CONTROL_STATE_RESUME, 0xFFFFFFFEU, 0U, 0U, 0U));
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

// 長さが 6 バイトでない抑制の要求、不正な状態、NULL のペイロードを破棄することの確認
TEST_F(packetTest, flow_control_payload_decode_rejects_malformed)
{
    // Arrange
    // [状態] - 6 種類の不正なパケットを用意する (ループ 6 回)。
    const uint8_t valid[7] = {(uint8_t)POTR_FLOW_CONTROL_STATE_SUPPRESS,  0U, 0U, 0U, 1U,
                              (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY, 0U};
    const uint8_t state_zero[6] = {0U, 0U, 0U, 0U, 1U, (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY};
    const uint8_t state_three[6] = {3U, 0U, 0U, 0U, 1U, (uint8_t)POTR_FLOW_CONTROL_REASON_CAPACITY};
    potr_packet cases[6];
    int actual_rets[6] = {};
    potr_flow_control_state state = {};
    uint32_t send_limit = 0U;
    uint8_t reasons = 0U;

    for (size_t i = 0; i < 6; i++)
    {
        memset(&cases[i], 0, sizeof(cases[i]));
        cases[i].payload = valid;
        cases[i].payload_size = 6U;
    }

    cases[0].payload_size = 1U;     // 状態だけ
    cases[1].payload_size = 7U;     // 長すぎる
    cases[2].payload = state_zero;  // 状態が 0
    cases[3].payload = state_three; // 状態が 3
    cases[4].payload = nullptr;     // ペイロードが NULL
    cases[5].payload_size = 5U;     // 版 5 の形式 (理由の 1 バイトがない)

    // Pre-Assert
    // Act
    // [手順] - 6 種類のパケットで状態、送出上限、理由を取り出し、戻り値を記録する。
    for (size_t i = 0; i < 6; i++)
    {
        actual_rets[i] = flow_control_payload_decode(&cases[i], &state, &send_limit, &reasons);
    }

    // Assert
    for (size_t i = 0; i < 6; i++)
    {
        // [確認_異常系 回数=6] - 戻り値が POTR_ERR_PROTOCOL であること。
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
    // [状態] - 状態 2 通り、送出上限の欄 2 通り、理由 256 通りの、1024 通りの組み合わせを用意する。
    const std::vector<uint32_t> expected = {
        0x1001U, 0x1002U, 0x1003U, 0x1009U, 0x100AU, 0x100BU,          // 抑制の要求、送出上限の欄が 0
        0x1011U, 0x1012U, 0x1013U, 0x1019U, 0x101AU, 0x101BU, 0x1082U, // 同上 (処理待ちの印あり、送出上限なしの印あり)
        0x1101U, 0x1102U, 0x1103U, 0x1109U, 0x110AU, 0x110BU,          // 抑制の要求、送出上限の欄が 1
        0x1111U, 0x1112U, 0x1113U, 0x1119U, 0x111AU, 0x111BU,          // 同上 (処理待ちの印あり)
        0x2000U, 0x2008U, 0x2010U, 0x2018U, 0x2080U,                   // 解除、送出上限の欄が 0
        0x2100U, 0x2108U, 0x2110U, 0x2118U,                            // 解除、送出上限の欄が 1
    };

    // Pre-Assert
    // Act
    // [手順] - 組み合わせごとに、組み立てと取り出しを行い、成功した組み合わせを記録する (ループ 1024 回)。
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
                                                            static_cast<uint8_t>(reasons), 0U, 0U) == POTR_OK)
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

    // Assert
    EXPECT_EQ(expected, accepted_build); // [確認_正常系] - 組み立てに成功するのが、意味を持つ 34 通りだけであること。

    // [確認_正常系] - 取り出しに成功するのが同じ 34 通りだけで、取り出した値が元の値と一致すること。
    EXPECT_EQ(expected, accepted_decode);
}

namespace
{

/** フロー制御パケットの形式の検査に使う、通信種別の区分です。 */
enum FormType
{
    kFormTcp = 1,         /**< TCP。 */
    kFormOneToOneUdp = 2, /**< 再送を行う 1 対 1 の UDP。 */
    kFormSharedUdp = 4    /**< multicast と broadcast。 */
};

/** フロー制御パケット 1 個の内容と、受理する通信種別の区分です。 */
struct FlowControlForm
{
    const char *name;
    std::vector<uint8_t> payload;
    uint32_t seq_num;
    uint32_t ack_num;
    int64_t accepted; /**< 受理する区分 (FormType) の和。 */
};

void PrintTo(const FlowControlForm &, std::ostream *);
void PrintTo(const FlowControlForm &p, std::ostream *os)
{
    *os << p.name;
}

/** 受信者を count 個載せた問い合わせの、count_field を台数の欄に入れたペイロードを作る。 */
std::vector<uint8_t> queryPayload(uint8_t count_field, size_t count)
{
    std::vector<uint8_t> payload(POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_SIZE * count, 0U);
    payload[0] = static_cast<uint8_t>(POTR_FLOW_CONTROL_STATE_QUERY);
    payload[1] = count_field;

    return payload;
}

const int kFormAny = kFormTcp | kFormOneToOneUdp | kFormSharedUdp;
const int kFormUdp = kFormOneToOneUdp | kFormSharedUdp;

const FlowControlForm kFlowControlForms[] = {
    {"suppress", {1U, 0U, 0U, 0U, 1U, 0x01U}, 0U, 0U, kFormAny},
    {"suppress_with_received_next", {1U, 0U, 0U, 0U, 1U, 0x01U}, 9U, 0U, kFormUdp},
    {"suppress_with_received_first", {1U, 0U, 0U, 0U, 1U, 0x01U}, 0U, 9U, kFormUdp},
    {"suppress_with_first_after_next", {1U, 0U, 0U, 0U, 1U, 0x01U}, 3U, 0xFFFFFFFFU, kFormUdp},
    {"suppress_skipped", {1U, 0U, 0U, 0U, 1U, 0x09U}, 9U, 5U, kFormUdp},
    {"suppress_pending", {1U, 0U, 0U, 0U, 1U, 0x11U}, 9U, 5U, kFormUdp},
    {"suppress_pending_without_reason", {1U, 0U, 0U, 0U, 1U, 0x10U}, 9U, 5U, 0},
    {"suppress_without_reason", {1U, 0U, 0U, 0U, 1U, 0U}, 0U, 0U, 0},
    {"suppress_short", {1U, 0U, 0U, 0U, 1U}, 0U, 0U, 0},
    {"suppress_trace_only", {1U, 0U, 0U, 0U, 0U, 0x82U}, 0U, 0U, kFormAny},
    {"suppress_trace_only_with_received_next", {1U, 0U, 0U, 0U, 0U, 0x82U}, 1U, 0U, 0},
    {"suppress_trace_only_with_received_first", {1U, 0U, 0U, 0U, 0U, 0x82U}, 0U, 1U, 0},
    {"suppress_trace_only_skipped", {1U, 0U, 0U, 0U, 0U, 0x8AU}, 0U, 0U, 0},
    {"suppress_trace_only_pending", {1U, 0U, 0U, 0U, 0U, 0x92U}, 0U, 0U, 0},
    {"resume", {2U, 0U, 0U, 0U, 1U, 0U}, 0U, 0U, kFormAny},
    {"resume_with_received", {2U, 0U, 0U, 0U, 1U, 0U}, 9U, 5U, kFormUdp},
    {"resume_skipped", {2U, 0U, 0U, 0U, 1U, 0x08U}, 9U, 5U, kFormUdp},
    {"resume_pending", {2U, 0U, 0U, 0U, 1U, 0x10U}, 9U, 5U, kFormUdp},
    {"resume_skipped_pending", {2U, 0U, 0U, 0U, 1U, 0x18U}, 9U, 5U, kFormUdp},
    {"resume_undefined_mark", {2U, 0U, 0U, 0U, 1U, 0x20U}, 9U, 5U, 0},
    {"former_list_of_receivers", queryPayload(1U, 1U), 0U, 0U, 0}, /* 状態は下で 3 に書き換える */
    {"query_with_window_two", {4U}, 0U, 2U, kFormOneToOneUdp},
    {"query_with_window_maximum", {4U}, 77U, POTR_MAX_WINDOW_SIZE, kFormOneToOneUdp},
    {"query_with_window_one", {4U}, 0U, 1U, 0},
    {"query_with_window_zero", {4U}, 0U, 0U, 0},
    {"query_with_window_over_maximum", {4U}, 0U, POTR_MAX_WINDOW_SIZE + 1U, 0},
    {"query_with_one_receiver", queryPayload(1U, 1U), 77U, 256U, kFormSharedUdp},
    {"query_with_maximum_receivers", queryPayload(64U, 64U), 0U, 256U, kFormSharedUdp},
    {"query_with_too_many_receivers", queryPayload(65U, 65U), 0U, 256U, 0},
    {"query_with_zero_receivers", queryPayload(0U, 0U), 0U, 256U, 0},
    {"query_with_count_over_length", queryPayload(2U, 1U), 0U, 256U, 0},
    {"query_with_count_under_length", queryPayload(1U, 2U), 0U, 256U, 0},
    {"query_with_receivers_and_invalid_window", queryPayload(1U, 1U), 0U, 0U, 0},
    {"unlimited", {5U, 0U, 0U, 0U, 0U}, 0U, 0U, kFormTcp},
    {"unlimited_with_seq_num", {5U, 0U, 0U, 0U, 0U}, 1U, 0U, 0},
    {"undefined_state", {6U, 0U, 0U, 0U, 1U, 0U}, 0U, 0U, 0},
    {"empty", {}, 0U, 0U, 0}};

} // namespace

class packetFlowControlFormTest : public TestWithParam<FlowControlForm>
{
};

INSTANTIATE_TEST_SUITE_P(Forms, packetFlowControlFormTest, ValuesIn(kFlowControlForms),
                         [](const TestParamInfo<FlowControlForm> &p) { return std::string(p.param.name); });

// フロー制御パケットの形式の検査が、通信種別ごとに、使う状態、番号の欄、印、受信者の数と長さの組み合わせだけを受理することの確認
// potr-req: id=POTR-TRACE-FUNC-053; uuid=14f3f632-2d03-4a88-be1e-d2765e089c92
TEST_P(packetFlowControlFormTest, accepts_only_forms_of_the_type)
{
    // Arrange
    std::vector<uint8_t> payload = GetParam().payload;
    const std::pair<potr_type, int> types[] = {{POTR_TYPE_TCP, kFormTcp},
                                               {POTR_TYPE_TCP_BIDIR, kFormTcp},
                                               {POTR_TYPE_UNICAST, kFormOneToOneUdp},
                                               {POTR_TYPE_UNICAST_BIDIR, kFormOneToOneUdp},
                                               {POTR_TYPE_UNICAST_BIDIR_N1, kFormOneToOneUdp},
                                               {POTR_TYPE_MULTICAST, kFormSharedUdp},
                                               {POTR_TYPE_BROADCAST, kFormSharedUdp}};
    std::vector<int> expected;
    std::vector<int> actual;

    if (std::string(GetParam().name) == "former_list_of_receivers")
    {
        payload[0] = 3U; // [状態] - なくなった状態 3 では、版 7 の形のペイロードを用意する。
    }

    // Pre-Assert

    // Act
    // [手順] - 7 つの通信種別で、パケットの形式を検査する。
    for (const auto &type : types)
    {
        potr_packet packet = {};
        packet.payload = payload.empty() ? nullptr : payload.data();
        packet.payload_size = static_cast<uint16_t>(payload.size());
        packet.seq_num = GetParam().seq_num;
        packet.ack_num = GetParam().ack_num;
        actual.push_back(flow_control_is_well_formed(type.first, &packet));
        expected.push_back((GetParam().accepted & type.second) != 0 ? 1 : 0);
    }

    // Assert
    EXPECT_EQ(expected, actual); // [確認_正常系 回数=PARAM] - 通信種別ごとの結果が、期待する値と一致すること。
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
    // [手順] - 40 バイトと 88 バイトでそれぞれ解析する。
    int short_ret = potr_internal_packet_parse(&parsed, wire, 40U);
    int version_ret = potr_internal_packet_parse(&parsed, wire, sizeof(wire));

    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, short_ret);   // [確認_異常系] - 40 バイトのパケットを拒否すること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, version_ret); // [確認_異常系] - 版 1 のパケットを拒否すること。
}

// NBO の送出情報を wire の各フィールドへ設定して復号できることの確認
TEST_F(packetTest, transmission_fields_round_trip)
{
    // Arrange
    // [状態] - 時刻状態と各数値欄をネットワーク バイト オーダーで設定する。
    potr_packet decoded = {};
    uint8_t wire[POTR_PACKET_HEADER_WIRE_SIZE];
    build_wire_packet(wire, POTR_PROTOCOL_VERSION);
    write_u32_be(wire, 32U, POTR_TIME_STATE_TX_UTC_VALID | POTR_TIME_STATE_ELAPSED_VALID);
    write_i64_be(wire, 48U, INT64_C(0x123456789ABCDEF0));
    write_i64_be(wire, 56U, INT64_C(-123456789012));
    write_i64_be(wire, 64U, 123456789);
    write_i64_be(wire, 72U, INT64_C(0x123456789));
    write_i64_be(wire, 80U, 987654321);

    // Pre-Assert
    // Act
    // [手順] - 固定長ヘッダーを解析する。
    int actual_ret = potr_internal_packet_parse(&decoded, wire, sizeof(wire));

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
    uint8_t reject_payload[POTR_REJECT_PAYLOAD_SIZE];
    const uint8_t bitmap[POTR_NACK_BITMAP_SIZE] = {0x01U};
    int results[5];
    memset(packets, 0xFF, sizeof(packets)); // [状態] - 各出力領域を非ゼロにする。

    // Pre-Assert
    // Act
    // [手順] - NACK、PING、REJECT、FIN、FIN_ACK を構築する。
    results[0] = potr_internal_packet_build_nack(&packets[0], &session, 1U, nack_payload, 0U, 0U, bitmap);
    results[1] = potr_internal_packet_build_ping(&packets[1], &session, 1U, 256U, nullptr, 0U);
    results[2] = potr_internal_packet_build_reject(&packets[2], &session, 1U, reject_payload, &session);
    results[3] = potr_internal_packet_build_fin(&packets[3], &session, 7U);
    results[4] = potr_internal_packet_build_fin_ack(&packets[4], &session, 1U);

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

    EXPECT_EQ(256U, ntohl(packets[1].ack_num)); // [確認_正常系] - PING の ack_num が、渡した window_size であること。
    EXPECT_EQ(7U, ntohl(packets[3].seq_num));   // [確認_正常系] - FIN の seq_num が、渡した次に受け取る番号であること。
    EXPECT_EQ(0U, packets[3].ack_num);          // [確認_正常系] - FIN の ack_num が 0 であること。
}

// 受信者を載せた問い合わせのパケットを構築し、自局の番号と window_size、受信者のセッション識別子を、往復で取り出せることの確認
TEST_F(packetTest, build_flow_control_query_round_trip)
{
    // Arrange
    potr_packet packet;
    potr_packet received;
    potr_internal_packet_session_hdr session = {};
    potr_internal_packet_session_hdr receivers[2] = {};
    potr_internal_packet_session_hdr decoded[2] = {};
    uint8_t payload[POTR_FLOW_CONTROL_QUERY_PAYLOAD_MAX];
    const uint8_t expected_first[POTR_IDENTITY_SIZE] = {0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U,
                                                        0x08U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
                                                        0x00U, 0x09U, 0xA1U, 0xA2U, 0xA3U, 0xA4U};
    session.service_id = 42;
    session.session_id = 7U;
    receivers[0].session_tv_sec = 0x0102030405060708LL;
    receivers[0].session_id = 0xA1A2A3A4U;
    receivers[0].session_tv_nsec = 9;
    receivers[1].session_tv_sec = 100;
    receivers[1].session_id = 0x55U;
    receivers[1].session_tv_nsec = 999999999; // [状態] - 2 個の受信者のセッション識別子を用意する。
    memset(&packet, 0xFF, sizeof(packet));    // [状態] - 出力領域を非ゼロにする。
    memset(payload, 0xEE, sizeof(payload));   // [状態] - ペイロードの格納先を非ゼロにする。

    // Pre-Assert

    // Act
    // [手順] - 次の番号 0xFFFFFFFF、window_size 256、2 個の受信者で、問い合わせを構築する。
    const int actual_ret =
        potr_internal_packet_build_flow_control_query(&packet, &session, payload, 0xFFFFFFFFU, 256U, receivers, 2U);
    memset(&received, 0, sizeof(received));
    received.payload = packet.payload;

    // [手順] - 開封後と同じく、ペイロード長をホスト バイト オーダーにする。
    received.payload_size = ntohs(packet.payload_size);
    const size_t count = flow_control_query_receiver_count(&received); // [手順] - 受信者の数を取り出す。

    for (size_t i = 0U; i < 2U; i++)
    {
        // [手順] - 2 個の受信者のセッション識別子を取り出す。
        session_identity_decode(payload + POTR_FLOW_CTRL_OFF_QUERY_RECEIVERS + POTR_IDENTITY_SIZE * i, &decoded[i]);
    }

    // Assert
    ASSERT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 戻り値が POTR_OK であること。

    // [確認_正常系] - flags が POTR_FLAG_FLOW_CONTROL であること。
    EXPECT_EQ(htons(POTR_FLAG_FLOW_CONTROL), packet.flags);
    EXPECT_EQ(htons(42U), packet.payload_size);    // [確認_正常系] - ペイロード長が 2 + 20 × 2 バイトであること。
    EXPECT_EQ(htonl(0xFFFFFFFFU), packet.seq_num); // [確認_正常系] - seq_num が、次に使う番号であること。
    EXPECT_EQ(htonl(256U), packet.ack_num);        // [確認_正常系] - ack_num が、window_size であること。
    EXPECT_EQ(htonl(7U), packet.session_id);       // [確認_正常系] - 送信者自身のセッション識別子であること。

    // [確認_正常系] - ペイロードの先頭が状態 4 であること。
    EXPECT_EQ((uint8_t)POTR_FLOW_CONTROL_STATE_QUERY, payload[0]);
    EXPECT_EQ(2U, payload[1]); // [確認_正常系] - 次の 1 バイトが、受信者の数 2 であること。

    // [確認_正常系] - 1 個目が、UTC 秒、UTC ナノ秒、session_id の順のネットワーク バイト オーダーであること。
    EXPECT_EQ(0, memcmp(expected_first, payload + 2, sizeof(expected_first)));
    EXPECT_EQ(2U, count); // [確認_正常系] - 取り出した受信者の数が 2 であること。

    for (size_t i = 0U; i < 2U; i++)
    {
        // [確認_正常系 回数=2] - 開始時刻の秒が一致すること。
        EXPECT_EQ(receivers[i].session_tv_sec, decoded[i].session_tv_sec);

        // [確認_正常系 回数=2] - 開始時刻のナノ秒が一致すること。
        EXPECT_EQ(receivers[i].session_tv_nsec, decoded[i].session_tv_nsec);
        EXPECT_EQ(receivers[i].session_id, decoded[i].session_id); // [確認_正常系 回数=2] - 識別子が一致すること。
    }
}

// 問い合わせの構築が、受信者の数、window_size の範囲、NULL の引数を検査することの確認
TEST_F(packetTest, build_flow_control_query_checks_arguments)
{
    // Arrange
    potr_packet packet = {};
    potr_internal_packet_session_hdr session = {};
    std::vector<potr_internal_packet_session_hdr> receivers(POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX + 1U);
    std::vector<uint8_t> payload(POTR_FLOW_CONTROL_QUERY_PAYLOAD_MAX + POTR_IDENTITY_SIZE);
    const auto build =
        [&](uint8_t *out, uint32_t window_size, const potr_internal_packet_session_hdr *list, size_t count)
    { return potr_internal_packet_build_flow_control_query(&packet, &session, out, 0U, window_size, list, count); };

    // Pre-Assert

    // Act
    // [手順] - 受信者の数 0 (配列なし)、64、65 と、受信者が 1 で配列が NULL の場合で構築する。
    const int zero_ret = build(payload.data(), 256U, nullptr, 0U);
    const uint16_t zero_size = ntohs(packet.payload_size);
    const int max_ret = build(payload.data(), 256U, receivers.data(), POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX);
    const uint16_t max_size = ntohs(packet.payload_size);
    const int over_ret = build(payload.data(), 256U, receivers.data(), POTR_FLOW_CONTROL_QUERY_RECEIVER_MAX + 1U);
    const int null_list_ret = build(payload.data(), 256U, nullptr, 1U);
    const int null_payload_ret = build(nullptr, 256U, nullptr, 0U); // [手順] - 格納先が NULL の場合で構築する。
    std::vector<int> window_rets;

    // [手順] - window_size が 0、1、2、最大、最大 + 1 の場合で構築する。
    for (uint32_t window_size :
         {0U, 1U, 2U, static_cast<uint32_t>(POTR_MAX_WINDOW_SIZE), static_cast<uint32_t>(POTR_MAX_WINDOW_SIZE) + 1U})
    {
        window_rets.push_back(build(payload.data(), window_size, nullptr, 0U));
    }

    // Assert
    EXPECT_EQ(POTR_OK, zero_ret); // [確認_正常系] - 受信者を載せない問い合わせを構築できること。
    EXPECT_EQ(1U, zero_size);     // [確認_正常系] - 受信者を載せない場合のペイロード長が 1 バイトであること。
    EXPECT_EQ(POTR_OK, max_ret);  // [確認_正常系] - 64 個の受信者を載せられること。
    EXPECT_EQ(1282U, max_size);   // [確認_正常系] - 64 個の場合のペイロード長が 2 + 20 × 64 バイトであること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, over_ret);         // [確認_異常系] - 65 個を拒否すること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_list_ret);    // [確認_異常系] - 配列が NULL の場合を拒否すること。
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, null_payload_ret); // [確認_異常系] - 格納先が NULL の場合を拒否すること。

    // [確認_異常系] - window_size が 2 から最大の範囲にある場合だけ構築できること。
    EXPECT_EQ((std::vector<int>{POTR_ERR_INVALID_ARGUMENT, POTR_ERR_INVALID_ARGUMENT, POTR_OK, POTR_OK,
                                POTR_ERR_INVALID_ARGUMENT}),
              window_rets);
}

// ack_num に送信側の window_size が載るのが、再送を行う UDP の PING と、送出上限を載せない DATA だけであることの確認
TEST_F(packetTest, window_size_is_carried_by_ping_and_plain_data)
{
    // Arrange
    std::vector<int> udp_results;
    std::vector<int> other_results;
    const uint16_t flags[] = {POTR_FLAG_PING, POTR_FLAG_DATA, POTR_FLAG_DATA | POTR_FLAG_SEND_LIMIT, POTR_FLAG_NACK,
                              POTR_FLAG_FIN};

    // Pre-Assert

    // Act
    // [手順] - PING、DATA、送出上限を載せた DATA、NACK、FIN を、再送を行う UDP の 5 種別と、TCP、RAW で調べる。
    for (uint16_t flag : flags)
    {
        potr_packet packet = {};
        packet.flags = flag;
        int udp_count = 0;
        int other_count = 0;

        for (potr_type type : {POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST, POTR_TYPE_UNICAST_BIDIR,
                               POTR_TYPE_UNICAST_BIDIR_N1})
        {
            udp_count += packet_carries_window_size(type, &packet);
        }

        for (potr_type type : {POTR_TYPE_TCP, POTR_TYPE_TCP_BIDIR, POTR_TYPE_UNICAST_RAW, POTR_TYPE_MULTICAST_RAW})
        {
            other_count += packet_carries_window_size(type, &packet);
        }

        udp_results.push_back(udp_count);
        other_results.push_back(other_count);
    }

    // Assert
    // [確認_正常系] - 5 種別のすべてで、PING と、送出上限を載せない DATA だけが当てはまること。
    EXPECT_EQ((std::vector<int>{5, 5, 0, 0, 0}), udp_results);

    // [確認_正常系] - TCP と RAW では、どれも当てはまらないこと。
    EXPECT_EQ((std::vector<int>{0, 0, 0, 0, 0}), other_results);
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
    // [手順] - 88 バイトで解析する。
    int version_ret = potr_internal_packet_parse(&parsed, wire, sizeof(wire));

    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, version_ret); // [確認_異常系] - 版 3 のパケットを拒否すること。
}

// 状態 5 (上限なし) のフロー制御パケットの構築と解析が往復で一致し、不正な形式を拒否することの確認
TEST_F(packetTest, flow_control_unlimited_build_and_decode)
{
    // Arrange
    // [状態] - 出力領域とペイロード格納先を非ゼロにする。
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

    // Pre-Assert
    // Act
    int build_ok = potr_internal_packet_build_flow_control(&built, &session, payload, POTR_FLOW_CONTROL_STATE_UNLIMITED,
                                                           0U, 0U, 0U, 0U);

    // [手順] - 状態「上限なし」、送出上限 0 で構築する。
    int build_nonzero = potr_internal_packet_build_flow_control(&built, &session, payload,
                                                                POTR_FLOW_CONTROL_STATE_UNLIMITED, 1U, 0U, 0U, 0U);

    // [手順] - 状態「上限なし」、送出上限 1 で構築する。
    int build_six = potr_internal_packet_build_flow_control(&built, &session, payload,
                                                            static_cast<potr_flow_control_state>(6), 0U, 0U, 0U, 0U);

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

    // [手順] - 未定義の状態 6 のパケットを解析する。
    six_pkt.payload = undefined_six_payload;
    six_pkt.payload_size = 6U;
    int decode_six = flow_control_payload_decode(&six_pkt, &bad_state, &bad_limit, &bad_reasons);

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
    EXPECT_EQ(POTR_ERR_PROTOCOL, decode_six);          // [確認_異常系] - 未定義の状態 6 を拒否すること。
}
