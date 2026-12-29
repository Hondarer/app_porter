/**
 *******************************************************************************
 *  @file           thread_recv_session.c
 *  @brief          受信セッションの採用判定と経路切断を行います。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <inttypes.h>

#include <cplat/base/platform.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/porter_const.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/window.h>
#include <porter/potr_path_event.h>
#include <porter/infra/potr_trace.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/net/endpoint.h>
#include <cplat/sync/sync.h>

#include "thread_recv_session.h"
#include "thread_recv_window.h"

static void slot_forget_sender_paths(thread_recv_slot *slot);
static void slot_notify_restart(thread_recv_slot *slot);
static void slot_clear_pending_data(thread_recv_slot *slot);
static void slot_forget_flow_control(thread_recv_slot *slot);
static void slot_forget_resends(thread_recv_slot *slot);
static uint32_t first_window_seq(const potr_context *ctx, const potr_packet *pkt);

/* Doxygen コメントは、宣言に記載 */

int thread_recv_session_adopt(thread_recv_slot *slot, const potr_packet *pkt)
{
    potr_context *ctx = slot->ctx;
    potr_internal_replay_window *replay_window = &ctx->replay_window;

    if (slot->peer != NULL)
    {
        replay_window = &slot->peer->replay_window;
    }

    if (!*slot->peer_session_known)
    {
        /*
         * 初回受信 (または FIN/タイムアウト後の再接続): セッション採用およびウィンドウのリセット。
         * pkt->seq_num で初期化することで、送信者の現在位置に直接同期し
         * NACK/REJECT サイクルを経ずに再加入できる。
         *   DATA 着信時: potr_internal_window_init(DATA.seq_num) → push → pop → 即時 CONNECTED
         *   PING 着信時: potr_internal_window_init(PING.seq_num) → gap スキャン範囲がゼロ → NACK なし
         * FIN/タイムアウト後は送信者が同一セッションのまま任意の seq から
         * 再開する可能性があるため pkt->seq_num を使用する。
         * TCP は、必ず 0 から始める (first_window_seq())。
         */
        if (ctx->service.encrypt_enabled)
        {
            potr_internal_replay_window_prepare(replay_window, pkt);
        }

        *slot->peer_session_id = pkt->session_id;
        session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, slot->peer_session_ts);
        *slot->peer_session_known = 1;
        potr_internal_recv_gap_clear(slot->recv_gap);
        slot_clear_pending_data(slot);
        slot_forget_flow_control(slot);
        slot_forget_resends(slot);
        slot_forget_sender_paths(slot);
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "recv[service_id=%" PRId64 "]: new session (first contact), new_id=%u seq=%u",
                   ctx->service.service_id, pkt->session_id, (unsigned)pkt->seq_num);

        /*
         * サービスまたはピアを作る時点で同じ window_size と recv_payload_capacity で確保したウィンドウの状態をリセットするだけで
         * 再確保が起きないため、戻り値は明示的に破棄する。
         */
        (void)potr_internal_window_init(slot->recv_window, first_window_seq(ctx, pkt), ctx->global.window_size,
                                        ctx->recv_payload_capacity);
        return 1;
    }

    /*
     * (セッション開始時刻, session_id) の辞書順で新旧を判定する。
     * - pkt > 既知セッション: 新セッション。return せずにフォール スルーし、
     *   関数末尾の「新セッション採用」ブロックで採用処理を行う。
     * - pkt < 既知セッション: 旧セッション。直ちに return 0 で破棄する。
     * - pkt == 既知セッション: 同一セッション。直ちに return 1 で通常受信を継続する。
     * 新セッションと判定された分岐は LOG のみで return しないため、
     * if-else チェーンを抜けた後に必ず末尾の採用ブロックに到達する。
     */
    cplat_utc_time pkt_session_ts;
    session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, &pkt_session_ts);
    int ts_cmp = session_ts_compare(&pkt_session_ts, slot->peer_session_ts);

    if (ts_cmp > 0)
    {
        /* 新セッション (セッション開始時刻が大): フォール スルーして採用する。 */
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "recv[service_id=%" PRId64 "]: new session (ts %lld.%09lld > %lld.%09lld)"
                   ", old_id=%u new_id=%u",
                   ctx->service.service_id, (long long)pkt_session_ts.tv_sec, (long long)pkt_session_ts.tv_nsec,
                   (long long)slot->peer_session_ts->tv_sec, (long long)slot->peer_session_ts->tv_nsec,
                   *slot->peer_session_id, pkt->session_id);
    }
    else if (ts_cmp < 0)
    {
        return 0; /* 旧セッション (セッション開始時刻が小): 破棄 */
    }
    else if (pkt->session_id > *slot->peer_session_id)
    {
        /* 新セッション (タイムスタンプ完全一致・session_id が大): フォール スルーして採用する。 */
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv[service_id=%" PRId64 "]: new session (id tiebreak %u > %u)",
                   ctx->service.service_id, pkt->session_id, *slot->peer_session_id);
    }
    else
    {
        /*
         * ここに到達するのはセッション開始時刻が完全一致かつ
         * session_id <= peer_session_id の場合のみ。
         * 新セッション分岐はこの else には入らない。
         */
        if (pkt->session_id == *slot->peer_session_id)
        {
            return 1; /* 同一セッション: 採用済みのため再初期化不要 */
        }
        else
        {
            return 0; /* 旧セッション (タイムスタンプ完全一致・session_id が小): 破棄 */
        }
    }

    /* 前のセッションで待たせていた受信済みのデータと、相手の再起動による切断を、状態を替える前に通知し終える。 */
    thread_recv_window_release_held(slot);
    slot_notify_restart(slot);

    /*
     * 新セッション採用: スロットを更新し、ウィンドウおよびリオーダー状態をリセットする。
     * 最初に受信したパケットの seq_num で初期化することで、送信者が先行して
     * 送信済みの seq に直接同期し、不要な NACK/REJECT サイクルを発生させない。
     * 送信者を先に起動して受信者が後から参加した場合も同様に機能する。
     * TCP は、必ず 0 から始める (first_window_seq())。
     */
    if (ctx->service.encrypt_enabled)
    {
        potr_internal_replay_window_prepare(replay_window, pkt);
    }

    *slot->peer_session_id = pkt->session_id;
    *slot->peer_session_ts = pkt_session_ts;
    potr_internal_recv_gap_clear(slot->recv_gap);
    slot_clear_pending_data(slot);
    slot_forget_flow_control(slot);
    slot_forget_resends(slot);
    slot_forget_sender_paths(slot);

    /*
     * サービスまたはピアを作る時点で同じ window_size と recv_payload_capacity で確保したウィンドウの状態をリセットするだけで
     * 再確保が起きないため、戻り値は明示的に破棄する。
     */
    (void)potr_internal_window_init(slot->recv_window, first_window_seq(ctx, pkt), ctx->global.window_size,
                                    ctx->recv_payload_capacity);

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_set_path_ping_state(cplat_atomic_u8 *state, potr_ping_state next_state)
{
    if (cplat_atomic_load_u8(state, CPLAT_MEMORY_ORDER_RELAXED) == (uint8_t)next_state)
    {
        return 0;
    }

    cplat_atomic_store_u8(state, (uint8_t)next_state, CPLAT_MEMORY_ORDER_RELAXED);

    return 1;
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_set_all_path_ping_states(cplat_atomic_u8 *states, size_t count, potr_ping_state next_state)
{
    size_t i;
    int changed = 0;

    for (i = 0; i < count; i++)
    {
        if (cplat_atomic_load_u8(&states[i], CPLAT_MEMORY_ORDER_RELAXED) != (uint8_t)next_state)
        {
            cplat_atomic_store_u8(&states[i], (uint8_t)next_state, CPLAT_MEMORY_ORDER_RELAXED);
            changed = 1;
        }
    }

    return changed;
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_disconnect_service_all_paths(potr_context *ctx)
{
    int next_states[POTR_MAX_PATH];
    potr_internal_prepared_path_events prepared;

    potr_internal_zero_path_states(next_states);
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
    potr_internal_sync_service_path_state_locked(ctx, next_states, &prepared);
    potr_internal_emit_service_path_events_locked(ctx, &prepared);
    cplat_local_lock_unlock(ctx->callback_mutex);
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_disconnect_peer_all_paths(potr_context *ctx, potr_internal_peer_context *peer)
{
    int next_states[POTR_MAX_PATH];
    potr_internal_prepared_path_events prepared;

    potr_internal_zero_path_states(next_states);
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
    potr_internal_sync_peer_path_state_locked(peer, next_states, &prepared);
    potr_internal_emit_peer_path_events_locked(ctx, peer, &prepared);
    cplat_local_lock_unlock(ctx->callback_mutex);
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_update_path_health(thread_recv_slot *slot, int path_idx)
{
    cplat_monotonic_time now;

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        cplat_atomic_store_i32(&slot->ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&slot->ctx->send_queue, POTR_ERR_IO);
        return 0;
    }

    potr_internal_optional_monotonic_time_set(slot->last_recv_at, now);
    potr_internal_optional_monotonic_time_set(&slot->path_last_recv_at[path_idx], now);

    return thread_recv_set_path_ping_state(&slot->path_ping_state[path_idx], POTR_PING_STATE_NORMAL);
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_sync_path_state(thread_recv_slot *slot)
{
    potr_context *ctx = slot->ctx;
    int next_states[POTR_MAX_PATH];
    potr_internal_prepared_path_events prepared;

    if (slot->peer != NULL)
    {
        if (is_group_type(ctx->service.type) && is_raw_type(ctx->service.type))
        {
            int k;

            for (k = 0; k < (int)POTR_MAX_PATH; k++)
            {
                uint8_t state = cplat_atomic_load_u8(&slot->peer->path_ping_state[k], CPLAT_MEMORY_ORDER_RELAXED);

                next_states[k] = (state == (uint8_t)POTR_PING_STATE_NORMAL);
            }
        }
        else
        {
            potr_internal_copy_bidir_n1_path_states(slot->peer, next_states);
        }

        cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
        potr_internal_sync_peer_path_state_locked(slot->peer, next_states, &prepared);
        potr_internal_emit_peer_path_events_locked(ctx, slot->peer, &prepared);
        cplat_local_lock_unlock(ctx->callback_mutex);

        if (!is_raw_type(ctx->service.type))
        {
            potr_internal_path_group_result selection;

            /*
             * 経路状態の変化をグループの状態へ反映する目的だけで呼び、失敗 (時計の取得の失敗) は次の送信の経路選択と
             * 受信スレッドの周期処理が検出するため、戻り値は明示的に破棄する。
             */
            (void)potr_internal_path_group_select(ctx, slot->peer, &selection);
        }

        return;
    }

    if (is_tcp_type(ctx->service.type))
    {
        potr_internal_copy_tcp_path_states(ctx, next_states);
    }
    else if (type_uses_mutual_ping(ctx->service.type))
    {
        potr_internal_copy_bidir_udp_path_states(ctx, next_states);
    }
    else
    {
        potr_internal_copy_oneway_path_states(ctx, next_states);
    }

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
    potr_internal_sync_service_path_state_locked(ctx, next_states, &prepared);
    potr_internal_emit_service_path_events_locked(ctx, &prepared);
    cplat_local_lock_unlock(ctx->callback_mutex);
    potr_internal_path_group_result selection;

    /*
     * 経路状態の変化をグループの状態へ反映する目的だけで呼び、失敗 (時計の取得の失敗) は次の送信の経路選択と
     * 受信スレッドの周期処理が検出するため、戻り値は明示的に破棄する。
     */
    (void)potr_internal_path_group_select(ctx, NULL, &selection);
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_infer_remote_path_state_from_data(thread_recv_slot *slot, int path_idx)
{
    potr_context *ctx = slot->ctx;

    if (slot->peer == NULL && !type_uses_mutual_ping(ctx->service.type))
    {
        return;
    }

    if (cplat_atomic_load_u8(&slot->path_ping_state[path_idx], CPLAT_MEMORY_ORDER_RELAXED) != POTR_PING_STATE_NORMAL ||
        slot->remote_path_ping_state[path_idx] != POTR_PING_STATE_UNDEFINED)
    {
        return;
    }

    slot->remote_path_ping_state[path_idx] = POTR_PING_STATE_NORMAL;
    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
               "recv[service_id=%" PRId64 "]: peer=%" PRIu64 " DATA on path=%d infers remote path state NORMAL",
               ctx->service.service_id, slot->peer_id, path_idx);
    thread_recv_sync_path_state(slot);
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_learn_sender_path(thread_recv_slot *slot, int path_idx, const cplat_ipv4_endpoint *sender)
{
    potr_context *ctx = slot->ctx;

    if (slot->peer != NULL)
    {
        if (!endpoint_is_unset(&slot->dest_addr[path_idx]))
        {
            slot->dest_addr[path_idx].port = sender->port;
        }
        else
        {
            slot->dest_addr[path_idx] = *sender;
            slot->peer->n_paths++;
            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "n1_update_path_recv: peer=%" PRIu64 " path %d learned",
                       slot->peer->peer_id, path_idx);
        }

        return;
    }

    ctx->peer_port[path_idx] = sender->port;
    ctx->peer_address[path_idx] = sender->address;

    if (type_uses_mutual_ping(ctx->service.type))
    {
        if (ctx->service.src_addr[0][0] == '\0' && slot->dest_addr[path_idx].address == 0)
        {
            slot->dest_addr[path_idx].address = sender->address;
        }

        if (slot->dest_addr[path_idx].port == 0)
        {
            slot->dest_addr[path_idx].port = sender->port;
        }
    }
}

/*
 * UDP の 1:1 で、前のセッションから学習した送信元と受信の時刻を、全経路で忘れる。
 * 相手の再起動では送信元のポートが変わりうるため、宛先を残すと、新しいセッションの相手へ PING が届かず、
 * 接続を確かめられない。続く受信の処理が、受信した経路から学習し直す。
 */
static void slot_forget_sender_paths(thread_recv_slot *slot)
{
    int i;

    if (slot->peer != NULL || is_tcp_type(slot->ctx->service.type))
    {
        return;
    }

    for (i = 0; i < slot->ctx->n_path; i++)
    {
        potr_internal_forget_sender_path(slot->ctx, i);
    }
}

/*
 * UDP の 1:1 で、より新しいセッションの採用 (相手の再起動) を切断として通知し、経路の受信状態を不定へ戻す。
 * 接続は、続く有効な受信が、種別ごとの条件で通知する。すでに切断を通知している場合は、何も通知しない。
 * TCP は接続が切れることで相手の再起動を通知し、N:1 はセッションごとに別のピアとするため、対象としない。
 */
static void slot_notify_restart(thread_recv_slot *slot)
{
    if (slot->peer != NULL || is_tcp_type(slot->ctx->service.type))
    {
        return;
    }

    /* 割り込みの PING は、続く受信の処理が経路の受信状態を更新した時点で要求するため、戻り値は明示的に破棄する。 */
    (void)thread_recv_set_all_path_ping_states(slot->path_ping_state, POTR_MAX_PATH, POTR_PING_STATE_UNDEFINED);
    memset(slot->remote_path_ping_state, 0, POTR_MAX_PATH);
    thread_recv_disconnect_service_all_paths(slot->ctx);
}

/* 保留中の FIN と、前の UDP セッションで結合中だった断片を破棄する。 */
static void slot_clear_pending_data(thread_recv_slot *slot)
{
    *slot->pending_fin = 0;
    *slot->fin_target_seq = 0;

    if (!is_tcp_type(slot->ctx->service.type))
    {
        *slot->frag_buf_size = 0U;
        *slot->frag_packet_count = 0U;
        *slot->frag_compressed = 0;
    }
}

/*
 * 新しいセッションを採用したため、その相手から受けていた抑制の要求を取り消し、送出上限を未通知 (初期の幅) へ戻す。
 * 送出上限は相手の受信の位置に基づく値であり、別のセッションには当てはまらないためである。
 * N:1 モードのピアは、呼び出し元が peers_mutex を保持している。
 */
static void slot_forget_flow_control(thread_recv_slot *slot)
{
    /* TCP は接続スレッドが接続単位で初期化する。初回 DATA より先に受けた通知も維持する。 */
    if (is_tcp_type(slot->ctx->service.type))
    {
        return;
    }

    uint32_t next_seq;

    if (slot->peer != NULL)
    {
        cplat_local_lock_lock(slot->peer->send_window_mutex, cplat_timespan_infinity());
        next_seq = slot->peer->send_window.next_seq;
        cplat_local_lock_unlock(slot->peer->send_window_mutex);

        potr_internal_optional_monotonic_time_clear(&slot->peer->flow_first_limit_at);
        potr_internal_flow_control_peer_request_set(slot->peer, potr_internal_optional_monotonic_time_none(), 0U);
        slot->peer->flow_send_limit = POTR_FLOW_SEND_LIMIT_UNNOTIFIED | (uint64_t)next_seq;
        potr_internal_optional_monotonic_time_clear(&slot->peer->flow_limit_stalled_at);
        potr_internal_optional_monotonic_time_clear(&slot->peer->flow_query_next_at);
        slot->peer->flow_query_interval = cplat_timespan_zero();
        potr_internal_flow_control_peer_clear_blocking(slot->ctx, slot->peer);
        potr_internal_flow_control_peer_sync(slot->ctx, slot->peer);
        return;
    }

    if (type_uses_shared_destination(slot->ctx->service.type))
    {
        return;
    }

    cplat_local_lock_lock(slot->ctx->send_window_mutex, cplat_timespan_infinity());
    next_seq = slot->ctx->send_window.next_seq;
    cplat_local_lock_unlock(slot->ctx->send_window_mutex);

    cplat_local_lock_lock(slot->ctx->flow_limit_mutex, cplat_timespan_infinity());
    (void)potr_internal_atomic_optional_monotonic_time_store(&slot->ctx->flow_first_limit_at,
                                                             potr_internal_optional_monotonic_time_none());
    potr_internal_flow_control_request_set_locked(slot->ctx, potr_internal_optional_monotonic_time_none(), 0U);
    cplat_atomic_store_u64(&slot->ctx->flow_send_limit, POTR_FLOW_SEND_LIMIT_UNNOTIFIED | (uint64_t)next_seq,
                           CPLAT_MEMORY_ORDER_RELEASE);
    cplat_local_lock_unlock(slot->ctx->flow_limit_mutex);
}

/*
 * 前のセッションの相手に求められ、送信スレッドへ渡したまま送っていない再送を取り消す。
 * 新しいセッションの相手は、最初に受けたパケットの通番から受信を始めるため、前のセッションの相手のための再送が届くと、
 * 古い通番から始めることになるためである。
 */
static void slot_forget_resends(thread_recv_slot *slot)
{
    if (!is_bidirectional_udp_type(slot->ctx->service.type))
    {
        return;
    }

    cplat_local_lock_lock(slot->send_window_mutex, cplat_timespan_infinity());
    potr_internal_window_send_clear_all_resends(slot->send_window);
    cplat_local_lock_unlock(slot->send_window_mutex);
}

/*
 * 採用したセッションの受信ウィンドウを始める通番を返す。
 * TCP の送信側は、接続のたびに 0 から番号を付ける。複数の経路では、後の番号が先に届くことがあるため、最初に届いた番号から
 * 始めると、その前のデータを受け取ったものとして扱う。ほかの種別は、送信者の現在の位置から始める。
 */
static uint32_t first_window_seq(const potr_context *ctx, const potr_packet *pkt)
{
    return is_tcp_type(ctx->service.type) ? 0U : pkt->seq_num;
}
