/**
 *******************************************************************************
 *  @file           packet_seal.c
 *  @brief          パケットの封緘、開封、鍵の世代、128 ビット送出番号の復元、リプレイ検査、認証失敗の計数を行います。
 *
 *******************************************************************************
 */
#include <cplat/base/macro.h>
#include <cplat/base/platform.h>
#include <assert.h>
#include <inttypes.h>
#include <string.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/clock/utc_time.h>
#include <cplat/crypto/crypto.h>
#include <cplat/runtime/memory_lock.h>
#include <cplat/net/byteorder.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/potr_context.h>
#include <porter/infra/potr_trace.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>

/*
 * AES-256-GCM のノンスの構成 [byte]。先頭にセッション識別子 (ネットワーク バイト オーダー) を置き、
 * 続けて送出番号の下位 8 バイト (tx_counter、ネットワーク バイト オーダー) を置く。
 */
#define NONCE_SESSION_ID_SIZE POTR_PKT_SIZE_SESSION_ID
#define NONCE_TX_COUNTER_OFF  NONCE_SESSION_ID_SIZE
#define NONCE_TX_COUNTER_SIZE POTR_PKT_SIZE_TX_COUNTER

/** 世代鍵導出の HKDF info のうちラベルを除いた固定長 [byte]。 */
#define HKDF_INFO_SUFFIX_SIZE (4U + 8U + 4U + 8U + 8U + 4U + 1U + 4U + 16U)
/** PSK 世代鍵導出の HKDF info 長 [byte]。 */
#define PSK_HKDF_INFO_SIZE 78U
/** 証明書方式の相手ごとの秘密から世代鍵を導出する HKDF info 長 [byte]。 */
#define CERT_HKDF_INFO_SIZE 79U
/** グループ鍵から世代鍵を導出する HKDF info 長 [byte]。 */
#define GROUP_HKDF_INFO_SIZE 80U
/** 世代鍵導出の HKDF info 最大長 [byte]。 */
#define MAX_HKDF_INFO_SIZE GROUP_HKDF_INFO_SIZE

/** 認証失敗の最初の警告を出すシフト量 (基準の 2^-16 倍)。 */
#define AUTH_FAIL_WARN_SHIFT 16U

static_assert(NONCE_TX_COUNTER_OFF + NONCE_TX_COUNTER_SIZE == POTR_CRYPTO_NONCE_SIZE,
              "porter: nonce layout must fill POTR_CRYPTO_NONCE_SIZE");
static_assert(POTR_CRYPTO_NONCE_SIZE ==
                  CPLAT_SIZEOF_MEMBER(potr_packet, session_id) + CPLAT_SIZEOF_MEMBER(potr_packet, tx_counter),
              "porter: nonce must consist of session_id and tx_counter");
static_assert(POTR_CRYPTO_KEY_SIZE > 0U && POTR_CRYPTO_TAG_SIZE > 0U, "porter: crypto sizes must be positive");
static_assert(POTR_KEY_GENERATION_SHIFT == 23U, "porter: key generation shift must be 23 (2^23 packets)");
static_assert(POTR_AUTH_FAIL_LIMIT_BASE == (UINT64_C(1) << 52), "porter: auth fail base limit must be 2^52");
static_assert(POTR_AUTH_FAIL_LIMIT_MIN == (UINT64_C(1) << 36), "porter: auth fail minimum limit must be 2^36");
static_assert(POTR_AUTH_FAIL_MAX_STATIONS == (UINT64_C(1) << 16), "porter: auth fail max stations must be 2^16");
static_assert((POTR_AUTH_FAIL_LIMIT_BASE / POTR_AUTH_FAIL_MAX_STATIONS) == POTR_AUTH_FAIL_LIMIT_MIN,
              "porter: auth fail base divided by max stations must equal minimum");

static void spin_lock(cplat_atomic_i32 *lock);
static void spin_unlock(cplat_atomic_i32 *lock);
static int reserve_next_counter(potr_internal_tx_session *session, potr_internal_u128 *counter_out);
static int derive_session_key_with_label(const uint8_t *label, size_t label_len,
                                         const uint8_t secret[POTR_CRYPTO_KEY_SIZE], int64_t service_id,
                                         uint32_t sender_member_id, int64_t session_tv_sec, int64_t session_tv_nsec,
                                         uint32_t session_id, potr_internal_psk_dest_kind dest_kind,
                                         uint32_t dest_member_id, potr_internal_u128 key_generation,
                                         uint8_t key_out[POTR_CRYPTO_KEY_SIZE]);
static int derive_from_spec(const potr_internal_seal_key_spec *spec, potr_internal_u128 key_generation,
                            uint8_t key_out[POTR_CRYPTO_KEY_SIZE]);
static int seal_internal(const potr_context *ctx, potr_internal_tx_session *session, const potr_packet *packet,
                         const uint8_t *direct_key, const potr_internal_seal_key_spec *key_spec, uint8_t *wire,
                         size_t *wire_size);
static uint32_t get_be32(const uint8_t *src);
static uint64_t to_network_u64(uint64_t value);
static uint64_t from_network_u64(uint64_t value);
static void put_be32(uint8_t *dst, uint32_t value);
static void put_be64(uint8_t *dst, uint64_t value);
static void put_be128(uint8_t *dst, potr_internal_u128 value);
static void encode_header(const potr_packet *header, uint8_t *wire);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_u128_compare(potr_internal_u128 a, potr_internal_u128 b)
{
    if (a.hi < b.hi)
    {
        return -1;
    }

    if (a.hi > b.hi)
    {
        return 1;
    }

    if (a.lo < b.lo)
    {
        return -1;
    }

    if (a.lo > b.lo)
    {
        return 1;
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_u128 potr_internal_u128_add(potr_internal_u128 a, potr_internal_u128 b)
{
    potr_internal_u128 res;

    res.lo = a.lo + b.lo;
    res.hi = a.hi + b.hi + ((res.lo < a.lo) ? UINT64_C(1) : UINT64_C(0));

    return res;
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_u128 potr_internal_u128_sub(potr_internal_u128 a, potr_internal_u128 b)
{
    potr_internal_u128 res;

    res.lo = a.lo - b.lo;
    res.hi = a.hi - b.hi - ((a.lo < b.lo) ? UINT64_C(1) : UINT64_C(0));

    return res;
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_u128 potr_internal_u128_key_generation(potr_internal_u128 counter)
{
    potr_internal_u128 gen;

    gen.hi = counter.hi >> POTR_KEY_GENERATION_SHIFT;
    gen.lo = (counter.lo >> POTR_KEY_GENERATION_SHIFT) | (counter.hi << (64U - POTR_KEY_GENERATION_SHIFT));

    return gen;
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_u128 potr_internal_u128_reconstruct(potr_internal_u128 expected, uint32_t hdr_high, uint64_t hdr_low)
{
    /*
     * RFC 9000 付録 A.3 の復元手順を 96 ビット (半窓 2^95、窓幅 2^96) と 128 ビット完全番号へ適用する。
     * see: https://www.rfc-editor.org/rfc/rfc9000.html#appendix-A.3
     */
    const potr_internal_u128 half = {UINT64_C(1) << 31, 0U};
    const potr_internal_u128 step = {UINT64_C(1) << 32, 0U};
    const potr_internal_u128 u128_max = {UINT64_MAX, UINT64_MAX};
    potr_internal_u128 candidate;

    candidate.hi = (expected.hi & UINT64_C(0xFFFFFFFF00000000)) | (uint64_t)hdr_high;
    candidate.lo = hdr_low;

    if (potr_internal_u128_compare(expected, half) >= 0 &&
        potr_internal_u128_compare(candidate, potr_internal_u128_sub(expected, half)) <= 0 &&
        potr_internal_u128_compare(candidate, potr_internal_u128_sub(u128_max, step)) <= 0)
    {
        candidate = potr_internal_u128_add(candidate, step);
    }
    else if (potr_internal_u128_compare(expected, potr_internal_u128_sub(u128_max, half)) <= 0 &&
             potr_internal_u128_compare(candidate, potr_internal_u128_add(expected, half)) > 0 &&
             potr_internal_u128_compare(candidate, step) >= 0)
    {
        candidate = potr_internal_u128_sub(candidate, step);
    }

    return candidate;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_tx_session_init(potr_internal_tx_session *session)
{
    if (session == NULL)
    {
        return;
    }

    cplat_atomic_store_i32(&session->counter_lock, 0, CPLAT_MEMORY_ORDER_RELAXED);
    session->next_counter_hi = 0U;
    session->next_counter_lo = 0U;
    cplat_atomic_store_i32(&session->exhausted, 0, CPLAT_MEMORY_ORDER_RELAXED);
    session->_pad_exhausted = 0;
    session->start_monotonic_time = (cplat_monotonic_time){0, 0};
    session->start_mono_valid = (cplat_monotonic_time_now(&session->start_monotonic_time) == CPLAT_OK);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_tx_session_resolve_counter(potr_internal_tx_session *session,
                                             const uint8_t counter_field[POTR_NACK_PAYLOAD_SIZE],
                                             potr_internal_u128 *counter_out)
{
    const uint32_t high = get_be32(counter_field);
    const uint64_t low = ((uint64_t)get_be32(counter_field + POTR_PKT_SIZE_TX_COUNTER_HIGH) << 32U) |
                         get_be32(counter_field + POTR_PKT_SIZE_TX_COUNTER_HIGH + 4U);
    potr_internal_u128 next_counter;
    potr_internal_u128 counter;

    spin_lock(&session->counter_lock);
    next_counter.hi = session->next_counter_hi;
    next_counter.lo = session->next_counter_lo;
    spin_unlock(&session->counter_lock);

    counter = potr_internal_u128_reconstruct(next_counter, high, low);
    if (potr_internal_u128_compare(counter, next_counter) >= 0)
    {
        return POTR_ERR_PROTOCOL;
    }

    *counter_out = counter;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_tx_session_resolve_nack(potr_internal_tx_session *session, const potr_packet *nack,
                                          potr_internal_u128 *counter_out)
{
    if (nack->payload == NULL || nack->payload_size != POTR_NACK_PAYLOAD_SIZE)
    {
        return POTR_ERR_PROTOCOL;
    }

    return potr_internal_tx_session_resolve_counter(session, nack->payload, counter_out);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_accepted_counter_note(potr_internal_accepted_counter *record, const potr_packet *packet)
{
    const potr_internal_u128 one = {0U, 1U};
    potr_internal_u128 expected = {0U, 0U};
    potr_internal_u128 counter;
    int same_session;

    if (record == NULL || packet == NULL)
    {
        return;
    }

    same_session = record->known != 0 && record->session_id == packet->session_id &&
                   record->session_tv_sec == packet->session_tv_sec &&
                   record->session_tv_nsec == packet->session_tv_nsec;

    if (same_session != 0)
    {
        /* 送出番号の最大値は送出に使わないため、1 を加えても一巡しない。 */
        expected = potr_internal_u128_add(record->highest, one);
    }

    counter = potr_internal_u128_reconstruct(expected, packet->tx_counter_high, packet->tx_counter);

    if (same_session != 0 && potr_internal_u128_compare(counter, record->highest) <= 0)
    {
        return;
    }

    record->highest = counter;
    record->session_tv_sec = packet->session_tv_sec;
    record->session_tv_nsec = packet->session_tv_nsec;
    record->session_id = packet->session_id;
    record->known = 1;
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_psk_dest_kind potr_internal_psk_packet_dest(potr_type type, potr_role role, int sending)
{
    int is_shared = (type == POTR_TYPE_MULTICAST || type == POTR_TYPE_BROADCAST ||
                     type == POTR_TYPE_MULTICAST_RAW || type == POTR_TYPE_BROADCAST_RAW);

    if (is_shared && ((sending != 0 && role == POTR_ROLE_SENDER) || (sending == 0 && role == POTR_ROLE_RECEIVER)))
    {
        return POTR_INTERNAL_PSK_DEST_SHARED;
    }

    return POTR_INTERNAL_PSK_DEST_UNICAST;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_psk_derive_session_key(const uint8_t psk[POTR_CRYPTO_KEY_SIZE], int64_t service_id,
                                         uint32_t sender_member_id, int64_t session_tv_sec, int64_t session_tv_nsec,
                                         uint32_t session_id, potr_internal_psk_dest_kind dest_kind,
                                         uint32_t dest_member_id, potr_internal_u128 key_generation,
                                         uint8_t key_out[POTR_CRYPTO_KEY_SIZE])
{
    static const uint8_t kLabel[] = "porter-psk-session-v7";

    static_assert((sizeof(kLabel) - 1U) + HKDF_INFO_SUFFIX_SIZE == PSK_HKDF_INFO_SIZE,
                  "porter: PSK HKDF info must be 78 bytes");

    return derive_session_key_with_label(kLabel, sizeof(kLabel) - 1U, psk, service_id, sender_member_id,
                                         session_tv_sec, session_tv_nsec, session_id, dest_kind, dest_member_id,
                                         key_generation, key_out);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_cert_derive_session_key(const uint8_t secret[POTR_CRYPTO_KEY_SIZE], int64_t service_id,
                                          uint32_t sender_member_id, int64_t session_tv_sec, int64_t session_tv_nsec,
                                          uint32_t session_id, potr_internal_psk_dest_kind dest_kind,
                                          uint32_t dest_member_id, potr_internal_u128 key_generation,
                                          uint8_t key_out[POTR_CRYPTO_KEY_SIZE])
{
    static const uint8_t kLabel[] = "porter-cert-session-v7";

    static_assert((sizeof(kLabel) - 1U) + HKDF_INFO_SUFFIX_SIZE == CERT_HKDF_INFO_SIZE,
                  "porter: cert HKDF info must be 79 bytes");

    return derive_session_key_with_label(kLabel, sizeof(kLabel) - 1U, secret, service_id, sender_member_id,
                                         session_tv_sec, session_tv_nsec, session_id, dest_kind, dest_member_id,
                                         key_generation, key_out);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_group_derive_session_key(const uint8_t group_key[POTR_CRYPTO_KEY_SIZE], int64_t service_id,
                                           uint32_t sender_member_id, int64_t session_tv_sec, int64_t session_tv_nsec,
                                           uint32_t session_id, potr_internal_psk_dest_kind dest_kind,
                                           uint32_t dest_member_id, potr_internal_u128 key_generation,
                                           uint8_t key_out[POTR_CRYPTO_KEY_SIZE])
{
    static const uint8_t kLabel[] = "porter-group-session-v7";

    static_assert((sizeof(kLabel) - 1U) + HKDF_INFO_SUFFIX_SIZE == GROUP_HKDF_INFO_SIZE,
                  "porter: group HKDF info must be 80 bytes");

    return derive_session_key_with_label(kLabel, sizeof(kLabel) - 1U, group_key, service_id, sender_member_id,
                                         session_tv_sec, session_tv_nsec, session_id, dest_kind, dest_member_id,
                                         key_generation, key_out);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_seal_derived(potr_internal_tx_session *session, const potr_packet *packet,
                                      const potr_internal_seal_key_spec *key_spec, uint8_t *wire, size_t *wire_size)
{
    return seal_internal(NULL, session, packet, NULL, key_spec, wire, wire_size);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_seal(potr_internal_tx_session *session, const potr_packet *packet, const uint8_t *key,
                              uint8_t *wire, size_t *wire_size)
{
    return seal_internal(NULL, session, packet, key, NULL, wire, wire_size);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_seal_for_context(potr_context *ctx, potr_internal_tx_session *session,
                                          const potr_packet *packet, uint8_t *wire, size_t *wire_size)
{
    return potr_internal_packet_seal_for_context_dest(ctx, session, packet, 0U, wire, wire_size);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_seal_for_context_dest(potr_context *ctx, potr_internal_tx_session *session,
                                               const potr_packet *packet, uint32_t dest_member_id, uint8_t *wire,
                                               size_t *wire_size)
{
    potr_internal_seal_key_spec key_spec;
    const potr_internal_seal_key_spec *spec_ptr = NULL;
    int ret;

    if (ctx == NULL || session == NULL || packet == NULL || wire == NULL || wire_size == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    memset(&key_spec, 0, sizeof(key_spec));

    if (ctx->service.auth == POTR_AUTH_CERT)
    {
        uint16_t host_flags = cplat_ntoh16(packet->flags);

        if (host_flags != POTR_FLAG_HANDSHAKE)
        {
            ret = potr_internal_certificate_key(ctx, session, packet, 1, key_spec.secret, &key_spec.key_number);
            if (ret != POTR_OK)
            {
                cplat_secure_zero(&key_spec, sizeof(key_spec));
                return ret;
            }

            if (type_uses_shared_destination(raw_base_type(ctx->service.type)) && ctx->role == POTR_ROLE_SENDER &&
                (host_flags &
                 (POTR_FLAG_DATA | POTR_FLAG_PING | POTR_FLAG_REJECT | POTR_FLAG_FIN | POTR_FLAG_FLOW_CONTROL)) != 0U)
            {
                key_spec.kind = POTR_INTERNAL_SEAL_KEY_GROUP;
                key_spec.dest_kind = POTR_INTERNAL_PSK_DEST_SHARED;
            }
            else
            {
                key_spec.kind = POTR_INTERNAL_SEAL_KEY_CERT;
                key_spec.dest_kind = POTR_INTERNAL_PSK_DEST_UNICAST;
            }

            spec_ptr = &key_spec;
        }
    }
    else if (ctx->service.encrypt_enabled)
    {
        memcpy(key_spec.secret, ctx->service.encrypt_key, POTR_CRYPTO_KEY_SIZE);
        key_spec.kind = POTR_INTERNAL_SEAL_KEY_PSK;
        key_spec.dest_kind = potr_internal_psk_packet_dest(ctx->service.type, ctx->role, 1);
        spec_ptr = &key_spec;
    }

    if (spec_ptr != NULL)
    {
        key_spec.service_id = (int64_t)from_network_u64((uint64_t)packet->service_id);
        key_spec.sender_member_id = cplat_ntoh32(packet->member_id);
        key_spec.dest_member_id = dest_member_id;
        key_spec.session_tv_sec = (int64_t)from_network_u64((uint64_t)packet->session_tv_sec);
        key_spec.session_tv_nsec = (int64_t)from_network_u64((uint64_t)packet->session_tv_nsec);
        key_spec.session_id = cplat_ntoh32(packet->session_id);
    }

    /* 世代の境界で番号と鍵が食い違わないよう、必ず番号を先に確保してから世代鍵を導出して封緘する。 */
    ret = seal_internal(ctx, session, packet, NULL, spec_ptr, wire, wire_size);
    cplat_secure_zero(&key_spec, sizeof(key_spec));

    if (ret == POTR_ERR_DISCONNECTED)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "packet seal: 128-bit transmit counter exhausted, closing session");

        if (ctx->is_multi_peer && session != &ctx->tx_session)
        {
            cplat_atomic_store_i32(&session->exhausted, 1, CPLAT_MEMORY_ORDER_RELEASE);
        }
        else
        {
            cplat_atomic_store_i32(&ctx->fatal_error, ret, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, ret);
        }
    }

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_seal_for_group_peer(potr_context *ctx, const struct potr_internal_peer_context *peer,
                                             const potr_packet *packet, uint8_t *wire, size_t *wire_size)
{
    potr_internal_seal_key_spec key_spec;
    const potr_internal_seal_key_spec *spec_ptr = NULL;
    int ret;

    if (ctx == NULL || peer == NULL || packet == NULL || wire == NULL || wire_size == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    memset(&key_spec, 0, sizeof(key_spec));

    if (ctx->service.auth == POTR_AUTH_CERT)
    {
        uint16_t host_flags = cplat_ntoh16(packet->flags);

        if (host_flags != POTR_FLAG_HANDSHAKE)
        {
            ret = potr_internal_certificate_key_for_peer(ctx, peer, 1, key_spec.secret);
            if (ret != POTR_OK)
            {
                cplat_secure_zero(&key_spec, sizeof(key_spec));
                return ret;
            }

            key_spec.kind = POTR_INTERNAL_SEAL_KEY_CERT;
            key_spec.dest_kind = POTR_INTERNAL_PSK_DEST_UNICAST;
            spec_ptr = &key_spec;
        }
    }
    else if (ctx->service.encrypt_enabled)
    {
        memcpy(key_spec.secret, ctx->service.encrypt_key, POTR_CRYPTO_KEY_SIZE);
        key_spec.kind = POTR_INTERNAL_SEAL_KEY_PSK;
        key_spec.dest_kind = POTR_INTERNAL_PSK_DEST_UNICAST;
        spec_ptr = &key_spec;
    }

    if (spec_ptr != NULL)
    {
        key_spec.service_id = (int64_t)from_network_u64((uint64_t)packet->service_id);
        key_spec.sender_member_id = cplat_ntoh32(packet->member_id);
        key_spec.dest_member_id = peer->member_id;
        key_spec.session_tv_sec = (int64_t)from_network_u64((uint64_t)packet->session_tv_sec);
        key_spec.session_tv_nsec = (int64_t)from_network_u64((uint64_t)packet->session_tv_nsec);
        key_spec.session_id = cplat_ntoh32(packet->session_id);
    }

    ret = seal_internal(ctx, &ctx->tx_session, packet, NULL, spec_ptr, wire, wire_size);
    cplat_secure_zero(&key_spec, sizeof(key_spec));

    if (ret == POTR_ERR_DISCONNECTED)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR, "packet seal: 128-bit transmit counter exhausted, closing session");
        cplat_atomic_store_i32(&ctx->fatal_error, ret, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, ret);
    }

    return ret;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_open_ex(potr_packet *packet, const uint8_t *wire_header, const uint8_t *key,
                                 uint8_t *plaintext, size_t capacity, int *auth_failed_out)
{
    uint8_t nonce[POTR_CRYPTO_NONCE_SIZE];
    size_t plaintext_len = capacity;
    int ret;

    if (auth_failed_out != NULL)
    {
        *auth_failed_out = 0;
    }

    if (packet == NULL || wire_header == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (!(packet->flags & POTR_FLAG_ENCRYPTED))
    {
        if (key != NULL)
        {
            return POTR_ERR_PROTOCOL;
        }

        return POTR_OK;
    }

    if (packet->payload_size < POTR_CRYPTO_TAG_SIZE ||
        (!(packet->flags & (POTR_FLAG_DATA | POTR_FLAG_NACK | POTR_FLAG_PING | POTR_FLAG_REPORT | POTR_FLAG_KEY |
                            POTR_FLAG_KEY_ACK | POTR_FLAG_FLOW_CONTROL)) &&
         packet->payload_size != POTR_CRYPTO_TAG_SIZE) ||
        key == NULL)
    {
        return POTR_ERR_PROTOCOL;
    }

    if (plaintext == NULL || packet->payload == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    memcpy(nonce, wire_header + POTR_PKT_OFF_SESSION_ID, NONCE_SESSION_ID_SIZE);
    memcpy(nonce + NONCE_TX_COUNTER_OFF, wire_header + POTR_PKT_OFF_TX_COUNTER, NONCE_TX_COUNTER_SIZE);
    ret = cplat_crypto_decrypt(plaintext, &plaintext_len, packet->payload, packet->payload_size, key, nonce,
                               wire_header, POTR_PACKET_HEADER_SIZE);
    if (ret != CPLAT_OK)
    {
        if (ret == CPLAT_ERR_AUTHENTICATION_FAILED)
        {
            if (auth_failed_out != NULL)
            {
                *auth_failed_out = 1;
            }

            return POTR_ERR_PROTOCOL;
        }

        if (ret == CPLAT_ERR_OUT_OF_MEMORY)
        {
            return POTR_ERR_OUT_OF_MEMORY;
        }

        if (ret == CPLAT_ERR_INVALID_ARGUMENT || ret == CPLAT_ERR_BUFFER_TOO_SMALL || ret == CPLAT_ERR_OUT_OF_RANGE)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }

        return POTR_ERR_UNKNOWN;
    }

    /*
     * 復号・認証後に payload を平文 (空なら NULL) へ差し替え、メモリ上の flags も
     * 平文の状態へ合わせる (DATA 以外の制御パケットでも payload と flags の状態を一致させる)。
     * 後続のリプレイ検出 (thread_recv_replay_packet) は元の暗号化状態の判定に wire_header を参照する。
     */
    packet->payload = NULL;

    if (plaintext_len != 0U)
    {
        packet->payload = plaintext;
    }

    packet->payload_size = (uint16_t)plaintext_len;
    packet->flags = (uint16_t)(packet->flags & ~POTR_FLAG_ENCRYPTED);

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_packet_open(potr_packet *packet, const uint8_t *wire_header, const uint8_t *key, uint8_t *plaintext,
                              size_t capacity)
{
    return potr_internal_packet_open_ex(packet, wire_header, key, plaintext, capacity, NULL);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_replay_window_prepare(potr_internal_replay_window *window, const potr_packet *packet)
{
    if (window == NULL || packet == NULL)
    {
        return;
    }

    if (window->session_id != packet->session_id || window->session_tv_sec != packet->session_tv_sec ||
        window->session_tv_nsec != packet->session_tv_nsec)
    {
        memset(window, 0, sizeof(*window));
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_replay_window_init_from_released(potr_internal_replay_window *window, uint32_t session_id,
                                                    int64_t session_tv_sec, int64_t session_tv_nsec,
                                                    potr_internal_u128 max_counter)
{
    size_t i;

    if (window == NULL)
    {
        return;
    }

    memset(window, 0, sizeof(*window));
    window->known = 1;
    window->session_id = session_id;
    window->session_tv_sec = session_tv_sec;
    window->session_tv_nsec = session_tv_nsec;
    window->highest = max_counter;

    /* 記録されていた最大番号以下をすべて受信済みとして開始する。 */
    for (i = 0U; i < POTR_REPLAY_WINDOW_WORDS; i++)
    {
        window->bitmap[i] = UINT64_MAX;
    }
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_u128 potr_internal_replay_window_expected(const potr_internal_replay_window *window,
                                                        const potr_packet *packet)
{
    const potr_internal_u128 zero = {0U, 0U};
    const potr_internal_u128 one = {0U, 1U};
    const potr_internal_u128 u128_max = {UINT64_MAX, UINT64_MAX};

    if (window == NULL || packet == NULL || !window->known)
    {
        return zero;
    }

    if (window->session_id != packet->session_id || window->session_tv_sec != packet->session_tv_sec ||
        window->session_tv_nsec != packet->session_tv_nsec)
    {
        return zero;
    }

    if (potr_internal_u128_compare(window->highest, u128_max) == 0)
    {
        return u128_max;
    }

    return potr_internal_u128_add(window->highest, one);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_replay_window_accept_full(potr_internal_replay_window *window, const potr_packet *packet,
                                            potr_internal_u128 full_counter)
{
    potr_internal_u128 distance;
    size_t word;
    uint64_t bit;
    int same_session;

    if (window == NULL || packet == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    same_session = window->known && window->session_id == packet->session_id &&
                   window->session_tv_sec == packet->session_tv_sec &&
                   window->session_tv_nsec == packet->session_tv_nsec;
    if (!same_session)
    {
        if (window->known &&
            (packet->session_tv_sec < window->session_tv_sec ||
             (packet->session_tv_sec == window->session_tv_sec && packet->session_tv_nsec < window->session_tv_nsec) ||
             (packet->session_tv_sec == window->session_tv_sec && packet->session_tv_nsec == window->session_tv_nsec &&
              packet->session_id < window->session_id)))
        {
            return POTR_ERR_PROTOCOL;
        }

        memset(window, 0, sizeof(*window));
        window->known = 1;
        window->session_id = packet->session_id;
        window->session_tv_sec = packet->session_tv_sec;
        window->session_tv_nsec = packet->session_tv_nsec;
        window->highest = full_counter;
    }

    if (potr_internal_u128_compare(full_counter, window->highest) > 0)
    {
        uint64_t shifted[POTR_REPLAY_WINDOW_WORDS] = {0};
        size_t i;

        distance = potr_internal_u128_sub(full_counter, window->highest);
        if (distance.hi == 0U && distance.lo < POTR_REPLAY_WINDOW_BITS)
        {
            /* 右辺のシフト数を POTR_REPLAY_WINDOW_WORD_BITS 未満に保ち、ビットマップの記録を距離分だけ移動する。 */
            for (i = 0U; i < POTR_REPLAY_WINDOW_BITS - (size_t)distance.lo; i++)
            {
                if ((window->bitmap[i / POTR_REPLAY_WINDOW_WORD_BITS] &
                     (UINT64_C(1) << (i % POTR_REPLAY_WINDOW_WORD_BITS))) != 0U)
                {
                    size_t target = i + (size_t)distance.lo;
                    shifted[target / POTR_REPLAY_WINDOW_WORD_BITS] |= UINT64_C(1)
                                                                      << (target % POTR_REPLAY_WINDOW_WORD_BITS);
                }
            }
        }

        memcpy(window->bitmap, shifted, sizeof(shifted));
        window->highest = full_counter;
    }

    distance = potr_internal_u128_sub(window->highest, full_counter);
    if (distance.hi != 0U || distance.lo >= POTR_REPLAY_WINDOW_BITS)
    {
        return POTR_ERR_PROTOCOL;
    }

    word = (size_t)(distance.lo / POTR_REPLAY_WINDOW_WORD_BITS);
    bit = UINT64_C(1) << (distance.lo % POTR_REPLAY_WINDOW_WORD_BITS);
    if ((window->bitmap[word] & bit) != 0U)
    {
        return POTR_ERR_PROTOCOL;
    }

    window->bitmap[word] |= bit;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_replay_window_accept(potr_internal_replay_window *window, const potr_packet *packet)
{
    potr_internal_u128 expected;
    potr_internal_u128 full_counter;

    if (window == NULL || packet == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    expected = potr_internal_replay_window_expected(window, packet);
    full_counter = potr_internal_u128_reconstruct(expected, packet->tx_counter_high, packet->tx_counter);

    return potr_internal_replay_window_accept_full(window, packet, full_counter);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_auth_failure_init(potr_internal_auth_failure_state *state, uint64_t threshold)
{
    if (state == NULL)
    {
        return;
    }

    spin_lock(&state->lock);
    cplat_atomic_store_i32(&state->stopped, 0, CPLAT_MEMORY_ORDER_RELEASE);
    state->count = 0U;
    state->threshold = threshold;
    state->next_warn = (threshold >= (UINT64_C(1) << AUTH_FAIL_WARN_SHIFT)) ? (threshold >> AUTH_FAIL_WARN_SHIFT) : 0U;
    spin_unlock(&state->lock);
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_auth_fail_action potr_internal_auth_failure_record(potr_internal_auth_failure_state *state,
                                                                 const char *label, int64_t service_id)
{
    potr_internal_auth_fail_action action = POTR_INTERNAL_AUTH_FAIL_NONE;
    uint64_t count = 0U;
    uint64_t threshold = 0U;
    const char *secret_label = (label != NULL) ? label : "secret";

    if (state == NULL)
    {
        return POTR_INTERNAL_AUTH_FAIL_NONE;
    }

    spin_lock(&state->lock);
    threshold = state->threshold;

    if (threshold == 0U)
    {
        spin_unlock(&state->lock);
        return POTR_INTERNAL_AUTH_FAIL_NONE;
    }

    if (cplat_atomic_load_i32(&state->stopped, CPLAT_MEMORY_ORDER_RELAXED) != 0)
    {
        spin_unlock(&state->lock);
        return POTR_INTERNAL_AUTH_FAIL_ALREADY_STOPPED;
    }

    if (state->count < UINT64_MAX)
    {
        state->count++;
    }

    count = state->count;

    if (count >= threshold)
    {
        cplat_atomic_store_i32(&state->stopped, 1, CPLAT_MEMORY_ORDER_RELEASE);
        state->next_warn = 0U;
        action = POTR_INTERNAL_AUTH_FAIL_STOPPED;
    }
    else if (state->next_warn != 0U && count >= state->next_warn)
    {
        action = POTR_INTERNAL_AUTH_FAIL_WARN;

        if (state->next_warn >= (threshold >> 1U))
        {
            state->next_warn = 0U;
        }
        else
        {
            state->next_warn <<= 1U;
        }
    }

    spin_unlock(&state->lock);

    if (action == POTR_INTERNAL_AUTH_FAIL_WARN)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                   "auth[service_id=%" PRId64 " secret=%s]: authentication failures reached %" PRIu64
                   " (threshold=%" PRIu64 ")",
                   service_id, secret_label, count, threshold);
    }
    else if (action == POTR_INTERNAL_AUTH_FAIL_STOPPED)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "auth[service_id=%" PRId64 " secret=%s]: authentication failures reached threshold %" PRIu64
                   ", stopping receive and disconnecting",
                   service_id, secret_label, threshold);
    }

    return action;
}

static void spin_lock(cplat_atomic_i32 *lock)
{
    int32_t expected = 0;

    while (!cplat_atomic_compare_exchange_i32(lock, &expected, 1, CPLAT_MEMORY_ORDER_ACQUIRE))
    {
        expected = 0;
    }
}

static void spin_unlock(cplat_atomic_i32 *lock)
{
    cplat_atomic_store_i32(lock, 0, CPLAT_MEMORY_ORDER_RELEASE);
}

static int reserve_next_counter(potr_internal_tx_session *session, potr_internal_u128 *counter_out)
{
    potr_internal_u128 cur;

    spin_lock(&session->counter_lock);
    cur.hi = session->next_counter_hi;
    cur.lo = session->next_counter_lo;

    if (cur.hi == UINT64_MAX && cur.lo == UINT64_MAX)
    {
        spin_unlock(&session->counter_lock);
        return POTR_ERR_DISCONNECTED;
    }

    if (cur.lo == UINT64_MAX)
    {
        session->next_counter_lo = 0U;
        session->next_counter_hi = cur.hi + 1U;
    }
    else
    {
        session->next_counter_lo = cur.lo + 1U;
    }

    spin_unlock(&session->counter_lock);
    *counter_out = cur;

    return POTR_OK;
}

static int derive_session_key_with_label(const uint8_t *label, size_t label_len,
                                         const uint8_t secret[POTR_CRYPTO_KEY_SIZE], int64_t service_id,
                                         uint32_t sender_member_id, int64_t session_tv_sec, int64_t session_tv_nsec,
                                         uint32_t session_id, potr_internal_psk_dest_kind dest_kind,
                                         uint32_t dest_member_id, potr_internal_u128 key_generation,
                                         uint8_t key_out[POTR_CRYPTO_KEY_SIZE])
{
    uint8_t info[MAX_HKDF_INFO_SIZE];
    size_t offset = 0U;
    uint32_t effective_dest_member_id;

    if (label == NULL || label_len == 0U || label_len + HKDF_INFO_SUFFIX_SIZE > sizeof(info) || secret == NULL ||
        key_out == NULL || (dest_kind != POTR_INTERNAL_PSK_DEST_UNICAST && dest_kind != POTR_INTERNAL_PSK_DEST_SHARED))
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    effective_dest_member_id = (dest_kind == POTR_INTERNAL_PSK_DEST_SHARED) ? 0U : dest_member_id;

    /*
     * RFC 5869 の info へ、ラベル・版・サービス ID・送信者メンバー ID・セッション・宛先種別・宛先メンバー ID・
     * 鍵の世代 (16 [byte]) を固定長ビッグ エンディアンで連結する (PSK: 78、CERT: 79、GROUP: 80 [byte])。
     */
    memcpy(info + offset, label, label_len);
    offset += label_len;
    put_be32(info + offset, (uint32_t)POTR_PROTOCOL_VERSION);
    offset += 4U;
    put_be64(info + offset, (uint64_t)service_id);
    offset += 8U;
    put_be32(info + offset, sender_member_id);
    offset += 4U;
    put_be64(info + offset, (uint64_t)session_tv_sec);
    offset += 8U;
    put_be64(info + offset, (uint64_t)session_tv_nsec);
    offset += 8U;
    put_be32(info + offset, session_id);
    offset += 4U;
    info[offset++] = (uint8_t)dest_kind;
    put_be32(info + offset, effective_dest_member_id);
    offset += 4U;
    put_be128(info + offset, key_generation);
    offset += 16U;

    if (cplat_hkdf_sha256(key_out, POTR_CRYPTO_KEY_SIZE, secret, POTR_CRYPTO_KEY_SIZE, NULL, 0U, info, offset) !=
        CPLAT_OK)
    {
        cplat_secure_zero(key_out, POTR_CRYPTO_KEY_SIZE);
        return POTR_ERR_UNKNOWN;
    }

    return POTR_OK;
}

static int derive_from_spec(const potr_internal_seal_key_spec *spec, potr_internal_u128 key_generation,
                            uint8_t key_out[POTR_CRYPTO_KEY_SIZE])
{
    switch (spec->kind)
    {
    case POTR_INTERNAL_SEAL_KEY_PSK:
        return potr_internal_psk_derive_session_key(spec->secret, spec->service_id, spec->sender_member_id,
                                                    spec->session_tv_sec, spec->session_tv_nsec, spec->session_id,
                                                    spec->dest_kind, spec->dest_member_id, key_generation, key_out);
    case POTR_INTERNAL_SEAL_KEY_CERT:
        return potr_internal_cert_derive_session_key(spec->secret, spec->service_id, spec->sender_member_id,
                                                     spec->session_tv_sec, spec->session_tv_nsec, spec->session_id,
                                                     spec->dest_kind, spec->dest_member_id, key_generation, key_out);
    case POTR_INTERNAL_SEAL_KEY_GROUP:
        return potr_internal_group_derive_session_key(spec->secret, spec->service_id, spec->sender_member_id,
                                                      spec->session_tv_sec, spec->session_tv_nsec, spec->session_id,
                                                      spec->dest_kind, spec->dest_member_id, key_generation, key_out);
    case POTR_INTERNAL_SEAL_KEY_NONE:
    default:
        return POTR_ERR_INVALID_ARGUMENT;
    }
}

/*
 * 番号を確保し、送出時刻と自局の上限を載せて封緘する。
 * ctx を指定した場合は、その自局の上限をヘッダーへ載せる。NULL の場合は、packet の値をそのまま載せる。
 */
static int seal_internal(const potr_context *ctx, potr_internal_tx_session *session, const potr_packet *packet,
                         const uint8_t *direct_key, const potr_internal_seal_key_spec *key_spec, uint8_t *wire,
                         size_t *wire_size)
{
    potr_packet header;
    cplat_utc_time now;
    cplat_monotonic_time monotonic_now;
    cplat_timespan elapsed;
    potr_internal_u128 counter;
    uint8_t derived_key[POTR_CRYPTO_KEY_SIZE] = {0};
    const uint8_t *key = direct_key;
    int use_spec = (direct_key == NULL && key_spec != NULL && key_spec->kind != POTR_INTERNAL_SEAL_KEY_NONE);
    int encrypted = (direct_key != NULL || use_spec);
    uint8_t nonce[POTR_CRYPTO_NONCE_SIZE];
    unsigned int time_state = 0U;
    size_t payload_size;
    size_t output_len;
    int ret;

    if (session == NULL || packet == NULL || wire == NULL || wire_size == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    payload_size = cplat_ntoh16(packet->payload_size);
    output_len = payload_size;

    if (encrypted)
    {
        output_len += POTR_CRYPTO_TAG_SIZE;
    }

    if ((payload_size != 0U && packet->payload == NULL) || output_len > POTR_MAX_PAYLOAD ||
        *wire_size < POTR_PACKET_HEADER_SIZE + output_len)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /* 番号の確保はセッション単位で排他し、鍵導出と封緘は排他の外で行う。 */
    ret = reserve_next_counter(session, &counter);
    if (ret != POTR_OK)
    {
        return ret;
    }

    if (use_spec)
    {
        potr_internal_u128 generation = potr_internal_u128_key_generation(counter);

        ret = derive_from_spec(key_spec, generation, derived_key);
        if (ret != POTR_OK)
        {
            cplat_secure_zero(derived_key, sizeof(derived_key));
            return ret;
        }

        key = derived_key;
    }

    header = *packet;
    header.tx_counter_high = cplat_hton32((uint32_t)(counter.hi & UINT64_C(0xFFFFFFFF)));
    header.tx_counter = to_network_u64(counter.lo);
    header.tx_tv_sec = 0;
    header.tx_tv_nsec = 0;
    header.elapsed_sec = 0;
    header.elapsed_nsec = 0;

    if (cplat_utc_time_now(&now) == CPLAT_OK)
    {
        header.tx_tv_sec = (int64_t)to_network_u64((uint64_t)now.tv_sec);
        header.tx_tv_nsec = (int64_t)to_network_u64((uint64_t)now.tv_nsec);
        time_state |= POTR_TIME_STATE_TX_UTC_VALID;
    }

    if (cplat_monotonic_time_now(&monotonic_now) == CPLAT_OK && session->start_mono_valid &&
        cplat_monotonic_time_difference(&monotonic_now, &session->start_monotonic_time, &elapsed) == CPLAT_OK &&
        elapsed.tv_sec >= 0)
    {
        header.elapsed_sec = (int64_t)to_network_u64((uint64_t)elapsed.tv_sec);
        header.elapsed_nsec = (int64_t)to_network_u64((uint64_t)elapsed.tv_nsec);
        time_state |= POTR_TIME_STATE_ELAPSED_VALID;
    }

    header.key_number = 0U;

    if (key_spec != NULL)
    {
        header.key_number = key_spec->key_number;
    }

    header.time_state = (uint8_t)time_state;

    if (ctx != NULL)
    {
        /* 再送でも送出ごとに載せ直し、送信ウィンドウの控えには値を持たせない。 */
        header.max_receive_payload = cplat_hton16(potr_internal_payload_limit(ctx));
    }

    header.flags &= (uint16_t)~cplat_hton16(POTR_FLAG_ENCRYPTED);

    if (encrypted)
    {
        header.flags |= cplat_hton16(POTR_FLAG_ENCRYPTED);
    }

    header.payload_size = cplat_hton16((uint16_t)output_len);
    encode_header(&header, wire);

    if (encrypted)
    {
        memcpy(nonce, &header.session_id, NONCE_SESSION_ID_SIZE);
        memcpy(nonce + NONCE_TX_COUNTER_OFF, &header.tx_counter, NONCE_TX_COUNTER_SIZE);

        ret = cplat_crypto_encrypt(wire + POTR_PACKET_HEADER_SIZE, &output_len, packet->payload, payload_size, key,
                                   nonce, wire, POTR_PACKET_HEADER_SIZE);
        cplat_secure_zero(derived_key, sizeof(derived_key));

        if (ret != CPLAT_OK)
        {
            return POTR_ERR_UNKNOWN;
        }
    }
    else if (payload_size != 0U)
    {
        memcpy(wire + POTR_PACKET_HEADER_SIZE, packet->payload, payload_size);
    }

    *wire_size = POTR_PACKET_HEADER_SIZE + output_len;

    return POTR_OK;
}

static uint32_t get_be32(const uint8_t *src)
{
    return ((uint32_t)src[0] << 24U) | ((uint32_t)src[1] << 16U) | ((uint32_t)src[2] << 8U) | (uint32_t)src[3];
}

static uint64_t to_network_u64(uint64_t value)
{
    return ((uint64_t)cplat_hton32((uint32_t)value) << 32) | cplat_hton32((uint32_t)(value >> 32));
}

static uint64_t from_network_u64(uint64_t value)
{
    return to_network_u64(value);
}

static void put_be32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)(value >> 24U);
    dst[1] = (uint8_t)(value >> 16U);
    dst[2] = (uint8_t)(value >> 8U);
    dst[3] = (uint8_t)value;
}

static void put_be64(uint8_t *dst, uint64_t value)
{
    put_be32(dst, (uint32_t)(value >> 32U));
    put_be32(dst + 4U, (uint32_t)value);
}

static void put_be128(uint8_t *dst, potr_internal_u128 value)
{
    put_be64(dst, value.hi);
    put_be64(dst + 8U, value.lo);
}

/* 各ネットワーク順フィールドを仕様の位置へ個別に書き込み、ホスト構造体を wire へコピーしない。 */
static void encode_header(const potr_packet *header, uint8_t *wire)
{
    memcpy(wire + POTR_PKT_OFF_SERVICE_ID, &header->service_id, POTR_PKT_SIZE_SERVICE_ID);
    memcpy(wire + POTR_PKT_OFF_SESSION_UTC_SEC, &header->session_tv_sec, POTR_PKT_SIZE_SESSION_UTC_SEC);
    memcpy(wire + POTR_PKT_OFF_SESSION_ID, &header->session_id, POTR_PKT_SIZE_SESSION_ID);
    memcpy(wire + POTR_PKT_OFF_SEQ_NUM, &header->seq_num, POTR_PKT_SIZE_SEQ_NUM);
    memcpy(wire + POTR_PKT_OFF_ACK_NUM, &header->ack_num, POTR_PKT_SIZE_ACK_NUM);
    memcpy(wire + POTR_PKT_OFF_FLAGS, &header->flags, POTR_PKT_SIZE_FLAGS);
    memcpy(wire + POTR_PKT_OFF_PAYLOAD_SIZE, &header->payload_size, POTR_PKT_SIZE_PAYLOAD_SIZE);
    memcpy(wire + POTR_PKT_OFF_MAX_RECEIVE_PAYLOAD, &header->max_receive_payload, POTR_PKT_SIZE_MAX_RECEIVE_PAYLOAD);
    memcpy(wire + POTR_PKT_OFF_KEY_NUMBER, &header->key_number, POTR_PKT_SIZE_KEY_NUMBER);
    memcpy(wire + POTR_PKT_OFF_TIME_STATE, &header->time_state, POTR_PKT_SIZE_TIME_STATE);
    memcpy(wire + POTR_PKT_OFF_PROTOCOL_VERSION, &header->protocol_version, POTR_PKT_SIZE_PROTOCOL_VERSION);
    memcpy(wire + POTR_PKT_OFF_MEMBER_ID, &header->member_id, POTR_PKT_SIZE_MEMBER_ID);
    memcpy(wire + POTR_PKT_OFF_TX_COUNTER_HIGH, &header->tx_counter_high, POTR_PKT_SIZE_TX_COUNTER_HIGH);
    memcpy(wire + POTR_PKT_OFF_TX_COUNTER, &header->tx_counter, POTR_PKT_SIZE_TX_COUNTER);
    memcpy(wire + POTR_PKT_OFF_TX_UTC_SEC, &header->tx_tv_sec, POTR_PKT_SIZE_TX_UTC_SEC);
    memcpy(wire + POTR_PKT_OFF_TX_UTC_NSEC, &header->tx_tv_nsec, POTR_PKT_SIZE_TX_UTC_NSEC);
    memcpy(wire + POTR_PKT_OFF_ELAPSED_SEC, &header->elapsed_sec, POTR_PKT_SIZE_ELAPSED_SEC);
    memcpy(wire + POTR_PKT_OFF_ELAPSED_NSEC, &header->elapsed_nsec, POTR_PKT_SIZE_ELAPSED_NSEC);
    memcpy(wire + POTR_PKT_OFF_SESSION_UTC_NSEC, &header->session_tv_nsec, POTR_PKT_SIZE_SESSION_UTC_NSEC);
}
