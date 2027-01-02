#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/utc_time.h>
#include <cplat/crt/stdlib.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet_seal.h>
#include <porter/infra/potr_tcp_control.h>
#include <array>
#include <cstring>
#include <ostream>
#include <set>
#include <string>
#include <vector>

using namespace testing;

// FIN、FIN_ACK の封緘から書き込みまでを経路ごとの送信ロック内で行うことの確認
TEST(potrTcpControlTest, tcp_locks_cover_fin_and_fin_ack)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    std::set<cplat_local_lock *> locked;
    std::vector<uint64_t> counters;
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.service.encrypt_enabled = 1;
    ctx.global.max_payload = 128;
    ctx.n_path = 2;
    ctx.tcp_conn_fd[0] = static_cast<cplat_socket>(7);
    ctx.tcp_conn_fd[1] = static_cast<cplat_socket>(8);

    for (size_t i = 0; i < 2; i++)
    {
        // [状態確認] - 経路ごとのロックを作成できること。
        ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.tcp_send_mutex[i]));
    }

    ON_CALL(mock_cplat, cplat_local_lock_lock(_, _))
        .WillByDefault(
            [&](cplat_local_lock *lock, cplat_timespan timeout)
            {
                const int ret = delegate_real_cplat_local_lock_lock(lock, timeout);
                locked.insert(lock);
                return ret;
            }); // [状態] - ロック保持を記録する。
    ON_CALL(mock_cplat, cplat_local_lock_unlock(_))
        .WillByDefault(
            [&](cplat_local_lock *lock)
            {
                locked.erase(lock);
                return delegate_real_cplat_local_lock_unlock(lock);
            }); // [状態] - ロック解除を記録する。
    potr_internal_tx_session_init(&ctx.tx_session);

    // [状態] - 共有の送信セッションで通番 3 までを使用済みにする。
    ctx.tx_session.next_counter_hi = 0U;
    ctx.tx_session.next_counter_lo = 4U;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - FIN、FIN_ACK をそれぞれ 2 経路で暗号化すること。
    // [Pre-Assert手順] - ロック保持を確認して暗号化へ委譲する。
    EXPECT_CALL(mock_cplat, cplat_crypto_encrypt(_, _, _, _, _, _, _, _))
        .Times(4)
        .WillRepeatedly(
            [&](uint8_t *out, size_t *dst_size, const uint8_t *input, size_t src_size, const uint8_t *key,
                const uint8_t *nonce, const uint8_t *aad, size_t aad_size)
            {
                EXPECT_TRUE(locked.count(ctx.tcp_send_mutex[0]) || locked.count(ctx.tcp_send_mutex[1]));
                // [Pre-Assert確認_正常系 回数=4] - 暗号化時に送信経路のロックを保持すること。
                return delegate_real_cplat_crypto_encrypt(out, dst_size, input, src_size, key, nonce, aad, aad_size);
            });

    // [Pre-Assert確認_正常系] - 各封緘の直後に TCP へ計 4 回書き込むこと。
    // [Pre-Assert手順] - ワイヤーの送出通番を収集する。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(_, _, _, _, _, _))
        .Times(4)
        .WillRepeatedly(
            [&](potr_context *, int path_idx, const void *wire, size_t size, size_t *, cplat_error *)
            {
                size_t path = static_cast<size_t>(path_idx);
                EXPECT_EQ(1U, locked.count(ctx.tcp_send_mutex[path]));
                // [Pre-Assert確認_正常系 回数=4] - 書き込み時に同じ経路のロックを保持すること。
                potr_packet packet = {};
                EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&packet, wire, size));
                // [Pre-Assert確認_正常系 回数=4] - 各書き込みのヘッダーを解析できること。
                counters.push_back(packet.tx_counter);
                return POTR_OK;
            });

    // Act
    potr_packet control = {};
    potr_internal_packet_session_hdr identity = {};
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_fin(&control, &identity, 0U)); // [状態確認] - FIN を構築できること。
    int actual_ret_fin = potr_internal_tcp_send_control_packet(&ctx, &control);

    // [状態確認] - FIN_ACK を構築できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_fin_ack(&control, &identity, 1));

    // [手順] - FIN、FIN_ACK を各経路へ書き込む。
    int actual_ret_ack = potr_internal_tcp_send_control_packet(&ctx, &control);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_fin); // [確認_正常系] - FIN の送出が成功すること。
    EXPECT_EQ(POTR_OK, actual_ret_ack); // [確認_正常系] - FIN_ACK の送出が成功すること。
    ASSERT_EQ(4U, counters.size());     // [確認_正常系] - 4 回の書き込みを捕捉すること。

    for (size_t i = 0; i < counters.size(); i++)
    {
        EXPECT_EQ(4U + i, counters[i]); // [確認_正常系 回数=4] - 経路内で採番順と書き込み順が一致すること。
    }

    EXPECT_TRUE(locked.empty()); // [確認_正常系] - 送出終了時にロックを解除すること。

    // Cleanup
    for (size_t i = 0; i < 2; i++)
    {
        delegate_real_cplat_local_lock_dispose(ctx.tcp_send_mutex[i]);
    }
}

namespace
{

/** 暗号化に失敗する経路と、期待する戻り値の組です。 */
struct SealFailureParam
{
    const char *name;
    int failed_call; /**< 失敗させる暗号化の回。1 から数えます。 */
    int expected_sends;
    int expected_ret;
    int _pad;
};

void PrintTo(const SealFailureParam &, std::ostream *);
void PrintTo(const SealFailureParam &p, std::ostream *os)
{
    *os << p.name;
}

} // namespace

class potrTcpControlSealFailureTest : public TestWithParam<SealFailureParam>
{
};

// 途中の経路の暗号化に失敗しても、先に送れた経路があれば成功を返し、1 本も送れていなければ失敗を返すことの確認
TEST_P(potrTcpControlSealFailureTest, result_depends_on_whether_any_path_was_sent)
{
    // Arrange
    const SealFailureParam &param = GetParam();
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_packet control = {};
    potr_internal_packet_session_hdr identity = {};
    int calls = 0;
    ctx.service.type = POTR_TYPE_TCP;
    ctx.service.encrypt_enabled = 1;
    ctx.global.max_payload = 128;
    ctx.n_path = 2;
    ctx.tcp_conn_fd[0] = static_cast<cplat_socket>(7);
    ctx.tcp_conn_fd[1] = static_cast<cplat_socket>(8);
    potr_internal_tx_session_init(&ctx.tx_session); // [状態] - 暗号化した 2 経路の TCP のサービスを用意する。

    // [状態確認] - FIN を構築できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_fin(&control, &identity, 0U));

    // Pre-Assert
    // [Pre-Assert確認_異常系 回数=PARAM] - cplat_crypto_encrypt() が、失敗する回まで呼び出されること。
    // [Pre-Assert手順] - param の回だけ失敗を返し、ほかは実際の暗号化へ委譲する。
    EXPECT_CALL(mock_cplat, cplat_crypto_encrypt(_, _, _, _, _, _, _, _))
        .Times(param.failed_call)
        .WillRepeatedly(
            [&](uint8_t *out, size_t *dst_size, const uint8_t *input, size_t src_size, const uint8_t *key,
                const uint8_t *nonce, const uint8_t *aad, size_t aad_size)
            {
                calls++;

                if (calls == param.failed_call)
                {
                    return CPLAT_ERR_UNKNOWN;
                }

                return delegate_real_cplat_crypto_encrypt(out, dst_size, input, src_size, key, nonce, aad, aad_size);
            });

    // [Pre-Assert確認_正常系 回数=PARAM] - 暗号化できた経路だけへ書き込むこと。
    // [Pre-Assert手順] - POTR_OK を返す。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(_, 0, _, _, _, _))
        .Times(param.expected_sends)
        .WillRepeatedly(Return(POTR_OK));

    // Act
    // [手順] - potr_internal_tcp_send_control_packet() で FIN を送る。
    int actual_ret = potr_internal_tcp_send_control_packet(&ctx, &control);

    // Assert
    EXPECT_EQ(param.expected_ret, actual_ret); // [確認_正常系 回数=PARAM] - param の戻り値を返すこと。
}

INSTANTIATE_TEST_SUITE_P(Paths, potrTcpControlSealFailureTest,
                         Values(SealFailureParam{"first_path", 1, 0, POTR_ERR_UNKNOWN, 0},
                                SealFailureParam{"second_path", 2, 1, POTR_OK, 0}),
                         [](const TestParamInfo<SealFailureParam> &param_info)
                         { return std::string(param_info.param.name); });
