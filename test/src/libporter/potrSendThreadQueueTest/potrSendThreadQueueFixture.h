/**
 *******************************************************************************
 *  @file           potrSendThreadQueueFixture.h
 *  @brief          送信キュー、送信ウィンドウ、送信の速さの制限の実物を使って、送信スレッドを動かす fixture です。
 *  @author         Tetsuo Honda
 *  @date           2026/12/25
 *  @version        1.0.0
 *
 *  送信スレッドの関数を、テストのスレッドで直接呼び出します。時刻は、テストが持つ仮の時刻です。\n
 *  条件変数の待ちは、仮の時刻を、予約した出来事の時刻か、待ちの期限まで進めて戻ります。
 *  このため、待つ順序と時刻が、実行するたびに同じになります。\n
 *  出来事がなく、期限もない待ちになった時点で、サービスを閉じる処理と同じく、送信スレッドへ停止を求めます。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef POTR_SEND_THREAD_QUEUE_FIXTURE_H
#define POTR_SEND_THREAD_QUEUE_FIXTURE_H

#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>

#include <cplat/net/byteorder.h>
#include <porter/infra/potr_send_limiter.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/window.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

/** ソケットへ渡したパケット 1 個です。 */
struct SentPacket
{
    int64_t at_ns;        /**< 渡した時刻 [ns]。 */
    potr_peer_id peer_id; /**< 宛先のピア。1:1 と片方向では POTR_PEER_NA。 */
    uint64_t counter;     /**< 送出番号。 */
    size_t size;          /**< データグラムの長さ。 */
    int path_idx;         /**< 経路の番号。 */
    uint32_t flags;       /**< パケットの種別。 */
    uint32_t seq;         /**< DATA では通番、REJECT では再送できない通番。 */
    int retransmit;       /**< 通信記録へ渡した、再送の印。 */
};

/** 送信キューと送信ウィンドウの実物を使うサービスを用意します。 */
class potrSendThreadQueueFixture : public testing::Test
{
  protected:
    static constexpr uint16_t kMaxPayload = 200U;
    static constexpr size_t kDepth = 64U;
    static constexpr size_t kMaxPeers = 3U;
    static constexpr int kMaxTcpPaths = 2;
    static constexpr cplat_socket kTcpFd = 101;
    static constexpr int64_t kMs = 1000000;

    // [サブ手順 名前=potrSendThreadQueueFixture.SetUp]
    void SetUp() override
    {
        // [状態] - 最大 200 バイトのペイロードを、1 経路で送るサービスを用意する。
        ctx_.service.service_id = 1001;
        ctx_.role = POTR_ROLE_SENDER;
        ctx_.global.max_payload = kMaxPayload;
        ctx_.n_path = 1;
        ctx_.max_peers = static_cast<int>(kMaxPeers);
        ctx_.peers = peers_;
        ctx_.crypto_buf_size = POTR_PACKET_HEADER_SIZE + kMaxPayload;
        crypto_buf_.resize(ctx_.crypto_buf_size);
        send_wire_buf_.resize(ctx_.crypto_buf_size);
        batch_plain_buf_.resize(POTR_SEND_BATCH_MAX_PACKETS * static_cast<size_t>(kMaxPayload));
        batch_wire_buf_.resize(POTR_SEND_BATCH_MAX_PACKETS * ctx_.crypto_buf_size);
        ctx_.crypto_buf = crypto_buf_.data();
        ctx_.send_wire_buf = send_wire_buf_.data();
        ctx_.send_batch_plain_buf = batch_plain_buf_.data();
        ctx_.send_batch_wire_buf = batch_wire_buf_.data();
        ctx_.send_batch_cap = POTR_SEND_BATCH_MAX_PACKETS;
        ctx_.trace_recorder = reinterpret_cast<potr_internal_trace_recorder *>(&recorder_token_);
        cplat_atomic_store_u64(&ctx_.flow_send_limit, POTR_FLOW_SEND_LIMIT_UNLIMITED, CPLAT_MEMORY_ORDER_RELAXED);
        potr_internal_tx_session_init(&ctx_.tx_session);
        delegate_real_cplat_local_lock_create(&ctx_.send_window_mutex);
        delegate_real_cplat_local_lock_create(&ctx_.peers_mutex);
        delegate_real_cplat_local_lock_create(&ctx_.callback_mutex);

        // [状態確認] - potr_internal_send_queue_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_queue_init(&ctx_.send_queue, kDepth, kMaxPayload));
        use_type(POTR_TYPE_UNICAST_BIDIR); // [状態] - 通信種別は、テストが変えない限り unicast_bidir とする。
        use_window(8U);                    // [状態] - 送信ウィンドウの大きさは、テストが変えない限り 8 とする。
        prepare_clock();                   // [状態] - 条件変数の待ちで、仮の時刻を進める。

        // [状態] - UDP の送出を成功させ、渡したパケットを残す。DATA は、渡した時点で相手に届いたものとする。
        prepare_sends();
    }
    // [サブ手順終了]

    void TearDown() override
    {
        potr_internal_send_limiter_dispose(&ctx_.send_limiter);
        potr_internal_send_queue_dispose(&ctx_.send_queue);
        potr_internal_window_dispose(&ctx_.send_window);

        for (potr_internal_peer_context &peer : peers_)
        {
            potr_internal_window_dispose(&peer.send_window);

            if (peer.send_window_mutex != nullptr)
            {
                delegate_real_cplat_local_lock_dispose(peer.send_window_mutex);
            }
        }

        for (int i = 0; i < kMaxTcpPaths; i++)
        {
            if (ctx_.tcp_send_mutex[i] != nullptr)
            {
                delegate_real_cplat_local_lock_dispose(ctx_.tcp_lifecycle_mutex[i]);
                delegate_real_cplat_local_lock_dispose(ctx_.tcp_send_mutex[i]);
            }
        }

        delegate_real_cplat_local_lock_dispose(ctx_.callback_mutex);
        delegate_real_cplat_local_lock_dispose(ctx_.peers_mutex);
        delegate_real_cplat_local_lock_dispose(ctx_.send_window_mutex);
    }

    /* 通信種別を変える。N:1 と GROUP では、ピア 11、12、13 を接続中にする。TCP では、2 経路を接続中にする。 */
    void use_type(potr_type type)
    {
        ctx_.service.type = type;
        ctx_.is_multi_peer = (type == POTR_TYPE_UNICAST_BIDIR_N1 || type == POTR_TYPE_UNICAST_RAW_GROUP) ? 1 : 0;
        for (size_t i = 0U; ctx_.is_multi_peer != 0 && i < kMaxPeers; i++)
        {
            peers_[i].active = 1;
            peers_[i].peer_id = 11U + i;
            peers_[i].dest_addr[0].address = cplat_hton32(0x7F000001U);
            peers_[i].dest_addr[0].port = cplat_hton16(static_cast<uint16_t>(9011U + i));
            potr_internal_tx_session_init(&peers_[i].tx_session);
            delegate_real_cplat_local_lock_create(&peers_[i].send_window_mutex);
        }

        for (int i = 0; type == POTR_TYPE_TCP && i < kMaxTcpPaths; i++)
        {
            ctx_.tcp_conn_fd[i] = kTcpFd + i;
            ctx_.tcp_conn_generation[i] = 1U + static_cast<uint64_t>(i);
            delegate_real_cplat_local_lock_create(&ctx_.tcp_send_mutex[i]);
            delegate_real_cplat_local_lock_create(&ctx_.tcp_lifecycle_mutex[i]);
        }

        cplat_atomic_store_i32(&ctx_.tcp_active_paths, (type == POTR_TYPE_TCP) ? kMaxTcpPaths : 0,
                               CPLAT_MEMORY_ORDER_RELAXED);
        use_window(8U);
    }

    /* UDP の経路の数を変える。use_type() の後に呼び出す。 */
    void use_paths(int n_paths)
    {
        ctx_.n_path = n_paths;

        for (int i = 0; i < n_paths; i++)
        {
            ctx_.dest_addr[i].address = cplat_hton32(0x7F000001U);
            ctx_.dest_addr[i].port = cplat_hton16(static_cast<uint16_t>(9001 + i));

            for (potr_internal_peer_context &peer : peers_)
            {
                peer.dest_addr[i] = peer.dest_addr[0];
            }
        }
    }

    /* 送信ウィンドウの大きさを変える。 */
    void use_window(uint16_t window_size)
    {
        potr_internal_window_dispose(&ctx_.send_window);
        EXPECT_EQ(POTR_OK, potr_internal_window_send_init(&ctx_.send_window, 0U, window_size, kMaxPayload, 1));

        for (potr_internal_peer_context &peer : peers_)
        {
            if (peer.active != 0)
            {
                potr_internal_window_dispose(&peer.send_window);
                EXPECT_EQ(POTR_OK, potr_internal_window_send_init(&peer.send_window, 0U, window_size, kMaxPayload, 1));
            }
        }
    }

    /* 送信の速さを制限する。毎秒 8 Mbit は、1 マイクロ秒に 1 バイトである。 */
    void use_rate(uint64_t rate, uint32_t burst_size)
    {
        EXPECT_EQ(POTR_OK, potr_internal_send_limiter_init(&ctx_.send_limiter, rate, burst_size));
    }

    /* 送り終えた DATA を、送信ウィンドウに count 個用意する。peer が NULL の場合は、1:1 の送信ウィンドウに置く。 */
    void hold_sent(size_t count, potr_internal_peer_context *peer = nullptr)
    {
        potr_internal_window *window = (peer != nullptr) ? &peer->send_window : &ctx_.send_window;
        const potr_internal_packet_session_hdr header = {};
        const uint8_t payload[] = {0, 0, 0, 0, 0, 1, 'r'};

        for (size_t i = 0U; i < count; i++)
        {
            potr_packet packet = {};
            EXPECT_EQ(POTR_OK, potr_internal_packet_build_packed(&packet, &header, window->next_seq, payload,
                                                                 sizeof(payload), window->window_size));
            EXPECT_EQ(POTR_OK, potr_internal_window_send_push(window, &packet));
        }
    }

    /* size バイトのメッセージを、送信キューに登録する。 */
    void push_message(size_t size, potr_peer_id peer_id = POTR_PEER_NA, uint32_t flags = 0U)
    {
        const std::vector<uint8_t> data(size, 'n');

        EXPECT_EQ(POTR_OK, potr_internal_send_queue_push(&ctx_.send_queue, peer_id, static_cast<uint16_t>(flags),
                                                         data.data(), static_cast<uint16_t>(size)));
    }

    /* 受信スレッドと同じく、再送する DATA に印を付けて、送信スレッドへ渡す。 */
    void request_resend(uint32_t seq, potr_internal_peer_context *peer = nullptr)
    {
        mark_resend(seq, peer);
        potr_internal_send_queue_request_resend(&ctx_.send_queue);
    }

    /* 再送する DATA に印だけを付ける。受信スレッドが印を付けてから、要求を知らせるまでの間に当たる。 */
    void mark_resend(uint32_t seq, potr_internal_peer_context *peer = nullptr)
    {
        const potr_internal_packet_session_hdr requester = {};

        EXPECT_EQ(POTR_OK, potr_internal_window_send_mark_resend(
                               (peer != nullptr) ? &peer->send_window : &ctx_.send_window, seq, &requester));
    }

    /* 仮の時刻が at_ns になった後の最初の待ちで、action を行う。 */
    void at(int64_t at_ns, std::function<void()> action)
    {
        events_.emplace(at_ns, std::move(action));
    }

    // [サブ手順 名前=potrSendThreadQueueFixture.runSendThread]
    void runSendThread()
    {
        cplat_thread_fn entry = nullptr;

        // [状態] - cplat_thread_create() から、登録された関数を控え、スレッドを作成せずに CPLAT_OK を返すように既定動作を設定する。
        ON_CALL(mock_cplat_, cplat_thread_create(_, _, _))
            .WillByDefault(
                [this, &entry](cplat_thread **thread, cplat_thread_fn fn, void *)
                {
                    entry = fn;
                    *thread = reinterpret_cast<cplat_thread *>(&thread_token_);
                    return CPLAT_OK;
                });

        // [手順] - potr_internal_send_thread_start() を呼び出し、登録された関数を、このスレッドで実行する。
        // [状態確認] - potr_internal_send_thread_start() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_send_thread_start(&ctx_));

        // [状態確認] - entry が nullptr でないこと。(送信スレッドの関数が登録されたことの確認)
        ASSERT_NE(nullptr, entry);
        entry(&ctx_);
    }
    // [サブ手順終了]

    /* 渡したパケットの時刻を、マイクロ秒で、渡した順に返す。 */
    std::vector<int64_t> sent_times_us() const
    {
        std::vector<int64_t> times;

        for (const SentPacket &packet : sent_)
        {
            times.push_back(packet.at_ns / 1000);
        }

        return times;
    }

    /* 渡したパケットの長さを、渡した順に返す。 */
    std::vector<size_t> sent_sizes() const
    {
        std::vector<size_t> sizes;

        for (const SentPacket &packet : sent_)
        {
            sizes.push_back(packet.size);
        }

        return sizes;
    }

    /* 渡したパケットのうち、DATA の通番を、渡した順に返す。 */
    std::vector<uint32_t> sent_seqs() const
    {
        std::vector<uint32_t> seqs;

        for (const SentPacket &packet : sent_)
        {
            if ((packet.flags & POTR_FLAG_DATA) != 0U)
            {
                seqs.push_back(packet.seq);
            }
        }

        return seqs;
    }

    testing::NiceMock<Mock_cplat> mock_cplat_;
    testing::NiceMock<Mock_porter> mock_porter_;
    potr_context ctx_ = {};
    potr_internal_peer_context peers_[kMaxPeers] = {};
    int64_t now_ns_ = 0;                                   /* 仮の時刻 [ns] */
    int64_t oversleep_ns_ = 0;                             /* 期限のある待ちが、期限を過ぎて戻る時間 [ns] */
    int clock_result_ = CPLAT_OK;                          /* 時刻の取得の結果 */
    int is_confirmed_on_send_ = 1;                         /* 渡した DATA を、その時点で届いたものとするか */
    std::function<int(const SentPacket &)> send_result_;   /* UDP の送出の結果を決める。空の場合は POTR_OK */
    std::vector<SentPacket> sent_;                         /* ソケットへ渡したパケット */
    std::vector<size_t> batches_;                          /* 1 回の呼び出しで渡したパケットの数 */
    std::multimap<int64_t, std::function<void()>> events_; /* 予約した出来事 */

  private:
    void prepare_clock()
    {
        ON_CALL(mock_cplat_, cplat_monotonic_time_now(testing::_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    if (clock_result_ == CPLAT_OK)
                    {
                        *out = cplat_monotonic_time{now_ns_ / 1000000000, now_ns_ % 1000000000};
                    }
                    return clock_result_;
                });
        ON_CALL(mock_cplat_, cplat_condvar_wait(testing::_, testing::_, testing::_))
            .WillByDefault(
                [this](cplat_condvar *, cplat_local_lock *mutex, cplat_timespan timeout)
                {
                    const bool is_infinite = cplat_timespan_is_infinity(timeout) != 0;
                    const int64_t deadline =
                        is_infinite ? INT64_MAX : now_ns_ + timeout.tv_sec * 1000000000 + timeout.tv_nsec;
                    const auto next = events_.begin();

                    if (next != events_.end() && next->first <= deadline)
                    {
                        const std::function<void()> action = next->second;
                        now_ns_ = (std::max)(now_ns_, next->first);
                        events_.erase(next);
                        /* 待つ間は排他を放す。 */
                        delegate_real_cplat_local_lock_unlock(mutex);
                        action();
                        delegate_real_cplat_local_lock_lock(mutex, cplat_timespan_infinity());
                        return CPLAT_OK;
                    }
                    if (is_infinite)
                    {
                        cplat_atomic_store_i32(&ctx_.send_thread_running, 0, CPLAT_MEMORY_ORDER_RELEASE);
                        return CPLAT_OK;
                    }
                    /* 時間 0 の待ちは、待たずに状態だけを確かめるために使われる。 */
                    now_ns_ = deadline + ((deadline > now_ns_) ? oversleep_ns_ : 0);
                    return CPLAT_ERR_TIMEOUT;
                });
    }

    void prepare_sends()
    {
        ON_CALL(mock_porter_,
                potr_internal_udp_sendto(testing::_, testing::_, testing::_, testing::_, testing::_, testing::_))
            .WillByDefault(
                [this](potr_context *, int path_idx, const void *wire, size_t size, const cplat_ipv4_endpoint *endpoint,
                       cplat_error *)
                {
                    batches_.push_back(1U);
                    return record(path_idx, wire, size, endpoint);
                });
        ON_CALL(mock_porter_,
                potr_internal_udp_sendto_multi(testing::_, testing::_, testing::_, testing::_, testing::_))
            .WillByDefault(
                [this](potr_context *, int path_idx, const cplat_socket_datagram *datagrams, size_t count, int *results)
                {
                    batches_.push_back(count);
                    for (size_t i = 0U; i < count; i++)
                    {
                        results[i] = record(path_idx, datagrams[i].buf, datagrams[i].size, datagrams[i].endpoint);
                    }
                    return POTR_OK;
                });
        ON_CALL(mock_porter_, potr_internal_tcp_send_all_locked(testing::_, testing::_, testing::_, testing::_,
                                                                testing::_, testing::_))
            .WillByDefault(
                [this](potr_context *, int path_idx, const void *wire, size_t size, size_t *sent, cplat_error *)
                {
                    const uint8_t *frame = static_cast<const uint8_t *>(wire);
                    size_t count = 0U;
                    for (size_t offset = 0U; offset < size; count++)
                    {
                        potr_packet header = {};
                        std::memcpy(&header, frame + offset, POTR_PACKET_HEADER_SIZE);
                        const size_t packet_size = POTR_PACKET_HEADER_SIZE + cplat_ntoh16(header.payload_size);
                        (void)record(path_idx, frame + offset, packet_size, nullptr);
                        offset += packet_size;
                    }
                    batches_.push_back(count);
                    *sent = size;
                    return POTR_OK;
                });

        /* 一括の送信では、すべてを渡した後にまとめて記録するため、通番で照合する。 */
        ON_CALL(mock_porter_, potr_internal_trace_point_record_send(testing::_, testing::_, testing::_, testing::_,
                                                                    testing::_, testing::_, testing::_, testing::_))
            .WillByDefault(
                [this](potr_context *, int path_idx, const potr_packet *, const uint8_t *wire, size_t size,
                       const cplat_ipv4_endpoint *endpoint, int, int retransmit)
                {
                    potr_packet packet = {};
                    EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&packet, wire, size));
                    for (SentPacket &each : sent_)
                    {
                        if (each.path_idx == path_idx && each.counter == packet.tx_counter &&
                            each.peer_id == peer_of(path_idx, endpoint))
                        {
                            each.retransmit = retransmit;
                        }
                    }
                });
        ON_CALL(mock_porter_, potr_internal_peer_find_by_id(testing::_, testing::_))
            .WillByDefault(
                [this](const potr_context *, potr_peer_id id) -> potr_internal_peer_context *
                {
                    for (potr_internal_peer_context &peer : peers_)
                    {
                        if (peer.active != 0 && peer.peer_id == id)
                        {
                            return &peer;
                        }
                    }
                    return nullptr;
                });
    }

    int record(int path_idx, const void *wire, size_t size, const cplat_ipv4_endpoint *endpoint)
    {
        potr_packet packet = {};
        SentPacket sent = {};

        EXPECT_EQ(POTR_OK, potr_internal_packet_parse(&packet, wire, size));
        sent.at_ns = now_ns_;
        sent.path_idx = path_idx;
        sent.size = size;
        sent.flags = packet.flags;
        sent.seq = ((packet.flags & POTR_FLAG_REJECT) != 0U) ? packet.ack_num : packet.seq_num;
        sent.counter = packet.tx_counter;
        sent.peer_id = peer_of(path_idx, endpoint);
        sent_.push_back(sent);

        if (is_confirmed_on_send_ != 0 && (packet.flags & POTR_FLAG_DATA) != 0U)
        {
            confirm(packet.seq_num, peer_of(path_idx, endpoint));
        }

        /* 製品では、ソケットへ渡す関数が差し引く。 */
        if (potr_internal_send_limiter_is_enabled(&ctx_.send_limiter) != 0)
        {
            (void)potr_internal_send_limiter_consume(&ctx_.send_limiter, size);
        }

        return send_result_ ? send_result_(sent) : static_cast<int>(POTR_OK);
    }

    /* 通番 seq の DATA まで、相手に届いたことを確かめた状態にする。 */
    void confirm(uint32_t seq, potr_peer_id peer_id)
    {
        potr_internal_delivery *delivery = &ctx_.delivery;

        for (potr_internal_peer_context &peer : peers_)
        {
            if (peer_id != POTR_PEER_NA && peer.peer_id == peer_id)
            {
                delivery = &peer.delivery;
            }
        }

        if (static_cast<int32_t>(seq + 1U - delivery->confirmed_seq) > 0)
        {
            delivery->confirmed_seq = seq + 1U;
        }
    }

    potr_peer_id peer_of(int path_idx, const cplat_ipv4_endpoint *endpoint) const
    {
        for (const potr_internal_peer_context &peer : peers_)
        {
            if (endpoint == &peer.dest_addr[path_idx])
            {
                return peer.peer_id;
            }
        }

        return POTR_PEER_NA;
    }

    std::vector<uint8_t> crypto_buf_;
    std::vector<uint8_t> send_wire_buf_;
    std::vector<uint8_t> batch_plain_buf_;
    std::vector<uint8_t> batch_wire_buf_;
    int recorder_token_ = 0;
    int thread_token_ = 0;
};

#endif /* POTR_SEND_THREAD_QUEUE_FIXTURE_H */
