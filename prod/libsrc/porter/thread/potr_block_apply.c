/**
 *******************************************************************************
 *  @file           potr_block_apply.c
 *  @brief          閉塞と解除を、接続、送信待ちのデータ、受信の状態へ反映します。
 *  @author         Tetsuo Honda
 *  @date           2026/12/26
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <cplat/base/platform.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/net/socket.h>
#include <cplat/sync/atomic.h>
#include <cplat/sync/sync.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_peer_table.h>
#include <porter/potr_type_properties.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/window.h>
#include <porter/security/certificate.h>
#include <porter/security/group_key_renewal.h>
#include <porter/thread/potr_block_apply.h>
#include <porter/thread/potr_recv_thread.h>
#include <porter/trace/trace_point.h>

#include "thread_recv_session.h"
#include "thread_recv_slot.h"

/**
 *  TCP の書き込みが終わるのを待つ時間の上限 [ns] (100 ミリ秒)。
 *  相手が受信しないと書き込みは終わらないため、上限を過ぎたら、FIN を送らずに接続を閉じる。
 */
#define TCP_FIN_WAIT_NSEC INT64_C(100000000)

static int add_group_block(potr_context *ctx, const potr_internal_block_target *target);
static int remove_group_block(potr_context *ctx, const potr_internal_block_target *target);
static void block_udp_sender(potr_context *ctx, uint32_t new_paths);
static void block_tcp_sender(potr_context *ctx, uint32_t new_paths);
static void close_tcp_paths(potr_context *ctx, uint32_t paths);
static void discard_send_data_locked(potr_context *ctx);
static int build_block_fin(const potr_context *ctx, potr_packet *packet);
static void send_udp_block_fin(potr_context *ctx, uint32_t paths);
static void send_tcp_block_fin(potr_context *ctx, uint32_t paths);
static void disconnect_blocked_peer(potr_context *ctx, potr_internal_peer_context *peer);
static void disconnect_blocked_paths(potr_context *ctx, potr_internal_peer_context *peer, uint32_t new_paths);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_block_apply_initial(potr_context *ctx, const potr_block_entry *blocks, size_t count)
{
    size_t i;
    int p;

    if (count == 0U)
    {
        return POTR_OK;
    }

    if (blocks == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    for (i = 0U; i < count; i++)
    {
        potr_internal_block_target target;
        int result = potr_internal_block_resolve(ctx, blocks[i].peer, blocks[i].path_index, &target);

        if (result == POTR_OK)
        {
            result = potr_internal_block_add(ctx, &target);
        }

        if (result != POTR_OK)
        {
            return result;
        }
    }

    for (p = 0; ctx->peers != NULL && p < ctx->max_peers; p++)
    {
        if (ctx->peers[p].active != 0)
        {
            ctx->peers[p].blocked_paths = potr_internal_block_peer_paths(ctx, &ctx->peers[p]);
        }
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_block_apply_add(potr_context *ctx, const potr_internal_block_target *target)
{
    uint32_t before;
    int result;

    if (is_group_type(ctx->service.type))
    {
        return add_group_block(ctx, target);
    }

    cplat_local_lock_lock(ctx->block.operation_mutex, cplat_timespan_infinity());
    before = potr_internal_block_service_paths(ctx);

    /*
     * UDP の送信役では、記録を加えてから FIN を送るまでの間に DATA を組み立てさせないよう、送信ウィンドウのロックを取る。
     * TCP では、書き込みが終わるまでロックを取れないため、先に記録を加え、以後の書き込みを止める。
     */
    if (!is_tcp_type(ctx->service.type) && type_sends_udp_data(ctx->service.type, ctx->role))
    {
        cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
        result = potr_internal_block_add(ctx, target);

        if (result == POTR_OK)
        {
            block_udp_sender(ctx, potr_internal_block_service_paths(ctx) & ~before);
        }

        cplat_local_lock_unlock(ctx->send_window_mutex);
    }
    else
    {
        result = potr_internal_block_add(ctx, target);

        if (result == POTR_OK)
        {
            const uint32_t new_paths = potr_internal_block_service_paths(ctx) & ~before;

            if (!is_tcp_type(ctx->service.type))
            {
                /* 受信の状態は受信スレッドだけが変えるため、切断の処理を受信スレッドに任せる。 */
                uint32_t pending = new_paths;

                if (new_paths != 0U && potr_internal_block_is_service_blocked(ctx))
                {
                    pending |= POTR_INTERNAL_BLOCK_PENDING_SERVICE;
                }

                potr_internal_block_add_pending(ctx, pending);
            }
            else if (type_sends_tcp_data(ctx->service.type, ctx->role))
            {
                block_tcp_sender(ctx, new_paths);
            }
            else
            {
                close_tcp_paths(ctx, new_paths);
            }
        }
    }

    cplat_local_lock_unlock(ctx->block.operation_mutex);

    return result;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_block_apply_remove(potr_context *ctx, const potr_internal_block_target *target)
{
    int result;

    if (is_group_type(ctx->service.type))
    {
        return remove_group_block(ctx, target);
    }

    cplat_local_lock_lock(ctx->block.operation_mutex, cplat_timespan_infinity());
    result = potr_internal_block_remove(ctx, target);

    if (result == POTR_OK)
    {
        if (is_tcp_type(ctx->service.type))
        {
            cplat_local_lock_lock(ctx->tcp_state_mutex, cplat_timespan_infinity());
            cplat_condvar_broadcast(ctx->tcp_state_cv);
            cplat_local_lock_unlock(ctx->tcp_state_mutex);
        }

        potr_internal_group_key_renewal_wake(ctx);
    }

    cplat_local_lock_unlock(ctx->block.operation_mutex);

    return result;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_block_apply_peer(potr_context *ctx, potr_internal_peer_context *peer, cplat_monotonic_time now)
{
    const uint32_t before = peer->blocked_paths;
    const int was_blocked = potr_internal_block_is_peer_blocked(ctx, peer);
    uint32_t new_paths;

    peer->blocked_paths = potr_internal_block_peer_paths(ctx, peer);
    new_paths = peer->blocked_paths & ~before;

    if (new_paths == 0U || was_blocked != 0)
    {
        return 0;
    }

    if (!potr_internal_block_is_peer_blocked(ctx, peer))
    {
        disconnect_blocked_paths(ctx, peer, new_paths);
        return 0;
    }

    if (cplat_atomic_load_i32(&peer->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
    {
        potr_internal_group_send_block_fin(ctx, peer, new_paths);
    }

    disconnect_blocked_peer(ctx, peer);

    if (peer->is_fixed == 0)
    {
        potr_internal_group_release_blocked_peer(ctx, peer, now);
        return 1;
    }

    potr_internal_group_mark_fixed_released(ctx, peer, POTR_INTERNAL_RELEASED_EXPIRED, now);
    potr_internal_peer_release_recv_state(peer);

    if (ctx->service.auth == POTR_AUTH_CERT)
    {
        cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
        potr_internal_certificate_state_dispose(&peer->certificate);
        cplat_local_lock_unlock(ctx->certificate_mutex);
        potr_internal_certificate_group_forget(ctx, peer->member_id);
    }

    return 0;
}

/* GROUP の閉塞を記録し、すべてのピアへ反映する。 */
static int add_group_block(potr_context *ctx, const potr_internal_block_target *target)
{
    cplat_monotonic_time now;
    int result;
    int i;

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    result = potr_internal_block_add(ctx, target);

    for (i = 0; result == POTR_OK && i < ctx->max_peers; i++)
    {
        if (ctx->peers[i].active != 0)
        {
            /* 解放したピアはこの後に参照しないため、戻り値は明示的に破棄する。 */
            (void)potr_internal_block_apply_peer(ctx, &ctx->peers[i], now);
        }
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    return result;
}

/* GROUP の閉塞の記録を消し、残った記録による閉塞をすべてのピアへ反映する。 */
static int remove_group_block(potr_context *ctx, const potr_internal_block_target *target)
{
    int result;
    int i;

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    result = potr_internal_block_remove(ctx, target);

    for (i = 0; result == POTR_OK && i < ctx->max_peers; i++)
    {
        if (ctx->peers[i].active != 0)
        {
            ctx->peers[i].blocked_paths = potr_internal_block_peer_paths(ctx, &ctx->peers[i]);
        }
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    return result;
}

/* 片方向の UDP の送信役で、すべての経路が閉塞された場合に切断する。呼び出し元は send_window_mutex を保持する。 */
static void block_udp_sender(potr_context *ctx, uint32_t new_paths)
{
    if (new_paths == 0U || !potr_internal_block_is_service_blocked(ctx))
    {
        return;
    }

    send_udp_block_fin(ctx, new_paths);
    discard_send_data_locked(ctx);
}

/*
 * TCP の送信役で、閉塞した経路の接続を閉じる。すべての経路が閉塞された場合は、FIN を送り、未送信のデータを捨てる。
 * 一部の経路だけの閉塞では FIN を送らない。FIN を受けた受信役は、残りの経路も含めて切断するためである。
 */
static void block_tcp_sender(potr_context *ctx, uint32_t new_paths)
{
    const cplat_timespan fin_wait = {0, TCP_FIN_WAIT_NSEC};
    int is_locked;

    if (new_paths == 0U)
    {
        return;
    }

    potr_internal_block_add_pending(ctx, new_paths);

    if (!potr_internal_block_is_service_blocked(ctx))
    {
        close_tcp_paths(ctx, new_paths);
        return;
    }

    is_locked = (cplat_local_lock_lock(ctx->send_window_mutex, fin_wait) == CPLAT_OK);

    if (is_locked != 0)
    {
        send_tcp_block_fin(ctx, new_paths);
    }

    close_tcp_paths(ctx, new_paths);

    if (is_locked == 0)
    {
        /* 接続を閉じる要求で書き込みが終わるため、送信スレッドは必ずロックを解放する。 */
        cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
    }

    discard_send_data_locked(ctx);
    cplat_local_lock_unlock(ctx->send_window_mutex);
}

/* 経路の接続を閉じる要求を出す。接続のない経路では何もしない。 */
static void close_tcp_paths(potr_context *ctx, uint32_t paths)
{
    int i;

    for (i = 0; i < ctx->n_path; i++)
    {
        if ((paths & (1U << i)) != 0U)
        {
            potr_internal_tcp_conn_request_close(ctx, i, 0U);
        }
    }
}

/* 未送信のデータと再送の控えを捨て、完了を待つ送信を終わらせる。呼び出し元は send_window_mutex を保持する。 */
static void discard_send_data_locked(potr_context *ctx)
{
    potr_internal_send_queue_discard(&ctx->send_queue, POTR_ERR_BLOCKED);
    potr_internal_window_send_discard(&ctx->send_window);
    ctx->send_has_data = 0;
}

/*
 * 閉塞を知らせる FIN を組み立てる。未送信のデータと再送の控えを捨てるため、最後の DATA を待たせる指定
 * (POTR_FLAG_FIN_TARGET_VALID) を付けない。付けると、相手は届かない DATA を待ち、切断が遅れるためである。
 */
static int build_block_fin(const potr_context *ctx, potr_packet *packet)
{
    potr_internal_packet_session_hdr header = {0};

    header.service_id = ctx->service.service_id;
    header.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &header.session_tv_sec, &header.session_tv_nsec);

    return potr_internal_packet_build_fin(packet, &header, 0U);
}

/* 片方向の UDP の送信役で、paths のビットが立っている経路へ、閉塞を知らせる FIN を送る。 */
static void send_udp_block_fin(potr_context *ctx, uint32_t paths)
{
    potr_packet packet;
    int i;

    if (build_block_fin(ctx, &packet) != POTR_OK)
    {
        return;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        uint8_t wire[POTR_PACKET_HEADER_SIZE + POTR_CRYPTO_TAG_SIZE];
        size_t wire_size = sizeof(wire);
        int send_result;

        if ((paths & (1U << i)) == 0U || ctx->sock[i] == CPLAT_INVALID_SOCKET)
        {
            continue;
        }

        if (potr_internal_packet_seal_for_context(ctx, &ctx->tx_session, &packet, wire, &wire_size) != POTR_OK)
        {
            return;
        }

        /* FIN が届かなくても、相手は監視の期限で切断を検出するため、戻り値は記録にだけ使う。 */
        send_result = potr_internal_udp_sendto_block_fin(ctx, i, wire, wire_size, &ctx->dest_addr[i]);
        potr_internal_trace_point_send(ctx, i, &packet, wire, wire_size, &ctx->dest_addr[i], send_result, 0);
    }
}

/* TCP の送信役で、paths のビットが立っている経路の接続へ、閉塞を知らせる FIN を書き込む。 */
static void send_tcp_block_fin(potr_context *ctx, uint32_t paths)
{
    const cplat_timespan fin_wait = {0, TCP_FIN_WAIT_NSEC};
    potr_packet packet;
    int i;

    if (build_block_fin(ctx, &packet) != POTR_OK)
    {
        return;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        uint8_t wire[POTR_PACKET_HEADER_SIZE + POTR_CRYPTO_TAG_SIZE];
        size_t wire_size = sizeof(wire);

        if ((paths & (1U << i)) == 0U || cplat_local_lock_lock(ctx->tcp_send_mutex[i], fin_wait) != CPLAT_OK)
        {
            continue;
        }

        if (potr_internal_packet_seal_for_context(ctx, &ctx->tx_session, &packet, wire, &wire_size) == POTR_OK)
        {
            /* 書き込めなくても、続けて接続を閉じ、相手は切断を検出するため、戻り値は記録にだけ使う。 */
            int send_result = potr_internal_tcp_send_block_fin_locked(ctx, i, wire, wire_size);

            if (send_result != POTR_ERR_DISCONNECTED)
            {
                potr_internal_trace_point_send(ctx, i, &packet, wire, wire_size, NULL, send_result, 0);
            }
        }

        cplat_local_lock_unlock(ctx->tcp_send_mutex[i]);
    }
}

/* GROUP で、すべての経路が閉塞された相手の切断を通知し、未送信の DATA を捨てる。呼び出し元は peers_mutex を保持する。 */
static void disconnect_blocked_peer(potr_context *ctx, potr_internal_peer_context *peer)
{
    int i;

    /* 受信の状態を捨てる前に、待たせていた受信済みのデータを渡し終える。 */
    potr_internal_recv_release_held(ctx, peer);
    thread_recv_disconnect_peer_all_paths(ctx, peer);
    fill_path_ping_state(peer->path_ping_state, POTR_PING_STATE_UNDEFINED, POTR_MAX_PATH);
    memset((void *)peer->remote_path_ping_state, 0, sizeof(peer->remote_path_ping_state));
    potr_internal_optional_monotonic_time_clear(&peer->last_recv_at);

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        potr_internal_optional_monotonic_time_clear(&peer->path_last_recv_at[i]);
    }

    peer->send_drop_epoch++;
    peer->blocked_drop_epoch = peer->send_drop_epoch;
    potr_internal_send_queue_discard_peer(&ctx->send_queue, peer->peer_id, POTR_ERR_BLOCKED);
}

/* GROUP で、新たに閉塞された経路の切断を通知する。呼び出し元は peers_mutex を保持する。 */
static void disconnect_blocked_paths(potr_context *ctx, potr_internal_peer_context *peer, uint32_t new_paths)
{
    thread_recv_slot slot;
    int i;

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        if ((new_paths & (1U << i)) != 0U)
        {
            /* 続けて経路状態をまとめて反映するため、状態変化の戻り値は明示的に破棄する。 */
            (void)thread_recv_set_path_ping_state(&peer->path_ping_state[i], POTR_PING_STATE_UNDEFINED);
            potr_internal_optional_monotonic_time_clear(&peer->path_last_recv_at[i]);
        }
    }

    thread_recv_slot_init_peer(&slot, ctx, peer);
    thread_recv_sync_path_state(&slot);
}
