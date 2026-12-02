#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
    #include <winsock2.h>
    #include <mock_winsock.h>
#elif defined(PLATFORM_LINUX)
    #include <errno.h>
    #include <mock_poll.h>
    #include <mock_unistd.h>
    #include <sys/mock_socket.h>
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <cplat/clock/timespan.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>
#include <porter/porter_result.h>
#include <porter/potr_context.h>
#include <porter/thread/potr_connect_thread.h>
#include <porter_test_helper.h>
#include <atomic>
#include <chrono>
#include <cstring>
#include <future>
#include <thread>

using namespace testing;

// OS の起床通知 (Windows: WSASetEvent / Linux: eventfd write) が失敗しても、
// 無期限の受け付け待機が 50 ms の内部確認により 1 秒以内に回収され、detach -> close -> cancel dispose の順で終わることの確認
TEST(porterCancelFailureTest, indefinite_accept_wait_recovers_within_1s_when_os_signal_fails)
{
    // Arrange
    NiceMock<Mock_porter> mock_porter;
#if defined(PLATFORM_WINDOWS)
    NiceMock<Mock_winsock> mock_winsock;
#elif defined(PLATFORM_LINUX)
    NiceMock<Mock_unistd> mock_unistd;
    NiceMock<Mock_poll> mock_poll;
#endif

    cplat_error detail = {};
    cplat_socket listen_fd = CPLAT_INVALID_SOCKET;
    ASSERT_EQ(CPLAT_OK,
              cplat_socket_open(CPLAT_SOCKET_TCP, &listen_fd,
                                &detail)); // [状態確認] - cplat_socket_open() の戻り値が CPLAT_OK であること。
    cplat_ipv4_endpoint bind_ep = {};
    bind_ep.address = cplat_hton32(0x7F000001U);
    bind_ep.port = 0U;
    ASSERT_EQ(CPLAT_OK,
              cplat_socket_bind(listen_fd, &bind_ep,
                                &detail)); // [状態確認] - cplat_socket_bind() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK,
              cplat_socket_listen(listen_fd, 4,
                                  &detail)); // [状態確認] - cplat_socket_listen() の戻り値が CPLAT_OK であること。

    cplat_socket_watch *listen_watch = nullptr;
    ASSERT_EQ(CPLAT_OK, cplat_socket_watch_attach(
                            listen_fd, &listen_watch,
                            &detail)); // [状態確認] - cplat_socket_watch_attach() の戻り値が CPLAT_OK であること。
    cplat_socket_wait_cancel *connect_cancel = nullptr;
    ASSERT_EQ(CPLAT_OK,
              cplat_socket_wait_cancel_create(
                  &connect_cancel,
                  &detail)); // [状態確認] - cplat_socket_wait_cancel_create() の戻り値が CPLAT_OK であること。

    potr_context ctx = {};
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_TCP;
    ctx.service.service_id = 9001;
    ctx.n_path = 1;
    ctx.global.max_payload = 64U;
    ctx.tcp_listen_sock[0] = listen_fd;
    ctx.tcp_listen_watch[0] = listen_watch;
    ctx.tcp_connect_cancel[0] = connect_cancel;
    ASSERT_EQ(CPLAT_OK,
              cplat_local_lock_create(
                  &ctx.tcp_state_mutex)); // [状態確認] - cplat_local_lock_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_condvar_create(
                            &ctx.tcp_state_cv)); // [状態確認] - cplat_condvar_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(
        CPLAT_OK,
        cplat_local_lock_create(
            &ctx.tcp_lifecycle_mutex[0])); // [状態確認] - cplat_local_lock_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK,
              cplat_local_lock_create(
                  &ctx.tcp_send_mutex[0])); // [状態確認] - cplat_local_lock_create() の戻り値が CPLAT_OK であること。

    std::promise<void> wait_entered;
    std::atomic<bool> wait_signaled(false);

#if defined(PLATFORM_WINDOWS)
    ON_CALL(mock_winsock, WSAWaitForMultipleEvents(_, _, _, _, _, _, _, _))
        .WillByDefault(
            [&](const char *file, int line, const char *func, DWORD cEvents, const WSAEVENT *lphEvents, BOOL fWaitAll,
                DWORD dwTimeout, BOOL fAlertable)
            {
                if (!wait_signaled.exchange(true))
                {
                    wait_entered.set_value();
                }
                return delegate_real_WSAWaitForMultipleEvents(file, line, func, cEvents, lphEvents, fWaitAll, dwTimeout,
                                                              fAlertable);
            });
    // [状態] - WSAWaitForMultipleEvents() から、初回の呼び出しで待機の開始を通知して OS の処理へ委譲するように既定動作を設定する。

    // Pre-Assert
    EXPECT_CALL(mock_winsock, WSASetEvent(_, _, _, _)).Times(AtLeast(1)).WillRepeatedly(Return(FALSE));
    // [Pre-Assert確認_異常系] - WSASetEvent() が 1 回以上呼び出されること。
    // [Pre-Assert手順] - WSASetEvent() から FALSE を返す。
    ON_CALL(mock_winsock, WSAGetLastError)
        .WillByDefault(Return(WSAEINVAL)); // [状態] - WSAGetLastError() から WSAEINVAL を返すように既定動作を設定する。
#elif defined(PLATFORM_LINUX)
    ON_CALL(mock_poll, poll(_, _, _, _, _, _))
        .WillByDefault(
            [&](const char *file, int line, const char *func, struct pollfd *fds, nfds_t nfds, int timeout)
            {
                if (!wait_signaled.exchange(true))
                {
                    wait_entered.set_value();
                }
                return delegate_real_poll(file, line, func, fds, nfds, timeout);
            });
    // [状態] - poll() から、初回の呼び出しで待機の開始を通知して OS の処理へ委譲するように既定動作を設定する。
    ON_CALL(mock_unistd, write(_, _, _, _, _, _))
        .WillByDefault(
            [](const char *file, int line, const char *func, int fd, const void *buf, size_t count)
            {
                if (count == sizeof(uint64_t))
                {
                    errno = EIO;
                    return (ssize_t)-1;
                }
                return delegate_real_write(file, line, func, fd, buf, count);
            });
    // [状態] - write() から、8 バイトの書き込みでは errno に EIO を設定して -1 を返し、それ以外は OS の処理へ委譲するように既定動作を設定する。
#endif

    // Act
    ASSERT_EQ(POTR_OK, potr_internal_connect_thread_start(
                           &ctx)); // [状態確認] - potr_internal_connect_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(std::future_status::ready,
              wait_entered.get_future().wait_for(std::chrono::seconds(
                  2))); // [状態確認] - 待機の開始を待つ wait_for() の戻り値が std::future_status::ready であること。

    const auto start = std::chrono::steady_clock::now();
    const int sig_ret = cplat_socket_wait_cancel_signal(connect_cancel, &detail);
    potr_internal_connect_thread_stop(&ctx);
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

    // Assert
    EXPECT_EQ(CPLAT_OK, sig_ret);              // [確認_異常系] - OS 通知失敗でも cancel_signal は CPLAT_OK を返すこと。
    EXPECT_LT(elapsed_ms, 1000);               // [確認_異常系] - 50 ms の内部確認により 1 秒以内に回収されること。
    EXPECT_EQ(nullptr, ctx.connect_thread[0]); // [確認_異常系] - ctx.connect_thread[0] が nullptr であること。

    // Cleanup (detach -> close -> cancel dispose の順序)
    cplat_socket_watch_detach(listen_watch);
    cplat_socket_close(listen_fd);
    cplat_socket_wait_cancel_dispose(connect_cancel);
    cplat_local_lock_dispose(ctx.tcp_send_mutex[0]);
    cplat_local_lock_dispose(ctx.tcp_lifecycle_mutex[0]);
    cplat_condvar_dispose(ctx.tcp_state_cv);
    cplat_local_lock_dispose(ctx.tcp_state_mutex);
}

// OS の起床通知が失敗しても、無期限の connect 待機が
// 50 ms の内部確認により 1 秒以内に回収されることの確認
TEST(porterCancelFailureTest, indefinite_connect_wait_recovers_within_1s_when_os_signal_fails)
{
    // Arrange
    // 払い出しは実際のソケットの関数を使うため、OS の関数の mock を作る前に行う。
    const uint16_t port = allocateTestPort(); // [状態] - 接続先のポートを allocateTestPort() で払い出す。
    ASSERT_NE(0U, port);                      // [状態確認] - allocateTestPort() の戻り値が 0 以外であること。
    NiceMock<Mock_porter> mock_porter;
#if defined(PLATFORM_WINDOWS)
    NiceMock<Mock_winsock> mock_winsock;
#elif defined(PLATFORM_LINUX)
    NiceMock<Mock_unistd> mock_unistd;
    NiceMock<Mock_poll> mock_poll;
    NiceMock<Mock_sys_socket> mock_socket;
#endif

    cplat_error detail = {};
    cplat_socket_wait_cancel *connect_cancel = nullptr;
    ASSERT_EQ(CPLAT_OK,
              cplat_socket_wait_cancel_create(
                  &connect_cancel,
                  &detail)); // [状態確認] - cplat_socket_wait_cancel_create() の戻り値が CPLAT_OK であること。

    potr_context ctx = {};
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_TCP;
    ctx.service.service_id = 9002;
    ctx.service.dst_port = port;
    ctx.service.connect_timeout = porter_test_time_setting_ms(0U, POTR_TIME_CONTROL_OS_DEFAULT);
    ctx.service.reconnect_interval = porter_test_time_setting_ms(1000U);
    ctx.global.max_payload = 64U;
    ctx.n_path = 1;
    ctx.dst_addr_resolved[0] = cplat_hton32(0x7F000001U);
    ctx.tcp_connect_cancel[0] = connect_cancel;
    ASSERT_EQ(CPLAT_OK,
              cplat_local_lock_create(
                  &ctx.tcp_state_mutex)); // [状態確認] - cplat_local_lock_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, cplat_condvar_create(
                            &ctx.tcp_state_cv)); // [状態確認] - cplat_condvar_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(
        CPLAT_OK,
        cplat_local_lock_create(
            &ctx.tcp_lifecycle_mutex[0])); // [状態確認] - cplat_local_lock_create() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK,
              cplat_local_lock_create(
                  &ctx.tcp_send_mutex[0])); // [状態確認] - cplat_local_lock_create() の戻り値が CPLAT_OK であること。

    std::promise<void> wait_entered;
    std::atomic<bool> wait_signaled(false);

#if defined(PLATFORM_WINDOWS)
    ON_CALL(mock_winsock, connect(_, _, _, _, _, _))
        .WillByDefault(
            [](const char *, int, const char *, SOCKET, const struct sockaddr *, int)
            {
                WSASetLastError(WSAEWOULDBLOCK);
                return SOCKET_ERROR;
            });
    // [状態] - connect() から、WSAEWOULDBLOCK を設定して SOCKET_ERROR を返すように既定動作を設定する。
    ON_CALL(mock_winsock, WSAWaitForMultipleEvents(_, _, _, _, _, _, _, _))
        .WillByDefault(
            [&](const char *file, int line, const char *func, DWORD cEvents, const WSAEVENT *lphEvents, BOOL fWaitAll,
                DWORD dwTimeout, BOOL fAlertable)
            {
                if (!wait_signaled.exchange(true))
                {
                    wait_entered.set_value();
                }
                return delegate_real_WSAWaitForMultipleEvents(file, line, func, cEvents, lphEvents, fWaitAll, dwTimeout,
                                                              fAlertable);
            });
    // [状態] - WSAWaitForMultipleEvents() から、初回の呼び出しで待機の開始を通知して OS の処理へ委譲するように既定動作を設定する。

    // Pre-Assert
    EXPECT_CALL(mock_winsock, WSASetEvent(_, _, _, _)).Times(AtLeast(1)).WillRepeatedly(Return(FALSE));
    // [Pre-Assert確認_異常系] - WSASetEvent() が 1 回以上呼び出されること。
    // [Pre-Assert手順] - WSASetEvent() から FALSE を返す。
#elif defined(PLATFORM_LINUX)
    ON_CALL(mock_socket, connect(_, _, _, _, _, _))
        .WillByDefault(
            [](const char *, int, const char *, int, const struct sockaddr *, socklen_t)
            {
                errno = EINPROGRESS;
                return -1;
            });
    // [状態] - connect() から、errno に EINPROGRESS を設定して -1 を返すように既定動作を設定する。
    ON_CALL(mock_poll, poll(_, _, _, _, _, _))
        .WillByDefault(
            [&](const char *file, int line, const char *func, struct pollfd *fds, nfds_t nfds, int timeout)
            {
                if (!wait_signaled.exchange(true))
                {
                    wait_entered.set_value();
                }
                return delegate_real_poll(file, line, func, fds, nfds, timeout);
            });
    // [状態] - poll() から、初回の呼び出しで待機の開始を通知して OS の処理へ委譲するように既定動作を設定する。
    ON_CALL(mock_unistd, write(_, _, _, _, _, _))
        .WillByDefault(
            [](const char *file, int line, const char *func, int fd, const void *buf, size_t count)
            {
                if (count == sizeof(uint64_t))
                {
                    errno = EIO;
                    return (ssize_t)-1;
                }
                return delegate_real_write(file, line, func, fd, buf, count);
            });
    // [状態] - write() から、8 バイトの書き込みでは errno に EIO を設定して -1 を返し、それ以外は OS の処理へ委譲するように既定動作を設定する。
#endif

    // Act
    ASSERT_EQ(POTR_OK, potr_internal_connect_thread_start(
                           &ctx)); // [状態確認] - potr_internal_connect_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(std::future_status::ready,
              wait_entered.get_future().wait_for(std::chrono::seconds(
                  2))); // [状態確認] - 待機の開始を待つ wait_for() の戻り値が std::future_status::ready であること。

    const auto start = std::chrono::steady_clock::now();
    const int sig_ret = cplat_socket_wait_cancel_signal(connect_cancel, &detail);
    potr_internal_connect_thread_stop(&ctx);
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

    // Assert
    EXPECT_EQ(CPLAT_OK, sig_ret);              // [確認_異常系] - OS 通知失敗でも cancel_signal は CPLAT_OK を返すこと。
    EXPECT_LT(elapsed_ms, 1000);               // [確認_異常系] - 無期限の接続待機も 1 秒以内に回収されること。
    EXPECT_EQ(nullptr, ctx.connect_thread[0]); // [確認_異常系] - ctx.connect_thread[0] が nullptr であること。

    // Cleanup
    cplat_socket_wait_cancel_dispose(connect_cancel);
    cplat_local_lock_dispose(ctx.tcp_send_mutex[0]);
    cplat_local_lock_dispose(ctx.tcp_lifecycle_mutex[0]);
    cplat_condvar_dispose(ctx.tcp_state_cv);
    cplat_local_lock_dispose(ctx.tcp_state_mutex);
}

// 通知前の待機開始直前・通知後の待機開始でも OS 通知失敗時に即時解除されることの確認
TEST(porterCancelFailureTest, pre_signaled_cancel_with_os_signal_failure_returns_canceled_immediately)
{
    // Arrange
#if defined(PLATFORM_WINDOWS)
    NiceMock<Mock_winsock> mock_winsock;

    // Pre-Assert
    EXPECT_CALL(mock_winsock, WSASetEvent(_, _, _, _)).Times(AtLeast(1)).WillRepeatedly(Return(FALSE));
    // [Pre-Assert確認_異常系] - WSASetEvent() が 1 回以上呼び出されること。
    // [Pre-Assert手順] - WSASetEvent() から FALSE を返す。
    ON_CALL(mock_winsock, WSAGetLastError)
        .WillByDefault(Return(WSAEINVAL)); // [状態] - WSAGetLastError() から WSAEINVAL を返すように既定動作を設定する。
#elif defined(PLATFORM_LINUX)
    NiceMock<Mock_unistd> mock_unistd;

    // Pre-Assert
    EXPECT_CALL(mock_unistd, write(_, _, _, _, _, _))
        .WillOnce(
            [](const char *, int, const char *, int, const void *, size_t)
            {
                errno = EIO;
                return (ssize_t)-1;
            });
    // [Pre-Assert確認_異常系] - write() が 1 回呼び出されること。
    // [Pre-Assert手順] - write() から、errno に EIO を設定して -1 を返す。
#endif

    // Arrange_2
    cplat_error detail = {};
    cplat_socket sock = CPLAT_INVALID_SOCKET;
    ASSERT_EQ(CPLAT_OK,
              cplat_socket_open(CPLAT_SOCKET_TCP, &sock,
                                &detail)); // [状態確認] - cplat_socket_open() の戻り値が CPLAT_OK であること。
    cplat_socket_watch *watch = nullptr;
    ASSERT_EQ(CPLAT_OK,
              cplat_socket_watch_attach(
                  sock, &watch, &detail)); // [状態確認] - cplat_socket_watch_attach() の戻り値が CPLAT_OK であること。
    cplat_socket_wait_cancel *cancel = nullptr;
    ASSERT_EQ(CPLAT_OK,
              cplat_socket_wait_cancel_create(
                  &cancel, &detail)); // [状態確認] - cplat_socket_wait_cancel_create() の戻り値が CPLAT_OK であること。

    // Act
    const int sig_ret = cplat_socket_wait_cancel_signal(cancel, &detail);
    cplat_socket_watch *watches[1] = {watch};
    unsigned char ready[1] = {1U};
    const auto start = std::chrono::steady_clock::now();
    const int wait_ret =
        cplat_socket_watch_wait_readable_multi(watches, 1U, cancel, cplat_timespan_infinity(), ready, &detail);
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

    // Assert
    EXPECT_EQ(CPLAT_OK, sig_ret); // [確認_異常系] - cplat_socket_wait_cancel_signal() の戻り値が CPLAT_OK であること。
    EXPECT_EQ(
        CPLAT_ERR_CANCELED,
        wait_ret); // [確認_異常系] - cplat_socket_watch_wait_readable_multi() の戻り値が CPLAT_ERR_CANCELED であること。
    EXPECT_EQ(0U, ready[0]);    // [確認_異常系] - ready[0] が 0 であること。
    EXPECT_LT(elapsed_ms, 500); // [確認_異常系] - elapsed_ms が 500 より小さいこと。

    // Cleanup
    cplat_socket_watch_detach(watch);
    cplat_socket_close(sock);
    cplat_socket_wait_cancel_dispose(cancel);
}
