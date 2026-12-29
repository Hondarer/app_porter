/**
 *******************************************************************************
 *  @file           certificate.h
 *  @brief          証明書方式の通信状態とパケット保護を定義します。
 *
 *******************************************************************************
 */
#ifndef POTR_SECURITY_CERTIFICATE_H
#define POTR_SECURITY_CERTIFICATE_H
#include <porter/security/potr_auth.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <cplat/net/socket.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/net/endpoint.h>

/** DTLS の ClientHello が持つ乱数の長さ [byte] です。 */
#define POTR_INTERNAL_DTLS_RANDOM_SIZE 32U

/** ハンドシェイク専用の状態。通信の経路状態と受信ウィンドウから独立しています。 */
typedef struct potr_internal_certificate_state
{
    struct potr_internal_certificate_flight *flight; /**< 他の経路への複製に使う直近の DTLS 出力。 */
    potr_internal_auth_session *session;             /**< 所有する認証セッション。 */
    potr_internal_tx_session transmit;         /**< 認証前の N:1 自セッションの送出状態。ピア生成時に引き継ぎます。 */
    cplat_utc_time local_timestamp;            /**< 導出文脈に使う自セッションの開始時刻。 */
    uint32_t local_identifier;                 /**< 導出文脈に使う自セッション識別子。 */
    int identity_padding;                      /**< 8 バイト境界のパディング。 */
    uint8_t send_key[POTR_CRYPTO_KEY_SIZE];    /**< 自端から相手への元の秘密 (世代鍵導出の入力鍵)。 */
    uint8_t receive_key[POTR_CRYPTO_KEY_SIZE]; /**< 相手から自端への元の秘密 (世代鍵導出の入力鍵)。 */
    uint8_t peer_identity[POTR_IDENTITY_SIZE]; /**< 相手のセッション識別子の NBO 表現。 */
    cplat_ipv4_endpoint destination[POTR_MAX_PATH]; /**< ハンドシェイク専用の返送先。 */
    int retry_alignment_padding;                    /**< retry_at を 8 バイト境界に揃えるパディング。 */
    cplat_monotonic_time retry_at;                  /**< 再試行の間隔の起点とする単調時刻。 */
    potr_internal_auth_failure_state auth_failures; /**< 相手ごとの receive_key に対する認証失敗の計数。 */
    int established;                                /**< 鍵の導出が完了したか。 */
    int peer_known;                                 /**< 導出文脈の相手識別子を取得したか。 */
    int client;                                     /**< 自端がクライアントか。 */
    int failed;                                     /**< 次の周期まで再試行を待つか。 */
    int retransmitted;                              /**< DTLS の再送期限を処理済みか。 */
    int client_random_known;                        /**< client_random を取得したか。 */
    uint8_t client_random[POTR_INTERNAL_DTLS_RANDOM_SIZE]; /**< GROUP の開始側でない局が受けた ClientHello の乱数。 */
    cplat_monotonic_time key_send_at;                      /**< 一対多の送信者が、返信のない KEY を次に送る時刻。 */
    uint32_t key_verified_round; /**< 一対多の送信者が、証明書を確かめ直した最後の回の番号。 */
    uint8_t key_number_waiting; /**< 一対多の送信者が、受け取りの返信を待っているグループ鍵の番号。0 は待っていない。 */
    uint8_t key_awaited; /**< グループ鍵の配布中に鍵の確立をやり直したため、確立の前から返信を待つ相手に数えるか。 */
    uint8_t key_overdue; /**< 配布の期限までに返信がなかったため、KEY を長い間隔で送り直しているか。 */
    uint8_t _pad_key[1]; /**< 8 [byte] 境界のパディング。 */
} potr_internal_certificate_state;

#ifdef __cplusplus
extern "C"
{
#endif
    /**
 *  @brief          open 時に認証情報と同期資源を生成し、設定ポインターを保持しません。
 *  @param[in,out]  ctx 初期化するサービス。NULL は不可です。
 *  @param[in]      service 呼び出し中だけ借用する定義。NULL は不可です。
 *  @return         成功は POTR_OK。引数の誤りは POTR_ERR_INVALID_ARGUMENT、自端の証明書の一覧が上限
 *                  (POTR_INTERNAL_AUTH_CERTIFICATE_LIST_MAX) を超える場合は POTR_ERR_INVALID_CONFIG、
 *                  読み込みの失敗は認証 API の結果です。
 *  @note           スレッドの起動前に呼びます。失敗時の途中資源は dispose で解放します。
 */
    int potr_internal_certificate_initialize(potr_context *ctx, const potr_service_def *service);

    /**
 *  @brief          認証セッションと方向別の鍵を消去します。
 *  @param[in,out]  state 所有する状態。NULL は無処理です。
 *  @note           並行使用を停止するか、ctx の certificate_mutex を保持して呼びます。
 */
    void potr_internal_certificate_state_dispose(potr_internal_certificate_state *state);

    /**
 *  @brief          サービスが所有する認証資源を解放します。
 *  @param[in,out]  ctx サービス。NULL は無処理です。全スレッドの停止後に呼びます。
 */
    void potr_internal_certificate_dispose(potr_context *ctx);

    /**
 *  @brief          UDP の HANDSHAKE、KEY、KEY_ACK を消費します。
 *  @param[in,out]  ctx サービス。NULL は不可です。
 *  @param[in,out]  packet 解析済み受信パケット。NULL は不可です。
 *  @param[in]      wire_header 受信した NBO ヘッダー。NULL は不可です。
 *  @param[in]      sender 返送元。NULL は不可です。
 *  @param[in]      path_idx 受信経路。0 以上 ctx の経路数未満。
 *  @return         制御パケットを消費した場合は POTR_OK、通常パケットは POTR_ERR_NOT_FOUND。不正な引数は POTR_ERR_INVALID_ARGUMENT。
 *  @note           UDP 受信スレッドから呼びます。通信の経路状態と受信ウィンドウは更新しません。
 */
    int potr_internal_certificate_receive(potr_context *ctx, potr_packet *packet, const uint8_t *wire_header,
                                          const cplat_ipv4_endpoint *sender, int path_idx);

    /**
 *  @brief          UDP の開始、DTLS の再送と周期的な再試行を処理します。
 *  @param[in,out]  ctx サービス。NULL は無処理です。
 *  @param[in]      now  現在の単調時刻。
 *  @note           UDP 受信スレッドから呼びます。各認証セッションの操作は内部で直列化します。
 */
    void potr_internal_certificate_tick(potr_context *ctx, cplat_monotonic_time now);

    /**
     *  @brief          GROUP で、再試行の時刻を待たずに、1 つの相手との鍵の確立を始めます。
     *  @param[in,out]  ctx         サービス。NULL は不可です。
     *  @param[in]      member_id   相手のメンバー ID。
     *  @param[in]      now         現在の単調時刻。
     *  @note           呼び出し元が peers_mutex を保持します。
     *                  相手が鍵の確立を始める側の場合と、いまの鍵を使える場合は、何もしません。
     */
    void potr_internal_certificate_group_connect(potr_context *ctx, uint32_t member_id, cplat_monotonic_time now);

    /**
     *  @brief          GROUP で、自局から始めた、途中の鍵の確立をやめます。
     *  @param[in,out]  ctx         サービス。NULL は不可です。
     *  @param[in]      member_id   相手のメンバー ID。
     *  @note           呼び出し元が peers_mutex を保持します。
     */
    void potr_internal_certificate_group_forget(potr_context *ctx, uint32_t member_id);

    /**
 *  @brief          パケットに対応する方向別の鍵をコピーします。
 *  @param[in,out]  ctx サービス。NULL は不可です。
 *  @param[in]      session 送信時の自セッション。受信時は NULL。
 *  @param[in]      packet 送信時は NBO、受信時はホスト形式。NULL は不可です。
 *  @param[in]      sending 送信方向なら非 0。
 *  @param[out]     key 呼び出し側が使用後に消去する鍵。NULL は不可です。
 *  @param[out]     key_number_out グループ鍵の場合はその番号、それ以外は 0 を設定します。NULL は不要を表します。
 *  @return         鍵が確立済みなら POTR_OK、未確立または相手不一致なら POTR_ERR_DISCONNECTED。引数不正は POTR_ERR_INVALID_ARGUMENT。
 *                  受信したパケットのグループ鍵の番号を持っていない場合は POTR_ERR_DISCONNECTED、
 *                  認証の失敗が続いてその鍵での受信を止めている場合は POTR_ERR_PROTOCOL。
 *  @note           内部で certificate_mutex を取得します。ピアの参照中は呼び出し側が peers_mutex を保持します。
 */
    int potr_internal_certificate_key(potr_context *ctx, const potr_internal_tx_session *session,
                                      const potr_packet *packet, int sending, uint8_t key[POTR_CRYPTO_KEY_SIZE],
                                      uint8_t *key_number_out);

    /**
 *  @brief          受信者が、グループ鍵で保護したパケットの認証の結果を記録します。
 *  @param[in,out]  ctx サービス。NULL は不可です。
 *  @param[in]      key_number パケットのグループ鍵の番号。
 *  @param[in]      authenticated 認証と再送攻撃の検査に合格した場合は非 0、認証タグが一致しなかった場合は 0。
 *  @note           合格したパケットが次の鍵で保護されている場合は、鍵を替えます。
 *                  不合格の場合は、その鍵の認証の失敗を数えます。内部で certificate_mutex を取得します。
 */
    void potr_internal_certificate_note_group_key(potr_context *ctx, uint8_t key_number, int authenticated);

    /**
 *  @brief          認証の失敗が続き、いまのグループ鍵での受信を止めたことを、1 回だけ返します。
 *  @param[in,out]  ctx サービス。NULL は不可です。
 *  @return         止めた後の最初の呼び出しは 1、それ以外は 0。真偽を返すため、共通結果コードの適用対象外。
 *  @note           内部で certificate_mutex を取得します。
 */
    int potr_internal_certificate_take_group_key_stop(potr_context *ctx);

    /**
 *  @brief          一対多の送信者から 1 つの受信者へ、返信を待っているグループ鍵を送ります。
 *  @param[in,out]  ctx サービス。NULL は不可です。
 *  @param[in,out]  state 鍵を確立した受信者の状態。NULL は不可です。key_number_waiting が指す鍵を送り、key_send_at を次の時刻に進めます。
 *  @param[in]      now 現在の単調時刻。
 *  @note           呼び出し側が certificate_mutex と callback_mutex を保持します。
 *                  失敗は診断ログに残し、次の時刻に送り直します。
 */
    void potr_internal_certificate_send_group_key_locked(potr_context *ctx, potr_internal_certificate_state *state,
                                                         cplat_monotonic_time now);

    struct potr_internal_peer_context;

    /**
 *  @brief          GROUP ピアに対応する方向別の元の秘密をコピーします。
 *  @param[in,out]  ctx     サービス。NULL は不可です。
 *  @param[in]      peer    対象ピア。NULL は不可です。
 *  @param[in]      sending 送信方向なら非 0。
 *  @param[out]     key     呼び出し側が使用後に消去する鍵。NULL は不可です。
 *  @return         確立済みなら POTR_OK、未確立なら POTR_ERR_DISCONNECTED、引数不正は POTR_ERR_INVALID_ARGUMENT。
 *  @note           呼び出し側が peers_mutex を保持します。内部で certificate_mutex を取得します。
 */
    int potr_internal_certificate_key_for_peer(potr_context *ctx, const struct potr_internal_peer_context *peer,
                                               int sending, uint8_t key[POTR_CRYPTO_KEY_SIZE]);

    /**
 *  @brief          TCP の最初の経路で TLS を完了させます。後続経路は確立済みの鍵を共用します。
 *  @param[in,out]  ctx サービス。NULL は不可です。
 *  @param[in]      socket 登録済みの接続ソケット。
 *  @param[in]      watch `socket` の登録オブジェクト。TCP 認証では NULL は不可です。
 *  @param[in]      cancel 接続管理用の解除オブジェクト。NULL 可。
 *  @param[in]      path_idx 認証に使う接続の経路の番号。通信記録に使います。
 *  @param[in]      first 先読みした HANDSHAKE。クライアントは NULL。
 *  @param[in]      first_wire `first` を解析した通信時の表現の先頭。通信記録に使います。`first` が NULL の場合は NULL。
 *  @return         成功は POTR_OK、認証・形式不正は POTR_ERR_PROTOCOL、解除は POTR_ERR_CANCELED、
 *                  期限切れは POTR_ERR_TIMEOUT、EOF は POTR_ERR_EOF、通信失敗は POTR_ERR_IO。
 *                  NULL のサービスは POTR_ERR_INVALID_ARGUMENT。
 *  @note           接続を公開する前に tcp_recv_mutex の下で呼びます。
 *                  サーバーは session_establish_mutex も保持します。\n
 *                  相手との通信の間は certificate_mutex を保持しません。確立した後に certificate_mutex を取得し、
 *                  ctx の certificate へ状態を移します。失敗した場合は、ctx の certificate を変えません。
 */
    int potr_internal_certificate_connect(potr_context *ctx, cplat_socket socket, cplat_socket_watch *watch,
                                          cplat_socket_wait_cancel *cancel, int path_idx, const potr_packet *first,
                                          const uint8_t *first_wire);
#ifdef __cplusplus
}
#endif
#endif
