/**
 *******************************************************************************
 *  @file           certificate.c
 *  @brief          証明書方式のハンドシェイクとセッション別の鍵を管理します。
 *
 *******************************************************************************
 */
#include <string.h>
#include <cplat/crt/stdlib.h>
#include <cplat/crypto/random.h>
#include <cplat/runtime/memory_lock.h>
#include <cplat/net/byteorder.h>
#include <porter/potr_context.h>
#include <porter/potr_peer_table.h>
#include <porter/protocol/packet.h>
#include <porter/infra/potr_result.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/trace/trace_point.h>
#include <porter/infra/potr_trace.h>
#include <porter/security/certificate.h>

/** 鍵の導出に使う文脈 (自他のセッション識別子を並べたもの) の長さ [byte]。 */
#define CERT_SESSION_BIND_CONTEXT_SIZE (POTR_IDENTITY_SIZE * 2U)

static_assert(CERT_SESSION_BIND_CONTEXT_SIZE == POTR_IDENTITY_SIZE + POTR_IDENTITY_SIZE,
              "porter: session bind context must hold two session identities");

/*
 * DTLS (RFC 6347) のレコードの形式の値。レコード ヘッダーは 13 [byte] で、先頭に content type (1 [byte])、
 * 位置 3 から epoch (2 [byte]) を置く。handshake のレコードでは、ヘッダーの直後に handshake の種別 (1 [byte]) を置く。
 */
#define DTLS_RECORD_HDR_SIZE         13U
#define DTLS_RECORD_OFF_CONTENT_TYPE 0U
#define DTLS_RECORD_OFF_EPOCH        3U
#define DTLS_HS_OFF_MSG_TYPE         DTLS_RECORD_HDR_SIZE
#define DTLS_CONTENT_TYPE_HANDSHAKE  22U
#define DTLS_HS_CLIENT_HELLO         1U

/** 直近の DTLS flight を構成する出力レコード。状態が所有します。 */
struct potr_internal_certificate_flight
{
    struct potr_internal_certificate_flight *next; /**< 次の出力レコード。 */
    uint8_t *bytes;                                /**< 所有するバイト列。 */
    size_t size;                                   /**< バイト列の大きさ [byte]。 */
};

static cplat_timespan milliseconds_span(uint32_t milliseconds);
static int deadline_reached(const cplat_monotonic_time *now, const cplat_monotonic_time *deadline);
static int elapsed_reaches(const cplat_monotonic_time *now, const cplat_monotonic_time *start, cplat_timespan interval);
static int remaining_until(const cplat_monotonic_time *now, const cplat_monotonic_time *deadline,
                           cplat_timespan *remaining_out);
static void dispose_flight(potr_internal_certificate_state *state);
static int uses_group_key(const potr_context *ctx);
static int is_client(const potr_context *ctx);
static cplat_timespan retry_interval(const potr_context *ctx);
static void identity_bytes(uint8_t out[POTR_IDENTITY_SIZE], int64_t seconds, uint32_t identifier, int64_t nanoseconds);
static int matches_identity(const potr_internal_certificate_state *state, const potr_packet *packet);
static int start_session(potr_context *ctx, potr_internal_certificate_state *state, int client,
                         cplat_monotonic_time now);
static int advance_session(potr_internal_certificate_state *state, const uint8_t *input, size_t size);
static int send_record(potr_context *ctx, potr_internal_certificate_state *state, const uint8_t *record, size_t size,
                       uint16_t flags, cplat_socket_watch *stream_watch, int stream_path_idx,
                       cplat_socket_wait_cancel *cancel, const cplat_monotonic_time *deadline);
static int flush_output(potr_context *ctx, potr_internal_certificate_state *state, cplat_socket_watch *stream_watch,
                        int stream_path_idx, cplat_socket_wait_cancel *cancel, const cplat_monotonic_time *deadline,
                        int *produced);
static void trace_output_failure(const char *operation, int ret);
static potr_internal_receiver *find_receiver(potr_context *ctx, const potr_packet *packet, int create,
                                             cplat_monotonic_time now);
static potr_internal_peer_context *find_peer(potr_context *ctx, const potr_packet *packet);
static int is_retransmission_due(potr_internal_certificate_state *state);
static void retransmit_session(potr_context *ctx, potr_internal_certificate_state *state);
static void tick_session(potr_context *ctx, potr_internal_certificate_state *state);
static int read_stream_bytes(potr_context *ctx, cplat_socket socket, cplat_socket_watch *watch,
                             cplat_socket_wait_cancel *cancel, uint8_t *bytes, size_t size,
                             const cplat_monotonic_time *deadline);
static int read_stream_record(potr_context *ctx, cplat_socket socket, cplat_socket_watch *watch, int path_idx,
                              cplat_socket_wait_cancel *cancel, uint8_t *wire, potr_packet *packet,
                              const cplat_monotonic_time *deadline);

/* Doxygen コメントは、宣言に記載 */

void potr_internal_certificate_state_dispose(potr_internal_certificate_state *state)
{
    if (state != NULL)
    {
        potr_internal_auth_session_dispose(state->session);
        dispose_flight(state);
        cplat_secure_zero(state, sizeof(*state));
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_certificate_initialize(potr_context *ctx, const potr_service_def *service)
{
    potr_internal_auth_config config = {0};
    potr_internal_auth_transport transport = POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM;
    int ret;

    if (ctx == NULL || service == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    ctx->service.cert_file = NULL;
    ctx->service.key_file = NULL;
    ctx->service.ca_file = NULL;
    ctx->service.crl_file = NULL;
    ctx->service.pinned_certs = NULL;
    ctx->service.peer_names = NULL;
    ctx->service.pinned_cert_count = 0U;
    ctx->service.peer_name_count = 0U;

    if (service->auth == POTR_AUTH_PSK)
    {
        return POTR_OK;
    }

    if (service->auth != POTR_AUTH_CERT ||
        (is_oneway_udp_sender(ctx->service.type, ctx->role) && service->src_port == 0U))
    {
        return POTR_ERR_INVALID_CONFIG;
    }

    config.cert_file = service->cert_file;
    config.key_file = service->key_file;
    config.ca_file = service->ca_file;
    config.crl_file = service->crl_file;
    config.pinned_certs = service->pinned_certs;
    config.pinned_cert_count = service->pinned_cert_count;
    config.peer_names = service->peer_names;
    config.peer_name_count = service->peer_name_count;

    if (is_tcp_type(service->type))
    {
        transport = POTR_INTERNAL_AUTH_TRANSPORT_STREAM;
    }

    ret = potr_internal_auth_credentials_create(&config, transport, &ctx->credentials);
    if (ret != POTR_OK)
    {
        return ret;
    }

    if (cplat_local_lock_create(&ctx->certificate_mutex) != CPLAT_OK)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    ctx->service.encrypt_enabled = 1;
    cplat_secure_zero(ctx->service.encrypt_key, sizeof(ctx->service.encrypt_key));

    if (ctx->role == POTR_ROLE_SENDER && uses_group_key(ctx))
    {
        if (cplat_random_bytes(ctx->group_key, sizeof(ctx->group_key)) != CPLAT_OK)
        {
            return POTR_ERR_IO;
        }

        ctx->group_key_known = 1;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_certificate_dispose(potr_context *ctx)
{
    if (ctx == NULL)
    {
        return;
    }

    potr_internal_certificate_state_dispose(&ctx->certificate);
    potr_internal_auth_credentials_dispose(ctx->credentials);
    ctx->credentials = NULL;
    cplat_secure_zero(ctx->group_key, sizeof(ctx->group_key));
    ctx->group_key_known = 0;

    if (ctx->certificate_mutex != NULL)
    {
        cplat_local_lock_dispose(ctx->certificate_mutex);
        ctx->certificate_mutex = NULL;
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_certificate_receive(potr_context *ctx, potr_packet *packet, const uint8_t *wire_header,
                                      const cplat_ipv4_endpoint *sender, int path_idx)
{
    potr_internal_certificate_state *state;
    potr_internal_receiver *receiver = NULL;
    potr_internal_peer_context *peer = NULL;
    cplat_monotonic_time now;
    int managed;
    int ret;
    int output_ret;
    int new_path;
    int produced;
    size_t wire_size;
    int key_pending = 0;
    int key_result = (int)POTR_TRACE_DISCARD_AUTHENTICATION;
    int key_disconnect_service = 0;

    if (ctx == NULL || packet == NULL || wire_header == NULL || sender == NULL || path_idx < 0 ||
        path_idx >= ctx->n_path)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /* KEY の開封は packet のペイロード長を書き換えるため、通信記録に使う長さを先に求める。 */
    wire_size = POTR_PACKET_HEADER_SIZE + (size_t)packet->payload_size;

    state = &ctx->certificate;
    managed = ctx->is_multi_peer || is_oneway_udp_sender(ctx->service.type, ctx->role);

    if ((packet->flags & (POTR_FLAG_HANDSHAKE | POTR_FLAG_KEY)) == 0U)
    {
        return POTR_ERR_NOT_FOUND;
    }

    if (ctx->service.auth != POTR_AUTH_CERT || packet->service_id != ctx->service.service_id ||
        (packet->flags != POTR_FLAG_HANDSHAKE && packet->flags != (POTR_FLAG_KEY | POTR_FLAG_ENCRYPTED)))
    {
        /* 証明書による認証を使わないサービスへの HANDSHAKE と KEY、受け付けない組み合わせの種別は破棄する。 */
        potr_internal_trace_point_recv(ctx, path_idx, wire_header, wire_size, packet, sender,
                                       (int)POTR_TRACE_DISCARD_AUTHENTICATION);
        return POTR_OK;
    }

    if (packet->flags == POTR_FLAG_HANDSHAKE)
    {
        /* 種別の検査を通過した HANDSHAKE を、認証の処理へ渡す前に記録する。 */
        potr_internal_trace_point_recv(ctx, path_idx, wire_header, wire_size, packet, sender,
                                       (int)POTR_TRACE_RESULT_OK);
    }
    else
    {
        /* KEY は、開封と検証の結果が決まってから記録する。受理するまでは、認証の失敗として扱う。 */
        key_pending = 1;
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        if (key_pending != 0)
        {
            potr_internal_trace_point_recv(ctx, path_idx, wire_header, wire_size, packet, sender, key_result);
        }

        return POTR_OK;
    }

    if (ctx->is_multi_peer)
    {
        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    if (ctx->is_multi_peer)
    {
        peer = find_peer(ctx, packet);
        if (peer != NULL)
        {
            state = &peer->certificate;
        }
        else
        {
            cplat_utc_time pkt_session_ts;

            session_ts_from_hdr(packet->session_tv_sec, packet->session_tv_nsec, &pkt_session_ts);

            if (potr_internal_flow_control_slow_peer_rejected_locked(ctx, packet->session_id, &pkt_session_ts, now) !=
                0)
            {
                goto out_unlock;
            }
        }
    }

    if (managed && peer == NULL)
    {
        receiver = find_receiver(ctx, packet, packet->flags == POTR_FLAG_HANDSHAKE, now);
        if (receiver == NULL)
        {
            goto out_unlock;
        }

        state = &receiver->certificate;
    }

    if (packet->flags & POTR_FLAG_KEY)
    {
        uint8_t key[POTR_CRYPTO_KEY_SIZE];
        uint8_t derived_key[POTR_CRYPTO_KEY_SIZE];

        if (ctx->role == POTR_ROLE_RECEIVER && uses_group_key(ctx) && state->established && packet->seq_num == 0U &&
            packet->ack_num == 0U && matches_identity(state, packet) &&
            potr_internal_auth_failure_is_stopped(&state->auth_failures) == 0)
        {
            potr_internal_u128 expected = potr_internal_replay_window_expected(&ctx->replay_window, packet);
            potr_internal_u128 full_counter =
                potr_internal_u128_reconstruct(expected, packet->tx_counter_high, packet->tx_counter);
            potr_internal_u128 generation = potr_internal_u128_key_generation(full_counter);
            int auth_failed = 0;

            if (potr_internal_cert_derive_session_key(state->receive_key, packet->service_id, packet->member_id,
                                                      packet->session_tv_sec, packet->session_tv_nsec,
                                                      packet->session_id, POTR_INTERNAL_PSK_DEST_UNICAST, 0U,
                                                      generation, derived_key) == POTR_OK)
            {
                if (potr_internal_packet_open_ex(packet, wire_header, derived_key, key, sizeof(key), &auth_failed) ==
                        POTR_OK &&
                    packet->payload_size == POTR_CRYPTO_KEY_SIZE &&
                    potr_internal_replay_window_accept_full(&ctx->replay_window, packet, full_counter) == POTR_OK)
                {
                    memcpy(ctx->group_key, key, sizeof(key));
                    ctx->group_key_known = 1;
                    potr_internal_auth_failure_init(&ctx->auth_failures, POTR_AUTH_FAIL_LIMIT_BASE);
                    key_result = (int)POTR_TRACE_RESULT_OK;
                }
                else if (auth_failed != 0)
                {
                    if (potr_internal_auth_failure_record(&state->auth_failures, "cert", ctx->service.service_id) ==
                        POTR_INTERNAL_AUTH_FAIL_STOPPED)
                    {
                        potr_internal_certificate_state_dispose(state);
                        key_disconnect_service = 1;
                    }
                }
            }

            cplat_secure_zero(derived_key, sizeof(derived_key));
        }

        cplat_secure_zero(key, sizeof(key));
        goto out_unlock;
    }

    if (packet->payload_size == 0U || packet->payload == NULL || packet->seq_num != 0U || packet->ack_num != 0U)
    {
        goto out_unlock;
    }

    /* DTLS の epoch 0 の ClientHello は、KEY 未受信の受信者による再試行も表します。 */
    if (!is_client(ctx) && state->session != NULL && packet->payload_size > DTLS_RECORD_HDR_SIZE &&
        packet->payload[DTLS_RECORD_OFF_CONTENT_TYPE] == DTLS_CONTENT_TYPE_HANDSHAKE &&
        packet->payload[DTLS_RECORD_OFF_EPOCH] == 0U && packet->payload[DTLS_RECORD_OFF_EPOCH + 1U] == 0U &&
        packet->payload[DTLS_HS_OFF_MSG_TYPE] == DTLS_HS_CLIENT_HELLO &&
        elapsed_reaches(&now, &state->retry_at, retry_interval(ctx)))
    {
        potr_internal_certificate_state_dispose(state);
    }

    if (state->failed)
    {
        if (!elapsed_reaches(&now, &state->retry_at, retry_interval(ctx)))
        {
            goto out_unlock;
        }

        potr_internal_certificate_state_dispose(state);
    }

    if (state->session == NULL && start_session(ctx, state, is_client(ctx), now) != POTR_OK)
    {
        goto out_unlock;
    }

    if (peer != NULL && !state->peer_known)
    {
        state->local_identifier = peer->session_id;
        state->local_timestamp = peer->session_ts;
    }

    if (state->peer_known && !matches_identity(state, packet))
    {
        /* クライアントは周期的な再試行で相手セッションの変更を採用します。 */
        goto out_unlock;
    }

    identity_bytes(state->peer_identity, packet->session_tv_sec, packet->session_id, packet->session_tv_nsec);
    state->peer_known = 1;
    new_path = endpoint_is_unset(&state->destination[path_idx]);
    state->destination[path_idx] = *sender;
    ret = advance_session(state, packet->payload, packet->payload_size);
    output_ret = flush_output(ctx, state, NULL, 0, NULL, NULL, &produced);
    trace_output_failure("handshake output", output_ret);

    if (ret == POTR_OK && new_path && !produced)
    {
        struct potr_internal_certificate_flight *record;

        /*
         * 遅れて観測した経路にも同じバイト列を送り、DTLS に重複処理を任せます。
         * 新しい経路への補助的な再送出であり、失敗しても DTLS の再送で回復するため、戻り値は明示的に破棄する。
         */
        for (record = state->flight; record != NULL; record = record->next)
        {
            (void)send_record(ctx, state, record->bytes, record->size, POTR_FLAG_HANDSHAKE, NULL, 0, NULL, NULL);
        }
    }

    if (ret != POTR_OK || !state->established)
    {
        goto out_unlock;
    }

    if (ctx->role == POTR_ROLE_SENDER && uses_group_key(ctx))
    {
        output_ret =
            send_record(ctx, state, ctx->group_key, sizeof(ctx->group_key), POTR_FLAG_KEY, NULL, 0, NULL, NULL);
        trace_output_failure("group key send", output_ret);
    }

    if (ctx->is_multi_peer && peer != NULL)
    {
        peer->session_id = state->local_identifier;
        peer->session_ts = state->local_timestamp;
    }

    if (ctx->is_multi_peer && peer == NULL)
    {
        /* ピアの通信状態は相互認証が完了してから生成します。 */
        cplat_local_lock_unlock(ctx->callback_mutex);
        peer = potr_internal_peer_create(ctx, sender, path_idx);
        cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

        if (peer != NULL)
        {
            peer->session_id = state->local_identifier;
            peer->session_ts = state->local_timestamp;
            peer->tx_session = state->transmit;
            peer->peer_session_id = packet->session_id;
            session_ts_from_hdr(packet->session_tv_sec, packet->session_tv_nsec, &peer->peer_session_ts);
            peer->peer_session_known = 1;
            peer->certificate = *state;
            memset(state, 0, sizeof(*state));
        }
    }
out_unlock:
    cplat_local_lock_unlock(ctx->callback_mutex);
    cplat_local_lock_unlock(ctx->certificate_mutex);

    if (ctx->is_multi_peer)
    {
        cplat_local_lock_unlock(ctx->peers_mutex);
    }

    if (key_pending != 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_header, wire_size, packet, sender, key_result);
    }

    if (key_disconnect_service != 0)
    {
        return POTR_ERR_DISCONNECTED;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_certificate_tick(potr_context *ctx, cplat_monotonic_time now)
{
    potr_internal_certificate_state *state;
    potr_internal_receiver *receiver;
    int output_ret;
    int retransmission_due;
    int retry_elapsed;
    int should_retry;
    int i;

    if (ctx == NULL || ctx->service.auth != POTR_AUTH_CERT || ctx->certificate_mutex == NULL ||
        is_tcp_type(ctx->service.type))
    {
        return;
    }

    state = &ctx->certificate;

    if (ctx->is_multi_peer)
    {
        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    if (is_client(ctx))
    {
        /*
         * 再試行の条件は DTLS の再送より先に評価し、再送の期限の到来を、再送を行った (retransmitted) ものとして扱います。
         * 再試行する周期処理では古い試行を再送しません。再試行で古い試行は破棄するため、その再送は役に立たず、
         * 古い試行の ClientHello の再送が新しい試行の ClientHello の直前に届くと、サーバーは古い試行に応答して
         * 新しい試行の ClientHello を既存の認証セッションで処理し、新しい試行が失敗するためです。
         */
        retransmission_due = is_retransmission_due(state);
        should_retry = (!state->established &&
                        (state->session == NULL || state->failed || state->retransmitted || retransmission_due)) ||
                       (uses_group_key(ctx) && state->established && !ctx->group_key_known) ||
                       (ctx->health_timeout.control == POTR_TIME_CONTROL_VALUE &&
                        !cplat_timespan_is_zero(ctx->health_timeout.value) &&
                        elapsed_reaches(&now, &state->retry_at, ctx->health_timeout.value) &&
                        cplat_atomic_load_i32(&ctx->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0);
        retry_elapsed =
            (state->session == NULL && !state->failed) || elapsed_reaches(&now, &state->retry_at, retry_interval(ctx));
        if (should_retry && retry_elapsed)
        {
            potr_internal_certificate_state_dispose(state);

            if (uses_group_key(ctx))
            {
                cplat_secure_zero(ctx->group_key, sizeof(ctx->group_key));
                ctx->group_key_known = 0;
            }

            if (start_session(ctx, state, 1, now) == POTR_OK)
            {
                for (i = 0; i < ctx->n_path; i++)
                {
                    if (is_oneway_udp_type(ctx->service.type))
                    {
                        state->destination[i].address = ctx->src_addr_resolved[i];
                        state->destination[i].port = cplat_hton16(ctx->service.src_port);

                        if (state->destination[i].address == 0U)
                        {
                            state->destination[i].address = ctx->peer_address[i];
                        }

                        if (state->destination[i].port == 0U)
                        {
                            state->destination[i].port = ctx->peer_port[i];
                        }
                    }
                    else
                    {
                        state->destination[i] = ctx->dest_addr[i];
                    }
                }

                /*
                 * 失敗は advance_session が状態 (failed) と WARNING のトレースに記録し、次の周期の再試行で回復するため、
                 * 戻り値は明示的に破棄する。
                 */
                (void)advance_session(state, NULL, 0U);
                output_ret = flush_output(ctx, state, NULL, 0, NULL, NULL, NULL);
                trace_output_failure("handshake output", output_ret);
            }
        }
        else if (retransmission_due)
        {
            retransmit_session(ctx, state);
        }
    }
    else
    {
        tick_session(ctx, state);
    }

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        tick_session(ctx, &receiver->certificate);
    }

    if (ctx->is_multi_peer)
    {
        for (i = 0; i < ctx->max_peers; i++)
        {
            if (ctx->peers[i].active)
            {
                tick_session(ctx, &ctx->peers[i].certificate);
            }
        }
    }

    cplat_local_lock_unlock(ctx->callback_mutex);
    cplat_local_lock_unlock(ctx->certificate_mutex);

    if (ctx->is_multi_peer)
    {
        for (i = 0; i < ctx->max_peers; i++)
        {
            if (ctx->peers[i].active && ctx->health_timeout.control == POTR_TIME_CONTROL_VALUE &&
                !cplat_timespan_is_zero(ctx->health_timeout.value) &&
                cplat_atomic_load_i32(&ctx->peers[i].health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0 &&
                elapsed_reaches(&now, &ctx->peers[i].certificate.retry_at, ctx->health_timeout.value))
            {
                /* 相互認証の後に通常パケットが届かないピアも上限から外します。 */
                potr_internal_peer_free(ctx, &ctx->peers[i]);
            }
        }

        cplat_local_lock_unlock(ctx->peers_mutex);
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_certificate_key(potr_context *ctx, const potr_internal_tx_session *session, const potr_packet *packet,
                                  int sending, uint8_t key[POTR_CRYPTO_KEY_SIZE])
{
    potr_internal_certificate_state *state;
    potr_internal_receiver *receiver;
    uint16_t flags;
    int ret = POTR_ERR_DISCONNECTED;
    int i;

    if (ctx == NULL || packet == NULL || key == NULL || (sending && session == NULL) ||
        ctx->service.auth != POTR_AUTH_CERT || ctx->certificate_mutex == NULL || ctx->callback_mutex == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    state = &ctx->certificate;
    flags = packet->flags;

    if (sending)
    {
        flags = cplat_ntoh16(flags);
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    if (ctx->is_multi_peer)
    {
        state = NULL;

        for (i = 0; i < ctx->max_peers; i++)
        {
            if (ctx->peers[i].active && ((sending && session == &ctx->peers[i].tx_session) ||
                                         (!sending && matches_identity(&ctx->peers[i].certificate, packet))))
            {
                state = &ctx->peers[i].certificate;
                break;
            }
        }
    }
    else if (is_oneway_udp_sender(ctx->service.type, ctx->role))
    {
        state = NULL;

        for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
        {
            if (receiver->certificate.established && (sending || matches_identity(&receiver->certificate, packet)))
            {
                state = &receiver->certificate;
                break;
            }
        }
    }

    /*
     * 一対多の送信者から受信者への向きは、グループ鍵で保護する。この向きのフロー制御パケットは、
     * 送信者が送る監視対象の一覧であり、PING と同じ鍵を使う。受信者から送信者への向きは、受信者ごとの鍵を使う。
     */
    if (uses_group_key(ctx) &&
        (flags & (POTR_FLAG_DATA | POTR_FLAG_PING | POTR_FLAG_REJECT | POTR_FLAG_FIN | POTR_FLAG_FLOW_CONTROL)) != 0U &&
        ((sending && ctx->role == POTR_ROLE_SENDER) || (!sending && ctx->role == POTR_ROLE_RECEIVER)))
    {
        if (ctx->group_key_known && state != NULL && state->established && (sending || matches_identity(state, packet)))
        {
            memcpy(key, ctx->group_key, POTR_CRYPTO_KEY_SIZE);
            ret = POTR_OK;
        }
    }
    else if (state != NULL && state->established && (sending || matches_identity(state, packet)))
    {
        if (sending)
        {
            memcpy(key, state->send_key, POTR_CRYPTO_KEY_SIZE);
        }
        else
        {
            memcpy(key, state->receive_key, POTR_CRYPTO_KEY_SIZE);
        }

        ret = POTR_OK;
    }

    cplat_local_lock_unlock(ctx->callback_mutex);
    cplat_local_lock_unlock(ctx->certificate_mutex);

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_certificate_connect(potr_context *ctx, cplat_socket socket, cplat_socket_watch *watch,
                                      cplat_socket_wait_cancel *cancel, int path_idx, const potr_packet *first,
                                      const uint8_t *first_wire)
{
    potr_internal_certificate_state *state;
    potr_packet packet;
    const potr_packet *input = first;
    const uint8_t *input_wire = first_wire;
    uint8_t *wire;
    cplat_monotonic_time now;
    cplat_monotonic_time deadline;
    cplat_timespan timeout;
    int ret = POTR_OK;

    if (ctx == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    state = &ctx->certificate;

    if (ctx->service.auth != POTR_AUTH_CERT)
    {
        return POTR_OK;
    }

    if (watch == NULL || socket == CPLAT_INVALID_SOCKET)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    wire = (uint8_t *)cplat_malloc(POTR_PACKET_HEADER_SIZE + ctx->global.max_payload);
    if (wire == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());

    if (state->established)
    {
        if (first == NULL)
        {
            goto out;
        }

        if (cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            ret = POTR_ERR_PROTOCOL;
            goto out;
        }

        /* 接続を公開する前に切断した相手も、新しい ClientHello から再認証します。 */
    }

    potr_internal_certificate_state_dispose(state);

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        ret = POTR_ERR_IO;
        goto out;
    }

    if (ctx->health_timeout.control != POTR_TIME_CONTROL_VALUE || cplat_timespan_is_zero(ctx->health_timeout.value))
    {
        timeout = milliseconds_span(POTR_DEFAULT_TCP_HEALTH_TIMEOUT_MS);
    }
    else
    {
        timeout = ctx->health_timeout.value;
    }

    if (cplat_monotonic_time_add_timespan(&now, &timeout, &deadline) != CPLAT_OK)
    {
        ret = POTR_ERR_IO;
        goto out;
    }

    ret = start_session(ctx, state, is_client(ctx), now);
    if (ret != POTR_OK)
    {
        goto out;
    }

    if (state->client)
    {
        ret = advance_session(state, NULL, 0U);
        if (ret == POTR_OK)
        {
            ret = flush_output(ctx, state, watch, path_idx, cancel, &deadline, NULL);
        }
    }
    while (ret == POTR_OK && !state->established)
    {
        if (input == NULL)
        {
            ret = read_stream_record(ctx, socket, watch, path_idx, cancel, wire, &packet, &deadline);
            if (ret != POTR_OK)
            {
                break;
            }

            input = &packet;
            input_wire = wire;
        }

        if (input->service_id != ctx->service.service_id || input->flags != POTR_FLAG_HANDSHAKE ||
            input->payload_size == 0U || input->seq_num != 0U || input->ack_num != 0U ||
            (state->peer_known && !matches_identity(state, input)))
        {
            if (input_wire != NULL)
            {
                int discard_reason = (int)POTR_TRACE_DISCARD_AUTHENTICATION;

                if (input->service_id != ctx->service.service_id)
                {
                    discard_reason = (int)POTR_TRACE_DISCARD_SERVICE_MISMATCH;
                }

                potr_internal_trace_point_recv(ctx, path_idx, input_wire,
                                               POTR_PACKET_HEADER_SIZE + (size_t)input->payload_size, input, NULL,
                                               discard_reason);
            }

            ret = POTR_ERR_PROTOCOL;
            break;
        }

        /* 形式の検査を通過した HANDSHAKE を、認証の処理へ渡す前に記録する。 */
        if (input_wire != NULL)
        {
            potr_internal_trace_point_recv(ctx, path_idx, input_wire,
                                           POTR_PACKET_HEADER_SIZE + (size_t)input->payload_size, input, NULL,
                                           (int)POTR_TRACE_RESULT_OK);
        }

        identity_bytes(state->peer_identity, input->session_tv_sec, input->session_id, input->session_tv_nsec);
        state->peer_known = 1;
        ret = advance_session(state, input->payload, input->payload_size);
        if (ret == POTR_OK)
        {
            ret = flush_output(ctx, state, watch, path_idx, cancel, &deadline, NULL);
        }

        input = NULL;
        input_wire = NULL;
    }

    if (ret != POTR_OK)
    {
        potr_internal_certificate_state_dispose(state);
    }
out:
    cplat_local_lock_unlock(ctx->certificate_mutex);
    cplat_secure_zero(wire, POTR_PACKET_HEADER_SIZE + ctx->global.max_payload);
    cplat_free(wire);

    return ret;
}

static cplat_timespan milliseconds_span(uint32_t milliseconds)
{
    cplat_timespan span;
    span.tv_sec = (int64_t)(milliseconds / 1000U);
    span.tv_nsec = (int64_t)(milliseconds % 1000U) * 1000000;

    return span;
}

static int deadline_reached(const cplat_monotonic_time *now, const cplat_monotonic_time *deadline)
{
    int order = -1;
    return cplat_monotonic_time_compare(now, deadline, &order) == CPLAT_OK && order >= 0;
}

static int elapsed_reaches(const cplat_monotonic_time *now, const cplat_monotonic_time *start, cplat_timespan interval)
{
    cplat_monotonic_time deadline;

    if (cplat_monotonic_time_add_timespan(start, &interval, &deadline) != CPLAT_OK)
    {
        return 0;
    }

    return deadline_reached(now, &deadline);
}

static int remaining_until(const cplat_monotonic_time *now, const cplat_monotonic_time *deadline,
                           cplat_timespan *remaining_out)
{
    int order = -1;

    if (cplat_monotonic_time_compare(now, deadline, &order) != CPLAT_OK)
    {
        return CPLAT_ERR_INVALID_ARGUMENT;
    }

    if (order >= 0)
    {
        *remaining_out = cplat_timespan_zero();
        return CPLAT_ERR_TIMEOUT;
    }

    return cplat_monotonic_time_difference(deadline, now, remaining_out);
}

static void dispose_flight(potr_internal_certificate_state *state)
{
    while (state->flight != NULL)
    {
        struct potr_internal_certificate_flight *record = state->flight;
        state->flight = record->next;
        cplat_secure_zero(record->bytes, record->size);
        cplat_free(record->bytes);
        cplat_free(record);
    }
}

static int uses_group_key(const potr_context *ctx)
{
    potr_type type = raw_base_type(ctx->service.type);
    return type_uses_shared_destination(type);
}

static int is_client(const potr_context *ctx)
{
    if (is_oneway_udp_type(ctx->service.type))
    {
        return ctx->role == POTR_ROLE_RECEIVER;
    }

    return !ctx->is_multi_peer && ctx->role == POTR_ROLE_SENDER;
}

static cplat_timespan retry_interval(const potr_context *ctx)
{
    if (ctx->health_interval.control == POTR_TIME_CONTROL_VALUE && !cplat_timespan_is_zero(ctx->health_interval.value))
    {
        return ctx->health_interval.value;
    }

    /* ヘルス チェック無効時も相互認証と DTLS 再送を継続します。 */
    return milliseconds_span(POTR_DEFAULT_UDP_HEALTH_INTERVAL_MS);
}

/** 秒の領域の最後の byte の添字です。 */
#define IDENTITY_UTC_SEC_LAST_INDEX (POTR_IDENTITY_UTC_SEC_SIZE - 1U)
/** ナノ秒の領域の最後の byte の添字です。 */
#define IDENTITY_UTC_NSEC_LAST_INDEX (POTR_IDENTITY_UTC_NSEC_SIZE - 1U)

static void identity_bytes(uint8_t out[POTR_IDENTITY_SIZE], int64_t seconds, uint32_t identifier, int64_t nanoseconds)
{
    uint64_t value = (uint64_t)seconds;
    size_t i;

    for (i = 0U; i < POTR_IDENTITY_UTC_SEC_SIZE; i++)
    {
        out[POTR_IDENTITY_UTC_SEC_OFF + i] = (uint8_t)(value >> ((IDENTITY_UTC_SEC_LAST_INDEX - i) * 8U));
    }

    identifier = cplat_hton32(identifier);
    memcpy(out + POTR_IDENTITY_ID_OFF, &identifier, POTR_IDENTITY_ID_SIZE);
    value = (uint64_t)nanoseconds;

    for (i = 0U; i < POTR_IDENTITY_UTC_NSEC_SIZE; i++)
    {
        out[POTR_IDENTITY_UTC_NSEC_OFF + i] = (uint8_t)(value >> ((IDENTITY_UTC_NSEC_LAST_INDEX - i) * 8U));
    }
}

static int matches_identity(const potr_internal_certificate_state *state, const potr_packet *packet)
{
    uint8_t identity[POTR_IDENTITY_SIZE];

    identity_bytes(identity, packet->session_tv_sec, packet->session_id, packet->session_tv_nsec);

    return state->peer_known && memcmp(identity, state->peer_identity, sizeof(identity)) == 0;
}

static int start_session(potr_context *ctx, potr_internal_certificate_state *state, int client,
                         cplat_monotonic_time now)
{
    potr_internal_auth_role role = POTR_INTERNAL_AUTH_ROLE_SERVER;
    int ret;

    state->retry_at = now;

    if (client)
    {
        role = POTR_INTERNAL_AUTH_ROLE_CLIENT;
    }

    state->local_identifier = ctx->session_id;
    state->local_timestamp = ctx->session_ts;

    if (ctx->is_multi_peer)
    {
        if (cplat_random_bytes(&state->local_identifier, sizeof(state->local_identifier)) != CPLAT_OK ||
            cplat_utc_time_now(&state->local_timestamp) != CPLAT_OK)
        {
            state->failed = 1;
            return POTR_ERR_IO;
        }

        potr_internal_tx_session_init(&state->transmit);
    }

    state->client = client;
    ret = potr_internal_auth_session_create(ctx->credentials, role, ctx->global.max_payload, &state->session);
    if (ret != POTR_OK)
    {
        state->failed = 1;
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "certificate: session creation failed result=%d", ret);
    }

    return ret;
}

static int advance_session(potr_internal_certificate_state *state, const uint8_t *input, size_t size)
{
    potr_internal_auth_state result;
    uint8_t context[CERT_SESSION_BIND_CONTEXT_SIZE];
    uint8_t client_key[POTR_CRYPTO_KEY_SIZE];
    uint8_t server_key[POTR_CRYPTO_KEY_SIZE];
    uint8_t own_identity[POTR_IDENTITY_SIZE];
    int ret;

    ret = potr_internal_auth_session_receive(state->session, input, size, &result);
    if (ret != POTR_OK || result == POTR_INTERNAL_AUTH_STATE_FAILED)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "certificate: authentication failed: %s",
                   potr_internal_auth_session_failure_reason(state->session));
        state->failed = 1;
        state->established = 0;
        potr_internal_auth_session_dispose(state->session);
        state->session = NULL;
        dispose_flight(state);
        cplat_secure_zero(state->send_key, sizeof(state->send_key));
        cplat_secure_zero(state->receive_key, sizeof(state->receive_key));
        return POTR_ERR_PROTOCOL;
    }

    if (result != POTR_INTERNAL_AUTH_STATE_ESTABLISHED || state->established || !state->peer_known)
    {
        return POTR_OK;
    }

    identity_bytes(own_identity, state->local_timestamp.tv_sec, state->local_identifier,
                   (int32_t)state->local_timestamp.tv_nsec);

    if (state->client)
    {
        memcpy(context, own_identity, POTR_IDENTITY_SIZE);
        memcpy(context + POTR_IDENTITY_SIZE, state->peer_identity, POTR_IDENTITY_SIZE);
    }
    else
    {
        memcpy(context, state->peer_identity, POTR_IDENTITY_SIZE);
        memcpy(context + POTR_IDENTITY_SIZE, own_identity, POTR_IDENTITY_SIZE);
    }

    ret = potr_internal_auth_session_export_keys(state->session, context, sizeof(context), client_key, server_key);
    if (ret == POTR_OK)
    {
        if (state->client)
        {
            memcpy(state->send_key, client_key, sizeof(client_key));
            memcpy(state->receive_key, server_key, sizeof(server_key));
        }
        else
        {
            memcpy(state->send_key, server_key, sizeof(server_key));
            memcpy(state->receive_key, client_key, sizeof(client_key));
        }

        potr_internal_auth_failure_init(&state->auth_failures, POTR_AUTH_FAIL_LIMIT_BASE);
        state->established = 1;
    }
    else
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "certificate: key derivation failed result=%d", ret);
        state->failed = 1;
        potr_internal_auth_session_dispose(state->session);
        state->session = NULL;
        dispose_flight(state);
    }

    cplat_secure_zero(client_key, sizeof(client_key));
    cplat_secure_zero(server_key, sizeof(server_key));

    return ret;
}

static int send_record(potr_context *ctx, potr_internal_certificate_state *state, const uint8_t *record, size_t size,
                       uint16_t flags, cplat_socket_watch *stream_watch, int stream_path_idx,
                       cplat_socket_wait_cancel *cancel, const cplat_monotonic_time *deadline)
{
    potr_internal_packet_session_hdr header = {0};
    potr_packet packet;
    uint8_t *wire;
    potr_internal_seal_key_spec key_spec;
    const potr_internal_seal_key_spec *spec_ptr = NULL;
    size_t capacity = POTR_PACKET_HEADER_SIZE + ctx->global.max_payload;
    int ret;
    int i;
    potr_internal_tx_session *transmit = &ctx->tx_session;

    memset(&key_spec, 0, sizeof(key_spec));

    if (ctx->is_multi_peer)
    {
        transmit = &state->transmit;

        for (i = 0; i < ctx->max_peers; i++)
        {
            if (ctx->peers[i].active && state == &ctx->peers[i].certificate)
            {
                transmit = &ctx->peers[i].tx_session;
                break;
            }
        }
    }

    header.service_id = ctx->service.service_id;
    header.session_id = state->local_identifier;
    session_ts_to_hdr(&state->local_timestamp, &header.session_tv_sec, &header.session_tv_nsec);
    ret = potr_internal_packet_build_ping(&packet, &header, 0U, record, (uint16_t)size);
    if (ret != POTR_OK)
    {
        return ret;
    }

    packet.flags = cplat_hton16(flags);

    if (flags == POTR_FLAG_KEY)
    {
        key_spec.kind = POTR_INTERNAL_SEAL_KEY_CERT;
        key_spec.dest_kind = POTR_INTERNAL_PSK_DEST_UNICAST;
        memcpy(key_spec.secret, state->send_key, POTR_CRYPTO_KEY_SIZE);
        key_spec.service_id = header.service_id;
        key_spec.sender_member_id = header.member_id;
        key_spec.dest_member_id = 0U;
        key_spec.session_tv_sec = header.session_tv_sec;
        key_spec.session_tv_nsec = header.session_tv_nsec;
        key_spec.session_id = header.session_id;
        spec_ptr = &key_spec;
    }

    wire = (uint8_t *)cplat_malloc(capacity);
    if (wire == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        size_t wire_size = capacity;
        size_t sent = 0U;
        int send_result;

        if (stream_watch == NULL && (endpoint_is_unset(&state->destination[i]) || ctx->sock[i] == CPLAT_INVALID_SOCKET))
        {
            continue;
        }

        ret = potr_internal_packet_seal_derived(transmit, &packet, spec_ptr, wire, &wire_size);
        if (ret != POTR_OK)
        {
            if (ret == POTR_ERR_DISCONNECTED)
            {
                state->failed = 1;
                state->established = 0;

                if (ctx->is_multi_peer)
                {
                    cplat_atomic_store_i32(&transmit->exhausted, 1, CPLAT_MEMORY_ORDER_RELEASE);
                }
                else
                {
                    cplat_atomic_store_i32(&ctx->fatal_error, ret, CPLAT_MEMORY_ORDER_RELEASE);
                    potr_internal_send_queue_abort(&ctx->send_queue, ret);
                }
            }

            break;
        }

        if (stream_watch != NULL)
        {
            cplat_monotonic_time now;
            cplat_timespan remaining;
            int send_rc;
            cplat_error detail;

            if (deadline == NULL || cplat_monotonic_time_now(&now) != CPLAT_OK)
            {
                ret = POTR_ERR_IO;
                break;
            }

            ret = remaining_until(&now, deadline, &remaining);
            if (ret == CPLAT_ERR_TIMEOUT)
            {
                ret = POTR_ERR_TIMEOUT;
                break;
            }

            if (ret != CPLAT_OK)
            {
                ret = POTR_ERR_IO;
                break;
            }

            cplat_error_clear(&detail);
            send_rc = cplat_socket_watch_send_all(stream_watch, wire, wire_size, cancel, remaining, &sent, &detail);
            if (send_rc != CPLAT_OK)
            {
                /* 一部送信済み (sent > 0) の場合も接続は途中で切れているため、呼び出し元が接続を解放する。 */
                ret = potr_internal_result_from_socket_result(send_rc, &detail);
            }

            /* TCP の認証は、接続を公開する前の 1 本の経路で行う。フレームは、その経路の送出として記録する。 */
            potr_internal_trace_point_send(ctx, stream_path_idx, &packet, wire, wire_size, NULL, ret, 0);
            break;
        }

        /*
         * UDP の送出は届く保証がなく、失われたハンドシェイクは DTLS の再送と周期的な再試行で回復するため、
         * 戻り値は記録にだけ使う。
         */
        send_result = potr_internal_udp_sendto(ctx, i, wire, wire_size, &state->destination[i], NULL);
        potr_internal_trace_point_send(ctx, i, &packet, wire, wire_size, &state->destination[i], send_result, 0);
    }

    cplat_secure_zero(&key_spec, sizeof(key_spec));
    cplat_secure_zero(wire, capacity);
    cplat_free(wire);

    return ret;
}

static int flush_output(potr_context *ctx, potr_internal_certificate_state *state, cplat_socket_watch *stream_watch,
                        int stream_path_idx, cplat_socket_wait_cancel *cancel, const cplat_monotonic_time *deadline,
                        int *produced)
{
    uint8_t *record;
    size_t size;
    int ret;
    int first_output = 1;
    struct potr_internal_certificate_flight **tail = &state->flight;

    if (produced != NULL)
    {
        *produced = 0;
    }

    if (state->session == NULL)
    {
        return POTR_ERR_DISCONNECTED;
    }

    record = (uint8_t *)cplat_malloc(ctx->global.max_payload);
    if (record == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    for (;;)
    {
        ret = potr_internal_auth_session_take_output(state->session, record, ctx->global.max_payload, &size);
        if (ret != POTR_OK || size == 0U)
        {
            break;
        }

        if (stream_watch == NULL)
        {
            struct potr_internal_certificate_flight *cached;

            if (first_output)
            {
                dispose_flight(state);
                first_output = 0;
                tail = &state->flight;
            }

            cached = (struct potr_internal_certificate_flight *)cplat_calloc(1U, sizeof(*cached));
            if (cached == NULL)
            {
                ret = POTR_ERR_OUT_OF_MEMORY;
                break;
            }

            cached->bytes = (uint8_t *)cplat_malloc(size);
            if (cached->bytes == NULL)
            {
                cplat_free(cached);
                ret = POTR_ERR_OUT_OF_MEMORY;
                break;
            }

            memcpy(cached->bytes, record, size);
            cached->size = size;
            *tail = cached;
            tail = &cached->next;
        }

        if (produced != NULL)
        {
            *produced = 1;
        }

        ret =
            send_record(ctx, state, record, size, POTR_FLAG_HANDSHAKE, stream_watch, stream_path_idx, cancel, deadline);
        if (ret != POTR_OK)
        {
            break;
        }
    }

    cplat_secure_zero(record, ctx->global.max_payload);
    cplat_free(record);

    return ret;
}

/*
 * ハンドシェイクの出力の失敗を WARNING のトレースへ出し、呼び出し元の処理は続けます。
 * POTR_ERR_DISCONNECTED は、セッションの破棄 (WARNING 済み) と通番の枯渇 (状態に記録済み) を表すため除きます。
 */
static void trace_output_failure(const char *operation, int ret)
{
    if (ret != POTR_OK && ret != POTR_ERR_DISCONNECTED)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "certificate: %s failed result=%d", operation, ret);
    }
}

/* callback_mutex と certificate_mutex を保持して受信者管理表を共用します。 */
static potr_internal_receiver *find_receiver(potr_context *ctx, const potr_packet *packet, int create,
                                             cplat_monotonic_time now)
{
    potr_internal_receiver *receiver;
    potr_internal_receiver *oldest = NULL;
    size_t count = 0U;
    size_t limit = ctx->service.max_peers;

    if (limit == 0U)
    {
        limit = POTR_DEFAULT_MAX_PEERS;
    }

    for (receiver = ctx->receivers; receiver != NULL; receiver = receiver->next)
    {
        int retired_order = -1;

        if (receiver->session_id == packet->session_id && receiver->session_tv_sec == packet->session_tv_sec &&
            receiver->session_tv_nsec == packet->session_tv_nsec)
        {
            return receiver;
        }

        if (!receiver->active && elapsed_reaches(&now, &receiver->certificate.retry_at, retry_interval(ctx)) &&
            (oldest == NULL ||
             (cplat_monotonic_time_compare(&receiver->retired_at, &oldest->retired_at, &retired_order) == CPLAT_OK &&
              retired_order < 0)))
        {
            oldest = receiver;
        }

        ++count;
    }

    if (!create)
    {
        return NULL;
    }

    if (count < limit)
    {
        receiver = (potr_internal_receiver *)cplat_calloc(1U, sizeof(*receiver));
        if (receiver == NULL)
        {
            return NULL;
        }

        receiver->next = ctx->receivers;
        ctx->receivers = receiver;
    }
    else if (oldest != NULL)
    {
        receiver = oldest;
        potr_internal_certificate_state_dispose(&receiver->certificate);
        memset(&receiver->replay_window, 0, sizeof(receiver->replay_window));
        memset(receiver->path_state, 0, sizeof(receiver->path_state));
    }
    else
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "certificate: max_peers reached, dropping receiver");
        return NULL;
    }

    receiver->session_id = packet->session_id;
    receiver->session_tv_sec = packet->session_tv_sec;
    receiver->session_tv_nsec = packet->session_tv_nsec;
    receiver->retired_at = now;

    return receiver;
}

static potr_internal_peer_context *find_peer(potr_context *ctx, const potr_packet *packet)
{
    cplat_utc_time timestamp;

    session_ts_from_hdr(packet->session_tv_sec, packet->session_tv_nsec, &timestamp);

    return potr_internal_peer_find_by_session(ctx, packet->session_id, &timestamp);
}

/* DTLS の再送期限が到来している (残り 0 秒) かを返します。 */
static int is_retransmission_due(potr_internal_certificate_state *state)
{
    cplat_timespan timeout = cplat_timespan_zero();
    int has_timeout = 0;

    if (state->session == NULL || state->failed)
    {
        return 0;
    }

    return potr_internal_auth_session_get_timeout(state->session, &has_timeout, &timeout) == POTR_OK && has_timeout &&
           cplat_timespan_is_zero(timeout);
}

/* 再送の期限が到来した試行の直近の flight を、DTLS の再送として送出し直します。 */
static void retransmit_session(potr_context *ctx, potr_internal_certificate_state *state)
{
    potr_internal_auth_state result = POTR_INTERNAL_AUTH_STATE_IN_PROGRESS;
    int output_ret;

    state->retransmitted = 1;

    /* 引数は NULL でないため POTR_OK だけを返し、再送の失敗は result の FAILED で受け取るため、戻り値は明示的に破棄する。 */
    (void)potr_internal_auth_session_handle_timeout(state->session, &result);

    if (result == POTR_INTERNAL_AUTH_STATE_FAILED)
    {
        state->failed = 1;
        state->established = 0;
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "certificate: authentication failed: %s",
                   potr_internal_auth_session_failure_reason(state->session));
        potr_internal_auth_session_dispose(state->session);
        state->session = NULL;
        dispose_flight(state);
        cplat_secure_zero(state->send_key, sizeof(state->send_key));
        cplat_secure_zero(state->receive_key, sizeof(state->receive_key));
    }

    output_ret = flush_output(ctx, state, NULL, 0, NULL, NULL, NULL);
    trace_output_failure("handshake output", output_ret);
}

static void tick_session(potr_context *ctx, potr_internal_certificate_state *state)
{
    if (is_retransmission_due(state))
    {
        retransmit_session(ctx, state);
    }
}

static int read_stream_bytes(potr_context *ctx, cplat_socket socket, cplat_socket_watch *watch,
                             cplat_socket_wait_cancel *cancel, uint8_t *bytes, size_t size,
                             const cplat_monotonic_time *deadline)
{
    size_t used = 0U;

    while (used < size)
    {
        cplat_monotonic_time now;
        cplat_timespan remaining;
        unsigned char ready = 0U;
        cplat_error detail;
        int wait_result;
        size_t received = 0U;
        int recv_result;

        if (cplat_atomic_load_i32(&ctx->close_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            return POTR_ERR_CANCELED;
        }

        if (deadline == NULL || cplat_monotonic_time_now(&now) != CPLAT_OK)
        {
            return POTR_ERR_IO;
        }

        wait_result = remaining_until(&now, deadline, &remaining);
        if (wait_result == CPLAT_ERR_TIMEOUT)
        {
            return POTR_ERR_TIMEOUT;
        }

        if (wait_result != CPLAT_OK)
        {
            return POTR_ERR_IO;
        }

        cplat_error_clear(&detail);
        wait_result = cplat_socket_watch_wait_readable_multi(&watch, 1U, cancel, remaining, &ready, &detail);
        if (wait_result != CPLAT_OK)
        {
            return potr_internal_result_from_socket_result(wait_result, &detail);
        }

        cplat_error_clear(&detail);
        recv_result = cplat_socket_recv(socket, bytes + used, size - used, &received, &detail);
        if (recv_result == CPLAT_ERR_WOULD_BLOCK)
        {
            continue;
        }

        if (recv_result != CPLAT_OK)
        {
            return potr_internal_result_from_socket_result(recv_result, &detail);
        }

        if (received == 0U)
        {
            return POTR_ERR_EOF;
        }

        used += received;
    }

    return POTR_OK;
}

static int read_stream_record(potr_context *ctx, cplat_socket socket, cplat_socket_watch *watch, int path_idx,
                              cplat_socket_wait_cancel *cancel, uint8_t *wire, potr_packet *packet,
                              const cplat_monotonic_time *deadline)
{
    uint16_t size;
    int ret;

    ret = read_stream_bytes(ctx, socket, watch, cancel, wire, POTR_PACKET_HEADER_SIZE, deadline);
    if (ret != POTR_OK)
    {
        return ret;
    }

    memcpy(&size, wire + POTR_PACKET_PAYLOAD_SIZE_OFFSET, sizeof(size));
    size = cplat_ntoh16(size);
    if (size > ctx->global.max_payload)
    {
        return POTR_ERR_PROTOCOL;
    }

    ret = read_stream_bytes(ctx, socket, watch, cancel, wire + POTR_PACKET_HEADER_SIZE, size, deadline);
    if (ret != POTR_OK)
    {
        return ret;
    }

    ret = potr_internal_packet_parse(packet, wire, POTR_PACKET_HEADER_SIZE + size);
    if (ret != POTR_OK)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire, POTR_PACKET_HEADER_SIZE + (size_t)size, NULL, NULL,
                                       (int)POTR_TRACE_DISCARD_MALFORMED);
    }

    return ret;
}
