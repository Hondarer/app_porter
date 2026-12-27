/**
 *******************************************************************************
 *  @file           group_key.c
 *  @brief          グループ鍵の生成、保存、切り替え、消去を実装します。
 *******************************************************************************
 */
#include <string.h>
#include <cplat/crypto/random.h>
#include <cplat/runtime/memory_lock.h>
#include <porter/porter_result.h>
#include <porter/security/group_key.h>

/**
 *  受信者が、替える前の鍵を残す時間 [s]。
 *  通信路での順序の入れ替わりで、切り替えの前に送られたパケットが、切り替えの後に届くことがあるため、すぐには消さない。
 */
#define PREVIOUS_KEY_RETENTION_SEC 1

/** KEY と KEY_ACK の平文の、鍵の番号の位置 [byte]。 */
#define KEY_PAYLOAD_OFF_NUMBER 0U

/** KEY と KEY_ACK の平文の、予約の位置 [byte]。 */
#define KEY_PAYLOAD_OFF_RESERVED 1U

/** KEY の平文の、鍵の位置 [byte]。 */
#define KEY_PAYLOAD_OFF_SECRET POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE

static void store_key(potr_internal_group_key *key, uint8_t number, const uint8_t secret[POTR_CRYPTO_KEY_SIZE]);
static int is_same_key(const potr_internal_group_key *key, uint8_t number, const uint8_t secret[POTR_CRYPTO_KEY_SIZE]);
static void advance_received_key(potr_internal_group_keys *keys, cplat_monotonic_time now);
static void resume_with_key(potr_internal_group_keys *keys, uint8_t number, const uint8_t secret[POTR_CRYPTO_KEY_SIZE]);
static int is_reached(cplat_monotonic_time now, cplat_monotonic_time deadline);

/* Doxygen コメントは、宣言に記載 */

uint8_t potr_internal_group_key_next_number(uint8_t number)
{
    if (number == UINT8_MAX)
    {
        /* 0 はグループ鍵ではないことを表すため、番号に使わない。 */
        return 1U;
    }

    return (uint8_t)(number + 1U);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_group_keys_generate(potr_internal_group_keys *keys)
{
    uint8_t secret[POTR_CRYPTO_KEY_SIZE];
    uint8_t number = potr_internal_group_key_next_number(keys->current.number);

    if (cplat_random_bytes(secret, sizeof(secret)) != CPLAT_OK)
    {
        return POTR_ERR_IO;
    }

    if (keys->current.number == POTR_INTERNAL_GROUP_KEY_NUMBER_NONE)
    {
        store_key(&keys->current, number, secret);
    }
    else
    {
        store_key(&keys->next, number, secret);
    }

    cplat_secure_zero(secret, sizeof(secret));

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_keys_switch(potr_internal_group_keys *keys)
{
    if (keys->next.number == POTR_INTERNAL_GROUP_KEY_NUMBER_NONE)
    {
        return;
    }

    keys->current = keys->next;
    cplat_secure_zero(&keys->next, sizeof(keys->next));
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_group_key_accept potr_internal_group_keys_accept(potr_internal_group_keys *keys, uint8_t number,
                                                               const uint8_t secret[POTR_CRYPTO_KEY_SIZE],
                                                               cplat_monotonic_time now)
{
    potr_internal_group_key_accept result = POTR_INTERNAL_GROUP_KEY_ACCEPT_STORED;

    potr_internal_group_keys_expire(keys, now);

    if (keys->suspended != 0 || keys->current.number == POTR_INTERNAL_GROUP_KEY_NUMBER_NONE)
    {
        resume_with_key(keys, number, secret);
    }
    else if (keys->next.number == POTR_INTERNAL_GROUP_KEY_NUMBER_NONE &&
             number == potr_internal_group_key_next_number(keys->current.number))
    {
        store_key(&keys->next, number, secret);
    }
    else if (keys->next.number != POTR_INTERNAL_GROUP_KEY_NUMBER_NONE &&
             number == potr_internal_group_key_next_number(keys->next.number))
    {
        /* 送信者は、鍵を替えた後にだけ、さらに次の鍵を配る。 */
        advance_received_key(keys, now);
        store_key(&keys->next, number, secret);
    }
    else if (potr_internal_group_keys_find(keys, number, now) != NULL)
    {
        result = POTR_INTERNAL_GROUP_KEY_ACCEPT_KNOWN;
    }
    else
    {
        /* 遅れて届いた古い KEY を次の鍵として保存すると、その後に届く正しい次の鍵を保存できなくなる。 */
        result = POTR_INTERNAL_GROUP_KEY_ACCEPT_STALE;
    }

    if (result == POTR_INTERNAL_GROUP_KEY_ACCEPT_STORED)
    {
        keys->authenticated_at = now;
        keys->unknown_key_received = 0;
    }

    return result;
}

/* Doxygen コメントは、宣言に記載 */

potr_internal_group_key *potr_internal_group_keys_find(potr_internal_group_keys *keys, uint8_t number,
                                                       cplat_monotonic_time now)
{
    if (number == POTR_INTERNAL_GROUP_KEY_NUMBER_NONE || keys->suspended != 0)
    {
        return NULL;
    }

    if (keys->current.number == number)
    {
        return &keys->current;
    }

    if (keys->next.number == number)
    {
        return &keys->next;
    }

    if (keys->previous.number == number && !is_reached(now, keys->previous_expires_at))
    {
        return &keys->previous;
    }

    return NULL;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_keys_note_authenticated(potr_internal_group_keys *keys, uint8_t number,
                                                 cplat_monotonic_time now)
{
    keys->authenticated_at = now;
    keys->unknown_key_received = 0;

    if (number != POTR_INTERNAL_GROUP_KEY_NUMBER_NONE && keys->suspended == 0 && keys->next.number == number)
    {
        advance_received_key(keys, now);
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_keys_expire(potr_internal_group_keys *keys, cplat_monotonic_time now)
{
    if (keys->previous.number != POTR_INTERNAL_GROUP_KEY_NUMBER_NONE && is_reached(now, keys->previous_expires_at))
    {
        cplat_secure_zero(&keys->previous, sizeof(keys->previous));
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_keys_suspend(potr_internal_group_keys *keys)
{
    keys->suspended = 1;
    keys->unknown_key_received = 0;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_group_keys_is_available(const potr_internal_group_keys *keys)
{
    return keys->suspended == 0 && keys->current.number != POTR_INTERNAL_GROUP_KEY_NUMBER_NONE;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_keys_clear(potr_internal_group_keys *keys)
{
    cplat_secure_zero(keys, sizeof(*keys));
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_group_key_encode(const potr_internal_group_key *key, uint8_t payload[POTR_INTERNAL_KEY_PAYLOAD_SIZE])
{
    memset(payload, 0, POTR_INTERNAL_KEY_PAYLOAD_SIZE);
    payload[KEY_PAYLOAD_OFF_NUMBER] = key->number;
    memcpy(payload + KEY_PAYLOAD_OFF_SECRET, key->secret, POTR_CRYPTO_KEY_SIZE);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_group_key_decode_number(const uint8_t payload[POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE],
                                          uint8_t *number_out)
{
    size_t i;

    if (payload[KEY_PAYLOAD_OFF_NUMBER] == POTR_INTERNAL_GROUP_KEY_NUMBER_NONE)
    {
        return POTR_ERR_PROTOCOL;
    }

    for (i = KEY_PAYLOAD_OFF_RESERVED; i < POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE; i++)
    {
        if (payload[i] != 0U)
        {
            return POTR_ERR_PROTOCOL;
        }
    }

    *number_out = payload[KEY_PAYLOAD_OFF_NUMBER];

    return POTR_OK;
}

/* 鍵を保存し、認証の失敗の計数を 0 から始める。 */
static void store_key(potr_internal_group_key *key, uint8_t number, const uint8_t secret[POTR_CRYPTO_KEY_SIZE])
{
    memset(key, 0, sizeof(*key));
    key->number = number;
    memcpy(key->secret, secret, POTR_CRYPTO_KEY_SIZE);
    potr_internal_auth_failure_init(&key->auth_failures, POTR_AUTH_FAIL_LIMIT_BASE);
}

static int is_same_key(const potr_internal_group_key *key, uint8_t number, const uint8_t secret[POTR_CRYPTO_KEY_SIZE])
{
    return key->number == number && memcmp(key->secret, secret, POTR_CRYPTO_KEY_SIZE) == 0;
}

/* 次の鍵をいまの鍵にし、いまの鍵を期限付きで残す。 */
static void advance_received_key(potr_internal_group_keys *keys, cplat_monotonic_time now)
{
    cplat_timespan retention = {PREVIOUS_KEY_RETENTION_SEC, 0};

    keys->previous = keys->current;
    keys->current = keys->next;
    cplat_secure_zero(&keys->next, sizeof(keys->next));

    if (cplat_monotonic_time_add_timespan(&now, &retention, &keys->previous_expires_at) != CPLAT_OK)
    {
        /* 期限を表せない場合は、前の鍵を残し続けないよう、すぐに消す。 */
        cplat_secure_zero(&keys->previous, sizeof(keys->previous));
    }
}

/*
 * 鍵を確立した後に最初に受け取った鍵を、いまの鍵にする。
 * 確立のやり直しでは、認証の失敗の数を数え直させないよう、持っていた鍵と同じであれば数を引き継ぐ。
 */
static void resume_with_key(potr_internal_group_keys *keys, uint8_t number, const uint8_t secret[POTR_CRYPTO_KEY_SIZE])
{
    potr_internal_group_key resumed;

    if (is_same_key(&keys->current, number, secret))
    {
        resumed = keys->current;
    }
    else if (is_same_key(&keys->next, number, secret))
    {
        resumed = keys->next;
    }
    else
    {
        store_key(&resumed, number, secret);
    }

    potr_internal_group_keys_clear(keys);
    keys->current = resumed;
    cplat_secure_zero(&resumed, sizeof(resumed));
}

static int is_reached(cplat_monotonic_time now, cplat_monotonic_time deadline)
{
    int order = -1;

    return cplat_monotonic_time_compare(&now, &deadline, &order) == CPLAT_OK && order >= 0;
}
