#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    // C++17 の std::byte と Windows SDK の byte が衝突するため、std::byte を定義しない。
    // see: https://github.com/microsoft/STL/blob/main/stl/inc/yvals_core.h
    #define _HAS_STD_BYTE 0
    #include <winsock2.h>
#elif defined(PLATFORM_LINUX)
    #include <errno.h>
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <cplat/clock/timespan.h>
#include <cplat/clock/monotonic_time.h>
#include <mock_porter.h>
#include <porter/porter_result.h>
#include <cstring>
#include <vector>

using namespace testing;

static cplat_timespan test_timespan(int64_t seconds, int64_t nanoseconds)
{
    return cplat_timespan{seconds, nanoseconds};
}

TEST(threadConnectPrepareTest, session_unknown)
{
    NiceMock<Mock_cplat> mock_cplat;
    potr_context ctx = {};
    ctx.tcp_accepted_session_known = 0;
    ctx.tcp_accepted_session_ts.tv_sec = 10;
    ctx.tcp_accepted_session_ts.tv_nsec = 1;
    ctx.tcp_accepted_session_id = 5;
    potr_packet pkt = {};
    pkt.session_tv_sec = 1;
    pkt.session_tv_nsec = 0;
    pkt.session_id = 0;

    // [確認_正常系] - 受け入れ済みのセッションがない状態の thread_connect_session_compare() の戻り値が TCP_SESSION_NEW であること。
    EXPECT_EQ(TCP_SESSION_NEW, thread_connect_session_compare(&ctx, &pkt));

    // [確認_正常系] - ctx.tcp_accepted_session_id が 5 であること。(判定が受け入れ済みのセッションを変更しないことの確認)
    EXPECT_EQ(5u, ctx.tcp_accepted_session_id);
}

TEST(threadConnectPrepareTest, session_new_and_old_and_same)
{
    NiceMock<Mock_cplat> mock_cplat;
    potr_context ctx = {};
    ctx.tcp_accepted_session_known = 1;
    ctx.tcp_accepted_session_ts.tv_sec = 10;
    ctx.tcp_accepted_session_ts.tv_nsec = 1;
    ctx.tcp_accepted_session_id = 5;

    potr_packet pkt = {};
    pkt.session_tv_sec = 11;

    // [確認_正常系] - 受け入れ済みのセッション (秒 10、ナノ秒 1、ID 5) に対して、秒が 11 のパケットを指定した thread_connect_session_compare() の戻り値が TCP_SESSION_NEW であること。
    EXPECT_EQ(TCP_SESSION_NEW, thread_connect_session_compare(&ctx, &pkt));

    pkt.session_tv_sec = 9;

    // [確認_正常系] - 受け入れ済みのセッション (秒 10、ナノ秒 1、ID 5) に対して、秒が 9 のパケットを指定した thread_connect_session_compare() の戻り値が TCP_SESSION_OLD であること。
    EXPECT_EQ(TCP_SESSION_OLD, thread_connect_session_compare(&ctx, &pkt));

    pkt.session_tv_sec = 10;
    pkt.session_tv_nsec = 2;

    // [確認_正常系] - 受け入れ済みのセッション (秒 10、ナノ秒 1、ID 5) に対して、秒が 10 でナノ秒が 2 のパケットを指定した thread_connect_session_compare() の戻り値が TCP_SESSION_NEW であること。
    EXPECT_EQ(TCP_SESSION_NEW, thread_connect_session_compare(&ctx, &pkt));

    pkt.session_tv_nsec = 0;

    // [確認_正常系] - 受け入れ済みのセッション (秒 10、ナノ秒 1、ID 5) に対して、秒が 10 でナノ秒が 0 のパケットを指定した thread_connect_session_compare() の戻り値が TCP_SESSION_OLD であること。
    EXPECT_EQ(TCP_SESSION_OLD, thread_connect_session_compare(&ctx, &pkt));

    pkt.session_tv_nsec = 1;
    pkt.session_id = 6;

    // [確認_正常系] - 受け入れ済みのセッション (秒 10、ナノ秒 1、ID 5) に対して、秒が 10、ナノ秒が 1、ID が 6 のパケットを指定した thread_connect_session_compare() の戻り値が TCP_SESSION_NEW であること。
    EXPECT_EQ(TCP_SESSION_NEW, thread_connect_session_compare(&ctx, &pkt));

    pkt.session_id = 4;

    // [確認_正常系] - 受け入れ済みのセッション (秒 10、ナノ秒 1、ID 5) に対して、秒が 10、ナノ秒が 1、ID が 4 のパケットを指定した thread_connect_session_compare() の戻り値が TCP_SESSION_OLD であること。
    EXPECT_EQ(TCP_SESSION_OLD, thread_connect_session_compare(&ctx, &pkt));

    pkt.session_id = 5;

    // [確認_正常系] - 受け入れ済みのセッション (秒 10、ナノ秒 1、ID 5) に対して、秒が 10、ナノ秒が 1、ID が 5 のパケットを指定した thread_connect_session_compare() の戻り値が TCP_SESSION_SAME であること。
    EXPECT_EQ(TCP_SESSION_SAME, thread_connect_session_compare(&ctx, &pkt));
}

// 先読みで単一の絶対期限がヘッダーとペイロードを通じて延長されないことの確認
TEST(threadConnectPrepareTest, first_packet_single_deadline_across_header_and_payload)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int watch_tok = 0;
    int cancel_tok = 0;
    cplat_socket_watch *watch = reinterpret_cast<cplat_socket_watch *>(&watch_tok);
    cplat_socket_wait_cancel *cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_tok);
    uint8_t buf[POTR_PACKET_HEADER_SIZE + 4] = {};
    size_t len = 999U;
    cplat_monotonic_time now = {1, 0};
    std::vector<int64_t> wait_timeouts_ns;

    // [状態] - cplat_monotonic_time_now() から、変数 now の値を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                *out = now;
                return CPLAT_OK;
            });

    // Pre-Assert
    {
        InSequence seq;

        // [Pre-Assert確認_正常系] - 1U と cancel を指定して cplat_socket_watch_wait_readable_multi() が 1 回呼び出されること。(版 prefix の受信前の待機)
        // [Pre-Assert手順] - cplat_socket_watch_wait_readable_multi() から、待機の期限を wait_timeouts_ns に記録し、now を 40 [ms] 進め、ready[0] に 1 を設定して CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, cancel, _, _, _))
            .WillOnce(
                [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan timeout,
                    unsigned char *ready, cplat_error *)
                {
                    int64_t nanoseconds = 0;
                    EXPECT_EQ(CPLAT_OK, cplat_timespan_to_nanoseconds(&timeout, &nanoseconds));
                    wait_timeouts_ns.push_back(nanoseconds);
                    now.tv_nsec += 40000000;
                    ready[0] = 1U;
                    return CPLAT_OK;
                });

        // [Pre-Assert確認_正常系] - ソケット 7 を指定して cplat_socket_recv() が 1 回呼び出されること。(版 prefix の受信)
        // [Pre-Assert手順] - cplat_socket_recv() から、プロトコル バージョンと payload_size 4 を設定した版 prefix を出力し、CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_recv(static_cast<cplat_socket>(7), _, _, _, _))
            .WillOnce(
                [](cplat_socket, void *out, size_t, size_t *recv_len, cplat_error *)
                {
                    std::memset(out, 0, POTR_PACKET_VERSION_PREFIX_SIZE);
                    uint32_t wire = delegate_real_cplat_hton32(POTR_PROTOCOL_VERSION);
                    std::memcpy(static_cast<uint8_t *>(out) + POTR_PKT_OFF_PROTOCOL_VERSION, &wire, sizeof(wire));
                    uint16_t payload_size = delegate_real_cplat_hton16(4U);
                    std::memcpy(static_cast<uint8_t *>(out) + POTR_PKT_OFF_PAYLOAD_SIZE, &payload_size,
                                sizeof(payload_size));
                    *recv_len = POTR_PACKET_VERSION_PREFIX_SIZE;
                    return CPLAT_OK;
                });

        // [Pre-Assert確認_正常系] - 1U と cancel を指定して cplat_socket_watch_wait_readable_multi() が 1 回呼び出されること。(残りのヘッダーの受信前の待機)
        // [Pre-Assert手順] - cplat_socket_watch_wait_readable_multi() から、待機の期限を wait_timeouts_ns に記録し、now を 30 [ms] 進め、ready[0] に 1 を設定して CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, cancel, _, _, _))
            .WillOnce(
                [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan timeout,
                    unsigned char *ready, cplat_error *)
                {
                    int64_t nanoseconds = 0;
                    EXPECT_EQ(CPLAT_OK, cplat_timespan_to_nanoseconds(&timeout, &nanoseconds));
                    wait_timeouts_ns.push_back(nanoseconds);
                    now.tv_nsec += 30000000;
                    ready[0] = 1U;
                    return CPLAT_OK;
                });

        // [Pre-Assert確認_正常系] - ソケット 7 を指定して cplat_socket_recv() が 1 回呼び出されること。(残りのヘッダーの受信)
        // [Pre-Assert手順] - cplat_socket_recv() から、残りのヘッダーを 0 で埋めて出力し、CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_recv(static_cast<cplat_socket>(7), _, _, _, _))
            .WillOnce(
                [](cplat_socket, void *out, size_t, size_t *recv_len, cplat_error *)
                {
                    std::memset(out, 0, POTR_PACKET_HEADER_SIZE - POTR_PACKET_VERSION_PREFIX_SIZE);
                    *recv_len = POTR_PACKET_HEADER_SIZE - POTR_PACKET_VERSION_PREFIX_SIZE;
                    return CPLAT_OK;
                });

        // [Pre-Assert確認_正常系] - 1U と cancel を指定して cplat_socket_watch_wait_readable_multi() が 1 回呼び出されること。(ペイロードの受信前の待機)
        // [Pre-Assert手順] - cplat_socket_watch_wait_readable_multi() から、待機の期限を wait_timeouts_ns に記録し、ready[0] に 1 を設定して CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, cancel, _, _, _))
            .WillOnce(
                [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan timeout,
                    unsigned char *ready, cplat_error *)
                {
                    int64_t nanoseconds = 0;
                    EXPECT_EQ(CPLAT_OK, cplat_timespan_to_nanoseconds(&timeout, &nanoseconds));
                    wait_timeouts_ns.push_back(nanoseconds);
                    ready[0] = 1U;
                    return CPLAT_OK;
                });

        // [Pre-Assert確認_正常系] - ソケット 7 を指定して cplat_socket_recv() が 1 回呼び出されること。(ペイロードの受信)
        // [Pre-Assert手順] - cplat_socket_recv() から、ペイロード 4 バイトを 0x5A で埋めて出力し、CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_recv(static_cast<cplat_socket>(7), _, _, _, _))
            .WillOnce(
                [](cplat_socket, void *out, size_t, size_t *recv_len, cplat_error *)
                {
                    std::memset(out, 0x5A, 4U);
                    *recv_len = 4U;
                    return CPLAT_OK;
                });
    }

    // Act
    int actual_ret = thread_connect_read_first_packet(static_cast<cplat_socket>(7), watch, cancel, buf, sizeof(buf),
                                                      &len, test_timespan(0, 100000000));

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                                   // [確認_正常系] - 先読みに成功すること。
    EXPECT_EQ(static_cast<size_t>(POTR_PACKET_HEADER_SIZE + 4), len); // [確認_正常系] - 受信長が一致すること。

    // [確認_正常系] - 版 prefix と残りのヘッダー後も期限が延長されないこと。
    EXPECT_EQ((std::vector<int64_t>{100000000, 60000000, 30000000}), wait_timeouts_ns);
}

// 先読みの期限超過、解除、EOF、版の不一致の確認
TEST(threadConnectPrepareTest, first_packet_timeout_cancel_eof_version_mismatch)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int watch_tok = 0;
    int cancel_tok = 0;
    cplat_socket_watch *watch = reinterpret_cast<cplat_socket_watch *>(&watch_tok);
    cplat_socket_wait_cancel *cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_tok);
    uint8_t buf[POTR_PACKET_HEADER_SIZE + 4] = {};
    size_t len = 999U;

    // [状態] - cplat_monotonic_time_now() から、1 秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(DoAll(SetArgPointee<0>(cplat_monotonic_time{1, 0}), Return(CPLAT_OK)));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 1U と cancel を指定して cplat_socket_watch_wait_readable_multi() が 4 回呼び出されること。
    // [Pre-Assert手順] - cplat_socket_watch_wait_readable_multi() から 1 回目は CPLAT_ERR_TIMEOUT、2 回目は CPLAT_ERR_CANCELED を返し、3 回目と 4 回目は ready[0] に 1 を設定して CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, cancel, _, _, _))
        .WillOnce(Return(CPLAT_ERR_TIMEOUT))
        .WillOnce(Return(CPLAT_ERR_CANCELED))
        .WillOnce(
            [](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
               cplat_error *)
            {
                ready[0] = 1U;
                return CPLAT_OK;
            })
        .WillOnce(
            [](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
               cplat_error *)
            {
                ready[0] = 1U;
                return CPLAT_OK;
            });

    // [Pre-Assert確認_異常系] - cplat_socket_recv() が 2 回呼び出されること。
    // [Pre-Assert手順] - cplat_socket_recv() から 1 回目は CPLAT_ERR_EOF を返し、2 回目は版 prefix 分の 0 を出力して CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_recv(_, _, _, _, _))
        .WillOnce(Return(CPLAT_ERR_EOF))
        .WillOnce(
            [](cplat_socket, void *out, size_t, size_t *recv_len, cplat_error *)
            {
                std::memset(out, 0, POTR_PACKET_VERSION_PREFIX_SIZE);
                *recv_len = POTR_PACKET_VERSION_PREFIX_SIZE;
                return CPLAT_OK;
            });

    // Act & Assert
    // [確認_異常系] - 待機が期限超過になる状態の thread_connect_read_first_packet() の戻り値が POTR_ERR_TIMEOUT であること。
    EXPECT_EQ(POTR_ERR_TIMEOUT, thread_connect_read_first_packet(static_cast<cplat_socket>(7), watch, cancel, buf,
                                                                 sizeof(buf), &len, test_timespan(0, 100000000)));

    // [確認_異常系] - 待機が解除される状態の thread_connect_read_first_packet() の戻り値が POTR_ERR_CANCELED であること。
    EXPECT_EQ(POTR_ERR_CANCELED, thread_connect_read_first_packet(static_cast<cplat_socket>(7), watch, cancel, buf,
                                                                  sizeof(buf), &len, test_timespan(0, 100000000)));

    // [確認_異常系] - 受信が EOF になる状態の thread_connect_read_first_packet() の戻り値が POTR_ERR_EOF であること。
    EXPECT_EQ(POTR_ERR_EOF, thread_connect_read_first_packet(static_cast<cplat_socket>(7), watch, cancel, buf,
                                                             sizeof(buf), &len, test_timespan(0, 100000000)));

    // [確認_異常系] - 版が異なる状態の thread_connect_read_first_packet() の戻り値が POTR_ERR_PROTOCOL であること。
    EXPECT_EQ(POTR_ERR_PROTOCOL, thread_connect_read_first_packet(static_cast<cplat_socket>(7), watch, cancel, buf,
                                                                  sizeof(buf), &len, test_timespan(0, 100000000)));

    // [確認_異常系] - len が、読み取れた長さの POTR_PACKET_VERSION_PREFIX_SIZE であること。
    EXPECT_EQ(static_cast<size_t>(POTR_PACKET_VERSION_PREFIX_SIZE), len);
}

// 最初のパケットのペイロードがバッファーを超える場合、読み取った長さとしてヘッダーの長さを返すことの確認
TEST(threadConnectPrepareTest, first_packet_reports_header_length_when_payload_exceeds_buffer)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int watch_tok = 0;
    int cancel_tok = 0;
    cplat_socket_watch *watch = reinterpret_cast<cplat_socket_watch *>(&watch_tok);
    cplat_socket_wait_cancel *cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_tok);
    uint8_t buf[POTR_PACKET_HEADER_SIZE + 4] = {};
    size_t len = 999U;

    // [状態] - cplat_monotonic_time_now() から、1 秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(DoAll(SetArgPointee<0>(cplat_monotonic_time{1, 0}), Return(CPLAT_OK)));

    // [状態] - cplat_socket_watch_wait_readable_multi() から、ready[0] に 1 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, cancel, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<4>(static_cast<unsigned char>(1U)), Return(CPLAT_OK)));

    // [状態] - cplat_socket_recv() から、版が一致し、ペイロード長が 5 のヘッダーを、要求された長さだけ順に出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_recv(_, _, _, _, _))
        .WillByDefault(
            [&buf](cplat_socket, void *out, size_t want, size_t *recv_len, cplat_error *)
            {
                uint8_t header[POTR_PACKET_HEADER_SIZE] = {};
                const size_t offset = static_cast<size_t>(static_cast<uint8_t *>(out) - buf);
                const uint32_t version_nbo = cplat_hton32(POTR_PROTOCOL_VERSION);
                header[POTR_PACKET_PAYLOAD_SIZE_OFFSET + 1U] = 5U;
                std::memcpy(header + POTR_PKT_OFF_PROTOCOL_VERSION, &version_nbo, sizeof(version_nbo));
                std::memcpy(out, header + offset, want);
                *recv_len = want;
                return CPLAT_OK;
            });

    // Pre-Assert

    // Act
    // [手順] - ペイロードを 4 バイトまで受け取れるバッファーへ、最初のパケットを読み取る。
    int actual_ret = thread_connect_read_first_packet(static_cast<cplat_socket>(7), watch, cancel, buf, sizeof(buf),
                                                      &len, test_timespan(0, 100000000));

    // Assert
    EXPECT_EQ(POTR_ERR_PROTOCOL, actual_ret); // [確認_異常系] - 戻り値が POTR_ERR_PROTOCOL であること。

    // [確認_異常系] - len が POTR_PACKET_HEADER_SIZE であること。(ヘッダーを読み終えて、ペイロード長で拒否したことの確認)
    EXPECT_EQ(static_cast<size_t>(POTR_PACKET_HEADER_SIZE), len);
}

// OS 既定の接続期限が無期限として cplat_socket_watch_connect() へ渡されることの確認
TEST(threadConnectPrepareTest, connect_os_default_timeout_uses_wait_forever)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.connect_timeout.control = POTR_TIME_CONTROL_OS_DEFAULT;
    int watch_tok = 0;
    int cancel_tok = 0;
    cplat_socket_watch *expected_watch = reinterpret_cast<cplat_socket_watch *>(&watch_tok);
    cplat_socket_wait_cancel *cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_tok);
    cplat_socket_watch *watch_out = nullptr;

    // [状態] - cplat_socket_open() から、出力引数にソケット 7 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_open(CPLAT_SOCKET_TCP, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(static_cast<cplat_socket>(7)), Return(CPLAT_OK)));

    // [状態] - cplat_socket_set_nodelay() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_nodelay(_, 1, _)).WillByDefault(Return(CPLAT_OK));

    // Pre-Assert
    {
        InSequence seq;

        // [Pre-Assert確認_正常系] - ソケット 7 を指定して cplat_socket_watch_attach() が 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_watch_attach() から、出力引数に expected_watch を設定して CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_attach(static_cast<cplat_socket>(7), _, _))
            .WillOnce(DoAll(SetArgPointee<1>(expected_watch), Return(CPLAT_OK)));

        // [Pre-Assert確認_正常系] - expected_watch、cancel、tv_sec が 0 で tv_nsec が -1 の期限を指定して cplat_socket_watch_connect() が 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_watch_connect() から CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat,
                    cplat_socket_watch_connect(
                        expected_watch, _, cancel,
                        Truly([](cplat_timespan timeout) { return timeout.tv_sec == 0 && timeout.tv_nsec == -1; }), _))
            .WillOnce(Return(CPLAT_OK));
    }

    // [Pre-Assert確認_正常系] - cplat_socket_watch_detach() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_watch_detach(_)).Times(0);

    // [Pre-Assert確認_正常系] - cplat_socket_close() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_close(_)).Times(0);

    // Act
    cplat_socket fd = thread_connect_with_timeout(&ctx, 0, cancel, &watch_out);

    // Assert
    EXPECT_EQ(static_cast<cplat_socket>(7), fd); // [確認_正常系] - 接続済みソケットを返すこと。
    EXPECT_EQ(expected_watch, watch_out);        // [確認_正常系] - 登録済み watch を返すこと。
}

// watch_connect の期限超過・解除・拒否で watch_detach -> socket_close の順に回収することの確認
TEST(threadConnectPrepareTest, connect_timeout_cancel_refused_detach_then_close)
{
    // Arrange
    const int results[3] = {CPLAT_ERR_TIMEOUT, CPLAT_ERR_CANCELED, CPLAT_ERR_UNKNOWN};

    for (int i = 0; i < 3; i++)
    {
        NiceMock<Mock_cplat> mock_cplat;
        NiceMock<Mock_porter> mock_porter;
        potr_context ctx = {};
        ctx.service.connect_timeout.control = POTR_TIME_CONTROL_VALUE;
        ctx.service.connect_timeout.value = test_timespan(0, 250000000);
        int watch_tok = 0;
        int cancel_tok = 0;
        cplat_socket_watch *expected_watch = reinterpret_cast<cplat_socket_watch *>(&watch_tok);
        cplat_socket_wait_cancel *cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_tok);
        cplat_socket_watch *watch_out = expected_watch;

        // [状態] - cplat_socket_open() から、出力引数にソケット 7 を設定して CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_open(CPLAT_SOCKET_TCP, _, _))
            .WillByDefault(DoAll(SetArgPointee<1>(static_cast<cplat_socket>(7)), Return(CPLAT_OK)));

        // [状態] - cplat_socket_set_nodelay() から CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_set_nodelay(_, 1, _)).WillByDefault(Return(CPLAT_OK));

        // Pre-Assert
        {
            InSequence seq;

            // [Pre-Assert確認_異常系 回数=3] - ソケット 7 を指定して cplat_socket_watch_attach() が 1 回呼び出されること。
            // [Pre-Assert手順] - cplat_socket_watch_attach() から、出力引数に expected_watch を設定して CPLAT_OK を返す。
            EXPECT_CALL(mock_cplat, cplat_socket_watch_attach(static_cast<cplat_socket>(7), _, _))
                .WillOnce(DoAll(SetArgPointee<1>(expected_watch), Return(CPLAT_OK)));

            // [Pre-Assert確認_異常系 回数=3] - expected_watch、cancel、tv_sec が 0 で tv_nsec が 250000000 の期限を指定して cplat_socket_watch_connect() が 1 回呼び出されること。
            // [Pre-Assert手順] - cplat_socket_watch_connect() から、繰り返しごとに results[i] (CPLAT_ERR_TIMEOUT、CPLAT_ERR_CANCELED、CPLAT_ERR_UNKNOWN のいずれか) を返す。
            EXPECT_CALL(mock_cplat, cplat_socket_watch_connect(
                                        expected_watch, _, cancel,
                                        Truly([](cplat_timespan timeout)
                                              { return timeout.tv_sec == 0 && timeout.tv_nsec == 250000000; }),
                                        _))
                .WillOnce(Return(results[i]));

            // [Pre-Assert確認_異常系 回数=3] - expected_watch を指定して cplat_socket_watch_detach() が 1 回呼び出されること。
            // [Pre-Assert手順] - cplat_socket_watch_detach() から戻る。
            EXPECT_CALL(mock_cplat, cplat_socket_watch_detach(expected_watch)).WillOnce(Return());

            // [Pre-Assert確認_異常系 回数=3] - ソケット 7 を指定して cplat_socket_close() が 1 回呼び出されること。
            // [Pre-Assert手順] - cplat_socket_close() から戻る。
            EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(7))).WillOnce(Return());
        }

        // Act
        cplat_socket fd = thread_connect_with_timeout(&ctx, 0, cancel, &watch_out);

        // Assert
        // [確認_異常系 回数=3] - thread_connect_with_timeout() の戻り値が CPLAT_INVALID_SOCKET であること。
        EXPECT_EQ(CPLAT_INVALID_SOCKET, fd);
        EXPECT_EQ(nullptr, watch_out); // [確認_異常系 回数=3] - watch_out が nullptr であること。
    }
}

// TCP_NODELAY 失敗後も接続を継続することの確認
TEST(threadConnectPrepareTest, connect_nodelay_failure_continues)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.service.connect_timeout.control = POTR_TIME_CONTROL_OS_DEFAULT;
    ctx.service.service_id = 11;
    int watch_tok = 0;
    int cancel_tok = 0;
    cplat_socket_watch *expected_watch = reinterpret_cast<cplat_socket_watch *>(&watch_tok);
    cplat_socket_wait_cancel *cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_tok);
    cplat_socket_watch *watch_out = nullptr;

    // [状態] - cplat_socket_open() から、出力引数にソケット 7 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_open(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(static_cast<cplat_socket>(7)), Return(CPLAT_OK)));

    cplat_error nodelay_failure = {};
    nodelay_failure.result = CPLAT_ERR_UNKNOWN;
#if defined(PLATFORM_LINUX)
    nodelay_failure.domain = CPLAT_ERROR_DOMAIN_SOCKET_ERRNO;
    nodelay_failure.code = (unsigned long)ENOPROTOOPT;
#elif defined(PLATFORM_WINDOWS)
    nodelay_failure.domain = CPLAT_ERROR_DOMAIN_WINSOCK;
    nodelay_failure.code = (unsigned long)WSAENOPROTOOPT;
#endif

    // Pre-Assert
    {
        InSequence order;

        // [Pre-Assert確認_正常系] - ソケット 7 と 1 を指定して cplat_socket_set_nodelay() が 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_set_nodelay() から、出力引数に nodelay_failure を設定して CPLAT_ERR_UNKNOWN を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_set_nodelay(static_cast<cplat_socket>(7), 1, _))
            .WillOnce(DoAll(SetArgPointee<2>(nodelay_failure), Return(CPLAT_ERR_UNKNOWN)));

        // [Pre-Assert確認_正常系] - ソケット 7 を指定して cplat_socket_watch_attach() が 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_watch_attach() から、出力引数に expected_watch を設定して CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_attach(static_cast<cplat_socket>(7), _, _))
            .WillOnce(DoAll(SetArgPointee<1>(expected_watch), Return(CPLAT_OK)));

        // [Pre-Assert確認_正常系] - expected_watch、cancel、tv_sec が 0 で tv_nsec が -1 の期限を指定して cplat_socket_watch_connect() が 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_watch_connect() から CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat,
                    cplat_socket_watch_connect(
                        expected_watch, _, cancel,
                        Truly([](cplat_timespan timeout) { return timeout.tv_sec == 0 && timeout.tv_nsec == -1; }), _))
            .WillOnce(Return(CPLAT_OK));
    }

    // [Pre-Assert確認_正常系] - cplat_socket_close() が呼び出されないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_close(_)).Times(0);

    // Act
    cplat_socket actual_ret = thread_connect_with_timeout(&ctx, 0, cancel, &watch_out);

    // Assert
    // [確認_正常系] - thread_connect_with_timeout() の戻り値が 7 であること。(TCP_NODELAY の失敗後も接続を継続することの確認)
    EXPECT_EQ(static_cast<cplat_socket>(7), actual_ret);
    EXPECT_EQ(expected_watch, watch_out); // [確認_正常系] - watch_out が expected_watch と一致すること。
}

// src_port=0 では reuse_address を呼ばず、固定 src_port では呼ぶことの確認
TEST(threadConnectPrepareTest, connect_reuse_address_follows_src_port)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    int watch_tok = 0;
    int cancel_tok = 0;
    cplat_socket_watch *expected_watch = reinterpret_cast<cplat_socket_watch *>(&watch_tok);
    cplat_socket_wait_cancel *cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&cancel_tok);
    cplat_socket_watch *watch_out = nullptr;

    // [状態] - cplat_socket_open() から、出力引数にソケット 7 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_open(CPLAT_SOCKET_TCP, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(static_cast<cplat_socket>(7)), Return(CPLAT_OK)));

    // [状態] - cplat_socket_bind() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_bind(_, _, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - cplat_socket_set_nodelay() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_nodelay(_, 1, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - cplat_socket_watch_attach() から、出力引数に expected_watch を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_attach(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(expected_watch), Return(CPLAT_OK)));

    // [状態] - cplat_socket_watch_connect() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_connect(_, _, _, _, _)).WillByDefault(Return(CPLAT_OK));

    potr_context ctx_ephemeral = {};
    ctx_ephemeral.service.src_port = 0U;
    potr_context ctx_fixed = {};
    ctx_fixed.service.src_port = 40100U;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - ソケット 7 と 1 を指定して cplat_socket_set_reuse_address() が 1 回呼び出されること。(固定 src_port の接続でだけ呼び出すことの確認)
    // [Pre-Assert手順] - cplat_socket_set_reuse_address() から CPLAT_OK を返す。
    EXPECT_CALL(mock_cplat, cplat_socket_set_reuse_address(static_cast<cplat_socket>(7), 1, _))
        .Times(1)
        .WillOnce(Return(CPLAT_OK));

    // Act & Assert
    // [確認_正常系] - src_port が 0 のコンテキストを指定した thread_connect_with_timeout() の戻り値が 7 であること。
    EXPECT_EQ(static_cast<cplat_socket>(7), thread_connect_with_timeout(&ctx_ephemeral, 0, cancel, &watch_out));

    // [確認_正常系] - src_port が 40100 のコンテキストを指定した thread_connect_with_timeout() の戻り値が 7 であること。
    EXPECT_EQ(static_cast<cplat_socket>(7), thread_connect_with_timeout(&ctx_fixed, 0, cancel, &watch_out));
}

TEST(threadConnectPrepareTest, source_filter_cases)
{
    NiceMock<Mock_cplat> mock_cplat;
    potr_context ctx = {};
    ctx.src_addr_resolved[0] = 42;
    cplat_ipv4_endpoint peer = {};
    peer.address = 2;
    peer.port = delegate_real_cplat_hton16(200);

    // [確認_正常系] - 送信元アドレスを指定していないコンテキストと、アドレス 2、ポート 200 の peer を指定した thread_connect_peer_allowed() の戻り値が 1 であること。
    EXPECT_EQ(1, thread_connect_peer_allowed(&ctx, 0, &peer));

    ctx.service.src_addr[0][0] = 1;
    ctx.service.src_port = 123;
    peer.address = 42;
    peer.port = delegate_real_cplat_hton16(123);

    // [確認_正常系] - 送信元アドレス 42、ポート 123 に一致する peer を指定した thread_connect_peer_allowed() の戻り値が 1 であること。
    EXPECT_EQ(1, thread_connect_peer_allowed(&ctx, 0, &peer));

    peer.address = 9;

    // [確認_異常系] - 送信元アドレスと一致しないアドレス 9 の peer を指定した thread_connect_peer_allowed() の戻り値が 0 であること。
    EXPECT_EQ(0, thread_connect_peer_allowed(&ctx, 0, &peer));

    peer.address = 42;
    peer.port = delegate_real_cplat_hton16(200);

    // [確認_異常系] - 送信元ポートと一致しないポート 200 の peer を指定した thread_connect_peer_allowed() の戻り値が 0 であること。
    EXPECT_EQ(0, thread_connect_peer_allowed(&ctx, 0, &peer));
}
