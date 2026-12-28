/**
 *******************************************************************************
 *  @file           potr_auth.h
 *  @brief          メモリ入出力による相互認証と方向別の鍵導出を提供します。
 *******************************************************************************
 */
#ifndef POTR_AUTH_H
#define POTR_AUTH_H

#include <stddef.h>
#include <stdint.h>
#include <cplat/clock/timespan.h>
#include <porter/porter_const.h>
#include <porter/porter_result.h>

/**
 *  @brief          DTLS で鍵を確立できる、1 データグラムの出力の上限の最小値 [byte]。
 *
 *  OpenSSL は、リンクの MTU の最小値 (DTLS_get_link_min_mtu() が返す値) から、BIO が答えるヘッダーの長さを引いた値を下限とします。
 *  メモリ BIO はヘッダーの長さを 0 と答えるため、下限は、リンクの MTU の最小値と同じ値になります。\n
 *  208 から 255 までの値は、SSL_set_mtu() が受け付けますが、最初のデータグラムを出力できません。
 *
 *  see: https://docs.openssl.org/3.5/man3/SSL_CTX_set_options/
 *  see: https://github.com/openssl/openssl/blob/openssl-3.5/ssl/d1_lib.c
 */
#define POTR_INTERNAL_AUTH_DATAGRAM_SIZE_MIN 256U

/**
 *  @brief          証明書の一覧 (自端の証明書と中間証明書などの並び) の大きさの上限 [byte]。
 *
 *  相手を確かめる前に使うメモリを抑えるための上限です。OpenSSL は、受け取った最初の断片に書かれた長さで、
 *  メッセージ全体の領域を確保します。証明書を持たない相手も、上限までの長さを書いて確保させることができます。\n
 *  この値より小さくしても、使うメモリは減りません。
 *  OpenSSL が、証明書の一覧ではないメッセージのために、上限によらず約 17.7 KB までの長さを受け付けるためです。
 *
 *  see: https://docs.openssl.org/3.5/man3/SSL_CTX_set_max_cert_list/
 *  see: https://github.com/openssl/openssl/blob/openssl-3.5/ssl/statem/statem_dtls.c
 */
#define POTR_INTERNAL_AUTH_CERTIFICATE_LIST_MAX 16384U

/** @brief 証明書、秘密鍵、信頼情報を所有する不透明型です。生成後に変えるのは、失効リストの入れ替えだけです。 */
typedef struct potr_internal_auth_credentials potr_internal_auth_credentials;

/** @brief 読み直した失効リストを所有する不透明型です。 */
typedef struct potr_internal_auth_revocations potr_internal_auth_revocations;

/** @brief 失効リストの、次回の更新予定に対する状態です。 */
typedef enum potr_internal_auth_revocation_state
{
    POTR_INTERNAL_AUTH_REVOCATION_STATE_NO_LIMIT = 0, /**< 失効リストがない、または更新予定が書かれていません。 */
    POTR_INTERNAL_AUTH_REVOCATION_STATE_CURRENT = 1,  /**< 更新予定まで 24 時間以上あります。 */
    POTR_INTERNAL_AUTH_REVOCATION_STATE_EXPIRING = 2, /**< 更新予定までの残りが 24 時間を切っています。 */
    POTR_INTERNAL_AUTH_REVOCATION_STATE_EXPIRED = 3   /**< 更新予定を過ぎています。 */
} potr_internal_auth_revocation_state;

/** @brief 1 回のハンドシェイクを保持する不透明型です。 */
typedef struct potr_internal_auth_session potr_internal_auth_session;

/** @brief 認証に使うトランスポートです。 */
typedef enum potr_internal_auth_transport
{
    POTR_INTERNAL_AUTH_TRANSPORT_DATAGRAM = 1, /**< DTLS 1.2 を使用します。 */
    POTR_INTERNAL_AUTH_TRANSPORT_STREAM = 2    /**< TLS 1.3 を使用します。 */
} potr_internal_auth_transport;

/** @brief ハンドシェイクの役割です。 */
typedef enum potr_internal_auth_role
{
    POTR_INTERNAL_AUTH_ROLE_CLIENT = 1, /**< 接続を開始します。 */
    POTR_INTERNAL_AUTH_ROLE_SERVER = 2  /**< 接続を受け付けます。 */
} potr_internal_auth_role;

/** @brief 相互認証の状態です。 */
typedef enum potr_internal_auth_state
{
    POTR_INTERNAL_AUTH_STATE_IN_PROGRESS = 1, /**< 相互認証を進行中です。 */
    POTR_INTERNAL_AUTH_STATE_ESTABLISHED = 2, /**< 相互認証を完了しています。 */
    POTR_INTERNAL_AUTH_STATE_FAILED = 3       /**< 相互認証に失敗しています。 */
} potr_internal_auth_state;

/** @brief 生成時に読み込む PEM ファイルと照合する名前です。文字列と配列は生成中だけ参照します。 */
typedef struct potr_internal_auth_config
{
    const char *cert_file;           /**< 自端の証明書と中間証明書チェーン。必須です。 */
    const char *key_file;            /**< 自端の暗号化されていない秘密鍵。必須です。 */
    const char *ca_file;             /**< 信頼する CA。NULL を許可します。 */
    const char *crl_file;            /**< 失効リスト。NULL を許可します。 */
    const char *const *pinned_certs; /**< 直接登録する相手の証明書ファイルの配列です。 */
    size_t pinned_cert_count;        /**< 直接登録する証明書数です。 */
    const char *const *peer_names;   /**< SAN の DNS 名または URI と完全一致で照合する名前の配列です。 */
    size_t peer_name_count;          /**< 相手の名前の数です。 */
} potr_internal_auth_config;

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
 *  @brief          証明書、秘密鍵、信頼情報を読み込みます。
 *  @param[in]      config 設定。NULL は不可です。CA または直接登録が必要です。CA には名前も必要です。
 *  @param[in]      transport DTLS 1.2 または TLS 1.3 の選択です。
 *  @param[out]     credentials_out 所有権を返す先。NULL は不可です。失敗時は NULL を返します。
 *  @return         POTR_OK、POTR_ERR_INVALID_ARGUMENT、POTR_ERR_INVALID_CONFIG、POTR_ERR_IO、
 *                  POTR_ERR_OUT_OF_MEMORY、または OpenSSL の初期化失敗を表す POTR_ERR_UNKNOWN です。
 *  @par            スレッド セーフ
 *  生成後の credentials は、失効リストの入れ替えの間を除き、複数の session から同時に参照できます。
 */
    int potr_internal_auth_credentials_create(const potr_internal_auth_config *config,
                                              const potr_internal_auth_transport transport,
                                              potr_internal_auth_credentials **credentials_out);

    /**
 *  @brief          認証情報を解放します。
 *  @param[in]      credentials 所有する認証情報。NULL は何もしません。全 session の解放後に呼びます。
 *  @par            スレッド セーフ
 *  同じ credentials の参照中に呼び出してはなりません。
 */
    void potr_internal_auth_credentials_dispose(potr_internal_auth_credentials *credentials);

    /**
 *  @brief          相手へ送る証明書の一覧の、証明書の数と大きさを求めます。
 *  @param[in]      credentials 認証情報。NULL は不可です。
 *  @param[out]     count_out 証明書の数。NULL は不可です。失敗時は 0 を返します。
 *  @param[out]     size_out 一覧の大きさ [byte]。NULL は不可です。失敗時は 0 を返します。
 *                  TLS 1.3 の Certificate メッセージの長さです。DTLS 1.2 を使う場合も同じ数え方です。
 *  @return         POTR_OK、POTR_ERR_INVALID_ARGUMENT、POTR_ERR_OUT_OF_MEMORY、
 *                  または OpenSSL のそのほかの失敗を表す POTR_ERR_UNKNOWN です。
 *  @note           cert_file の証明書が 1 つの場合は、ca_file から見つかる発行元の証明書を含みます。
 *                  上限を超えているかどうかは判定しません。上限は POTR_INTERNAL_AUTH_CERTIFICATE_LIST_MAX です。
 *  @par            スレッド セーフ
 *  同じ credentials の失効リストの入れ替えと並行して呼び出さないでください。
 */
    int potr_internal_auth_credentials_measure_certificate_list(const potr_internal_auth_credentials *credentials,
                                                                size_t *count_out, size_t *size_out);

    /**
 *  @brief          生成時に指定した失効リストのファイルを読み直します。
 *  @param[in]      credentials 認証情報。NULL は不可です。
 *  @param[out]     revocations_out 所有権を返す先。NULL は不可です。失敗時と、失効リストを使わない場合は NULL を返します。
 *  @return         成功時と、失効リストを使わない場合は POTR_OK。ファイルを開けない場合と読み取りの失敗は POTR_ERR_IO、
 *                  形式の誤りは POTR_ERR_INVALID_CONFIG、メモリ不足は POTR_ERR_OUT_OF_MEMORY、
 *                  OpenSSL のそのほかの失敗は POTR_ERR_UNKNOWN、引数の誤りは POTR_ERR_INVALID_ARGUMENT です。
 *  @note           credentials は変えません。CA の証明書は、生成時に読み込んだものを使います。
 *  @par            スレッド セーフ
 *  session の操作と並行して呼び出せます。同じ credentials の失効リストの入れ替えとは並行して呼び出さないでください。
 */
    int potr_internal_auth_revocations_load(const potr_internal_auth_credentials *credentials,
                                            potr_internal_auth_revocations **revocations_out);

    /**
 *  @brief          入れ替えに使わなかった失効リストを解放します。
 *  @param[in]      revocations 所有する失効リスト。NULL は何もしません。
 */
    void potr_internal_auth_revocations_dispose(potr_internal_auth_revocations *revocations);

    /**
 *  @brief          証明書の検証に使う失効リストを入れ替えます。
 *  @param[in,out]  credentials 認証情報。NULL は何もしません。
 *  @param[in]      revocations 読み直した失効リスト。所有権を受け取ります。NULL は何もしません。
 *  @note           以後の session の検証に使います。確立済みの session は potr_internal_auth_session_reverify() で検証します。
 *  @par            スレッド セーフ
 *  同じ credentials を使う session の操作と並行して呼び出さないでください。
 */
    void potr_internal_auth_credentials_apply_revocations(potr_internal_auth_credentials *credentials,
                                                          potr_internal_auth_revocations *revocations);

    /**
 *  @brief          失効リストの、次回の更新予定に対する状態を返します。
 *  @param[in]      credentials 認証情報。NULL は NO_LIMIT を返します。
 *  @return         状態。失効リストが複数ある場合は、最も早い更新予定で判定します。
 *                  分類を返すため、共通結果コードの適用対象外。
 *  @par            スレッド セーフ
 *  同じ credentials の失効リストの入れ替えと並行して呼び出さないでください。
 */
    potr_internal_auth_revocation_state
    potr_internal_auth_credentials_get_revocation_state(const potr_internal_auth_credentials *credentials);

    /**
 *  @brief          認証情報を借用して session を生成します。
 *  @param[in]      credentials 認証情報。NULL は不可です。session の解放まで保持してください。
 *  @param[in]      role クライアントまたはサーバーです。
 *  @param[in]      max_record_size 出力上限 [byte]。1 以上、INT_MAX 以下です。DTLS で鍵を確立するには、
 *                  POTR_INTERNAL_AUTH_DATAGRAM_SIZE_MIN 以上が必要です。
 *  @param[out]     session_out 所有権を返す先。NULL は不可です。失敗時は NULL を返します。
 *  @return         POTR_OK、POTR_ERR_INVALID_ARGUMENT、POTR_ERR_OUT_OF_MEMORY、POTR_ERR_UNKNOWN です。
 *  @par            スレッド セーフ
 *  各 session は 1 スレッドから操作してください。異なる session は同時に使用できます。
 */
    int potr_internal_auth_session_create(const potr_internal_auth_credentials *credentials,
                                          const potr_internal_auth_role role, const size_t max_record_size,
                                          potr_internal_auth_session **session_out);

    /**
 *  @brief          session と所有する入出力を解放します。
 *  @param[in]      session 解放する session。NULL は何もしません。同時操作は不可です。
 */
    void potr_internal_auth_session_dispose(potr_internal_auth_session *session);

    /**
 *  @brief          セッション個別に期待する証明書名 (SAN の DNS 名または URI) を設定します。
 *  @param[in,out]  session 対象の認証セッション。NULL は不可です。
 *  @param[in]      name    期待する証明書名。NULL または空文字列の場合は解除します。
 *  @return         POTR_OK、POTR_ERR_INVALID_ARGUMENT、または POTR_ERR_OUT_OF_MEMORY。
 */
    int potr_internal_auth_session_set_expected_peer_name(potr_internal_auth_session *session, const char *name);

    /**
 *  @brief          受け取った相手の証明書を、鍵を確立するときと同じ条件で、もう一度検証します。
 *  @param[in,out]  session 相手の証明書を受け取った session。NULL は不可です。同時操作は不可です。
 *  @return         合格は POTR_OK、不合格は POTR_ERR_PROTOCOL、相手の証明書がない場合は POTR_ERR_UNSUPPORTED、
 *                  メモリ不足は POTR_ERR_OUT_OF_MEMORY、引数の誤りは POTR_ERR_INVALID_ARGUMENT です。
 *  @note           不合格の場合は session を FAILED にします。理由は potr_internal_auth_session_failure_reason() で取得できます。
 */
    int potr_internal_auth_session_reverify(potr_internal_auth_session *session);

    /**
 *  @brief          受信バイト列を入力して相互認証を進めます。
 *  @param[in]      session 操作する session。NULL は不可です。同時操作は不可です。
 *  @param[in]      in 受信データ。in_size が 0 の場合は NULL を許可します。開始時は NULL を渡します。
 *  @param[in]      in_size 入力長 [byte]。INT_MAX 以下。DTLS では 1 データグラム分です。
 *  @param[out]     state_out 認証状態。NULL は不可です。証明書の検証失敗も FAILED で返します。
 *  @return         POTR_OK、POTR_ERR_INVALID_ARGUMENT、または入出力失敗の POTR_ERR_IO です。
 */
    int potr_internal_auth_session_receive(potr_internal_auth_session *session, const uint8_t *in, const size_t in_size,
                                           potr_internal_auth_state *state_out);

    /**
 *  @brief          送信バイト列を 1 件取り出します。
 *  @param[in]      session 操作する session。NULL は不可です。同時操作は不可です。
 *  @param[out]     out 出力先。NULL は不可です。DTLS はデータグラム全体を格納できる容量が必要です。
 *  @param[in]      out_capacity 容量 [byte]。不足時は出力を消費しません。
 *  @param[out]     out_size_out 出力長。出力がなければ 0。NULL は不可です。
 *  @return         POTR_OK、POTR_ERR_INVALID_ARGUMENT、POTR_ERR_PROTOCOL、POTR_ERR_IO です。
 */
    int potr_internal_auth_session_take_output(potr_internal_auth_session *session, uint8_t *out,
                                               const size_t out_capacity, size_t *out_size_out);

    /**
 *  @brief          DTLS の実時間による次の再送期限を取得します。
 *  @param[in]      session 操作する session。NULL は不可です。同時操作は不可です。
 *  @param[out]     has_timeout_out 期限があれば 1、なければ 0。ストリームでは常に 0 です。NULL は不可です。
 *  @param[out]     timeout_out 期限までの時間幅です。期限がなければゼロです。NULL は不可です。
 *  @return         POTR_OK、POTR_ERR_INVALID_ARGUMENT、POTR_ERR_UNKNOWN です。
 */
    int potr_internal_auth_session_get_timeout(potr_internal_auth_session *session, int *has_timeout_out,
                                               cplat_timespan *timeout_out);

    /**
 *  @brief          DTLS の期限到来時の再送を処理します。
 *  @param[in]      session 操作する session。NULL は不可です。同時操作は不可です。
 *  @param[out]     state_out 処理後の状態。NULL は不可です。ストリームでは状態を変更しません。
 *  @return         POTR_OK または POTR_ERR_INVALID_ARGUMENT です。再送失敗は FAILED にします。
 */
    int potr_internal_auth_session_handle_timeout(potr_internal_auth_session *session,
                                                  potr_internal_auth_state *state_out);

    /**
 *  @brief          相互認証の完了後に EXPORTER-porter-v2 で方向別の鍵を導出します。
 *  @param[in]      session 操作する session。NULL は不可です。同時操作は不可です。
 *  @param[in]      context 導出文脈。context_size が 0 の場合は NULL を許可します。
 *                  porter ではクライアントの 20 バイトのセッション識別子の後に、サーバーの
 *                  20 バイトを連結します。各識別子は UTC 秒 (8 バイト)、session_id (4 バイト)、
 *                  UTC ナノ秒 (8 バイト) の順の NBO 表現で、合計 40 バイトです。
 *  @param[in]      context_size 文脈長 [byte]。両端で同じ値を渡します。
 *  @param[out]     client_to_server_key クライアントからサーバー方向の鍵。NULL は不可です。
 *  @param[out]     server_to_client_key サーバーからクライアント方向の鍵。NULL は不可です。出力先は重ねません。
 *  @return         POTR_OK、POTR_ERR_INVALID_ARGUMENT、未確立時の POTR_ERR_UNSUPPORTED、
 *                  または導出失敗の POTR_ERR_UNKNOWN です。失敗時は出力を書き換えません。
 */
    int potr_internal_auth_session_export_keys(potr_internal_auth_session *session, const uint8_t *context,
                                               const size_t context_size,
                                               uint8_t client_to_server_key[POTR_CRYPTO_KEY_SIZE],
                                               uint8_t server_to_client_key[POTR_CRYPTO_KEY_SIZE]);

    /**
 *  @brief          FAILED の理由を取得します。
 *  @param[in]      session 参照する session。同時操作は不可です。NULL を許可します。
 *  @return         静的文字列、または session が保持する文字列を借用して返します。session の破棄後は参照できません。
 *                  ハンドシェイクの汎用の失敗には、取得できた場合に OpenSSL の失敗の理由を付けます。
 *                  FAILED 以外と NULL には空文字列を返します。
 *                  結果コードの対象外です。ログ用の値を返すためです。
 */
    const char *potr_internal_auth_session_failure_reason(const potr_internal_auth_session *session);

#ifdef __cplusplus
}
#endif /* __cplusplus */
#endif /* POTR_AUTH_H */
