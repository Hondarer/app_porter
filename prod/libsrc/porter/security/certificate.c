/**
 *******************************************************************************
 *  @file           certificate.c
 *  @brief          証明書方式のハンドシェイクとセッション別の鍵を管理します。
 *
 *******************************************************************************
 */
#include <inttypes.h>
#include <string.h>
#include <cplat/crt/stdlib.h>
#include <cplat/crypto/random.h>
#include <cplat/runtime/memory_lock.h>
#include <cplat/net/byteorder.h>
#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_path_event.h>
#include <porter/potr_peer_table.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/receiver_report.h>
#include <porter/infra/potr_result.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/trace/trace_point.h>
#include <porter/infra/potr_trace.h>
#include <porter/security/certificate.h>
#include <porter/security/group_key.h>
#include <porter/security/group_key_renewal.h>
#include <porter/thread/potr_health_thread.h>
#include <porter/thread/potr_recv_thread.h>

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

/*
 * handshake の断片の位置 (3 [byte]) は、種別 (1 [byte])、長さ (3 [byte])、番号 (2 [byte]) の後に置く。
 * ClientHello の乱数は、handshake のヘッダー (12 [byte]) と版 (2 [byte]) の後に置く。
 * see: https://www.rfc-editor.org/rfc/rfc6347#section-4.2.2
 */
#define DTLS_HS_OFF_FRAGMENT_OFFSET (DTLS_RECORD_HDR_SIZE + 6U)
#define DTLS_HS_OFF_CLIENT_RANDOM   (DTLS_RECORD_HDR_SIZE + 14U)

/** GROUP の開始側が、再試行の時刻より前のこの時間は DTLS の再送を行わない [ms]。相手の応答が往復する時間より長くする。 */
#define GROUP_RETRY_GUARD_MS 500U

/** 監視を無効にした受信者が、認証に合格するパケットが届かない場合に、鍵の確立をやり直すまでの時間 [ms]。 */
#define GROUP_KEY_LOST_TIMEOUT_MS POTR_DEFAULT_UDP_HEALTH_TIMEOUT_MS

/** UDP で、宛先を持つすべての経路へ送ることを表す経路番号。 */
#define ALL_PATHS (-1)

/** 直近の DTLS flight を構成する出力レコード。状態が所有します。 */
struct potr_internal_certificate_flight
{
    struct potr_internal_certificate_flight *next; /**< 次の出力レコード。 */
    uint8_t *bytes;                                /**< 所有するバイト列。 */
    size_t size;                                   /**< バイト列の大きさ [byte]。 */
};

static int check_certificate_list_size(const potr_context *ctx);
static int is_key_packet(const potr_packet *packet);
static int accepts_key_packet(const potr_context *ctx, const potr_packet *packet);
static int open_key_packet(potr_internal_certificate_state *state, potr_internal_replay_window *window,
                           potr_packet *packet, const uint8_t *wire_header, uint8_t *plaintext, size_t size,
                           int *auth_failed_out);
static int receive_group_key(potr_context *ctx, potr_internal_certificate_state *state, potr_packet *packet,
                             const uint8_t *wire_header, int path_idx, cplat_monotonic_time now, int *stopped_out);
static int receive_group_key_ack(potr_context *ctx, potr_internal_receiver *receiver, potr_packet *packet,
                                 const uint8_t *wire_header, cplat_monotonic_time now, int *has_released_out);
static int select_group_key(potr_context *ctx, const potr_packet *packet, int sending,
                            uint8_t key[POTR_CRYPTO_KEY_SIZE], uint8_t *key_number_out);
static int has_lost_group_key(const potr_context *ctx, cplat_monotonic_time now);
static int stream_input_discard_reason(const potr_context *ctx, const potr_internal_certificate_state *state,
                                       const potr_packet *packet);
static cplat_timespan milliseconds_span(uint32_t milliseconds);
static int deadline_reached(const cplat_monotonic_time *now, const cplat_monotonic_time *deadline);
static int elapsed_reaches(const cplat_monotonic_time *now, const cplat_monotonic_time *start, cplat_timespan interval);
static int remaining_until(const cplat_monotonic_time *now, const cplat_monotonic_time *deadline,
                           cplat_timespan *remaining_out);
static void dispose_flight(potr_internal_certificate_state *state);
static int uses_group_key(const potr_context *ctx);
static cplat_timespan retry_interval(const potr_context *ctx);
static void identity_bytes(uint8_t out[POTR_IDENTITY_SIZE], int64_t seconds, uint32_t identifier, int64_t nanoseconds);
static int handshake_is_well_formed(const potr_packet *packet);
static int matches_identity(const potr_internal_certificate_state *state, const potr_packet *packet);
static size_t limit_handshake_record(uint16_t payload_limit);
static int start_session(potr_context *ctx, potr_internal_certificate_state *state, int client,
                         cplat_monotonic_time now);
static int advance_session(potr_internal_certificate_state *state, const uint8_t *input, size_t size);
static int send_record(potr_context *ctx, potr_internal_certificate_state *state, const uint8_t *record, size_t size,
                       uint16_t flags, cplat_socket_watch *stream_watch, int only_path_idx,
                       cplat_socket_wait_cancel *cancel, const cplat_monotonic_time *deadline);
static int flush_output(potr_context *ctx, potr_internal_certificate_state *state, cplat_socket_watch *stream_watch,
                        int stream_path_idx, cplat_socket_wait_cancel *cancel, const cplat_monotonic_time *deadline,
                        int *produced);
static void trace_output_failure(const char *operation, int ret);
static potr_internal_receiver *find_receiver(potr_context *ctx, const potr_packet *packet, int create,
                                             cplat_monotonic_time now, int *trace_result);
static potr_internal_peer_context *find_peer(potr_context *ctx, const potr_packet *packet);
static const potr_internal_group_member *group_find_member(const potr_context *ctx, uint32_t member_id);
static int group_is_dtls_initiator(const potr_context *ctx, const potr_internal_group_member *other);
static int group_handshake_receive(potr_context *ctx, const potr_packet *packet, const cplat_ipv4_endpoint *sender,
                                   int path_idx);
static int parse_client_hello(const potr_packet *packet, const uint8_t **client_random_out);
static int group_is_new_attempt(const potr_context *ctx, const potr_internal_certificate_state *state,
                                const uint8_t *client_random, cplat_monotonic_time now);
static void group_resend_flight(potr_context *ctx, potr_internal_certificate_state *state, int path_idx);
static potr_internal_group_handshake_slot *group_find_slot(potr_context *ctx, const potr_packet *packet,
                                                           const cplat_utc_time *pkt_ts, int initiator);
static potr_internal_group_handshake_slot *group_find_initiator_slot(potr_context *ctx, uint32_t member_id);
static potr_internal_group_handshake_slot *group_acquire_slot(potr_context *ctx);
static int group_start_session(potr_context *ctx, potr_internal_group_handshake_slot *slot,
                               const potr_internal_group_member *member, int client, cplat_monotonic_time now);
static potr_internal_peer_context *group_find_established_peer(const potr_context *ctx,
                                                               const potr_internal_group_member *member,
                                                               const potr_packet *packet, const cplat_utc_time *pkt_ts);
static int group_is_known_client_hello(const potr_context *ctx, const potr_internal_group_member *member,
                                       const potr_packet *packet, const cplat_utc_time *pkt_ts,
                                       const uint8_t *client_random);
static int group_retransmit_last_flight(potr_context *ctx, const potr_internal_group_member *member,
                                        const potr_packet *packet, const cplat_utc_time *pkt_ts);
static int group_adopt_certificate(potr_context *ctx, potr_internal_group_handshake_slot *slot,
                                   const potr_internal_group_member *member, const potr_packet *packet,
                                   const cplat_utc_time *pkt_ts, const cplat_ipv4_endpoint *sender, int path_idx,
                                   cplat_monotonic_time now, int *trace_result);
static void group_replace_peer_session(potr_context *ctx, potr_internal_peer_context *peer);
static void group_certificate_tick(potr_context *ctx, cplat_monotonic_time now);
static int group_drive_initiator(potr_context *ctx, const potr_internal_group_member *member, cplat_monotonic_time now);
static int is_retransmission_due(potr_internal_certificate_state *state);
static void retransmit_session(potr_context *ctx, potr_internal_certificate_state *state);
static void resend_flight(potr_context *ctx, potr_internal_certificate_state *state);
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

    ret = check_certificate_list_size(ctx);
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
        return potr_internal_group_keys_generate(&ctx->group_keys);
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
    potr_internal_group_keys_clear(&ctx->group_keys);
    potr_internal_group_key_renewal_dispose(ctx);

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
    int was_established;
    size_t wire_size;
    int trace_pending = 1; /* 通信記録へ渡していなければ 1 */
    int trace_result = (int)POTR_TRACE_RESULT_OK;
    int key_disconnect_service = 0;
    int has_released_receiver = 0;
    int is_unused_key = 0;
    const uint16_t key_flags = (uint16_t)(packet == NULL ? 0U : packet->flags & (POTR_FLAG_KEY | POTR_FLAG_KEY_ACK));

    if (ctx == NULL || packet == NULL || wire_header == NULL || sender == NULL || path_idx < 0 ||
        path_idx >= ctx->n_path)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /* KEY の開封は packet のペイロード長を書き換えるため、通信記録に使う長さを先に求める。 */
    wire_size = POTR_PACKET_HEADER_SIZE + (size_t)packet->payload_size;

    state = &ctx->certificate;
    managed = ctx->is_multi_peer || is_oneway_udp_sender(ctx->service.type, ctx->role);

    if ((packet->flags & (POTR_FLAG_HANDSHAKE | POTR_FLAG_KEY | POTR_FLAG_KEY_ACK)) == 0U)
    {
        return POTR_ERR_NOT_FOUND;
    }

    if (ctx->service.auth != POTR_AUTH_CERT || packet->service_id != ctx->service.service_id ||
        (packet->flags != POTR_FLAG_HANDSHAKE && !is_key_packet(packet)))
    {
        /* 証明書による認証を使わないサービスへの HANDSHAKE、KEY、KEY_ACK と、受け付けない組み合わせの種別は破棄する。 */
        trace_result = (int)POTR_TRACE_DISCARD_AUTHENTICATION;

        if (ctx->service.auth != POTR_AUTH_CERT && is_key_packet(packet))
        {
            trace_result = (int)POTR_TRACE_DISCARD_MALFORMED;
        }

        potr_internal_trace_point_recv(ctx, path_idx, wire_header, wire_size, packet, sender, trace_result);
        return POTR_OK;
    }

    if (is_group_type(ctx->service.type))
    {
        if (packet->flags != POTR_FLAG_HANDSHAKE)
        {
            /* unicast_raw_group は相手ごとの鍵のみを使うため、KEY と KEY_ACK を受け付けない。 */
            potr_internal_trace_point_recv(ctx, path_idx, wire_header, wire_size, packet, sender,
                                           (int)POTR_TRACE_DISCARD_MALFORMED);
            return POTR_OK;
        }

        /* 完了した時点で相手の数の上限に達している場合があるため、処理の結果が決まってから記録する。 */
        trace_result = group_handshake_receive(ctx, packet, sender, path_idx);
        potr_internal_trace_point_recv(ctx, path_idx, wire_header, wire_size, packet, sender, trace_result);
        return POTR_OK;
    }

    if (packet->flags != POTR_FLAG_HANDSHAKE)
    {
        /* KEY と KEY_ACK は、開封と検証の結果が決まってから記録する。受理するまでは、認証の失敗として扱う。 */
        trace_result = (int)POTR_TRACE_DISCARD_AUTHENTICATION;
        is_unused_key = !accepts_key_packet(ctx, packet);

        if (is_unused_key != 0)
        {
            trace_result = (int)POTR_TRACE_DISCARD_MALFORMED;
        }
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_header, wire_size, packet, sender,
                                       (int)POTR_TRACE_DISCARD_RESOURCE);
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
                trace_result = (int)POTR_TRACE_DISCARD_REFUSED;
                goto out_unlock;
            }
        }
    }

    if (is_unused_key != 0)
    {
        goto out_unlock;
    }

    if (managed && peer == NULL)
    {
        receiver = find_receiver(ctx, packet, packet->flags == POTR_FLAG_HANDSHAKE, now, &trace_result);
        if (receiver == NULL)
        {
            goto out_unlock;
        }

        state = &receiver->certificate;
    }

    if (key_flags == POTR_FLAG_KEY)
    {
        trace_result = receive_group_key(ctx, state, packet, wire_header, path_idx, now, &key_disconnect_service);
        goto out_unlock;
    }

    if (key_flags == POTR_FLAG_KEY_ACK)
    {
        trace_result = receive_group_key_ack(ctx, receiver, packet, wire_header, now, &has_released_receiver);
        goto out_unlock;
    }

    if (!handshake_is_well_formed(packet))
    {
        trace_result = (int)POTR_TRACE_DISCARD_MALFORMED;
        goto out_unlock;
    }

    /* DTLS の epoch 0 の ClientHello は、KEY 未受信の受信者による再試行も表します。 */
    if (!potr_internal_starts_key_establishment(ctx) && state->session != NULL &&
        packet->payload_size > DTLS_RECORD_HDR_SIZE &&
        packet->payload[DTLS_RECORD_OFF_CONTENT_TYPE] == DTLS_CONTENT_TYPE_HANDSHAKE &&
        packet->payload[DTLS_RECORD_OFF_EPOCH] == 0U && packet->payload[DTLS_RECORD_OFF_EPOCH + 1U] == 0U &&
        packet->payload[DTLS_HS_OFF_MSG_TYPE] == DTLS_HS_CLIENT_HELLO &&
        elapsed_reaches(&now, &state->retry_at, retry_interval(ctx)))
    {
        potr_internal_group_key_renewal_restart_receiver_locked(ctx, state, receiver, now);
        has_released_receiver = (receiver != NULL);
    }

    if (state->failed)
    {
        if (!elapsed_reaches(&now, &state->retry_at, retry_interval(ctx)))
        {
            /* 認証に失敗した後、再試行の間隔が過ぎるまでは、内容を調べずに捨てる。 */
            trace_result = (int)POTR_TRACE_DISCARD_REFUSED;
            goto out_unlock;
        }

        potr_internal_certificate_state_dispose(state);
    }

    was_established = state->established;

    if (state->session == NULL &&
        start_session(ctx, state, potr_internal_starts_key_establishment(ctx), now) != POTR_OK)
    {
        trace_result = (int)POTR_TRACE_DISCARD_RESOURCE;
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
        trace_result = (int)POTR_TRACE_DISCARD_SOURCE_MISMATCH;
        goto out_unlock;
    }

    identity_bytes(state->peer_identity, packet->session_tv_sec, packet->session_id, packet->session_tv_nsec);
    state->peer_known = 1;
    new_path = endpoint_is_unset(&state->destination[path_idx]);
    state->destination[path_idx] = *sender;
    ret = advance_session(state, packet->payload, packet->payload_size);
    if (ret != POTR_OK)
    {
        trace_result = (int)POTR_TRACE_DISCARD_AUTHENTICATION;
    }

    /*
     * 応答を送出する前に記録する。N 対 1 の新しい相手で認証が完了した場合だけは、ピアを作れるかどうかで
     * 受け入れが決まるため、処理を終えてから記録する。
     */
    if (ret != POTR_OK || !state->established || !ctx->is_multi_peer || peer != NULL)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_header, wire_size, packet, sender, trace_result);
        trace_pending = 0;
    }

    output_ret = flush_output(ctx, state, NULL, ALL_PATHS, NULL, NULL, &produced);
    trace_output_failure("handshake output", output_ret);

    if (ret == POTR_OK && new_path && !produced)
    {
        /* 遅れて観測した経路にも同じバイト列を送り、DTLS に重複処理を任せます。 */
        resend_flight(ctx, state);
    }

    if (ret != POTR_OK || !state->established)
    {
        goto out_unlock;
    }

    if (ctx->role == POTR_ROLE_SENDER && uses_group_key(ctx))
    {
        if (!was_established)
        {
            potr_internal_group_key_renewal_add_receiver_locked(ctx, state, now);
        }
        else if (state->key_number_waiting != POTR_INTERNAL_GROUP_KEY_NUMBER_NONE)
        {
            /* 受信者が鍵の確立の最後の応答を送り直しており、KEY を開封できなかった可能性があるため、すぐに送り直す。 */
            potr_internal_certificate_send_group_key_locked(ctx, state, now);
        }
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
        else if (potr_internal_peer_table_is_full(ctx))
        {
            trace_result = (int)POTR_TRACE_DISCARD_PEER_LIMIT;
        }
        else
        {
            trace_result = (int)POTR_TRACE_DISCARD_RESOURCE;
        }
    }
out_unlock:
    cplat_local_lock_unlock(ctx->callback_mutex);
    cplat_local_lock_unlock(ctx->certificate_mutex);

    if (ctx->is_multi_peer)
    {
        cplat_local_lock_unlock(ctx->peers_mutex);
    }

    if (has_released_receiver != 0)
    {
        potr_internal_send_queue_wake_flow(&ctx->send_queue);
    }

    if (trace_pending != 0)
    {
        potr_internal_trace_point_recv(ctx, path_idx, wire_header, wire_size, packet, sender, trace_result);
    }

    if (key_disconnect_service != 0)
    {
        return POTR_ERR_DISCONNECTED;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_certificate_group_connect(potr_context *ctx, uint32_t member_id, cplat_monotonic_time now)
{
    const potr_internal_group_member *member = group_find_member(ctx, member_id);
    const potr_internal_peer_context *fixed_peer = potr_internal_peer_find_group_fixed(ctx, member_id);
    potr_internal_group_handshake_slot *slot;

    if (ctx->group_handshakes == NULL || member == NULL || !group_is_dtls_initiator(ctx, member))
    {
        return;
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    slot = group_find_initiator_slot(ctx, member_id);

    if (slot == NULL && fixed_peer != NULL && fixed_peer->certificate.established != 0 &&
        fixed_peer->released_kind != POTR_INTERNAL_RELEASED_EXPIRED)
    {
        /* いまの鍵を使えるため、鍵の確立は要らない。 */
    }
    else if (slot != NULL && slot->certificate.failed == 0 && slot->certificate.peer_known != 0)
    {
        /* 相手の応答を受けた試行は、途中でやめると完了が遅れるため、そのまま続ける。 */
    }
    else if (slot != NULL && slot->certificate.failed == 0 && slot->certificate.flight != NULL)
    {
        /*
         * 相手の応答がまだない試行は、相手が受信を始める前に送った可能性があるため、同じ ClientHello を送り直す。
         * 新しい試行に替えると、届く途中の応答が新しい試行に入って失敗させる。
         * 送り直した ClientHello への応答も同じ理由で失わないよう、次の再試行までの間隔を、この時点から数え直す。
         */
        resend_flight(ctx, &slot->certificate);
        slot->certificate.retry_at = now;
        slot->created_at = now;
    }
    else
    {
        /* 失敗した試行と、送るものを作れなかった試行は、続けても完了しないため、新しい試行に替える。 */
        if (slot != NULL)
        {
            potr_internal_certificate_state_dispose(&slot->certificate);
            slot->active = 0;
        }

        /* 枠が足りない場合は、周期の処理が、枠が空いた時点で始めるため、戻り値は明示的に破棄する。 */
        (void)group_drive_initiator(ctx, member, now);
    }

    cplat_local_lock_unlock(ctx->callback_mutex);
    cplat_local_lock_unlock(ctx->certificate_mutex);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_certificate_group_forget(potr_context *ctx, uint32_t member_id)
{
    potr_internal_group_handshake_slot *slot;

    if (ctx->group_handshakes == NULL)
    {
        return;
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    slot = group_find_initiator_slot(ctx, member_id);

    if (slot != NULL)
    {
        potr_internal_certificate_state_dispose(&slot->certificate);
        slot->active = 0;
    }

    cplat_local_lock_unlock(ctx->certificate_mutex);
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

    if (is_group_type(ctx->service.type))
    {
        group_certificate_tick(ctx, now);
        return;
    }

    state = &ctx->certificate;

    if (ctx->is_multi_peer)
    {
        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    potr_internal_group_keys_expire(&ctx->group_keys, now);

    if (potr_internal_block_is_service_blocked(ctx))
    {
        /* サービス全体の閉塞中は、鍵の確立を始めず、再送もしない。閉塞に対応する種別は、N:1 ではない。 */
        cplat_local_lock_unlock(ctx->callback_mutex);
        cplat_local_lock_unlock(ctx->certificate_mutex);
        return;
    }

    if (potr_internal_starts_key_establishment(ctx))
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
                       (uses_group_key(ctx) && state->established &&
                        (!potr_internal_group_keys_is_available(&ctx->group_keys) || has_lost_group_key(ctx, now))) ||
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
                potr_internal_group_keys_suspend(&ctx->group_keys);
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
                output_ret = flush_output(ctx, state, NULL, ALL_PATHS, NULL, NULL, NULL);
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
                !potr_internal_optional_monotonic_time_is_set(&ctx->peers[i].last_recv_at) &&
                cplat_atomic_load_i32(&ctx->peers[i].health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0 &&
                elapsed_reaches(&now, &ctx->peers[i].certificate.retry_at, ctx->health_timeout.value))
            {
                /*
                 * 相互認証の後に通常パケットが届かないピアも上限から外します。
                 * 通常パケットを受け取ったピアは、thread_recv_health_check_peers() が最後の受信からの経過で外します。
                 * 切断の通知の直後は、受信が続いていても health_alive が 0 のため、ここでは外しません。
                 */
                potr_internal_peer_free(ctx, &ctx->peers[i]);
            }
        }

        cplat_local_lock_unlock(ctx->peers_mutex);
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_certificate_key(potr_context *ctx, const potr_internal_tx_session *session, const potr_packet *packet,
                                  int sending, uint8_t key[POTR_CRYPTO_KEY_SIZE], uint8_t *key_number_out)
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

    if (key_number_out != NULL)
    {
        *key_number_out = POTR_INTERNAL_GROUP_KEY_NUMBER_NONE;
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
     * 送信者が送る問い合わせであり、PING と同じ鍵を使う。受信者から送信者への向きは、受信者ごとの鍵を使う。
     */
    if (uses_group_key(ctx) &&
        (flags & (POTR_FLAG_DATA | POTR_FLAG_PING | POTR_FLAG_REJECT | POTR_FLAG_FIN | POTR_FLAG_FLOW_CONTROL)) != 0U &&
        ((sending && ctx->role == POTR_ROLE_SENDER) || (!sending && ctx->role == POTR_ROLE_RECEIVER)))
    {
        if (state != NULL && state->established && (sending || matches_identity(state, packet)))
        {
            ret = select_group_key(ctx, packet, sending, key, key_number_out);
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

void potr_internal_certificate_note_group_key(potr_context *ctx, uint8_t key_number, int authenticated)
{
    potr_internal_group_key *key;
    cplat_monotonic_time now;

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return;
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());

    if (authenticated != 0)
    {
        potr_internal_group_keys_note_authenticated(&ctx->group_keys, key_number, now);
    }
    else
    {
        key = potr_internal_group_keys_find(&ctx->group_keys, key_number, now);

        if (key != NULL &&
            potr_internal_auth_failure_record(&key->auth_failures, "group", ctx->service.service_id) ==
                POTR_INTERNAL_AUTH_FAIL_STOPPED &&
            key == &ctx->group_keys.current)
        {
            ctx->group_keys.has_unreported_stop = 1;
        }
    }

    cplat_local_lock_unlock(ctx->certificate_mutex);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_certificate_take_group_key_stop(potr_context *ctx)
{
    int is_stopped;

    if (ctx->certificate_mutex == NULL)
    {
        return 0;
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    is_stopped = ctx->group_keys.has_unreported_stop;
    ctx->group_keys.has_unreported_stop = 0;
    cplat_local_lock_unlock(ctx->certificate_mutex);

    return is_stopped;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_certificate_send_group_key_locked(potr_context *ctx, potr_internal_certificate_state *state,
                                                     cplat_monotonic_time now)
{
    const potr_internal_group_key *key = &ctx->group_keys.current;
    uint8_t payload[POTR_INTERNAL_KEY_PAYLOAD_SIZE];
    cplat_timespan interval = potr_internal_group_key_renewal_resend_interval(ctx);
    int ret;

    if (state->key_number_waiting == ctx->group_keys.next.number)
    {
        key = &ctx->group_keys.next;
    }

    /* 加算の失敗は時刻の上限への到達だけであり、その場合は次の機会にすぐ送る。 */
    if (cplat_monotonic_time_add_timespan(&now, &interval, &state->key_send_at) != CPLAT_OK)
    {
        state->key_send_at = now;
    }

    potr_internal_group_key_encode(key, payload);
    ret = send_record(ctx, state, payload, sizeof(payload), POTR_FLAG_KEY, NULL, ALL_PATHS, NULL, NULL);
    cplat_secure_zero(payload, sizeof(payload));
    trace_output_failure("group key send", ret);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_certificate_key_for_peer(potr_context *ctx, const struct potr_internal_peer_context *peer,
                                           int sending, uint8_t key[POTR_CRYPTO_KEY_SIZE])
{
    int ret = POTR_ERR_DISCONNECTED;

    if (ctx == NULL || peer == NULL || key == NULL || ctx->service.auth != POTR_AUTH_CERT ||
        ctx->certificate_mutex == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());

    if (peer->certificate.established != 0)
    {
        if (sending != 0)
        {
            memcpy(key, peer->certificate.send_key, POTR_CRYPTO_KEY_SIZE);
        }
        else
        {
            memcpy(key, peer->certificate.receive_key, POTR_CRYPTO_KEY_SIZE);
        }

        ret = POTR_OK;
    }

    cplat_local_lock_unlock(ctx->certificate_mutex);

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_certificate_connect(potr_context *ctx, cplat_socket socket, cplat_socket_watch *watch,
                                      cplat_socket_wait_cancel *cancel, int path_idx, const potr_packet *first,
                                      const uint8_t *first_wire)
{
    /* 鍵の確立が終わるまで、この関数だけが使う状態。相手との通信の間は、certificate_mutex を保持しない。 */
    potr_internal_certificate_state local_state = {0};
    potr_internal_certificate_state *state = &local_state;
    potr_packet packet;
    const potr_packet *input = first;
    const uint8_t *input_wire = first_wire;
    uint8_t *wire;
    cplat_monotonic_time now;
    cplat_monotonic_time deadline;
    cplat_timespan timeout;
    int discard_reason = (int)POTR_TRACE_DISCARD_RESOURCE; /* 読み取ったパケットを捨てる場合に記録する理由 */
    int is_established;
    int ret = POTR_OK;

    if (ctx == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (ctx->service.auth != POTR_AUTH_CERT)
    {
        return POTR_OK;
    }

    if (watch == NULL || socket == CPLAT_INVALID_SOCKET)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    wire = (uint8_t *)cplat_malloc(POTR_PACKET_HEADER_SIZE + ctx->recv_payload_capacity);
    if (wire == NULL)
    {
        if (first != NULL && first_wire != NULL)
        {
            potr_internal_trace_point_recv(ctx, path_idx, first_wire,
                                           POTR_PACKET_HEADER_SIZE + (size_t)first->payload_size, first, NULL,
                                           discard_reason);
        }

        return POTR_ERR_OUT_OF_MEMORY;
    }

    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    is_established = ctx->certificate.established;
    cplat_local_lock_unlock(ctx->certificate_mutex);

    if (is_established)
    {
        if (first == NULL)
        {
            goto out;
        }

        if (cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            /* 前の接続が残っている間は、別の接続での鍵の確立を受け入れない。 */
            discard_reason = (int)POTR_TRACE_DISCARD_REFUSED;
            ret = POTR_ERR_PROTOCOL;
            goto out;
        }

        /* 接続を公開する前に切断した相手も、新しい ClientHello から再認証します。 */
    }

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

    ret = start_session(ctx, state, potr_internal_starts_key_establishment(ctx), now);
    if (ret == POTR_OK && state->client)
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

        discard_reason = stream_input_discard_reason(ctx, state, input);
        if (discard_reason != (int)POTR_TRACE_RESULT_OK)
        {
            ret = POTR_ERR_PROTOCOL;
            break;
        }

        identity_bytes(state->peer_identity, input->session_tv_sec, input->session_id, input->session_tv_nsec);
        state->peer_known = 1;
        ret = advance_session(state, input->payload, input->payload_size);
        if (ret != POTR_OK)
        {
            discard_reason = (int)POTR_TRACE_DISCARD_AUTHENTICATION;
            break;
        }

        /* 受け入れた HANDSHAKE を、応答を送出する前に記録する。 */
        if (input_wire != NULL)
        {
            potr_internal_trace_point_recv(ctx, path_idx, input_wire,
                                           POTR_PACKET_HEADER_SIZE + (size_t)input->payload_size, input, NULL,
                                           (int)POTR_TRACE_RESULT_OK);
        }

        input = NULL;
        input_wire = NULL;
        ret = flush_output(ctx, state, watch, path_idx, cancel, &deadline, NULL);
    }

    if (ret == POTR_OK)
    {
        /* 確立した状態の所有を、サービスへ移す。 */
        cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
        potr_internal_certificate_state_dispose(&ctx->certificate);
        ctx->certificate = *state;
        cplat_local_lock_unlock(ctx->certificate_mutex);
        cplat_secure_zero(state, sizeof(*state));
    }
    else
    {
        potr_internal_certificate_state_dispose(state);
    }
out:
    /* 受け入れたパケットは記録済みで、input は NULL である。残っているのは、途中で捨てたパケットである。 */
    if (ret != POTR_OK && input != NULL && input_wire != NULL)
    {
        potr_internal_trace_point_recv(ctx, path_idx, input_wire, POTR_PACKET_HEADER_SIZE + (size_t)input->payload_size,
                                       input, NULL, discard_reason);
    }

    cplat_secure_zero(wire, POTR_PACKET_HEADER_SIZE + ctx->recv_payload_capacity);
    cplat_free(wire);

    return ret;
}

/*
 * 自端の証明書の一覧が上限を超える場合は、サービスを開かない。
 * 相手も同じ上限で受け取りを拒否するため、開いても鍵を確立できない。
 */
static int check_certificate_list_size(const potr_context *ctx)
{
    size_t count = 0U;
    size_t size = 0U;
    int ret = potr_internal_auth_credentials_measure_certificate_list(ctx->credentials, &count, &size);

    if (ret != POTR_OK)
    {
        return ret;
    }

    if (size > POTR_INTERNAL_AUTH_CERTIFICATE_LIST_MAX)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "certificate: certificate list too large (service_id=%" PRId64
                   " size=%zu limit=%u certificates=%zu); reduce the certificates in cert_file or ca_file",
                   ctx->service.service_id, size, POTR_INTERNAL_AUTH_CERTIFICATE_LIST_MAX, count);
        return POTR_ERR_INVALID_CONFIG;
    }

    return POTR_OK;
}

/* KEY または KEY_ACK だけを表し、暗号化されたパケットなら 1 を返す。 */
static int is_key_packet(const potr_packet *packet)
{
    return packet->flags == (POTR_FLAG_KEY | POTR_FLAG_ENCRYPTED) ||
           packet->flags == (POTR_FLAG_KEY_ACK | POTR_FLAG_ENCRYPTED);
}

/*
 * この局が、KEY または KEY_ACK を受け取る局で、長さも正しい場合に 1 を返す。
 * KEY は一対多の受信者、KEY_ACK は一対多の送信者だけが受け取る。
 */
static int accepts_key_packet(const potr_context *ctx, const potr_packet *packet)
{
    potr_role receiving_role = POTR_ROLE_RECEIVER;
    size_t plaintext_size = POTR_INTERNAL_KEY_PAYLOAD_SIZE;

    if ((packet->flags & POTR_FLAG_KEY_ACK) != 0U)
    {
        receiving_role = POTR_ROLE_SENDER;
        plaintext_size = POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE;
    }

    return uses_group_key(ctx) && ctx->role == receiving_role &&
           packet->payload_size == plaintext_size + POTR_CRYPTO_TAG_SIZE;
}

/*
 * 相手ごとの鍵で保護した KEY または KEY_ACK を開封し、相手のセッションと、同じパケットの再送でないことを確かめる。
 * 通信記録に残す受信の結果を返す。POTR_TRACE_RESULT_OK の場合だけ、size [byte] の平文を設定する。
 * 認証タグが一致しなかった場合は、auth_failed_out に 1 を設定する。
 */
static int open_key_packet(potr_internal_certificate_state *state, potr_internal_replay_window *window,
                           potr_packet *packet, const uint8_t *wire_header, uint8_t *plaintext, size_t size,
                           int *auth_failed_out)
{
    uint8_t derived_key[POTR_CRYPTO_KEY_SIZE];
    potr_internal_u128 full_counter;
    int ret;

    *auth_failed_out = 0;

    if (!state->established || packet->seq_num != 0U || packet->ack_num != 0U || !matches_identity(state, packet) ||
        potr_internal_auth_failure_is_stopped(&state->auth_failures) != 0)
    {
        return (int)POTR_TRACE_DISCARD_AUTHENTICATION;
    }

    full_counter = potr_internal_u128_reconstruct(potr_internal_replay_window_expected(window, packet),
                                                  packet->tx_counter_high, packet->tx_counter);
    ret = potr_internal_cert_derive_session_key(state->receive_key, packet->service_id, packet->member_id,
                                                packet->session_tv_sec, packet->session_tv_nsec, packet->session_id,
                                                POTR_INTERNAL_PSK_DEST_UNICAST, 0U,
                                                potr_internal_u128_key_generation(full_counter), derived_key);
    if (ret == POTR_OK)
    {
        ret = potr_internal_packet_open_ex(packet, wire_header, derived_key, plaintext, size, auth_failed_out);
    }

    cplat_secure_zero(derived_key, sizeof(derived_key));

    if (ret == POTR_ERR_OUT_OF_MEMORY)
    {
        return (int)POTR_TRACE_DISCARD_RESOURCE;
    }

    if (ret != POTR_OK)
    {
        return (int)POTR_TRACE_DISCARD_AUTHENTICATION;
    }

    if (potr_internal_replay_window_accept_full(window, packet, full_counter) != POTR_OK)
    {
        return (int)POTR_TRACE_DISCARD_REPLAY;
    }

    return (int)POTR_TRACE_RESULT_OK;
}

/*
 * 受信者が KEY を受け取り、鍵を保存して、受け取った鍵の番号を送信者へ返す。
 * 通信記録に残す受信の結果を返す。認証の失敗が続いて鍵の確立の状態を消した場合は、stopped_out に 1 を設定する。
 */
static int receive_group_key(potr_context *ctx, potr_internal_certificate_state *state, potr_packet *packet,
                             const uint8_t *wire_header, int path_idx, cplat_monotonic_time now, int *stopped_out)
{
    uint8_t payload[POTR_INTERNAL_KEY_PAYLOAD_SIZE] = {0};
    uint8_t acknowledgement[POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE] = {0};
    uint8_t number = POTR_INTERNAL_GROUP_KEY_NUMBER_NONE;
    int auth_failed;
    int trace_result =
        open_key_packet(state, &ctx->replay_window, packet, wire_header, payload, sizeof(payload), &auth_failed);

    if (auth_failed != 0 && potr_internal_auth_failure_record(&state->auth_failures, "cert", ctx->service.service_id) ==
                                POTR_INTERNAL_AUTH_FAIL_STOPPED)
    {
        potr_internal_certificate_state_dispose(state);
        *stopped_out = 1;
    }

    if (trace_result == (int)POTR_TRACE_RESULT_OK && potr_internal_group_key_decode_number(payload, &number) != POTR_OK)
    {
        trace_result = (int)POTR_TRACE_DISCARD_MALFORMED;
    }

    if (trace_result == (int)POTR_TRACE_RESULT_OK)
    {
        potr_internal_accepted_counter_note(&ctx->accepted_counter, packet);

        if (potr_internal_group_keys_accept(&ctx->group_keys, number, payload + POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE,
                                            now) == POTR_INTERNAL_GROUP_KEY_ACCEPT_STALE)
        {
            trace_result = (int)POTR_TRACE_DISCARD_REPLAY;
        }
        else
        {
            /* 予約を含む先頭の並びは KEY と同じであり、鍵を含まない部分だけを返す。 */
            memcpy(acknowledgement, payload, sizeof(acknowledgement));

            /* KEY は経路ごとに届くため、届いた経路にだけ返す。 */
            trace_output_failure("group key acknowledgement send",
                                 send_record(ctx, state, acknowledgement, sizeof(acknowledgement), POTR_FLAG_KEY_ACK,
                                             NULL, path_idx, NULL, NULL));
        }
    }

    cplat_secure_zero(payload, sizeof(payload));

    return trace_result;
}

/*
 * 送信者が、受信者から KEY_ACK を受け取る。通信記録に残す受信の結果を返す。
 * 認証の失敗が続いた受信者の認証の状態を消した場合は *has_released_out を 1 にする。
 * 呼び出し元は、ロックを解放した後に、待っている送信スレッドを起こす。
 */
static int receive_group_key_ack(potr_context *ctx, potr_internal_receiver *receiver, potr_packet *packet,
                                 const uint8_t *wire_header, cplat_monotonic_time now, int *has_released_out)
{
    potr_internal_certificate_state *state = &receiver->certificate;
    uint8_t payload[POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE] = {0};
    uint8_t number = POTR_INTERNAL_GROUP_KEY_NUMBER_NONE;
    int auth_failed;
    int trace_result =
        open_key_packet(state, &receiver->replay_window, packet, wire_header, payload, sizeof(payload), &auth_failed);

    if (auth_failed != 0 && potr_internal_auth_failure_record(&state->auth_failures, "cert", ctx->service.service_id) ==
                                POTR_INTERNAL_AUTH_FAIL_STOPPED)
    {
        /* 以後の受信報告を開封できず、送出上限が進まなくなるため、送信を待たせる相手からも外す。 */
        potr_internal_certificate_state_dispose(state);
        potr_internal_receiver_retire_locked(ctx, receiver, now);
        *has_released_out = 1;
    }

    if (trace_result == (int)POTR_TRACE_RESULT_OK && potr_internal_group_key_decode_number(payload, &number) != POTR_OK)
    {
        trace_result = (int)POTR_TRACE_DISCARD_MALFORMED;
    }

    if (trace_result == (int)POTR_TRACE_RESULT_OK)
    {
        potr_internal_group_key_renewal_acknowledge_locked(ctx, state, number, now);
    }

    return trace_result;
}

/*
 * 送信時はいまの鍵、受信時はパケットの番号の鍵をコピーする。
 * 鍵がない場合は POTR_ERR_DISCONNECTED、その鍵での受信を止めている場合は POTR_ERR_PROTOCOL を返す。
 */
static int select_group_key(potr_context *ctx, const potr_packet *packet, int sending,
                            uint8_t key[POTR_CRYPTO_KEY_SIZE], uint8_t *key_number_out)
{
    const potr_internal_group_key *group_key = NULL;
    cplat_monotonic_time now;

    if (!potr_internal_group_keys_is_available(&ctx->group_keys))
    {
        return POTR_ERR_DISCONNECTED;
    }

    if (sending)
    {
        group_key = &ctx->group_keys.current;
    }
    else if (cplat_monotonic_time_now(&now) == CPLAT_OK)
    {
        group_key = potr_internal_group_keys_find(&ctx->group_keys, packet->key_number, now);
    }

    if (group_key == NULL)
    {
        ctx->group_keys.unknown_key_received = 1;
        return POTR_ERR_DISCONNECTED;
    }

    if (!sending && potr_internal_auth_failure_is_stopped(&group_key->auth_failures) != 0)
    {
        return POTR_ERR_PROTOCOL;
    }

    memcpy(key, group_key->secret, POTR_CRYPTO_KEY_SIZE);

    if (key_number_out != NULL)
    {
        *key_number_out = group_key->number;
    }

    return POTR_OK;
}

/*
 * 監視を無効にした受信者が、送信者の使う鍵を持っていないと判断できる場合に 1 を返す。
 * 監視が有効な受信者は、監視の期限を過ぎたときに鍵の確立をやり直す。
 */
static int has_lost_group_key(const potr_context *ctx, cplat_monotonic_time now)
{
    if (ctx->health_timeout.control == POTR_TIME_CONTROL_VALUE && !cplat_timespan_is_zero(ctx->health_timeout.value))
    {
        return 0;
    }

    return ctx->group_keys.unknown_key_received != 0 &&
           elapsed_reaches(&now, &ctx->group_keys.authenticated_at, milliseconds_span(GROUP_KEY_LOST_TIMEOUT_MS));
}

/* 鍵の確立の途中に TCP で受けたパケットを捨てる理由を返す。HANDSHAKE として処理できる場合は POTR_TRACE_RESULT_OK を返す。 */
static int stream_input_discard_reason(const potr_context *ctx, const potr_internal_certificate_state *state,
                                       const potr_packet *packet)
{
    if (packet->service_id != ctx->service.service_id)
    {
        return (int)POTR_TRACE_DISCARD_SERVICE_MISMATCH;
    }

    /* TCP では KEY と KEY_ACK を使わない。 */
    if (is_key_packet(packet))
    {
        return (int)POTR_TRACE_DISCARD_MALFORMED;
    }

    /* 鍵を確立するまでは、ほかの種別を受け付けない。 */
    if (packet->flags != POTR_FLAG_HANDSHAKE)
    {
        return (int)POTR_TRACE_DISCARD_AUTHENTICATION;
    }

    if (!handshake_is_well_formed(packet))
    {
        return (int)POTR_TRACE_DISCARD_MALFORMED;
    }

    if (state->peer_known && !matches_identity(state, packet))
    {
        return (int)POTR_TRACE_DISCARD_SOURCE_MISMATCH;
    }

    return (int)POTR_TRACE_RESULT_OK;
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

/* 認証の本文があり、通番を使っていない HANDSHAKE なら 1、それ以外は 0 を返す。 */
static int handshake_is_well_formed(const potr_packet *packet)
{
    return packet->payload_size != 0U && packet->payload != NULL && packet->seq_num == 0U && packet->ack_num == 0U;
}

static int matches_identity(const potr_internal_certificate_state *state, const potr_packet *packet)
{
    uint8_t identity[POTR_IDENTITY_SIZE];

    identity_bytes(identity, packet->session_tv_sec, packet->session_id, packet->session_tv_nsec);

    return state->peer_known && memcmp(identity, state->peer_identity, sizeof(identity)) == 0;
}

/* 鍵の確立で 1 パケットに載せる長さの上限を、すべての局が受け取れる長さ以下に収めて返す。 */
static size_t limit_handshake_record(uint16_t payload_limit)
{
    size_t limit = payload_limit;

    if (limit > POTR_INTERNAL_ETHERNET_PAYLOAD_MAX)
    {
        limit = POTR_INTERNAL_ETHERNET_PAYLOAD_MAX;
    }

    return limit;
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

    if (ctx->is_multi_peer && !is_group_type(ctx->service.type))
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

    /* 相手の自局の上限を知る前に送るため、すべての局が受け取れる長さと、自局の上限の小さいほうで送る。 */
    ret = potr_internal_auth_session_create(ctx->credentials, role,
                                            limit_handshake_record(potr_internal_payload_limit(ctx)), &state->session);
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

/*
 * HANDSHAKE、KEY、KEY_ACK のいずれかを送る。KEY と KEY_ACK は、相手ごとの鍵で保護する。
 * TCP では、only_path_idx を記録に使う経路とする。UDP では、送る経路を only_path_idx に限る。
 * ALL_PATHS の場合は、宛先を持つすべての経路へ送る。
 */
static int send_record(potr_context *ctx, potr_internal_certificate_state *state, const uint8_t *record, size_t size,
                       uint16_t flags, cplat_socket_watch *stream_watch, int only_path_idx,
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

    if (ctx->is_multi_peer && !is_group_type(ctx->service.type))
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
    header.member_id = ctx->self_member_id;
    header.session_id = state->local_identifier;
    session_ts_to_hdr(&state->local_timestamp, &header.session_tv_sec, &header.session_tv_nsec);
    ret = potr_internal_packet_build_ping(&packet, &header, 0U, 0U, record, (uint16_t)size);
    if (ret != POTR_OK)
    {
        return ret;
    }

    packet.flags = cplat_hton16(flags);
    packet.max_receive_payload = cplat_hton16(potr_internal_payload_limit(ctx));

    if ((flags & (POTR_FLAG_KEY | POTR_FLAG_KEY_ACK)) != 0U)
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

        if (stream_watch == NULL &&
            (endpoint_is_unset(&state->destination[i]) || ctx->sock[i] == CPLAT_INVALID_SOCKET ||
             (only_path_idx != ALL_PATHS && only_path_idx != i)))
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

        if (stream_watch != NULL && (potr_internal_block_service_paths(ctx) & (1U << only_path_idx)) != 0U)
        {
            ret = POTR_ERR_BLOCKED;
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
            potr_internal_count_sent_size(ctx, sent);

            if (send_rc != CPLAT_OK)
            {
                /* 一部送信済み (sent > 0) の場合も接続は途中で切れているため、呼び出し元が接続を解放する。 */
                ret = potr_internal_result_from_socket_result(send_rc, &detail);
            }

            /* TCP の認証は、接続を公開する前の 1 本の経路で行う。フレームは、その経路の送出として記録する。 */
            potr_internal_trace_point_send(ctx, only_path_idx, &packet, wire, wire_size, NULL, ret, 0);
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
    size_t record_limit;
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

    /*
     * 自局の上限は、認証のセッションを作った後に小さくなることがある。
     * 作った時点の長さの出力も取り出せるよう、領域は変わらない max_payload から決める。
     */
    record_limit = limit_handshake_record(ctx->global.max_payload);
    record = (uint8_t *)cplat_malloc(record_limit);
    if (record == NULL)
    {
        return POTR_ERR_OUT_OF_MEMORY;
    }

    for (;;)
    {
        ret = potr_internal_auth_session_take_output(state->session, record, record_limit, &size);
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

    cplat_secure_zero(record, record_limit);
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

/*
 * callback_mutex と certificate_mutex を保持して受信者管理表を共用します。
 * 新しい受信者を登録できなかった場合は、通信記録に残す破棄の理由を trace_result に設定します。
 */
static potr_internal_receiver *find_receiver(potr_context *ctx, const potr_packet *packet, int create,
                                             cplat_monotonic_time now, int *trace_result)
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
            *trace_result = (int)POTR_TRACE_DISCARD_RESOURCE;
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
        *trace_result = (int)POTR_TRACE_DISCARD_PEER_LIMIT;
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

static const potr_internal_group_member *group_find_member(const potr_context *ctx, uint32_t member_id)
{
    size_t m;

    if (ctx == NULL || ctx->group_members == NULL || member_id == 0U)
    {
        return NULL;
    }

    for (m = 0U; m < ctx->group_member_count; m++)
    {
        if (ctx->group_members[m].member_id == member_id)
        {
            return &ctx->group_members[m];
        }
    }

    return NULL;
}

static int group_is_dtls_initiator(const potr_context *ctx, const potr_internal_group_member *other)
{
    const potr_internal_group_member *self;

    if (ctx == NULL || other == NULL || ctx->group_members == NULL || ctx->group_self_index < 0 ||
        (size_t)ctx->group_self_index >= ctx->group_member_count)
    {
        return 0;
    }

    self = &ctx->group_members[ctx->group_self_index];

    if (self->member_id == other->member_id)
    {
        return 0;
    }

    if (self->is_range != 0)
    {
        return other->is_range == 0;
    }

    if (other->is_range != 0)
    {
        return 0;
    }

    return self->member_id < other->member_id;
}

/*
 * GROUP の相手から届いたハンドシェイクを、認証前の仮の枠で進める。
 * 完了したら、既存のピアへ鍵を引き継ぐか、範囲の端局のピアを作る。
 * 完了するまで、ピア、受信ウィンドウ、経路の状態は変更しない。
 * 通信記録に残す受信の結果 (POTR_TRACE_RESULT_OK、または破棄の理由) を返す。
 */
static int group_handshake_receive(potr_context *ctx, const potr_packet *packet, const cplat_ipv4_endpoint *sender,
                                   int path_idx)
{
    const potr_internal_group_member *member;
    potr_internal_group_handshake_slot *slot;
    const uint8_t *client_random = NULL;
    cplat_monotonic_time now = {0, 0};
    cplat_utc_time pkt_ts;
    int initiator;
    int is_hello;
    int ret;
    int output_ret;
    int new_path;
    int produced = 0;
    int adopted = 0;
    int trace_result = (int)POTR_TRACE_RESULT_OK;

    if (!handshake_is_well_formed(packet))
    {
        return (int)POTR_TRACE_DISCARD_MALFORMED;
    }

    if (ctx->group_handshakes == NULL || cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return (int)POTR_TRACE_DISCARD_RESOURCE;
    }

    member = group_find_member(ctx, packet->member_id);
    if (member == NULL)
    {
        return (int)POTR_TRACE_DISCARD_SOURCE_MISMATCH;
    }

    initiator = group_is_dtls_initiator(ctx, member);
    is_hello = parse_client_hello(packet, &client_random);
    session_ts_from_hdr(packet->session_tv_sec, packet->session_tv_nsec, &pkt_ts);

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    slot = group_find_slot(ctx, packet, &pkt_ts, initiator);
    if (slot == NULL)
    {
        /*
         * 仮の枠は、開始側では周期処理だけが、開始側でない局では ClientHello を受けたときだけが作る。
         * 複数の経路では、完了した後にも同じ flight の複製が届くため、それを新しい試行として扱わない。
         */
        if (initiator != 0)
        {
            trace_result = (int)POTR_TRACE_DISCARD_SESSION;
            goto out_unlock;
        }

        if (is_hello == 0)
        {
            trace_result = group_retransmit_last_flight(ctx, member, packet, &pkt_ts);
            goto out_unlock;
        }

        if (group_is_known_client_hello(ctx, member, packet, &pkt_ts, client_random) != 0)
        {
            trace_result = (int)POTR_TRACE_DISCARD_SESSION;
            goto out_unlock;
        }

        slot = group_acquire_slot(ctx);
        if (slot == NULL)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "group_cert: service_id=%" PRId64 " member_id=%u path=%d"
                       " reason=handshake_slots_full (max_peers=%d)",
                       ctx->service.service_id, (unsigned)packet->member_id, path_idx, ctx->max_peers);
            trace_result = (int)POTR_TRACE_DISCARD_RESOURCE;
            goto out_unlock;
        }

        slot->member_id = packet->member_id;
        slot->peer_session_id = packet->session_id;
        slot->peer_session_ts = pkt_ts;
        slot->created_at = now;
    }

    if (initiator == 0 && slot->certificate.session != NULL && is_hello != 0)
    {
        /* 相手が新しい試行を始めたら、処理中の古い試行を捨てる。 */
        if (group_is_new_attempt(ctx, &slot->certificate, client_random, now) != 0)
        {
            potr_internal_certificate_state_dispose(&slot->certificate);
        }
        else if (client_random != NULL && slot->certificate.flight != NULL)
        {
            /* 同じ試行の ClientHello の再送か、別の経路から届いた複製である。応答を、届いた経路へ送り直す。 */
            slot->certificate.destination[path_idx] = *sender;
            slot->origin[path_idx] = *sender;
            group_resend_flight(ctx, &slot->certificate, path_idx);
            goto out_unlock;
        }
    }

    if (slot->certificate.session == NULL)
    {
        /* 開始側の試行は、周期処理だけが始める。 */
        if (initiator != 0 ||
            (slot->certificate.failed != 0 && !elapsed_reaches(&now, &slot->certificate.retry_at, retry_interval(ctx))))
        {
            trace_result = (int)POTR_TRACE_DISCARD_REFUSED;
            goto out_unlock;
        }

        potr_internal_certificate_state_dispose(&slot->certificate);

        if (group_start_session(ctx, slot, member, 0, now) != POTR_OK)
        {
            trace_result = (int)POTR_TRACE_DISCARD_RESOURCE;
            goto out_unlock;
        }
    }

    if (initiator == 0 && client_random != NULL)
    {
        memcpy(slot->certificate.client_random, client_random, POTR_INTERNAL_DTLS_RANDOM_SIZE);
        slot->certificate.client_random_known = 1;
    }

    slot->peer_session_id = packet->session_id;
    slot->peer_session_ts = pkt_ts;
    identity_bytes(slot->certificate.peer_identity, packet->session_tv_sec, packet->session_id,
                   packet->session_tv_nsec);
    slot->certificate.peer_known = 1;
    new_path = endpoint_is_unset(&slot->certificate.destination[path_idx]);
    slot->certificate.destination[path_idx] = *sender;
    slot->origin[path_idx] = *sender;

    ret = advance_session(&slot->certificate, packet->payload, packet->payload_size);
    if (ret != POTR_OK)
    {
        trace_result = (int)POTR_TRACE_DISCARD_AUTHENTICATION;
    }

    output_ret = flush_output(ctx, &slot->certificate, NULL, ALL_PATHS, NULL, NULL, &produced);
    trace_output_failure("group handshake output", output_ret);

    if (ret == POTR_OK && new_path && !produced)
    {
        group_resend_flight(ctx, &slot->certificate, path_idx);
    }

    if (ret == POTR_OK && slot->certificate.established != 0)
    {
        adopted = group_adopt_certificate(ctx, slot, member, packet, &pkt_ts, sender, path_idx, now, &trace_result);

        /* 引き継いだ場合の枠の状態は空であり、引き継がなかった場合だけ、確立した鍵を捨てる。 */
        potr_internal_certificate_state_dispose(&slot->certificate);
        slot->active = 0;
    }

out_unlock:
    cplat_local_lock_unlock(ctx->callback_mutex);
    cplat_local_lock_unlock(ctx->certificate_mutex);
    cplat_local_lock_unlock(ctx->peers_mutex);

    if (adopted != 0)
    {
        potr_internal_health_thread_wake(ctx);
    }

    return trace_result;
}

/*
 * 平文の ClientHello なら 1、それ以外は 0 を返す。
 * 乱数を含む先頭の断片であれば、client_random_out にその位置を返す。
 */
static int parse_client_hello(const potr_packet *packet, const uint8_t **client_random_out)
{
    if (packet->payload_size <= DTLS_RECORD_HDR_SIZE ||
        packet->payload[DTLS_RECORD_OFF_CONTENT_TYPE] != DTLS_CONTENT_TYPE_HANDSHAKE ||
        packet->payload[DTLS_RECORD_OFF_EPOCH] != 0U || packet->payload[DTLS_RECORD_OFF_EPOCH + 1U] != 0U ||
        packet->payload[DTLS_HS_OFF_MSG_TYPE] != DTLS_HS_CLIENT_HELLO)
    {
        return 0;
    }

    if ((size_t)packet->payload_size >= DTLS_HS_OFF_CLIENT_RANDOM + POTR_INTERNAL_DTLS_RANDOM_SIZE)
    {
        const uint8_t *fragment_offset = packet->payload + DTLS_HS_OFF_FRAGMENT_OFFSET;

        if (fragment_offset[0] == 0U && fragment_offset[1] == 0U && fragment_offset[2] == 0U)
        {
            *client_random_out = packet->payload + DTLS_HS_OFF_CLIENT_RANDOM;
        }
    }

    return 1;
}

/*
 * 開始側でない局の処理中の試行に対して、受けた ClientHello が相手の新しい試行なら 1、同じ試行の再送なら 0 を返す。
 * 乱数で見分ける。乱数を含む断片をまだ受けていない場合だけ、経過時間で判定する。
 */
static int group_is_new_attempt(const potr_context *ctx, const potr_internal_certificate_state *state,
                                const uint8_t *client_random, cplat_monotonic_time now)
{
    if (state->client_random_known == 0)
    {
        return elapsed_reaches(&now, &state->retry_at, retry_interval(ctx));
    }

    return client_random != NULL && memcmp(client_random, state->client_random, POTR_INTERNAL_DTLS_RANDOM_SIZE) != 0;
}

/* 直近の flight を、指定した経路だけへ送り直す。 */
static void group_resend_flight(potr_context *ctx, potr_internal_certificate_state *state, int path_idx)
{
    cplat_ipv4_endpoint destination[POTR_MAX_PATH];
    const struct potr_internal_certificate_flight *record;
    int i;

    memcpy(destination, state->destination, sizeof(destination));

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        if (i != path_idx)
        {
            endpoint_clear(&state->destination[i]);
        }
    }

    /* 補助的な再送出であり、失敗しても相手の再送で再び応答するため、戻り値は明示的に破棄する。 */
    for (record = state->flight; record != NULL; record = record->next)
    {
        (void)send_record(ctx, state, record->bytes, record->size, POTR_FLAG_HANDSHAKE, NULL, ALL_PATHS, NULL, NULL);
    }

    memcpy(state->destination, destination, sizeof(destination));
}

/*
 * パケットに対応する使用中の仮の枠を返す。なければ NULL を返す。
 * 開始側の枠は、最初の応答を受けるまで相手のセッションが分からないため、メンバー ID だけで対応づける。
 */
static potr_internal_group_handshake_slot *group_find_slot(potr_context *ctx, const potr_packet *packet,
                                                           const cplat_utc_time *pkt_ts, int initiator)
{
    int i;

    for (i = 0; i < ctx->max_peers; i++)
    {
        potr_internal_group_handshake_slot *cand = &ctx->group_handshakes[i];

        if (!cand->active || cand->member_id != packet->member_id)
        {
            continue;
        }

        if (initiator != 0 && cand->certificate.peer_known == 0)
        {
            return cand;
        }

        if (cand->peer_session_id == packet->session_id && session_ts_compare(&cand->peer_session_ts, pkt_ts) == 0)
        {
            return cand;
        }
    }

    return NULL;
}

/* 自局が開始側として、メンバーへのハンドシェイクに使っている仮の枠を返す。なければ NULL を返す。 */
static potr_internal_group_handshake_slot *group_find_initiator_slot(potr_context *ctx, uint32_t member_id)
{
    int i;

    for (i = 0; i < ctx->max_peers; i++)
    {
        potr_internal_group_handshake_slot *slot = &ctx->group_handshakes[i];

        if (slot->active && slot->is_initiator != 0 && slot->member_id == member_id)
        {
            return slot;
        }
    }

    return NULL;
}

/* 空いている仮の枠を初期化して返す。空きがなければ NULL を返す。 */
static potr_internal_group_handshake_slot *group_acquire_slot(potr_context *ctx)
{
    int i;

    for (i = 0; i < ctx->max_peers; i++)
    {
        potr_internal_group_handshake_slot *slot = &ctx->group_handshakes[i];

        if (!slot->active)
        {
            memset(slot, 0, sizeof(*slot));
            slot->active = 1;
            return slot;
        }
    }

    return NULL;
}

/*
 * 仮の枠の認証セッションを始め、そのメンバーに期待する証明書名を設定する。
 * 名前を設定できないまま続けると、サービスの peer_names による緩い照合になるため、失敗として扱う。
 */
static int group_start_session(potr_context *ctx, potr_internal_group_handshake_slot *slot,
                               const potr_internal_group_member *member, int client, cplat_monotonic_time now)
{
    int ret;

    slot->created_at = now;
    ret = start_session(ctx, &slot->certificate, client, now);
    if (ret != POTR_OK || member->cert_name == NULL || member->cert_name[0] == '\0')
    {
        return ret;
    }

    ret = potr_internal_auth_session_set_expected_peer_name(slot->certificate.session, member->cert_name);
    if (ret != POTR_OK)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "group_cert: service_id=%" PRId64 " member_id=%u reason=expected_name_setup_failed result=%d",
                   ctx->service.service_id, (unsigned)member->member_id, ret);
        potr_internal_certificate_state_dispose(&slot->certificate);
        slot->certificate.failed = 1;
        slot->certificate.retry_at = now;
    }

    return ret;
}

/* パケットのセッションで鍵を確立済みのピアを返す。なければ NULL を返す。 */
static potr_internal_peer_context *group_find_established_peer(const potr_context *ctx,
                                                               const potr_internal_group_member *member,
                                                               const potr_packet *packet, const cplat_utc_time *pkt_ts)
{
    potr_internal_peer_context *peer;

    if (member->is_range == 0)
    {
        peer = potr_internal_peer_find_group_fixed(ctx, member->member_id);
    }
    else
    {
        peer = potr_internal_peer_find_group_by_session(ctx, member->member_id, packet->session_id, pkt_ts);
    }

    if (peer == NULL || peer->certificate.established == 0 || peer->peer_session_known == 0 ||
        group_compare_session(packet->session_id, pkt_ts, peer->peer_session_id, &peer->peer_session_ts) != 0)
    {
        return NULL;
    }

    return peer;
}

/* 確立済みのハンドシェイクを始めた ClientHello の複製なら 1、それ以外は 0 を返す。 */
static int group_is_known_client_hello(const potr_context *ctx, const potr_internal_group_member *member,
                                       const potr_packet *packet, const cplat_utc_time *pkt_ts,
                                       const uint8_t *client_random)
{
    const potr_internal_peer_context *peer;

    if (client_random == NULL)
    {
        return 0;
    }

    peer = group_find_established_peer(ctx, member, packet, pkt_ts);

    return peer != NULL && peer->certificate.client_random_known != 0 &&
           memcmp(client_random, peer->certificate.client_random, POTR_INTERNAL_DTLS_RANDOM_SIZE) == 0;
}

/*
 * 開始側でない局が鍵を確立した後に、相手の最後の flight が再び届いた場合は、こちらの最後の flight を送り直す。
 * 最後の flight が失われると、相手は確立を終えられず、同じ flight を再送し続けるためである。
 * 鍵は導出済みのため、認証セッションが失敗しても、確立の状態と鍵は変更しない。
 * 通信記録に残す受信の結果 (POTR_TRACE_RESULT_OK、または破棄の理由) を返す。
 * see: https://www.rfc-editor.org/rfc/rfc6347#section-4.2.4
 */
static int group_retransmit_last_flight(potr_context *ctx, const potr_internal_group_member *member,
                                        const potr_packet *packet, const cplat_utc_time *pkt_ts)
{
    potr_internal_peer_context *peer = group_find_established_peer(ctx, member, packet, pkt_ts);
    potr_internal_auth_state auth_state = POTR_INTERNAL_AUTH_STATE_IN_PROGRESS;
    potr_internal_certificate_state *state;
    int ret;

    if (peer == NULL || peer->certificate.session == NULL)
    {
        return (int)POTR_TRACE_DISCARD_SESSION;
    }

    state = &peer->certificate;
    ret = potr_internal_auth_session_receive(state->session, packet->payload, packet->payload_size, &auth_state);
    if (ret != POTR_OK || auth_state == POTR_INTERNAL_AUTH_STATE_FAILED)
    {
        potr_internal_auth_session_dispose(state->session);
        state->session = NULL;
        dispose_flight(state);
        return (int)POTR_TRACE_DISCARD_AUTHENTICATION;
    }

    ret = flush_output(ctx, state, NULL, ALL_PATHS, NULL, NULL, NULL);
    trace_output_failure("group handshake retransmission", ret);

    return (int)POTR_TRACE_RESULT_OK;
}

/*
 * 完了したハンドシェイクの鍵を、ピアの寿命の規則に従ってピアへ引き継ぐ。引き継いだら 1、引き継がなければ 0 を返す。
 * 同じセッションで確立済みの場合も、新しい鍵へ替える。相手だけが鍵を捨ててやり直した場合や、
 * 相手へ最後の flight が届かなかった場合に、古い鍵を使い続けると、双方の鍵が食い違ったまま通信できなくなる。
 * 引き継がなかった場合は、通信記録に残す破棄の理由を trace_result に設定する。
 */
static int group_adopt_certificate(potr_context *ctx, potr_internal_group_handshake_slot *slot,
                                   const potr_internal_group_member *member, const potr_packet *packet,
                                   const cplat_utc_time *pkt_ts, const cplat_ipv4_endpoint *sender, int path_idx,
                                   cplat_monotonic_time now, int *trace_result)
{
    potr_internal_peer_context *peer;
    int session_order;

    if (member->is_range == 0)
    {
        peer = potr_internal_peer_find_group_fixed(ctx, member->member_id);
        if (peer == NULL)
        {
            *trace_result = (int)POTR_TRACE_DISCARD_SOURCE_MISMATCH;
            return 0;
        }
    }
    else
    {
        peer = potr_internal_peer_find_group_by_session(ctx, member->member_id, packet->session_id, pkt_ts);
        if (peer == NULL)
        {
            peer = potr_internal_peer_find_group_range_by_learned_addr(ctx, member->member_id, path_idx, sender);
        }

        if (peer == NULL)
        {
            potr_internal_released_session_entry released_entry;
            int is_peer_limit = 0;

            /* 記録による破棄は枠へ渡す前に検査済みであり、記録の番号だけを使うため、戻り値は明示的に破棄する。 */
            memset(&released_entry, 0, sizeof(released_entry));
            (void)potr_internal_group_check_released_session(ctx, member->member_id, packet->session_id, pkt_ts, NULL,
                                                             now, &released_entry);

            /* ピアの作成は、ほかの作成箇所と同じく callback_mutex を保持せずに行う。 */
            cplat_local_lock_unlock(ctx->callback_mutex);
            peer = potr_internal_peer_create_group_range(ctx, member->member_id, sender, path_idx, &is_peer_limit);
            cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

            if (peer == NULL)
            {
                *trace_result = (int)POTR_TRACE_DISCARD_RESOURCE;

                if (is_peer_limit != 0)
                {
                    *trace_result = (int)POTR_TRACE_DISCARD_PEER_LIMIT;
                }

                return 0;
            }

            if (released_entry.active != 0)
            {
                potr_internal_replay_window_init_from_released(&peer->replay_window, packet->session_id,
                                                               packet->session_tv_sec, packet->session_tv_nsec,
                                                               released_entry.max_counter);
            }

            peer->peer_session_id = packet->session_id;
            peer->peer_session_ts = *pkt_ts;
            peer->peer_session_known = 1;
            peer->cert_pending_notify = 1;
        }
    }

    session_order = group_compare_peer_session(peer, packet->session_id, pkt_ts, now);
    if (session_order < 0)
    {
        *trace_result = (int)POTR_TRACE_DISCARD_SESSION;
        return 0;
    }

    if (session_order > 0)
    {
        /*
         * 前のセッションで待たせていたデータを、受信の状態を作り直す前に渡し終える。
         * 渡す処理は通知ごとに callback_mutex を取るため、その間だけ解放する。ピアは peers_mutex が保護する。
         */
        cplat_local_lock_unlock(ctx->callback_mutex);
        potr_internal_recv_release_held(ctx, peer);
        cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

        group_replace_peer_session(ctx, peer);
        peer->peer_session_id = packet->session_id;
        peer->peer_session_ts = *pkt_ts;
        peer->peer_session_known = 1;
    }

    if (member->is_range != 0)
    {
        peer->dest_addr[path_idx] = *sender;
        peer->learned_path[path_idx] = 1U;
        peer->learned_addr[path_idx] = *sender;
        peer->blocked_paths = potr_internal_block_peer_paths(ctx, peer);
    }

    potr_internal_certificate_state_dispose(&peer->certificate);
    peer->certificate = slot->certificate;
    memset(&slot->certificate, 0, sizeof(slot->certificate));
    peer->released_kind = POTR_INTERNAL_RELEASED_NONE;

    /* 完了の時点から監視の期限を数え、有効な受信がないまま期限を過ぎたら、鍵の確立をやり直せるようにする。 */
    potr_internal_optional_monotonic_time_set(&peer->last_recv_at, now);

    return 1;
}

/* 相手の新しいセッションを受け入れる前に、前のセッションの切断を通知し、受信の状態と未送信の DATA を捨てる。 */
static void group_replace_peer_session(potr_context *ctx, potr_internal_peer_context *peer)
{
    int next_states[POTR_MAX_PATH];
    potr_internal_prepared_path_events prepared;

    potr_internal_zero_path_states(next_states);
    potr_internal_sync_peer_path_state_locked(peer, next_states, &prepared);
    potr_internal_emit_peer_path_events_locked(ctx, peer, &prepared);
    fill_path_ping_state(peer->path_ping_state, POTR_PING_STATE_UNDEFINED, POTR_MAX_PATH);
    memset((void *)peer->remote_path_ping_state, 0, sizeof(peer->remote_path_ping_state));
    peer->send_drop_epoch++;
    peer->released_kind = POTR_INTERNAL_RELEASED_NONE;
    potr_internal_peer_release_recv_state(peer);
    memset(&peer->replay_window, 0, sizeof(peer->replay_window));
}

static void group_certificate_tick(potr_context *ctx, cplat_monotonic_time now)
{
    size_t m;
    int i;
    int is_starved = 0;

    if (ctx->group_handshakes == NULL)
    {
        return;
    }

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    /*
     * 期限切れの仮の枠を破棄する。
     * 開始側でない枠は、時間による DTLS の再送を行わず、開始側の再送を受けたときに応答を送り直す。
     * 時間で再送すると、古い試行の flight が、同じ頃に始まった開始側の新しい試行へ届いて失敗させる。
     */
    for (i = 0; i < ctx->max_peers; i++)
    {
        potr_internal_group_handshake_slot *slot = &ctx->group_handshakes[i];

        if (!slot->active)
        {
            continue;
        }

        if (ctx->health_timeout.control == POTR_TIME_CONTROL_VALUE &&
            !cplat_timespan_is_zero(ctx->health_timeout.value) &&
            elapsed_reaches(&now, &slot->created_at, ctx->health_timeout.value))
        {
            potr_internal_certificate_state_dispose(&slot->certificate);
            slot->active = 0;
        }
    }

    /*
     * 開始側のメンバーについて、鍵が未確立ならハンドシェイクを開始または再試行する。
     * 監視の期限が切れた相手は、開き直して鍵を失った場合があるため、いまの鍵を残したままやり直す。
     * 始めたハンドシェイクは、受信が戻っても最後まで進める。途中でやめると、相手だけが新しい鍵に替わり、
     * 双方の鍵が食い違うためである。
     */
    for (m = 0U; m < ctx->group_member_count; m++)
    {
        const potr_internal_group_member *member = &ctx->group_members[m];
        const potr_internal_peer_context *fixed_peer;

        if (!group_is_dtls_initiator(ctx, member))
        {
            continue;
        }

        fixed_peer = potr_internal_peer_find_group_fixed(ctx, member->member_id);
        if (fixed_peer != NULL && potr_internal_block_is_peer_blocked(ctx, fixed_peer))
        {
            continue;
        }

        if (fixed_peer != NULL && fixed_peer->certificate.established != 0 &&
            fixed_peer->released_kind != POTR_INTERNAL_RELEASED_EXPIRED &&
            group_find_initiator_slot(ctx, member->member_id) == NULL)
        {
            continue;
        }

        if (group_drive_initiator(ctx, member, now) == 0)
        {
            is_starved = 1;

            /* 周回ごとに同じ記録を繰り返さないよう、枠が足りなくなったときだけ残す。 */
            if (ctx->group_handshake_full_logged == 0)
            {
                POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                           "group_cert: service_id=%" PRId64 " member_id=%u"
                           " reason=handshake_slots_full_for_start (max_peers=%d)",
                           ctx->service.service_id, (unsigned)member->member_id, ctx->max_peers);
                ctx->group_handshake_full_logged = 1;
            }
        }
    }

    if (is_starved == 0)
    {
        ctx->group_handshake_full_logged = 0;
    }

    cplat_local_lock_unlock(ctx->callback_mutex);
    cplat_local_lock_unlock(ctx->certificate_mutex);
    cplat_local_lock_unlock(ctx->peers_mutex);
}

/*
 * 開始側として、1 つのメンバーへのハンドシェイクを開始、再送、または再試行する。
 * 仮の枠に空きがなく開始できない場合は 0、それ以外は 1 を返す。
 */
static int group_drive_initiator(potr_context *ctx, const potr_internal_group_member *member, cplat_monotonic_time now)
{
    potr_internal_group_handshake_slot *slot = group_find_initiator_slot(ctx, member->member_id);
    int output_ret;
    int i;

    if (slot != NULL)
    {
        int retransmission_due = is_retransmission_due(&slot->certificate);

        if ((slot->certificate.failed == 0 && slot->certificate.retransmitted == 0 && retransmission_due == 0) ||
            !elapsed_reaches(&now, &slot->certificate.retry_at, retry_interval(ctx)))
        {
            cplat_timespan guard = milliseconds_span(GROUP_RETRY_GUARD_MS);
            cplat_monotonic_time guarded_now = now;

            /*
             * 再試行の直前には再送せず、再試行を待つ。直前に再送すると、相手が古い試行へ返した応答が、
             * 新しい試行へ届いて失敗させる。加算の失敗は時刻の上限への到達だけであり、その場合は再送する。
             */
            if (retransmission_due != 0 &&
                (cplat_monotonic_time_add_timespan(&now, &guard, &guarded_now) != CPLAT_OK ||
                 !elapsed_reaches(&guarded_now, &slot->certificate.retry_at, retry_interval(ctx))))
            {
                retransmit_session(ctx, &slot->certificate);
            }

            return 1;
        }

        potr_internal_certificate_state_dispose(&slot->certificate);
    }
    else
    {
        slot = group_acquire_slot(ctx);
        if (slot == NULL)
        {
            return 0;
        }

        slot->member_id = member->member_id;
        slot->is_initiator = 1;
    }

    if (group_start_session(ctx, slot, member, 1, now) != POTR_OK)
    {
        return 1;
    }

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        if (member->path_present[i] != 0U && ctx->sock[i] != CPLAT_INVALID_SOCKET)
        {
            slot->certificate.destination[i].address = cplat_hton32(member->path_range[i].network);
            slot->certificate.destination[i].port = cplat_hton16(ctx->service.port);
        }
    }

    /* 失敗は advance_session() が状態へ記録し、再試行の周期でやり直すため、戻り値は明示的に破棄する。 */
    (void)advance_session(&slot->certificate, NULL, 0U);
    output_ret = flush_output(ctx, &slot->certificate, NULL, ALL_PATHS, NULL, NULL, NULL);
    trace_output_failure("group handshake output", output_ret);

    return 1;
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

    output_ret = flush_output(ctx, state, NULL, ALL_PATHS, NULL, NULL, NULL);
    trace_output_failure("handshake output", output_ret);
}

/*
 * 最後に送った出力を、同じバイト列のまま、宛先を持つすべての経路へ送り直す。
 * 補助的な送り直しであり、失敗しても DTLS の再送で回復するため、送信の戻り値は明示的に破棄する。
 */
static void resend_flight(potr_context *ctx, potr_internal_certificate_state *state)
{
    const struct potr_internal_certificate_flight *record;

    for (record = state->flight; record != NULL; record = record->next)
    {
        (void)send_record(ctx, state, record->bytes, record->size, POTR_FLAG_HANDSHAKE, NULL, ALL_PATHS, NULL, NULL);
    }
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
    if (size > ctx->recv_payload_capacity)
    {
        potr_internal_recv_report_oversized(ctx, path_idx, wire, NULL);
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
