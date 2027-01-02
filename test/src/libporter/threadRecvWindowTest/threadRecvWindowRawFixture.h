/**
 *******************************************************************************
 *  @file           threadRecvWindowRawFixture.h
 *  @brief          RAW の受信ウィンドウの試験で共有する fixture と補助の型を定義します。
 *
 *  片方向の RAW (unicast_raw) と GROUP の RAW (unicast_raw_group) は、同じ関数で受信ウィンドウを扱います。
 *
 *******************************************************************************
 */
#ifndef THREAD_RECV_WINDOW_RAW_FIXTURE_H
#define THREAD_RECV_WINDOW_RAW_FIXTURE_H

#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif /* PLATFORM_WINDOWS */
#include <testfw.h>
#include <mock_cplat.h>
#include <mock_porter.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
extern "C"
{
#include <porter/potr_path_event.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/window.h>
#include <porter_test_owned_lock.h>
#include "thread_recv_window.h"
}
#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

using namespace testing;

/** 欠番の待機期限 [ms]。 */
inline constexpr int64_t kReorderTimeoutMs = 50;

/** 受信ウィンドウの基点の初期値。 */
inline constexpr uint32_t kFirstSeq = 100U;

/** 受信ウィンドウの大きさ (パケット数)。 */
inline constexpr uint16_t kWindowSize = 8U;

/** 通知の種類、ピア ID、DATA の内容。 */
struct Notice
{
    potr_event event;
    uint32_t path = 0U; /**< 経路の通知の経路番号。比較には含めません。 */
    potr_peer_id peer_id;
    std::string payload;

    Notice(potr_event notice_event, potr_peer_id notice_peer_id, const std::string &notice_payload)
        : event(notice_event), peer_id(notice_peer_id), payload(notice_payload)
    {
    }

    bool operator==(const Notice &other) const
    {
        return event == other.event && peer_id == other.peer_id && payload == other.payload;
    }
};

/** accept_outer に渡す、パック済みペイロード 1 件の DATA パケット。 */
struct DataPacket
{
    std::vector<uint8_t> body;
    potr_packet packet = {};

    DataPacket(uint32_t seq_num, const std::string &text)
    {
        const uint16_t elem_flags = cplat_hton16(0U);
        const uint32_t elem_size = cplat_hton32(static_cast<uint32_t>(text.size()));

        body.resize(POTR_PAYLOAD_ELEM_HDR_SIZE + text.size());
        std::memcpy(body.data(), &elem_flags, sizeof(elem_flags));
        std::memcpy(body.data() + sizeof(elem_flags), &elem_size, sizeof(elem_size));
        std::memcpy(body.data() + POTR_PAYLOAD_ELEM_HDR_SIZE, text.data(), text.size());
        packet.service_id = 101;
        packet.seq_num = seq_num;
        packet.flags = POTR_FLAG_DATA;
        packet.payload_size = static_cast<uint16_t>(body.size());
        packet.protocol_version = POTR_PROTOCOL_VERSION;
        packet.payload = body.data();
    }
};

/** 平文の NACK が求めている通番を、小さい順に返す。 */
inline std::vector<uint32_t> requestedSequences(const potr_packet &nack)
{
    std::vector<uint32_t> sequences;

    EXPECT_NE(0, nack_is_well_formed(&nack));

    for (uint32_t i = 0U; i < POTR_NACK_BITMAP_BITS; i++)
    {
        if (nack_bitmap_test(nack.payload + POTR_NACK_OFF_BITMAP, i) != 0)
        {
            sequences.push_back(nack.ack_num + i);
        }
    }

    return sequences;
}

class threadRecvWindowRawTest : public Test
{
  protected:
    // [サブ手順 名前=threadRecvWindowRawTest.SetUp]
    void SetUp() override
    {
        current_instance = this;

        // [状態] - 現在時刻を、ナノ秒部が待つ時間の倍数でない時刻にする。(待つ時間を分散させた場合に、期限が変わるようにするため)
        now = cplat_monotonic_time{1000, 7000000};
        ctx.role = POTR_ROLE_RECEIVER;
        ctx.service.service_id = 101;
        ctx.service.type = POTR_TYPE_UNICAST_RAW;
        ctx.global.window_size = kWindowSize;
        ctx.global.max_payload = 64U;
        ctx.recv_payload_capacity = 64U;
        ctx.reorder_wait = cplat_timespan{0, kReorderTimeoutMs * 1000000};
        ctx.n_path = 2;

        // 通知スレッドを起動せず (ctx.notifications が nullptr)、通知をコールバックへ同期的に渡す。
        ctx.callback = &threadRecvWindowRawTest::onRecvEvent;

        // [状態確認] - potr_internal_callback_mutex_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_callback_mutex_init(&ctx));

        // [状態] - 既知のセッションと再送攻撃の検出の窓を持つ、2 経路の unicast_raw の受信者を用意する。
        useServiceSlot();

        ON_CALL(mock_cplat, cplat_monotonic_time_now(_))
            .WillByDefault(
                [this](cplat_monotonic_time *out)
                {
                    *out = now;
                    return CPLAT_OK;
                }); // [状態] - cplat_monotonic_time_now() から、テストが進める時刻を返すように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_fin_pending_reached(_, _))
            .WillByDefault(
                [](const thread_recv_slot *recv_slot, uint32_t *target_out)
                {
                    *target_out = *recv_slot->fin_target_seq;
                    return static_cast<int>(*recv_slot->pending_fin != 0 &&
                                            recv_slot->recv_window->next_seq == *recv_slot->fin_target_seq);
                }); // [状態] - thread_recv_fin_pending_reached() が、製品と同じ条件で判定するように既定動作を設定する。

        // [状態] - thread_recv_slot_deliver_payload_elem() が、接続済みの DATA を配送として記録するように既定動作を設定する。
        ON_CALL(mock_porter, thread_recv_slot_deliver_payload_elem(_, _))
            .WillByDefault(
                [this](thread_recv_slot *recv_slot, const potr_packet *elem)
                {
                    if (cplat_atomic_load_i32(recv_slot->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
                    {
                        notices.push_back(
                            {POTR_EVENT_DATA, recv_slot->peer_id,
                             std::string(reinterpret_cast<const char *>(elem->payload), elem->payload_size)});
                    }
                });
    }
    // [サブ手順終了]

    // [サブ手順 名前=threadRecvWindowRawTest.TearDown]
    void TearDown() override
    {
        potr_internal_window_dispose(&ctx.recv_window);
        potr_internal_window_dispose(&peer.recv_window);
        potr_internal_callback_mutex_dispose(&ctx);
        current_instance = nullptr;
    }
    // [サブ手順終了]

    /** 受信状態のビューを、サービスが持つ受信状態に向ける。 */
    void useServiceSlot()
    {
        ASSERT_EQ(POTR_OK, potr_internal_window_init(&ctx.recv_window, kFirstSeq, kWindowSize, 64U));
        ctx.peer_session_known = 1;
        slot = {};
        slot.ctx = &ctx;
        slot.peer_id = POTR_PEER_NA;
        slot.recv_window = &ctx.recv_window;
        slot.peer_session_id = &ctx.peer_session_id;
        slot.peer_session_ts = &ctx.peer_session_ts;
        slot.peer_session_known = &ctx.peer_session_known;
        slot.recv_gap = &ctx.recv_gap;
        slot.pending_fin = &ctx.pending_fin;
        slot.fin_target_seq = &ctx.fin_target_seq;
        slot.frag_buf_size = &ctx.frag_buf_size;
        slot.frag_packet_count = &ctx.frag_packet_count;
        slot.frag_compressed = &ctx.frag_compressed;
        slot.frag_first_seq = &ctx.frag_first_seq;
        slot.receive_start = &ctx.receive_start;
        slot.peer_window_size = &ctx.peer_window_size;
        slot.health_alive = &ctx.health_alive;
        slot.last_recv_at = &ctx.last_recv_at;
        slot.path_last_recv_at = ctx.path_last_recv_at;
        slot.path_ping_state = ctx.path_ping_state;
        slot.remote_path_ping_state = ctx.remote_path_ping_state;
    }

    // [サブ手順 名前=threadRecvWindowRawTest.UseGroupPeer]
    void UseGroupPeer()
    {
        ctx.service.type = POTR_TYPE_UNICAST_RAW_GROUP;
        ctx.role = POTR_ROLE_MEMBER;
        ctx.is_multi_peer = 1;
        peer.peer_id = 7U;
        peer.active = 1;
        peer.member_id = 3U;
        peer.recv_allocated = 1;
        peer.peer_session_known = 1;
        peer.replay_window.known = 1;

        // [状態] - 既知のセッションと再送攻撃の検出の窓を持つ、unicast_raw_group のピア (ピア ID 7) を用意する。
        // [状態確認] - potr_internal_window_init() の戻り値が POTR_OK であること。
        ASSERT_EQ(POTR_OK, potr_internal_window_init(&peer.recv_window, kFirstSeq, kWindowSize, 64U));
        slot.peer = &peer;
        slot.peer_id = peer.peer_id;
        slot.recv_window = &peer.recv_window;
        slot.peer_session_id = &peer.peer_session_id;
        slot.peer_session_ts = &peer.peer_session_ts;
        slot.peer_session_known = &peer.peer_session_known;
        slot.recv_gap = &peer.recv_gap;
        slot.pending_fin = &peer.pending_fin;
        slot.fin_target_seq = &peer.fin_target_seq;
        slot.frag_buf_size = &peer.frag_buf_size;
        slot.frag_packet_count = &peer.frag_packet_count;
        slot.frag_compressed = &peer.frag_compressed;
        slot.frag_first_seq = &peer.frag_first_seq;
        slot.receive_start = &peer.receive_start;
        slot.peer_window_size = &peer.peer_window_size;
        slot.health_alive = &peer.health_alive;
        slot.last_recv_at = &peer.last_recv_at;
        slot.path_last_recv_at = peer.path_last_recv_at;
        slot.path_ping_state = peer.path_ping_state;
        slot.remote_path_ping_state = peer.remote_path_ping_state;
    }
    // [サブ手順終了]

    /** 指定した時間だけ、テストの時刻を進める。 */
    void advanceMs(int64_t milliseconds)
    {
        now.tv_nsec += milliseconds * 1000000;
        now.tv_sec += now.tv_nsec / 1000000000;
        now.tv_nsec %= 1000000000;
    }

    /** 通知のうち、指定した種類の件数を返す。 */
    size_t countEvent(potr_event event) const
    {
        size_t count = 0U;

        for (const Notice &notice : notices)
        {
            if (notice.event == event)
            {
                count++;
            }
        }

        return count;
    }

    static void onRecvEvent(int64_t, potr_peer_id peer_id, potr_event event, const void *, size_t size)
    {
        if (current_instance != nullptr)
        {
            current_instance->notices.push_back({event, peer_id, ""});
            current_instance->notices.back().path = static_cast<uint32_t>(size);
        }
    }

    NiceMock<Mock_cplat> mock_cplat;
    NiceMock<Mock_porter> mock_porter;
    potr_context ctx = {};
    potr_internal_peer_context peer = {};
    thread_recv_slot slot = {};
    cplat_monotonic_time now = {};
    std::vector<Notice> notices;
    static inline threadRecvWindowRawTest *current_instance = nullptr;
};

#endif /* THREAD_RECV_WINDOW_RAW_FIXTURE_H */
