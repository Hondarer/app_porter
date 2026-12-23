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
#include "thread_recv_window.inject.h"
#include "thread_recv_window.h"
#include <array>
#include <cstring>
#include <set>
#include <vector>

using namespace testing;

// 同じ next_seq の PING と DATA 再送で nonce と時刻を更新することの確認
TEST(threadRecvWindowEmissionTest, udp_ping_and_retransmissions_are_sealed_independently)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    uint8_t received[256] = {};
    uint8_t plaintext[256] = {};
    uint8_t health[POTR_MAX_PATH] = {};
    std::vector<std::vector<uint8_t>> emitted;
    std::set<std::array<uint8_t, POTR_CRYPTO_NONCE_SIZE>> nonces;
    uint64_t monotonic = 1000;
    int64_t seconds = 10;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.service.encrypt_enabled = 1;
    ctx.global.max_payload = 128;
    ctx.recv_payload_capacity = 128;
    ctx.n_path = 2;
    ctx.recv_buf = received;
    ctx.recv_crypto_buf = plaintext;
    // [状態確認] - グループ状態のロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.callback_mutex));
    // [状態確認] - 送信ウィンドウのロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.send_window_mutex));
    // [状態確認] - 平文を保持する送信ウィンドウを作成できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.send_window, 0, 4, 128));
    slot.ctx = &ctx;
    slot.send_window = &ctx.send_window;
    slot.send_window_mutex = ctx.send_window_mutex;
    slot.dest_addr = ctx.dest_addr;
    potr_internal_packet_session_hdr identity = {};
    potr_packet ping = {};
    // [状態確認] - DATA の次の通番を持つ PING を作成できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_ping(&ping, &identity, 1, health, sizeof(health)));
    potr_packet data = {};
    const uint8_t payload[] = {7, 8};
    // [状態確認] - 通番 0 の平文 DATA を構築できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&data, &identity, 0, payload, sizeof(payload)));
    // [状態確認] - 再送用の DATA を送信ウィンドウに保持できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&ctx.send_window, &data));
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                out->tv_sec = static_cast<int64_t>(monotonic / 1000000000U);
                out->tv_nsec = (int64_t)(monotonic % 1000000000U);
                monotonic += 100;
                return CPLAT_OK;
            }); // [状態] - 各送出の単調増加時計を進める。
    ON_CALL(mock_cplat, cplat_utc_time_now(_))
        .WillByDefault(
            [&](cplat_utc_time *out)
            {
                out->tv_sec = seconds++;
                out->tv_nsec = 20;
                return CPLAT_OK;
            }); // [状態] - 各送出の実時刻を進める。
    potr_internal_tx_session_init(&ctx.tx_session);
    // [状態] - 共有の送信セッションで通番 1 までを使用済みにする。
    ctx.tx_session.next_counter_hi = 0U;
    ctx.tx_session.next_counter_lo = 2U;
    monotonic += 400; // DATA の送出後から時計を再開する。
    seconds += 2;
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 各経路への送出に対応して暗号化を 8 回呼ぶこと。
    // [Pre-Assert手順] - nonce を収集し暗号化へ委譲する。
    EXPECT_CALL(mock_cplat, cplat_crypto_encrypt(_, _, _, _, _, _, _, POTR_PACKET_HEADER_SIZE))
        .Times(8)
        .WillRepeatedly(
            [&](uint8_t *out, size_t *dst_size, const uint8_t *input, size_t src_size, const uint8_t *key,
                const uint8_t *nonce, const uint8_t *aad, size_t aad_size)
            {
                std::array<uint8_t, POTR_CRYPTO_NONCE_SIZE> saved = {};
                std::memcpy(saved.data(), nonce, saved.size());
                nonces.insert(saved);
                return delegate_real_cplat_crypto_encrypt(out, dst_size, input, src_size, key, nonce, aad, aad_size);
            });
    // [Pre-Assert確認_正常系] - PING 4 回、再送 4 回の計 8 回送出すること。
    // [Pre-Assert手順] - ワイヤーを保存して送信成功を返す。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .Times(8)
        .WillRepeatedly(
            [&](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                const auto *bytes = static_cast<const uint8_t *>(wire);
                emitted.emplace_back(bytes, bytes + size);
                return POTR_OK;
            });
    // Act
    test_slot_send_packet(&slot, &ping);
    test_slot_send_packet(&slot, &ping);
    test_slot_retransmit(&slot, 0);
    test_slot_retransmit(&slot, 0);
    // [手順] - PING 2 回、同じ DATA の再送 2 回をそれぞれ 2 経路へ送出する。
    potr_packet retained = {};
    // [状態確認] - 保持された DATA を取り出せること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_get(&ctx.send_window, 0, &retained));
    // Assert
    EXPECT_EQ(8U, nonces.size());                     // [確認_正常系] - すべての nonce が異なること。
    ASSERT_EQ(8U, emitted.size());                    // [確認_正常系] - 全経路への送出を捕捉できること。
    EXPECT_EQ(2U, cplat_ntoh16(retained.payload_size)); // [確認_正常系] - ウィンドウは認証タグを保持しないこと。
    // [確認_正常系] - ウィンドウは暗号化フラグを保持しないこと。
    EXPECT_EQ(POTR_FLAG_DATA, cplat_ntoh16(retained.flags));
    // [確認_正常系] - 再送用の平文が元の DATA と一致すること。
    EXPECT_EQ(0, std::memcmp(retained.payload, payload, sizeof(payload)));
    const std::array<int64_t, 8> expected_elapsed_nsec = {500, 600, 700, 800, 1000, 1100, 1300, 1400};
    for (size_t i = 0; i < emitted.size(); i++)
    {
        potr_packet packet = {};
        // [確認_正常系 回数=8] - 各送出ワイヤーが解析可能であること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&packet, emitted[i].data(), emitted[i].size()));
        EXPECT_EQ(2U + i, packet.tx_counter); // [確認_正常系 回数=8] - 経路複製と再送でも採番すること。
        EXPECT_EQ(12 + static_cast<int64_t>(i), packet.tx_tv_sec); // [確認_正常系 回数=8] - 実時刻を取得し直すこと。
        // [確認_正常系 回数=8] - packet.time_state が POTR_TIME_STATE_TX_UTC_VALID | POTR_TIME_STATE_ELAPSED_VALID と一致すること。
        EXPECT_EQ(POTR_TIME_STATE_TX_UTC_VALID | POTR_TIME_STATE_ELAPSED_VALID, packet.time_state);
        EXPECT_EQ(0, packet.elapsed_sec); // [確認_正常系 回数=8] - packet.elapsed_sec が 0 であること。
        EXPECT_EQ(expected_elapsed_nsec[i], packet.elapsed_nsec); // [確認_正常系 回数=8] - 経過時間を取得し直すこと。
        uint32_t expected_sequence = 0;
        if (i < 4)
        {
            expected_sequence = 1;
        }
        // [確認_正常系 回数=8] - PING の next_seq と再送の DATA 通番を保持すること。
        EXPECT_EQ(expected_sequence, packet.seq_num);
    }
    // Cleanup
    potr_internal_window_dispose(&ctx.send_window);
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.callback_mutex);
}

// 再送と REJECT は選択経路へ、PING と FIN は全経路へ送ることの確認
TEST(threadRecvWindowEmissionTest, selected_retransmission_and_all_control_paths)
{
    // Arrange
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    thread_recv_slot slot = {};
    uint8_t sealed[256] = {};
    uint8_t received[256] = {};
    std::vector<uint64_t> counters;
    std::vector<cplat_socket> data_paths;
    std::vector<cplat_socket> control_paths;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.service.path_group[0] = 1;
    ctx.service.path_group[1] = 3;
    ctx.health_interval = potr_time_setting{cplat_timespan{0, 10000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.health_timeout = potr_time_setting{cplat_timespan{0, 100000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.global.max_payload = 128;
    ctx.recv_payload_capacity = 128;
    ctx.n_path = 2;
    ctx.sock[0] = static_cast<cplat_socket>(7);
    ctx.sock[1] = static_cast<cplat_socket>(8);
    ctx.recv_buf = received;
    slot.ctx = &ctx;
    slot.dest_addr = ctx.dest_addr;
    slot.send_window = &ctx.send_window;
    slot.session_id = &ctx.session_id;
    slot.session_ts = &ctx.session_ts;
    ctx.recv_crypto_buf = sealed;
    // [状態確認] - グループ状態のロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.callback_mutex));
    // [状態確認] - ウィンドウのロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.send_window_mutex));
    slot.send_window_mutex = ctx.send_window_mutex;
    // [状態確認] - 送信ウィンドウを初期化できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.send_window, 0, 4, 128));
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            }); // [状態] - cplat_monotonic_time_now() から、出力に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ctx.started_at = cplat_monotonic_time{1, 0};
    potr_internal_tx_session_init(&ctx.tx_session);
    // [状態] - 共有の送信セッションで通番 0 までを使用済みにする。
    ctx.tx_session.next_counter_hi = 0U;
    ctx.tx_session.next_counter_lo = 1U;
    potr_packet ping = {};
    potr_packet fin = {};
    potr_internal_packet_session_hdr identity = {};
    // [状態確認] - PING を構築できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_ping(&ping, &identity, 0, nullptr, 0));
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_fin(&fin, &identity)); // [状態確認] - FIN を構築できること。
    potr_packet data = {};
    const uint8_t payload[] = {7, 8};
    // [状態確認] - 通番 0 の平文 DATA を構築できること。
    ASSERT_EQ(POTR_OK, potr_internal_packet_build_packed(&data, &identity, 0, payload, sizeof(payload)));
    // [状態確認] - 再送用の DATA を送信ウィンドウに保持できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_push(&ctx.send_window, &data));
    // Pre-Assert
    // [Pre-Assert確認_正常系] - 再送・REJECT 各 1 経路、PING と FIN 各 2 経路の計 6 回送ること。
    // [Pre-Assert手順] - 種別ごとの送出経路を記録する。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .Times(6)
        .WillRepeatedly(
            [&](potr_context *c, int path_idx, const void *wire, size_t size, const cplat_ipv4_endpoint *,
                cplat_error *)
            {
                potr_packet packet = {};
                if (potr_internal_packet_parse(&packet, wire, size) == POTR_OK)
                {
                    counters.push_back(packet.tx_counter);
                    if (packet.flags == POTR_FLAG_DATA)
                    {
                        data_paths.push_back(c->sock[path_idx]);
                    }
                    else
                    {
                        control_paths.push_back(c->sock[path_idx]);
                    }
                }
                return POTR_OK;
            });
    // Act
    test_slot_retransmit(&slot, 0);
    test_slot_retransmit(&slot, 99);
    test_slot_send_packet(&slot, &ping);
    test_slot_send_packet(&slot, &fin);
    // [手順] - 再送、保持範囲外の REJECT、全経路対象の PING・FIN を送る。
    // Assert
    // [確認_正常系] - 再送は最優先グループだけに送ること。
    EXPECT_EQ((std::vector<cplat_socket>{7}), data_paths);
    // [確認_正常系] - REJECT は選択中だけへ送り、PING と FIN は待機グループにも送ること。
    EXPECT_EQ((std::vector<cplat_socket>{7, 7, 8, 7, 8}), control_paths);
    // [確認_正常系] - 共有の送信セッションの次の通番から順に採番すること。
    EXPECT_EQ((std::vector<uint64_t>{1, 2, 3, 4, 5, 6}), counters);
    // Cleanup
    potr_internal_window_dispose(&ctx.send_window);
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.callback_mutex);
}

// PING の通番が次の受信通番と一致した場合の欠番待ち解除の確認
TEST(threadRecvWindowEmissionTest, matching_ping_clears_pending_gap)
{
    // Arrange
    potr_context ctx = {};
    thread_recv_slot slot = {};
    potr_packet ping = {};
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.recv_gap.pending = 1;
    slot.ctx = &ctx;
    slot.recv_window = &ctx.recv_window;
    slot.recv_gap = &ctx.recv_gap;
    ping.flags = POTR_FLAG_PING;
    ping.seq_num = ctx.recv_window.next_seq;
    // Act
    thread_recv_window_scan_ping_gap(&slot, &ping, 0);
    // [手順] - 次の受信通番と同じ通番の PING で欠番を調べる。
    // Assert
    EXPECT_EQ(0, ctx.recv_gap.pending); // [確認_正常系] - 欠番待ちを解除すること。
}
