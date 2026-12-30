/**
 *******************************************************************************
 *  @file           potrServiceCloseTraceTest.cc
 *  @brief          サービスを閉じる操作と、通信記録の受付の終了の順序の単体テストです。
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
#include <porter/trace/trace_recorder.h>

#include <string>
#include <vector>

#include "../../../include/porter_handle_test.h"

using namespace testing;

namespace
{
class PotrServiceCloseTraceTest : public Test
{
  protected:
    void SetUp() override
    {
        recorder = reinterpret_cast<potr_internal_trace_recorder *>(&recorder_token);
        delegate_real_cplat_local_lock_create(&ctx.send_window_mutex);

        // 順序を追うために、閉じる操作が呼ぶ関数の呼び出しを order へ残す。
        ON_CALL(mock_cplat, cplat_free(&ctx)).WillByDefault([this](void *) { order.push_back("free"); });
        ON_CALL(mock_porter, api_context_dispose_resources(_))
            .WillByDefault([this](potr_context *) { order.push_back("dispose"); });
        ON_CALL(mock_porter, potr_internal_health_thread_stop(_))
            .WillByDefault(
                [this](potr_context *p)
                {
                    order.push_back("health_stop");
                    p->health_thread[0] = nullptr;
                });
        ON_CALL(mock_porter, potr_internal_comm_recv_thread_stop(_))
            .WillByDefault(
                [this](potr_context *p)
                {
                    order.push_back("recv_stop");
                    p->recv_thread[0] = nullptr;
                });
        ON_CALL(mock_porter, potr_internal_send_thread_stop(_))
            .WillByDefault(
                [this](potr_context *p)
                {
                    order.push_back("send_stop");
                    p->send_thread = nullptr;
                });
        ON_CALL(mock_porter, potr_internal_connect_thread_stop(_))
            .WillByDefault(
                [this](potr_context *p)
                {
                    order.push_back("connect_stop");
                    p->send_thread = nullptr;
                });
        ON_CALL(mock_porter, potr_internal_flow_control_stop(_))
            .WillByDefault([this](potr_context *) { order.push_back("flow_control_stop"); });
        ON_CALL(mock_porter, potr_internal_trace_recorder_begin_close(_))
            .WillByDefault(
                [this](potr_internal_trace_recorder *target)
                {
                    if (target != nullptr)
                    {
                        order.push_back("trace_begin_close");
                    }
                });
        ON_CALL(mock_porter, potr_internal_trace_recorder_close(_))
            .WillByDefault(
                [this](potr_internal_trace_recorder *target)
                {
                    closed_recorder = target;
                    order.push_back("trace_close");
                });
        ON_CALL(mock_porter, potr_internal_trace_point_record_send(_, _, _, _, _, _, _, _))
            .WillByDefault(
                [this](potr_context *, int, const potr_packet *plain_packet, const uint8_t *, size_t,
                       const cplat_ipv4_endpoint *, int, int)
                {
                    if ((cplat_ntoh16(plain_packet->flags) & POTR_FLAG_FIN) != 0U)
                    {
                        order.push_back("record_fin");
                    }
                });
    }

    void TearDown() override
    {
        delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
    }

    size_t index_of(const std::string &name)
    {
        for (size_t i = 0U; i < order.size(); i++)
        {
            if (order[i] == name)
            {
                return i;
            }
        }

        ADD_FAILURE() << name << " is not in the call order";
        return order.size();
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    int thread_token = 0;
    int recorder_token = 0;
    potr_internal_trace_recorder *recorder = nullptr;
    potr_internal_trace_recorder *closed_recorder = nullptr;
    std::vector<std::string> order;
};

// UDP のサービスを閉じる場合に、FIN の記録と通信スレッドの停止の後で、通信記録の受付を終えることを確認する。
// potr-req: id=POTR-TRACE-FUNC-071; uuid=6a81c298-d629-457e-b6ee-9e4a85c30132
TEST_F(PotrServiceCloseTraceTest, Udp_ClosesRecorderAfterFinAndThreadStop)
{
    // Arrange
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_UNICAST;  // [状態] - UDP の 1:1 の送信側のサービスとする。
    ctx.role = POTR_ROLE_SENDER;
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(9);
    // [状態] - 送信、受信、ヘルス チェックの各スレッドが起動済みの状態にする。
    ctx.send_thread = reinterpret_cast<cplat_thread *>(&thread_token);
    ctx.recv_thread[0] = reinterpret_cast<cplat_thread *>(&thread_token);
    ctx.health_thread[0] = reinterpret_cast<cplat_thread *>(&thread_token);
    ctx.trace_recorder = recorder; // [状態] - 通信記録の recorder を持つ状態にする。
    // [状態] - potr_internal_send_queue_wait_drained() の呼び出しを、順序の確認に残すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_send_queue_wait_drained(_))
        .WillByDefault([this](potr_internal_send_queue *) { order.push_back("drained"); });

    // Pre-Assert

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - potr_service_close() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 戻り値が POTR_OK であること。
    // [確認_正常系] - recorder の終了が、開いたときの recorder に対して呼ばれること。
    EXPECT_EQ(recorder, closed_recorder);
    // [確認_正常系] - 閉じる操作の開始の通知が、FIN の記録より前であること。
    EXPECT_LT(index_of("trace_begin_close"), index_of("record_fin"));
    // [確認_正常系] - FIN の記録が、recorder の終了より前であること。
    EXPECT_LT(index_of("record_fin"), index_of("trace_close"));
    // [確認_正常系] - ヘルス チェックのスレッドの停止が、送信キューを出し切った後であること。
    EXPECT_LT(index_of("drained"), index_of("health_stop"));
    // [確認_正常系] - ヘルス チェックのスレッドの停止が、FIN の記録より前であること。
    EXPECT_LT(index_of("health_stop"), index_of("record_fin"));
    // [確認_正常系] - 受信スレッドの停止が、recorder の終了より前であること。
    EXPECT_LT(index_of("recv_stop"), index_of("trace_close"));
    // [確認_正常系] - 送信スレッドの停止が、recorder の終了より前であること。
    EXPECT_LT(index_of("send_stop"), index_of("trace_close"));
    // [確認_正常系] - recorder の終了が、共通資源の解放より前であること。
    EXPECT_LT(index_of("trace_close"), index_of("dispose"));
    EXPECT_EQ(nullptr, ctx.trace_recorder); // [確認_正常系] - コンテキストが recorder を保持しないこと。
}

// TCP のサービスを閉じる場合に、接続スレッドの停止の後で、通信記録の受付を終えることを確認する。
// potr-req: id=POTR-TRACE-FUNC-071; uuid=6a81c298-d629-457e-b6ee-9e4a85c30132
TEST_F(PotrServiceCloseTraceTest, Tcp_ClosesRecorderAfterConnectThreadStop)
{
    // Arrange
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_TCP;      // [状態] - TCP の送信側のサービスとする。
    ctx.role = POTR_ROLE_SENDER;
    ctx.send_thread = reinterpret_cast<cplat_thread *>(&thread_token); // [状態] - スレッドが起動済みの状態にする。
    ctx.trace_recorder = recorder; // [状態] - 通信記録の recorder を持つ状態にする。

    // Pre-Assert

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - potr_service_close() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - 戻り値が POTR_OK であること。
    // [確認_正常系] - recorder の終了が、開いたときの recorder に対して呼ばれること。
    EXPECT_EQ(recorder, closed_recorder);
    // [確認_正常系] - 閉じる操作の開始の通知が、接続スレッド (送信、受信、ヘルス チェックを含む) の停止より前であること。
    EXPECT_LT(index_of("trace_begin_close"), index_of("connect_stop"));
    // [確認_正常系] - 接続スレッドの停止が、recorder の終了より前であること。
    EXPECT_LT(index_of("connect_stop"), index_of("trace_close"));
    // [確認_正常系] - recorder の終了が、共通資源の解放より前であること。
    EXPECT_LT(index_of("trace_close"), index_of("dispose"));
}

// 通信記録を利用しないサービスを閉じる場合に、記録点を呼ばないことを確認する。
// potr-req: id=POTR-TRACE-FUNC-002; uuid=6d349dd1-7b2e-4b7f-a1b7-bf3fae7c4883
TEST_F(PotrServiceCloseTraceTest, WithoutRecorder_RecordsNothing)
{
    // Arrange
    porter_handle_test owned_handle(&ctx); // [サブ手順参照 名前=porter_handle_test.constructor]
    ctx.service.type = POTR_TYPE_UNICAST;  // [状態] - UDP の 1:1 の送信側のサービスとする。
    ctx.role = POTR_ROLE_SENDER;
    ctx.n_path = 1;
    ctx.sock[0] = static_cast<cplat_socket>(9);
    ctx.send_thread = reinterpret_cast<cplat_thread *>(&thread_token); // [状態] - 送信スレッドが起動済みの状態にする。
    // [状態] - recorder を持たない (専用ファイルのパスを指定せずに開いた) 状態のままにする。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - potr_internal_trace_point_record_send() が呼び出されないこと。
    EXPECT_CALL(mock_porter, potr_internal_trace_point_record_send(_, _, _, _, _, _, _, _)).Times(0);

    // Act
    int actual_ret = potr_service_close(owned_handle.get()); // [手順] - potr_service_close() を呼び出す。

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);       // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_EQ(nullptr, closed_recorder);  // [確認_正常系] - recorder の終了に nullptr が渡されること (無処理)。
    EXPECT_EQ(0U, index_of("send_stop")); // [確認_正常系] - 最初の呼び出しが、送信スレッドの停止であること。
}
} // namespace
