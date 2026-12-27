/**
 *******************************************************************************
 *  @file           group_key.h
 *  @brief          一対多の証明書方式で使うグループ鍵と、鍵の番号を管理します。
 *
 *  送信者は、いまの鍵で送りながら次の鍵を配り、受信者は、次の鍵で保護したパケットの認証に合格した時点で鍵を替えます。\n
 *  この処理は排他を行いません。呼び出し側が、サービスの certificate_mutex で保護します。
 *******************************************************************************
 */
#ifndef POTR_SECURITY_GROUP_KEY_H
#define POTR_SECURITY_GROUP_KEY_H

#include <stdint.h>
#include <cplat/clock/monotonic_time.h>
#include <porter/porter_const.h>
#include <porter/protocol/packet_seal.h>

/** グループ鍵ではないことを表す、鍵の番号です。 */
#define POTR_INTERNAL_GROUP_KEY_NUMBER_NONE 0U

/** KEY の平文の長さ [byte] です。鍵の番号 (1)、予約 (3)、鍵 (32) の順に並びます。 */
#define POTR_INTERNAL_KEY_PAYLOAD_SIZE (POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE + POTR_CRYPTO_KEY_SIZE)

/** KEY_ACK の平文の長さ [byte] です。鍵の番号 (1)、予約 (3) の順に並びます。 */
#define POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE 4U

/** 番号を付けた 1 つのグループ鍵です。番号が 0 の場合は、鍵を持ちません。 */
typedef struct potr_internal_group_key
{
    uint8_t secret[POTR_CRYPTO_KEY_SIZE];           /**< 鍵。 */
    potr_internal_auth_failure_state auth_failures; /**< この鍵に対する認証の失敗の計数。受信者だけが使います。 */
    uint8_t number;                                 /**< 鍵の番号 (1〜255)。0 は鍵なし。 */
    uint8_t _pad[7];                                /**< 8 [byte] 境界のパディング。 */
} potr_internal_group_key;

/** グループ鍵の束です。0 で初期化すると、鍵を 1 つも持たない状態になります。 */
typedef struct potr_internal_group_keys
{
    potr_internal_group_key current;  /**< いまの鍵。送信者は、この鍵で保護します。 */
    potr_internal_group_key next;     /**< 次の鍵。送信者が配布中、または受信者が切り替えを待つ間だけ持ちます。 */
    potr_internal_group_key previous; /**< 替える前の鍵。受信者だけが持ちます。 */
    cplat_monotonic_time previous_expires_at; /**< previous を使える期限。 */
    cplat_monotonic_time
        authenticated_at; /**< 受信者が、鍵の受け取り、または認証と再送攻撃の検査に合格したパケットの受信をした最後の時刻。 */
    int suspended;        /**< 受信者が鍵の確立をやり直しているため、KEY を受け取り直すまで鍵を使えないか。 */
    int unknown_key_received; /**< 受信者が、authenticated_at の後に、持っていない番号のパケットを受け取ったか。 */
    int has_unreported_stop;  /**< 受信者が、認証の失敗が続いて受信を止めた後、切断の処理をまだ行っていないか。 */
    int _pad;                 /**< 8 [byte] 境界のパディング。 */
} potr_internal_group_keys;

/** 受信者が受け取った KEY の扱いです。 */
typedef enum potr_internal_group_key_accept
{
    POTR_INTERNAL_GROUP_KEY_ACCEPT_STORED = 1, /**< 新しい鍵を保存した。 */
    POTR_INTERNAL_GROUP_KEY_ACCEPT_KNOWN = 2,  /**< 保存済みの鍵だった。 */
    POTR_INTERNAL_GROUP_KEY_ACCEPT_STALE = 3   /**< 次の鍵ではない番号のため、保存しなかった。 */
} potr_internal_group_key_accept;

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     *  @brief          次の鍵の番号を返します。
     *  @param[in]      number 鍵の番号。0 (鍵なし) の次は 1 です。
     *  @return         1〜255 の番号。255 の次は 1 です。失敗モードのない純関数のため、共通結果コードの適用対象外。
     */
    uint8_t potr_internal_group_key_next_number(uint8_t number);

    /**
     *  @brief          送信者の新しい鍵を乱数で作ります。
     *  @param[in,out]  keys グループ鍵の束。NULL は不可です。
     *  @return         成功時は POTR_OK、乱数の取得の失敗は POTR_ERR_IO。
     *  @note           鍵を 1 つも持たない場合は、いまの鍵 (番号 1) を作ります。
     *                  鍵を持つ場合は、次の鍵を作ります。いまの鍵は変えません。
     */
    int potr_internal_group_keys_generate(potr_internal_group_keys *keys);

    /**
     *  @brief          送信者の鍵を次の鍵に替え、前の鍵を消去します。
     *  @param[in,out]  keys グループ鍵の束。NULL は不可です。次の鍵を持たない場合は何もしません。
     */
    void potr_internal_group_keys_switch(potr_internal_group_keys *keys);

    /**
     *  @brief          受信者が受け取った鍵を保存します。
     *  @param[in,out]  keys   グループ鍵の束。NULL は不可です。
     *  @param[in]      number 鍵の番号 (1〜255)。
     *  @param[in]      secret 鍵。NULL は不可です。
     *  @param[in]      now    現在の単調時刻。
     *  @return         鍵の扱い。STORED と KNOWN では、受け取ったことを送信者へ返します。
     *                  失敗モードがないため、共通結果コードの適用対象外。
     *  @note           次の鍵を持つ間に、さらに次の番号を受け取った場合は、送信者がすでに鍵を替えているため、先に鍵を替えます。
     *                  鍵の確立をやり直した後に、やり直しの前と同じ鍵を受け取った場合は、認証の失敗の数を引き継ぎます。
     */
    potr_internal_group_key_accept potr_internal_group_keys_accept(potr_internal_group_keys *keys, uint8_t number,
                                                                   const uint8_t secret[POTR_CRYPTO_KEY_SIZE],
                                                                   cplat_monotonic_time now);

    /**
     *  @brief          受信者が持つ鍵を、番号で探します。
     *  @param[in,out]  keys   グループ鍵の束。NULL は不可です。
     *  @param[in]      number 受信したパケットの鍵の番号。
     *  @param[in]      now    現在の単調時刻。
     *  @return         束が所有する鍵。持っていない番号と、期限を過ぎた前の鍵は NULL。
     */
    potr_internal_group_key *potr_internal_group_keys_find(potr_internal_group_keys *keys, uint8_t number,
                                                           cplat_monotonic_time now);

    /**
     *  @brief          受信者が、認証に合格したパケットの鍵の番号を記録し、次の鍵であれば鍵を替えます。
     *  @param[in,out]  keys   グループ鍵の束。NULL は不可です。
     *  @param[in]      number 認証に合格したパケットの鍵の番号。
     *  @param[in]      now    現在の単調時刻。
     */
    void potr_internal_group_keys_note_authenticated(potr_internal_group_keys *keys, uint8_t number,
                                                     cplat_monotonic_time now);

    /**
     *  @brief          受信者が持つ、期限を過ぎた前の鍵を消去します。
     *  @param[in,out]  keys グループ鍵の束。NULL は不可です。
     *  @param[in]      now  現在の単調時刻。
     */
    void potr_internal_group_keys_expire(potr_internal_group_keys *keys, cplat_monotonic_time now);

    /**
     *  @brief          受信者が鍵の確立をやり直す間、KEY を受け取り直すまで鍵を使えなくします。
     *  @param[in,out]  keys グループ鍵の束。NULL は不可です。
     *  @note           同じ鍵を受け取り直したときに認証の失敗の数を引き継ぐため、鍵は消去しません。
     */
    void potr_internal_group_keys_suspend(potr_internal_group_keys *keys);

    /**
     *  @brief          いまの鍵を使えるかを返します。
     *  @param[in]      keys グループ鍵の束。NULL は不可です。
     *  @return         使える場合は 1、鍵がない場合と、鍵の確立をやり直している場合は 0。真偽を返す述語のため、共通結果コードの適用対象外。
     */
    int potr_internal_group_keys_is_available(const potr_internal_group_keys *keys);

    /**
     *  @brief          すべての鍵を消去します。
     *  @param[in,out]  keys グループ鍵の束。NULL は不可です。
     */
    void potr_internal_group_keys_clear(potr_internal_group_keys *keys);

    /**
     *  @brief          KEY の平文を組み立てます。
     *  @param[in]      key     配る鍵。NULL は不可です。
     *  @param[out]     payload 格納先。NULL は不可です。呼び出し側が使用後に消去します。
     */
    void potr_internal_group_key_encode(const potr_internal_group_key *key,
                                        uint8_t payload[POTR_INTERNAL_KEY_PAYLOAD_SIZE]);

    /**
     *  @brief          KEY または KEY_ACK の平文の先頭を検査し、鍵の番号を取り出します。
     *  @param[in]      payload    平文。先頭の POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE [byte] だけを参照します。NULL は不可です。
     *  @param[out]     number_out 鍵の番号の格納先。NULL は不可です。失敗時は変更しません。
     *  @return         成功時は POTR_OK、番号が 0 の場合と、予約が 0 でない場合は POTR_ERR_PROTOCOL。
     */
    int potr_internal_group_key_decode_number(const uint8_t payload[POTR_INTERNAL_KEY_ACK_PAYLOAD_SIZE],
                                              uint8_t *number_out);

#ifdef __cplusplus
}
#endif
#endif /* POTR_SECURITY_GROUP_KEY_H */
