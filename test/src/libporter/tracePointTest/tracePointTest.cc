/**
 *******************************************************************************
 *  @file           tracePointTest.cc
 *  @brief          送受信の記録点が通信記録へ渡す内容の単体テストです。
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
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/trace/trace_point.h>
#include <porter/trace/trace_recorder.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace testing;

namespace
{
/** 記録点が recorder へ渡した記録 1 件の写しです。本文は、呼び出しの間だけ有効なため複製して保持します。 */
struct captured_record
{
    potr_internal_trace_record record;
    std::vector<uint8_t> body;
};

class TracePointTest : public Test
{
  protected:
    void SetUp() override
    {
        ctx = static_cast<potr_context *>(calloc(1U, sizeof(potr_context)));
        ASSERT_NE(nullptr, ctx);
        ctx->service.service_id = 1031;
        ctx->n_path = 2;
        ctx->trace_recorder = fake_recorder();
        potr_internal_tx_session_init(&session);

        shdr.service_id = 1031;
        shdr.session_tv_sec = 1700000000;
        shdr.session_id = 0x11223344U;
        shdr.member_id = 0U;
        shdr.session_tv_nsec = 123456789;

        for (size_t i = 0U; i < sizeof(key); i++)
        {
            key[i] = static_cast<uint8_t>(i + 1U);
        }

        capture = {};
        capture.recording = 1;
        capture.verbosity = POTR_TRACE_VERBOSITY_FULL;

        ON_CALL(mock_porter, potr_internal_trace_recorder_get_capture(_, _))
            .WillByDefault(
                [this](const potr_internal_trace_recorder *, potr_internal_trace_capture *capture_out)
                {
                    *capture_out = capture;
                    return capture.recording;
                });
        ON_CALL(mock_porter, potr_internal_trace_recorder_record(_, _))
            .WillByDefault(
                [this](potr_internal_trace_recorder *, const potr_internal_trace_record *record)
                {
                    captured_record entry;
                    entry.record = *record;

                    if (record->body != nullptr && record->body_size != 0U)
                    {
                        const uint8_t *body = static_cast<const uint8_t *>(record->body);
                        entry.body.assign(body, body + record->body_size);
                    }

                    entry.record.body = nullptr;
                    records.push_back(entry);
                });
    }

    void TearDown() override
    {
        free(ctx);
    }

    potr_internal_trace_recorder *fake_recorder()
    {
        return reinterpret_cast<potr_internal_trace_recorder *>(&recorder_storage);
    }

    /* DATA のパケットを組み立てて封緘し、通信時の表現を wire に得る。encrypt が true の場合は暗号化する。 */
    void seal_data(uint32_t seq, bool encrypt)
    {
        ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&plain, &shdr, seq, payload, sizeof(payload)));
        seal(encrypt);
    }

    /* 種別のフラグを書き換えたパケット (PING の形) を封緘する。HANDSHAKE と KEY の組み立てに使う。 */
    void seal_with_flags(uint16_t flags, bool encrypt)
    {
        ASSERT_EQ(POTR_OK,
                  potr_internal_packet_build_ping(&plain, &shdr, 0U, payload, static_cast<uint16_t>(sizeof(payload))));
        plain.flags = cplat_hton16(flags);
        seal(encrypt);
    }

    void seal(bool encrypt)
    {
        wire_size = sizeof(wire);
        ASSERT_EQ(POTR_OK, potr_internal_packet_seal(&session, &plain, encrypt ? key : nullptr, wire, &wire_size));
    }

    cplat_ipv4_endpoint endpoint_of(uint8_t last_octet, uint16_t port)
    {
        cplat_ipv4_endpoint endpoint = {};
        const uint8_t octets[4] = {192U, 0U, 2U, last_octet};
        memcpy(&endpoint.address, octets, sizeof(octets));
        endpoint.port = cplat_hton16(port);
        return endpoint;
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context *ctx = nullptr;
    int64_t recorder_storage = 0;
    potr_internal_tx_session session = {};
    potr_internal_packet_session_hdr shdr = {};
    potr_internal_trace_capture capture = {};
    uint32_t padding = 0U; /* 明示的アラインメントです。 */
    uint8_t key[POTR_CRYPTO_KEY_SIZE] = {};
    uint8_t payload[32] = {0x10U, 0x20U, 0x30U, 0x40U, 0x50U, 0x60U, 0x70U, 0x80U};
    potr_packet plain = {};
    uint8_t wire[POTR_PACKET_HEADER_SIZE + 256U] = {};
    size_t wire_size = 0U;
    std::vector<captured_record> records;
};

// 送信の記録に、方向、経路、種別、長さ、セッション識別情報、両通番、相手、結果が入ることを確認する。
// potr-req: id=POTR-TRACE-FUNC-026; uuid=7ebf92dc-07a9-42f9-8ce0-4be1b6c0854c
// potr-req: id=POTR-TRACE-FUNC-027; uuid=b933c26b-5a5a-4aae-8d8e-a63e417c14d3
TEST_F(TracePointTest, Send_RecordsIdentityPeerAndResult)
{
    // Arrange
    cplat_ipv4_endpoint endpoint = endpoint_of(10U, 49001U); // [状態] - 送出先を 192.0.2.10:49001 とする。
    seal_data(7U, false); // [状態] - 通番 7 の暗号化しない DATA を封緘する (送出通番 0)。
    seal_data(8U, false); // [状態] - 通番 8 の DATA を封緘する (送出通番 1)。

    // Pre-Assert

    // Act
    // [手順] - 経路 1 への送出の成功として、記録点を呼び出す。
    potr_internal_trace_point_send(ctx, 1, &plain, wire, wire_size, &endpoint, POTR_OK, 0);
    // [手順] - 同じパケットの送出の失敗 (POTR_ERR_IO) として、記録点を呼び出す。
    potr_internal_trace_point_send(ctx, 1, &plain, wire, wire_size, &endpoint, POTR_ERR_IO, 0);

    // Assert
    ASSERT_EQ(2U, records.size()); // [確認_正常系] - recorder へ 2 件渡されること。
    const potr_internal_trace_record &sent = records[0].record;
    // [確認_正常系] - 方向が送信であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_DIRECTION_SEND), sent.direction);
    EXPECT_EQ(1U, sent.path_index); // [確認_正常系] - 経路の番号が 1 であること。
    // [確認_正常系] - 結果が成功であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_RESULT_OK), sent.result);
    // [確認_正常系] - パケット種別、セッション、両通番、相手のすべてが有効であること。
    EXPECT_EQ(POTR_TRACE_RECORD_VALID_PACKET_FLAGS | POTR_TRACE_RECORD_VALID_SESSION | POTR_TRACE_RECORD_VALID_SEQ_NUM |
                  POTR_TRACE_RECORD_VALID_TX_COUNTER | POTR_TRACE_RECORD_VALID_PEER,
              sent.valid_fields);
    EXPECT_EQ(POTR_FLAG_DATA, sent.packet_flags); // [確認_正常系] - パケット種別が DATA であること。
    EXPECT_EQ(wire_size, sent.wire_size);         // [確認_正常系] - 長さがデータグラムの長さであること。
    EXPECT_EQ(0x11223344U, sent.session_id);      // [確認_正常系] - セッション識別子が一致すること。
    EXPECT_EQ(1700000000, sent.session_utc_sec);  // [確認_正常系] - セッション開始時刻の秒部が一致すること。
    EXPECT_EQ(123456789, sent.session_utc_nsec);  // [確認_正常系] - セッション開始時刻のナノ秒部が一致すること。
    EXPECT_EQ(8U, sent.seq_num);                  // [確認_正常系] - パケット通番が 8 であること。
    EXPECT_EQ(1U, sent.tx_counter);               // [確認_正常系] - 送出通番が 1 であること。
    EXPECT_EQ(192U, sent.peer_ipv4[0]);           // [確認_正常系] - 相手のアドレスの第 1 オクテットが 192 であること。
    EXPECT_EQ(10U, sent.peer_ipv4[3]);            // [確認_正常系] - 相手のアドレスの第 4 オクテットが 10 であること。
    EXPECT_EQ(49001U, sent.peer_port);            // [確認_正常系] - 相手のポートが 49001 であること。
    // [確認_正常系] - 本文の種別が DATA であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_BODY_KIND_DATA), sent.body_kind);
    // [確認_正常系] - 本文が通信時の表現のペイロードであること。
    EXPECT_EQ(std::vector<uint8_t>(wire + POTR_PACKET_HEADER_SIZE, wire + wire_size), records[0].body);
    // [確認_異常系] - 送出に失敗した記録の結果が、送信の失敗であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_RESULT_SEND_FAILED), records[1].record.result);
}

// 再送の印が、呼び出し元が再送と判定した DATA にだけ付くことを確認する。
// potr-req: id=POTR-TRACE-FUNC-030; uuid=004c7294-d560-4636-8bb4-a8385560ee53
TEST_F(TracePointTest, Send_MarksRetransmitOnlyForData)
{
    // Arrange
    cplat_ipv4_endpoint endpoint = endpoint_of(10U, 49001U);
    uint8_t data_wire[sizeof(wire)];
    size_t data_wire_size;
    potr_packet data_plain;
    seal_data(3U, false); // [状態] - 通番 3 の DATA を封緘する。
    memcpy(data_wire, wire, wire_size);
    data_wire_size = wire_size;
    data_plain = plain;
    // [状態] - 通番 3 を要求する NACK を組み立てる。
    // [状態確認] - potr_internal_packet_build_nack() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_nack(&plain, &shdr, 3U));
    seal(false); // [状態] - NACK を封緘する。

    // Pre-Assert

    // Act
    // [手順] - DATA を、再送の指定なしで記録する (複数の経路への初回の送出に当たる)。
    potr_internal_trace_point_send(ctx, 0, &data_plain, data_wire, data_wire_size, &endpoint, POTR_OK, 0);
    // [手順] - 同じ DATA を、再送の指定ありで記録する。
    potr_internal_trace_point_send(ctx, 1, &data_plain, data_wire, data_wire_size, &endpoint, POTR_OK, 1);
    // [手順] - NACK を、再送の指定ありで記録する。
    potr_internal_trace_point_send(ctx, 0, &plain, wire, wire_size, &endpoint, POTR_OK, 1);

    // Assert
    ASSERT_EQ(3U, records.size()); // [確認_正常系] - recorder へ 3 件渡されること。
    // [確認_正常系] - 再送の指定がない DATA に、再送の印が付かないこと。
    EXPECT_EQ(0U, records[0].record.record_flags & POTR_TRACE_RECORD_FLAG_RETRANSMIT);
    // [確認_正常系] - 再送の指定がある DATA に、再送の印が付くこと。
    EXPECT_EQ(POTR_TRACE_RECORD_FLAG_RETRANSMIT, records[1].record.record_flags & POTR_TRACE_RECORD_FLAG_RETRANSMIT);
    EXPECT_EQ(3U, records[1].record.seq_num); // [確認_正常系] - 再送の記録のパケット通番が、初回と同じ 3 であること。
    // [確認_正常系] - NACK には、再送の指定があっても再送の印が付かないこと。
    EXPECT_EQ(0U, records[2].record.record_flags & POTR_TRACE_RECORD_FLAG_RETRANSMIT);
    EXPECT_EQ(POTR_FLAG_NACK,
              records[2].record.packet_flags); // [確認_正常系] - 3 件目のパケット種別が NACK であること。
}

// 暗号化した DATA と PING の本文が、平文の指定がある場合だけ封緘の前の表現になることを確認する。
// potr-req: id=POTR-TRACE-FUNC-035; uuid=58c26219-c117-49d7-b7bb-12599798d773
// potr-req: id=POTR-TRACE-FUNC-033; uuid=2a4cb776-019e-4e26-b079-cbedb479715d
TEST_F(TracePointTest, Send_UsesPlaintextBodyOnlyWhenRequested)
{
    // Arrange
    cplat_ipv4_endpoint endpoint = endpoint_of(10U, 49001U);
    seal_data(1U, true); // [状態] - 通番 1 の DATA を、暗号化して封緘する。
    std::vector<uint8_t> cipher(wire + POTR_PACKET_HEADER_SIZE, wire + wire_size);
    std::vector<uint8_t> plain_body(payload, payload + sizeof(payload));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 通信時の表現のペイロードが、平文と異なること。
    ASSERT_NE(plain_body, std::vector<uint8_t>(cipher.begin(), cipher.begin() + sizeof(payload)));

    // Act
    capture.plaintext = 0; // [手順] - 平文の指定がない状態で、DATA の送出を記録する。
    potr_internal_trace_point_send(ctx, 0, &plain, wire, wire_size, &endpoint, POTR_OK, 0);
    capture.plaintext = 1; // [手順] - 平文の指定がある状態で、同じ DATA の送出を記録する。
    potr_internal_trace_point_send(ctx, 0, &plain, wire, wire_size, &endpoint, POTR_OK, 0);
    seal_with_flags(POTR_FLAG_PING, true); // [手順] - 暗号化した PING を封緘し、平文の指定がある状態で記録する。
    potr_internal_trace_point_send(ctx, 0, &plain, wire, wire_size, &endpoint, POTR_OK, 0);

    // Assert
    ASSERT_EQ(3U, records.size()); // [確認_正常系] - recorder へ 3 件渡されること。
    EXPECT_EQ(
        cipher,
        records[0].body); // [確認_正常系] - 平文の指定がない場合の本文が、通信時の表現 (暗号文と認証タグ) であること。
    // [確認_正常系] - 平文の指定がない場合に、平文の印が付かないこと。
    EXPECT_EQ(0U, records[0].record.record_flags & POTR_TRACE_RECORD_FLAG_BODY_PLAINTEXT);
    // [確認_正常系] - パケット種別に、暗号化のフラグが残ること。
    EXPECT_EQ(POTR_FLAG_DATA | POTR_FLAG_ENCRYPTED, records[0].record.packet_flags);
    EXPECT_EQ(plain_body, records[1].body); // [確認_正常系] - 平文の指定がある場合の本文が、封緘の前の表現であること。
    // [確認_正常系] - 平文の指定がある場合に、平文の印が付くこと。
    EXPECT_EQ(POTR_TRACE_RECORD_FLAG_BODY_PLAINTEXT,
              records[1].record.record_flags & POTR_TRACE_RECORD_FLAG_BODY_PLAINTEXT);
    // [確認_正常系] - PING の本文の種別が PING であること (保存の可否は recorder が種別ごとの許可で決める)。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_BODY_KIND_PING), records[2].record.body_kind);
    EXPECT_EQ(plain_body,
              records[2].body); // [確認_正常系] - 平文の指定がある場合の PING の本文が、封緘の前の表現であること。
}

// HANDSHAKE が平文の指定によらず通信時の表現で渡され、KEY が本文を残さない種別で渡されることを確認する。
// potr-req: id=POTR-TRACE-FUNC-036; uuid=adc208aa-e4c3-4699-bb4c-8f55f2a18045
// potr-req: id=POTR-TRACE-FUNC-034; uuid=930be6a3-a012-4282-95e9-fe2a3d38c96f
TEST_F(TracePointTest, Send_HandshakeUsesWireAndKeyKeepsNoBody)
{
    // Arrange
    cplat_ipv4_endpoint endpoint = endpoint_of(10U, 49001U);
    capture.plaintext = 1; // [状態] - 平文で記録する指定がある状態にする。

    // Pre-Assert

    // Act
    seal_with_flags(POTR_FLAG_HANDSHAKE, false); // [手順] - HANDSHAKE を封緘し、送出を記録する。
    std::vector<uint8_t> handshake_wire_body(wire + POTR_PACKET_HEADER_SIZE, wire + wire_size);
    potr_internal_trace_point_send(ctx, 0, &plain, wire, wire_size, &endpoint, POTR_OK, 0);
    seal_with_flags(POTR_FLAG_KEY, true); // [手順] - 暗号化した KEY を封緘し、送出を記録する。
    potr_internal_trace_point_send(ctx, 0, &plain, wire, wire_size, &endpoint, POTR_OK, 0);
    // [手順] - 種別が不明なパケット (フラグが 0) を封緘し、送出を記録する。
    seal_with_flags(0U, false);
    potr_internal_trace_point_send(ctx, 0, &plain, wire, wire_size, &endpoint, POTR_OK, 0);

    // Assert
    ASSERT_EQ(3U, records.size()); // [確認_正常系] - recorder へ 3 件渡されること。
    // [確認_正常系] - HANDSHAKE の本文の種別が HANDSHAKE であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_BODY_KIND_HANDSHAKE), records[0].record.body_kind);
    EXPECT_EQ(handshake_wire_body, records[0].body); // [確認_正常系] - HANDSHAKE の本文が通信時の表現であること。
    // [確認_正常系] - HANDSHAKE に、平文の印が付かないこと。
    EXPECT_EQ(0U, records[0].record.record_flags & POTR_TRACE_RECORD_FLAG_BODY_PLAINTEXT);
    // [確認_正常系] - KEY の本文の種別が、本文を残さない種別であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_BODY_KIND_NONE), records[1].record.body_kind);
    // [確認_正常系] - KEY に、平文の印が付かないこと (鍵の平文を渡さない)。
    EXPECT_EQ(0U, records[1].record.record_flags & POTR_TRACE_RECORD_FLAG_BODY_PLAINTEXT);
    // [確認_正常系] - 種別が不明なパケットの本文の種別が、本文を残さない種別であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_BODY_KIND_NONE), records[2].record.body_kind);
}

// 受信検証を通過した入力の記録に、識別情報と、開封の後の本文が入ることを確認する。
// potr-req: id=POTR-TRACE-FUNC-026; uuid=7ebf92dc-07a9-42f9-8ce0-4be1b6c0854c
// potr-req: id=POTR-TRACE-FUNC-035; uuid=58c26219-c117-49d7-b7bb-12599798d773
TEST_F(TracePointTest, Recv_AcceptedRecordCarriesIdentityAndOpenedBody)
{
    // Arrange
    cplat_ipv4_endpoint endpoint = endpoint_of(20U, 49002U); // [状態] - 送信元を 192.0.2.20:49002 とする。
    uint8_t opened[256];
    potr_packet parsed;
    seal_data(5U, true); // [状態] - 通番 5 の DATA を、暗号化して封緘する (受信した入力とする)。
    std::vector<uint8_t> cipher(wire + POTR_PACKET_HEADER_SIZE, wire + wire_size);
    // [状態] - 解析する。
    // [状態確認] - potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&parsed, wire, wire_size));
    // [状態] - 開封する。
    // [状態確認] - potr_internal_packet_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_open(&parsed, wire, key, opened, sizeof(opened)));

    // Pre-Assert

    // Act
    capture.plaintext = 0; // [手順] - 平文の指定がない状態で、受信検証の成功として記録する。
    potr_internal_trace_point_recv(ctx, 1, wire, wire_size, &parsed, &endpoint, POTR_TRACE_RESULT_OK);
    capture.plaintext = 1; // [手順] - 平文の指定がある状態で、受信検証の成功として記録する。
    potr_internal_trace_point_recv(ctx, 1, wire, wire_size, &parsed, &endpoint, POTR_TRACE_RESULT_OK);

    // Assert
    ASSERT_EQ(2U, records.size()); // [確認_正常系] - recorder へ 2 件渡されること。
    const potr_internal_trace_record &received = records[0].record;
    // [確認_正常系] - 方向が受信であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_DIRECTION_RECV), received.direction);
    EXPECT_EQ(1U, received.path_index); // [確認_正常系] - 経路の番号が 1 であること。
    // [確認_正常系] - 結果が受け入れであること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_RESULT_OK), received.result);
    // [確認_正常系] - パケット種別が、通信時の表現のフラグ (DATA と暗号化) であること。
    EXPECT_EQ(POTR_FLAG_DATA | POTR_FLAG_ENCRYPTED, received.packet_flags);
    EXPECT_EQ(5U, received.seq_num);             // [確認_正常系] - パケット通番が 5 であること。
    EXPECT_EQ(0U, received.tx_counter);          // [確認_正常系] - 送出通番が 0 であること。
    EXPECT_EQ(0x11223344U, received.session_id); // [確認_正常系] - セッション識別子が一致すること。
    EXPECT_EQ(20U, received.peer_ipv4[3]);       // [確認_正常系] - 相手のアドレスの第 4 オクテットが 20 であること。
    EXPECT_EQ(49002U, received.peer_port);       // [確認_正常系] - 相手のポートが 49002 であること。
    EXPECT_EQ(cipher, records[0].body); // [確認_正常系] - 平文の指定がない場合の本文が、通信時の表現であること。
    // [確認_正常系] - 平文の指定がある場合の本文が、開封の後の表現 (ペイロード エレメントの列) であること。
    EXPECT_EQ(std::vector<uint8_t>(payload, payload + sizeof(payload)), records[1].body);
    // [確認_正常系] - 平文の指定がある場合に、平文の印が付くこと。
    EXPECT_EQ(POTR_TRACE_RECORD_FLAG_BODY_PLAINTEXT,
              records[1].record.record_flags & POTR_TRACE_RECORD_FLAG_BODY_PLAINTEXT);
}

// 破棄した入力の記録に理由が入り、本文を渡さないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
// potr-req: id=POTR-TRACE-FUNC-034; uuid=930be6a3-a012-4282-95e9-fe2a3d38c96f
TEST_F(TracePointTest, Recv_DiscardedRecordKeepsReasonWithoutBody)
{
    // Arrange
    cplat_ipv4_endpoint endpoint = endpoint_of(20U, 49002U);
    potr_packet parsed;
    capture.plaintext = 1; // [状態] - 平文で記録する指定がある状態にする。
    seal_data(9U, true);   // [状態] - 通番 9 の DATA を、暗号化して封緘する (受信した入力とする)。
    // [状態] - 解析する (開封はしない)。
    // [状態確認] - potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&parsed, wire, wire_size));

    // Pre-Assert

    // Act
    // [手順] - 認証の失敗による破棄として記録する。
    potr_internal_trace_point_recv(ctx, 0, wire, wire_size, &parsed, &endpoint, POTR_TRACE_DISCARD_AUTHENTICATION);
    // [手順] - リプレイの検査による破棄として記録する。
    potr_internal_trace_point_recv(ctx, 0, wire, wire_size, &parsed, &endpoint, POTR_TRACE_DISCARD_REPLAY);

    // Assert
    ASSERT_EQ(2U, records.size()); // [確認_正常系] - recorder へ 2 件渡されること。
    // [確認_異常系] - 1 件目の結果が、認証の失敗による破棄であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_DISCARD_AUTHENTICATION), records[0].record.result);
    // [確認_異常系] - 2 件目の結果が、リプレイの検査による破棄であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_DISCARD_REPLAY), records[1].record.result);
    // [確認_異常系] - 破棄の理由が、受信した入力を破棄した理由の先頭の値以上であること。
    EXPECT_GE(records[0].record.result, static_cast<uint8_t>(POTR_TRACE_RESULT_RECV_DISCARD_BASE));
    // [確認_異常系] - 破棄した入力の本文の種別が、本文を残さない種別であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_BODY_KIND_NONE), records[0].record.body_kind);
    EXPECT_TRUE(records[0].body.empty()); // [確認_異常系] - 破棄した入力の本文を渡さないこと。
    // [確認_異常系] - 破棄した入力に、平文の印が付かないこと。
    EXPECT_EQ(0U, records[0].record.record_flags & POTR_TRACE_RECORD_FLAG_BODY_PLAINTEXT);
    EXPECT_EQ(9U, records[0].record.seq_num); // [確認_正常系] - 解析できた入力のパケット通番 (9) が残ること。
}

// 旧セッションの DATA は開封後も識別情報と破棄理由だけを残すことの確認
TEST_F(TracePointTest, Recv_DiscardedSessionKeepsIdentityWithoutBody)
{
    // Arrange
    cplat_ipv4_endpoint endpoint = endpoint_of(20U, 49002U);
    uint8_t opened[256];
    potr_packet parsed = {};
    capture.plaintext = 1;
    seal_data(9U, true); // [状態] - 本文を平文で記録する設定で、暗号化した DATA を用意する。
    // [状態確認] - potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&parsed, wire, wire_size));
    // [状態確認] - potr_internal_packet_open() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_open(&parsed, wire, key, opened, sizeof(opened)));

    // Pre-Assert

    // Act
    // [手順] - 開封した DATA を旧セッションとして破棄した結果を記録する。
    potr_internal_trace_point_recv(ctx, 0, wire, wire_size, &parsed, &endpoint, POTR_TRACE_DISCARD_SESSION);

    // Assert
    ASSERT_EQ(1U, records.size()); // [確認_異常系] - records.size() の戻り値が 1 であること。
    const auto &record = records[0].record;
    // [確認_異常系] - record.result が POTR_TRACE_DISCARD_SESSION であること。
    EXPECT_EQ(POTR_TRACE_DISCARD_SESSION, record.result);
    // [確認_異常系] - record.valid_fields & POTR_TRACE_RECORD_VALID_SESSION が 0 以外であること。
    EXPECT_NE(0U, record.valid_fields & POTR_TRACE_RECORD_VALID_SESSION);
    EXPECT_EQ(1700000000, record.session_utc_sec); // [確認_異常系] - record.session_utc_sec が 1700000000 であること。
    EXPECT_EQ(123456789, record.session_utc_nsec); // [確認_異常系] - record.session_utc_nsec が 123456789 であること。
    EXPECT_EQ(0x11223344U, record.session_id);     // [確認_異常系] - record.session_id が 0x11223344U であること。
    EXPECT_EQ(POTR_TRACE_BODY_KIND_NONE,
              record.body_kind);          // [確認_異常系] - record.body_kind が POTR_TRACE_BODY_KIND_NONE であること。
    EXPECT_TRUE(records[0].body.empty()); // [確認_異常系] - records[0].body.empty() の戻り値が true であること。
}

// GROUP のパケットの送信と受信の記録に、送信者のメンバー ID と、送出通番の上位が残ることを確認する。
// potr-req: id=POTR-TRACE-FUNC-027; uuid=b933c26b-5a5a-4aae-8d8e-a63e417c14d3
TEST_F(TracePointTest, SendAndRecv_RecordSenderMemberId)
{
    // Arrange
    cplat_ipv4_endpoint endpoint = endpoint_of(30U, 49003U); // [状態] - 相手を 192.0.2.30:49003 とする。
    potr_packet parsed = {};
    shdr.member_id = 7U;
    seal_data(11U, false); // [状態] - 送信者のメンバー ID が 7 の DATA を封緘する。
    const uint32_t counter_high = cplat_hton32(5U);
    memcpy(wire + POTR_PKT_OFF_TX_COUNTER_HIGH, &counter_high, sizeof(counter_high));
    // [状態] - ヘッダーの送出通番の上位を 5 にする。
    // [状態確認] - potr_internal_packet_parse() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&parsed, wire, wire_size));

    // Pre-Assert

    // Act
    // [手順] - 送出の成功として、送信の記録点を呼び出す。
    potr_internal_trace_point_send(ctx, 0, &plain, wire, wire_size, &endpoint, POTR_OK, 0);
    // [手順] - 接続できる相手の数の上限による破棄として、受信の記録点を呼び出す。
    potr_internal_trace_point_recv(ctx, 0, wire, wire_size, &parsed, &endpoint, POTR_TRACE_DISCARD_PEER_LIMIT);

    // Assert
    ASSERT_EQ(2U, records.size()); // [確認_正常系] - records.size() の戻り値が 2 であること。
    for (const captured_record &captured : records)
    {
        // [確認_正常系 回数=2] - captured.record.valid_fields の POTR_TRACE_RECORD_VALID_MEMBER のビットが立っていること。
        EXPECT_NE(0U, captured.record.valid_fields & POTR_TRACE_RECORD_VALID_MEMBER);
        // [確認_正常系 回数=2] - captured.record.member_id が 7 であること。
        EXPECT_EQ(7U, captured.record.member_id);
        // [確認_正常系 回数=2] - captured.record.tx_counter_high が 5 であること。
        EXPECT_EQ(5U, captured.record.tx_counter_high);
    }
    // [確認_正常系] - records[1].record.result が POTR_TRACE_DISCARD_PEER_LIMIT であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_DISCARD_PEER_LIMIT), records[1].record.result);
}

// 解析できなかった入力では、読み取れない項目を有効にしないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-029; uuid=add6045f-b424-42af-81fd-64e4a723f549
TEST_F(TracePointTest, Recv_UnparsedInputHasNoIdentity)
{
    // Arrange
    cplat_ipv4_endpoint endpoint = endpoint_of(20U, 49002U);
    uint8_t garbage[10];
    memset(garbage, 0xFF, sizeof(garbage)); // [状態] - ヘッダーの長さに満たない 10 バイトの入力を用意する。

    // Pre-Assert

    // Act
    // [手順] - 解析済みのパケットに nullptr を指定し、解析できない入力の破棄として記録する。
    potr_internal_trace_point_recv(ctx, 0, garbage, sizeof(garbage), nullptr, &endpoint, POTR_TRACE_DISCARD_MALFORMED);

    // Assert
    ASSERT_EQ(1U, records.size()); // [確認_正常系] - recorder へ 1 件渡されること。
    // [確認_異常系] - 結果が、解析できない入力の破棄であること。
    EXPECT_EQ(static_cast<uint8_t>(POTR_TRACE_DISCARD_MALFORMED), records[0].record.result);
    // [確認_異常系] - 有効な項目が相手だけで、パケット種別、セッション、両通番を有効にしないこと。
    EXPECT_EQ(POTR_TRACE_RECORD_VALID_PEER, records[0].record.valid_fields);
    EXPECT_EQ(0U, records[0].record.packet_flags); // [確認_異常系] - パケット種別の値が 0 であること。
    EXPECT_EQ(0U, records[0].record.session_id);   // [確認_異常系] - セッション識別子の値が 0 であること。
    EXPECT_EQ(0U, records[0].record.seq_num);      // [確認_異常系] - パケット通番の値が 0 であること。
    EXPECT_EQ(0U, records[0].record.tx_counter);   // [確認_異常系] - 送出通番の値が 0 であること。
    EXPECT_EQ(10U, records[0].record.wire_size);   // [確認_正常系] - 長さが、受信した 10 バイトであること。
    EXPECT_TRUE(records[0].body.empty());          // [確認_異常系] - 本文を渡さないこと。
}

// 通信記録を利用しないサービスと、記録していない間は、recorder へ記録を渡さないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-002; uuid=6d349dd1-7b2e-4b7f-a1b7-bf3fae7c4883
TEST_F(TracePointTest, NotRecording_PassesNothingToRecorder)
{
    // Arrange
    cplat_ipv4_endpoint endpoint = endpoint_of(10U, 49001U);
    seal_data(1U, false); // [状態] - 通番 1 の DATA を封緘する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_trace_recorder_record() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_trace_recorder_record(_, _)).Times(0);
    // [Pre-Assert確認_正常系] - potr_internal_trace_recorder_get_capture() が 2 回呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_recorder_get_capture(_, _)).Times(2);

    // Act
    capture.recording = 0; // [手順] - recorder が記録を受け付けていない状態で、送信と受信の記録点を呼び出す。
    potr_internal_trace_point_send(ctx, 0, &plain, wire, wire_size, &endpoint, POTR_OK, 0);
    potr_internal_trace_point_recv(ctx, 0, wire, wire_size, nullptr, &endpoint, POTR_TRACE_DISCARD_MALFORMED);
    ctx->trace_recorder =
        nullptr; // [手順] - recorder がない (専用ファイルのパスがない) 状態で、送信と受信の記録点を呼び出す。
    potr_internal_trace_point_send(ctx, 0, &plain, wire, wire_size, &endpoint, POTR_OK, 0);
    potr_internal_trace_point_recv(ctx, 0, wire, wire_size, nullptr, &endpoint, POTR_TRACE_DISCARD_MALFORMED);

    // Assert
    EXPECT_TRUE(records.empty()); // [確認_正常系] - records.empty() の戻り値が true であること。
}

// 形式が不正なフロー制御パケットを破棄したときに記録する結果が、通信種別と役割から決まることを確認する。
TEST_F(TracePointTest, MalformedFlowControl_ResultDependsOnTypeAndRole)
{
    // Arrange
    struct Case
    {
        potr_type type;
        potr_role role;
        int expected;
    };
    const Case cases[] = {
        {POTR_TYPE_UNICAST, POTR_ROLE_SENDER, POTR_TRACE_DISCARD_REPLAY},
        {POTR_TYPE_MULTICAST, POTR_ROLE_SENDER, POTR_TRACE_DISCARD_REPLAY},
        {POTR_TYPE_BROADCAST, POTR_ROLE_SENDER, POTR_TRACE_DISCARD_REPLAY},
        {POTR_TYPE_MULTICAST, POTR_ROLE_RECEIVER, POTR_TRACE_RESULT_OK},
        {POTR_TYPE_UNICAST_BIDIR, POTR_ROLE_SENDER, POTR_TRACE_RESULT_OK},
        {POTR_TYPE_UNICAST_BIDIR_N1, POTR_ROLE_RECEIVER, POTR_TRACE_RESULT_OK},
        {POTR_TYPE_TCP, POTR_ROLE_SENDER, POTR_TRACE_RESULT_OK},
    };
    const size_t case_count = sizeof(cases) / sizeof(cases[0]);
    int actual[sizeof(cases) / sizeof(cases[0])] = {};
    // [状態] - 片方向 UDP の 3 種の送信者と、ほかの種別と役割の 4 通りを用意する。

    // Pre-Assert

    // Act
    for (size_t i = 0U; i < case_count; i++)
    {
        ctx->service.type = cases[i].type;
        ctx->role = cases[i].role;
        actual[i] = potr_internal_trace_malformed_flow_control_result(ctx);
    }
    // [手順] - 7 通りの種別と役割で、記録する結果を取得する (ループ 7 回)。

    // Assert
    for (size_t i = 0U; i < case_count; i++)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(cases[i].expected, actual[i]); // [確認_正常系] - 条件ごとの期待値と一致すること。(確認 7 回)
    }
}

// TCP の記録点が、接続の相手として保持したエンドポイントを使うことを確認する。
// potr-req: id=POTR-TRACE-FUNC-026; uuid=7ebf92dc-07a9-42f9-8ce0-4be1b6c0854c
TEST_F(TracePointTest, TcpPeer_UsesEndpointStoredForPath)
{
    // Arrange
    cplat_ipv4_endpoint endpoint = endpoint_of(30U, 49003U);
    seal_data(1U, false); // [状態] - 通番 1 の DATA を封緘する。

    // Pre-Assert

    // Act
    // [手順] - 接続の相手を保持する前に、エンドポイントに nullptr を指定して経路 1 の送出を記録する。
    potr_internal_trace_point_send(ctx, 1, &plain, wire, wire_size, nullptr, POTR_OK, 0);
    // [手順] - 経路 1 の接続の相手として 192.0.2.30:49003 を保持する。
    potr_internal_trace_point_set_tcp_peer(ctx, 1, &endpoint);
    // [手順] - エンドポイントに nullptr を指定して、経路 1 の送出を記録する。
    potr_internal_trace_point_send(ctx, 1, &plain, wire, wire_size, nullptr, POTR_OK, 0);

    // Assert
    ASSERT_EQ(2U, records.size()); // [確認_正常系] - recorder へ 2 件渡されること。
    // [確認_正常系] - 接続の相手を保持する前の記録では、相手を有効にしないこと。
    EXPECT_EQ(0U, records[0].record.valid_fields & POTR_TRACE_RECORD_VALID_PEER);
    // [確認_正常系] - 接続の相手を保持した後の記録では、相手が有効であること。
    EXPECT_EQ(POTR_TRACE_RECORD_VALID_PEER, records[1].record.valid_fields & POTR_TRACE_RECORD_VALID_PEER);
    EXPECT_EQ(192U,
              records[1].record.peer_ipv4[0]); // [確認_正常系] - 相手のアドレスの第 1 オクテットが 192 であること。
    EXPECT_EQ(30U, records[1].record.peer_ipv4[3]); // [確認_正常系] - 相手のアドレスの第 4 オクテットが 30 であること。
    EXPECT_EQ(49003U, records[1].record.peer_port); // [確認_正常系] - 相手のポートが 49003 であること。
}
} // namespace
