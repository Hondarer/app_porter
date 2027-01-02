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
#include <mock_porter.h>
#include <mock_string.h>
#include <cplat/clock/timespan.h>
#include <porter/porter_result.h>
#include <algorithm>
#include <cstring>
#include <map>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

static cplat_timespan connect_test_timespan(int64_t milliseconds)
{
    return cplat_timespan{milliseconds / 1000, (milliseconds % 1000) * 1000000};
}

// TCP の lock 生成 1 回目の失敗で、起動成功分の終了待ち後に準備資源を回収することの確認
TEST(potrConnectThreadTest, lock_failure_1_rolls_back)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 2;
    ctx.global.max_payload = 64;
    ctx.recv_payload_capacity = 64;
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }

    delegate_real_cplat_local_lock_create(&ctx.tcp_state_mutex);
    delegate_real_cplat_condvar_create(&ctx.tcp_state_cv);
    int creates = 0;
    int joins = 0;
    int allocations = 0;
    int frees = 0;
    int tokens[2] = {};
    bool free_after_join = true;
    ON_CALL(mock_cplat, cplat_local_lock_create(_))
        .WillByDefault(
            [&](cplat_local_lock **out)
            {
                (void)out;
                return CPLAT_ERR_UNKNOWN;
            }); // [状態] - cplat_local_lock_create() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_malloc(_))
        .WillByDefault(
            [&](size_t size) -> void *
            {
                allocations++;

                return malloc(size);
            }); // [状態] - cplat_malloc() から、allocations に呼び出し回数を数えて libc の malloc() の結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn, void *)
            {
                *out = reinterpret_cast<cplat_thread *>(&tokens[creates++]);
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、tokens の要素を示すハンドルを出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_join(_, _))
        .WillByDefault(
            [&](cplat_thread *, cplat_timespan)
            {
                joins++;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_join() から、joins に呼び出し回数を数えて CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_free(_))
        .WillByDefault(
            [&](void *p)
            {
                if (p != nullptr)
                {
                    frees++;
                    free_after_join = free_after_join && joins == creates;
                    free(p);
                }
            }); // [状態] - 生成成功数、終了待ち数、解放数と順序を記録する。
    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - TCP の開始を指定した生成点で失敗させる。
    // Assert
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual_ret);         // [確認_異常系] - 最初の生成失敗に対応する分類を返すこと。
    EXPECT_EQ(creates, joins);                       // [確認_異常系] - 起動成功分だけを終了待ちすること。
    EXPECT_EQ(0, frees);                             // [確認_異常系] - 確保成功した先読みバッファーだけを解放すること。
    EXPECT_TRUE(free_after_join);                    // [確認_異常系] - 終了待ち完了前にバッファーを解放しないこと。
    EXPECT_EQ(nullptr, ctx.session_establish_mutex); // [確認_異常系] - 受信者用ロックを残さないこと。
    EXPECT_EQ(nullptr, ctx.connect_thread[0]);       // [確認_異常系] - 起動成功したハンドルを回収すること。
    EXPECT_EQ(nullptr, ctx.connect_thread[1]);       // [確認_異常系] - 未生成のハンドルを残さないこと。
    delegate_real_cplat_condvar_dispose(ctx.tcp_state_cv);
    delegate_real_cplat_local_lock_dispose(ctx.tcp_state_mutex);
}

// TCP の buffer 生成 1 回目の失敗で、起動成功分の終了待ち後に準備資源を回収することの確認
TEST(potrConnectThreadTest, buffer_failure_1_rolls_back)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 2;
    ctx.global.max_payload = 64;
    ctx.recv_payload_capacity = 64;
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }

    delegate_real_cplat_local_lock_create(&ctx.tcp_state_mutex);
    delegate_real_cplat_condvar_create(&ctx.tcp_state_cv);
    int creates = 0;
    int joins = 0;
    int allocations = 0;
    int frees = 0;
    int tokens[2] = {};
    bool free_after_join = true;
    ON_CALL(mock_cplat, cplat_local_lock_create(_))
        .WillByDefault(
            [&](cplat_local_lock **out)
            {
                return delegate_real_cplat_local_lock_create(out);
            }); // [状態] - cplat_local_lock_create() から製品 (prod) の処理へ委譲するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_malloc(_))
        .WillByDefault(
            [&](size_t size) -> void *
            {
                allocations++;
                if (allocations == 1)
                {
                    return nullptr;
                }
                return malloc(size);
            }); // [状態] - cplat_malloc() から、allocations に呼び出し回数を数え、1 回目は nullptr を返し、それ以外は libc の malloc() の結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn, void *)
            {
                *out = reinterpret_cast<cplat_thread *>(&tokens[creates++]);
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、tokens の要素を示すハンドルを出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_join(_, _))
        .WillByDefault(
            [&](cplat_thread *, cplat_timespan)
            {
                joins++;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_join() から、joins に呼び出し回数を数えて CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_free(_))
        .WillByDefault(
            [&](void *p)
            {
                if (p != nullptr)
                {
                    frees++;
                    free_after_join = free_after_join && joins == creates;
                    free(p);
                }
            }); // [状態] - 生成成功数、終了待ち数、解放数と順序を記録する。
    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - TCP の開始を指定した生成点で失敗させる。
    // Assert
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, actual_ret);   // [確認_異常系] - 最初の生成失敗に対応する分類を返すこと。
    EXPECT_EQ(creates, joins);                       // [確認_異常系] - 起動成功分だけを終了待ちすること。
    EXPECT_EQ(0, frees);                             // [確認_異常系] - 確保成功した先読みバッファーだけを解放すること。
    EXPECT_TRUE(free_after_join);                    // [確認_異常系] - 終了待ち完了前にバッファーを解放しないこと。
    EXPECT_EQ(nullptr, ctx.session_establish_mutex); // [確認_異常系] - 受信者用ロックを残さないこと。
    EXPECT_EQ(nullptr, ctx.connect_thread[0]);       // [確認_異常系] - 起動成功したハンドルを回収すること。
    EXPECT_EQ(nullptr, ctx.connect_thread[1]);       // [確認_異常系] - 未生成のハンドルを残さないこと。
    delegate_real_cplat_condvar_dispose(ctx.tcp_state_cv);
    delegate_real_cplat_local_lock_dispose(ctx.tcp_state_mutex);
}

// TCP の buffer 生成 2 回目の失敗で、起動成功分の終了待ち後に準備資源を回収することの確認
TEST(potrConnectThreadTest, buffer_failure_2_rolls_back)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 2;
    ctx.global.max_payload = 64;
    ctx.recv_payload_capacity = 64;
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }

    delegate_real_cplat_local_lock_create(&ctx.tcp_state_mutex);
    delegate_real_cplat_condvar_create(&ctx.tcp_state_cv);
    int creates = 0;
    int joins = 0;
    int allocations = 0;
    int frees = 0;
    int tokens[2] = {};
    bool free_after_join = true;
    ON_CALL(mock_cplat, cplat_local_lock_create(_))
        .WillByDefault(
            [&](cplat_local_lock **out)
            {
                return delegate_real_cplat_local_lock_create(out);
            }); // [状態] - cplat_local_lock_create() から製品 (prod) の処理へ委譲するように既定動作を設定する。
    // [状態] - cplat_malloc() から、allocations に呼び出し回数を数え、2 回目は nullptr を返し、それ以外は libc の malloc() の結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_malloc(_))
        .WillByDefault(
            [&](size_t size) -> void *
            {
                allocations++;
                if (allocations == 2)
                {
                    return nullptr;
                }
                return malloc(size);
            });
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn, void *)
            {
                *out = reinterpret_cast<cplat_thread *>(&tokens[creates++]);
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、tokens の要素を示すハンドルを出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_join(_, _))
        .WillByDefault(
            [&](cplat_thread *, cplat_timespan)
            {
                joins++;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_join() から、joins に呼び出し回数を数えて CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_free(_))
        .WillByDefault(
            [&](void *p)
            {
                if (p != nullptr)
                {
                    frees++;
                    free_after_join = free_after_join && joins == creates;
                    free(p);
                }
            }); // [状態] - 生成成功数、終了待ち数、解放数と順序を記録する。
    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - TCP の開始を指定した生成点で失敗させる。
    // Assert
    EXPECT_EQ(POTR_ERR_OUT_OF_MEMORY, actual_ret);   // [確認_異常系] - 最初の生成失敗に対応する分類を返すこと。
    EXPECT_EQ(creates, joins);                       // [確認_異常系] - 起動成功分だけを終了待ちすること。
    EXPECT_EQ(1, frees);                             // [確認_異常系] - 確保成功した先読みバッファーだけを解放すること。
    EXPECT_TRUE(free_after_join);                    // [確認_異常系] - 終了待ち完了前にバッファーを解放しないこと。
    EXPECT_EQ(nullptr, ctx.session_establish_mutex); // [確認_異常系] - 受信者用ロックを残さないこと。
    EXPECT_EQ(nullptr, ctx.connect_thread[0]);       // [確認_異常系] - 起動成功したハンドルを回収すること。
    EXPECT_EQ(nullptr, ctx.connect_thread[1]);       // [確認_異常系] - 未生成のハンドルを残さないこと。
    delegate_real_cplat_condvar_dispose(ctx.tcp_state_cv);
    delegate_real_cplat_local_lock_dispose(ctx.tcp_state_mutex);
}

// TCP の thread 生成 1 回目の失敗で、起動成功分の終了待ち後に準備資源を回収することの確認
TEST(potrConnectThreadTest, thread_failure_1_rolls_back)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 2;
    ctx.global.max_payload = 64;
    ctx.recv_payload_capacity = 64;
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }

    delegate_real_cplat_local_lock_create(&ctx.tcp_state_mutex);
    delegate_real_cplat_condvar_create(&ctx.tcp_state_cv);
    int creates = 0;
    int joins = 0;
    int allocations = 0;
    int frees = 0;
    int tokens[2] = {};
    bool free_after_join = true;
    ON_CALL(mock_cplat, cplat_local_lock_create(_))
        .WillByDefault(
            [&](cplat_local_lock **out)
            {
                return delegate_real_cplat_local_lock_create(out);
            }); // [状態] - cplat_local_lock_create() から製品 (prod) の処理へ委譲するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_malloc(_))
        .WillByDefault(
            [&](size_t size) -> void *
            {
                allocations++;

                return malloc(size);
            }); // [状態] - cplat_malloc() から、allocations に呼び出し回数を数えて libc の malloc() の結果を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn, void *)
            {
                if (creates + 1 == 1)
                {
                    return CPLAT_ERR_UNKNOWN;
                }
                *out = reinterpret_cast<cplat_thread *>(&tokens[creates++]);
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、1 回目の生成は CPLAT_ERR_UNKNOWN を返し、それ以外は tokens の要素を示すハンドルを出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_join(_, _))
        .WillByDefault(
            [&](cplat_thread *, cplat_timespan)
            {
                joins++;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_join() から、joins に呼び出し回数を数えて CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_free(_))
        .WillByDefault(
            [&](void *p)
            {
                if (p != nullptr)
                {
                    frees++;
                    free_after_join = free_after_join && joins == creates;
                    free(p);
                }
            }); // [状態] - 生成成功数、終了待ち数、解放数と順序を記録する。
    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - TCP の開始を指定した生成点で失敗させる。
    // Assert
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual_ret);         // [確認_異常系] - 最初の生成失敗に対応する分類を返すこと。
    EXPECT_EQ(creates, joins);                       // [確認_異常系] - 起動成功分だけを終了待ちすること。
    EXPECT_EQ(2, frees);                             // [確認_異常系] - 確保成功した先読みバッファーだけを解放すること。
    EXPECT_TRUE(free_after_join);                    // [確認_異常系] - 終了待ち完了前にバッファーを解放しないこと。
    EXPECT_EQ(nullptr, ctx.session_establish_mutex); // [確認_異常系] - 受信者用ロックを残さないこと。
    EXPECT_EQ(nullptr, ctx.connect_thread[0]);       // [確認_異常系] - 起動成功したハンドルを回収すること。
    EXPECT_EQ(nullptr, ctx.connect_thread[1]);       // [確認_異常系] - 未生成のハンドルを残さないこと。
    delegate_real_cplat_condvar_dispose(ctx.tcp_state_cv);
    delegate_real_cplat_local_lock_dispose(ctx.tcp_state_mutex);
}

// TCP の thread 生成 2 回目の失敗で、起動成功分の終了待ち後に準備資源を回収することの確認
TEST(potrConnectThreadTest, thread_failure_2_rolls_back)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 2;
    ctx.global.max_payload = 64;
    ctx.recv_payload_capacity = 64;
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }

    delegate_real_cplat_local_lock_create(&ctx.tcp_state_mutex);
    delegate_real_cplat_condvar_create(&ctx.tcp_state_cv);
    int creates = 0;
    int joins = 0;
    int allocations = 0;
    int frees = 0;
    int tokens[2] = {};
    bool free_after_join = true;
    ON_CALL(mock_cplat, cplat_local_lock_create(_))
        .WillByDefault(
            [&](cplat_local_lock **out)
            {
                return delegate_real_cplat_local_lock_create(out);
            }); // [状態] - cplat_local_lock_create() から製品 (prod) の処理へ委譲するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_malloc(_))
        .WillByDefault(
            [&](size_t size) -> void *
            {
                allocations++;

                return malloc(size);
            }); // [状態] - cplat_malloc() から、allocations に呼び出し回数を数えて libc の malloc() の結果を返すように既定動作を設定する。
    // [状態] - cplat_thread_create() から、2 回目の生成は CPLAT_ERR_UNKNOWN を返し、それ以外は tokens の要素を示すハンドルを出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn, void *)
            {
                if (creates + 1 == 2)
                {
                    return CPLAT_ERR_UNKNOWN;
                }
                *out = reinterpret_cast<cplat_thread *>(&tokens[creates++]);
                return CPLAT_OK;
            });
    ON_CALL(mock_cplat, cplat_thread_join(_, _))
        .WillByDefault(
            [&](cplat_thread *, cplat_timespan)
            {
                joins++;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_join() から、joins に呼び出し回数を数えて CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_free(_))
        .WillByDefault(
            [&](void *p)
            {
                if (p != nullptr)
                {
                    frees++;
                    free_after_join = free_after_join && joins == creates;
                    free(p);
                }
            }); // [状態] - 生成成功数、終了待ち数、解放数と順序を記録する。
    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - TCP の開始を指定した生成点で失敗させる。
    // Assert
    EXPECT_EQ(POTR_ERR_UNKNOWN, actual_ret);         // [確認_異常系] - 最初の生成失敗に対応する分類を返すこと。
    EXPECT_EQ(creates, joins);                       // [確認_異常系] - 起動成功分だけを終了待ちすること。
    EXPECT_EQ(2, frees);                             // [確認_異常系] - 確保成功した先読みバッファーだけを解放すること。
    EXPECT_TRUE(free_after_join);                    // [確認_異常系] - 終了待ち完了前にバッファーを解放しないこと。
    EXPECT_EQ(nullptr, ctx.session_establish_mutex); // [確認_異常系] - 受信者用ロックを残さないこと。
    EXPECT_EQ(nullptr, ctx.connect_thread[0]);       // [確認_異常系] - 起動成功したハンドルを回収すること。
    EXPECT_EQ(nullptr, ctx.connect_thread[1]);       // [確認_異常系] - 未生成のハンドルを残さないこと。
    delegate_real_cplat_condvar_dispose(ctx.tcp_state_cv);
    delegate_real_cplat_local_lock_dispose(ctx.tcp_state_mutex);
}

// 自然終了済み connect と受信者用準備資源を回収し、二度目は join しないことの確認
TEST(potrConnectThreadTest, stop_joins_finished_thread_and_disposes_preparation)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.n_path = 2;
    ctx.global.max_payload = 64;
    ctx.recv_payload_capacity = 64;
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }
    int token = 0;
    ctx.connect_thread[0] = reinterpret_cast<cplat_thread *>(&token);
    delegate_real_cplat_local_lock_create(&ctx.tcp_state_mutex);
    delegate_real_cplat_condvar_create(&ctx.tcp_state_cv);
    delegate_real_cplat_local_lock_create(&ctx.session_establish_mutex);
    ctx.tcp_first_pkt_buf[0] = (uint8_t *)malloc(POTR_PACKET_HEADER_SIZE + 64);
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 稼働フラグが 0 の生成済み connect を 1 回だけ join すること。
    // [Pre-Assert手順] - join 成功を返す。
    EXPECT_CALL(mock_cplat, cplat_thread_join(ctx.connect_thread[0], _)).WillOnce(Return(CPLAT_OK));
    // Act
    potr_internal_connect_thread_stop(&ctx); // [手順] - 自然終了済み connect の終了を待つ。
    potr_internal_connect_thread_stop(&ctx); // [手順] - 再度停止する。
    // Assert
    EXPECT_EQ(nullptr, ctx.connect_thread[0]);       // [確認_正常系] - ハンドルを NULL にすること。
    EXPECT_EQ(nullptr, ctx.tcp_first_pkt_buf[0]);    // [確認_正常系] - 先読みバッファーを解放すること。
    EXPECT_EQ(nullptr, ctx.session_establish_mutex); // [確認_正常系] - 受信者用ロックを解放すること。
    delegate_real_cplat_condvar_dispose(ctx.tcp_state_cv);
    delegate_real_cplat_local_lock_dispose(ctx.tcp_state_mutex);
}

TEST(potrConnectThreadTest, sender_calls_preparation_without_publishing_failed_socket)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.role = POTR_ROLE_SENDER;
    ctx.n_path = 1;
    ctx.tcp_conn_fd[0] = CPLAT_INVALID_SOCKET;
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    // [状態] - 管理スレッド本体を実スレッドを生成せずに捕捉する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、スレッド関数と引数を entry と entry_arg に記録し、ハンドルに nullptr を出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_signal(_, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_wait_cancel_signal() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_dispose(_))
        .WillByDefault(Return()); // [状態] - cplat_socket_wait_cancel_dispose() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_detach(_))
        .WillByDefault(Return()); // [状態] - cplat_socket_watch_detach() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_close(_))
        .WillByDefault(Return()); // [状態] - cplat_socket_close() から戻るように既定動作を設定する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 接続準備を 1 回呼ぶこと。
    // [Pre-Assert手順] - 失敗と停止要求を返す。
    EXPECT_CALL(mock_porter, thread_connect_with_timeout(&ctx, 0, _, _))
        .WillOnce(
            [&](potr_context *, int, cplat_socket_wait_cancel *, cplat_socket_watch **)
            {
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_INVALID_SOCKET;
            });
    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - 管理処理を準備する。
    ASSERT_NE(nullptr, entry);                                 // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                          // [手順] - 管理ループを同期実行する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                      // [確認_正常系] - 管理処理の準備に成功すること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.tcp_conn_fd[0]); // [確認_異常系] - 接続失敗ソケットを登録しないこと。
}

// 再接続の待機に失敗した場合に ERROR を出してスレッドを続けることの確認
TEST(potrConnectThreadTest, reconnect_wait_failure_traces_error)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.service_id = 11;
    ctx.service.reconnect_interval.control = POTR_TIME_CONTROL_VALUE;
    ctx.service.reconnect_interval.value = connect_test_timespan(100);
    ctx.n_path = 1;
    ctx.tcp_conn_fd[0] = CPLAT_INVALID_SOCKET;
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    // [状態] - 管理スレッド本体を実スレッドを生成せずに捕捉する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、スレッド本体を捕捉して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() が何もしないように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_with_timeout(&ctx, 0, _, _))
        .WillByDefault(Return(
            CPLAT_INVALID_SOCKET)); // [状態] - thread_connect_with_timeout() から CPLAT_INVALID_SOCKET を返すように既定動作を設定する。
    // Pre-Assert
    // [Pre-Assert確認_異常系] - cplat_condvar_wait() が 100 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - ctx.connect_thread_running[0] を 0 にし、cplat_condvar_wait() から CPLAT_ERR_INVALID_ARGUMENT を返す。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(_, _,
                                               Truly([](cplat_timespan timeout)
                                                     { return timeout.tv_sec == 0 && timeout.tv_nsec == 100000000; })))
        .WillOnce(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_INVALID_ARGUMENT;
            });
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, nullptr,
                                                   HasSubstr("reconnect wait failed (result=")))
        .Times(
            1); // [Pre-Assert確認_異常系] - cplat_tracer_writef_at() が CPLAT_TRACE_LEVEL_ERROR、nullptr、"reconnect wait failed (result=" を含む文字列を指定して 1 回呼び出されること。
    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - 管理処理を準備する。
    ASSERT_NE(nullptr, entry);                                 // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                          // [手順] - 管理ループを同期実行する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 管理処理の準備に成功すること。
}

// 再接続の待機のタイムアウトでは ERROR を出さないことの確認
TEST(potrConnectThreadTest, reconnect_wait_timeout_does_not_trace_error)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.service_id = 11;
    ctx.service.reconnect_interval.control = POTR_TIME_CONTROL_VALUE;
    ctx.service.reconnect_interval.value = connect_test_timespan(100);
    ctx.n_path = 1;
    ctx.tcp_conn_fd[0] = CPLAT_INVALID_SOCKET;
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    // [状態] - 管理スレッド本体を実スレッドを生成せずに捕捉する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、スレッド本体を捕捉して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() が何もしないように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_with_timeout(&ctx, 0, _, _))
        .WillByDefault(Return(
            CPLAT_INVALID_SOCKET)); // [状態] - thread_connect_with_timeout() から CPLAT_INVALID_SOCKET を返すように既定動作を設定する。
    // Pre-Assert
    // [Pre-Assert確認_正常系] - cplat_condvar_wait() が 100 を指定して 1 回呼び出されること。
    // [Pre-Assert手順] - ctx.connect_thread_running[0] を 0 にし、cplat_condvar_wait() から CPLAT_ERR_TIMEOUT を返す。
    EXPECT_CALL(mock_cplat, cplat_condvar_wait(_, _,
                                               Truly([](cplat_timespan timeout)
                                                     { return timeout.tv_sec == 0 && timeout.tv_nsec == 100000000; })))
        .WillOnce(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_TIMEOUT;
            });
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _))
        .Times(AnyNumber()); // [Pre-Assert確認_正常系] - cplat_tracer_writef_at() が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_ERROR, _, _))
        .Times(
            0); // [Pre-Assert確認_正常系] - CPLAT_TRACE_LEVEL_ERROR を指定した cplat_tracer_writef_at() の呼び出しがないこと。
    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - 管理処理を準備する。
    ASSERT_NE(nullptr, entry);                                 // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                          // [手順] - 管理ループを同期実行する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 管理処理の準備に成功すること。
}

// TCP と TCP_BIDIR の受け入れが、先読みの前に TCP_NODELAY を要求し、失敗しても続行することの確認
TEST(potrConnectThreadTest, receiver_sets_nodelay_before_first_packet)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    // [状態] - 双方向の受け入れで、最初の 1 接続だけを成功させ、TCP_NODELAY は失敗させる。
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.service.service_id = 11;
    ctx.n_path = 1;
    ctx.global.max_payload = 64;
    ctx.recv_payload_capacity = 64;
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }
    int listen_watch_tok = 0;
    int conn_watch_tok = 0;
    int connect_cancel_tok = 0;
    ctx.tcp_listen_sock[0] = static_cast<cplat_socket>(5);
    ctx.tcp_listen_watch[0] = reinterpret_cast<cplat_socket_watch *>(&listen_watch_tok);
    ctx.tcp_connect_cancel[0] = reinterpret_cast<cplat_socket_wait_cancel *>(&connect_cancel_tok);
    cplat_socket_watch *conn_watch = reinterpret_cast<cplat_socket_watch *>(&conn_watch_tok);
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int accepts = 0;
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、スレッド関数と引数を entry と entry_arg に記録し、ハンドルに nullptr を出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, ctx.tcp_connect_cancel[0], _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                if (accepts == 0)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                }
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_CANCELED;
            }); // [状態] - 1U、ctx.tcp_connect_cancel[0] を指定した cplat_socket_watch_wait_readable_multi() から、accept 前は ready[0] を 1 にして CPLAT_OK を返し、accept 後は connect_thread_running[0] を 0 にして CPLAT_ERR_CANCELED を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_accept(_, _, _, _))
        .WillByDefault(
            [&](cplat_socket, cplat_ipv4_endpoint *peer, cplat_socket *out, cplat_error *)
            {
                accepts++;
                peer->address = 1;
                peer->port = 1;
                *out = static_cast<cplat_socket>(7);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_accept() から、accepts に呼び出し回数を数え、接続元に 1 と 1 を設定し、ソケットに 7 を出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_signal(_, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_wait_cancel_signal() から CPLAT_OK を返すように既定動作を設定する。
    // Pre-Assert
    cplat_error nodelay_failure = {};
    nodelay_failure.result = CPLAT_ERR_UNKNOWN;
#if defined(PLATFORM_LINUX)
    nodelay_failure.domain = CPLAT_ERROR_DOMAIN_SOCKET_ERRNO;
    nodelay_failure.code = (unsigned long)ENOPROTOOPT;
#elif defined(PLATFORM_WINDOWS)
    nodelay_failure.domain = CPLAT_ERROR_DOMAIN_WINSOCK;
    nodelay_failure.code = (unsigned long)WSAENOPROTOOPT;
#endif
    {
        InSequence order;
        // [Pre-Assert確認_正常系] - cplat_socket_watch_attach() が 7 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_watch_attach() から、2 番目の引数に conn_watch を設定して CPLAT_OK を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_attach(static_cast<cplat_socket>(7), _, _))
            .WillOnce(DoAll(SetArgPointee<1>(conn_watch), Return(CPLAT_OK)));
        // [Pre-Assert確認_異常系] - cplat_socket_set_nodelay() が 7、1 を指定して 1 回呼び出されること。(attach 後に先読みの前で TCP_NODELAY の有効化を要求することの確認)
        // [Pre-Assert手順] - cplat_socket_set_nodelay() から、3 番目の引数に nodelay_failure を設定して CPLAT_ERR_UNKNOWN を返す。
        EXPECT_CALL(mock_cplat, cplat_socket_set_nodelay(static_cast<cplat_socket>(7), 1, _))
            .WillOnce(DoAll(SetArgPointee<2>(nodelay_failure), Return(CPLAT_ERR_UNKNOWN)));
        // [Pre-Assert確認_正常系] - thread_connect_read_first_packet() が 7、conn_watch、ctx.tcp_connect_cancel[0] を指定して 1 回呼び出されること。(TCP_NODELAY の失敗後も先読みへ進むことの確認)
        // [Pre-Assert手順] - thread_connect_read_first_packet() から POTR_ERR_UNKNOWN を返す。
        EXPECT_CALL(mock_porter, thread_connect_read_first_packet(static_cast<cplat_socket>(7), conn_watch,
                                                                  ctx.tcp_connect_cancel[0], _, _, _, _))
            .WillOnce(Return(POTR_ERR_UNKNOWN));
        // [Pre-Assert確認_異常系] - cplat_socket_watch_detach() が conn_watch を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - cplat_socket_watch_detach() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_watch_detach(conn_watch)).WillOnce(Return());
        // [Pre-Assert確認_異常系] - cplat_socket_close() が 7 を指定して 1 回呼び出されること。(先読みの失敗後に watch を detach してからソケットを閉じることの確認)
        // [Pre-Assert手順] - cplat_socket_close() から戻る。
        EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(7))).WillOnce(Return());
    }
    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - 受け入れ処理を準備する。
    ASSERT_NE(nullptr, entry);                                 // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                          // [手順] - 受け入れループを同期実行する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                      // [確認_正常系] - 受け入れ処理の準備に成功すること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.tcp_conn_fd[0]); // [確認_異常系] - 先読みに失敗したソケットを登録しないこと。
    potr_internal_connect_thread_stop(&ctx);
}

// TCP 再接続時に、前回の接続で受けた上限なしと抑制要求を未通知・要求なしへ戻すことの確認
TEST(potrConnectThreadTest, tcp_reconnect_resets_flow_control_to_unnotified)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    // [状態] - TCP_BIDIR SENDER で 1 回目の接続中に上限なしと抑制要求を受け、切断後に再接続する。
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.service.service_id = 12;
    ctx.service.reconnect_interval.control = POTR_TIME_CONTROL_VALUE;
    ctx.service.reconnect_interval.value = connect_test_timespan(1);
    ctx.n_path = 1;
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }
    cplat_atomic_store_u64(&ctx.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態確認] - potr_internal_atomic_optional_monotonic_time_store() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, potr_internal_atomic_optional_monotonic_time_store(
                            &ctx.flow_request_expire_at,
                            potr_internal_optional_monotonic_time_some(cplat_monotonic_time{9, 999000000})));
    cplat_atomic_store_i32(&ctx.flow_request_reasons, POTR_FLOW_CONTROL_REASON_TRACE, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int connect_count = 0;
    uint64_t limit_at_first_connect = 0U;
    potr_internal_optional_monotonic_time expire_at_first_connect{};
    uint64_t limit_at_reconnect = 0U;
    int32_t reasons_at_first_connect = -1;
    int32_t reasons_at_reconnect = -1;
    potr_internal_optional_monotonic_time expire_at_reconnect{};
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、スレッド関数と引数を entry と entry_arg に記録し、ハンドルに nullptr を出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    int watch_toks[2] = {};
    int cancel_toks[2] = {};
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_signal(_, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_wait_cancel_signal() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_dispose(_))
        .WillByDefault(Return()); // [状態] - cplat_socket_wait_cancel_dispose() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_detach(_))
        .WillByDefault(Return()); // [状態] - cplat_socket_watch_detach() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_close(_))
        .WillByDefault(Return()); // [状態] - cplat_socket_close() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_create(_, _))
        .WillByDefault(
            [&](cplat_socket_wait_cancel **out, cplat_error *)
            {
                *out = reinterpret_cast<cplat_socket_wait_cancel *>(
                    &cancel_toks[connect_count > 0 ? connect_count - 1 : 0]);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_wait_cancel_create() から、cancel_toks の要素を示すハンドルを出力して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - thread_connect_with_timeout() から、connect_count に呼び出し回数を数え、2 回目までは watch_toks の要素を示す watch を出力して接続済みソケットを返し、3 回目は connect_thread_running[0] を 0 にして CPLAT_INVALID_SOCKET を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_with_timeout(_, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, cplat_socket_wait_cancel *, cplat_socket_watch **watch_out) -> cplat_socket
            {
                connect_count++;
                if (connect_count <= 2)
                {
                    *watch_out = reinterpret_cast<cplat_socket_watch *>(&watch_toks[connect_count - 1]);
                    return static_cast<cplat_socket>(7 + connect_count);
                }
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_INVALID_SOCKET;
            });
    ON_CALL(mock_porter, potr_internal_certificate_connect(_, _, _, _, _, _, _))
        .WillByDefault(Return(
            POTR_OK)); // [状態] - potr_internal_certificate_connect() から POTR_OK を返すように既定動作を設定する。
    // [状態] - potr_internal_start_connected_threads() から、1 回目は送出上限と抑制要求の期限と理由を記録して「上限なし」と期限 8.888 秒の抑制要求 (理由は容量) を設定し、2 回目は送出上限、期限、理由を記録して connect_thread_running[0] を 0 にし、POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_start_connected_threads(_, _, _, _))
        .WillByDefault(
            [&](potr_context *c, int, uint64_t, const potr_internal_connected_threads_ops *)
            {
                if (connect_count == 1)
                {
                    limit_at_first_connect = cplat_atomic_load_u64(&c->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
                    EXPECT_EQ(CPLAT_OK, potr_internal_atomic_optional_monotonic_time_load(&c->flow_request_expire_at,
                                                                                          &expire_at_first_connect));
                    reasons_at_first_connect =
                        cplat_atomic_load_i32(&c->flow_request_reasons, CPLAT_MEMORY_ORDER_ACQUIRE);
                    /* 1 回目の接続中に「上限なし」と抑制要求を受けた状態を模擬する。 */
                    cplat_atomic_store_u64(&c->flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED,
                                           CPLAT_MEMORY_ORDER_RELEASE);
                    EXPECT_EQ(CPLAT_OK, potr_internal_atomic_optional_monotonic_time_store(
                                            &c->flow_request_expire_at, potr_internal_optional_monotonic_time_some(
                                                                            cplat_monotonic_time{8, 888000000})));
                    cplat_atomic_store_i32(&c->flow_request_reasons, POTR_FLOW_CONTROL_REASON_CAPACITY,
                                           CPLAT_MEMORY_ORDER_RELEASE);
                }
                else if (connect_count == 2)
                {
                    limit_at_reconnect = cplat_atomic_load_u64(&c->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
                    EXPECT_EQ(CPLAT_OK, potr_internal_atomic_optional_monotonic_time_load(&c->flow_request_expire_at,
                                                                                          &expire_at_reconnect));
                    reasons_at_reconnect = cplat_atomic_load_i32(&c->flow_request_reasons, CPLAT_MEMORY_ORDER_ACQUIRE);
                    cplat_atomic_store_i32(&c->connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                }
                return POTR_OK;
            });
    // [状態] - cplat_condvar_wait() から CPLAT_ERR_TIMEOUT を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_wait(_, _, _)).WillByDefault(Return(CPLAT_ERR_TIMEOUT));
    // Pre-Assert
    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - 接続管理処理を準備する。
    ASSERT_NE(nullptr, entry);                                 // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                          // [手順] - 1 回目の接続、切断、再接続を同期実行する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 接続管理処理の準備に成功すること。
    // [確認_正常系] - 初回接続の公開前に未通知へ初期化されること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED, limit_at_first_connect);
    // [確認_正常系] - 初回接続の公開前に抑制要求なしへ初期化されること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&expire_at_first_connect));
    // [確認_正常系] - 初回接続の公開前に、要求の理由の組も 0 へ初期化されること。
    EXPECT_EQ(0, reasons_at_first_connect);
    // [確認_正常系] - 切断後の再接続では未通知から始まること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED, limit_at_reconnect);
    // [確認_正常系] - 切断後の再接続では抑制要求なしから始まること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&expire_at_reconnect));
    // [確認_正常系] - 切断後の再接続では、要求の理由の組も 0 から始まること。
    EXPECT_EQ(0, reasons_at_reconnect);
    potr_internal_connect_thread_stop(&ctx);
}

// TCP 再接続時に、保持していた送出上限と抑制要求を破棄して未通知 (初期の幅) と要求なしへ戻すことの確認
// potr-req: id=POTR-TRACE-FUNC-061; uuid=4407788d-17e5-46ef-a665-e0c329509b3a
TEST(potrConnectThreadTest, tcp_reconnect_discards_held_send_limit_and_suppression)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    // [状態] - TCP SENDER で 1 回目の接続中に保持した送出上限 (HELD | 120) と抑制要求を受け、切断後に再接続する。
    ctx.role = POTR_ROLE_SENDER;
    ctx.service.type = POTR_TYPE_TCP;
    ctx.service.service_id = 13;
    ctx.service.reconnect_interval.control = POTR_TIME_CONTROL_VALUE;
    ctx.service.reconnect_interval.value = connect_test_timespan(1);
    ctx.n_path = 1;
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }
    const uint64_t kHeldSendLimit = POTR_FLOW_SEND_LIMIT_HELD | 120U;
    cplat_atomic_store_u64(&ctx.flow_send_limit, kHeldSendLimit, CPLAT_MEMORY_ORDER_RELEASE);
    // [状態確認] - potr_internal_atomic_optional_monotonic_time_store() の戻り値が CPLAT_OK であること。
    ASSERT_EQ(CPLAT_OK, potr_internal_atomic_optional_monotonic_time_store(
                            &ctx.flow_request_expire_at,
                            potr_internal_optional_monotonic_time_some(cplat_monotonic_time{9, 999000000})));
    cplat_atomic_store_i32(&ctx.flow_request_reasons, POTR_FLOW_CONTROL_REASON_TRACE, CPLAT_MEMORY_ORDER_RELEASE);
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int connect_count = 0;
    uint64_t limit_at_first_connect = 0U;
    potr_internal_optional_monotonic_time expire_at_first_connect{};
    uint64_t limit_at_reconnect = 0U;
    int32_t reasons_at_first_connect = -1;
    int32_t reasons_at_reconnect = -1;
    potr_internal_optional_monotonic_time expire_at_reconnect{};
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                entry = fn;
                entry_arg = arg;
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、スレッド関数と引数を entry と entry_arg に記録し、ハンドルに nullptr を出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒の時刻を設定して CPLAT_OK を返すように既定動作を設定する。
    int watch_toks[2] = {};
    int cancel_toks[2] = {};
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_signal(_, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_wait_cancel_signal() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_dispose(_))
        .WillByDefault(Return()); // [状態] - cplat_socket_wait_cancel_dispose() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_detach(_))
        .WillByDefault(Return()); // [状態] - cplat_socket_watch_detach() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_close(_))
        .WillByDefault(Return()); // [状態] - cplat_socket_close() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_create(_, _))
        .WillByDefault(
            [&](cplat_socket_wait_cancel **out, cplat_error *)
            {
                *out = reinterpret_cast<cplat_socket_wait_cancel *>(
                    &cancel_toks[connect_count > 0 ? connect_count - 1 : 0]);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_wait_cancel_create() から、cancel_toks の要素を示すハンドルを出力して CPLAT_OK を返すように既定動作を設定する。
    // [状態] - thread_connect_with_timeout() から、connect_count に呼び出し回数を数え、2 回目までは watch_toks の要素を示す watch を出力して接続済みソケットを返し、3 回目は connect_thread_running[0] を 0 にして CPLAT_INVALID_SOCKET を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_with_timeout(_, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, cplat_socket_wait_cancel *, cplat_socket_watch **watch_out) -> cplat_socket
            {
                connect_count++;
                if (connect_count <= 2)
                {
                    *watch_out = reinterpret_cast<cplat_socket_watch *>(&watch_toks[connect_count - 1]);
                    return static_cast<cplat_socket>(7 + connect_count);
                }
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_INVALID_SOCKET;
            });
    ON_CALL(mock_porter, potr_internal_certificate_connect(_, _, _, _, _, _, _))
        .WillByDefault(Return(
            POTR_OK)); // [状態] - potr_internal_certificate_connect() から POTR_OK を返すように既定動作を設定する。
    // [状態] - potr_internal_start_connected_threads() から、1 回目は送出上限と抑制要求の期限と理由を記録して送出上限 kHeldSendLimit と期限 8.888 秒の抑制要求 (理由は容量) を設定し、2 回目は送出上限、期限、理由を記録して connect_thread_running[0] を 0 にし、POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_start_connected_threads(_, _, _, _))
        .WillByDefault(
            [&](potr_context *c, int, uint64_t, const potr_internal_connected_threads_ops *)
            {
                if (connect_count == 1)
                {
                    limit_at_first_connect = cplat_atomic_load_u64(&c->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
                    EXPECT_EQ(CPLAT_OK, potr_internal_atomic_optional_monotonic_time_load(&c->flow_request_expire_at,
                                                                                          &expire_at_first_connect));
                    reasons_at_first_connect =
                        cplat_atomic_load_i32(&c->flow_request_reasons, CPLAT_MEMORY_ORDER_ACQUIRE);
                    /* 1 回目の接続中に送出上限 (120) と抑制要求を保持した状態を模擬する。 */
                    cplat_atomic_store_u64(&c->flow_send_limit, kHeldSendLimit, CPLAT_MEMORY_ORDER_RELEASE);
                    EXPECT_EQ(CPLAT_OK, potr_internal_atomic_optional_monotonic_time_store(
                                            &c->flow_request_expire_at, potr_internal_optional_monotonic_time_some(
                                                                            cplat_monotonic_time{8, 888000000})));
                    cplat_atomic_store_i32(&c->flow_request_reasons, POTR_FLOW_CONTROL_REASON_CAPACITY,
                                           CPLAT_MEMORY_ORDER_RELEASE);
                }
                else if (connect_count == 2)
                {
                    limit_at_reconnect = cplat_atomic_load_u64(&c->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE);
                    EXPECT_EQ(CPLAT_OK, potr_internal_atomic_optional_monotonic_time_load(&c->flow_request_expire_at,
                                                                                          &expire_at_reconnect));
                    reasons_at_reconnect = cplat_atomic_load_i32(&c->flow_request_reasons, CPLAT_MEMORY_ORDER_ACQUIRE);
                    cplat_atomic_store_i32(&c->connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                }
                return POTR_OK;
            });
    // [状態] - cplat_condvar_wait() から CPLAT_ERR_TIMEOUT を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_wait(_, _, _)).WillByDefault(Return(CPLAT_ERR_TIMEOUT));
    // Pre-Assert
    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - 接続管理処理を準備する。
    ASSERT_NE(nullptr, entry);                                 // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                          // [手順] - 1 回目の接続、切断、再接続を同期実行する。
    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 接続管理処理の準備に成功すること。
    // [確認_正常系] - 初回接続の公開前に未通知 (初期の幅) へ初期化されること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED, limit_at_first_connect);
    // [確認_正常系] - 初回接続の公開前に抑制要求なしへ初期化されること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&expire_at_first_connect));
    // [確認_正常系] - 初回接続の公開前に、要求の理由の組も 0 へ初期化されること。
    EXPECT_EQ(0, reasons_at_first_connect);
    // [確認_正常系] - 再接続時に保持していた送出上限が破棄され、未通知 (初期の幅) へ戻ること。
    EXPECT_EQ(POTR_FLOW_SEND_LIMIT_UNNOTIFIED, limit_at_reconnect);
    // [確認_正常系] - 再接続時に保持していた抑制要求が破棄されること。
    EXPECT_FALSE(potr_internal_optional_monotonic_time_is_set(&expire_at_reconnect));
    // [確認_正常系] - 切断後の再接続では、要求の理由の組も 0 から始まること。
    EXPECT_EQ(0, reasons_at_reconnect);
    potr_internal_connect_thread_stop(&ctx);
}

// 接続の回収順序 (request_close -> recv join -> health stop -> release_conn) と、新セッションが他経路のソケットを直接閉じないことの確認
TEST(potrConnectThreadTest, receiver_new_session_requests_close_on_other_path_and_releases_own_in_order)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_TCP;
    ctx.service.service_id = 15;
    ctx.n_path = 2;
    ctx.global.max_payload = 64;
    ctx.recv_payload_capacity = 64;
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }
    int listen_watch_tok = 0;
    int conn_watch_tok = 0;
    int connect_cancel_tok = 0;
    int conn_cancel_tok = 0;
    int lifecycle_lock1_tok = 0;
    ctx.tcp_listen_sock[0] = static_cast<cplat_socket>(5);
    ctx.tcp_listen_watch[0] = reinterpret_cast<cplat_socket_watch *>(&listen_watch_tok);
    ctx.tcp_connect_cancel[0] = reinterpret_cast<cplat_socket_wait_cancel *>(&connect_cancel_tok);
    ctx.tcp_lifecycle_mutex[1] = reinterpret_cast<cplat_local_lock *>(&lifecycle_lock1_tok);
    ctx.tcp_conn_fd[1] = static_cast<cplat_socket>(99);
    ctx.tcp_conn_generation[1] = 42U;
    cplat_socket_watch *conn_watch = reinterpret_cast<cplat_socket_watch *>(&conn_watch_tok);
    cplat_socket_wait_cancel *conn_cancel = reinterpret_cast<cplat_socket_wait_cancel *>(&conn_cancel_tok);

    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int accepts = 0;
    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_local_lock_lock() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(Return()); // [状態] - cplat_local_lock_unlock() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_signal(_, _))
        .WillByDefault(Return(
            CPLAT_OK)); // [状態] - cplat_socket_wait_cancel_signal() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_dispose(_))
        .WillByDefault(Return()); // [状態] - cplat_socket_wait_cancel_dispose() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_detach(_))
        .WillByDefault(Return()); // [状態] - cplat_socket_watch_detach() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_close(_))
        .WillByDefault(Return()); // [状態] - cplat_socket_close() から戻るように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(
            [&](cplat_thread **out, cplat_thread_fn fn, void *arg)
            {
                *out = nullptr;
                if (entry == nullptr)
                {
                    entry = fn;
                    entry_arg = arg;
                }
                return CPLAT_OK;
            }); // [状態] - cplat_thread_create() から、最初の呼び出しだけスレッド関数と引数を entry と entry_arg に記録し、ハンドルに nullptr を出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, ctx.tcp_connect_cancel[0], _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                if (accepts == 0)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                }
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_CANCELED;
            }); // [状態] - 1U、ctx.tcp_connect_cancel[0] を指定した cplat_socket_watch_wait_readable_multi() から、accept 前は ready[0] を 1 にして CPLAT_OK を返し、accept 後は connect_thread_running[0] を 0 にして CPLAT_ERR_CANCELED を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_accept(_, _, _, _))
        .WillByDefault(
            [&](cplat_socket, cplat_ipv4_endpoint *peer, cplat_socket *out, cplat_error *)
            {
                accepts++;
                peer->address = 1;
                peer->port = 1;
                *out = static_cast<cplat_socket>(7);
                return CPLAT_OK;
            }); // [状態] - cplat_socket_accept() から、accepts に呼び出し回数を数え、接続元に 1 と 1 を設定し、ソケットに 7 を出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_attach(static_cast<cplat_socket>(7), _, _))
        .WillByDefault(DoAll(
            SetArgPointee<1>(conn_watch),
            Return(
                CPLAT_OK))); // [状態] - 7 を指定した cplat_socket_watch_attach() から、2 番目の引数に conn_watch を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_nodelay(_, _, _))
        .WillByDefault(
            Return(CPLAT_OK)); // [状態] - cplat_socket_set_nodelay() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_peer_allowed(_, _, _))
        .WillByDefault(Return(1)); // [状態] - thread_connect_peer_allowed() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_read_first_packet(_, _, _, _, _, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<5>(POTR_PACKET_HEADER_SIZE),
            Return(
                POTR_OK))); // [状態] - thread_connect_read_first_packet() から、6 番目の引数に POTR_PACKET_HEADER_SIZE を設定して POTR_OK を返すように既定動作を設定する。
    potr_packet first_pkt = {};
    first_pkt.service_id = 15;
    first_pkt.session_id = 100U;
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(
            SetArgPointee<0>(first_pkt),
            Return(
                POTR_OK))); // [状態] - potr_internal_packet_parse() から、1 番目の引数に first_pkt を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_certificate_connect(_, _, _, _, _, _, _))
        .WillByDefault(Return(
            POTR_OK)); // [状態] - potr_internal_certificate_connect() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_session_compare(_, _))
        .WillByDefault(Return(
            TCP_SESSION_NEW)); // [状態] - thread_connect_session_compare() から TCP_SESSION_NEW を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_create(_, _))
        .WillByDefault(DoAll(
            SetArgPointee<0>(conn_cancel),
            Return(
                CPLAT_OK))); // [状態] - cplat_socket_wait_cancel_create() から、1 番目の引数に conn_cancel を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_start_connected_threads(_, 0, 1U, _))
        .WillByDefault(Return(
            POTR_OK)); // [状態] - 0、1U を指定した potr_internal_start_connected_threads() から POTR_OK を返すように既定動作を設定する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 新セッション受け付け時に他経路 (path 1) のソケットを直接閉じないこと。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(99))).Times(0);
    {
        InSequence seq;
        EXPECT_CALL(mock_porter, potr_internal_tcp_conn_request_close(&ctx, 1, 42U))
            .Times(
                1); // [Pre-Assert確認_正常系] - potr_internal_tcp_conn_request_close() が &ctx、1、42U を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_tcp_conn_request_close(&ctx, 0, 1U))
            .Times(
                1); // [Pre-Assert確認_正常系] - potr_internal_tcp_conn_request_close() が &ctx、0、1U を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_tcp_health_thread_stop(&ctx, 0))
            .Times(
                1); // [Pre-Assert確認_正常系] - potr_internal_tcp_health_thread_stop() が &ctx、0 を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_tcp_conn_release(&ctx, 0, 1U))
            .Times(
                1); // [Pre-Assert確認_正常系] - potr_internal_tcp_conn_release() が &ctx、0、1U を指定して 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_tcp_health_thread_stop(&ctx, _))
            .Times(
                AnyNumber()); // [Pre-Assert確認_正常系] - potr_internal_tcp_health_thread_stop() が &ctx を指定して任意の回数呼び出されること。
    }

    // Act
    // [確認_正常系] - potr_internal_connect_thread_start() の戻り値が POTR_OK であること。
    ASSERT_EQ(POTR_OK, potr_internal_connect_thread_start(&ctx));
    ASSERT_NE(nullptr, entry); // [状態確認] - entry が nullptr 以外であること。
    entry(entry_arg);
    potr_internal_connect_thread_stop(&ctx);
}

namespace
{

/** 最初のパケットの読み取りに失敗した位置と、大きすぎるパケットの報告と版の違いの警告の回数の組です。 */
struct FirstPacketParam
{
    const char *name;
    size_t read_size;
    int after_certificate;
    int expected_reports;
    int expected_version_warnings;
    int _pad;
};

void PrintTo(const FirstPacketParam &, std::ostream *);
void PrintTo(const FirstPacketParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", read_size: " << p.read_size << ", after_certificate: " << p.after_certificate
        << ", expected_reports: " << p.expected_reports
        << ", expected_version_warnings: " << p.expected_version_warnings;
}

} // namespace

class potrConnectThreadFirstPacketTest : public TestWithParam<FirstPacketParam>
{
};

// 受け入れた接続の最初のパケットが受信容量を超える場合だけ、大きすぎるパケットとして報告し、版が違う場合は警告して、閉じることの確認
TEST_P(potrConnectThreadFirstPacketTest, only_oversized_first_packet_is_reported)
{
    // Arrange
    const FirstPacketParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int listen_watch_tok = 0;
    int conn_watch_tok = 0;
    int connect_cancel_tok = 0;
    cplat_socket_watch *conn_watch = reinterpret_cast<cplat_socket_watch *>(&conn_watch_tok);
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int accepts = 0;
    int reads = 0;
    potr_packet handshake = {};
    handshake.flags = POTR_FLAG_HANDSHAKE;
    // [状態] - 受信容量が 64 の、証明書方式の TCP_BIDIR の待ち受け側を用意する。
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.service.service_id = 11;
    ctx.service.auth = POTR_AUTH_CERT;
    ctx.n_path = 1;
    ctx.recv_payload_capacity = 64;
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }
    ctx.tcp_listen_sock[0] = static_cast<cplat_socket>(5);
    ctx.tcp_listen_watch[0] = reinterpret_cast<cplat_socket_watch *>(&listen_watch_tok);
    ctx.tcp_connect_cancel[0] = reinterpret_cast<cplat_socket_wait_cancel *>(&connect_cancel_tok);
    // [状態] - cplat_thread_create() から、スレッド本体と引数を記録して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(nullptr), SaveArg<1>(&entry), SaveArg<2>(&entry_arg), Return(CPLAT_OK)));
    // [状態] - cplat_socket_watch_wait_readable_multi() から、1 個目の接続だけを知らせ、その後は停止するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, ctx.tcp_connect_cancel[0], _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                if (accepts == 0)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                }
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_CANCELED;
            });
    // [状態] - cplat_socket_accept() から、接続のソケットに 7 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_accept(_, _, _, _))
        .WillByDefault(
            [&](cplat_socket, cplat_ipv4_endpoint *, cplat_socket *out, cplat_error *)
            {
                accepts++;
                *out = static_cast<cplat_socket>(7);
                return CPLAT_OK;
            });
    // [状態] - cplat_socket_watch_attach() から、conn_watch を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_attach(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(conn_watch), Return(CPLAT_OK)));
    // [状態] - cplat_socket_wait_cancel_signal() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_signal(_, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_socket_close() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_close(_)).WillByDefault(Return());
    // [状態] - cplat_socket_watch_detach() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_detach(_)).WillByDefault(Return());
    // [状態] - thread_connect_peer_allowed() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_peer_allowed(_, _, _)).WillByDefault(Return(1));
    // [状態] - potr_internal_packet_parse() から、HANDSHAKE を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(handshake), Return(POTR_OK)));
    // [状態] - potr_internal_certificate_connect() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_certificate_connect(_, _, _, _, _, _, _)).WillByDefault(Return(POTR_OK));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 受信容量にヘッダーを加えた長さを指定して、最初のパケットを読み取ること。
    // [Pre-Assert手順] - param.after_certificate が真の場合の 1 回目は POTR_OK を返す。それ以外は、読み取れた長さを param.read_size にして POTR_ERR_PROTOCOL を返す。
    EXPECT_CALL(mock_porter, thread_connect_read_first_packet(static_cast<cplat_socket>(7), conn_watch, _, _,
                                                              POTR_PACKET_HEADER_SIZE + 64U, _, _))
        .Times((param.after_certificate != 0) ? 2 : 1)
        .WillRepeatedly(
            [&](cplat_socket, cplat_socket_watch *, cplat_socket_wait_cancel *, uint8_t *, size_t, size_t *len_out,
                cplat_timespan)
            {
                reads++;
                if (param.after_certificate != 0 && reads == 1)
                {
                    *len_out = POTR_PACKET_HEADER_SIZE;
                    return POTR_OK;
                }
                *len_out = param.read_size;
                return POTR_ERR_PROTOCOL;
            });
    // [Pre-Assert確認_異常系] - 大きすぎるパケットの報告を、param.expected_reports 回行うこと。
    EXPECT_CALL(mock_porter, potr_internal_recv_report_oversized(&ctx, 0, NotNull(), nullptr))
        .Times(param.expected_reports);
    // [Pre-Assert確認_異常系] - ほかの出力を、任意の回数行うこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    // [Pre-Assert確認_異常系] - 版が違うことの警告を、param.expected_version_warnings 回出すこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                                   HasSubstr("unsupported protocol version, disconnecting")))
        .Times(param.expected_version_warnings);

    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - 受け入れ処理を準備する。
    ASSERT_NE(nullptr, entry);                                 // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                          // [手順] - 受け入れループを同期実行する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                      // [確認_正常系] - 受け入れ処理の準備に成功すること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.tcp_conn_fd[0]); // [確認_異常系] - 接続を登録しないこと。

    // Cleanup
    potr_internal_connect_thread_stop(&ctx);
}

INSTANTIATE_TEST_SUITE_P(Lengths, potrConnectThreadFirstPacketTest,
                         Values(FirstPacketParam{"oversized", POTR_PACKET_HEADER_SIZE, 0, 1, 0, 0},
                                FirstPacketParam{"other_version", POTR_PACKET_VERSION_PREFIX_SIZE, 0, 0, 1, 0},
                                FirstPacketParam{"oversized_after_certificate", POTR_PACKET_HEADER_SIZE, 1, 1, 0, 0},
                                FirstPacketParam{"other_version_after_certificate", POTR_PACKET_VERSION_PREFIX_SIZE, 1,
                                                 0, 0, 0}),
                         [](const TestParamInfo<FirstPacketParam> &param_info)
                         { return std::string(param_info.param.name); });

namespace
{

/** 最初のパケットの認証の処理の結果と、通信記録に残す値の組です。 */
struct FirstPacketAuthParam
{
    const char *name;
    int auth_result;
    int expected_result;
    uint16_t flags;
    uint8_t padding[6]; // 構造体の末尾を 8 バイト境界にそろえるためのパディング
};

void PrintTo(const FirstPacketAuthParam &, std::ostream *);
void PrintTo(const FirstPacketAuthParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", auth_result: " << p.auth_result << ", expected_result: " << p.expected_result
        << ", flags: " << p.flags;
}

} // namespace

class potrConnectThreadFirstPacketAuthTest : public TestWithParam<FirstPacketAuthParam>
{
};

// 証明書方式で受け入れた接続の最初のパケットの認証と開封の失敗を、メモリの不足は資源の不足、TCP では使わない鍵のパケットは受け取らない種別、それ以外は認証の失敗として、1 件だけ記録して接続を閉じることの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_P(potrConnectThreadFirstPacketAuthTest, authentication_failure_is_recorded_by_cause)
{
    // Arrange
    const FirstPacketAuthParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int listen_watch_tok = 0;
    int conn_watch_tok = 0;
    int connect_cancel_tok = 0;
    cplat_socket_watch *conn_watch = reinterpret_cast<cplat_socket_watch *>(&conn_watch_tok);
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int accepts = 0;
    potr_packet first = {};
    first.service_id = 11;
    first.flags = param.flags;
    // [状態] - 受信容量が 64 で、通信記録を有効にした、証明書方式の TCP_BIDIR の待ち受け側を用意する。
    ctx.service.auth = POTR_AUTH_CERT;
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.service.service_id = 11;
    ctx.n_path = 1;
    ctx.recv_payload_capacity = 64;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }
    ctx.tcp_listen_sock[0] = static_cast<cplat_socket>(5);
    ctx.tcp_listen_watch[0] = reinterpret_cast<cplat_socket_watch *>(&listen_watch_tok);
    ctx.tcp_connect_cancel[0] = reinterpret_cast<cplat_socket_wait_cancel *>(&connect_cancel_tok);
    // [状態] - cplat_thread_create() から、スレッド本体と引数を記録して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(nullptr), SaveArg<1>(&entry), SaveArg<2>(&entry_arg), Return(CPLAT_OK)));
    // [状態] - cplat_socket_watch_wait_readable_multi() から、1 個目の接続だけを知らせ、その後は停止するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, ctx.tcp_connect_cancel[0], _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                if (accepts == 0)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                }
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_CANCELED;
            });
    // [状態] - cplat_socket_accept() から、接続のソケットに 7 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_accept(_, _, _, _))
        .WillByDefault(
            [&](cplat_socket, cplat_ipv4_endpoint *, cplat_socket *out, cplat_error *)
            {
                accepts++;
                *out = static_cast<cplat_socket>(7);
                return CPLAT_OK;
            });
    // [状態] - cplat_socket_watch_attach() から、conn_watch を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_attach(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(conn_watch), Return(CPLAT_OK)));
    // [状態] - cplat_socket_wait_cancel_signal() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_signal(_, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_socket_close() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_close(_)).WillByDefault(Return());
    // [状態] - cplat_socket_watch_detach() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_detach(_)).WillByDefault(Return());
    // [状態] - thread_connect_peer_allowed() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_peer_allowed(_, _, _)).WillByDefault(Return(1));
    // [状態] - thread_connect_read_first_packet() から、ヘッダーだけのパケットを読み取ったことを示す POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_read_first_packet(_, _, _, _, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<5>(static_cast<size_t>(POTR_PACKET_HEADER_SIZE)), Return(POTR_OK)));
    // [状態] - potr_internal_packet_parse() から、フラグが param.flags のパケットを設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(first), Return(POTR_OK)));
    // [状態] - thread_recv_authenticate_packet() から、param.auth_result を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_recv_authenticate_packet(&ctx, _, _, _, 0)).WillByDefault(Return(param.auth_result));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が、param.expected_result を指定して 1 回だけ呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, _, POTR_PACKET_HEADER_SIZE, _, nullptr,
                                                                   param.expected_result))
        .Times(1);

    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - 受け入れ処理を準備する。
    ASSERT_NE(nullptr, entry);                                 // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                          // [手順] - 受け入れループを同期実行する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                      // [確認_正常系] - 受け入れ処理の準備に成功すること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.tcp_conn_fd[0]); // [確認_異常系] - 接続を登録しないこと。

    // Cleanup
    potr_internal_connect_thread_stop(&ctx);
}

INSTANTIATE_TEST_SUITE_P(
    Causes, potrConnectThreadFirstPacketAuthTest,
    Values(
        FirstPacketAuthParam{"out_of_memory", POTR_ERR_OUT_OF_MEMORY, POTR_TRACE_DISCARD_RESOURCE, POTR_FLAG_PING, {}},
        FirstPacketAuthParam{
            "authentication", POTR_ERR_PROTOCOL, POTR_TRACE_DISCARD_AUTHENTICATION, POTR_FLAG_PING, {}},
        FirstPacketAuthParam{
            "unused_key", POTR_ERR_PROTOCOL, POTR_TRACE_DISCARD_MALFORMED, POTR_FLAG_KEY | POTR_FLAG_ENCRYPTED, {}}),
    [](const TestParamInfo<FirstPacketAuthParam> &param_info) { return std::string(param_info.param.name); });

namespace
{

/** 最初のパケットを読み取った後に失敗する処理です。 */
enum class FirstPacketFailure
{
    kClock,         /* 時計の読み取り */
    kPublish,       /* 接続の登録 */
    kStart,         /* スレッドの開始 (受信スレッドは最初のパケットを処理していない) */
    kStartAfterRecv /* スレッドの開始 (受信スレッドは最初のパケットを処理し、記録した) */
};

/** 最初のパケットを読み取った後の失敗と、スレッドの開始を試みる回数、このスレッドが残す記録の件数の組です。 */
struct FirstPacketFailureParam
{
    const char *name;
    FirstPacketFailure failure;
    int expected_starts;
    int expected_records;
    int padding; /* 構造体の末尾を 8 バイト境界にそろえるためのパディング */
};

void PrintTo(const FirstPacketFailureParam &, std::ostream *);
void PrintTo(const FirstPacketFailureParam &p, std::ostream *os)
{
    *os << "name: " << p.name << ", expected_starts: " << p.expected_starts
        << ", expected_records: " << p.expected_records;
}

} // namespace

class potrConnectThreadFirstPacketFailureTest : public TestWithParam<FirstPacketFailureParam>
{
};

// 最初のパケットを読み取った後に、時計の読み取り、接続の登録、スレッドの開始に失敗した場合に、受信スレッドが記録していなければ、資源の不足として 1 件だけ記録することの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST_P(potrConnectThreadFirstPacketFailureTest, unhandled_first_packet_is_recorded_as_resource)
{
    // Arrange
    const FirstPacketFailureParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int listen_watch_tok = 0;
    int conn_watch_tok = 0;
    int connect_cancel_tok = 0;
    cplat_socket_watch *conn_watch = reinterpret_cast<cplat_socket_watch *>(&conn_watch_tok);
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int conn_cancel_tok = 0;
    int accepts = 0;
    potr_packet first = {};
    first.service_id = 11;
    first.flags = POTR_FLAG_PING;
    // [状態] - 受信容量が 64 で、通信記録を有効にした TCP_BIDIR の待ち受け側を用意する。
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.service.service_id = 11;
    ctx.n_path = 1;
    ctx.recv_payload_capacity = 64;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }
    ctx.tcp_listen_sock[0] = static_cast<cplat_socket>(5);
    ctx.tcp_listen_watch[0] = reinterpret_cast<cplat_socket_watch *>(&listen_watch_tok);
    ctx.tcp_connect_cancel[0] = reinterpret_cast<cplat_socket_wait_cancel *>(&connect_cancel_tok);
    // [状態] - cplat_thread_create() から、スレッド本体と引数を記録して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(nullptr), SaveArg<1>(&entry), SaveArg<2>(&entry_arg), Return(CPLAT_OK)));
    // [状態] - cplat_socket_watch_wait_readable_multi() から、1 個目の接続だけを知らせ、その後は停止するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, ctx.tcp_connect_cancel[0], _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                if (accepts == 0)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                }
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_CANCELED;
            });
    // [状態] - cplat_socket_accept() から、接続のソケットに 7 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_accept(_, _, _, _))
        .WillByDefault(
            [&](cplat_socket, cplat_ipv4_endpoint *, cplat_socket *out, cplat_error *)
            {
                accepts++;
                *out = static_cast<cplat_socket>(7);
                return CPLAT_OK;
            });
    // [状態] - cplat_socket_watch_attach() から、conn_watch を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_attach(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(conn_watch), Return(CPLAT_OK)));
    // [状態] - cplat_socket_wait_cancel_signal() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_signal(_, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_socket_close() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_close(_)).WillByDefault(Return());
    // [状態] - cplat_socket_watch_detach() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_detach(_)).WillByDefault(Return());
    // [状態] - thread_connect_peer_allowed() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_peer_allowed(_, _, _)).WillByDefault(Return(1));
    // [状態] - thread_connect_read_first_packet() から、ヘッダーだけのパケットを読み取ったことを示す POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_read_first_packet(_, _, _, _, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<5>(static_cast<size_t>(POTR_PACKET_HEADER_SIZE)), Return(POTR_OK)));
    // [状態] - potr_internal_packet_parse() から、PING を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(first), Return(POTR_OK)));
    // [状態] - thread_connect_session_compare() から TCP_SESSION_NEW を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_session_compare(_, _)).WillByDefault(Return(TCP_SESSION_NEW));
    // [状態] - cplat_socket_wait_cancel_create() から、conn_cancel_tok を設定して、param.failure が kPublish の場合は CPLAT_ERR_OUT_OF_MEMORY、それ以外は CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_create(_, _))
        .WillByDefault(
            [&](cplat_socket_wait_cancel **out, cplat_error *)
            {
                *out = reinterpret_cast<cplat_socket_wait_cancel *>(&conn_cancel_tok);
                if (param.failure == FirstPacketFailure::kPublish)
                {
                    *out = nullptr;
                    return CPLAT_ERR_OUT_OF_MEMORY;
                }
                return CPLAT_OK;
            });
    // [状態] - potr_internal_result_from_socket_result() から POTR_ERR_OUT_OF_MEMORY を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_result_from_socket_result(_, _)).WillByDefault(Return(POTR_ERR_OUT_OF_MEMORY));
    // [状態] - cplat_socket_wait_cancel_dispose() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_dispose(_)).WillByDefault(Return());
    if (param.failure == FirstPacketFailure::kClock)
    {
        // [状態] - param.failure が kClock の場合に、cplat_monotonic_time_now() から CPLAT_ERR_UNKNOWN を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_monotonic_time_now(_)).WillByDefault(Return(CPLAT_ERR_UNKNOWN));
    }
    // Pre-Assert
    // [Pre-Assert確認_異常系] - potr_internal_start_connected_threads() が、param.expected_starts 回呼び出されること。
    // [Pre-Assert手順] - param.failure が kStartAfterRecv の場合は最初のパケットを処理済みにして、POTR_ERR_IO を返す。
    EXPECT_CALL(mock_porter, potr_internal_start_connected_threads(&ctx, 0, _, _))
        .Times(param.expected_starts)
        .WillRepeatedly(
            [&](potr_context *context, int, uint64_t, const potr_internal_connected_threads_ops *)
            {
                if (param.failure == FirstPacketFailure::kStartAfterRecv)
                {
                    context->tcp_first_pkt_len[0] = 0U;
                }
                return POTR_ERR_IO;
            });
    // [Pre-Assert確認_異常系] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が、最初のパケットと資源の不足を指定して param.expected_records 回だけ呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(&ctx, 0, _, POTR_PACKET_HEADER_SIZE,
                                                                   Field(&potr_packet::flags, POTR_FLAG_PING), nullptr,
                                                                   static_cast<int>(POTR_TRACE_DISCARD_RESOURCE)))
        .Times(param.expected_records);

    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - 受け入れ処理を準備する。
    ASSERT_NE(nullptr, entry);                                 // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                          // [手順] - 受け入れループを同期実行する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);          // [確認_正常系] - 受け入れ処理の準備に成功すること。
    EXPECT_EQ(0U, ctx.tcp_first_pkt_len[0]); // [確認_異常系] - 先読みしたパケットが残っていないこと。

    // Cleanup
    potr_internal_connect_thread_stop(&ctx);
}

INSTANTIATE_TEST_SUITE_P(Failures, potrConnectThreadFirstPacketFailureTest,
                         Values(FirstPacketFailureParam{"clock", FirstPacketFailure::kClock, 0, 1, 0},
                                FirstPacketFailureParam{"publish", FirstPacketFailure::kPublish, 0, 1, 0},
                                FirstPacketFailureParam{"start", FirstPacketFailure::kStart, 1, 1, 0},
                                FirstPacketFailureParam{"start_after_recv", FirstPacketFailure::kStartAfterRecv, 1, 0,
                                                        0}),
                         [](const TestParamInfo<FirstPacketFailureParam> &param_info)
                         { return std::string(param_info.param.name); });

// 受け入れた接続の最初のパケットのサービス ID が違う場合に、認証の処理へ渡さずに、サービス ID の違いとして 1 件だけ記録し、接続を登録せずに閉じることの確認
// potr-req: id=POTR-TRACE-FUNC-028; uuid=95a81258-0c58-49c6-a589-7255b98c5a4c
TEST(potrConnectThreadTest, first_packet_of_other_service_is_recorded_once)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int listen_watch_tok = 0;
    int conn_watch_tok = 0;
    int connect_cancel_tok = 0;
    cplat_socket_watch *conn_watch = reinterpret_cast<cplat_socket_watch *>(&conn_watch_tok);
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
    int accepts = 0;
    potr_packet first = {};
    first.service_id = 12;
    first.flags = POTR_FLAG_PING;
    // [状態] - 受信容量が 64 で、通信記録を有効にした、サービス ID が 11 の TCP_BIDIR の待ち受け側を用意する。
    ctx.role = POTR_ROLE_RECEIVER;
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.service.service_id = 11;
    ctx.n_path = 1;
    ctx.recv_payload_capacity = 64;
    ctx.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&ctx);
    for (int i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        ctx.sock[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
        ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
    }
    ctx.tcp_listen_sock[0] = static_cast<cplat_socket>(5);
    ctx.tcp_listen_watch[0] = reinterpret_cast<cplat_socket_watch *>(&listen_watch_tok);
    ctx.tcp_connect_cancel[0] = reinterpret_cast<cplat_socket_wait_cancel *>(&connect_cancel_tok);
    // [状態] - cplat_thread_create() から、スレッド本体と引数を記録して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(nullptr), SaveArg<1>(&entry), SaveArg<2>(&entry_arg), Return(CPLAT_OK)));
    // [状態] - cplat_socket_watch_wait_readable_multi() から、1 個目の接続だけを知らせ、その後は停止するように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, ctx.tcp_connect_cancel[0], _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                if (accepts == 0)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                }
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_CANCELED;
            });
    // [状態] - cplat_socket_accept() から、接続のソケットに 7 を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_accept(_, _, _, _))
        .WillByDefault(
            [&](cplat_socket, cplat_ipv4_endpoint *, cplat_socket *out, cplat_error *)
            {
                accepts++;
                *out = static_cast<cplat_socket>(7);
                return CPLAT_OK;
            });
    // [状態] - cplat_socket_watch_attach() から、conn_watch を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_attach(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(conn_watch), Return(CPLAT_OK)));
    // [状態] - cplat_socket_wait_cancel_signal() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_wait_cancel_signal(_, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - cplat_socket_close() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_close(_)).WillByDefault(Return());
    // [状態] - cplat_socket_watch_detach() が何もしないように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_detach(_)).WillByDefault(Return());
    // [状態] - thread_connect_peer_allowed() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_peer_allowed(_, _, _)).WillByDefault(Return(1));
    // [状態] - thread_connect_read_first_packet() から、ヘッダーだけのパケットを読み取ったことを示す POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_read_first_packet(_, _, _, _, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<5>(static_cast<size_t>(POTR_PACKET_HEADER_SIZE)), Return(POTR_OK)));
    // [状態] - potr_internal_packet_parse() から、サービス ID が 12 の PING を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(first), Return(POTR_OK)));

    // Pre-Assert
    // [Pre-Assert確認_異常系] - 認証の処理の thread_recv_authenticate_packet() が呼び出されないこと。
    EXPECT_CALL(mock_porter, thread_recv_authenticate_packet(_, _, _, _, _)).Times(0);
    // [Pre-Assert確認_異常系] - 接続のソケット 7 を 1 回閉じること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(7))).Times(1);
    // [Pre-Assert確認_異常系] - ほかの結果を指定した potr_internal_trace_point_record_recv() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(_, _, _, _, _, _, _)).Times(0);
    // [Pre-Assert確認_異常系] - potr_internal_trace_point_record_recv() が、サービス ID の違いを指定して 1 回だけ呼び出されること。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_recv(
                                 &ctx, 0, _, POTR_PACKET_HEADER_SIZE, Field(&potr_packet::flags, POTR_FLAG_PING),
                                 nullptr, static_cast<int>(POTR_TRACE_DISCARD_SERVICE_MISMATCH)))
        .Times(1);

    // Act
    int actual_ret = potr_internal_connect_thread_start(&ctx); // [手順] - 受け入れ処理を準備する。
    ASSERT_NE(nullptr, entry);                                 // [状態確認] - スレッド本体を捕捉できたこと。
    entry(entry_arg);                                          // [手順] - 受け入れループを同期実行する。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                      // [確認_正常系] - 受け入れ処理の準備に成功すること。
    EXPECT_EQ(CPLAT_INVALID_SOCKET, ctx.tcp_conn_fd[0]); // [確認_異常系] - 接続を登録しないこと。

    // Cleanup
    potr_internal_connect_thread_stop(&ctx);
}

// 接続の終わりと始まりの確認用 fixture。接続管理スレッドの本体を捕捉し、同じスレッドで実行する。
class potrConnectThreadConnectionTest : public Test
{
  protected:
    // [サブ手順 名前=potrConnectThreadConnectionTest.SetUp]
    void SetUp() override
    {
        memset(&ctx, 0, sizeof(ctx));
        ctx.service.type = POTR_TYPE_TCP_BIDIR; // [状態] - 2 経路の TCP_BIDIR のサービスを用意する。
        ctx.service.service_id = 21;
        ctx.service.reconnect_interval.control = POTR_TIME_CONTROL_VALUE;
        ctx.service.reconnect_interval.value = connect_test_timespan(1);
        ctx.n_path = 2;
        ctx.global.max_payload = 64;
        ctx.recv_payload_capacity = 64;
        for (int i = 0; i < (int)POTR_MAX_PATH; i++)
        {
            ctx.sock[i] = CPLAT_INVALID_SOCKET;
            ctx.tcp_conn_fd[i] = CPLAT_INVALID_SOCKET;
            ctx.tcp_listen_sock[i] = CPLAT_INVALID_SOCKET;
        }
        ctx.tcp_recv_mutex = reinterpret_cast<cplat_local_lock *>(&tokens[0]);
        ctx.send_window_mutex = reinterpret_cast<cplat_local_lock *>(&tokens[1]);
        ctx.tcp_connect_cancel[0] = reinterpret_cast<cplat_socket_wait_cancel *>(&tokens[2]);
        ctx.tcp_listen_sock[0] = static_cast<cplat_socket>(5);
        ctx.tcp_listen_watch[0] = reinterpret_cast<cplat_socket_watch *>(&tokens[3]);
        ctx.tcp_state_mutex = reinterpret_cast<cplat_local_lock *>(&tokens[6]);
        ctx.tcp_ended_cv = reinterpret_cast<cplat_condvar *>(&tokens[7]);
        ctx.tcp_lifecycle_mutex[1] = reinterpret_cast<cplat_local_lock *>(&tokens[8]);
        // [状態] - cplat_local_lock_lock() から、保持の数を 1 増やして CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
            .WillByDefault(
                [this](cplat_local_lock *lock, cplat_timespan)
                {
                    held[lock]++;
                    return CPLAT_OK;
                });
        // [状態] - cplat_local_lock_unlock() から、保持の数を 1 減らして戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_local_lock_unlock(_)).WillByDefault([this](cplat_local_lock *lock) { held[lock]--; });
        // [状態] - cplat_thread_create() から、最初の呼び出しだけスレッド関数と引数を entry と entry_arg に記録し、CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_thread_create(_, _, _))
            .WillByDefault(
                [this](cplat_thread **out, cplat_thread_fn fn, void *arg)
                {
                    *out = nullptr;
                    if (entry == nullptr)
                    {
                        entry = fn;
                        entry_arg = arg;
                    }
                    return CPLAT_OK;
                });
        // [状態] - cplat_monotonic_time_now() から、出力引数に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(DoAll(SetArgPointee<0>(cplat_monotonic_time{1, 0}), Return(CPLAT_OK)));
        // [状態] - cplat_socket_wait_cancel_create() から、トークンを出力して CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_wait_cancel_create(_, _))
            .WillByDefault(
                DoAll(SetArgPointee<0>(reinterpret_cast<cplat_socket_wait_cancel *>(&tokens[4])), Return(CPLAT_OK)));
        // [状態] - cplat_socket_wait_cancel_signal() から CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_wait_cancel_signal(_, _)).WillByDefault(Return(CPLAT_OK));
        // [状態] - cplat_socket_wait_cancel_dispose() から戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_wait_cancel_dispose(_)).WillByDefault(Return());
        // [状態] - cplat_socket_watch_detach() から戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_watch_detach(_)).WillByDefault(Return());
        // [状態] - cplat_socket_close() から戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_socket_close(_)).WillByDefault(Return());
        // [状態] - cplat_condvar_wait() から CPLAT_ERR_TIMEOUT を返すように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_condvar_wait(_, _, _)).WillByDefault(Return(CPLAT_ERR_TIMEOUT));
        // [状態] - cplat_condvar_broadcast() から戻るように既定動作を設定する。
        ON_CALL(mock_cplat, cplat_condvar_broadcast(_)).WillByDefault(Return());
        // [状態] - potr_internal_certificate_connect() から POTR_OK を返すように既定動作を設定する。
        ON_CALL(mock_porter, potr_internal_certificate_connect(_, _, _, _, _, _, _)).WillByDefault(Return(POTR_OK));
    }
    // [サブ手順終了]

    // [サブ手順 名前=potrConnectThreadConnectionTest.runPath0]
    void runPath0()
    {
        // [手順] - 接続管理処理を準備する。
        // [状態確認] - potr_internal_connect_thread_start() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_connect_thread_start(&ctx));
        ASSERT_NE(nullptr, entry); // [状態確認] - スレッド本体を捕捉できたこと。
        entry(entry_arg);          // [手順] - 経路 0 の接続管理を同じスレッドで実行する。
        potr_internal_connect_thread_stop(&ctx);
    }
    // [サブ手順終了]

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx;
    std::map<cplat_local_lock *, int> held; /* 排他ごとの、保持している数 */
    int tokens[10] = {};
    cplat_thread_fn entry = nullptr;
    void *entry_arg = nullptr;
};

// 最後の経路が切れたときに、次の接続の準備と公開を止めるロックの下で、接続の番号を増やし、届いたことを確かめていないデータを未達として記録することの確認
// [サブ手順参照 名前=potrConnectThreadConnectionTest.SetUp]
TEST_F(potrConnectThreadConnectionTest, last_path_drop_records_undelivered_before_next_connection)
{
    // Arrange
    int connects = 0;
    int recv_lock_at_end = -1;
    int window_lock_at_end = -1;
    int active_paths_at_end = -1;
    std::vector<int> recv_lock_at_key_establishment;
    std::vector<uint64_t> number_at_key_establishment;
    int undelivered_at_second = -1;
    int unconfirmed_at_second = -1;
    uint32_t next_seq_at_second = 99U;
    ctx.role = POTR_ROLE_SENDER;
    // [状態] - thread_connect_with_timeout() から、2 回目までは接続済みソケットを返し、3 回目は接続管理を終えるように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_with_timeout(_, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, cplat_socket_wait_cancel *, cplat_socket_watch **watch_out) -> cplat_socket
            {
                connects++;
                if (connects <= 2)
                {
                    *watch_out = reinterpret_cast<cplat_socket_watch *>(&tokens[5]);
                    return static_cast<cplat_socket>(7);
                }
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_INVALID_SOCKET;
            });
    // [状態] - potr_internal_certificate_connect() から、tcp_recv_mutex の保持の数と接続の番号を残して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_certificate_connect(_, _, _, _, _, _, _))
        .WillByDefault(
            [&](potr_context *, cplat_socket, cplat_socket_watch *, cplat_socket_wait_cancel *, int,
                const potr_packet *, const uint8_t *)
            {
                recv_lock_at_key_establishment.push_back(held[ctx.tcp_recv_mutex]);
                number_at_key_establishment.push_back(ctx.tcp_connection_number);
                return POTR_OK;
            });
    // [状態] - potr_internal_start_connected_threads() から、1 回目は DATA を送った状態にし、2 回目はその時点の記録を残して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_start_connected_threads(_, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, uint64_t, const potr_internal_connected_threads_ops *)
            {
                if (connects == 1)
                {
                    ctx.tcp_has_unconfirmed = 1;
                    ctx.send_has_data = 1;
                    ctx.send_window.next_seq = 10U;
                }
                else
                {
                    undelivered_at_second = cplat_atomic_load_i32(&ctx.has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE);
                    unconfirmed_at_second = ctx.tcp_has_unconfirmed;
                    next_seq_at_second = ctx.send_window.next_seq;
                }
                return POTR_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - ほかの出力を、任意の回数行うこと。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, _, _, _)).Times(AnyNumber());
    // [Pre-Assert確認_異常系] - 1 回目の接続の終わりに、届いたことを確かめていないデータがあったことを示す WARNING を 1 回出力すること。
    EXPECT_CALL(mock_cplat, cplat_tracer_writef_at(_, CPLAT_TRACE_LEVEL_WARNING, nullptr,
                                                   HasSubstr("TCP connection lost with unconfirmed data")))
        .Times(1);
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_end_connection() が、接続の終わりごとに 1 回、合計 2 回呼び出されること。
    // [Pre-Assert手順] - potr_internal_send_queue_end_connection() から、排他の保持の数と有効な経路の数を残して戻る。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_end_connection(&ctx.send_queue))
        .Times(2)
        .WillRepeatedly(
            [&](potr_internal_send_queue *)
            {
                recv_lock_at_end = held[ctx.tcp_recv_mutex];
                window_lock_at_end = held[ctx.send_window_mutex];
                active_paths_at_end = cplat_atomic_load_i32(&ctx.tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE);
            });

    // Act
    runPath0(); // [サブ手順参照 名前=potrConnectThreadConnectionTest.runPath0]

    // Assert
    // [確認_正常系] - 接続の終わりの処理が、tcp_recv_mutex を保持して行われること。
    EXPECT_EQ(1, recv_lock_at_end);
    // [確認_正常系] - 接続の終わりの処理が、send_window_mutex を保持して行われること。
    EXPECT_EQ(1, window_lock_at_end);
    // [確認_正常系] - 有効な経路の数を 0 にするのと同じ区間で行われること。
    EXPECT_EQ(0, active_paths_at_end);
    // [確認_正常系] - 鍵の確立が、2 回とも tcp_recv_mutex を保持して行われること。(接続の終わりの処理と重ならないことの確認)
    EXPECT_EQ((std::vector<int>{1, 1}), recv_lock_at_key_establishment);
    // [確認_正常系] - 2 回目の鍵の確立が、接続の番号が 1 増えた後に始まること。
    EXPECT_EQ((std::vector<uint64_t>{0U, 1U}), number_at_key_establishment);
    EXPECT_EQ(1, undelivered_at_second); // [確認_異常系] - 次の接続の開始時に、未達の記録が 1 であること。
    EXPECT_EQ(0, unconfirmed_at_second); // [確認_正常系] - 次の接続の開始時に、確かめる対象の記録が 0 であること。
    EXPECT_EQ(0U, next_seq_at_second);   // [確認_正常系] - 次の接続の開始時に、送信の番号が 0 であること。
}

// ほかの経路が残っている間は、1 経路が切れても、接続の番号と、届いたことを確かめる対象の記録を変えないことの確認
// [サブ手順参照 名前=potrConnectThreadConnectionTest.SetUp]
TEST_F(potrConnectThreadConnectionTest, dropping_one_of_two_paths_keeps_connection)
{
    // Arrange
    ctx.role = POTR_ROLE_SENDER;
    // [状態] - ほかの 1 経路が有効で、届いたことを確かめていないデータがあるものとする。
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.tcp_conn_generation[1] = 5U;
    ctx.tcp_has_unconfirmed = 1;
    ctx.tcp_connection_number = 3U;
    // [状態] - thread_connect_with_timeout() から、接続済みソケットを返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_with_timeout(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(reinterpret_cast<cplat_socket_watch *>(&tokens[5])),
                             Return(static_cast<cplat_socket>(7))));
    // [状態] - potr_internal_start_connected_threads() から、接続管理を 1 回で終えるように設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_start_connected_threads(_, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, uint64_t, const potr_internal_connected_threads_ops *)
            {
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return POTR_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_send_queue_end_connection() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_send_queue_end_connection(_)).Times(0);

    // Act
    runPath0(); // [サブ手順参照 名前=potrConnectThreadConnectionTest.runPath0]

    // Assert
    // [確認_正常系] - 有効な経路の数が 1 に戻ること。
    EXPECT_EQ(1, cplat_atomic_load_i32(&ctx.tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE));
    EXPECT_EQ(3U, ctx.tcp_connection_number); // [確認_正常系] - 接続の番号が変わらないこと。
    EXPECT_EQ(1, ctx.tcp_has_unconfirmed);    // [確認_正常系] - 確かめる対象の記録が残ること。
    // [確認_正常系] - 未達を記録しないこと。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE));
}

// 閉じる途中の経路だけが残っている間は、新しい経路を前の接続へ加えず、接続の終わりが確定してから公開することの確認
// [サブ手順参照 名前=potrConnectThreadConnectionTest.SetUp]
TEST_F(potrConnectThreadConnectionTest, new_path_waits_until_ending_connection_is_over)
{
    // Arrange
    int waits = 0;
    int recv_lock_at_wait = -1;
    int active_paths_at_publish = -1;
    ctx.role = POTR_ROLE_SENDER;
    // [状態] - ほかの 1 経路が、閉じる途中で残っているものとする。
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.tcp_conn_generation[1] = 5U;
    ctx.tcp_conn_closing[1] = 1;
    // [状態] - cplat_condvar_wait() から、接続の終わりの待機では、tcp_recv_mutex の保持の数を残し、残りの経路の終わりを再現して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_wait(ctx.tcp_ended_cv, ctx.tcp_state_mutex, _))
        .WillByDefault(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                waits++;
                recv_lock_at_wait = held[ctx.tcp_recv_mutex];
                ctx.tcp_conn_generation[1] = 0U;
                ctx.tcp_conn_closing[1] = 0;
                cplat_atomic_store_i32(&ctx.tcp_active_paths, 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_OK;
            });
    // [状態] - thread_connect_with_timeout() から、接続済みソケットを返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_with_timeout(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(reinterpret_cast<cplat_socket_watch *>(&tokens[5])),
                             Return(static_cast<cplat_socket>(7))));
    // [状態] - potr_internal_start_connected_threads() から、有効な経路の数を残し、接続管理を 1 回で終えるように設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_start_connected_threads(_, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, uint64_t, const potr_internal_connected_threads_ops *)
            {
                active_paths_at_publish = cplat_atomic_load_i32(&ctx.tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE);
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return POTR_OK;
            });

    // Pre-Assert

    // Act
    runPath0(); // [サブ手順参照 名前=potrConnectThreadConnectionTest.runPath0]

    // Assert
    EXPECT_EQ(1, waits); // [確認_正常系] - 接続の終わりを 1 回待つこと。
    // [確認_正常系] - 待つ間に tcp_recv_mutex を保持しないこと。(接続の終わりの処理が進めることの確認)
    EXPECT_EQ(0, recv_lock_at_wait);
    // [確認_正常系] - 公開した時点の有効な経路が、新しい経路の 1 本だけであること。
    EXPECT_EQ(1, active_paths_at_publish);
}

// 接続の終わりを待つ間に閉じる処理が始まると、待っていた経路を加えず、有効な経路の数を 0 のまま保つことの確認
// (閉じる処理は、有効な経路の数が 0 であることを、FIN_ACK の待機を終える条件にしている)
// [サブ手順参照 名前=potrConnectThreadConnectionTest.SetUp]
TEST_F(potrConnectThreadConnectionTest, waiting_path_is_not_added_after_close_started)
{
    // Arrange
    int waits = 0;
    ctx.role = POTR_ROLE_SENDER;
    // [状態] - ほかの 1 経路が、閉じる途中で残っているものとする。
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 1, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.tcp_conn_generation[1] = 5U;
    ctx.tcp_conn_closing[1] = 1;
    // [状態] - cplat_condvar_wait() から、接続の終わりの待機では、閉じる処理の開始と、残りの経路の終わりを順に再現して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_wait(ctx.tcp_ended_cv, ctx.tcp_state_mutex, _))
        .WillByDefault(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                waits++;
                cplat_atomic_store_i32(&ctx.tcp_publish_stopped, 1, CPLAT_MEMORY_ORDER_RELEASE);
                ctx.tcp_conn_generation[1] = 0U;
                ctx.tcp_conn_closing[1] = 0;
                cplat_atomic_store_i32(&ctx.tcp_active_paths, 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_OK;
            });
    // [状態] - cplat_condvar_wait() から、接続の終わり以外の待機では、閉じる処理による接続管理の停止を再現して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_wait(Ne(ctx.tcp_ended_cv), ctx.tcp_state_mutex, _))
        .WillByDefault(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_OK;
            });
    // [状態] - thread_connect_with_timeout() から、接続済みソケットを返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_with_timeout(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(reinterpret_cast<cplat_socket_watch *>(&tokens[5])),
                             Return(static_cast<cplat_socket>(7))));
    // [状態] - potr_internal_start_connected_threads() から、接続管理を 1 回で終えるように設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_start_connected_threads(_, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, uint64_t, const potr_internal_connected_threads_ops *)
            {
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return POTR_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 待っていた経路の通信スレッドを開始しないこと。
    EXPECT_CALL(mock_porter, potr_internal_start_connected_threads(_, _, _, _)).Times(0);
    // [Pre-Assert確認_正常系] - 待っていた経路のソケット 7 を 1 回閉じること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(7))).Times(1);

    // Act
    runPath0(); // [サブ手順参照 名前=potrConnectThreadConnectionTest.runPath0]

    // Assert
    EXPECT_EQ(1, waits); // [確認_正常系] - 接続の終わりを 1 回待つこと。
    // [確認_正常系] - 有効な経路の数が 0 のままであること。
    EXPECT_EQ(0, cplat_atomic_load_i32(&ctx.tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE));
}

/* 役割と、通信スレッドを開始した結果の組。 */
struct drain_order_case
{
    const char *name;
    potr_role role;
    int start_result;
};

void PrintTo(const drain_order_case &, std::ostream *);
void PrintTo(const drain_order_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", role: " << static_cast<int>(p.role) << ", start_result: " << p.start_result;
}

class potrConnectThreadDrainTest : public potrConnectThreadConnectionTest, public WithParamInterface<drain_order_case>
{
};

// 接続が終わったときに、接続の終わりを確定した後に、ロックを保持せずに、相手が閉じるまで読む処理を 1 回呼び出すことの確認
// (待っている送信の結果と切断の通知を、相手が閉じるまで遅らせないことの確認)
// [サブ手順参照 名前=potrConnectThreadConnectionTest.SetUp 回数=PARAM]
TEST_P(potrConnectThreadDrainTest, drains_after_connection_end_without_locks)
{
    // Arrange
    const drain_order_case param = GetParam();
    int accepts = 0;
    int held_at_drain = -1;
    int active_paths_at_drain = -1;
    potr_packet first_pkt = {};
    ctx.role = param.role;
    first_pkt.service_id = 21;
    first_pkt.session_id = 100U;
    first_pkt.flags = POTR_FLAG_PING;

    // [状態] - thread_connect_with_timeout() から、接続済みソケットを返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_with_timeout(_, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<3>(reinterpret_cast<cplat_socket_watch *>(&tokens[5])),
                             Return(static_cast<cplat_socket>(7))));

    // [状態] - cplat_socket_watch_wait_readable_multi() から、1 回目は受信可能とし、2 回目は接続管理を終えるように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                if (accepts == 0)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                }
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_CANCELED;
            });

    // [状態] - cplat_socket_accept() から、回数を数え、ソケットに 7 を出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_accept(_, _, _, _))
        .WillByDefault(
            [&](cplat_socket, cplat_ipv4_endpoint *peer, cplat_socket *out, cplat_error *)
            {
                accepts++;
                peer->address = 1;
                peer->port = 1;
                *out = static_cast<cplat_socket>(7);
                return CPLAT_OK;
            });

    // [状態] - cplat_socket_watch_attach() から、トークンを出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_attach(static_cast<cplat_socket>(7), _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(reinterpret_cast<cplat_socket_watch *>(&tokens[5])), Return(CPLAT_OK)));

    // [状態] - cplat_socket_set_nodelay() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_nodelay(_, _, _)).WillByDefault(Return(CPLAT_OK));

    // [状態] - thread_connect_peer_allowed() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_peer_allowed(_, _, _)).WillByDefault(Return(1));

    // [状態] - thread_connect_read_first_packet() から、ヘッダーだけのパケットを読み取った結果を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_read_first_packet(_, _, _, _, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<5>(POTR_PACKET_HEADER_SIZE), Return(POTR_OK)));

    // [状態] - potr_internal_packet_parse() から、first_pkt を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(first_pkt), Return(POTR_OK)));

    // [状態] - thread_connect_session_compare() から TCP_SESSION_NEW を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_session_compare(_, _)).WillByDefault(Return(TCP_SESSION_NEW));

    // [状態] - potr_internal_start_connected_threads() から、接続管理を 1 回で終えるように設定して param.start_result を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_start_connected_threads(_, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, uint64_t, const potr_internal_connected_threads_ops *)
            {
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return param.start_result;
            });

    // Pre-Assert
    {
        InSequence sequence;

        // [Pre-Assert確認_正常系 回数=PARAM] - 通信スレッドを開始できた場合だけ、potr_internal_tcp_conn_release() が 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_tcp_conn_release(&ctx, 0, _))
            .Times((param.start_result == POTR_OK) ? 1 : 0);

        // [Pre-Assert確認_正常系 回数=PARAM] - 次に、接続の終わりの potr_internal_send_queue_end_connection() が 1 回呼び出されること。
        EXPECT_CALL(mock_porter, potr_internal_send_queue_end_connection(&ctx.send_queue)).Times(1);

        // [Pre-Assert確認_正常系 回数=PARAM] - 最後に、potr_internal_tcp_conn_drain() が、経路 0 を指定して 1 回呼び出されること。
        // [Pre-Assert手順] - potr_internal_tcp_conn_drain() から、保持しているロックの数と、有効な経路の数を残して戻る。
        EXPECT_CALL(mock_porter, potr_internal_tcp_conn_drain(&ctx, 0))
            .WillOnce(
                [&](potr_context *, int)
                {
                    held_at_drain = 0;
                    for (const auto &entry_of_lock : held)
                    {
                        held_at_drain += entry_of_lock.second;
                    }
                    active_paths_at_drain = cplat_atomic_load_i32(&ctx.tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE);
                });
    }

    // Act
    runPath0(); // [サブ手順参照 名前=potrConnectThreadConnectionTest.runPath0 回数=PARAM]

    // Assert
    EXPECT_EQ(0, held_at_drain); // [確認_正常系 回数=PARAM] - 読む時点で、ロックを保持していないこと。

    // [確認_正常系 回数=PARAM] - 読む時点で、有効な経路の数が 0 であること。
    EXPECT_EQ(0, active_paths_at_drain);
}

INSTANTIATE_TEST_SUITE_P(, potrConnectThreadDrainTest,
                         Values(drain_order_case{"sender_disconnected", POTR_ROLE_SENDER, POTR_OK},
                                drain_order_case{"sender_start_failed", POTR_ROLE_SENDER, POTR_ERR_IO},
                                drain_order_case{"receiver_disconnected", POTR_ROLE_RECEIVER, POTR_OK},
                                drain_order_case{"receiver_start_failed", POTR_ROLE_RECEIVER, POTR_ERR_IO}),
                         [](const TestParamInfo<drain_order_case> &param_info)
                         { return std::string(param_info.param.name); });

/* 受け付けた接続の最初のパケットと、ほかの経路の状態ごとの、受け入れるかどうかと送信側の記録。 */
struct accepted_connection_case
{
    const char *name;
    uint16_t flags;
    uint16_t is_ending; /* 有効な経路が閉じる途中の場合は 1 */
    uint32_t seq_num;
    int active_paths;
    int session_result;
    int expected_published;
    int expected_undelivered;   /* 受け入れた時点の、前の接続の未達の記録 */
    int expected_start_checked; /* 受け入れた時点の、0 番から始まったことを確かめた記録 */
    int _pad;
};

void PrintTo(const accepted_connection_case &, std::ostream *);
void PrintTo(const accepted_connection_case &p, std::ostream *os)
{
    *os << "name: \"" << p.name << "\", flags: " << p.flags << ", seq_num: " << p.seq_num
        << ", active_paths: " << p.active_paths << ", is_ending: " << p.is_ending
        << ", session_result: " << p.session_result << ", expected_published: " << p.expected_published
        << ", expected_undelivered: " << p.expected_undelivered
        << ", expected_start_checked: " << p.expected_start_checked;
}

class potrConnectThreadAcceptedTest : public potrConnectThreadConnectionTest,
                                      public WithParamInterface<accepted_connection_case>
{
};

// 有効な経路がないときに途中の番号から始まる接続を閉じ、前のセッションの経路が残る間に新しいセッションを受け入れた場合は、前の接続の未達を記録し、閉じる途中の経路だけが残る場合は、接続の終わりを待つことの確認
// [サブ手順参照 名前=potrConnectThreadConnectionTest.SetUp 回数=PARAM]
TEST_P(potrConnectThreadAcceptedTest, first_packet_decides_acceptance)
{
    // Arrange
    const accepted_connection_case param = GetParam();
    int accepts = 0;
    int published = 0;
    int undelivered_at_publish = -1;
    int start_checked_at_publish = -1;
    int waits = 0;
    int recv_lock_at_wait = 0;
    potr_packet first_pkt = {};
    ctx.role = POTR_ROLE_RECEIVER;
    // [状態] - 有効な経路の数を param.active_paths にし、届いたことを確かめていないデータがあるものとする。
    cplat_atomic_store_i32(&ctx.tcp_active_paths, param.active_paths, CPLAT_MEMORY_ORDER_RELAXED);
    ctx.tcp_conn_generation[1] = static_cast<uint64_t>(param.active_paths);
    ctx.tcp_conn_closing[1] = param.is_ending;
    ctx.tcp_has_unconfirmed = 1;
    // [状態] - cplat_condvar_wait() から、接続の終わりの待機では、tcp_recv_mutex の保持の数を残し、残りの経路の終わりを再現して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_condvar_wait(ctx.tcp_ended_cv, ctx.tcp_state_mutex, _))
        .WillByDefault(
            [&](cplat_condvar *, cplat_local_lock *, cplat_timespan)
            {
                waits++;
                recv_lock_at_wait = held[ctx.tcp_recv_mutex];
                ctx.tcp_conn_generation[1] = 0U;
                ctx.tcp_conn_closing[1] = 0;
                cplat_atomic_store_i32(&ctx.tcp_active_paths, 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_OK;
            });
    first_pkt.service_id = 21;
    first_pkt.session_id = 100U;
    first_pkt.flags = param.flags;
    first_pkt.seq_num = param.seq_num;
    // [状態] - cplat_socket_watch_wait_readable_multi() から、1 回目は受信可能とし、2 回目は接続管理を終えるように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_wait_readable_multi(_, 1U, _, _, _, _))
        .WillByDefault(
            [&](cplat_socket_watch *const *, size_t, cplat_socket_wait_cancel *, cplat_timespan, unsigned char *ready,
                cplat_error *)
            {
                if (accepts == 0)
                {
                    ready[0] = 1U;
                    return CPLAT_OK;
                }
                cplat_atomic_store_i32(&ctx.connect_thread_running[0], 0, CPLAT_MEMORY_ORDER_RELEASE);
                return CPLAT_ERR_CANCELED;
            });
    // [状態] - cplat_socket_accept() から、回数を数え、ソケットに 7 を出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_accept(_, _, _, _))
        .WillByDefault(
            [&](cplat_socket, cplat_ipv4_endpoint *peer, cplat_socket *out, cplat_error *)
            {
                accepts++;
                peer->address = 1;
                peer->port = 1;
                *out = static_cast<cplat_socket>(7);
                return CPLAT_OK;
            });
    // [状態] - cplat_socket_watch_attach() から、トークンを出力して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_watch_attach(static_cast<cplat_socket>(7), _, _))
        .WillByDefault(DoAll(SetArgPointee<1>(reinterpret_cast<cplat_socket_watch *>(&tokens[5])), Return(CPLAT_OK)));
    // [状態] - cplat_socket_set_nodelay() から CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_socket_set_nodelay(_, _, _)).WillByDefault(Return(CPLAT_OK));
    // [状態] - thread_connect_peer_allowed() から 1 を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_peer_allowed(_, _, _)).WillByDefault(Return(1));
    // [状態] - thread_connect_read_first_packet() から、ヘッダーだけのパケットを読み取った結果を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_read_first_packet(_, _, _, _, _, _, _))
        .WillByDefault(DoAll(SetArgPointee<5>(POTR_PACKET_HEADER_SIZE), Return(POTR_OK)));
    // [状態] - potr_internal_packet_parse() から、first_pkt を設定して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_packet_parse(_, _, _))
        .WillByDefault(DoAll(SetArgPointee<0>(first_pkt), Return(POTR_OK)));
    // [状態] - thread_connect_session_compare() から param.session_result を返すように既定動作を設定する。
    ON_CALL(mock_porter, thread_connect_session_compare(_, _))
        .WillByDefault(Return(static_cast<tcp_session_cmp>(param.session_result)));
    // [状態] - potr_internal_start_connected_threads() から、回数と、その時点の未達の記録と 0 番から始まったことを確かめた記録を残して POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_start_connected_threads(_, _, _, _))
        .WillByDefault(
            [&](potr_context *, int, uint64_t, const potr_internal_connected_threads_ops *)
            {
                published++;
                undelivered_at_publish = cplat_atomic_load_i32(&ctx.has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE);
                start_checked_at_publish = ctx.tcp_recv_start_checked;
                return POTR_OK;
            });

    // Pre-Assert
    // [Pre-Assert確認_正常系 回数=PARAM] - ほかのソケットの閉鎖が任意の回数呼び出されること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(_)).Times(AnyNumber());
    // [Pre-Assert確認_異常系 回数=PARAM] - 受け入れない接続のソケットを、公開せずに 1 回閉じること。
    EXPECT_CALL(mock_cplat, cplat_socket_close(static_cast<cplat_socket>(7))).Times(1 - param.expected_published);

    // Act
    runPath0(); // [サブ手順参照 名前=potrConnectThreadConnectionTest.runPath0 回数=PARAM]

    // Assert
    // [確認_正常系 回数=PARAM] - 接続の公開の回数が param.expected_published であること。
    EXPECT_EQ(param.expected_published, published);
    // [確認_正常系 回数=PARAM] - 公開した時点の未達の記録が param.expected_undelivered であること。公開しない場合は -1 のままであること。
    EXPECT_EQ((param.expected_published != 0) ? param.expected_undelivered : -1, undelivered_at_publish);
    // [確認_正常系 回数=PARAM] - 公開した時点の、0 番から始まったことを確かめた記録が param.expected_start_checked であること。公開しない場合は -1 のままであること。
    EXPECT_EQ((param.expected_published != 0) ? param.expected_start_checked : -1, start_checked_at_publish);
    // [確認_正常系 回数=PARAM] - 接続の終わりを待つ回数が param.is_ending であること。
    EXPECT_EQ(static_cast<int>(param.is_ending), waits);
    // [確認_正常系 回数=PARAM] - 待つ間に tcp_recv_mutex を保持しないこと。
    EXPECT_EQ(0, recv_lock_at_wait);
}

INSTANTIATE_TEST_SUITE_P(
    , potrConnectThreadAcceptedTest,
    Values(accepted_connection_case{"first_path_ping_zero", POTR_FLAG_PING, 0U, 0U, 0, TCP_SESSION_NEW, 1, 0, 1, 0},
           accepted_connection_case{"first_path_ping_three", POTR_FLAG_PING, 0U, 3U, 0, TCP_SESSION_NEW, 0, 0, 0, 0},
           accepted_connection_case{"first_path_data_three", POTR_FLAG_DATA, 0U, 3U, 0, TCP_SESSION_NEW, 0, 0, 0, 0},
           accepted_connection_case{"added_path_ping_three", POTR_FLAG_PING, 0U, 3U, 1, TCP_SESSION_SAME, 1, 0, 0, 0},
           accepted_connection_case{"new_session_over_old_path", POTR_FLAG_PING, 0U, 0U, 1, TCP_SESSION_NEW, 1, 1, 1,
                                    0},
           accepted_connection_case{"new_session_ping_three_over_old_path", POTR_FLAG_PING, 0U, 3U, 1, TCP_SESSION_NEW,
                                    1, 1, 0, 0},
           accepted_connection_case{"same_session_after_ending_path", POTR_FLAG_PING, 1U, 0U, 1, TCP_SESSION_SAME, 1, 0,
                                    0, 0}),
    [](const TestParamInfo<accepted_connection_case> &param_info) { return std::string(param_info.param.name); });
