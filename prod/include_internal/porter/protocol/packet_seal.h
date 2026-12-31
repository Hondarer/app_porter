/**
 *******************************************************************************
 *  @file           packet_seal.h
 *  @brief          送出の封緘、受信の開封、鍵の世代、リプレイ窓、認証失敗の計数を定義します。
 *
 *******************************************************************************
 */
#ifndef POTR_PROTOCOL_PACKET_SEAL_H
#define POTR_PROTOCOL_PACKET_SEAL_H

#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/sync/atomic.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>
#include <porter/porter_type.h>
#include <porter/protocol/packet.h>

/** リプレイ保護ウィンドウの受信記録で、1 要素 (uint64_t) が持つビット数。 */
#define POTR_REPLAY_WINDOW_WORD_BITS 64U

/** リプレイ保護ウィンドウが受信記録を保持する通番の範囲 (直近の通番の数)。 */
#define POTR_REPLAY_WINDOW_BITS 4096U

/** リプレイ保護ウィンドウの受信記録の配列の要素数。 */
#define POTR_REPLAY_WINDOW_WORDS (POTR_REPLAY_WINDOW_BITS / POTR_REPLAY_WINDOW_WORD_BITS)

static_assert(POTR_REPLAY_WINDOW_WORD_BITS == sizeof(uint64_t) * CHAR_BIT,
              "porter: replay window word must be 64 bits");
static_assert(POTR_REPLAY_WINDOW_BITS % POTR_REPLAY_WINDOW_WORD_BITS == 0U,
              "porter: replay window bits must be a multiple of the word bits");
static_assert(POTR_REPLAY_WINDOW_WORDS * sizeof(uint64_t) == 512U,
              "porter: replay window bitmap must be 512 bytes");

/** PSK セッション鍵導出の宛先種別です。 */
typedef enum potr_internal_psk_dest_kind
{
    POTR_INTERNAL_PSK_DEST_UNICAST = 1, /**< 個別の系列 (宛先メンバー ID を指定)。 */
    POTR_INTERNAL_PSK_DEST_SHARED = 2   /**< 共通宛先の系列 (マルチキャスト/ブロードキャストの送信)。 */
} potr_internal_psk_dest_kind;

/** 世代鍵を導出する元の秘密の種別です。 */
typedef enum potr_internal_seal_key_kind
{
    POTR_INTERNAL_SEAL_KEY_NONE = 0, /**< 平文 (鍵なし)。 */
    POTR_INTERNAL_SEAL_KEY_PSK = 1,  /**< 事前共有鍵 (info 78 [byte])。 */
    POTR_INTERNAL_SEAL_KEY_CERT = 2, /**< 証明書方式の相手ごとの秘密 (info 79 [byte])。 */
    POTR_INTERNAL_SEAL_KEY_GROUP = 3 /**< 証明書方式のグループ鍵 (info 80 [byte])。 */
} potr_internal_seal_key_kind;

/** 認証失敗の記録結果です。 */
typedef enum potr_internal_auth_fail_action
{
    POTR_INTERNAL_AUTH_FAIL_NONE = 0,           /**< しきい値未満、または未初期化のため操作なし。 */
    POTR_INTERNAL_AUTH_FAIL_WARN = 1,           /**< 警告を 1 件記録しました。 */
    POTR_INTERNAL_AUTH_FAIL_STOPPED = 2,        /**< 基準に初めて達し、エラーを記録して停止状態にしました。 */
    POTR_INTERNAL_AUTH_FAIL_ALREADY_STOPPED = 3 /**< すでに停止状態です。 */
} potr_internal_auth_fail_action;

/** 128 ビット符号なし整数 (Linux/GCC と Windows/MSVC で同一の表現)。 */
typedef struct potr_internal_u128
{
    uint64_t hi; /**< 上位 64 ビット。 */
    uint64_t lo; /**< 下位 64 ビット。 */
} potr_internal_u128;

/** 封緘時に送出番号を確保した後で世代鍵を導出するための元の秘密と文脈です。 */
typedef struct potr_internal_seal_key_spec
{
    potr_internal_seal_key_kind kind;      /**< 元の秘密の種別。 */
    potr_internal_psk_dest_kind dest_kind; /**< PSK の宛先種別。 */
    uint8_t secret[POTR_CRYPTO_KEY_SIZE];  /**< 元の秘密 (PSK / 方向別秘密 / グループ鍵)。 */
    int64_t service_id;                    /**< サービス ID (ホスト バイト オーダー)。 */
    uint32_t sender_member_id;             /**< 送信者メンバー ID (ホスト バイト オーダー)。 */
    uint32_t dest_member_id;               /**< 宛先メンバー ID (ホスト バイト オーダー)。 */
    int64_t session_tv_sec;                /**< 送信者セッション開始 UTC 秒 (ホスト バイト オーダー)。 */
    int64_t session_tv_nsec;               /**< 送信者セッション開始 UTC ナノ秒 (ホスト バイト オーダー)。 */
    uint32_t session_id;                   /**< 送信者セッション識別子 (ホスト バイト オーダー)。 */
    uint8_t key_number;                    /**< ヘッダーに載せるグループ鍵の番号。グループ鍵でない場合は 0。 */
    uint8_t _pad[3];                       /**< 8 [byte] 境界のパディング。 */
} potr_internal_seal_key_spec;

/** 送信側セッションの 128 ビット送出番号と単調増加時計の起点です。 */
typedef struct potr_internal_tx_session
{
    cplat_atomic_i32 counter_lock;             /**< 送出番号確保の排他ロック (0 初期化で解放状態)。 */
    int start_mono_valid;                      /**< 時計の起点を取得できたか。 */
    uint64_t next_counter_hi;                  /**< 次の送出番号の上位 64 ビット。 */
    uint64_t next_counter_lo;                  /**< 次の送出番号の下位 64 ビット (hi==UINT64_MAX && lo==UINT64_MAX は送出禁止)。 */
    cplat_monotonic_time start_monotonic_time; /**< セッション開始時の単調時刻。 */
    cplat_atomic_i32 exhausted;                /**< 枯渇検出後の N:1 ピア切断要求。 */
    int _pad_exhausted;                        /**< 8 [byte] 境界のパディング。 */
} potr_internal_tx_session;

/** 元の秘密ごとの認証タグ照合失敗の計数状態です。 */
typedef struct potr_internal_auth_failure_state
{
    cplat_atomic_i32 lock;    /**< 状態更新を保護するロック (0 初期化で解放状態)。 */
    cplat_atomic_i32 stopped; /**< 基準に達して受信を停止したか (1: 停止)。 */
    uint64_t count;           /**< 認証タグの照合に失敗した回数。 */
    uint64_t threshold;       /**< 受信を停止する基準 (0 は未初期化または無効)。 */
    uint64_t next_warn;       /**< 次に警告を出す回数 (0 は警告なし)。 */
} potr_internal_auth_failure_state;

/** 送信元セッションに属する直近 POTR_REPLAY_WINDOW_BITS 通番の認証済み受信記録です。 */
typedef struct potr_internal_replay_window
{
    uint64_t bitmap[POTR_REPLAY_WINDOW_WORDS]; /**< 最大通番からの距離をビット位置とする受信記録。 */
    potr_internal_u128 highest;                /**< 受信済み最大の完全な 128 ビット送出番号。 */
    int64_t session_tv_sec;                    /**< 送信元セッション開始 UTC 秒。 */
    int64_t session_tv_nsec;                   /**< 送信元セッション開始 UTC ナノ秒。 */
    uint32_t session_id;                       /**< 送信元セッション識別子。 */
    int known;                                 /**< 受信記録が有効か。 */
} potr_internal_replay_window;

/**
 *  受け入れたパケットの最大の送出番号の、送信元セッションごとの記録です。
 *
 *  NACK に載せ、送信側が、失われた再送を見分けるために使います。\n
 *  リプレイ窓の最大番号は、暗号化しない通信では更新せず、窓の検査の後で破棄したパケットの番号も含むため、代わりに使えません。
 */
typedef struct potr_internal_accepted_counter
{
    potr_internal_u128 highest; /**< 受け入れた最大の完全な送出番号。 */
    int64_t session_tv_sec;     /**< 送信元セッション開始 UTC 秒。 */
    int64_t session_tv_nsec;    /**< 送信元セッション開始 UTC ナノ秒。 */
    uint32_t session_id;        /**< 送信元セッション識別子。 */
    int known;                  /**< 記録が有効か (1: 有効)。 */
} potr_internal_accepted_counter;

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief 2 つの 128 ビット値を比較します (a<b: -1、a==b: 0、a>b: 1)。 */
    int potr_internal_u128_compare(potr_internal_u128 a, potr_internal_u128 b);

    /** @brief 128 ビット値の加算を返します (mod 2^128)。 */
    potr_internal_u128 potr_internal_u128_add(potr_internal_u128 a, potr_internal_u128 b);

    /** @brief 128 ビット値の減算を返します (mod 2^128)。 */
    potr_internal_u128 potr_internal_u128_sub(potr_internal_u128 a, potr_internal_u128 b);

    /** @brief 完全な送出番号から鍵の世代 (counter >> 23) を返します。 */
    potr_internal_u128 potr_internal_u128_key_generation(potr_internal_u128 counter);

    /**
     *  @brief          期待する完全な番号とヘッダーの 96 ビット番号から、RFC 9000 付録 A.3 の手順で完全な番号を復元します。
     *  @param[in]      expected 期待する完全な番号 (初回は 0、既知セッションは最大 + 1)。
     *  @param[in]      hdr_high ヘッダーの tx_counter_high (ホスト バイト オーダー)。
     *  @param[in]      hdr_low  ヘッダーの tx_counter (ホスト バイト オーダー)。
     *  @return         期待値に最も近い 128 ビット送出番号。
     */
    potr_internal_u128 potr_internal_u128_reconstruct(potr_internal_u128 expected, uint32_t hdr_high, uint64_t hdr_low);

    /**
     *  @brief          自セッションの送出状態を初期化します。
     *  @param[out]     session 初期化先。NULL の場合は無処理で戻ります。
     *  @note           自セッション生成時に、送出スレッドの起動前に呼び出します。
     *                  時計の取得失敗は起点無効として記録します。所有権は移動しません。
     */
    void potr_internal_tx_session_init(potr_internal_tx_session *session);

    /**
     *  @brief          自セッションが使った送出番号の下位 96 ビットから、完全な番号を求めます。
     *  @param[in,out]  session       自セッションの送出状態。NULL は許可しません。
     *  @param[in]      counter_field 送出番号の下位 96 ビット (ネットワーク バイト オーダー)。NULL は許可しません。
     *                                ヘッダーの tx_counter_high からの 12 [byte] と、NACK のペイロードが、この並びです。
     *  @param[out]     counter_out   完全な送出番号の格納先。NULL は許可しません。失敗時は変更しません。
     *  @return         成功時は POTR_OK、まだ使っていない番号を示す場合は POTR_ERR_PROTOCOL を返します。
     *  @par            スレッド セーフ
     *  session->counter_lock で排他するため、ほかのスレッドの封緘と並行して呼び出せます。
     */
    int potr_internal_tx_session_resolve_counter(potr_internal_tx_session *session,
                                                 const uint8_t counter_field[POTR_NACK_COUNTER_SIZE],
                                                 potr_internal_u128 *counter_out);

    /**
     *  @brief          開封済みの NACK のペイロードを検査し、要求した側が受け入れた最大の送出番号を求めます。
     *  @param[in,out]  session     NACK の要求先である自セッションの送出状態。NULL は許可しません。
     *  @param[in]      nack        開封済みの NACK (payload_size はホスト バイト オーダー)。NULL は許可しません。
     *  @param[out]     counter_out 完全な送出番号の格納先。NULL は許可しません。失敗時は変更しません。
     *  @return         成功時は POTR_OK、ペイロードの形式が正しくない場合 (nack_is_well_formed()) と、
     *                  まだ使っていない番号を示す場合は POTR_ERR_PROTOCOL を返します。
     *  @par            スレッド セーフ
     *  potr_internal_tx_session_resolve_counter() と同じです。
     */
    int potr_internal_tx_session_resolve_nack(potr_internal_tx_session *session, const potr_packet *nack,
                                              potr_internal_u128 *counter_out);

    /**
     *  @brief          受け入れたパケットの送出番号を、記録より大きければ記録します。
     *  @param[in,out]  record 送信元のセッションの記録。NULL の場合は無処理で戻ります。
     *  @param[in]      packet 受け入れたパケット (ホスト バイト オーダー)。NULL の場合は無処理で戻ります。
     *  @note           記録と違うセッションのパケットでは、そのセッションの記録として始め直します。
     *                  破棄したパケットと、追跡中でないセッションのパケットでは呼び出さないでください。
     *                  記録の排他は呼び出し元が行います。
     */
    void potr_internal_accepted_counter_note(potr_internal_accepted_counter *record, const potr_packet *packet);

    /**
     *  @brief          通信種別・役割・送受信の向きから PSK 鍵導出の宛先種別を決定します。
     *  @param[in]      type    通信種別。
     *  @param[in]      role    自局の役割。
     *  @param[in]      sending 送信時は非 0、受信時は 0。
     *  @return         共通宛先の系列なら POTR_INTERNAL_PSK_DEST_SHARED、それ以外は POTR_INTERNAL_PSK_DEST_UNICAST。
     */
    potr_internal_psk_dest_kind potr_internal_psk_packet_dest(potr_type type, potr_role role, int sending);

    /**
     *  @brief          事前共有鍵 (PSK) から HKDF-SHA-256 で世代鍵を導出します (info 78 [byte])。
     *  @param[in]      psk              事前共有鍵 (POTR_CRYPTO_KEY_SIZE [byte])。NULL は不可。
     *  @param[in]      service_id       サービス ID (ホスト バイト オーダー)。
     *  @param[in]      sender_member_id 送信者メンバー ID (ホスト バイト オーダー、非 GROUP 種別は 0)。
     *  @param[in]      session_tv_sec   送信者セッション開始 UTC 秒 (ホスト バイト オーダー)。
     *  @param[in]      session_tv_nsec  送信者セッション開始 UTC ナノ秒 (ホスト バイト オーダー)。
     *  @param[in]      session_id       送信者セッション識別子 (ホスト バイト オーダー)。
     *  @param[in]      dest_kind        宛先種別 (個別または共通宛先)。
     *  @param[in]      dest_member_id   宛先メンバー ID (共通宛先および非 GROUP 種別は 0)。
     *  @param[in]      key_generation   鍵の世代 (完全な番号 >> 23)。
     *  @param[out]     key_out          導出鍵の出力先 (POTR_CRYPTO_KEY_SIZE [byte])。NULL は不可。
     *  @return         成功時は POTR_OK、引数不正時は POTR_ERR_INVALID_ARGUMENT、導出失敗時は POTR_ERR_UNKNOWN。
     */
    int potr_internal_psk_derive_session_key(const uint8_t psk[POTR_CRYPTO_KEY_SIZE], int64_t service_id,
                                             uint32_t sender_member_id, int64_t session_tv_sec,
                                             int64_t session_tv_nsec, uint32_t session_id,
                                             potr_internal_psk_dest_kind dest_kind, uint32_t dest_member_id,
                                             potr_internal_u128 key_generation,
                                             uint8_t key_out[POTR_CRYPTO_KEY_SIZE]);

    /**
     *  @brief          証明書方式の相手ごとの秘密から HKDF-SHA-256 で世代鍵を導出します (info 79 [byte])。
     *  @param[in]      secret           エクス ポーターで取り出した向きごとの秘密 (POTR_CRYPTO_KEY_SIZE [byte])。
     *  @param[in]      service_id       サービス ID (ホスト バイト オーダー)。
     *  @param[in]      sender_member_id 送信者メンバー ID (ホスト バイト オーダー、非 GROUP 種別は 0)。
     *  @param[in]      session_tv_sec   送信者セッション開始 UTC 秒 (ホスト バイト オーダー)。
     *  @param[in]      session_tv_nsec  送信者セッション開始 UTC ナノ秒 (ホスト バイト オーダー)。
     *  @param[in]      session_id       送信者セッション識別子 (ホスト バイト オーダー)。
     *  @param[in]      dest_kind        宛先種別 (個別または共通宛先)。
     *  @param[in]      dest_member_id   宛先メンバー ID (共通宛先および非 GROUP 種別は 0)。
     *  @param[in]      key_generation   鍵の世代 (完全な番号 >> 23)。
     *  @param[out]     key_out          導出鍵の出力先 (POTR_CRYPTO_KEY_SIZE [byte])。NULL は不可。
     *  @return         成功時は POTR_OK、引数不正時は POTR_ERR_INVALID_ARGUMENT、導出失敗時は POTR_ERR_UNKNOWN。
     */
    int potr_internal_cert_derive_session_key(const uint8_t secret[POTR_CRYPTO_KEY_SIZE], int64_t service_id,
                                              uint32_t sender_member_id, int64_t session_tv_sec,
                                              int64_t session_tv_nsec, uint32_t session_id,
                                              potr_internal_psk_dest_kind dest_kind, uint32_t dest_member_id,
                                              potr_internal_u128 key_generation,
                                              uint8_t key_out[POTR_CRYPTO_KEY_SIZE]);

    /**
     *  @brief          一対多のグループ鍵から HKDF-SHA-256 で世代鍵を導出します (info 80 [byte])。
     *  @param[in]      group_key        グループ鍵 (POTR_CRYPTO_KEY_SIZE [byte])。
     *  @param[in]      service_id       サービス ID (ホスト バイト オーダー)。
     *  @param[in]      sender_member_id 送信者メンバー ID (ホスト バイト オーダー、非 GROUP 種別は 0)。
     *  @param[in]      session_tv_sec   送信者セッション開始 UTC 秒 (ホスト バイト オーダー)。
     *  @param[in]      session_tv_nsec  送信者セッション開始 UTC ナノ秒 (ホスト バイト オーダー)。
     *  @param[in]      session_id       送信者セッション識別子 (ホスト バイト オーダー)。
     *  @param[in]      dest_kind        宛先種別 (個別または共通宛先)。
     *  @param[in]      dest_member_id   宛先メンバー ID (共通宛先および非 GROUP 種別は 0)。
     *  @param[in]      key_generation   鍵の世代 (完全な番号 >> 23)。
     *  @param[out]     key_out          導出鍵の出力先 (POTR_CRYPTO_KEY_SIZE [byte])。NULL は不可。
     *  @return         成功時は POTR_OK、引数不正時は POTR_ERR_INVALID_ARGUMENT、導出失敗時は POTR_ERR_UNKNOWN。
     */
    int potr_internal_group_derive_session_key(const uint8_t group_key[POTR_CRYPTO_KEY_SIZE], int64_t service_id,
                                               uint32_t sender_member_id, int64_t session_tv_sec,
                                               int64_t session_tv_nsec, uint32_t session_id,
                                               potr_internal_psk_dest_kind dest_kind, uint32_t dest_member_id,
                                               potr_internal_u128 key_generation,
                                               uint8_t key_out[POTR_CRYPTO_KEY_SIZE]);

    /**
     *  @brief          先に送出番号を確保してから、その番号の世代の鍵を導出して封緘します。
     *  @param[in,out]  session   自セッションの送出状態。NULL は許可しません。
     *  @param[in]      packet    NBO のヘッダーと平文ペイロード。NULL は許可しません。
     *  @param[in]      key_spec  元の秘密と鍵導出の文脈。NULL または NONE の場合は平文です。
     *  @param[out]     wire      封緘先。ペイロードと重複させません。NULL は許可しません。
     *  @param[in,out]  wire_size 入力は容量、成功時の出力はワイヤー長。NULL は許可しません。
     *  @return         成功時は POTR_OK、番号枯渇時は POTR_ERR_DISCONNECTED、引数・容量不正時は
     *                  POTR_ERR_INVALID_ARGUMENT、鍵導出・暗号化失敗時は POTR_ERR_UNKNOWN です。
     *  @par            スレッド セーフ
     *  番号の確保は session->counter_lock で排他し、鍵の導出と封緘は排他の外で行います。
     */
    int potr_internal_packet_seal_derived(potr_internal_tx_session *session, const potr_packet *packet,
                                          const potr_internal_seal_key_spec *key_spec, uint8_t *wire,
                                          size_t *wire_size);

    /**
     *  @brief          NBO パケットを送出ごとに採番してワイヤーへ封緘します。
     *  @param[in,out]  session 自セッションの送出状態。NULL は許可しません。
     *  @param[in]      packet NBO のヘッダーと平文ペイロード。NULL は許可しません。
     *  @param[in]      key 事前導出済みの暗号鍵。NULL の場合は平文です。
     *  @param[out]     wire 封緘先。ペイロードと重複させません。NULL は許可しません。
     *  @param[in,out]  wire_size 入力は容量、成功時の出力はワイヤー長。NULL は許可しません。
     *  @return         成功時は POTR_OK、通番枯渇時は POTR_ERR_DISCONNECTED、引数・容量不正時は
     *                  POTR_ERR_INVALID_ARGUMENT、暗号化失敗時は POTR_ERR_UNKNOWN です。
     *  @par            スレッド セーフ
     *  番号の確保は session->counter_lock で排他します。起点は初期化後に変更しません。
     *  パケットと出力バッファーの並行更新は呼び出し側で排他します。所有権は移動しません。
     */
    int potr_internal_packet_seal(potr_internal_tx_session *session, const potr_packet *packet, const uint8_t *key,
                                  uint8_t *wire, size_t *wire_size);

    /**
     *  @brief          封緘し、通番枯渇時にはセッション停止を要求します。
     *  @param[in,out]  ctx サービス。NULL は許可しません。
     *  @param[in,out]  session 自セッション。NULL は許可しません。
     *  @param[in]      packet 平文の NBO パケット。NULL は許可しません。
     *  @param[out]     wire 封緘先。NULL は許可しません。
     *  @param[in,out]  wire_size 容量と成功時のワイヤー長。NULL は許可しません。
     *  @return         potr_internal_packet_seal_derived() の結果を返します。
     *                  証明書方式で鍵が未確立の場合は POTR_ERR_DISCONNECTED を返します。
     *  @note           番号を先に確保してから、その番号の世代の鍵を導出して封緘します。
     *                  事前共有鍵方式では encrypt_key、証明書方式では送信先セッションの送信鍵を使います。
     *                  一対多の DATA、PING、REJECT、FIN、FLOW_CONTROL にはグループ鍵を使います。HANDSHAKE は平文です。
     *                  1:1 は通知継続不能として送信を停止します。N:1 の自セッションは exhausted を設定し、
     *                  呼び出し側が peers_mutex の下で処理完了後に論理切断して解放します。
     *                  ヘッダーの max_receive_payload には、packet の値によらず、ctx の自局の上限を載せます。
     */
    int potr_internal_packet_seal_for_context(potr_context *ctx, potr_internal_tx_session *session,
                                              const potr_packet *packet, uint8_t *wire, size_t *wire_size);

    /**
     *  @brief          宛先メンバー ID を指定して封緘し、通番枯渇時にはセッション停止を要求します。
     *  @param[in,out]  ctx            サービス。NULL は許可しません。
     *  @param[in,out]  session        自セッション。NULL は許可しません。
     *  @param[in]      packet         平文の NBO パケット。NULL は許可しません。
     *  @param[in]      dest_member_id 宛先メンバー ID (非 GROUP 種別は 0)。
     *  @param[out]     wire           封緘先。NULL は許可しません。
     *  @param[in,out]  wire_size      容量と成功時のワイヤー長。NULL は許可しません。
     *  @return         potr_internal_packet_seal_derived() の結果を返します。
     */
    int potr_internal_packet_seal_for_context_dest(potr_context *ctx, potr_internal_tx_session *session,
                                                   const potr_packet *packet, uint32_t dest_member_id, uint8_t *wire,
                                                   size_t *wire_size);

    struct potr_internal_peer_context;

    /**
     *  @brief          GROUP の宛先ピアを指定して封緘します (ctx->tx_session を使用)。
     *  @param[in,out]  ctx       サービス。NULL は許可しません。
     *  @param[in]      peer      宛先ピア (peers_mutex 保持下で有効)。NULL は許可しません。
     *  @param[in]      packet    平文の NBO パケット。NULL は許可しません。
     *  @param[out]     wire      封緘先。NULL は許可しません。
     *  @param[in,out]  wire_size 容量と成功時のワイヤー長。NULL は許可しません。
     *  @return         成功時は POTR_OK、証明書未確立時は POTR_ERR_DISCONNECTED。
     */
    int potr_internal_packet_seal_for_group_peer(potr_context *ctx, const struct potr_internal_peer_context *peer,
                                                 const potr_packet *packet, uint8_t *wire, size_t *wire_size);

    /**
     *  @brief          解析済みパケットをヘッダー全体の認証後に開封し、照合の不一致を区別します。
     *  @param[in,out]  packet          ホスト バイト オーダーのパケット。NULL は許可しません。
     *  @param[in]      wire_header     受信ヘッダー 96 [byte]。NULL は許可しません。
     *  @param[in]      key             暗号鍵。NULL は平文のみ受理します。
     *  @param[out]     plaintext       復号先。暗号化時は NULL を許可しません。
     *  @param[in]      capacity        復号先の容量 [byte]。
     *  @param[out]     auth_failed_out 実際に認証タグを照合して不一致になった場合のみ 1 を格納します。NULL 可。
     *  @return         成功時は POTR_OK、形式・認証不正は POTR_ERR_PROTOCOL、メモリ不足は
     *                  POTR_ERR_OUT_OF_MEMORY、ローカル契約不正は POTR_ERR_INVALID_ARGUMENT、
     *                  その他は POTR_ERR_UNKNOWN です。
     */
    int potr_internal_packet_open_ex(potr_packet *packet, const uint8_t *wire_header, const uint8_t *key,
                                     uint8_t *plaintext, size_t capacity, int *auth_failed_out);

    /**
     *  @brief          解析済みパケットをヘッダー全体の認証後に開封します。
     *  @param[in,out]  packet ホスト バイト オーダーのパケット。NULL は許可しません。
     *  @param[in]      wire_header 受信ヘッダー 96 [byte]。NULL は許可しません。
     *  @param[in]      key 暗号鍵。NULL は平文のみ受理します。
     *  @param[out]     plaintext 復号先。暗号化時は NULL を許可しません。
     *  @param[in]      capacity 復号先の容量 [byte]。
     *  @return         potr_internal_packet_open_ex() の結果です。
     */
    int potr_internal_packet_open(potr_packet *packet, const uint8_t *wire_header, const uint8_t *key,
                                  uint8_t *plaintext, size_t capacity);

    /**
     *  @brief          相手セッションの追跡開始・更新に合わせてリプレイ窓を準備します。
     *  @param[in,out]  window 受信記録。NULL の場合は無処理で戻ります。
     *  @param[in]      packet 追跡する認証済みセッション。NULL の場合は無処理で戻ります。
     */
    void potr_internal_replay_window_prepare(potr_internal_replay_window *window, const potr_packet *packet);

    /**
     *  @brief          切断した相手から受け取った最大の番号以下を、すべて受信済みとしてリプレイ窓を初期化します。
     *  @param[out]     window          初期化先。NULL の場合は無処理で戻ります。
     *  @param[in]      session_id      セッション識別子。
     *  @param[in]      session_tv_sec  セッション開始 UTC 秒。
     *  @param[in]      session_tv_nsec セッション開始 UTC ナノ秒。
     *  @param[in]      max_counter     受け取った最大の完全な送出番号。
     */
    void potr_internal_replay_window_init_from_released(potr_internal_replay_window *window, uint32_t session_id,
                                                        int64_t session_tv_sec, int64_t session_tv_nsec,
                                                        potr_internal_u128 max_counter);

    /**
     *  @brief          指定パケットに対する期待する完全な送出番号を返します (窓は更新しません)。
     *  @param[in]      window 受信記録。NULL の場合は 0 を返します。
     *  @param[in]      packet 受信パケット。NULL の場合は 0 を返します。
     *  @return         既知セッションと一致する場合は highest + 1 (飽和)、それ以外は 0。
     */
    potr_internal_u128 potr_internal_replay_window_expected(const potr_internal_replay_window *window,
                                                            const potr_packet *packet);

    /**
     *  @brief          認証済みの完全な 128 ビット送出番号を検査し、受信記録を更新します。
     *  @param[in,out]  window       送信元ごとの受信記録。NULL は許可しません。
     *  @param[in]      packet       認証済みパケット。NULL は許可しません。
     *  @param[in]      full_counter 復元済みの完全な送出番号。
     *  @return         受理時は POTR_OK、重複・窓外・旧セッションは POTR_ERR_PROTOCOL、
     *                  NULL 引数は POTR_ERR_INVALID_ARGUMENT です。
     */
    int potr_internal_replay_window_accept_full(potr_internal_replay_window *window, const potr_packet *packet,
                                                potr_internal_u128 full_counter);

    /**
     *  @brief          認証済み通番を復元・検査し、新セッションでは受信記録を初期化します。
     *  @param[in,out]  window 送信元ごとの受信記録。ゼロ初期化して使用します。NULL は許可しません。
     *  @param[in]      packet 認証済みパケット。NULL は許可しません。
     *  @return         受理時は POTR_OK、重複・窓外・旧セッションは POTR_ERR_PROTOCOL、
     *                  NULL 引数は POTR_ERR_INVALID_ARGUMENT です。
     */
    int potr_internal_replay_window_accept(potr_internal_replay_window *window, const potr_packet *packet);

    /**
     *  @brief          局数 (2 のべきへ切り上げ) から認証失敗の停止基準を算出します。
     *  @param[in]      station_count 同じ元の秘密を持ちうる局の最大数。
     *  @param[out]     threshold_out 算出した基準の格納先。NULL は不可。
     *  @return         成功時は POTR_OK、引数不正時は POTR_ERR_INVALID_ARGUMENT、
     *                  局数が 2^16 を超え基準が 2^36 を下回る場合は POTR_ERR_INVALID_CONFIG。
     */
    static inline int potr_internal_auth_failure_threshold(uint64_t station_count, uint64_t *threshold_out)
    {
        uint64_t pow2 = 1U;
        uint64_t threshold;

        if (threshold_out == NULL)
        {
            return POTR_ERR_INVALID_ARGUMENT;
        }

        if (station_count > POTR_AUTH_FAIL_MAX_STATIONS)
        {
            return POTR_ERR_INVALID_CONFIG;
        }

        while (pow2 < station_count)
        {
            pow2 <<= 1U;
        }

        threshold = POTR_AUTH_FAIL_LIMIT_BASE / pow2;
        if (threshold < POTR_AUTH_FAIL_LIMIT_MIN)
        {
            return POTR_ERR_INVALID_CONFIG;
        }

        *threshold_out = threshold;

        return POTR_OK;
    }

    /**
     *  @brief          認証失敗の計数状態を初期化またはリセットします。
     *  @param[out]     state     初期化先。NULL の場合は無処理で戻ります。
     *  @param[in]      threshold 停止基準 (0 は未初期化または無効)。
     */
    void potr_internal_auth_failure_init(potr_internal_auth_failure_state *state, uint64_t threshold);

    /**
     *  @brief          認証失敗の停止状態かどうかを返します。
     *  @param[in]      state 計数状態。NULL の場合は 0。
     *  @return         停止状態なら 1、それ以外は 0。
     */
    static inline int potr_internal_auth_failure_is_stopped(const potr_internal_auth_failure_state *state)
    {
        return (state != NULL && cplat_atomic_load_i32(&state->stopped, CPLAT_MEMORY_ORDER_ACQUIRE) != 0) ? 1 : 0;
    }

    /**
     *  @brief          認証タグ照合の失敗を 1 回記録し、必要に応じて警告またはエラーを記録します。
     *  @param[in,out]  state      計数状態。NULL の場合は POTR_INTERNAL_AUTH_FAIL_NONE。
     *  @param[in]      label      記録に添える秘密の種別名 (例: "psk"、"cert"、"group")。NULL 可。
     *  @param[in]      service_id サービス ID。
     *  @return         発生したアクション (警告、初回停止、すでに停止中、なし)。
     */
    potr_internal_auth_fail_action potr_internal_auth_failure_record(potr_internal_auth_failure_state *state,
                                                                     const char *label, int64_t service_id);

#ifdef __cplusplus
}
#endif
#endif /* POTR_PROTOCOL_PACKET_SEAL_H */
