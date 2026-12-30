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

#include <assert.h>
#include <stddef.h>
#include <stdint.h>

#include <cplat/clock/timespan.h>
#include <porter/porter_const.h>

/**
 *  @ingroup        PORTER_PUBLIC_API
 *  @{
 */

/**
 *  @brief          通信種別。
 *
 *  サービス定義の通信方式を表します。\n
 *  UDP の通信種別は輻輳制御を行わないため、利用側が帯域と経路上の機器を管理できる閉域網に適しています。\n
 *  TCP の通信種別は、帯域を共有する回線や広域の回線を通過する、閉域網どうしの拠点間通信に適しています。\n
 *  いずれも通信する双方が porter を使用する必要があります。
 *
 *  - POTR_TYPE_UNICAST_RAW, POTR_TYPE_MULTICAST_RAW, POTR_TYPE_BROADCAST_RAW\n
 *    RAW モード (再送なし、ベスト エフォート)。\n
 *    追い越されたパケットを短い時間 (@ref potr_global_config の reorder_timeout) だけ待ち、届かない通番は飛ばします。
 *    飛ばした位置で `POTR_EVENT_DISCONNECTED` と `POTR_EVENT_CONNECTED` を通知し、続けて、届いているデータを渡します。\n
 *    受信ウィンドウによる順序整列とセッション管理は有効。\n
 *    通番は、順序の整列と欠番の検出に使い、再送制御には使いません。\n
 *    potr_service_send は常にブロッキング送信。マルチパス対応。\n
 *    PING ヘルス チェックは health_interval / health_timeout の設定に従う。
 * 
 *  - POTR_TYPE_UNICAST, POTR_TYPE_MULTICAST, POTR_TYPE_BROADCAST\n
 *    再送制御あり UDP モード。\n
 *    NACK / 再送・スライディング ウィンドウによる信頼性・順序保証。\n
 *    ギャップ検出時は RECEIVER が SENDER に NACK を送信し再送を要求します。\n
 *    再送不可能な場合は REJECT を送出し POTR_EVENT_DISCONNECTED を発行します。\n
 *    potr_service_send は、POTR_SEND_BLOCKING を指定しない場合、送信キューに空きがなければ POTR_ERR_FULL を返します。POTR_SEND_BLOCKING を指定した場合は、空きが生じるまで待機します。\n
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
 *    SENDER 側は reconnect_interval / connect_timeout で再接続挙動を制御。\n
 *    接続切断時は POTR_EVENT_DISCONNECTED を発行します。\n
 *    到達範囲は 1:1 だけで、1:N と N:1 は提供しません。\n
 *    相手が複数の場合は、相手ごとにサービスを定義します。
 *
 *  - POTR_TYPE_UNICAST_RAW_GROUP\n
 *    GROUP の UDP ユニキャスト RAW 通信。\n
 *    GROUP は、片方向の種別の性格 (RAW かどうか、送り始める条件、再送の有無) を変えずに、
 *    参加者が送受信のポートを 1 つに共用する構成です。\n
 *    この種別の性格は POTR_TYPE_UNICAST_RAW と同じで、相手を待たずに送り、再送しません。
 *    ある局から別の局への送信は、逆向きの送信と独立しています。\n
 *    全局が POTR_ROLE_MEMBER で共通の port と名簿 members を共有し、各局は 1 ハンドルで送信と受信を行います。\n
 *    固定の相手には、起動、受信、接続の有無によらず送信し、範囲の端局には認識済みの相手だけに送信します。\n
 *    接続と切断の通知は、その相手からの受信の状態だけを表し、送信の可否を表しません。\n
 *    死活監視は無効にできません。health_interval と health_timeout は正の時間幅とし、
 *    health_timeout を health_interval より長くします。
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

    POTR_TYPE_UNICAST_RAW_GROUP = 11, /**< 送受信のポートを共用する RAW モード (UDP ユニキャスト)。 */
} potr_type;
static_assert(sizeof(potr_type) == sizeof(int), "potr_type must be int-sized");

/**
 *  @brief          役割種別。
 *
 *  potr_service_open() の呼び出し元がデータを送信する役割か受信する役割かを明示します。
 */
typedef enum
{
    POTR_ROLE_SENDER = 1,   /**< 送信者。 */
    POTR_ROLE_RECEIVER = 2, /**< 受信者。 */
    POTR_ROLE_MEMBER = 3,   /**< GROUP の参加者 (1 つのポートで送信と受信の両方を行う)。 */
} potr_role;
static_assert(sizeof(potr_role) == sizeof(int), "potr_role must be int-sized");

/** @brief サービスの認証方式。0 初期化では事前共有鍵方式です。 */
typedef enum
{
    POTR_AUTH_PSK = 0, /**< encrypt_key を使用します。 */
    POTR_AUTH_CERT = 1 /**< 証明書による相互認証と方向別の鍵を使用します。 */
} potr_auth;
static_assert(sizeof(potr_auth) == sizeof(int), "potr_auth must be int-sized");

/**
 *  @brief          時間幅設定の制御状態です。
 *
 *  `VALUE` は `potr_time_setting.value` を使用します。ほかの状態では時間幅を使用しません。
 */
typedef enum potr_time_control
{
    POTR_TIME_CONTROL_VALUE = 0,     /**< 指定した時間幅を使用します。 */
    POTR_TIME_CONTROL_INHERIT = 1,   /**< 対応する上位設定を使用します。 */
    POTR_TIME_CONTROL_DISABLED = 2,  /**< 対応する機能を無効にします。 */
    POTR_TIME_CONTROL_OS_DEFAULT = 3 /**< OS の既定動作を使用します。 */
} potr_time_control;
static_assert(sizeof(potr_time_control) == sizeof(int), "potr_time_control must be int-sized");

/**
 *  @brief          時間幅と、その設定制御を保持します。
 *
 *  `control` が `POTR_TIME_CONTROL_VALUE` の場合は `value` を使います。
 *  それ以外の制御状態では `value` を参照しません。
 */
typedef struct potr_time_setting
{
    cplat_timespan value;      /**< 設定する時間幅です。 */
    potr_time_control control; /**< 時間幅の制御状態です。 */
    uint32_t _pad;             /**< 8 [byte] アラインメント用の明示パディングです。 */
} potr_time_setting;

/**
 *  @brief          GROUP サービスの名簿の 1 メンバー定義です。
 *
 *  文字列のポインターは potr_service_open() や potr_member_id_resolve() の呼び出し中だけ参照します。
 *  porter はこれらのポインターを保持しません。
 */
typedef struct potr_member_def
{
    uint32_t member_id;               /**< メンバー ID (1 以上、UINT32_MAX 以下)。0 は予約値です。 */
    uint32_t _pad;                    /**< 8 [byte] アラインメント用の明示パディングです。 */
    const char *addr[POTR_MAX_PATH];  /**< 経路ごとの固定 IPv4 アドレスまたは CIDR 範囲。未使用経路は NULL。 */
    const char *cert_name;            /**< 証明書方式で期待する証明書名 (SAN の DNS 名または URI)。省略時は NULL。\n
                                       *   指定した場合は、CA による検証に合格した証明書と pinned_certs に一致した
                                       *   証明書のどちらでも名前を照合し、一致しなければ拒否します。\n
                                       *   省略した場合は、CA による検証では peer_names で照合し、
                                       *   pinned_certs に一致した証明書は名前を照合せずに受理します。 */
} potr_member_def;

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
        dst_port; /**< 宛先ポート番号。受信者の bind ポート / 送信者の送信先ポート。GROUP を除く通信種別で必須です。GROUP では port を使い、0 以外を指定すると POTR_ERR_INVALID_CONFIG です。 */

    /* 送信元ポート */
    uint16_t
        src_port; /**< 送信者の送信元 bind ポート番号。0 = OS 自動選定。証明書方式の片方向 UDP の送信者では 0 以外が必須で、そのほかは省略できます。GROUP では port を使い、0 以外を指定すると POTR_ERR_INVALID_CONFIG です。 */

    /* POTR_TYPE_MULTICAST / POTR_TYPE_MULTICAST_RAW */
    uint8_t
        ttl; /**< マルチキャスト送信役の TTL (1〜255)。multicast / multicast_raw で使用します。設定ファイルで省略した場合および構造体で 0 を指定した場合は実効値 1 として扱います。受信役では設定共有のため有効な値を受け付けますが、ソケットには設定しません。ほかの種別の設定ファイルに指定した場合は POTR_ERR_INVALID_CONFIG です。 */
    uint8_t _pad[7];             /**< pack_wait を 8 [byte] 境界に揃える明示パディングです。 */
    potr_time_setting pack_wait; /**< パッキング待ち時間です。VALUE のゼロは即時送信です。 */

    char multicast_group[POTR_ADDR_SIZE]; /**< マルチキャスト グループ アドレス。(multicast のみ) */
    char
        broadcast_addr[POTR_ADDR_SIZE]; /**< ブロードキャスト宛先アドレス。省略時は 255.255.255.255。(broadcast のみ) */

    /* マルチパス対応 (src_addr は GROUP を除く通信種別。dst_addr は unicast と、マルチキャスト受信側の参加 NIC。GROUP は members の addr を使う) */
    char src_addr
        [POTR_MAX_PATH]
        [POTR_ADDR_SIZE]; /**< 送信元アドレス [0]=src_addr1 〜 [7]=src_addr8。送信者は bind / 送信インターフェイス、受信者は送信元フィルター (GROUP を除く通信種別)。マルチキャストの送信者はグループ参加と IP_MULTICAST_IF、受信者は許可する送信元と NACK などの返送先。受信者は dst_addr を省略した経路の参加 NIC にも使う。 */
    char dst_addr
        [POTR_MAX_PATH]
        [POTR_ADDR_SIZE]; /**< 宛先アドレス [0]=dst_addr1 〜 [7]=dst_addr8。unicast の送信者は送信先、受信者は bind アドレス。マルチキャストの受信者はグループ参加 NIC で、省略時は同じ番号の src_addr を使う。マルチキャストの送信者は使わない。 */

    uint8_t path_group
        [POTR_MAX_PATH]; /**< 各経路の優先グループ番号。1〜POTR_MAX_PATH_GROUP。設定ファイルでの省略時と直接指定時の 0 は 1 として扱います。 */
    potr_time_setting
        group_failback; /**< 上位グループの回復判定時間です。INHERIT は実効 health_timeout を使用します。 */
    potr_auth
        auth; /**< 認証方式。0 初期化では POTR_AUTH_PSK。POTR_AUTH_CERT は暗号化を必須とし encrypt_key を使用しません。 */

    /* 暗号化設定 (AES-256-GCM) */
    uint8_t encrypt_key
        [POTR_CRYPTO_KEY_SIZE]; /**< AES-256-GCM 事前共有鍵 (32 [byte])。事前共有鍵方式で encrypt_enabled が非 0 の場合だけ使用します。 */
    int encrypt_enabled; /**< 事前共有鍵方式では非 0 のとき暗号化有効。証明書方式ではこの指定によらず暗号化を必須とします。 */

    /* N:1 モード設定 */
    uint32_t
        max_peers; /**< N:1 の最大同時接続ピア数、および片方向 UDP 送信者の受信報告・リプレイ管理数の上限。0 または省略時: 1024。\n
                    *   unicast_raw_group では、固定の相手と範囲の端局を合わせて、同時に区別できる相手の上限です。
                    *   相手に自局は含みません。固定の相手だけで上限を超える設定は、設定エラーです。 */
    uint32_t _pad_health_align8; /**< health_interval を 8 [byte] 境界に揃える明示パディングです。 */

    /* サービス単位のヘルス チェック設定 */
    potr_time_setting
        health_interval; /**< サービス単位のヘルス チェック周期です。INHERIT はグローバル値を使用します。 */
    potr_time_setting
        health_timeout; /**< サービス単位のヘルス チェック応答タイムアウトです。INHERIT はグローバル値を使用します。 */

    /* TCP 固有フィールド (POTR_TYPE_TCP / POTR_TYPE_TCP_BIDIR 以外では無視) */
    potr_time_setting reconnect_interval; /**< SENDER 自動再接続間隔です。DISABLED は自動再接続なしです。 */
    potr_time_setting connect_timeout;    /**< SENDER TCP 接続タイムアウトです。OS_DEFAULT は OS 既定動作です。 */

    /* フロー制御 (0 = グローバル値を使用。RAW 系の通信種別では値域だけを検査し、フロー制御には使わない) */
    uint32_t
        flow_control_capacity; /**< 通知キューの容量 [byte]。受信側が使用します。0 = グローバル値を使用。POTR_FLOW_CONTROL_DISABLED = このサービスではフロー制御を無効にします。 */
    uint32_t
        flow_control_suppress_percent; /**< 抑制を要求するしきい値 [%]。受信側が使用します。0 = グローバル値を使用。 */
    uint32_t flow_control_resume_percent; /**< 解除するしきい値 [%]。受信側が使用します。0 = グローバル値を使用。 */
    uint32_t
        _pad_flow_control_align8; /**< flow_control_request_interval を 8 [byte] 境界に揃える明示パディングです。 */
    potr_time_setting
        flow_control_request_interval; /**< 抑制の要求の再送周期です。INHERIT はグローバル値を使用します。 */
    potr_time_setting
        flow_control_request_lifetime; /**< 抑制の要求の有効期限です。INHERIT はグローバル値を使用します。 */
    uint32_t
        flow_control_excluded_receiver_count; /**< 1 対 N の送信側および N:1 サーバーが除外または切断する数の上限 [台]。0 = グローバル値を使用。POTR_FLOW_CONTROL_DISABLED = 台数による上限を使いません。 */
    uint32_t
        flow_control_excluded_receiver_percent; /**< 1 対 N の送信側および N:1 サーバーが除外または切断する数の上限 [%]。0 = グローバル値を使用。POTR_FLOW_CONTROL_DISABLED = 割合による上限を使いません。 */
    potr_time_setting
        flow_control_grace; /**< 遅い相手が全体を止めてよい猶予時間です。INHERIT はグローバル値を使用します。 */
    uint32_t
        flow_control_feedback_percent; /**< multicast と broadcast の送信側が監視対象から受けるフロー制御パケットの数の予算 (DATA 100 パケットあたりの数)。0 = グローバル値を使用。 */
    uint32_t
        flow_control_monitored_receiver_count; /**< multicast と broadcast の送信側が監視する受信者の台数の下限 [台]。0 = グローバル値を使用。POTR_FLOW_CONTROL_DISABLED = 下限なし (0) とします。 */
    uint32_t
        flow_control_receive_buffer_percent; /**< OS の受信バッファーの大きさのうち、受信バッファーの幅の計算に使う割合 [%]。受信側が使用します。0 = グローバル値を使用。POTR_FLOW_CONTROL_DISABLED = このサービスでは OS の受信バッファーに基づく送出上限を使いません。 */
    uint32_t
        udp_receive_buffer_size; /**< UDP ソケットを開くときに OS へ要求する受信バッファーの大きさ [byte]。0 = グローバル値を使用。POTR_FLOW_CONTROL_DISABLED = 要求しません。TCP 通信種別では無視します。 */

    /* 送信の速さの制限 (0 = グローバル値を使用。RAW 系の通信種別では 0 だけを指定できます) */
    uint64_t
        send_rate_limit; /**< 送信の速度の上限 [bit/s]。0 = グローバル値を使用。POTR_SEND_RATE_UNLIMITED = このサービスでは制限しません。 */
    uint32_t
        send_burst_size; /**< 一度に送れる量の上限 (集中許容量) [byte]。0 = グローバル値を使用。速度を制限する場合は、使われる値が「(96 + max_payload) × 経路の数」以上であることが必要です。 */
    uint32_t _pad_send_burst_align8; /**< 8 [byte] アラインメント用の明示パディングです。 */

    /* グループ鍵の更新 (multicast、broadcast、multicast_raw、broadcast_raw の証明書方式だけ) */
    potr_time_setting
        group_key_renew_interval; /**< グループ鍵を替える周期です。送信者が使用し、受信者では値だけを検査します。INHERIT はグローバル値を使用し、DISABLED は周期の処理を止めます。対象外の通信種別と事前共有鍵方式では INHERIT だけを指定できます。 */

    /** @name GROUP の共通ポートと名簿
     * ポインター、配列とその文字列は potr_service_open() や potr_member_id_resolve() の呼び出し中だけ参照します。
     * porter はこれらのポインターを保持しません。
     * @{ */
    uint16_t port;                  /**< GROUP の共通ポート番号 (1〜65535)。 */
    uint16_t _pad_port[3];          /**< 8 [byte] アラインメント用の明示パディングです。 */
    const potr_member_def *members; /**< 名簿の配列。 */
    size_t member_count;            /**< 名簿のメンバー数。 */
    /** @} */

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
    uint16_t window_size;              /**< スライディング ウィンドウ サイズ (パケット数)。 */
    uint16_t
        max_payload; /**< 1 パケットで送るペイロードの最大長 [byte]。デフォルト: POTR_DEFAULT_MAX_PAYLOAD。UDP では、自局の NIC の MTU に収まらない場合、サービスを開くときに MTU に合わせて小さくします。相手が受け取れる大きさがこの値より小さい場合は、相手に合わせて小さく送ります。受信できる長さは、この値と POTR_DEFAULT_MAX_PAYLOAD の大きいほうです。 */
    uint32_t _pad_align8;              /**< reorder_timeout を 8 [byte] 境界に揃える明示パディングです。 */
    potr_time_setting
        reorder_timeout; /**< 欠番を待つ時間です。過ぎると、再送する通信種別は NACK を送り、RAW の通信種別は欠番を飛ばします。VALUE は全通信種別でその値を使い、ゼロは待ちません。INHERIT は通信種別ごとの既定値 (RAW は POTR_DEFAULT_RAW_REORDER_TIMEOUT_MS、ほかは待たない) を使います。0 で初期化した構造体は VALUE のゼロです。 */
    uint32_t
        max_message_size; /**< 1 件のメッセージの最大長 [byte]。1 回の potr_service_send で送信できる長さと、受信して利用側へ渡す長さの両方の上限です。受信側では、この値を超えるメッセージを、1 パケットで届いた場合も渡さずに破棄します。推奨する最小値は 1376 (POTR_DEFAULT_MAX_PAYLOAD) で、それ以上であれば、既定の設定の相手から 1 パケットで届くメッセージを破棄しません。デフォルト: POTR_MAX_MESSAGE_SIZE。 */
    uint32_t send_queue_depth; /**< 非同期送信キューの最大エントリ数。デフォルト: POTR_SEND_QUEUE_DEPTH。 */
    potr_time_setting
        udp_health_interval; /**< UDP 通信種別の既定 PING 送信間隔です。DISABLED は周期送信を無効にします。 */
    potr_time_setting
        udp_health_timeout; /**< UDP 通信種別の既定 PING 応答タイムアウトです。DISABLED は監視を無効にします。 */
    potr_time_setting
        tcp_health_interval; /**< TCP 通信種別の既定 PING 送信間隔です。DISABLED は周期送信を無効にします。 */
    potr_time_setting
        tcp_health_timeout; /**< TCP 通信種別の既定 PING 応答タイムアウトです。DISABLED は監視を無効にします。 */
    potr_time_setting
        tcp_close_timeout; /**< TCP close が共有する絶対待機期限です。FIN_ACK を返した後に、相手が閉じるのを待つ時間の上限にも使います。VALUE のゼロは各待機を即時打ち切ります。 */
    uint32_t
        flow_control_capacity; /**< 通知キューの容量 [byte]。受信側が使用します。0 = フロー制御は無効 (デフォルト)。設定ファイル キー: flow_control_capacity。 */
    uint32_t
        flow_control_suppress_percent; /**< 抑制を要求するしきい値 [%]。1〜100。デフォルト: POTR_DEFAULT_FLOW_CONTROL_SUPPRESS_PERCENT。 */
    uint32_t
        flow_control_resume_percent; /**< 解除するしきい値 [%]。1 以上、flow_control_suppress_percent 未満。デフォルト: POTR_DEFAULT_FLOW_CONTROL_RESUME_PERCENT。 */
    uint32_t
        _pad_flow_control_align8; /**< flow_control_request_interval を 8 [byte] 境界に揃える明示パディングです。 */
    potr_time_setting flow_control_request_interval; /**< 抑制の要求の再送周期です。 */
    potr_time_setting flow_control_request_lifetime; /**< 抑制の要求の有効期限です。 */
    uint32_t
        flow_control_excluded_receiver_count; /**< 1 対 N の送信側および N:1 サーバーが除外または切断する数の上限 [台]。0 = デフォルト (POTR_DEFAULT_FLOW_CONTROL_EXCLUDED_RECEIVER_COUNT) を使用。POTR_FLOW_CONTROL_DISABLED = 台数による上限を使いません。設定ファイル キー: flow_control_excluded_receiver_count。 */
    uint32_t
        flow_control_excluded_receiver_percent; /**< 1 対 N の送信側および N:1 サーバーが除外または切断する数の上限 [%]。1〜100。0 = デフォルト (POTR_DEFAULT_FLOW_CONTROL_EXCLUDED_RECEIVER_PERCENT) を使用。POTR_FLOW_CONTROL_DISABLED = 割合による上限を使いません。設定ファイル キー: flow_control_excluded_receiver_percent。 */
    potr_time_setting flow_control_grace;       /**< 遅い相手が全体を止めてよい猶予時間です。 */
    uint32_t
        flow_control_feedback_percent; /**< multicast と broadcast の送信側が監視対象から受けるフロー制御パケットの数の予算 (DATA 100 パケットあたりの数)。1〜100。0 = デフォルト (POTR_DEFAULT_FLOW_CONTROL_FEEDBACK_PERCENT) を使用。設定ファイル キー: flow_control_feedback_percent。 */
    uint32_t
        flow_control_monitored_receiver_count; /**< multicast と broadcast の送信側が監視する受信者の台数の下限 [台]。0〜POTR_FLOW_CONTROL_MONITORED_RECEIVER_MAX。0 = 下限なし。デフォルト: POTR_DEFAULT_FLOW_CONTROL_MONITORED_RECEIVER_COUNT。 */
    uint32_t
        flow_control_receive_buffer_percent; /**< OS の受信バッファーの大きさのうち、受信バッファーの幅の計算に使う割合 [%]。1〜100。受信側が使用します。0 = デフォルト (POTR_DEFAULT_FLOW_CONTROL_RECEIVE_BUFFER_PERCENT) を使用。POTR_FLOW_CONTROL_DISABLED = OS の受信バッファーに基づく送出上限を使いません。設定ファイル キー: flow_control_receive_buffer_percent。 */
    uint32_t
        udp_receive_buffer_size; /**< UDP ソケットを開くときに OS へ要求する受信バッファーの大きさ [byte]。0 = デフォルト (POTR_DEFAULT_UDP_RECEIVE_BUFFER_SIZE) を使用。POTR_FLOW_CONTROL_DISABLED = 要求しません。TCP 通信種別では無視します。設定ファイル キー: udp_receive_buffer_size。 */
    uint64_t
        send_rate_limit; /**< 送信の速度の上限 [bit/s]。0〜1,000,000,000,000。0 = 制限しない (デフォルト)。ソケットへ渡す長さを、サービスごとに全経路と全相手の合計で数えます。RAW 系の通信種別では使いません。設定ファイル キー: send_rate_limit。 */
    uint32_t
        send_burst_size; /**< 一度に送れる量の上限 (集中許容量) [byte]。0 = 指定なし (デフォルト)。任意の t 秒間に DATA として送る量は「send_rate_limit / 8 × t + send_burst_size」以下になります。設定ファイル キー: send_burst_size。 */
    uint32_t _pad_send_burst_align8; /**< 8 [byte] アラインメント用の明示パディングです。 */
    potr_time_setting
        group_key_renew_interval; /**< 証明書方式の一対多の送信者が、グループ鍵を替える周期です。正の時間または DISABLED を指定します。DISABLED は周期の処理を止めます。デフォルト: POTR_DEFAULT_GROUP_KEY_RENEW_INTERVAL_MS。設定ファイル キー: group_key_renew_interval。 */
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
     0: service_id       (int64_t, 8 [byte])
     8: session_tv_sec   (int64_t, 8 [byte])
    16: session_id       (uint32_t, 4 [byte])
    20: seq_num          (uint32_t, 4 [byte])
    24: ack_num          (uint32_t, 4 [byte])
    28: flags            (uint16_t, 2 [byte])
    30: payload_size     (uint16_t, 2 [byte])
    32: max_receive_payload (uint16_t, 2 [byte])
    34: key_number       (uint8_t, 1 [byte])
    35: time_state       (uint8_t, 1 [byte])
    36: protocol_version (uint32_t, 4 [byte])
    40: member_id        (uint32_t, 4 [byte])
    44: tx_counter_high  (uint32_t, 4 [byte])
    48: tx_counter       (uint64_t, 8 [byte])
    56: tx_tv_sec        (int64_t, 8 [byte])
    64: tx_tv_nsec       (int64_t, 8 [byte])
    72: elapsed_sec      (int64_t, 8 [byte])
    80: elapsed_nsec     (int64_t, 8 [byte])
    88: session_tv_nsec  (int64_t, 8 [byte])
    payload              (pointer)
    @endcode
 */
typedef struct potr_packet
{
    int64_t service_id;     /**< サービス識別子 (NBO)。受信時に照合します。 */
    int64_t session_tv_sec; /**< セッション開始 UTC 秒 (NBO)。 */
    uint32_t session_id;    /**< セッション識別子 (NBO)。potr_service_open 時に決定する乱数。 */
    uint32_t seq_num;       /**< 通番。送信側が付与する連番 (NBO)。 */
    uint32_t ack_num;       /**< 再送要求番号 / 再送不能通番 (NBO)。 */
    uint16_t flags;         /**< パケット種別フラグ (POTR_FLAG_*) (NBO)。 */
    uint16_t payload_size;  /**< ペイロードの大きさ [byte] (NBO)。 */
    uint16_t
        max_receive_payload; /**< 送信者の「自局の上限」(送信者が 1 パケットで送るペイロードの最大長) [byte] (NBO)。0 は不明。 */
    uint8_t key_number;        /**< グループ鍵の番号。グループ鍵で保護しないパケットでは 0。 */
    uint8_t time_state;        /**< 任意時刻フィールドの有効ビット (POTR_TIME_STATE_*)。 */
    uint32_t protocol_version; /**< プロトコル バージョン (NBO)。POTR_PROTOCOL_VERSION と照合します。 */
    uint32_t member_id;        /**< 送信者のメンバー ID (NBO)。メンバー ID を持たない種別では 0。 */
    uint32_t
        tx_counter_high; /**< セッションごとの送出番号の上位 32 ビット (NBO)。下位 64 ビットと合わせて 96 ビットです。 */
    uint64_t tx_counter; /**< セッションごとの送出番号の下位 64 ビット (NBO)。 */
    int64_t tx_tv_sec;   /**< 送出 UTC 秒 (NBO)。time_state が有効を示す場合のみ使用します。 */
    int64_t tx_tv_nsec;  /**< 送出 UTC ナノ秒 (NBO)。time_state が有効を示す場合のみ使用します。 */
    int64_t elapsed_sec; /**< セッション開始からの経過時間の秒部 (NBO)。time_state が有効を示す場合のみ使用します。 */
    int64_t
        elapsed_nsec; /**< セッション開始からの経過時間のナノ秒部 (NBO)。time_state が有効を示す場合のみ使用します。 */
    int64_t session_tv_nsec; /**< セッション開始 UTC ナノ秒 (NBO)。0〜999999999。 */
    const uint8_t *payload;  /**< ペイロード データへのポインター (読み取り専用)。 */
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
 *  N:1 通信モード (`POTR_TYPE_UNICAST_BIDIR_N1`) および GROUP (`POTR_TYPE_UNICAST_RAW_GROUP`) で
 *  各端局を識別する 64 ビットの符号なし整数です。\n
 *  サービスごとに 1 から順に割り当て、解放した値は再利用しません (折り返し時は予約値と使用中の値を飛ばします)。
 *  サービスを開き直すと 1 から割り当て直すため、利用側はハンドルと `peer_id` の組で相手を保持してください。\n
 *  1:1 通信モードおよびその他の片方向通信種別では常に **`POTR_PEER_NA`** を使用します。\n
 *  有効なピア ID は常に `POTR_PEER_NA` および `POTR_PEER_ALL` 以外の値となります (ピア ID 生成ロジックにより保証)。\n
 *  予約値については @ref POTR_PEER を参照してください。
 */
typedef uint64_t potr_peer_id;

/** @brief 送信時の相手ごとの結果 1 件です。 */
typedef struct potr_send_result
{
    potr_peer_id peer_id; /**< 送信先のピア識別子。 */
    int result;           /**< 当該相手への送信結果コード (POTR_OK または POTR_ERR_*)。 */
    int _pad;             /**< 8 [byte] アラインメント用の明示パディングです。 */
} potr_send_result;

/** @brief potr_service_send() で相手ごとの結果を受け取る構造体です。 */
typedef struct potr_send_results
{
    potr_send_result *items; /**< 結果を格納する配列。capacity が 0 の場合は NULL を指定できます。 */
    size_t capacity;         /**< items の要素数。 */
    size_t total;            /**< 呼び出し完了時の全対象の件数。items には min(capacity, total) 件を格納します。 */
} potr_send_results;

/** @brief 相手ピアの経路ごとの判明したアドレス 1 件です。 */
typedef struct potr_peer_path_addr
{
    size_t path_index;           /**< 経路番号 (0〜POTR_MAX_PATH - 1)。 */
    char address[POTR_ADDR_SIZE]; /**< 判明した IPv4 アドレス文字列 (終端 NUL を含む)。 */
} potr_peer_path_addr;

/** @brief potr_peer_get_info() が返す相手ピアの情報です。 */
typedef struct potr_peer_info
{
    uint32_t member_id;                        /**< 相手のメンバー ID。 */
    uint32_t _pad;                             /**< 8 [byte] アラインメント用の明示パディングです。 */
    size_t path_count;                         /**< paths に格納された有効な経路数。 */
    potr_peer_path_addr paths[POTR_MAX_PATH]; /**< 経路番号と判明したアドレスの組。 */
} potr_peer_info;

/** @} */

/** @defgroup POTR_BLOCK 閉塞の対象の指定
 *  @ingroup        PORTER_PUBLIC_API
 *  `potr_service_block()` などの `peer` 引数と `path_index` 引数で使用する値です。
 */

/**
 *  @ingroup        POTR_BLOCK
 *  @{
 */
#define POTR_BLOCK_ALL_PEERS ((const potr_block_peer *)NULL) /**< すべての相手を対象にします。 */
#define POTR_BLOCK_ALL_PATHS SIZE_MAX                        /**< すべての経路を対象にします。 */

/** @} */

/**
 *  @ingroup        PORTER_PUBLIC_API
 *  @{
 */

/** @brief 閉塞と接続の対象の相手です。 */
typedef struct potr_block_peer
{
    uint32_t member_id;  /**< 相手のメンバー ID。 */
    uint32_t _pad;       /**< 8 [byte] アラインメント用の明示パディングです。 */
    const char *address; /**< 範囲の端局の IPv4 アドレス。範囲の全局と固定の相手では NULL を指定します。 */
} potr_block_peer;

/** @brief サービスを開くときに渡す閉塞 1 件です。 */
typedef struct potr_block_entry
{
    const potr_block_peer *peer; /**< 相手。すべての相手の場合は POTR_BLOCK_ALL_PEERS を指定します。 */
    size_t path_index;           /**< 自局の経路番号。すべての経路の場合は POTR_BLOCK_ALL_PATHS を指定します。 */
} potr_block_entry;

/** @brief potr_service_get_blocks() が返す閉塞 1 件です。 */
typedef struct potr_block_info
{
    uint32_t member_id;           /**< 相手のメンバー ID。すべての相手の場合は 0 です。 */
    uint32_t _pad;                /**< 8 [byte] アラインメント用の明示パディングです。 */
    size_t path_index;            /**< 自局の経路番号。すべての経路の場合は POTR_BLOCK_ALL_PATHS です。 */
    char address[POTR_ADDR_SIZE]; /**< 閉塞したときに指定した端局のアドレス。指定がない場合は空文字列です。 */
} potr_block_info;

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
                                                *   N:1 モードと GROUP を除く通信種別のコールバックで渡されます (ピアの概念がない)。
                                                *   `potr_service_send()` に N:1 モードまたは GROUP で指定した場合は、
                                                *   POTR_ERR_INVALID_ARGUMENT を返します。 */
#define POTR_PEER_ALL \
    ((potr_peer_id)UINT64_MAX) /**< 全接続ピアへの一斉送信を指示する予約ピア ID。
                                                *   N:1 モードでは、接続中のすべてのピアへユニキャスト送信します。
                                                *   GROUP では、固定の相手には接続の有無によらず、範囲の端局には認識済みの
                                                *   相手だけに、ユニキャスト送信します。
                                                *   そのほかの通信種別では、POTR_PEER_NA と同じ動作です。 */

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
 *  POTR_EVENT_CONNECTED / POTR_EVENT_DISCONNECTED は、data=NULL, size=0 で呼び出されます。\n
 *  POTR_EVENT_PATH_CONNECTED / POTR_EVENT_PATH_DISCONNECTED は、data に `const int*` の
 *  path 状態配列、size に対象 path index を渡します。\n
 *  すべてのイベントは内部で直列化されるため、順序性が保証されます。\n
 *  `CONNECTED` / `DISCONNECTED` は path 論理接続状態の OR が 0->1 / 1->0 に変化した時点で
 *  発火します。\n
 *  `PATH_CONNECTED` / `PATH_DISCONNECTED` は対象 path の論理接続状態が
 *  0->1 / 1->0 に変化した時点で発火します。\n
 *  path 論理接続状態の意味:\n
 *  - type 1-6: 有効な `PING` または `DATA` をその path で受理済み\n
 *  - type 7-10: ローカル path が有効、かつ相手 `PING` ペイロード内で当該 path が
 *    `POTR_PING_STATE_NORMAL` \n
 *  - type 11 (`POTR_TYPE_UNICAST_RAW_GROUP`): 対象ピアから有効な `PING` または `DATA` をその path で受理済み (往復確認は待ちません)\n
 *  未接続中に受信した `DATA` は破棄され、`POTR_EVENT_DATA` は発火しません。\n
 *  DISCONNECTED の発火条件:\n
 *  - ヘルス チェックのタイムアウトが有効な場合: タイムアウト / FIN 受信 / 個別切断 (N:1) / REJECT 受信 / RAW の届かない通番 / 認証失敗の基準到達\n
 *  - ヘルス チェックのタイムアウトが無効な場合: FIN 受信 / REJECT 受信 / RAW の届かない通番 / 認証失敗の基準到達\n
 *  type 1-7 で、相手が FIN を送らずに再起動し、より新しいセッションのパケットが届いた場合も、DISCONNECTED が発火します。\n
 *  続いて、その種別の接続の条件を満たした時点で CONNECTED が発火し、新しいセッションの DATA を渡します。
 *  type 7 (`POTR_TYPE_UNICAST_BIDIR`) は、双方向の到達を確かめ直すまで接続になりません。
 *  すでに切断を通知している場合は、CONNECTED だけが発火します。\n
 *  REJECT 受信による切断の後は、次の有効なパケット受信で CONNECTED が発火します。\n
 *  RAW で届かない通番を飛ばした場合は、DISCONNECTED に続けて CONNECTED が発火し、届いているデータを渡します。
 */
typedef enum
{
    POTR_EVENT_DATA = 0,              /**< データ受信。data/size に内容が格納される。 */
    POTR_EVENT_CONNECTED = 1,         /**< 論理接続中の path が 1 本以上になった。data=NULL, size=0。 */
    POTR_EVENT_DISCONNECTED = 2,      /**< 論理接続中の path が 0 本になった。data=NULL, size=0。 */
    POTR_EVENT_PATH_CONNECTED = 3,    /**< path 論理接続が 0->1。data=path_states, size=path_idx。 */
    POTR_EVENT_PATH_DISCONNECTED = 4, /**< path 論理接続が 1->0。data=path_states, size=path_idx。 */
    POTR_EVENT_ERROR =
        5, /**< 通知継続不能。data は const int * の原因コード、size は sizeof(int)。サービス単位で 1 回通知します。 */
} potr_event;
static_assert(sizeof(potr_event) == sizeof(int), "potr_event must be int-sized");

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
 *  @param[in]      peer_id     ピア識別子。N:1 モードと GROUP では、通知の対象のピアの ID
 *                              (`POTR_PEER_NA` / `POTR_PEER_ALL` 以外)。\n
 *                              そのほかの通信種別、および POTR_EVENT_ERROR では POTR_PEER_NA。
 *  @param[in]      event       イベント種別 (potr_event)。
 *  @param[in]      data        `POTR_EVENT_DATA` 時は受信データ、`POTR_EVENT_PATH_*` 時は
 *                              path 論理接続状態配列 (`const int[POTR_MAX_PATH]`) を指します。
 *                              POTR_EVENT_ERROR では const int * の原因コードです。それ以外は NULL です。\n
 *                              コールバック復帰後は無効になります。
 *  @param[in]      size        `POTR_EVENT_DATA` 時は受信データ長、`POTR_EVENT_PATH_*` 時は
 *                              対象 path index です。POTR_EVENT_ERROR では sizeof(int)、それ以外では 0 です。
 */
typedef void (*potr_recv_fn)(int64_t service_id, potr_peer_id peer_id, potr_event event, const void *data, size_t size);

/** @brief 検証で、送信側の役割に依存する条件を検査します。 */
#define POTR_CONFIG_ROLE_SENDER 0x1U
/** @brief 検証で、受信側の役割に依存する条件を検査します。 */
#define POTR_CONFIG_ROLE_RECEIVER 0x2U
/** @brief 検証で、GROUP 参加者の役割に依存する条件を検査します。 */
#define POTR_CONFIG_ROLE_MEMBER 0x4U
/** @brief 検証で、すべての役割に依存する条件を検査します。 */
#define POTR_CONFIG_ROLE_ALL (POTR_CONFIG_ROLE_SENDER | POTR_CONFIG_ROLE_RECEIVER | POTR_CONFIG_ROLE_MEMBER)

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
static_assert(sizeof(potr_config_issue_kind) == sizeof(int), "potr_config_issue_kind must be int-sized");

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
    const char *file_path; /**< 誤りがあるファイルのパス (UTF-8)。設定ファイル、またはトレース専用ファイルのパスです。
                                      NULL になりません。 */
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

/**
 *  @brief          サービス 1 件の内容です。
 *
 *  ポインターは、コールバックの呼び出しの間だけ有効です。
 *  呼び出しの後も使う場合は、利用側で複写してください。
 *
 *  send_rate_limit と send_burst_size は、global とサービスの値を合わせた、実際に使われる値です。\n
 *  次の場合は、どちらも 0 です。
 *
 *  - 送信の速度を制限しない場合。RAW 系の通信種別を含みます。
 *  - 2 項目のどちらかに誤りがあり、使われる値が決まらない場合。
 */
typedef struct potr_config_service_info
{
    int64_t service_id;       /**< サービスの ID。 */
    uint64_t send_rate_limit; /**< 使われる送信の速度の上限 [bit/s]。0 = 制限しない。 */
    uint32_t send_burst_size; /**< 使われる集中許容量 [byte]。制限しない場合は 0。 */
    uint32_t pad;             /**< 明示的アラインメントです。0 を格納します。 */
} potr_config_service_info;

/** @brief 設定の誤り 1 件を受け取るコールバックです。 */
typedef void (*potr_config_issue_fn)(const potr_config_issue *issue, void *user_data);

/** @brief 同じ解析結果のサービス 1 件の内容を受け取るコールバックです。 */
typedef void (*potr_config_service_fn)(const potr_config_service_info *service, void *user_data);

/** @brief 認証のファイルのパス 1 件を受け取るコールバックです。 */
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
    potr_config_service_fn on_service; /**< 同じ解析結果のサービスの内容を受け取るコールバック。NULL 可。 */
    void *user_data;                   /**< 3 つのコールバックへ渡す値。 */
} potr_config_validate_options;

/** @} */

#endif /* PORTER_TYPE_H */
