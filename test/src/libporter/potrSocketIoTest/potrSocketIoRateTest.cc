#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter_test_owned_lock.h>
#include <porter/porter_result.h>

#include <cstdint>
#include <cstring>

using namespace testing;

/** 送信の速さを制限する、UDP と TCP の経路を 1 つずつ持つサービスを用意します。 */
class potrSocketIoRateTest : public Test
{
  protected:
    // [サブ手順 名前=potrSocketIoRateTest.SetUp]
    void SetUp() override
    {
        // [状態] - 登録済みの UDP のソケットと、接続中の TCP のソケットを、経路 0 に用意する。
        ctx_.n_path = 1;
        ctx_.sock[0] = static_cast<cplat_socket>(10);
        ctx_.udp_watch[0] = reinterpret_cast<cplat_socket_watch *>(&udp_token_);
        ctx_.tcp_conn_fd[0] = static_cast<cplat_socket>(20);
        ctx_.tcp_conn_watch[0] = reinterpret_cast<cplat_socket_watch *>(&tcp_token_);
        ctx_.tcp_conn_generation[0] = 1U;

        // [状態] - 残量を持つサービスとする。
        ctx_.send_limiter.mutex = reinterpret_cast<cplat_local_lock *>(&limiter_token_);

        for (size_t i = 0U; i < 3U; i++)
        {
            datagrams_[i].buf = payload_;
            datagrams_[i].size = 10U * (i + 1U);
            datagrams_[i].endpoint = &endpoint_;
        }
    }
    // [サブ手順終了]

    NiceMock<Mock_cplat> mock_cplat_;
    NiceMock<Mock_porter> mock_porter_;
    potr_context ctx_ = {};
    porter_test_owned_lock udp_lock_{&ctx_.udp_send_mutex[0]};
    porter_test_owned_lock tcp_lock_{&ctx_.tcp_lifecycle_mutex[0]};
    cplat_ipv4_endpoint endpoint_ = {};
    cplat_socket_datagram datagrams_[3] = {};
    int results_[3] = {};
    uint8_t payload_[64] = {};
    int udp_token_ = 0;
    int tcp_token_ = 0;
    int limiter_token_ = 0;
};

// UDP の 1 個の送信で、送れた場合だけ、送った長さを残量から差し引くことの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(potrSocketIoRateTest, single_datagram_is_counted_when_sent)
{
    // Arrange
    // [サブ手順参照 名前=potrSocketIoRateTest.SetUp]
    // [状態] - cplat_socket_watch_sendto() が、30 バイトは送り、40 バイトは CPLAT_ERR_UNKNOWN で失敗するように既定動作を設定する。
    ON_CALL(mock_cplat_, cplat_socket_watch_sendto(_, _, _, _, _, _))
        .WillByDefault(
            [](cplat_socket_watch *, const void *, size_t size, const cplat_ipv4_endpoint *, size_t *sent,
               cplat_error *)
            {
                *sent = (size == 30U) ? size : 0U;
                return (size == 30U) ? CPLAT_OK : CPLAT_ERR_UNKNOWN;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_limiter_consume() が、&ctx_.send_limiter と 30 を指定して 1 回だけ呼び出されること。
    EXPECT_CALL(mock_porter_, potr_internal_send_limiter_consume(&ctx_.send_limiter, 30U)).Times(1);

    // Act
    // [手順] - 30 バイトと 40 バイトのデータグラムを、potr_internal_udp_sendto() で 1 個ずつ送る。
    const int sent_ret = potr_internal_udp_sendto(&ctx_, 0, payload_, 30U, &endpoint_, nullptr);
    const int failed_ret = potr_internal_udp_sendto(&ctx_, 0, payload_, 40U, &endpoint_, nullptr);

    // Assert
    EXPECT_EQ(POTR_OK, sent_ret);   // [確認_正常系] - sent_ret が POTR_OK であること。
    EXPECT_NE(POTR_OK, failed_ret); // [確認_異常系] - failed_ret が POTR_OK でないこと。
}

// 一括の送信が一部だけを送った場合に、個別に送り直した分も含めて、送れたデータグラムの長さの合計だけを差し引くことの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(potrSocketIoRateTest, only_sent_datagrams_of_batch_are_counted)
{
    // Arrange
    // [サブ手順参照 名前=potrSocketIoRateTest.SetUp]
    // [状態] - cplat_socket_watch_sendto_multi() から、1 個だけを送れたことを返すように既定動作を設定する。
    ON_CALL(mock_cplat_, cplat_socket_watch_sendto_multi(_, _, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(1U), Return(CPLAT_OK)));

    // [状態] - cplat_socket_watch_sendto() が、20 バイトは失敗し、30 バイトは送るように既定動作を設定する。
    ON_CALL(mock_cplat_, cplat_socket_watch_sendto(_, _, _, _, _, _))
        .WillByDefault(
            [](cplat_socket_watch *, const void *, size_t size, const cplat_ipv4_endpoint *, size_t *sent,
               cplat_error *)
            {
                *sent = (size == 30U) ? size : 0U;
                return (size == 30U) ? CPLAT_OK : CPLAT_ERR_UNKNOWN;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_limiter_consume() が、送れた 10 と 30 の和の 40 を指定して 1 回だけ呼び出されること。
    EXPECT_CALL(mock_porter_, potr_internal_send_limiter_consume(&ctx_.send_limiter, 40U)).Times(1);

    // Act
    // [手順] - 10、20、30 バイトのデータグラムを、potr_internal_udp_sendto_multi() で送る。
    const int actual_ret = potr_internal_udp_sendto_multi(&ctx_, 0, datagrams_, 3U, results_);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);  // [確認_正常系] - actual_ret が POTR_OK であること。
    EXPECT_NE(POTR_OK, results_[1]); // [確認_異常系] - results_[1] が POTR_OK でないこと。
}

// TCP の書き込みが途中で失敗した場合に、書き込めた分だけを差し引くことの確認
// potr-req: id=POTR-TRANSPORT-FUNC-014; uuid=d14e945e-ae24-462d-bfa2-1656ef743425
TEST_F(potrSocketIoRateTest, written_part_of_tcp_is_counted)
{
    // Arrange
    // [サブ手順参照 名前=potrSocketIoRateTest.SetUp]
    size_t sent = 0U;

    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_socket_watch_send() が 3 回呼び出されること。
    // [Pre-Assert手順] - 1 回目は 20 バイト、2 回目は 15 バイトを書き込み、3 回目は CPLAT_ERR_UNKNOWN で失敗する。
    EXPECT_CALL(mock_cplat_, cplat_socket_watch_send(_, _, _, _, _))
        .WillOnce(DoAll(SetArgPointee<3>(20U), Return(CPLAT_OK)))
        .WillOnce(DoAll(SetArgPointee<3>(15U), Return(CPLAT_OK)))
        .WillOnce(Return(CPLAT_ERR_UNKNOWN));

    // [Pre-Assert確認_異常系] - potr_internal_send_limiter_consume() が、書き込めた 35 を指定して 1 回だけ呼び出されること。
    EXPECT_CALL(mock_porter_, potr_internal_send_limiter_consume(&ctx_.send_limiter, 35U)).Times(1);

    // Act
    // [手順] - 64 バイトを potr_internal_tcp_send_all_locked() で書き込む。
    const int actual_ret = potr_internal_tcp_send_all_locked(&ctx_, 0, payload_, sizeof(payload_), &sent, nullptr);

    // Assert
    EXPECT_NE(POTR_OK, actual_ret); // [確認_異常系] - actual_ret が POTR_OK でないこと。
    EXPECT_EQ(35U, sent);           // [確認_異常系] - sent が 35 であること。
}

// 残量を持たないサービスでは、送信のたびに残量の処理を呼び出さないことの確認
TEST_F(potrSocketIoRateTest, unlimited_service_does_not_count)
{
    // Arrange
    // [サブ手順参照 名前=potrSocketIoRateTest.SetUp]
    ctx_.send_limiter.mutex = nullptr; // [状態] - 残量を持たないサービスとする。

    // [状態] - cplat_socket_watch_sendto() から、全量を送れたことを返すように既定動作を設定する。
    ON_CALL(mock_cplat_, cplat_socket_watch_sendto(_, _, _, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<4>(30U), Return(CPLAT_OK)));

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_limiter_consume() が呼び出されないこと。
    EXPECT_CALL(mock_porter_, potr_internal_send_limiter_consume(_, _)).Times(0);

    // Act
    // [手順] - 30 バイトのデータグラムを potr_internal_udp_sendto() で送る。
    const int actual_ret = potr_internal_udp_sendto(&ctx_, 0, payload_, 30U, &endpoint_, nullptr);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - actual_ret が POTR_OK であること。
}

// 差し引くための時刻を取得できない場合に、送信の結果は変えず、サービスを異常終了とすることの確認
TEST_F(potrSocketIoRateTest, count_failure_ends_service)
{
    // Arrange
    // [サブ手順参照 名前=potrSocketIoRateTest.SetUp]
    // [状態] - cplat_socket_watch_sendto() から、全量を送れたことを返すように既定動作を設定する。
    ON_CALL(mock_cplat_, cplat_socket_watch_sendto(_, _, _, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<4>(30U), Return(CPLAT_OK)));

    // [状態] - potr_internal_send_limiter_consume() から POTR_ERR_IO を返すように既定動作を設定する。
    ON_CALL(mock_porter_, potr_internal_send_limiter_consume(_, _)).WillByDefault(Return(POTR_ERR_IO));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_send_queue_abort() が、&ctx_.send_queue と POTR_ERR_IO を指定して 1 回呼び出されること。
    EXPECT_CALL(mock_porter_, potr_internal_send_queue_abort(&ctx_.send_queue, POTR_ERR_IO)).Times(1);

    // Act
    // [手順] - 30 バイトのデータグラムを potr_internal_udp_sendto() で送る。
    const int actual_ret = potr_internal_udp_sendto(&ctx_, 0, payload_, 30U, &endpoint_, nullptr);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - actual_ret が POTR_OK であること。(パケットは送れたことの確認)

    // [確認_異常系] - ctx_.fatal_error が POTR_ERR_IO であること。
    EXPECT_EQ(POTR_ERR_IO, cplat_atomic_load_i32(&ctx_.fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE));
}
