/**
 *******************************************************************************
 *  @file           porter_const.h
 *  @brief          porter ライブラリで使用する定数を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *  @hideincludedbygraph
 *
 *******************************************************************************
 */

/*
 * このヘッダーは多数のソース ファイルから参照されるため、
 * @hideincludedbygraph によって "Included by" グラフを無効にする。
 */

#ifndef PORTER_CONST_H
#define PORTER_CONST_H

#include <assert.h>
#include <stdint.h>

/** @defgroup POTR_SEND_FLAG 送信オプション フラグ (potr_service_send の flags 引数)
 *  @ingroup        PORTER_PUBLIC_API
 *  `potr_service_send()` の `flags` 引数に論理和で組み合わせて指定するビット フラグです。\n
 *  0 を指定すると非圧縮・非ブロッキング送信になります。
 */

/**
 *  @ingroup        POTR_SEND_FLAG
 *  @{
 */
#define POTR_SEND_COMPRESS \
    0x0001U /**< メッセージを圧縮して送信します。圧縮後のサイズが元のサイズ以上の場合は自動的に非圧縮で送信します。 */
#define POTR_SEND_BLOCKING 0x0002U /**< ブロッキング送信を行います。0 を指定すると非ブロッキング送信を行います。 */
/** @} */

/** @defgroup POTR_OUTER_FLAG 外側パケット フラグ (potr_packet.flags)
 *  @ingroup        PORTER_PUBLIC_API
 *  UDP で送受信される外側パケット (potr_packet) の flags フィールドに設定するフラグです。\n
 *  ペイロード エレメントのフラグ (@ref POTR_ELEM_FLAG) とは独立したビット空間で管理します。
 */

/**
 *  @ingroup        POTR_OUTER_FLAG
 *  @{
 */
#define POTR_FLAG_DATA 0x0001U /**< データ パケット (パック コンテナー) であることを示すフラグ。常に設定される。 */
#define POTR_FLAG_NACK \
    0x0002U /**< 再送要求パケットであることを示すフラグ。ack_num に、欠けている最初の番号を格納します。ペイロードは 44 [byte] で、要求する側が相手のセッションから受け入れた最大の送出番号 (96 ビット、ネットワーク バイト オーダー) と、欠けた番号の 256 ビットのビット列。ビット列の k 番目 (先頭のバイトの最下位ビットが 0 番目) が 1 なら、ack_num + k の番号を求めます。 */
#define POTR_FLAG_PING \
    0x0004U /**< ヘルス チェック パケットであることを示すフラグ。seq_num に次に使う番号、再送を行う UDP の通信種別では ack_num に送出する側の window_size を格納します。ペイロードには POTR_MAX_PATH バイトのパス受信状態 (POTR_PING_STATE_*) を格納します。 */
#define POTR_FLAG_REJECT \
    0x0008U /**< 再送不能通知パケットであることを示すフラグ。ack_num に再送不能な番号を格納します。ペイロードは 20 [byte] で、再送を求めた相手のセッション識別子。 */
#define POTR_FLAG_FIN \
    0x0010U /**< 正常終了通知パケットであることを示すフラグ。送信者が potr_service_close 時に送出し、受信者は即座に DISCONNECTED へ遷移します。unicast_bidir と unicast_bidir_n1 では、seq_num に次に受け取る番号 (途中のデータを利用者へ渡せなかったことがあれば、最初に渡せなかった番号) を格納します。ペイロードなし。 */
#define POTR_FLAG_ENCRYPTED \
    0x0020U /**< AES-256-GCM 認証タグが付与されていることを示す外側パケット フラグ。\n
                                       *   POTR_FLAG_DATA と組み合わせる場合: [ヘッダー][暗号文: packed_size B][GCM 認証タグ: 16B]。\n
                                       *   POTR_FLAG_PING と組み合わせる場合: [ヘッダー][暗号文: POTR_MAX_PATH B][GCM 認証タグ: 16B]。\n
                                       *   POTR_FLAG_NACK と組み合わせる場合: [ヘッダー][暗号文: 44B][GCM 認証タグ: 16B]。\n
                                       *   POTR_FLAG_REJECT と組み合わせる場合: [ヘッダー][暗号文: 20B][GCM 認証タグ: 16B]。\n
                                       *   その他 (FIN/FIN_ACK): ペイロードなし (平文 0B) の GCM 認証タグのみ (16B)。\n
                                       *   いずれの場合も 96 [byte] のヘッダー全体が AAD として認証されます。\n
                                       *   Nonce (12B) = session_id (4B NBO) + tx_counter (8B NBO)。\n
                                       *   経路ごとの複製、再送と制御パケットも送出ごとに送出番号を採番します。 */
#define POTR_FLAG_FIN_TARGET_VALID \
    0x0040U /**< FIN の ack_num が有効な受信完了目標 next_seq を表すことを示すフラグ。未設定時の FIN は no-data FIN として扱い、ack_num は無視します。 */
#define POTR_FLAG_FIN_ACK \
    0x0080U /**< FIN 処理完了応答パケットであることを示すフラグ。ack_num に完了した fin_target_seq を格納します。 */
#define POTR_FLAG_REPORT \
    0x0100U /**< 受信報告パケット。受信者自身のセッション識別子を使い、seq_num は許可数の上限 (1 以上 = ack_num に送出上限がある、0 = ない)、ack_num は送出上限 (seq_num が 0 の場合は 0)。ペイロードは POTR_MAX_PATH バイトの経路受信状態 (POTR_PING_STATE_*)。暗号化有効時は PING と同じ方式で保護します。 */
#define POTR_FLAG_HANDSHAKE \
    0x0200U /**< 相互認証と鍵確立のための TLS / DTLS ハンドシェイクのバイト列をペイロードに格納するパケット。封緘は鍵なしの平文です。 */
#define POTR_FLAG_KEY \
    0x0400U /**< 一対多通信のグループ鍵を配布するパケット。受信者の証明書を検証した後、受信者用の鍵でグループ鍵を暗号化して送ります。 */
#define POTR_FLAG_FLOW_CONTROL \
    0x0800U /**< フロー制御パケット。送出する側自身のセッション識別子を使います。状態が抑制の要求 (1) と解除 (2) の場合、ペイロードは 6 [byte] で、1 [byte] の状態 (POTR_FLOW_CONTROL_STATE_*)、4 [byte] の送出上限 (ネットワーク バイト オーダー)、1 [byte] の理由 (POTR_FLOW_CONTROL_REASON_*)。再送を行う UDP の通信種別では、送出上限を載せる場合、seq_num は次に受け取る番号、ack_num は受け取り始めの番号。状態が上限なし (5) の場合、TCP だけが使い、ペイロードは 5 [byte] で、1 [byte] の状態と 4 [byte] の 0。状態が問い合わせ (4) の場合、seq_num は次に使う番号、ack_num は送出する側の window_size。ペイロードは 1 [byte] の状態のみで、multicast と broadcast では、その後に 1 [byte] の受信者の数と、受信者の数だけの 20 [byte] のセッション識別子が続きます。ここに示した場合を除き、seq_num と ack_num は 0。暗号化有効時は、同じ向きの受信報告または PING と同じ方式で保護します。 */
#define POTR_FLAG_SEND_LIMIT \
    0x1000U /**< DATA パケットの ack_num に送出上限を載せていることを示すフラグ。unicast_bidir と unicast_bidir_n1 で送出上限を使う側が設定します。未設定時の DATA の ack_num は、再送を行う UDP の通信種別では送出する側の window_size、それ以外では 0 です。 */
#define POTR_FLAG_KEY_ACK \
    0x2000U /**< グループ鍵を受け取ったことを知らせるパケット。一対多の受信者が、受け取った鍵の番号を、送信者との個別の鍵で暗号化して返します。 */

/** @} */

/** @defgroup POTR_ELEM_FLAG ペイロード エレメント フラグ (パック コンテナー内エレメント ヘッダー.flags)
 *  @ingroup        PORTER_PUBLIC_API
 *  POTR_FLAG_DATA パケットのペイロード内に格納されるペイロード エレメントのヘッダー flags フィールドに設定するフラグです。\n
 *  圧縮・フラグメント化はメッセージ単位で行われ、ペイロード エレメント単位で管理します。\n
 *  外側パケットのフラグ (@ref POTR_OUTER_FLAG) には設定しません。
 */

/**
 *  @ingroup        POTR_ELEM_FLAG
 *  @{
 */
#define POTR_FLAG_MORE_FRAG \
    0x0001U /**< 後続フラグメントが存在することを示すペイロード エレメント フラグ。メッセージが複数ペイロード エレメントに分割された場合、最終フラグメント以外に設定します。 */
#define POTR_FLAG_COMPRESSED \
    0x0002U /**< ペイロードが圧縮されていることを示すペイロード エレメント フラグ。圧縮はメッセージ単位で行い、全フラグメントのペイロード エレメントに設定します。先頭 8 [byte] が元サイズ (NBO)、続くデータが raw DEFLATE。 */
#define POTR_FLAG_CONTINUATION \
    0x0004U /**< 前のフラグメントの続きであることを示すペイロード エレメント フラグ。メッセージが複数ペイロード エレメントに分割された場合、2 つ目以降のフラグメントに設定します。受信側は、先頭のフラグメントを受け取っていない状態で受け取った続きのフラグメントを破棄します。 */
/** @} */

/** @defgroup POTR_PROTOCOL プロトコル定数
 *  @ingroup        PORTER_PUBLIC_API
 */

/**
 *  @ingroup        POTR_PROTOCOL
 *  @{
 */
#define POTR_PROTOCOL_VERSION         8U      /**< 現行の porter ワイヤー プロトコル バージョン。 */
#define POTR_TIME_STATE_TX_UTC_VALID  0x0001U /**< 送出 UTC 時刻が有効です。 */
#define POTR_TIME_STATE_ELAPSED_VALID 0x0002U /**< セッション開始からの経過時間が有効です。 */
/** @} */

/** @defgroup POTR_DEFAULT デフォルト値
 *  @ingroup        PORTER_PUBLIC_API
 */

/**
 *  @ingroup        POTR_DEFAULT
 *  @{
 */
#define POTR_DEFAULT_WINDOW_SIZE  256U  /**< デフォルト ウィンドウ サイズ (パケット数)。 */
#define POTR_DEFAULT_MAX_PAYLOAD  1376U /**< デフォルト最大ペイロード長 [byte]。 */
#define POTR_DEFAULT_TTL          1U    /**< デフォルト マルチキャスト TTL。 */
#define POTR_DEFAULT_PACK_WAIT_MS 0U    /**< デフォルト パッキング待ち時間 [ms]。時間幅 0 は即時送信。 */
#define POTR_DEFAULT_RECONNECT_INTERVAL_MS \
    5000U /**< SENDER 自動再接続間隔のデフォルト [ms]。TCP 通信種別 (POTR_TYPE_TCP / POTR_TYPE_TCP_BIDIR) のみ有効。 */
#define POTR_DEFAULT_CONNECT_TIMEOUT_MS \
    10000U /**< SENDER TCP 接続タイムアウトのデフォルト [ms]。OS の既定動作は POTR_TIME_CONTROL_OS_DEFAULT で指定します。TCP 通信種別のみ有効。 */
#define POTR_DEFAULT_UDP_HEALTH_INTERVAL_MS \
    3000U /**< UDP 通信種別に適用する既定ヘルス チェック送信間隔 [ms]。無効は POTR_TIME_CONTROL_DISABLED で指定します。 */
#define POTR_DEFAULT_UDP_HEALTH_TIMEOUT_MS \
    10000U /**< UDP 通信種別に適用する既定ヘルス チェック タイムアウト [ms]。無効は POTR_TIME_CONTROL_DISABLED で指定します。 */
#define POTR_DEFAULT_TCP_HEALTH_INTERVAL_MS \
    10000U /**< TCP 通信種別に適用する既定ヘルス チェック送信間隔 [ms]。無効は POTR_TIME_CONTROL_DISABLED で指定します。 */
#define POTR_DEFAULT_TCP_HEALTH_TIMEOUT_MS \
    31000U /**< TCP 通信種別に適用する既定ヘルス チェック タイムアウト [ms]。無効は POTR_TIME_CONTROL_DISABLED で指定します。 */
#define POTR_DEFAULT_CLOSE_TIMEOUT_MS \
    5000U /**< TCP と、再送を行う UDP の通信種別に適用する close 完了待機タイムアウト [ms]。時間幅 0 は各待機を即座に打ち切ります。 */
#define POTR_DEFAULT_RAW_REORDER_TIMEOUT_MS \
    10U /**< RAW の通信種別で reorder_timeout を省略した場合に、欠番を待つ時間 [ms]。ほかの通信種別は待ちません。 */
#define POTR_TCP_FIRST_PKT_TIMEOUT_SCALE \
    3U /**< TCP 先読みパケット タイムアウトの係数。tcp_health_timeout にこの値を乗じて先読みタイムアウトを算出します。 */
#define POTR_DEFAULT_TCP_FIRST_PKT_TIMEOUT_MS \
    30000U /**< TCP 先読みパケット タイムアウトの既定値 [ms]。tcp_health_timeout が disabled の場合に使用します。 */
#define POTR_DEFAULT_GROUP_KEY_RENEW_INTERVAL_MS \
    3600000U /**< 証明書方式の一対多の送信者が、グループ鍵を替える周期の既定値 [ms] (1 時間)。周期の処理を止める場合は POTR_TIME_CONTROL_DISABLED で指定します。 */
#define POTR_DEFAULT_UDP_RECEIVE_BUFFER_SIZE \
    4194304U /**< UDP ソケットを開くときに OS へ要求する受信バッファーの大きさの既定値 [byte] (4 MiB)。 */
/** @} */

/** @defgroup POTR_CRYPTO 暗号化定数 (AES-256-GCM)
 *  @ingroup        PORTER_PUBLIC_API
 *  POTR_FLAG_ENCRYPTED が設定されたパケットの暗号化・復号に使用する定数です。
 */

/**
 *  @ingroup        POTR_CRYPTO
 *  @{
 */
#define POTR_CRYPTO_KEY_SIZE \
    32U /**< AES-256-GCM 鍵サイズ [byte]。設定ファイルの encrypt_key に 64 文字 hex で指定します。 */
#define POTR_CRYPTO_NONCE_SIZE \
    12U /**< AES-256-GCM ノンス サイズ [byte]。session_id (4B NBO) + tx_counter (8B NBO) で構成し、96 [byte] のヘッダー全体を AAD に使用します。 */
#define POTR_CRYPTO_TAG_SIZE 16U /**< AES-256-GCM 認証タグ サイズ [byte]。暗号文の直後に付加します。 */
#define POTR_KEY_GENERATION_SHIFT \
    23U /**< 鍵の世代を求める右シフト量 (2^23 = 8,388,608 パケットごとに世代を進めます)。 */
#define POTR_AUTH_FAIL_LIMIT_BASE \
    (UINT64_C(1) \
     << 52) /**< 認証失敗の停止基準の基本値 (2^52)。同じ元の秘密を共有する局数 (2 のべきへ切り上げ) で割ります。 */
#define POTR_AUTH_FAIL_LIMIT_MIN \
    (UINT64_C(1) << 36) /**< 局数で割った後の認証失敗の停止基準の下限 (2^36)。下回る設定はエラーです。 */
#define POTR_AUTH_FAIL_MAX_STATIONS (UINT64_C(1) << 16) /**< 同じ元の秘密を持ちうる局数の上限 (2^16 = 65,536)。 */
/** @} */

/** @defgroup POTR_LIMIT 上限値・デフォルト値
 *  @ingroup        PORTER_PUBLIC_API
 */

/**
 *  @ingroup        POTR_LIMIT
 *  @{
 */
#define POTR_ADDR_SIZE 64U /**< アドレス文字列の最大長 (バイト、終端 NUL を含む)。 */
#define POTR_UDP_MAX_DATAGRAM_PAYLOAD \
    65507U                               /**< IPv4 UDP データグラムの最大ペイロード長 [byte]。65535 - IP20 - UDP8。 */
#define POTR_PACKET_HEADER_WIRE_SIZE 96U /**< 外側パケットのワイヤー ヘッダー長 [byte]。 */
#define POTR_MAX_PAYLOAD \
    (POTR_UDP_MAX_DATAGRAM_PAYLOAD - \
     POTR_PACKET_HEADER_WIRE_SIZE) /**< ペイロードの最大長 [byte]。max_payload 設定値の検査上限。 */
#define POTR_MAX_WINDOW_SIZE \
    256U /**< ウィンドウ サイズの最大値 (パケット数)。window_size 設定値のバリデーション上限として使用します。 */
#define POTR_MAX_SERVICES \
    64U /**< potr_config_list_service_ids() の初期バッファー容量。サービス数がこれを超えた場合は拡張します。 */
#define POTR_MAX_MESSAGE_SIZE \
    65535U /**< 1 回の potr_service_send で送信できる長さと、受信して利用側へ渡す長さの上限 [byte] のデフォルト値。設定ファイルの max_message_size で変更可能。推奨する最小値は 1376 (POTR_DEFAULT_MAX_PAYLOAD) です。フラグメント化により max_payload を超えるメッセージも送受信できます。 */
#define POTR_SEND_QUEUE_DEPTH \
    1024U /**< 非同期送信キューの最大エントリ数のデフォルト値。設定ファイルの send_queue_depth で変更可能。メッセージがフラグメント化される場合、1 メッセージが複数エントリを占有します。 */
#define POTR_PAYLOAD_ELEM_HDR_SIZE \
    6U /**< パック コンテナー内ペイロード エレメントのヘッダー サイズ [byte]。flags (2): POTR_FLAG_MORE_FRAG / POTR_FLAG_COMPRESSED / POTR_FLAG_CONTINUATION を格納 + payload_size (4): uint32_t (NBO)。通番は外側パケットで管理するためペイロード エレメントには含まない。 */
#define POTR_MAX_PATH       8U /**< マルチパスの最大パス数。 */
#define POTR_MAX_PATH_GROUP 4U /**< 経路の優先グループ番号の最大値。番号が小さいほど優先度が高い。 */
/** @} */

/** @defgroup POTR_PING_STATE PING 受信状態 (PING ペイロードの各パス フィールド値)
 *  @ingroup        PORTER_PUBLIC_API
 *  PING パケットのペイロードに格納するパスごとの PING 受信状態です。\n
 *  双方向 PING 形態 (UNICAST_BIDIR / UNICAST_BIDIR_N1 / TCP / TCP_BIDIR) では実際の状態を格納します。\n
 *  片方向 PING 形態 (UNICAST / MULTICAST / BROADCAST / RAW 系) では常に UNDEFINED を格納します。
 */

/**
 *  @ingroup        POTR_PING_STATE
 *  @{
 */
/**
 *  @brief          PING 受信状態です。
 *
 *  PING と受信報告のペイロードでは 1 [byte] で表します。
 *  ペイロードと atomic の格納先は uint8_t とします。
 */
typedef enum potr_ping_state
{
    POTR_PING_STATE_UNDEFINED =
        0,                       /**< 不定: 片方向のため PING を受信しない、またはまだ一度も PING を受信していない。 */
    POTR_PING_STATE_NORMAL = 1,  /**< 正常: 定周期で PING を受信中。 */
    POTR_PING_STATE_ABNORMAL = 2 /**< 異常: PING タイムアウト (途絶)。 */
} potr_ping_state;
static_assert(sizeof(potr_ping_state) == sizeof(int), "potr_ping_state must be int-sized");

/** @} */

/** @defgroup POTR_SEND_RATE 送信の速さの制限
 *  @ingroup        PORTER_PUBLIC_API
 *  サービスごとに、送信の速度と一度に送れる量の上限を設定する機能の定数です。
 */

/**
 *  @ingroup        POTR_SEND_RATE
 *  @{
 */
#define POTR_SEND_RATE_UNLIMITED \
    UINT64_MAX /**< 「制限しない」を表す専用の値。サービス定義の send_rate_limit に指定でき、グローバル設定の上限を、そのサービスだけ外します。グローバル設定には指定できません (0 が「制限しない」です)。設定ファイルでは -1 と記載します。 */
/** @} */

/** @defgroup POTR_FLOW_CONTROL フロー制御
 *  @ingroup        PORTER_PUBLIC_API
 *  受信側の通知キューの占有量に基づいて、送信側が新しい DATA の送出を止める仕組みの定数です。\n
 *  対象は UNICAST / MULTICAST / BROADCAST / UNICAST_BIDIR / UNICAST_BIDIR_N1 / TCP / TCP_BIDIR です。\n
 *  OS の受信バッファーに基づく送出上限は、UNICAST / MULTICAST / BROADCAST / UNICAST_BIDIR / UNICAST_BIDIR_N1 の
 *  受信側で、容量の設定によらず働きます。
 *  RAW 系の通信種別では、フロー制御を行いません。グローバル設定の値と、サービス定義の構造体に直接指定した値は使いません。
 *  設定ファイルのサービスの項目にフロー制御の設定を書くと、設定エラーになります。
 */

/**
 *  @ingroup        POTR_FLOW_CONTROL
 *  @{
 */
/**
 *  @brief          フロー制御パケットの状態です。
 *
 *  フロー制御パケットのペイロードでは 1 [byte] で表します。
 *  ペイロードと atomic の格納先は uint8_t とします。
 */
typedef enum potr_flow_control_state
{
    POTR_FLOW_CONTROL_STATE_SUPPRESS = 1, /**< フロー制御パケットの状態: 抑制の要求。 */
    POTR_FLOW_CONTROL_STATE_RESUME = 2,   /**< フロー制御パケットの状態: 解除。 */
    POTR_FLOW_CONTROL_STATE_QUERY =
        4, /**< フロー制御パケットの状態: 問い合わせ。送信側が受信側へ、現在の状態と送出上限の送出を求めます。 */
    POTR_FLOW_CONTROL_STATE_UNLIMITED =
        5 /**< フロー制御パケットの状態: 上限なし。TCP で、送出上限を使わない受信側が送信側へ知らせます。 */
} potr_flow_control_state;
static_assert(sizeof(potr_flow_control_state) == sizeof(int), "potr_flow_control_state must be int-sized");

/*
 * 抑制の要求 (POTR_FLOW_CONTROL_STATE_SUPPRESS) と解除 (POTR_FLOW_CONTROL_STATE_RESUME) に付ける理由のビット。
 * ここにないビットを立てたパケットは破棄する。理由を増やす場合は、POTR_PROTOCOL_VERSION を上げる。
 */
#define POTR_FLOW_CONTROL_REASON_CAPACITY 0x01U /**< 抑制の理由: 容量。通知キューの占有量に基づく抑制です。 */
#define POTR_FLOW_CONTROL_REASON_TRACE    0x02U /**< 抑制の理由: 通信記録。未出力の記録の量に基づく抑制です。 */
#define POTR_FLOW_CONTROL_REASON_SKIPPED \
    0x08U /**< いまの送信者のセッションで、途中のデータを利用者へ渡せなかったことがあることを示す印。再送を行う UDP の通信種別だけが使います。抑制の理由ではありません。 */
#define POTR_FLOW_CONTROL_REASON_PENDING \
    0x10U /**< 処理待ちのデータ (コールバックから復帰していないデータ) があることを示す印。再送を行う UDP の通信種別で、通知キューの容量を設定した受信側だけが使います。抑制の理由ではありません。 */
#define POTR_FLOW_CONTROL_REASON_NO_SEND_LIMIT \
    0x80U /**< 送出上限を運ばないことを示す印。送出上限の欄は 0 です。送信側は、保持している送出上限を変えません。 */

#define POTR_FLOW_CONTROL_DISABLED \
    0xFFFFFFFFU /**< 「無効」を表す専用の値。サービス定義の flow_control_capacity と、グローバル設定とサービス定義の flow_control_excluded_receiver_count、flow_control_excluded_receiver_percent、flow_control_receive_buffer_percent、udp_receive_buffer_size に指定できます。設定ファイルでは -1 と記載します。 */
#define POTR_DEFAULT_FLOW_CONTROL_CAPACITY 0U /**< 通知キューの容量のデフォルト [byte]。0 = フロー制御は無効。 */
#define POTR_DEFAULT_FLOW_CONTROL_SUPPRESS_PERCENT    80U   /**< 抑制を要求するしきい値のデフォルト [%]。 */
#define POTR_DEFAULT_FLOW_CONTROL_RESUME_PERCENT      50U   /**< 解除するしきい値のデフォルト [%]。 */
#define POTR_DEFAULT_FLOW_CONTROL_REQUEST_INTERVAL_MS 200U  /**< 抑制の要求の再送周期のデフォルト [ms]。 */
#define POTR_DEFAULT_FLOW_CONTROL_REQUEST_LIFETIME_MS 1000U /**< 抑制の要求の有効期限のデフォルト [ms]。 */
#define POTR_DEFAULT_FLOW_CONTROL_EXCLUDED_RECEIVER_COUNT \
    1U /**< 1 対 N の送信側および N:1 サーバーが除外または切断する数の上限のデフォルト [台]。 */
#define POTR_DEFAULT_FLOW_CONTROL_EXCLUDED_RECEIVER_PERCENT \
    10U /**< 1 対 N の送信側および N:1 サーバーが除外または切断する数の上限のデフォルト [%]。 */
#define POTR_DEFAULT_FLOW_CONTROL_GRACE_MS 200U /**< 遅い相手が全体を止めてよい猶予時間のデフォルト [ms]。 */
#define POTR_DEFAULT_FLOW_CONTROL_RECEIVE_BUFFER_PERCENT \
    100U /**< OS の受信バッファーの大きさのうち、受信バッファーの幅の計算に使う割合のデフォルト [%]。 */
/** @} */

#endif /* PORTER_CONST_H */
