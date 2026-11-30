/**
 *******************************************************************************
 *  @file           porter_type.h
 *  @brief          porter ライブラリで使用する型を定義します。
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

#ifndef PORTER_TYPE_H
#define PORTER_TYPE_H

#include <stddef.h>
#include <stdint.h>

#include <porter/porter_const.h>

/**
 *  @ingroup        PORTER_PUBLIC_API
 *  @{
 */

/**
 *  @brief          通信種別。
 *
 *  サービス定義の通信方式を表します。
 * 
 *  - POTR_TYPE_UNICAST_RAW, POTR_TYPE_MULTICAST_RAW, POTR_TYPE_BROADCAST_RAW\n
 *    RAW モード (再送なし、ベスト エフォート)。\n
 *    受信ウィンドウによる順序整列とセッション管理は有効。\n
 *    ギャップ検出時は NACK の代わりに POTR_EVENT_DISCONNECTED を発行します。\n
 *    通番は AES ノンス用にインクリメントするが、再送制御には使用しない。\n
 *    potr_service_send は常にブロッキング送信。マルチパス対応。\n
 *    PING ヘルス チェックは health_interval_ms / health_timeout_ms の設定に従う。
 * 
 *  - POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST\n
 *    再送制御あり UDP モード。\n
 *    NACK / 再送・スライディング ウィンドウによる信頼性・順序保証。\n
 *    ギャップ検出時は RECEIVER が SENDER に NACK を送信し再送を要求します。\n
 *    再送不可能な場合は REJECT を送出し POTR_EVENT_DISCONNECTED を発行します。\n
 *    potr_service_send は送信ウィンドウに空きがある場合は非同期、満杯の場合はブロッキング。\n
 * 
 *  - POTR_TYPE_UNICAST_BIDIR\n
 *    双方向 1:1 通信 (UDP ユニキャスト)。\n
 *    SENDER / RECEIVER ともに送受信・NACK・ヘルス チェックを独立して行います。\n
 *    両端それぞれが src_addr:src_port で bind し、相手の dst_addr:dst_port へ送信します。\n
 *    src_port = 0 を指定すると SENDER はエフェメラル ポートで bind し、\n
 *    RECEIVER は最初のパケット受信時に SENDER のポートを動的学習して返信します。\n
 *    src_addr を省略した場合:\n
 *      SENDER  : INADDR_ANY で bind し、OS がルーティングに基づきアダプターを自動選択します。\n
 *      RECEIVER: 最初の受信パケットから SENDER のアドレスを動的学習する (1:1 通信を維持)。\n
 *    SENDER も callback が必須。
 * 
 *  - POTR_TYPE_UNICAST_BIDIR_N1\n
 *    N:1 双方向通信 (UDP ユニキャスト)。\n
 *    サーバー側は dst_addr:dst_port で bind し、複数クライアントを同時に受け入れる。\n
 *    クライアントは POTR_TYPE_UNICAST_BIDIR (1:1) として接続します。\n
 *    max_peers で最大同時接続数を制御 (省略時: 1024)。\n
 *    src_addr は不要。src_port 指定でポート フィルター付き N:1 になります。
 * 
 *  - POTR_TYPE_TCP, POTR_TYPE_TCP_BIDIR\n
 *    TCP ユニキャスト通信。\n
 *    TCP 3way handshake による接続確立。SENDER が connect()、RECEIVER が accept()。\n
 *    NACK / 再送なし (TCP 自体が信頼性・順序を保証)。\n
 *    スライディング ウィンドウなし (TCP のフロー制御に委ねる)。\n
 *    SENDER 側は reconnect_interval_ms / connect_timeout_ms で再接続挙動を制御。\n
 *    接続切断時は POTR_EVENT_DISCONNECTED を発行します。
 * 
 */
typedef enum
{
    POTR_TYPE_UNICAST_RAW = 1,   /**< 1:1 通信 RAW モード (UDP ユニキャスト)。 */
    POTR_TYPE_MULTICAST_RAW = 2, /**< 1:N 通信 RAW モード (UDP マルチキャスト)。 */
    POTR_TYPE_BROADCAST_RAW = 3, /**< 1:N 通信 RAW モード (UDP ブロードキャスト)。 */

    POTR_TYPE_UNICAST = 4,   /**< 1:1 通信 (UDP ユニキャスト)。 */
    POTR_TYPE_MULTICAST = 5, /**< 1:N 通信 (UDP マルチキャスト)。 */
    POTR_TYPE_BROADCAST = 6, /**< 1:N 通信 (UDP ブロードキャスト)。 */

    POTR_TYPE_UNICAST_BIDIR = 7, /**< 双方向 1:1 通信 (UDP ユニキャスト)。 */

    POTR_TYPE_UNICAST_BIDIR_N1 = 8, /**< N:1 双方向通信 (UDP ユニキャスト)。 */

    POTR_TYPE_TCP = 9, /**< TCP ユニキャスト通信 (単方向: SENDER のみ potr_service_send 可)。 */

    POTR_TYPE_TCP_BIDIR = 10, /**< TCP 双方向通信 (両端が potr_service_send 可)。 */
} potr_type;

/**
 *  @brief          役割種別。
 *
 *  potr_service_open() の呼び出し元がデータを送信する役割か受信する役割かを明示します。
 */
typedef enum
{
    POTR_ROLE_SENDER = 1,   /**< 送信者。 */
    POTR_ROLE_RECEIVER = 2, /**< 受信者。 */
} potr_role;

/** @brief サービスの認証方式。0 初期化では事前共有鍵方式です。 */
typedef enum
{
    POTR_AUTH_PSK = 0, /**< encrypt_key を使用します。 */
    POTR_AUTH_CERT = 1 /**< 証明書による相互認証と方向別の鍵を使用します。 */
} potr_auth;

/**
 *  @brief          サービス定義。
 *
 *  設定ファイルの services オブジェクトから読み込まれるサービス設定です。
 *
 *  通信種別によって有効なフィールドが異なります。
 */
typedef struct potr_service_def
{
    int64_t service_id; /**< サービス ID。 */
    potr_type type;     /**< 通信種別。 */

    /* POTR_TYPE_UNICAST */
    uint16_t
        dst_port; /**< 宛先ポート番号。サービスの識別子。受信者の bind ポート / 送信者の送信先ポート。(全通信種別で必須) */

    /* 送信元ポート */
    uint16_t
        src_port; /**< 送信者の送信元 bind ポート番号。0 = OS 自動選定。証明書方式の片方向送信者では 0 以外が必須。(そのほかは全通信種別で省略可) */

    /* POTR_TYPE_MULTICAST / POTR_TYPE_MULTICAST_RAW */
    uint8_t
        ttl; /**< マルチキャスト送信役の TTL (1〜255)。multicast / multicast_raw で使用します。設定ファイルで省略した場合および構造体で 0 を指定した場合は実効値 1 として扱います。受信役では設定共有のため有効な値を受け付けますが、ソケットには設定しません。ほかの種別の設定ファイルに指定した場合は POTR_ERR_INVALID_CONFIG です。 */
    uint8_t _pad[3]; /**< パディング (pack_wait_ms を 4 [byte] 境界に揃える)。 */
    uint32_t
        pack_wait_ms; /**< パッキング待ち時間 [ms]。最初の送信要求からこの時間だけ待ち合わせ、複数メッセージを 1 パケットにまとめる。0 = 即時送信 (パッキング待ちなし)。パケット容量が満杯になった場合はタイマーを無視して即時送信します。 */

    char multicast_group[POTR_MAX_ADDR_LEN]; /**< マルチキャスト グループ アドレス。(multicast のみ) */
    char broadcast_addr
        [POTR_MAX_ADDR_LEN]; /**< ブロードキャスト宛先アドレス。省略時は 255.255.255.255。(broadcast のみ) */

    /* マルチパス対応 (src_addr は全通信種別。dst_addr は unicast と、マルチキャスト受信側の参加 NIC) */
    char src_addr
        [POTR_MAX_PATH]
        [POTR_MAX_ADDR_LEN]; /**< 送信元アドレス [0]=src_addr1 〜 [7]=src_addr8。送信者は bind / 送信インターフェイス、受信者は送信元フィルター (全通信種別)。マルチキャストの送信者はグループ参加と IP_MULTICAST_IF、受信者は許可する送信元と NACK などの返送先。受信者は dst_addr を省略した経路の参加 NIC にも使う。 */
    char dst_addr
        [POTR_MAX_PATH]
        [POTR_MAX_ADDR_LEN]; /**< 宛先アドレス [0]=dst_addr1 〜 [7]=dst_addr8。unicast の送信者は送信先、受信者は bind アドレス。マルチキャストの受信者はグループ参加 NIC で、省略時は同じ番号の src_addr を使う。マルチキャストの送信者は使わない。 */

    uint8_t path_group
        [POTR_MAX_PATH]; /**< 各経路の優先グループ番号。1〜POTR_MAX_PATH_GROUP。設定ファイルでの省略時と直接指定時の 0 は 1 として扱います。 */
    uint32_t group_failback_ms; /**< 上位グループの回復判定時間 [ms]。0 = 実効 health_timeout_ms を使用。 */
    potr_auth
        auth; /**< 認証方式。0 初期化では POTR_AUTH_PSK。POTR_AUTH_CERT は暗号化を必須とし encrypt_key を使用しません。 */

    /* 暗号化設定 (AES-256-GCM) */
    uint8_t encrypt_key
        [POTR_CRYPTO_KEY_SIZE]; /**< AES-256-GCM 事前共有鍵 (32 [byte])。事前共有鍵方式で encrypt_enabled が非 0 の場合だけ使用します。 */
    int encrypt_enabled; /**< 事前共有鍵方式では非 0 のとき暗号化有効。証明書方式ではこの指定によらず暗号化を必須とします。 */

    /* N:1 モード設定 */
    uint32_t
        max_peers; /**< N:1 の最大同時接続ピア数、および片方向 UDP 送信者の受信報告・リプレイ管理数の上限。0 または省略時: 1024。 */

    /* サービス単位のヘルス チェック上書き (0 = グローバル値を使用) */
    uint32_t
        health_interval_ms; /**< グローバルの udp/tcp_health_interval_ms をサービス単位で上書きします。0 = グローバル値を使用。 */
    uint32_t
        health_timeout_ms; /**< グローバルの udp/tcp_health_timeout_ms をサービス単位で上書きします。0 = グローバル値を使用。 */

    /* TCP 固有フィールド (POTR_TYPE_TCP / POTR_TYPE_TCP_BIDIR 以外では無視) */
    uint32_t
        reconnect_interval_ms; /**< SENDER 自動再接続間隔 [ms]。0 = 再接続なし。デフォルト: POTR_DEFAULT_RECONNECT_INTERVAL_MS。 */
    uint32_t
        connect_timeout_ms; /**< SENDER TCP 接続タイムアウト [ms]。0 = OS デフォルト。デフォルト: POTR_DEFAULT_CONNECT_TIMEOUT_MS。 */
    /* フロー制御 (0 = グローバル値を使用。RAW 系の通信種別では無視) */
    uint32_t
        flow_control_capacity; /**< 通知キューの容量 [byte]。受信側が使用します。0 = グローバル値を使用。POTR_FLOW_CONTROL_DISABLED = このサービスではフロー制御を無効にします。 */
    uint32_t
        flow_control_suppress_percent; /**< 抑制を要求するしきい値 [%]。受信側が使用します。0 = グローバル値を使用。 */
    uint32_t flow_control_resume_percent; /**< 解除するしきい値 [%]。受信側が使用します。0 = グローバル値を使用。 */
    uint32_t
        flow_control_request_interval_ms; /**< 抑制の要求の再送周期 [ms]。受信側が使用します。0 = グローバル値を使用。 */
    uint32_t
        flow_control_request_lifetime_ms; /**< 抑制の要求の有効期限 [ms]。送信側が使用します。0 = グローバル値を使用。 */
    uint32_t
        flow_control_excluded_receiver_count; /**< 1 対 N の送信側および N:1 サーバーが除外または切断する数の上限 [台]。0 = グローバル値を使用。POTR_FLOW_CONTROL_DISABLED = 台数による上限を使いません。 */
    uint32_t
        flow_control_excluded_receiver_percent; /**< 1 対 N の送信側および N:1 サーバーが除外または切断する数の上限 [%]。0 = グローバル値を使用。POTR_FLOW_CONTROL_DISABLED = 割合による上限を使いません。 */
    uint32_t flow_control_grace_ms; /**< 遅い相手が全体を止めてよい猶予時間 [ms]。0 = グローバル値を使用。 */
    uint32_t
        flow_control_feedback_percent; /**< multicast と broadcast の送信側が監視対象から受けるフロー制御パケットの数の予算 (DATA 100 パケットあたりの数)。0 = グローバル値を使用。 */
    uint32_t
        flow_control_monitored_receiver_count; /**< multicast と broadcast の送信側が監視する受信者の台数の下限 [台]。0 = グローバル値を使用。POTR_FLOW_CONTROL_DISABLED = 下限なし (0) とします。 */
    uint32_t
        flow_control_receive_buffer_percent; /**< OS の受信バッファーの大きさのうち、受信バッファーの幅の計算に使う割合 [%]。受信側が使用します。0 = グローバル値を使用。POTR_FLOW_CONTROL_DISABLED = このサービスでは OS の受信バッファーに基づく送出上限を使いません。 */
    uint32_t
        udp_receive_buffer_size; /**< UDP ソケットを開くときに OS へ要求する受信バッファーの大きさ [byte]。0 = グローバル値を使用。POTR_FLOW_CONTROL_DISABLED = 要求しません。TCP 通信種別では無視します。 */
    /** @name 証明書の設定
     * ポインター、配列とその文字列は potr_service_open() の呼び出し中だけ参照します。
     * porter はこれらのポインターを保持しません。証明書などは open 時に読み込みます。
     * @{ */
    const char *cert_file;           /**< 自端の証明書 PEM。証明書方式では必須。 */
    const char *key_file;            /**< 自端の秘密鍵 PEM。証明書方式では必須。 */
    const char *ca_file;             /**< 信頼する CA の PEM。直接登録との少なくとも一方が必要。 */
    const char *crl_file;            /**< 複数の失効リストを格納できる PEM。NULL は省略。 */
    const char *const *pinned_certs; /**< 直接登録する相手の証明書 PEM のパス配列。 */
    size_t pinned_cert_count;        /**< 直接登録する証明書数。 */
    const char *const *peer_names;   /**< CA 検証で照合する SAN の DNS 名または URI の配列。 */
    size_t peer_name_count;          /**< 相手の名前の数。ca_file 指定時は 1 以上。 */
    /** @} */
} potr_service_def;

/**
 *  @brief          グローバル設定。
 *
 *  設定ファイルの global オブジェクトから読み込まれる共通プロトコル設定です。
 */
typedef struct potr_global_config
{
    uint16_t window_size; /**< スライディング ウィンドウ サイズ (パケット数)。 */
    uint16_t max_payload; /**< 最大ペイロード長 [byte]。 */
    uint32_t
        reorder_timeout_ms; /**< 受信ウィンドウ欠番検出後、NACK または切断を遅延する時間 [ms]。マルチパスや近距離 WAN での追い越し吸収用。0 = 即時 (デフォルト)。推奨値: LAN/マルチパス=10〜30 [ms]、遠距離 WAN=30〜100 [ms]。 */
    uint32_t
        max_message_size; /**< 1 回の potr_service_send で送信できる最大メッセージ長 [byte]。デフォルト: POTR_MAX_MESSAGE_SIZE。 */
    uint32_t send_queue_depth; /**< 非同期送信キューの最大エントリ数。デフォルト: POTR_SEND_QUEUE_DEPTH。 */
    uint32_t
        udp_health_interval_ms; /**< UDP 通信種別の既定 PING 送信間隔 [ms]。設定周期ごとに PING を送信します。0 = 無効。設定ファイル キー: udp_health_interval_ms。 */
    uint32_t
        udp_health_timeout_ms; /**< UDP 通信種別の既定 PING 応答待機タイムアウト [ms]。0 = 無効。設定ファイル キー: udp_health_timeout_ms。 */
    uint32_t
        tcp_health_interval_ms; /**< TCP 通信種別の既定 PING 送信間隔 [ms]。設定周期ごとに PING を送信します。0 = 無効。設定ファイル キー: tcp_health_interval_ms。 */
    uint32_t
        tcp_health_timeout_ms; /**< TCP 通信種別の既定 PING 応答待機タイムアウト [ms]。0 = 無効。設定ファイル キー: tcp_health_timeout_ms。 */
    uint32_t
        tcp_close_timeout_ms; /**< TCP 通信種別の close 完了待機タイムアウト [ms]。受付済み API の通信待機の回収、送信キューの排出、FIN の送信、FIN_ACK の待機で 1 つの絶対期限を共有します。0 = 待機を即座に打ち切ります (各段階の待機が期限超過となり、参照とスレッドの回収後に POTR_ERR_TIMEOUT を返します)。設定ファイル キー: tcp_close_timeout_ms。 */
    uint32_t
        flow_control_capacity; /**< 通知キューの容量 [byte]。受信側が使用します。0 = フロー制御は無効 (デフォルト)。設定ファイル キー: flow_control_capacity。 */
    uint32_t
        flow_control_suppress_percent; /**< 抑制を要求するしきい値 [%]。1〜100。デフォルト: POTR_DEFAULT_FLOW_CONTROL_SUPPRESS_PERCENT。 */
    uint32_t
        flow_control_resume_percent; /**< 解除するしきい値 [%]。1 以上、flow_control_suppress_percent 未満。デフォルト: POTR_DEFAULT_FLOW_CONTROL_RESUME_PERCENT。 */
    uint32_t
        flow_control_request_interval_ms; /**< 抑制の要求の再送周期 [ms]。1 以上。デフォルト: POTR_DEFAULT_FLOW_CONTROL_REQUEST_INTERVAL_MS。 */
    uint32_t
        flow_control_request_lifetime_ms; /**< 抑制の要求の有効期限 [ms]。flow_control_request_interval_ms より大きい値。デフォルト: POTR_DEFAULT_FLOW_CONTROL_REQUEST_LIFETIME_MS。 */
    uint32_t
        flow_control_excluded_receiver_count; /**< 1 対 N の送信側および N:1 サーバーが除外または切断する数の上限 [台]。0 = デフォルト (POTR_DEFAULT_FLOW_CONTROL_EXCLUDED_RECEIVER_COUNT) を使用。POTR_FLOW_CONTROL_DISABLED = 台数による上限を使いません。設定ファイル キー: flow_control_excluded_receiver_count。 */
    uint32_t
        flow_control_excluded_receiver_percent; /**< 1 対 N の送信側および N:1 サーバーが除外または切断する数の上限 [%]。1〜100。0 = デフォルト (POTR_DEFAULT_FLOW_CONTROL_EXCLUDED_RECEIVER_PERCENT) を使用。POTR_FLOW_CONTROL_DISABLED = 割合による上限を使いません。設定ファイル キー: flow_control_excluded_receiver_percent。 */
    uint32_t
        flow_control_grace_ms; /**< 遅い相手が全体を止めてよい猶予時間 [ms]。1 以上。0 = デフォルト (POTR_DEFAULT_FLOW_CONTROL_GRACE_MS) を使用。設定ファイル キー: flow_control_grace_ms。 */
    uint32_t
        flow_control_feedback_percent; /**< multicast と broadcast の送信側が監視対象から受けるフロー制御パケットの数の予算 (DATA 100 パケットあたりの数)。1〜100。0 = デフォルト (POTR_DEFAULT_FLOW_CONTROL_FEEDBACK_PERCENT) を使用。設定ファイル キー: flow_control_feedback_percent。 */
    uint32_t
        flow_control_monitored_receiver_count; /**< multicast と broadcast の送信側が監視する受信者の台数の下限 [台]。0〜POTR_FLOW_CONTROL_MONITORED_RECEIVER_MAX。0 = 下限なし。デフォルト: POTR_DEFAULT_FLOW_CONTROL_MONITORED_RECEIVER_COUNT。 */
    uint32_t
        flow_control_receive_buffer_percent; /**< OS の受信バッファーの大きさのうち、受信バッファーの幅の計算に使う割合 [%]。1〜100。受信側が使用します。0 = デフォルト (POTR_DEFAULT_FLOW_CONTROL_RECEIVE_BUFFER_PERCENT) を使用。POTR_FLOW_CONTROL_DISABLED = OS の受信バッファーに基づく送出上限を使いません。設定ファイル キー: flow_control_receive_buffer_percent。 */
    uint32_t
        udp_receive_buffer_size; /**< UDP ソケットを開くときに OS へ要求する受信バッファーの大きさ [byte]。0 = デフォルト (POTR_DEFAULT_UDP_RECEIVE_BUFFER_SIZE) を使用。POTR_FLOW_CONTROL_DISABLED = 要求しません。TCP 通信種別では無視します。設定ファイル キー: udp_receive_buffer_size。 */
    uint32_t _pad;               /**< パディング (構造体サイズを 8 [byte] の倍数に揃える)。 */
} potr_global_config;

/**
 *  @brief          ネットワーク送受信用パケット構造体。
 *
 *  UDP で送受信される物理パケットのレイアウトです。\n
 *  各フィールドはネットワーク バイト オーダー (ビッグ エンディアン) で格納します。\n
 *  ヘッダー固定長: offsetof(potr_packet, payload) = POTR_PACKET_HEADER_WIRE_SIZE [byte] (64 ビット環境)。\n
 *  payload フィールドはポインターであり、wire データとして直接 sendto に渡せません。\n
 *  送信時は内部の封緘処理がヘッダーとペイロードをワイヤーへ書き込みます。
 *
 *  ワイヤー フォーマット (バイト オフセット):
    @code
     0: service_id       (int64_t,  8 [byte])
     8: session_tv_sec   (int64_t,  8 [byte])
    16: session_id       (uint32_t, 4 [byte])
    20: session_tv_nsec  (int32_t,  4 [byte])
    24: seq_num          (uint32_t, 4 [byte])
    28: ack_num          (uint32_t, 4 [byte])
    32: flags            (uint16_t, 2 [byte])
    34: payload_len      (uint16_t, 2 [byte])
    36: protocol_version (uint32_t, 4 [byte])
    40: tx_counter       (uint64_t, 8 [byte])
    48: tx_tv_sec        (int64_t,  8 [byte])
    56: tx_tv_nsec       (int32_t,  4 [byte])
    60: reserved         (uint32_t, 4 [byte])
    64: tx_mono_ns       (uint64_t, 8 [byte])
    72: payload          (pointer)
    @endcode
 */
typedef struct potr_packet
{
    int64_t service_id;      /**< サービス識別子 (NBO)。受信時に照合します。 */
    int64_t session_tv_sec;  /**< セッション開始時刻 秒部 (NBO)。struct timespec の tv_sec 相当。 */
    uint32_t session_id;     /**< セッション識別子 (NBO)。potr_service_open 時に決定する乱数。 */
    int32_t session_tv_nsec; /**< セッション開始時刻 ナノ秒部 (NBO)。struct timespec の tv_nsec 相当。 */
    uint32_t seq_num;        /**< 通番。送信側が付与する連番 (NBO)。 */
    uint32_t
        ack_num;    /**< 再送要求番号 / 再送不能通番 (NBO)。NACK では要求通番、REJECT では再送不能通番を格納します。 */
    uint16_t flags; /**< パケット種別フラグ (POTR_FLAG_*) (NBO)。 */
    uint16_t payload_len;      /**< ペイロード長 [byte] (NBO)。 */
    uint32_t protocol_version; /**< プロトコル バージョン (NBO)。POTR_PROTOCOL_VERSION と照合します。 */
    uint64_t tx_counter;       /**< セッションごとの送出通番 (NBO)。 */
    int64_t tx_tv_sec;         /**< 送出時の実時刻の POSIX 秒部 (NBO)。取得失敗時は 0。 */
    int32_t tx_tv_nsec;        /**< 送出時の実時刻のナノ秒部 (NBO)。0〜999999999。取得失敗時は -1。 */
    uint32_t reserved;         /**< 予約領域 (NBO)。送信時は 0、受信時は値を無視します。 */
    uint64_t tx_mono_ns; /**< セッション開始からの経過時間 [ns] (NBO)。時計または起点の取得失敗時は UINT64_MAX。 */
    const uint8_t *
        payload; /**< ペイロード データへのポインター (読み取り専用)。ウィンドウ プールまたは受信バッファー内を指す。 */
} potr_packet;

/**
 *  @brief          セッション ハンドル。
 *
 *  potr_service_open() が返す不透明構造体です。\n
 *  内部実装の詳細はライブラリ利用者からは隠蔽されます。
 */
typedef struct potr_context potr_context;

/**
 *  @brief          ピア識別子。
 *
 *  N:1 通信モード (`POTR_TYPE_UNICAST_BIDIR` src 情報なし) で各接続ピアを識別する ID です。\n
 *  1:1 通信モードおよびその他の通信種別では常に **`POTR_PEER_NA`** を使用します。\n
 *  有効な N:1 ピア ID は常に `POTR_PEER_NA` および `POTR_PEER_ALL` 以外の値となります (ピア ID 生成ロジックにより保証)。\n
 *  予約値については @ref POTR_PEER を参照してください。
 */
typedef uint32_t potr_peer_id;

/** @} */

/** @defgroup POTR_PEER ピア ID 予約値
 *  @ingroup        PORTER_PUBLIC_API
 *  `potr_service_send()` の `peer_id` 引数および `potr_recv_fn` の `peer_id` 引数で使用する予約値です。
 */

/**
 *  @ingroup        POTR_PEER
 *  @{
 */
#define POTR_PEER_NA \
    ((potr_peer_id)0U) /**< ピア ID 未割当を示す予約値。
                                                *   1:1 モードのコールバックで渡される (ピアの概念がない)。
                                                *   `potr_service_send()` に N:1 モードで指定した場合はエラーを返します。 */
#define POTR_PEER_ALL \
    ((potr_peer_id)UINT32_MAX) /**< 全接続ピアへの一斉送信を指示する予約ピア ID。
                                                *   N:1 モードでは全アクティブ ピアへユニキャスト送信します。
                                                *   1:1 モードでは唯一のピアへの送信として動作します。 */

/** @} */

/**
 *  @ingroup        PORTER_PUBLIC_API
 *  @{
 */

/**
 *  @brief          受信イベント種別。
 *
 *  potr_recv_fn の第 2 引数に渡されるイベント種別です。
 *
 *  @note
 *
 *  POTR_EVENT_CONNECTED / POTR_EVENT_DISCONNECTED は、data=NULL, len=0 で呼び出されます。\n
 *  POTR_EVENT_PATH_CONNECTED / POTR_EVENT_PATH_DISCONNECTED は、data に `const int*` の
 *  path 状態配列、len に対象 path index を渡します。\n
 *  すべてのイベントは内部で直列化されるため、順序性が保証されます。\n
 *  `CONNECTED` / `DISCONNECTED` は path 論理接続状態の OR が 0->1 / 1->0 に変化した時点で
 *  発火します。\n
 *  `PATH_CONNECTED` / `PATH_DISCONNECTED` は対象 path の論理接続状態が
 *  0->1 / 1->0 に変化した時点で発火します。\n
 *  path 論理接続状態の意味:\n
 *  - type 1-6: 有効な `PING` または `DATA` をその path で受理済み\n
 *  - type 7-10: ローカル path が有効、かつ相手 `PING` ペイロード内で当該 path が
 *    `POTR_PING_STATE_NORMAL` \n
 *  未接続中に受信した `DATA` は破棄され、`POTR_EVENT_DATA` は発火しません。\n
 *  DISCONNECTED の発火条件:\n
 *  - ヘルス チェック有効時 (health_timeout_ms > 0): タイムアウト / FIN 受信 / REJECT 受信\n
 *  - ヘルス チェック無効時 (health_timeout_ms = 0): FIN 受信 / REJECT 受信\n
 *  REJECT 受信後は DISCONNECTED の直後に、次のパケット受信で CONNECTED が発火します。
 */
typedef enum
{
    POTR_EVENT_DATA = 0,              /**< データ受信。data/len に内容が格納される。 */
    POTR_EVENT_CONNECTED = 1,         /**< 論理接続中の path が 1 本以上になった。data=NULL, len=0。 */
    POTR_EVENT_DISCONNECTED = 2,      /**< 論理接続中の path が 0 本になった。data=NULL, len=0。 */
    POTR_EVENT_PATH_CONNECTED = 3,    /**< path 論理接続が 0->1。data=path_states, len=path_idx。 */
    POTR_EVENT_PATH_DISCONNECTED = 4, /**< path 論理接続が 1->0。data=path_states, len=path_idx。 */
    POTR_EVENT_ERROR =
        5, /**< 通知継続不能。data は const int * の原因コード、len は sizeof(int)。サービス単位で 1 回通知します。 */
} potr_event;

/**
 *  @brief          受信コールバック関数型 (全通信種別共通)。
 *
 *  ハンドルごとの通知専用スレッドから、登録順に直列実行されます。\n
 *  コールバック内から同一ハンドルの potr_service_send() をブロッキング指定を含めて呼び出せます。\n
 *  N:1 の potr_peer_disconnect() も呼び出せます。切断通知は現在の通知の後に実行します。\n
 *  同一ハンドルの potr_service_close() は POTR_ERR_UNSUPPORTED を返し、終了要求を設定しません。\n
 *  長時間の処理中も I/O は進みますが、後続通知の保持メモリが増えます。\n
 *  通知領域の確保失敗時は通常操作を停止し、登録済み通知の後に POTR_EVENT_ERROR を一度通知します。
 *
 *  @param[in]      service_id  サービスの ID。
 *  @param[in]      peer_id     ピア識別子。N:1 モード時は接続ピアの ID (`POTR_PEER_NA` / `POTR_PEER_ALL` 以外)。\n
 *                              1:1 モード、その他の通信種別、および POTR_EVENT_ERROR では POTR_PEER_NA。
 *  @param[in]      event       イベント種別 (potr_event)。
 *  @param[in]      data        `POTR_EVENT_DATA` 時は受信データ、`POTR_EVENT_PATH_*` 時は
 *                              path 論理接続状態配列 (`const int[POTR_MAX_PATH]`) を指します。
 *                              POTR_EVENT_ERROR では const int * の原因コードです。それ以外は NULL です。\n
 *                              コールバック復帰後は無効になります。
 *  @param[in]      len         `POTR_EVENT_DATA` 時は受信データ長、`POTR_EVENT_PATH_*` 時は
 *                              対象 path index です。POTR_EVENT_ERROR では sizeof(int)、それ以外では 0 です。
 */
typedef void (*potr_recv_fn)(int64_t service_id, potr_peer_id peer_id, potr_event event, const void *data, size_t len);

/** 検証で、送信側の役割に依存する条件を検査します。 */
#define POTR_CONFIG_ROLE_SENDER 0x1U
/** 検証で、受信側の役割に依存する条件を検査します。 */
#define POTR_CONFIG_ROLE_RECEIVER 0x2U
/** 検証で、すべての役割に依存する条件を検査します。 */
#define POTR_CONFIG_ROLE_ALL (POTR_CONFIG_ROLE_SENDER | POTR_CONFIG_ROLE_RECEIVER)

/**
 *  @brief          設定の誤りの種別です。
 */
typedef enum potr_config_issue_kind
{
    POTR_CONFIG_ISSUE_SYNTAX = 1, /**< JSONC の構文の誤り、生の NUL、または文字列内の U+0000。検証を打ち切ります。 */
    POTR_CONFIG_ISSUE_UNKNOWN_KEY = 2,        /**< 定義されていないキーです。 */
    POTR_CONFIG_ISSUE_DUPLICATE_KEY = 3,      /**< 同じオブジェクトの中で、同じ名前のキーが重複しています。 */
    POTR_CONFIG_ISSUE_INVALID_SERVICE_ID = 4, /**< サービスの ID のキーが、正規の十進表記でありません。 */
    POTR_CONFIG_ISSUE_TYPE_MISMATCH = 5,      /**< JSON の型が、項目の型と違います。 */
    POTR_CONFIG_ISSUE_INVALID_VALUE = 6,      /**< 値を解釈できません (列挙にない値、空の文字列、表記の誤りなど)。 */
    POTR_CONFIG_ISSUE_OUT_OF_RANGE = 7,       /**< 値が値域の外です (長すぎる文字列を含みます)。 */
    POTR_CONFIG_ISSUE_NOT_APPLICABLE = 8,     /**< 通信種別または認証方式に合わない項目です。 */
    POTR_CONFIG_ISSUE_MISSING = 9,            /**< 必須の項目がありません。 */
    POTR_CONFIG_ISSUE_CONSTRAINT = 10,        /**< 項目の間の制約、または役割に依存する条件が成り立ちません。 */
    POTR_CONFIG_ISSUE_KEY_DERIVATION = 11     /**< encrypt_key のパスフレーズから鍵を導出できません。 */
} potr_config_issue_kind;

/**
 *  @brief          設定の誤り 1 件の内容です。
 *
 *  ポインターのメンバーが指す文字列は、コールバックの呼び出しの間だけ有効です。
 *  呼び出しの後も使う場合は、利用側で複写してください。
 *  文字列には設定の値を含めません。
 */
typedef struct potr_config_issue
{
    potr_config_issue_kind kind; /**< 誤りの種別。 */
    int has_service_id;          /**< 正規表記かつ int64 の範囲内のサービス ID に属する誤りなら 1。それ以外は 0。 */
    int64_t service_id;          /**< has_service_id が 1 の場合のサービスの ID。0 の場合は 0。 */
    const char *key_path; /**< 誤りのある項目の、RFC 6901 の JSON Pointer の形のパス (例: "/services/1001/dst_port")。
                                      ルートの誤りは空文字列。NULL になりません。 */
    const char *message;  /**< 理由の文 (英語、1 行)。NULL になりません。 */
    const char *expected; /**< 期待する範囲または形式 (例: "1..65535")。ない場合は NULL。 */
    uint32_t line;        /**< 構文の誤りの行 (1 から)。構文の誤り以外は 0。 */
    uint32_t column;      /**< 構文の誤りの桁 (1 から、byte 単位)。構文の誤り以外は 0。 */
} potr_config_issue;

/**
 *  @brief          認証のファイルのパス 1 件の内容です。
 *
 *  ポインターのメンバーが指す文字列は、コールバックの呼び出しの間だけ有効です。
 */
typedef struct potr_config_file_ref
{
    int64_t service_id;   /**< サービスの ID。 */
    const char *key_path; /**< 項目のパス (例: "/services/1001/cert_file"、"/services/1001/pinned_certs/0")。 */
    const char *path;     /**< 設定ファイルに書かれたままのファイルのパス (UTF-8)。 */
} potr_config_file_ref;

/** 設定の誤り 1 件を受け取るコールバックです。 */
typedef void (*potr_config_issue_fn)(const potr_config_issue *issue, void *user_data);

/** 同じ解析結果のサービス ID を受け取るコールバックです。 */
typedef void (*potr_config_service_fn)(int64_t service_id, void *user_data);

/** 認証のファイルのパス 1 件を受け取るコールバックです。 */
typedef void (*potr_config_file_fn)(const potr_config_file_ref *file, void *user_data);

/**
 *  @brief          potr_config_validate_file() の動作を指定します。
 *
 *  0 で初期化した場合は、役割に依存する条件を検査せず、コールバックを呼びません。
 */
typedef struct potr_config_validate_options
{
    uint32_t roles;                    /**< POTR_CONFIG_ROLE_* の論理和。0 は役割に依存する条件を検査しません。 */
    uint32_t reserved;                 /**< 予約。0 を指定します。 */
    potr_config_issue_fn on_issue;     /**< 誤りを受け取るコールバック。NULL 可。 */
    potr_config_file_fn on_auth_file;  /**< 認証のファイルのパスを受け取るコールバック。NULL 可。 */
    potr_config_service_fn on_service; /**< 同じ解析結果のサービス ID を受け取るコールバック。NULL 可。 */
    void *user_data;                   /**< 3 つのコールバックへ渡す値。 */
} potr_config_validate_options;

/** @} */

#endif /* PORTER_TYPE_H */
