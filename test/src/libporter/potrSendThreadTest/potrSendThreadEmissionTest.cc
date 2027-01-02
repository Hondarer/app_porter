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
#include "potr_send_thread.inject.h"
#include <porter/thread/potr_health_thread.h>
#include <porter/protocol/path_group.h>
#include <array>
#include <cstring>
#include <set>
#include <vector>

using namespace testing;

class potrSendThreadEmissionTest : public Test
{
  protected:
    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_internal_path_group_result selection = {};

    void SetUp() override
    {
        ON_CALL(mock_porter, potr_internal_window_init(_, _, _, _))
            .WillByDefault(
                [](potr_internal_window *win, uint32_t seq, uint16_t count, uint16_t)
                {
                    win->base_seq = win->next_seq = seq;
                    win->window_size = count;
                    return POTR_OK;
                });
        ON_CALL(mock_porter, potr_internal_window_send_push(_, _))
            .WillByDefault(Invoke(this, &potrSendThreadEmissionTest::store_packet));
        ON_CALL(mock_porter, potr_internal_window_send_get(_, _, _))
            .WillByDefault(Invoke(this, &potrSendThreadEmissionTest::get_packet));
        ON_CALL(mock_porter, potr_internal_path_group_select(_, _, _))
            .WillByDefault(
                [this](potr_context *, potr_internal_peer_context *, potr_internal_path_group_result *out)
                {
                    // 経路選択と各経路の封緘で、それぞれ単調増加時計を読む。
                    cplat_monotonic_time selected_at = {};
                    if (cplat_monotonic_time_now(&selected_at) != CPLAT_OK)
                    {
                        return POTR_ERR_IO;
                    }
                    *out = selection;
                    return POTR_OK;
                });
        ON_CALL(mock_porter, potr_internal_tcp_announce_ping_state_locked(_, _))
            .WillByDefault(Invoke(this, &potrSendThreadEmissionTest::announce_ping));
        ON_CALL(mock_porter, potr_internal_health_send_data_record(_, _, _))
            .WillByDefault([this](potr_context *, int path, cplat_monotonic_time sent_at)
                           { last_send[path] = sent_at; });
    }

  private:
    std::array<potr_packet, 4> packets = {};
    std::array<std::vector<uint8_t>, 4> payloads;
    bool announced[POTR_MAX_PATH] = {};
    cplat_monotonic_time last_send[POTR_MAX_PATH] = {};

    int store_packet(potr_internal_window *win, const potr_packet *packet)
    {
        if (win->window_size == 0 || win->window_size > packets.size())
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }

        const size_t slot = win->next_seq % win->window_size;
        payloads[slot].assign(packet->payload, packet->payload + cplat_ntoh16(packet->payload_size));
        packets[slot] = *packet;
        packets[slot].payload = payloads[slot].data();

        if (++win->next_seq - win->base_seq > win->window_size)
        {
            ++win->base_seq;
        }

        return POTR_OK;
    }

    int get_packet(const potr_internal_window *win, uint32_t seq, potr_packet *packet)
    {
        if (seq < win->base_seq || seq >= win->next_seq)
        {
            return POTR_ERR_NOT_FOUND;
        }

        *packet = packets[seq % win->window_size];

        return POTR_OK;
    }

    // 初回の通知だけを DATA と同じ送信セッションで封緘し、ロック保持中の書き込みを再現する。
    int announce_ping(potr_context *ctx, int path)
    {
        if (announced[path])
        {
            return POTR_OK;
        }

        potr_packet ping = {};
        potr_internal_packet_session_hdr identity = {};
        uint8_t health[POTR_MAX_PATH] = {};
        uint8_t wire[POTR_PACKET_HEADER_SIZE + POTR_MAX_PATH + POTR_CRYPTO_TAG_SIZE] = {};
        size_t size = sizeof(wire);
        int ret = potr_internal_packet_build_ping(&ping, &identity, 0, 0U, health, sizeof(health));
        if (ret == POTR_OK)
        {
            ret = potr_internal_packet_seal_for_context(ctx, &ctx->tx_session, &ping, wire, &size);
        }

        if (ret == POTR_OK)
        {
            ret = potr_internal_tcp_send_all_locked(ctx, path, wire, size, nullptr, nullptr);
        }

        announced[path] = ret == POTR_OK;

        return ret;
    }
};

// DATA の経路複製で nonce と時刻を更新することの確認
TEST_F(potrSendThreadEmissionTest, udp_data_paths_are_sealed_independently)
{
    // Arrange
    selection.selected_paths = selection.data_paths = 0x03;
    potr_context ctx = {};
    uint8_t packed[256] = {};
    uint8_t sealed[256] = {};
    std::vector<std::vector<uint8_t>> emitted;
    std::set<std::array<uint8_t, POTR_CRYPTO_NONCE_SIZE>> nonces;
    uint64_t monotonic = 1000;
    int64_t seconds = 10;
    ctx.service.type = POTR_TYPE_UNICAST_BIDIR;
    ctx.service.encrypt_enabled = 1;
    ctx.global.max_payload = 128;
    ctx.n_path = 2;
    ctx.send_wire_buf = packed;
    ctx.crypto_buf = sealed;
    ctx.crypto_buf_size = sizeof(sealed);
    packed[POTR_PACKET_HEADER_SIZE] = 7;
    packed[POTR_PACKET_HEADER_SIZE + 1] = 8;

    // [状態確認] - グループ状態のロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.callback_mutex));

    // [状態確認] - 送信ウィンドウのロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.send_window_mutex));

    // [状態確認] - 平文を保持する送信ウィンドウを作成できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.send_window, 0, 4, 128));

    // [状態] - 各送出の単調増加時計を進める。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [&](cplat_monotonic_time *out)
            {
                out->tv_sec = static_cast<int64_t>(monotonic / 1000000000U);
                out->tv_nsec = (int64_t)(monotonic % 1000000000U);
                monotonic += 100;
                return CPLAT_OK;
            });

    // [状態] - 各送出の実時刻を進める。
    ON_CALL(mock_cplat, cplat_utc_time_now(_))
        .WillByDefault(
            [&](cplat_utc_time *out)
            {
                out->tv_sec = seconds++;
                out->tv_nsec = 20;
                return CPLAT_OK;
            });
    potr_internal_tx_session_init(&ctx.tx_session);

    // [状態] - 共有の送信セッションで通番 1 までを使用済みにする。
    ctx.tx_session.next_counter_hi = 0U;
    ctx.tx_session.next_counter_lo = 2U;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 各経路への送出に対応して暗号化を 2 回呼ぶこと。
    // [Pre-Assert手順] - nonce を収集し暗号化へ委譲する。
    EXPECT_CALL(mock_cplat, cplat_crypto_encrypt(_, _, _, _, _, _, _, POTR_PACKET_HEADER_SIZE))
        .Times(2)
        .WillRepeatedly(
            [&](uint8_t *out, size_t *dst_size, const uint8_t *input, size_t src_size, const uint8_t *key,
                const uint8_t *nonce, const uint8_t *aad, size_t aad_size)
            {
                std::array<uint8_t, POTR_CRYPTO_NONCE_SIZE> saved = {};
                std::memcpy(saved.data(), nonce, saved.size());
                nonces.insert(saved);
                return delegate_real_cplat_crypto_encrypt(out, dst_size, input, src_size, key, nonce, aad, aad_size);
            });

    // [Pre-Assert確認_正常系] - DATA を 2 経路へ計 2 回送出すること。
    // [Pre-Assert手順] - ワイヤーを保存して送信成功を返す。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .Times(2)
        .WillRepeatedly(
            [&](potr_context *, int, const void *wire, size_t size, const cplat_ipv4_endpoint *, cplat_error *)
            {
                const auto *bytes = static_cast<const uint8_t *>(wire);
                emitted.emplace_back(bytes, bytes + size);
                return POTR_OK;
            });

    // Act
    int actual_ret = test_flush_packed(&ctx, 2);

    // [手順] - DATA を 2 経路へ送出する。
    potr_packet retained = {};

    // [状態確認] - 保持された DATA を取り出せること。
    ASSERT_EQ(POTR_OK, potr_internal_window_send_get(&ctx.send_window, 0, &retained));

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret);                     // [確認_正常系] - DATA の送出が成功すること。
    EXPECT_EQ(2U, nonces.size());                       // [確認_正常系] - すべての nonce が異なること。
    ASSERT_EQ(2U, emitted.size());                      // [確認_正常系] - 全経路への送出を捕捉できること。
    EXPECT_EQ(2U, cplat_ntoh16(retained.payload_size)); // [確認_正常系] - ウィンドウは認証タグを保持しないこと。

    // [確認_正常系] - ウィンドウは暗号化フラグを保持しないこと。
    EXPECT_EQ(POTR_FLAG_DATA, cplat_ntoh16(retained.flags));

    // [確認_正常系] - 再送用の平文が元の DATA と一致すること。
    EXPECT_EQ(0, std::memcmp(retained.payload, packed + POTR_PACKET_HEADER_SIZE, 2));
    const std::array<int64_t, 2> expected_elapsed_nsec = {200, 300};

    for (size_t i = 0; i < emitted.size(); i++)
    {
        potr_packet packet = {};

        // [確認_正常系 回数=2] - 各送出ワイヤーが解析可能であること。
        ASSERT_EQ(POTR_OK, potr_internal_packet_parse(&packet, emitted[i].data(), emitted[i].size()));
        EXPECT_EQ(2U + i, packet.tx_counter);                      // [確認_正常系 回数=2] - 経路複製でも採番すること。
        EXPECT_EQ(10 + static_cast<int64_t>(i), packet.tx_tv_sec); // [確認_正常系 回数=2] - 実時刻を取得し直すこと。

        // [確認_正常系 回数=2] - packet.time_state が POTR_TIME_STATE_TX_UTC_VALID | POTR_TIME_STATE_ELAPSED_VALID と一致すること。
        EXPECT_EQ(POTR_TIME_STATE_TX_UTC_VALID | POTR_TIME_STATE_ELAPSED_VALID, packet.time_state);
        EXPECT_EQ(0, packet.elapsed_sec); // [確認_正常系 回数=2] - packet.elapsed_sec が 0 であること。
        EXPECT_EQ(expected_elapsed_nsec[i], packet.elapsed_nsec); // [確認_正常系 回数=2] - 経過時間を取得し直すこと。
        EXPECT_EQ(0U, packet.seq_num);                            // [確認_正常系 回数=2] - DATA の通番を保持すること。
    }

    // Cleanup
    potr_internal_window_dispose(&ctx.send_window);
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.callback_mutex);
}

// PING、DATA の封緘から書き込みまでを経路ごとの送信ロック内で行うことの確認
TEST_F(potrSendThreadEmissionTest, tcp_locks_cover_ping_and_data)
{
    // Arrange
    selection.selected_paths = selection.data_paths = 0x03;
    potr_context ctx = {};
    uint8_t packed[256] = {};
    uint8_t sealed[256] = {};
    std::set<cplat_local_lock *> locked;
    std::vector<uint64_t> counters;
    ctx.service.type = POTR_TYPE_TCP_BIDIR;
    ctx.service.encrypt_enabled = 1;
    ctx.global.max_payload = 128;
    ctx.n_path = 2;
    ctx.send_wire_buf = packed;
    ctx.crypto_buf = sealed;
    ctx.crypto_buf_size = sizeof(sealed);
    ctx.tcp_conn_fd[0] = static_cast<cplat_socket>(7);
    ctx.tcp_conn_fd[1] = static_cast<cplat_socket>(8);

    // [状態確認] - TCP の保持ウィンドウを作成できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.send_window, 0, 4, 128));
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 2, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態確認] - グループ状態のロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.callback_mutex));

    // [状態確認] - 送信ウィンドウのロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.send_window_mutex));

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

    // [状態] - 2 経路とも書き込み可能とする。
    ON_CALL(mock_porter, potr_internal_tcp_check_writable(_, _)).WillByDefault(Return(POTR_OK));
    potr_internal_tx_session_init(&ctx.tx_session);

    // [状態] - 共有の送信セッションで通番 3 までを使用済みにする。
    ctx.tx_session.next_counter_hi = 0U;
    ctx.tx_session.next_counter_lo = 4U;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - PING、DATA をそれぞれ 2 経路で暗号化すること。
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
    // [手順] - PING、DATA を各経路へ書き込む。
    int actual_ret_data = test_flush_packed(&ctx, 2);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret_data); // [確認_正常系] - DATA の送出が成功すること。
    ASSERT_EQ(4U, counters.size());      // [確認_正常系] - 4 回の書き込みを捕捉すること。

    for (size_t i = 0; i < counters.size(); i++)
    {
        EXPECT_EQ(4U + i, counters[i]); // [確認_正常系 回数=4] - 経路内で採番順と書き込み順が一致すること。
    }

    EXPECT_TRUE(locked.empty()); // [確認_正常系] - 送出終了時にロックを解除すること。

    // Cleanup
    potr_internal_window_dispose(&ctx.send_window);

    for (size_t i = 0; i < 2; i++)
    {
        delegate_real_cplat_local_lock_dispose(ctx.tcp_send_mutex[i]);
    }

    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.callback_mutex);
}

// DATA を最優先グループに送ることの確認
TEST_F(potrSendThreadEmissionTest, selected_data_paths)
{
    // Arrange
    selection.selected_paths = selection.data_paths = 0x01;
    potr_context ctx = {};
    uint8_t packed[256] = {};
    uint8_t sealed[256] = {};
    std::vector<uint64_t> counters;
    std::vector<cplat_socket> data_paths;
    ctx.service.type = POTR_TYPE_UNICAST;
    ctx.service.path_group[0] = 1;
    ctx.service.path_group[1] = 3;
    ctx.health_interval = potr_time_setting{cplat_timespan{0, 10000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.health_timeout = potr_time_setting{cplat_timespan{0, 100000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.global.max_payload = 128;
    ctx.n_path = 2;
    ctx.sock[0] = static_cast<cplat_socket>(7);
    ctx.sock[1] = static_cast<cplat_socket>(8);
    ctx.send_wire_buf = packed;
    ctx.crypto_buf = sealed;
    ctx.crypto_buf_size = sizeof(sealed);

    // [状態確認] - グループ状態のロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.callback_mutex));

    // [状態確認] - ウィンドウのロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.send_window_mutex));

    // [状態確認] - 送信ウィンドウを初期化できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.send_window, 0, 4, 128));

    // [状態] - cplat_monotonic_time_now() から、出力に 1 秒 0 ナノ秒を設定して CPLAT_OK を返すように既定動作を設定する。
    ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
        .WillByDefault(
            [](cplat_monotonic_time *out)
            {
                *out = cplat_monotonic_time{1, 0};
                return CPLAT_OK;
            });
    ctx.started_at = cplat_monotonic_time{1, 0};
    potr_internal_tx_session_init(&ctx.tx_session);

    // [状態] - 共有の送信セッションで通番 0 までを使用済みにする。
    ctx.tx_session.next_counter_hi = 0U;
    ctx.tx_session.next_counter_lo = 1U;

    // Pre-Assert
    // [Pre-Assert確認_正常系] - DATA を 1 経路に 1 回送ること。
    // [Pre-Assert手順] - 種別ごとの送出経路を記録する。
    EXPECT_CALL(mock_porter, potr_internal_udp_sendto(_, _, _, _, _, _))
        .Times(1)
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
                }
                return POTR_OK;
            });

    // Act
    // [手順] - 起動直後の DATA を送る。
    int actual_ret = test_flush_packed(&ctx, 2);

    // Assert
    EXPECT_EQ(POTR_OK, actual_ret); // [確認_正常系] - DATA の送信が成功すること。

    // [確認_正常系] - DATA は最優先グループだけに送ること。
    EXPECT_EQ((std::vector<cplat_socket>{7}), data_paths);

    // [確認_正常系] - 共有の送信セッションの次の通番から順に採番すること。
    EXPECT_EQ((std::vector<uint64_t>{1}), counters);

    // Cleanup
    potr_internal_window_dispose(&ctx.send_window);
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.callback_mutex);
}

// TCP 切り替え時に保持範囲内の DATA を新グループへ通番順に送り直すことの確認
TEST_F(potrSendThreadEmissionTest, tcp_failover_replays_retained_window_before_new_data)
{
    // Arrange
    selection.selected_paths = selection.data_paths = 0x01;
    potr_context ctx = {};
    uint8_t packed[256] = {};
    uint8_t sealed[256] = {};
    std::vector<uint32_t> replayed;
    std::vector<cplat_socket> emitted_paths;
    int actual_ret_initial[5] = {};
    ctx.service.type = POTR_TYPE_TCP;
    ctx.service.path_group[0] = 1;
    ctx.service.path_group[1] = 2;
    ctx.health_interval = potr_time_setting{cplat_timespan{0, 10000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.health_timeout = potr_time_setting{cplat_timespan{0, 100000000}, POTR_TIME_CONTROL_VALUE, 0U};
    ctx.n_path = 2;
    ctx.global.max_payload = 128;
    ctx.send_wire_buf = packed;
    ctx.crypto_buf = sealed;
    ctx.crypto_buf_size = sizeof(sealed);
    ctx.tcp_conn_fd[0] = static_cast<cplat_socket>(7);
    ctx.tcp_conn_fd[1] = static_cast<cplat_socket>(8);
    ctx.path_logical_alive[0] = ctx.path_logical_alive[1] = 1;
    cplat_atomic_store_i32(&ctx.tcp_active_paths, 2, CPLAT_MEMORY_ORDER_RELAXED);

    // [状態確認] - グループ状態のロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.callback_mutex));

    // [状態確認] - 送信ウィンドウのロックを作成できること。
    ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.send_window_mutex));

    for (size_t i = 0; i < 2; i++)
    {
        // [状態確認] - TCP 経路ごとのロックを作成できること。
        ASSERT_EQ(CPLAT_OK, delegate_real_cplat_local_lock_create(&ctx.tcp_send_mutex[i]));
    }

    // [状態確認] - 直近 3 通番のウィンドウを用意できること。
    ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.send_window, 0, 3, 128));

    // [状態] - potr_internal_tcp_check_writable() から POTR_OK を返すように既定動作を設定する。
    ON_CALL(mock_porter, potr_internal_tcp_check_writable(_, _)).WillByDefault(Return(POTR_OK));
    potr_internal_tx_session_init(&ctx.tx_session);

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 旧経路の PING と DATA 5 件、新経路の PING と DATA 4 件の計 11 回書くこと。
    // [Pre-Assert手順] - DATA の通番と経路を保存する。
    EXPECT_CALL(mock_porter, potr_internal_tcp_send_all_locked(_, _, _, _, _, _))
        .Times(11)
        .WillRepeatedly(
            [&](potr_context *c, int path_idx, const void *wire, size_t size, size_t *, cplat_error *)
            {
                cplat_socket fd = c->tcp_conn_fd[path_idx];
                potr_packet packet = {};
                if (potr_internal_packet_parse(&packet, wire, size) == POTR_OK && packet.flags == POTR_FLAG_DATA)
                {
                    emitted_paths.push_back(fd);
                    if (fd == static_cast<cplat_socket>(8))
                    {
                        replayed.push_back(packet.seq_num);
                    }
                }
                return POTR_OK;
            });

    // Act
    // [手順] - 5 通番を送った後に旧グループを不達にして次の DATA を送る。
    for (size_t i = 0; i < 5; i++)
    {
        actual_ret_initial[i] = test_flush_packed(&ctx, 2);
    }

    ctx.path_logical_alive[0] = 0;
    selection.selected_paths = selection.data_paths = 0x02;
    selection.tcp_resend = 1;
    int actual_ret_switch = test_flush_packed(&ctx, 2);

    // Assert
    for (size_t i = 0; i < 5; i++)
    {
        EXPECT_EQ(POTR_OK, actual_ret_initial[i]); // [確認_正常系 回数=5] - 旧グループへの送信が成功すること。
    }

    EXPECT_EQ(POTR_OK, actual_ret_switch); // [確認_正常系] - 切り替え後の送信が成功すること。

    // [確認_正常系] - 直近 3 通番を古い順に送り直してから新しい通番を書くこと。
    EXPECT_EQ((std::vector<uint32_t>{2, 3, 4, 5}), replayed);

    // [確認_正常系] - DATA を選択したグループだけに送ること。
    EXPECT_EQ((std::vector<cplat_socket>{7, 7, 7, 7, 7, 8, 8, 8, 8}), emitted_paths);
    EXPECT_EQ(6U, ctx.send_window.next_seq); // [確認_正常系] - 送り直しでは DATA 通番を消費しないこと。

    // Cleanup
    potr_internal_window_dispose(&ctx.send_window);
    delegate_real_cplat_local_lock_dispose(ctx.send_window_mutex);
    delegate_real_cplat_local_lock_dispose(ctx.callback_mutex);

    for (size_t i = 0; i < 2; i++)
    {
        delegate_real_cplat_local_lock_dispose(ctx.tcp_send_mutex[i]);
    }
}
