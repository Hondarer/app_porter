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

#include <porter/potr_context.h>
#include <porter/potr_peer_table.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/window.h>
#include <porter/infra/potr_result.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/trace/trace_point.h>
#include <porter/infra/potr_trace.h>
#include <cplat/crypto/random.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>

static int peer_generate_session(potr_internal_peer_context *peer);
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

    if (potr_internal_packet_build_fin(&fin_pkt, &shdr) != POTR_OK)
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
        send_result = potr_internal_udp_sendto(ctx, i, wire_buf, wire_size, &peer->dest_addr[i], NULL);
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

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "potr_internal_peer_table_init: service_id=%" PRId64 " max_peers=%d",
               ctx->service.service_id, ctx->max_peers);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_peer_table_dispose(potr_context *ctx)
{
    int i;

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

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    for (i = 0; i < ctx->max_peers; i++)
    {
        if (ctx->peers[i].active)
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
    if (ctx->n_peers >= ctx->max_peers)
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
    if (potr_internal_window_init(&peer->send_window, 0, ctx->global.window_size, ctx->global.max_payload) != POTR_OK)
    {
        peer->active = 0;
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "potr_internal_peer_create: service_id=%" PRId64 " send_window init failed",
                   ctx->service.service_id);
        return NULL;
    }

    if (potr_internal_window_init(&peer->recv_window, 0, ctx->global.window_size, ctx->global.max_payload) != POTR_OK)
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
