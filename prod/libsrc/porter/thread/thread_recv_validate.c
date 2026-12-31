/**
 *******************************************************************************
 *  @file           thread_recv_validate.c
 *  @brief          受信パケットの暗号認証と UDP 送信元の照合を行います。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <string.h>
#include <cplat/runtime/memory_lock.h>
#include <inttypes.h>
#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/receiver_report.h>
#include <porter/infra/potr_trace.h>
#include <cplat/net/byteorder.h>

#include "thread_recv_validate.h"

static int is_cert_group_key_packet(const potr_context *ctx, const potr_packet *pkt);
static void release_receiver_locked(potr_context *ctx, potr_internal_receiver *receiver);
static potr_internal_u128 expected_counter_for_packet(potr_context *ctx, const potr_packet *pkt);
static potr_internal_certificate_state *find_cert_state_locked(potr_context *ctx, const potr_packet *pkt,
                                                                 potr_internal_receiver **receiver_out);

/* Doxygen コメントは、宣言に記載 */

int thread_recv_authenticate_packet(potr_context *ctx, potr_packet *pkt, const uint8_t *wire_hdr,
                                    const char *log_prefix, int path_idx)
{
    uint8_t dummy[1];
    uint8_t *plaintext = ctx->recv_crypto_buf;
    size_t capacity = ctx->recv_payload_capacity;
    const uint8_t *key = NULL;
    uint8_t base_secret[POTR_CRYPTO_KEY_SIZE] = {0};
    uint8_t derived_key[POTR_CRYPTO_KEY_SIZE] = {0};
    int auth_failed = 0;
    int uses_cert_peer_secret = 0;
    int uses_group_secret = 0;
    int uses_psk_secret = 0;
    int ret;

    if (pkt->flags & (POTR_FLAG_HANDSHAKE | POTR_FLAG_KEY | POTR_FLAG_KEY_ACK))
    {
        return POTR_ERR_PROTOCOL;
    }

    if (ctx->service.auth == POTR_AUTH_CERT)
    {
        potr_internal_u128 expected;
        potr_internal_u128 full_counter;
        potr_internal_u128 generation;

        if (!(pkt->flags & POTR_FLAG_ENCRYPTED))
        {
            return POTR_ERR_PROTOCOL;
        }

        uses_group_secret = is_cert_group_key_packet(ctx, pkt);
        uses_cert_peer_secret = !uses_group_secret;

        /* グループ鍵での受信を止めているかは、鍵ごとに数えているため、鍵を選ぶ処理が判定する。 */
        if (uses_cert_peer_secret && ctx->certificate_mutex != NULL && ctx->callback_mutex != NULL)
        {
            potr_internal_certificate_state *state;
            int stopped = 0;

            cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
            cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
            state = find_cert_state_locked(ctx, pkt, NULL);
            if (state != NULL)
            {
                stopped = potr_internal_auth_failure_is_stopped(&state->auth_failures);
            }

            cplat_local_lock_unlock(ctx->callback_mutex);
            cplat_local_lock_unlock(ctx->certificate_mutex);

            if (stopped != 0)
            {
                return POTR_ERR_PROTOCOL;
            }
        }

        ret = potr_internal_certificate_key(ctx, NULL, pkt, 0, base_secret, NULL);
        if (ret != POTR_OK)
        {
            cplat_secure_zero(base_secret, sizeof(base_secret));
            return ret;
        }

        /*
         * 認証の前にヘッダーの 96 ビット番号から完全な番号を復元し、その世代の鍵を導出する。
         * 照合に合格するまで番号は偽造できるため、最大の番号と窓はここでは更新しない。更新すると、大きい番号を
         * 書いた偽のパケットで窓が先へ進み、正しい相手のパケットを破棄し続ける。
         */
        expected = expected_counter_for_packet(ctx, pkt);
        full_counter = potr_internal_u128_reconstruct(expected, pkt->tx_counter_high, pkt->tx_counter);
        generation = potr_internal_u128_key_generation(full_counter);

        if (uses_group_secret)
        {
            ret = potr_internal_group_derive_session_key(base_secret, pkt->service_id, pkt->member_id,
                                                         pkt->session_tv_sec, pkt->session_tv_nsec, pkt->session_id,
                                                         POTR_INTERNAL_PSK_DEST_SHARED, 0U, generation, derived_key);
        }
        else
        {
            ret = potr_internal_cert_derive_session_key(
                base_secret, pkt->service_id, pkt->member_id, pkt->session_tv_sec, pkt->session_tv_nsec,
                pkt->session_id, POTR_INTERNAL_PSK_DEST_UNICAST, ctx->self_member_id, generation, derived_key);
        }

        cplat_secure_zero(base_secret, sizeof(base_secret));

        if (ret != POTR_OK)
        {
            cplat_secure_zero(derived_key, sizeof(derived_key));
            return ret;
        }

        key = derived_key;
    }
    else if (ctx->service.encrypt_enabled || (pkt->flags & POTR_FLAG_ENCRYPTED))
    {
        potr_internal_psk_dest_kind dest_kind = potr_internal_psk_packet_dest(ctx->service.type, ctx->role, 0);
        potr_internal_u128 expected;
        potr_internal_u128 full_counter;
        potr_internal_u128 generation;

        uses_psk_secret = 1;

        if (potr_internal_auth_failure_is_stopped(&ctx->auth_failures) != 0)
        {
            return POTR_ERR_PROTOCOL;
        }

        /*
         * 認証の前にヘッダーの 96 ビット番号から完全な番号を復元し、その世代の鍵を導出する。
         * 照合に合格するまで番号は偽造できるため、最大の番号と窓はここでは更新しない。更新すると、大きい番号を
         * 書いた偽のパケットで窓が先へ進み、正しい相手のパケットを破棄し続ける。
         */
        expected = expected_counter_for_packet(ctx, pkt);
        full_counter = potr_internal_u128_reconstruct(expected, pkt->tx_counter_high, pkt->tx_counter);
        generation = potr_internal_u128_key_generation(full_counter);

        ret = potr_internal_psk_derive_session_key(ctx->service.encrypt_key, pkt->service_id, pkt->member_id,
                                                   pkt->session_tv_sec, pkt->session_tv_nsec, pkt->session_id,
                                                   dest_kind, ctx->self_member_id, generation, derived_key);
        if (ret != POTR_OK)
        {
            cplat_secure_zero(derived_key, sizeof(derived_key));
            return ret;
        }

        key = derived_key;
    }

    if (!(pkt->flags & (POTR_FLAG_DATA | POTR_FLAG_NACK | POTR_FLAG_PING | POTR_FLAG_REPORT | POTR_FLAG_FLOW_CONTROL |
                        POTR_FLAG_REJECT)))
    {
        plaintext = dummy;
        capacity = sizeof(dummy);
    }

    ret = potr_internal_packet_open_ex(pkt, wire_hdr, key, plaintext, capacity, &auth_failed);
    cplat_secure_zero(derived_key, sizeof(derived_key));

    if (auth_failed != 0)
    {
        if (uses_psk_secret)
        {
            (void)potr_internal_auth_failure_record(&ctx->auth_failures, "psk", ctx->service.service_id);
        }
        else if (uses_group_secret)
        {
            potr_internal_certificate_note_group_key(ctx, pkt->key_number, 0);
        }
        else if (uses_cert_peer_secret && ctx->certificate_mutex != NULL && ctx->callback_mutex != NULL)
        {
            potr_internal_receiver *receiver = NULL;
            potr_internal_certificate_state *state;
            int has_released = 0;

            cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
            cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
            state = find_cert_state_locked(ctx, pkt, &receiver);
            if (state != NULL)
            {
                potr_internal_auth_fail_action action =
                    potr_internal_auth_failure_record(&state->auth_failures, "cert", ctx->service.service_id);

                if (action == POTR_INTERNAL_AUTH_FAIL_STOPPED && receiver != NULL)
                {
                    release_receiver_locked(ctx, receiver);
                    has_released = 1;
                }
            }

            cplat_local_lock_unlock(ctx->callback_mutex);
            cplat_local_lock_unlock(ctx->certificate_mutex);

            if (has_released != 0)
            {
                potr_internal_send_queue_wake_flow(&ctx->send_queue);
            }
        }
    }

    if (ret != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "%s[service_id=%" PRId64 " path=%d]: authentication failed result=%d",
                   log_prefix, ctx->service.service_id, path_idx, ret);
    }

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_replay_packet(potr_internal_replay_window *window, const potr_packet *packet,
                              const uint8_t *wire_header)
{
    uint16_t flags;
    int ret;

    memcpy(&flags, wire_header + POTR_PACKET_FLAGS_OFFSET, sizeof(flags));

    if (!(cplat_ntoh16(flags) & POTR_FLAG_ENCRYPTED))
    {
        return POTR_OK;
    }

    ret = potr_internal_replay_window_accept(window, packet);
    if (ret != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "replay: dropping session=%u counter_hi=%u counter=%" PRIu64,
                   (unsigned)packet->session_id, (unsigned)packet->tx_counter_high, packet->tx_counter);
    }

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int thread_recv_check_src_addr(const potr_context *ctx, const cplat_ipv4_endpoint *sender)
{
    int i;

    /*
     * N:1 モードでは、src_port 指定時はポートのみでフィルタリングし、未指定時は全許可する。
     * 正本は app/porter/docs/config.md の「送信元フィルタリング」節である。
     */
    if (ctx->is_multi_peer)
    {
        if (is_group_type(ctx->service.type))
        {
            /* GROUP の送信元照合は potr_recv_thread.c の roster 検査で行う。 */
            return 1;
        }

        if (ctx->service.src_port != 0)
        {
            /* sender->port はネットワーク バイト オーダーである。 */
            if (cplat_ntoh16(sender->port) == ctx->service.src_port)
            {
                return 1;
            }

            return 0;
        }

        return 1;
    }

    if (is_oneway_udp_sender(ctx->service.type, ctx->role) &&
        (!is_raw_type(ctx->service.type) || ctx->service.auth == POTR_AUTH_CERT))
    {
        if (raw_base_type(ctx->service.type) != POTR_TYPE_UNICAST)
        {
            return 1;
        }

        for (i = 0; i < ctx->n_path; i++)
        {
            if (sender->address == ctx->dst_addr_resolved[i])
            {
                return 1;
            }
        }

        return 0;
    }

    /* 1:1 双方向では、役割に応じた相手アドレスを照合する。 */
    if (type_uses_mutual_ping(ctx->service.type))
    {
        if (ctx->role == POTR_ROLE_SENDER)
        {
            /*
             * SENDER が受け取るパケットは、RECEIVER (dst_addr) から来る。
             * dst_addr の先頭が空なら未指定としてすべて許可する。
             */
            if (ctx->service.dst_addr[0][0] == '\0')
            {
                return 1;
            }

            for (i = 0; i < ctx->n_path; i++)
            {
                if (sender->address == ctx->dst_addr_resolved[i])
                {
                    return 1;
                }
            }
        }
        else
        {
            /*
             * RECEIVER が受け取るパケットは、SENDER (src_addr) から来る。
             * src_addr の先頭が空なら未指定としてすべて許可する。
             */
            if (ctx->service.src_addr[0][0] == '\0')
            {
                return 1;
            }

            for (i = 0; i < ctx->n_path; i++)
            {
                if (sender->address == ctx->src_addr_resolved[i])
                {
                    return 1;
                }
            }
        }

        return 0;
    }

    /*
     * 上記以外の通信種別では、設定された src_addr と送信元アドレスを照合する。
     * src_addr の先頭が空なら未指定としてすべて許可する。
     * 正本は app/porter/docs/config.md の「送信元フィルタリング」節である。
     */
    if (ctx->service.src_addr[0][0] == '\0')
    {
        return 1;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        if (sender->address == ctx->src_addr_resolved[i])
        {
            return 1;
        }
    }

    return 0;
}

static int is_cert_group_key_packet(const potr_context *ctx, const potr_packet *pkt)
{
    return type_uses_shared_destination(raw_base_type(ctx->service.type)) && ctx->role == POTR_ROLE_RECEIVER &&
           (pkt->flags &
            (POTR_FLAG_DATA | POTR_FLAG_PING | POTR_FLAG_REJECT | POTR_FLAG_FIN | POTR_FLAG_FLOW_CONTROL)) != 0U;
}

/*
 * 受信者の認証の状態を消す。片方向 UDP の送信者の受信者管理表は切断の通知を持たないため、この場で消す。
 * 以後の受信報告を開封できず、送出上限が進まなくなるため、送信を待たせる相手からも外す。
 * 呼び出し元は、ロックを解放した後に、待っている送信スレッドを起こす。
 */
static void release_receiver_locked(potr_context *ctx, potr_internal_receiver *receiver)
{
    cplat_monotonic_time now;

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        /* 外すことを優先し、この受信者について記録した最後の時刻で代える。 */
        now = receiver->last_report_at;
    }

    potr_internal_certificate_state_dispose(&receiver->certificate);
    potr_internal_receiver_retire_locked(ctx, receiver, now);
}

static potr_internal_u128 expected_counter_for_packet(potr_context *ctx, const potr_packet *pkt)
{
    potr_internal_u128 zero = {0U, 0U};

    if (ctx->is_multi_peer && ctx->peers != NULL)
    {
        int i;

        for (i = 0; i < ctx->max_peers; i++)
        {
            potr_internal_peer_context *peer = &ctx->peers[i];
            cplat_utc_time pkt_ts;

            if (!peer->active)
            {
                continue;
            }

            session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, &pkt_ts);

            if (peer->peer_session_id == pkt->session_id && session_ts_compare(&peer->peer_session_ts, &pkt_ts) == 0 &&
                (!is_group_type(ctx->service.type) || peer->member_id == pkt->member_id))
            {
                return potr_internal_replay_window_expected(&peer->replay_window, pkt);
            }
        }

        return zero;
    }

    if (is_oneway_udp_sender(ctx->service.type, ctx->role))
    {
        potr_internal_u128 expected = zero;
        potr_internal_receiver *receiver;

        if (ctx->callback_mutex == NULL)
        {
            return zero;
        }

        cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

        for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
        {
            if (receiver->session_id == pkt->session_id && receiver->session_tv_sec == pkt->session_tv_sec &&
                receiver->session_tv_nsec == pkt->session_tv_nsec)
            {
                expected = potr_internal_replay_window_expected(&receiver->replay_window, pkt);
                break;
            }
        }

        cplat_local_lock_unlock(ctx->callback_mutex);
        return expected;
    }

    return potr_internal_replay_window_expected(&ctx->replay_window, pkt);
}

static potr_internal_certificate_state *find_cert_state_locked(potr_context *ctx, const potr_packet *pkt,
                                                                 potr_internal_receiver **receiver_out)
{
    if (receiver_out != NULL)
    {
        *receiver_out = NULL;
    }

    if (ctx->is_multi_peer && ctx->peers != NULL)
    {
        int i;

        for (i = 0; i < ctx->max_peers; i++)
        {
            potr_internal_peer_context *peer = &ctx->peers[i];
            cplat_utc_time pkt_ts;

            if (!peer->active)
            {
                continue;
            }

            session_ts_from_hdr(pkt->session_tv_sec, pkt->session_tv_nsec, &pkt_ts);

            if (peer->peer_session_id == pkt->session_id && session_ts_compare(&peer->peer_session_ts, &pkt_ts) == 0 &&
                (!is_group_type(ctx->service.type) || peer->member_id == pkt->member_id))
            {
                return &peer->certificate;
            }
        }

        return NULL;
    }

    if (is_oneway_udp_sender(ctx->service.type, ctx->role))
    {
        potr_internal_receiver *receiver;

        for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
        {
            if (receiver->session_id == pkt->session_id && receiver->session_tv_sec == pkt->session_tv_sec &&
                receiver->session_tv_nsec == pkt->session_tv_nsec)
            {
                if (receiver_out != NULL)
                {
                    *receiver_out = receiver;
                }

                return &receiver->certificate;
            }
        }

        return NULL;
    }

    return &ctx->certificate;
}
