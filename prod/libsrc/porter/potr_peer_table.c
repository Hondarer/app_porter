/**
 *******************************************************************************
 *  @file           potr_peer_table.c
 *  @brief          N:1 モード用ピア テーブルを管理する機能を実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/23
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>
#include <cplat/crt/stdlib.h>
#include <cplat/runtime/abort.h>
#include <stdlib.h>
#include <inttypes.h>
#include <string.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/porter_spec.h>

#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_delivery.h>
#include <porter/potr_peer_table.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/window.h>
#include <porter/infra/potr_result.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/trace/trace_point.h>
#include <porter/infra/potr_trace.h>
#include <cplat/crypto/random.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>

static void note_undelivered_on_free(potr_context *ctx, const potr_internal_peer_context *peer);
static void group_send_fin(potr_context *ctx, potr_internal_peer_context *peer, uint32_t paths, int is_block_fin);
static int released_session_rejects(potr_internal_released_kind kind, cplat_monotonic_time expire_at,
                                    potr_internal_u128 max_counter, const potr_internal_u128 *full_counter,
                                    cplat_monotonic_time now);
static int deadline_reached(cplat_monotonic_time now, cplat_monotonic_time deadline);
static potr_internal_released_session_entry *find_released_entry(potr_context *ctx, uint32_t member_id,
                                                                 uint32_t session_id, const cplat_utc_time *session_ts);
static potr_internal_released_session_entry *select_released_entry(potr_context *ctx, cplat_monotonic_time now);
static int peer_generate_session(potr_internal_peer_context *peer);
static int init_group_peer_send_state(const potr_context *ctx, potr_internal_peer_context *peer);
static potr_peer_id allocate_peer_id(potr_context *ctx);

/* Doxygen コメントは、宣言に記載 */

void potr_internal_peer_send_fin(potr_context *ctx, potr_internal_peer_context *peer)
{
    potr_packet fin_pkt;
    potr_internal_packet_session_hdr shdr = {0};
    uint32_t wire_target_seq = 0U;
    int has_data = 0;
    size_t wire_size;
    int i;

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = peer->session_id;
    session_ts_to_hdr(&peer->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    if (potr_internal_packet_build_fin(&fin_pkt, &shdr, potr_internal_receive_start_fin_seq(&peer->receive_start)) !=
        POTR_OK)
    {
        return;
    }

    /* 現セッションで DATA を送っている場合のみ FIN target を有効化する。 */
    cplat_local_lock_lock(peer->send_window_mutex, cplat_timespan_infinity());
    wire_target_seq = peer->send_window.next_seq;
    has_data = peer->send_has_data;
    cplat_local_lock_unlock(peer->send_window_mutex);

    if (has_data)
    {
        fin_pkt.flags |= cplat_hton16(POTR_FLAG_FIN_TARGET_VALID);
        fin_pkt.ack_num = cplat_hton32(wire_target_seq);
    }

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        uint8_t wire_buf[POTR_PACKET_HEADER_SIZE + POTR_CRYPTO_TAG_SIZE];
        int send_result;

        if (endpoint_is_unset(&peer->dest_addr[i]))
        {
            continue;
        }

        if (ctx->sock[i] == CPLAT_INVALID_SOCKET)
        {
            continue;
        }

        wire_size = sizeof(wire_buf);
        if (potr_internal_packet_seal_for_context(ctx, &peer->tx_session, &fin_pkt, wire_buf, &wire_size) != POTR_OK)
        {
            return;
        }

        /*
         * FIN は終了の通知であり、届かなくてもピアの解放を続け、相手はヘルス チェックのタイムアウトで
         * 切断を検出するため、戻り値は記録にだけ使う。
         */
        send_result = potr_internal_udp_sendto_fin(ctx, i, wire_buf, wire_size, &peer->dest_addr[i]);
        potr_internal_trace_point_send(ctx, i, &fin_pkt, wire_buf, wire_size, &peer->dest_addr[i], send_result, 0);
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_peer_table_init(potr_context *ctx)
{
    ctx->peers = (potr_internal_peer_context *)cplat_calloc((size_t)ctx->max_peers, sizeof(potr_internal_peer_context));
    if (ctx->peers == NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_internal_peer_table_init: service_id=%" PRId64 " calloc failed (max_peers=%d)",
                   ctx->service.service_id, ctx->max_peers);
        return POTR_ERR_OUT_OF_MEMORY;
    }

    if (cplat_local_lock_create(&ctx->peers_mutex) != CPLAT_OK)
    {
        cplat_free(ctx->peers);
        ctx->peers = NULL;

        /* 同期資源生成 API は詳細原因を提供しない。 */
        return POTR_ERR_UNKNOWN;
    }

    ctx->n_peers = 0;
    ctx->next_peer_id = 1U;

    if (is_group_type(ctx->service.type))
    {
        ctx->group_released = (potr_internal_released_session_entry *)cplat_calloc(
            (size_t)ctx->max_peers, sizeof(potr_internal_released_session_entry));
        if (ctx->group_released == NULL)
        {
            cplat_local_lock_dispose(ctx->peers_mutex);
            ctx->peers_mutex = NULL;
            cplat_free(ctx->peers);
            ctx->peers = NULL;
            return POTR_ERR_OUT_OF_MEMORY;
        }

        if (ctx->service.auth == POTR_AUTH_CERT)
        {
            ctx->group_handshakes = (potr_internal_group_handshake_slot *)cplat_calloc(
                (size_t)ctx->max_peers, sizeof(potr_internal_group_handshake_slot));
            if (ctx->group_handshakes == NULL)
            {
                cplat_free(ctx->group_released);
                ctx->group_released = NULL;
                cplat_local_lock_dispose(ctx->peers_mutex);
                ctx->peers_mutex = NULL;
                cplat_free(ctx->peers);
                ctx->peers = NULL;
                return POTR_ERR_OUT_OF_MEMORY;
            }
        }
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_internal_peer_table_init: service_id=%" PRId64 " max_peers=%d",
               ctx->service.service_id, ctx->max_peers);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_peer_table_dispose(potr_context *ctx)
{
    int i;

    if (ctx->group_handshakes != NULL)
    {
        for (i = 0; i < ctx->max_peers; i++)
        {
            if (ctx->group_handshakes[i].active)
            {
                potr_internal_certificate_state_dispose(&ctx->group_handshakes[i].certificate);
                ctx->group_handshakes[i].active = 0;
            }
        }

        cplat_free(ctx->group_handshakes);
        ctx->group_handshakes = NULL;
    }

    if (ctx->group_released != NULL)
    {
        cplat_free(ctx->group_released);
        ctx->group_released = NULL;
    }

    if (ctx->peers == NULL)
    {
        return;
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_internal_peer_table_dispose: service_id=%" PRId64 " n_peers=%d",
               ctx->service.service_id, ctx->n_peers);

    for (i = 0; i < ctx->max_peers; i++)
    {
        if (!ctx->peers[i].active)
        {
            continue;
        }

        potr_internal_certificate_state_dispose(&ctx->peers[i].certificate);

        /* ピアの資源を解放する。 */
        potr_internal_window_dispose(&ctx->peers[i].send_window);
        potr_internal_window_dispose(&ctx->peers[i].recv_window);
        cplat_local_lock_dispose(ctx->peers[i].send_window_mutex);
        ctx->peers[i].send_window_mutex = NULL;
        cplat_free(ctx->peers[i].frag_buf);
        ctx->peers[i].frag_buf = NULL;
        ctx->peers[i].active = 0;
    }

    cplat_local_lock_dispose(ctx->peers_mutex);
    ctx->peers_mutex = NULL;

    cplat_free(ctx->peers);
    ctx->peers = NULL;
    ctx->n_peers = 0;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_peer_table_send_fin(potr_context *ctx)
{
    int i;
    int is_group = is_group_type(ctx->service.type);

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    for (i = 0; i < ctx->max_peers; i++)
    {
        if (!ctx->peers[i].active)
        {
            continue;
        }

        if (is_group)
        {
            potr_internal_group_send_fin_to_peer(ctx, &ctx->peers[i]);
        }
        else
        {
            potr_internal_peer_send_fin(ctx, &ctx->peers[i]);
        }
    }

    cplat_local_lock_unlock(ctx->peers_mutex);
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_peer_context *potr_internal_peer_find_by_session(const potr_context *ctx, uint32_t session_id,
                                                               const cplat_utc_time *session_ts)
{
    int i;

    for (i = 0; i < ctx->max_peers; i++)
    {
        if (!ctx->peers[i].active)
        {
            continue;
        }

        if (ctx->peers[i].peer_session_id == session_id &&
            session_ts_compare(&ctx->peers[i].peer_session_ts, session_ts) == 0)
        {
            return (potr_internal_peer_context *)&ctx->peers[i];
        }
    }

    return NULL;
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_peer_context *potr_internal_peer_find_by_id(const potr_context *ctx, potr_peer_id peer_id)
{
    int i;

    for (i = 0; i < ctx->max_peers; i++)
    {
        if (ctx->peers[i].active && ctx->peers[i].peer_id == peer_id)
        {
            return (potr_internal_peer_context *)&ctx->peers[i];
        }
    }

    return NULL;
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_peer_context *potr_internal_peer_create(potr_context *ctx, const cplat_ipv4_endpoint *sender_addr,
                                                      int path_idx)
{
    int i;
    potr_internal_peer_context *peer = NULL;

    /* 最大ピア数の超過を確認する。 */
    if (potr_internal_peer_table_is_full(ctx))
    {
        char ip_str[CPLAT_IPV4_ADDR_TEXT_SIZE];

        /*
         * 受信済みのソケットの経路であり、Windows のソケットの初期化は成功済みである。宛先は CPLAT_IPV4_ADDR_TEXT_SIZE の
         * 大きさで、inet_ntop の失敗の条件 (未対応のアドレス ファミリー、容量不足) にも当たらないため、
         * 戻り値は明示的に破棄する。
         * see: https://pubs.opengroup.org/onlinepubs/9799919799/functions/inet_ntop.html
         */
        (void)cplat_ipv4_to_string(sender_addr->address, ip_str, sizeof(ip_str), NULL);
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_internal_peer_create: service_id=%" PRId64 " max_peers=%d reached, "
                   "rejecting new connection from %s:%u",
                   ctx->service.service_id, ctx->max_peers, ip_str, (unsigned)cplat_ntoh16(sender_addr->port));
        return NULL;
    }

    /* 未使用の空きスロットを探索する。 */
    for (i = 0; i < ctx->max_peers; i++)
    {
        if (!ctx->peers[i].active)
        {
            peer = &ctx->peers[i];
            break;
        }
    }

    if (peer == NULL)
    {
        /*
         * n_peers < max_peers なのに空きスロットがない。ピア表の件数と使用状態が食い違っており、
         * 続行するとピアの取り違えや二重使用につながるため、プロセスを異常終了する。
         */
        CPLAT_ABORT("ピア表の件数と使用中のスロットが一致しません");
    }

    /* スロットを初期化する。 */
    memset(peer, 0, sizeof(*peer));

    peer->peer_id = allocate_peer_id(ctx);
    peer->active = 1;

    /* ピア向けの自セッション識別子と開始時刻を生成する。 */
    if (peer_generate_session(peer) != POTR_OK)
    {
        peer->active = 0;
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "potr_internal_peer_create: service_id=%" PRId64 " session id generation failed",
                   ctx->service.service_id);
        return NULL;
    }

    /* 送受信ウィンドウを初期化する。 */
    if (potr_internal_window_send_init(&peer->send_window, 0, ctx->global.window_size,
                                       potr_internal_send_history_payload(ctx),
                                       is_reliable_udp_type(ctx->service.type)) != POTR_OK)
    {
        peer->active = 0;
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_internal_peer_create: service_id=%" PRId64 " send_window init failed",
                   ctx->service.service_id);
        return NULL;
    }

    if (potr_internal_window_init(&peer->recv_window, 0, ctx->global.window_size, ctx->recv_payload_capacity) !=
        POTR_OK)
    {
        potr_internal_window_dispose(&peer->send_window);
        peer->active = 0;
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_internal_peer_create: service_id=%" PRId64 " recv_window init failed",
                   ctx->service.service_id);
        return NULL;
    }

    if (cplat_local_lock_create(&peer->send_window_mutex) != CPLAT_OK)
    {
        potr_internal_window_dispose(&peer->recv_window);
        potr_internal_window_dispose(&peer->send_window);
        peer->active = 0;
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_internal_peer_create: send_window mutex creation failed");
        return NULL;
    }

    /* フラグメント結合バッファーを確保する。 */
    peer->frag_buf = (uint8_t *)cplat_malloc(ctx->global.max_message_size);
    if (peer->frag_buf == NULL)
    {
        potr_internal_window_dispose(&peer->recv_window);
        potr_internal_window_dispose(&peer->send_window);
        cplat_local_lock_dispose(peer->send_window_mutex);
        peer->active = 0;
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_internal_peer_create: service_id=%" PRId64 " frag_buf alloc failed",
                   ctx->service.service_id);
        return NULL;
    }

    /*
     * 送信元アドレスを最初のパスとして記録する。
     * インデックス path_idx は ctx->sock[] のインデックスに対応する。
     */
    peer->dest_addr[path_idx] = *sender_addr;
    peer->n_paths = 1;
    potr_internal_delivery_init(&peer->delivery, peer->send_window.next_seq);

    ctx->n_peers++;

    /* 新しいピアは未通知 (初期の幅) で始まるため、判定対象のピア数へ反映する。 */
    potr_internal_flow_control_peer_sync(ctx, peer);

    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO,
               "potr_internal_peer_create: service_id=%" PRId64 " peer_id=%" PRIu64 " created (n_peers=%d)",
               ctx->service.service_id, peer->peer_id, ctx->n_peers);

    return peer;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_peer_path_clear(const potr_context *ctx, potr_internal_peer_context *peer, int path_idx)
{
    if (endpoint_is_unset(&peer->dest_addr[path_idx]))
    {
        return; /* すでに未使用のスロットである */
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
               "potr_internal_peer_path_clear: service_id=%" PRId64 " peer=%" PRIu64 " path %d cleared",
               ctx->service.service_id, peer->peer_id, path_idx);

    endpoint_clear(&peer->dest_addr[path_idx]);
    potr_internal_optional_monotonic_time_clear(&peer->path_last_recv_at[path_idx]);
    peer->n_paths--;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_peer_free(potr_context *ctx, potr_internal_peer_context *peer)
{
    potr_peer_id freed_peer_id;

    if (peer == NULL || !peer->active)
    {
        return;
    }

    freed_peer_id = peer->peer_id;

    POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "potr_internal_peer_free: service_id=%" PRId64 " peer_id=%" PRIu64 " freed",
               ctx->service.service_id, freed_peer_id);

    note_undelivered_on_free(ctx, peer);

    /* 抑制の要求または送出上限を保持しているピアの数と妨げの記録から外す。スロットの再利用時の初期化では数を戻さないためである。 */
    potr_internal_flow_control_peer_untrack(ctx, peer);
    potr_internal_flow_control_peer_clear_blocking(ctx, peer);

    potr_internal_window_dispose(&peer->send_window);
    potr_internal_window_dispose(&peer->recv_window);
    cplat_local_lock_dispose(peer->send_window_mutex);

    cplat_free(peer->frag_buf);
    peer->frag_buf = NULL;

    if (ctx->service.auth == POTR_AUTH_CERT)
    {
        cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
        potr_internal_certificate_state_dispose(&peer->certificate);
        cplat_local_lock_unlock(ctx->certificate_mutex);
    }

    peer->active = 0;
    ctx->n_peers--;

    /* 送信中のピア数と順番の許可の枠から外す。peers_mutex は呼び出し元が保持済み。 */
    potr_internal_flow_control_on_peer_freed(ctx, freed_peer_id);

    /* 送信の速さの制限の残量を待っている送信スレッドに、宛先のピアがいなくなったことを確かめ直させる。 */
    potr_internal_send_queue_wake_flow(&ctx->send_queue);

    /* 閉じる処理が、このピアの確認を待っていることがある。 */
    potr_internal_delivery_notify(ctx);
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_peer_context *potr_internal_peer_create_group_fixed(potr_context *ctx,
                                                                  const potr_internal_group_member *member)
{
    int i;
    size_t p;
    potr_internal_peer_context *peer = NULL;

    if (ctx == NULL || member == NULL || potr_internal_peer_table_is_full(ctx))
    {
        return NULL;
    }

    for (i = 0; i < ctx->max_peers; i++)
    {
        if (!ctx->peers[i].active)
        {
            peer = &ctx->peers[i];
            break;
        }
    }

    if (peer == NULL)
    {
        CPLAT_ABORT("ピア表の件数と使用中のスロットが一致しません");
    }

    memset(peer, 0, sizeof(*peer));
    peer->peer_id = allocate_peer_id(ctx);
    peer->active = 1;
    peer->member_id = member->member_id;
    peer->is_fixed = 1;
    peer->recv_allocated = 0;
    peer->session_id = ctx->session_id;
    peer->session_ts = ctx->session_ts;

    if (init_group_peer_send_state(ctx, peer) != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "group_peer_create: service_id=%" PRId64 " member_id=%u reason=send_state_alloc_failed",
                   ctx->service.service_id, (unsigned)member->member_id);
        peer->active = 0;
        return NULL;
    }

    for (p = 0U; p < (size_t)POTR_MAX_PATH; p++)
    {
        if (member->path_present[p] != 0U)
        {
            peer->dest_addr[p].address = cplat_hton32(member->path_range[p].network);
            peer->dest_addr[p].port = cplat_hton16(ctx->service.port);
            peer->n_paths++;
        }
    }

    ctx->n_peers++;

    return peer;
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_peer_context *potr_internal_peer_create_group_range(potr_context *ctx, uint32_t member_id,
                                                                  const cplat_ipv4_endpoint *sender_addr, int path_idx,
                                                                  int *full_out)
{
    int i;
    potr_internal_peer_context *peer = NULL;

    if (full_out != NULL)
    {
        *full_out = 0;
    }

    if (ctx == NULL || sender_addr == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH)
    {
        return NULL;
    }

    if (potr_internal_peer_table_is_full(ctx))
    {
        char ip_str[CPLAT_IPV4_ADDR_TEXT_SIZE];

        if (full_out != NULL)
        {
            *full_out = 1;
        }

        /* 失敗してもログの表示だけに影響するため、戻り値は明示的に破棄する。 */
        (void)cplat_ipv4_to_string(sender_addr->address, ip_str, sizeof(ip_str), NULL);
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "group_peer_create: service_id=%" PRId64 " member_id=%u path=%d src=%s:%u"
                   " reason=max_peers_exceeded (max_peers=%d)",
                   ctx->service.service_id, (unsigned)member_id, path_idx, ip_str,
                   (unsigned)cplat_ntoh16(sender_addr->port), ctx->max_peers);
        return NULL;
    }

    for (i = 0; i < ctx->max_peers; i++)
    {
        if (!ctx->peers[i].active)
        {
            peer = &ctx->peers[i];
            break;
        }
    }

    if (peer == NULL)
    {
        CPLAT_ABORT("ピア表の件数と使用中のスロットが一致しません");
    }

    memset(peer, 0, sizeof(*peer));
    peer->peer_id = allocate_peer_id(ctx);
    peer->active = 1;
    peer->member_id = member_id;
    peer->is_fixed = 0;
    peer->recv_allocated = 0;
    peer->session_id = ctx->session_id;
    peer->session_ts = ctx->session_ts;

    if (init_group_peer_send_state(ctx, peer) != POTR_OK)
    {
        char ip_str[CPLAT_IPV4_ADDR_TEXT_SIZE];

        /* 失敗してもログの表示だけに影響するため、戻り値は明示的に破棄する。 */
        (void)cplat_ipv4_to_string(sender_addr->address, ip_str, sizeof(ip_str), NULL);
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "group_peer_create: service_id=%" PRId64 " member_id=%u path=%d src=%s:%u"
                   " reason=send_state_alloc_failed",
                   ctx->service.service_id, (unsigned)member_id, path_idx, ip_str,
                   (unsigned)cplat_ntoh16(sender_addr->port));
        peer->active = 0;
        return NULL;
    }

    peer->dest_addr[path_idx] = *sender_addr;
    peer->learned_path[path_idx] = 1U;
    peer->learned_addr[path_idx] = *sender_addr;
    peer->n_paths = 1;

    ctx->n_peers++;

    return peer;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_peer_ensure_recv_state(potr_context *ctx, potr_internal_peer_context *peer)
{
    if (ctx == NULL || peer == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /* 確保済みの領域は、同じ大きさのため状態だけが初期化され、失敗しない。 */
    if (potr_internal_window_init(&peer->recv_window, 0U, ctx->global.window_size, ctx->recv_payload_capacity) !=
        POTR_OK)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    if (peer->recv_allocated == 0)
    {
        peer->frag_buf = (uint8_t *)cplat_malloc(ctx->global.max_message_size);
        if (peer->frag_buf == NULL)
        {
            potr_internal_window_dispose(&peer->recv_window);
            return POTR_ERR_OUT_OF_MEMORY;
        }

        peer->recv_allocated = 1;
    }

    peer->frag_buf_size = 0U;
    peer->frag_packet_count = 0U;
    peer->frag_compressed = 0;
    peer->pending_fin = 0;
    peer->fin_target_seq = 0U;
    potr_internal_recv_gap_clear(&peer->recv_gap);
    peer->recv_rebase = POTR_INTERNAL_RECV_REBASE_ANY;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_peer_rebase_recv_window(potr_internal_peer_context *peer, uint32_t seq_num)
{
    if (peer == NULL || peer->recv_rebase == POTR_INTERNAL_RECV_REBASE_NONE)
    {
        return;
    }

    potr_internal_window_recv_reset(&peer->recv_window, seq_num);
    peer->recv_rebase = POTR_INTERNAL_RECV_REBASE_NONE;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_peer_release_recv_state(potr_internal_peer_context *peer)
{
    size_t p;

    if (peer == NULL)
    {
        return;
    }

    potr_internal_window_dispose(&peer->recv_window);
    cplat_free(peer->frag_buf);
    peer->frag_buf = NULL;
    peer->frag_buf_size = 0U;
    peer->frag_packet_count = 0U;
    peer->frag_compressed = 0;
    peer->pending_fin = 0;
    peer->fin_target_seq = 0U;
    potr_internal_recv_gap_clear(&peer->recv_gap);
    peer->recv_rebase = POTR_INTERNAL_RECV_REBASE_NONE;
    peer->recv_allocated = 0;

    /* 監視の起点を残すと、解放した後の期限の判定が、すでに終えた切断をもう一度処理する。 */
    potr_internal_optional_monotonic_time_clear(&peer->last_recv_at);

    for (p = 0U; p < (size_t)POTR_MAX_PATH; p++)
    {
        potr_internal_optional_monotonic_time_clear(&peer->path_last_recv_at[p]);
    }
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_peer_context *potr_internal_peer_find_group_fixed(const potr_context *ctx, uint32_t member_id)
{
    int i;

    if (ctx == NULL || ctx->peers == NULL || member_id == 0U)
    {
        return NULL;
    }

    for (i = 0; i < ctx->max_peers; i++)
    {
        if (ctx->peers[i].active && ctx->peers[i].is_fixed != 0 && ctx->peers[i].member_id == member_id)
        {
            return (potr_internal_peer_context *)&ctx->peers[i];
        }
    }

    return NULL;
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_peer_context *potr_internal_peer_find_group_by_session(const potr_context *ctx, uint32_t member_id,
                                                                     uint32_t session_id,
                                                                     const cplat_utc_time *session_ts)
{
    int i;

    if (ctx == NULL || ctx->peers == NULL || session_ts == NULL)
    {
        return NULL;
    }

    for (i = 0; i < ctx->max_peers; i++)
    {
        if (!ctx->peers[i].active || ctx->peers[i].peer_session_known == 0)
        {
            continue;
        }

        if (ctx->peers[i].member_id == member_id && ctx->peers[i].peer_session_id == session_id &&
            session_ts_compare(&ctx->peers[i].peer_session_ts, session_ts) == 0)
        {
            return (potr_internal_peer_context *)&ctx->peers[i];
        }
    }

    return NULL;
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_peer_context *potr_internal_peer_find_group_range_by_learned_addr(const potr_context *ctx,
                                                                                uint32_t member_id, int path_idx,
                                                                                const cplat_ipv4_endpoint *sender_addr)
{
    int i;

    if (ctx == NULL || ctx->peers == NULL || sender_addr == NULL || path_idx < 0 || path_idx >= (int)POTR_MAX_PATH)
    {
        return NULL;
    }

    for (i = 0; i < ctx->max_peers; i++)
    {
        int p;

        if (!ctx->peers[i].active || ctx->peers[i].is_fixed != 0 || ctx->peers[i].member_id != member_id)
        {
            continue;
        }

        for (p = 0; p < (int)POTR_MAX_PATH; p++)
        {
            if (ctx->peers[i].learned_path[p] != 0U && ctx->peers[i].learned_addr[p].address == sender_addr->address)
            {
                return (potr_internal_peer_context *)&ctx->peers[i];
            }
        }
    }

    return NULL;
}

/* Doxygen コメントは、宣言に記載 */

cplat_monotonic_time potr_internal_group_released_deadline(const potr_context *ctx, cplat_monotonic_time now)
{
    cplat_monotonic_time deadline = now;

    if (ctx != NULL && ctx->health_timeout.control == POTR_TIME_CONTROL_VALUE)
    {
        (void)cplat_monotonic_time_add_timespan(&now, &ctx->health_timeout.value, &deadline);
    }

    return deadline;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_group_check_released_session(potr_context *ctx, uint32_t member_id, uint32_t session_id,
                                               const cplat_utc_time *session_ts, const potr_internal_u128 *full_counter,
                                               cplat_monotonic_time now,
                                               potr_internal_released_session_entry *entry_out)
{
    const potr_internal_peer_context *fixed;
    const potr_internal_released_session_entry *entry;

    if (ctx == NULL || session_ts == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (entry_out != NULL)
    {
        memset(entry_out, 0, sizeof(*entry_out));
    }

    fixed = potr_internal_peer_find_group_fixed(ctx, member_id);
    if (fixed != NULL)
    {
        /* 固定の相手の記録はピアに持ち、受け取った最大の番号は再送攻撃の検出の窓に残す。 */
        if (fixed->released_kind != POTR_INTERNAL_RELEASED_NONE && fixed->peer_session_known != 0 &&
            group_compare_session(session_id, session_ts, fixed->peer_session_id, &fixed->peer_session_ts) == 0 &&
            released_session_rejects(fixed->released_kind, fixed->released_expire_at, fixed->replay_window.highest,
                                     full_counter, now) != 0)
        {
            return POTR_ERR_PROTOCOL;
        }

        return POTR_OK;
    }

    entry = find_released_entry(ctx, member_id, session_id, session_ts);
    if (entry == NULL)
    {
        return POTR_OK;
    }

    if (released_session_rejects(entry->kind, entry->expire_at, entry->max_counter, full_counter, now) != 0)
    {
        return POTR_ERR_PROTOCOL;
    }

    if (entry_out != NULL)
    {
        *entry_out = *entry;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_record_released_session(potr_context *ctx, potr_internal_released_kind kind,
                                                 uint32_t member_id, uint32_t session_id,
                                                 const cplat_utc_time *session_ts, potr_internal_u128 max_counter,
                                                 cplat_monotonic_time now)
{
    potr_internal_released_session_entry *entry;
    potr_internal_u128 recorded_max = max_counter;

    if (ctx == NULL || ctx->group_released == NULL || session_ts == NULL || ctx->max_peers <= 0)
    {
        return;
    }

    /* 同じセッションの相手を再び切断した場合は、同じ記録を更新する。受け取った最大の番号は小さくしない。 */
    entry = find_released_entry(ctx, member_id, session_id, session_ts);
    if (entry != NULL)
    {
        if (potr_internal_u128_compare(entry->max_counter, max_counter) > 0)
        {
            recorded_max = entry->max_counter;
        }
    }
    else
    {
        entry = select_released_entry(ctx, now);
    }

    memset(entry, 0, sizeof(*entry));
    entry->active = 1;
    entry->kind = kind;
    entry->member_id = member_id;
    entry->session_id = session_id;
    entry->session_ts = *session_ts;
    entry->max_counter = recorded_max;
    entry->created_at = now;
    entry->expire_at = potr_internal_group_released_deadline(ctx, now);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_mark_fixed_released(potr_context *ctx, potr_internal_peer_context *peer,
                                             potr_internal_released_kind kind, cplat_monotonic_time now)
{
    if (ctx == NULL || peer == NULL || peer->peer_session_known == 0)
    {
        return;
    }

    peer->released_kind = kind;
    peer->released_expire_at = potr_internal_group_released_deadline(ctx, now);

    if (peer->replay_window.known != 0)
    {
        /* 切断の前に届かなかった番号も含めて、最大の番号以下のパケットを、切断の後は受け入れない。 */
        potr_internal_replay_window_init_from_released(
            &peer->replay_window, peer->replay_window.session_id, peer->replay_window.session_tv_sec,
            peer->replay_window.session_tv_nsec, peer->replay_window.highest);
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_send_fin_to_peer(potr_context *ctx, potr_internal_peer_context *peer)
{
    if (ctx != NULL && peer != NULL)
    {
        group_send_fin(ctx, peer, POTR_INTERNAL_BLOCK_PATH_MASK, 0);
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_send_block_fin(potr_context *ctx, potr_internal_peer_context *peer, uint32_t paths)
{
    group_send_fin(ctx, peer, paths, 1);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_release_blocked_peer(potr_context *ctx, potr_internal_peer_context *peer,
                                              cplat_monotonic_time now)
{
    potr_internal_released_session_entry *entry;

    potr_internal_group_record_released_session(ctx, POTR_INTERNAL_RELEASED_EXPIRED, peer->member_id,
                                                peer->peer_session_id, &peer->peer_session_ts,
                                                peer->replay_window.highest, now);
    entry = find_released_entry(ctx, peer->member_id, peer->peer_session_id, &peer->peer_session_ts);

    if (entry != NULL)
    {
        entry->blocked_peer_id = peer->peer_id;
        memcpy(entry->blocked_addr, peer->dest_addr, sizeof(entry->blocked_addr));
    }

    potr_internal_peer_free(ctx, peer);
}

/* Doxygen コメントは、宣言に記載 */

const potr_internal_released_session_entry *potr_internal_group_find_blocked_release(const potr_context *ctx,
                                                                                     potr_peer_id peer_id)
{
    int i;

    if (ctx->group_released == NULL || peer_id == POTR_PEER_NA)
    {
        return NULL;
    }

    for (i = 0; i < ctx->max_peers; i++)
    {
        if (ctx->group_released[i].active != 0 && ctx->group_released[i].blocked_peer_id == peer_id)
        {
            return &ctx->group_released[i];
        }
    }

    return NULL;
}

/*
 * N:1 で、解放するピアに、届いたことを確かめていない DATA が残っていれば、未達を記録する。
 * ピアの切断の理由は多く、すべてが potr_internal_peer_free() を通るため、ここで 1 回だけ調べる。
 * 解放した後は、相手の番号を知る方法がない。呼び出し元は peers_mutex を保持する。
 */
static void note_undelivered_on_free(potr_context *ctx, const potr_internal_peer_context *peer)
{
    uint32_t next_seq;

    if (!is_reliable_udp_type(ctx->service.type))
    {
        return;
    }

    cplat_local_lock_lock(peer->send_window_mutex, cplat_timespan_infinity());
    next_seq = peer->send_window.next_seq;
    cplat_local_lock_unlock(peer->send_window_mutex);

    if (peer->delivery.confirmed_seq != next_seq)
    {
        potr_internal_report_undelivered(ctx, peer->peer_id, POTR_UNDELIVERED_REASON_PEER_GONE,
                                         peer->delivery.confirmed_seq, next_seq);
    }
}

/*
 * GROUP の相手へ、paths のビットが立っている経路で FIN を送る。is_block_fin は、閉塞を知らせる FIN の場合に 1 とする。
 * 閉塞の FIN には、最後の DATA を待たせる指定 (POTR_FLAG_FIN_TARGET_VALID) を付けない。閉塞では未送信の DATA を捨てるため、
 * 指定を付けると、相手は届かない DATA を待ち、監視の期限まで切断を通知しないことがあるためである。
 */
static void group_send_fin(potr_context *ctx, potr_internal_peer_context *peer, uint32_t paths, int is_block_fin)
{
    potr_packet fin_pkt;
    potr_internal_packet_session_hdr shdr = {0};
    uint32_t wire_target_seq = 0U;
    int has_data = 0;
    size_t wire_size;
    int i;

    shdr.service_id = ctx->service.service_id;
    shdr.member_id = ctx->self_member_id;
    shdr.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    if (potr_internal_packet_build_fin(&fin_pkt, &shdr, 0U) != POTR_OK)
    {
        return;
    }

    if (is_block_fin == 0)
    {
        cplat_local_lock_lock(peer->send_window_mutex, cplat_timespan_infinity());
        wire_target_seq = peer->send_window.next_seq;
        has_data = peer->send_has_data;
        cplat_local_lock_unlock(peer->send_window_mutex);
    }

    if (has_data)
    {
        fin_pkt.flags |= cplat_hton16(POTR_FLAG_FIN_TARGET_VALID);
        fin_pkt.ack_num = cplat_hton32(wire_target_seq);
    }

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        uint8_t wire_buf[POTR_PACKET_HEADER_SIZE + POTR_CRYPTO_TAG_SIZE];
        int send_result;

        if ((paths & (1U << i)) == 0U || endpoint_is_unset(&peer->dest_addr[i]) ||
            potr_internal_udp_path_is_open(ctx, i) == 0)
        {
            continue;
        }

        wire_size = sizeof(wire_buf);
        if (potr_internal_packet_seal_for_group_peer(ctx, peer, &fin_pkt, wire_buf, &wire_size) != POTR_OK)
        {
            return;
        }

        if (is_block_fin != 0)
        {
            send_result = potr_internal_udp_sendto_block_fin(ctx, i, wire_buf, wire_size, &peer->dest_addr[i]);
        }
        else
        {
            send_result = potr_internal_udp_sendto_fin(ctx, i, wire_buf, wire_size, &peer->dest_addr[i]);
        }

        potr_internal_trace_point_send(ctx, i, &fin_pkt, wire_buf, wire_size, &peer->dest_addr[i], send_result, 0);
    }
}

/*
 * 切断した相手の同じセッションから届いたパケットを破棄すべきなら 1、受理できるなら 0 を返す。
 * FIN で切断した相手は、監視の期限の間は番号によらず破棄する。
 * full_counter が NULL の場合 (暗号化なしとハンドシェイク) は、番号を比べない。
 */
static int released_session_rejects(potr_internal_released_kind kind, cplat_monotonic_time expire_at,
                                    potr_internal_u128 max_counter, const potr_internal_u128 *full_counter,
                                    cplat_monotonic_time now)
{
    if (kind == POTR_INTERNAL_RELEASED_CLOSED && deadline_reached(now, expire_at) == 0)
    {
        return 1;
    }

    return full_counter != NULL && potr_internal_u128_compare(*full_counter, max_counter) <= 0;
}

/* 単調時刻が期限に達していれば 1、達していないか比べられなければ 0 を返す。 */
static int deadline_reached(cplat_monotonic_time now, cplat_monotonic_time deadline)
{
    int order = 0;

    return cplat_monotonic_time_compare(&now, &deadline, &order) == CPLAT_OK && order >= 0;
}

/* 範囲の端局の記録のうち、メンバー ID とセッションが一致するものを返す。なければ NULL を返す。 */
static potr_internal_released_session_entry *find_released_entry(potr_context *ctx, uint32_t member_id,
                                                                 uint32_t session_id, const cplat_utc_time *session_ts)
{
    int i;

    if (ctx->group_released == NULL)
    {
        return NULL;
    }

    for (i = 0; i < ctx->max_peers; i++)
    {
        potr_internal_released_session_entry *entry = &ctx->group_released[i];

        if (entry->active != 0 && entry->member_id == member_id &&
            group_compare_session(entry->session_id, &entry->session_ts, session_id, session_ts) == 0)
        {
            return entry;
        }
    }

    return NULL;
}

/*
 * 新しい記録に使う枠を返す。空きがなければ、捨てる記録の枠を返す。
 * 監視の期限の内にある FIN の記録は、同じセッションの受け入れを止めている最中のため、ほかの記録を先に捨てる。
 * どちらの組の中でも、最も古い記録を捨てる。
 */
static potr_internal_released_session_entry *select_released_entry(potr_context *ctx, cplat_monotonic_time now)
{
    potr_internal_released_session_entry *selected = NULL;
    int selected_blocks = 0;
    int i;

    for (i = 0; i < ctx->max_peers; i++)
    {
        potr_internal_released_session_entry *entry = &ctx->group_released[i];
        int blocks;
        int order = 0;

        if (entry->active == 0)
        {
            return entry;
        }

        blocks = (entry->kind == POTR_INTERNAL_RELEASED_CLOSED && deadline_reached(now, entry->expire_at) == 0);

        if (selected == NULL || blocks < selected_blocks ||
            (blocks == selected_blocks &&
             cplat_monotonic_time_compare(&entry->created_at, &selected->created_at, &order) == CPLAT_OK && order < 0))
        {
            selected = entry;
            selected_blocks = blocks;
        }
    }

    return selected;
}

/*
 * ピアのセッション識別子と開始時刻を生成して peer に格納する。
 * 成功時は POTR_OK、乱数生成失敗時はエラー コードを返す。
 * session_id は AES-256-GCM nonce の非決定要素であり、衝突または推測は
 * (key, nonce) の再利用を招くため、暗号論的乱数源から取得する。
 */
static int peer_generate_session(potr_internal_peer_context *peer)
{
    int ret;

    ret = cplat_random_bytes(&peer->session_id, sizeof(peer->session_id));
    if (ret != CPLAT_OK)
    {
        return potr_internal_result_from_socket_result(ret, NULL);
    }

    potr_internal_tx_session_init(&peer->tx_session);
    ret = cplat_utc_time_now(&peer->session_ts);
    if (ret != CPLAT_OK)
    {
        return potr_internal_result_from_socket_result(ret, NULL);
    }

    return POTR_OK;
}

/*
 * GROUP ピアの送信ウィンドウと、それを保護するロックを生成する。
 * 成功時は POTR_OK、失敗時は生成済みの資源を戻して POTR_ERR_OUT_OF_MEMORY を返す。
 */
static int init_group_peer_send_state(const potr_context *ctx, potr_internal_peer_context *peer)
{
    if (potr_internal_window_send_init(&peer->send_window, 0U, ctx->global.window_size,
                                       potr_internal_send_history_payload(ctx),
                                       is_reliable_udp_type(ctx->service.type)) != POTR_OK)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    if (cplat_local_lock_create(&peer->send_window_mutex) != CPLAT_OK)
    {
        potr_internal_window_dispose(&peer->send_window);
        return POTR_ERR_OUT_OF_MEMORY;
    }

    return POTR_OK;
}

/*
 * 使用中でない peer_id を単調増加カウンターから生成して返す。
 * 呼び出し元は peers_mutex を取得している必要がある。
 */
static potr_peer_id allocate_peer_id(potr_context *ctx)
{
    potr_peer_id candidate = ctx->next_peer_id;
    int i;
    int in_use;

    for (;;)
    {
        /* 予約値である 0 と POTR_PEER_ALL をスキップする。 */
        if (candidate == 0 || candidate == POTR_PEER_ALL)
        {
            candidate++;
            continue;
        }

        /* 現在接続中のピアとの衝突を確認する。 */
        in_use = 0;

        for (i = 0; i < ctx->max_peers; i++)
        {
            if (ctx->peers[i].active && ctx->peers[i].peer_id == candidate)
            {
                in_use = 1;
                break;
            }
        }

        if (!in_use)
        {
            break;
        }

        candidate++;
    }

    ctx->next_peer_id = candidate + 1;

    return candidate;
}
