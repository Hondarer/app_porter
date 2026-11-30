/**
 *******************************************************************************
 *  @file           potr_context.h
 *  @brief          セッション コンテキストの内部表現を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  potr_context の実体定義。ライブラリ外部には公開しない。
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

#ifndef POTR_CONTEXT_H
#define POTR_CONTEXT_H

#include <assert.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#include <cplat/base/platform.h>
#include <cplat/base/wait.h>
#include <cplat/clock/timespec.h>
#include <cplat/sync/atomic.h>
#include <cplat/sync/sync.h>
#include <porter/porter_type.h>

#include <porter/protocol/window.h>
#include <porter/protocol/path_group.h>
#include <porter/protocol/receiver_report.h>
#include <porter/protocol/packet_seal.h>
#include <cplat/compress/compress.h>
#include <cplat/crypto/crypto.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/security/certificate.h>
#include <porter/potr_flow_control.h>

/**
 * 待機の関数へ int で渡す設定値の上限 [ms] (INT_MAX - 1)。
 * INT_MAX は CPLAT_WAIT_FOREVER と同じ値で無期限の待機になるため、上限に含めない。
 */
#define POTR_WAIT_MS_MAX ((uint32_t)CPLAT_WAIT_FOREVER - 1U)

static_assert(POTR_WAIT_MS_MAX > 0U && POTR_WAIT_MS_MAX < (uint32_t)INT_MAX, "porter: POTR_WAIT_MS_MAX overflow");

/**
 * サービスの最大ピア数の既定値。
 * 設定ファイルで max_peers を省略した場合の値と、max_peers が 0 以下の場合に代わりに使う上限を兼ねる。
 */
#define POTR_DEFAULT_MAX_PEERS 1024U

static_assert(POTR_DEFAULT_MAX_PEERS <= (uint32_t)INT_MAX, "porter: POTR_DEFAULT_MAX_PEERS must fit in int");

/** TCP 通信種別 (POTR_TYPE_TCP / POTR_TYPE_TCP_BIDIR) か判定します。失敗モードのない述語のため共通結果コードの適用対象外。 */
static inline int is_tcp_type(potr_type t)
{
    return t == POTR_TYPE_TCP || t == POTR_TYPE_TCP_BIDIR;
}

/** RAW 系通信種別 (POTR_TYPE_*_RAW) か判定します。失敗モードのない述語のため共通結果コードの適用対象外。 */
static inline int is_raw_type(potr_type t)
{
    return t == POTR_TYPE_UNICAST_RAW || t == POTR_TYPE_MULTICAST_RAW || t == POTR_TYPE_BROADCAST_RAW;
}

/** RAW 系通信種別をベース通信種別に変換する (非 RAW 型はそのまま返す)。値をそのまま返す関数のため共通結果コードの適用対象外。 */
static inline potr_type raw_base_type(potr_type t)
{
    switch (t)
    {
    case POTR_TYPE_UNICAST_RAW:
        return POTR_TYPE_UNICAST;
    case POTR_TYPE_MULTICAST_RAW:
        return POTR_TYPE_MULTICAST;
    case POTR_TYPE_BROADCAST_RAW:
        return POTR_TYPE_BROADCAST;
    case POTR_TYPE_UNICAST:
    case POTR_TYPE_MULTICAST:
    case POTR_TYPE_BROADCAST:
    case POTR_TYPE_UNICAST_BIDIR:
    case POTR_TYPE_UNICAST_BIDIR_N1:
    case POTR_TYPE_TCP:
    case POTR_TYPE_TCP_BIDIR:
    default:
        return t;
    }
}

/** 片方向 UDP 系通信種別 (RAW を含む type 1-6) か判定します。失敗モードのない述語のため共通結果コードの適用対象外。 */
static inline int is_oneway_udp_type(potr_type t)
{
    potr_type base = raw_base_type(t);

    return base == POTR_TYPE_UNICAST || base == POTR_TYPE_MULTICAST || base == POTR_TYPE_BROADCAST;
}

/** open 直後の即時 PING を使う通信種別か判定します。失敗モードのない述語のため共通結果コードの適用対象外。 */
static inline int type_uses_immediate_health_ping(potr_type t)
{
    return !is_oneway_udp_type(t);
}

/**
 *  @brief          UDP ソケットを開くときに OS へ要求する受信バッファーの大きさの実効値を返します。
 *
 *  サービス側の 0 はグローバル値を使用、グローバル側の 0 は既定値 (POTR_DEFAULT_UDP_RECEIVE_BUFFER_SIZE) を使用します。
 *  サービス側またはグローバル側に POTR_FLOW_CONTROL_DISABLED が指定された場合は 0 (要求しない) を返します
 *  (サービス側の非 0 値はグローバルの POTR_FLOW_CONTROL_DISABLED より優先します)。
 *  失敗モードのない純関数のため共通結果コードの適用対象外。
 *
 *  @param[in]      service サービス定義。NULL は許可しません。
 *  @param[in]      global  グローバル設定。NULL は許可しません。
 *  @return         要求する受信バッファーの大きさ [byte]。要求しない場合は 0。
 */
static inline uint32_t resolve_udp_receive_buffer_size(const potr_service_def *service,
                                                       const potr_global_config *global)
{
    if (service->udp_receive_buffer_size == POTR_FLOW_CONTROL_DISABLED)
    {
        return 0U;
    }

    if (service->udp_receive_buffer_size != 0U)
    {
        return service->udp_receive_buffer_size;
    }

    if (global->udp_receive_buffer_size == POTR_FLOW_CONTROL_DISABLED)
    {
        return 0U;
    }

    if (global->udp_receive_buffer_size != 0U)
    {
        return global->udp_receive_buffer_size;
    }

    return (uint32_t)POTR_DEFAULT_UDP_RECEIVE_BUFFER_SIZE;
}

/** アトミックな path_ping_state 配列を通常配列へコピーします。 */
static inline void copy_path_ping_state(uint8_t *dst, const cplat_atomic_u8 *src, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++)
    {
        dst[i] = cplat_atomic_load_u8(&src[i], CPLAT_MEMORY_ORDER_RELAXED);
    }
}

/** アトミックな path_ping_state 配列を同一値で初期化します。 */
static inline void fill_path_ping_state(cplat_atomic_u8 *dst, uint8_t value, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++)
    {
        cplat_atomic_store_u8(&dst[i], value, CPLAT_MEMORY_ORDER_RELAXED);
    }
}

/**
 *  未使用の送信先エンドポイント (dest_addr[] スロット) かどうかを判定します。失敗モードのない述語のため
 *  共通結果コードの適用対象外。
 *
 *  dest_addr[] スロットは potr_service_open または potr_internal_peer_create でゼロ初期化された後、
 *  実アドレスが設定されて初めて使用状態になる。実際の通信エンドポイントがアドレス・ポートともに
 *  0 (0.0.0.0:0) になることはないため、両方 0 であることを「未使用」の判定に用いる。
 */
static inline int endpoint_is_unset(const cplat_ipv4_endpoint *endpoint)
{
    return endpoint->address == 0U && endpoint->port == 0U;
}

/** 送信先エンドポイント (dest_addr[] スロット) を未使用状態へ戻します。 */
static inline void endpoint_clear(cplat_ipv4_endpoint *endpoint)
{
    endpoint->address = 0U;
    endpoint->port = 0U;
    endpoint->pad = 0U;
}

/** NACK 重複抑制リング バッファーのスロット数 (POTR_MAX_PATH × 2)。 */
#define POTR_NACK_DEDUP_SLOTS (POTR_MAX_PATH * 2U)

static_assert(POTR_NACK_DEDUP_SLOTS >= 1U && POTR_NACK_DEDUP_SLOTS <= UINT8_MAX,
              "POTR_NACK_DEDUP_SLOTS must fit in uint8_t");

/** NACK 重複抑制バッファーの 1 エントリ。 */
typedef struct potr_internal_nack_dedup_entry
{
    uint32_t ack_num; /**< 再送または REJECT した ack_num。 */
    uint32_t _pad;    /**< パディング (time_ms を 8 [byte] 境界に揃える)。 */
    uint64_t time_ms; /**< 処理時刻 (ms、単調増加)。0 = 未使用スロット。 */
} potr_internal_nack_dedup_entry;

/**
 *  @brief  N:1 モードにおける個別ピアのコンテキスト。
 *
 *  is_multi_peer == 1 のとき有効。ピアごとに独立した送受信状態を保持します。\n
 *  ピア テーブル (potr_context::peers[]) に配置される。
 */
typedef struct potr_internal_peer_context
{
    potr_peer_id peer_id; /**< 外部公開用ピア識別子 (単調増加カウンターから付与)。 */
    int active;           /**< 1: 有効スロット, 0: 空き。 */

    potr_internal_certificate_state certificate; /**< 方向別の鍵と相互認証。certificate_mutex で保護。 */
    potr_internal_tx_session tx_session;         /**< 自セッションの送出状態。 */
    potr_internal_replay_window replay_window;   /**< 相手セッションの認証済み受信記録。 */

    potr_internal_path_group_state path_group_state; /**< ピアの選択状態。callback_mutex で保護。 */

    /* 自セッション (このピア宛の送信に使用) */
    uint32_t session_id;       /**< 自セッション識別子 (乱数)。 */
    uint32_t _pad_session;     /**< パディング (session_ts を 8 [byte] 境界に揃える)。 */
    cplat_timespec session_ts; /**< 自セッション開始時刻。 */

    /* ピア セッション追跡 */
    uint32_t peer_session_id;       /**< 追跡中のピア セッション識別子。 */
    int peer_session_known;         /**< ピア セッションが初期化済みか (0: 未初期化)。 */
    cplat_timespec peer_session_ts; /**< 追跡中のピア セッション開始時刻。 */

    /* 送受信ウィンドウ (ピアごと独立) */
    potr_internal_window send_window;    /**< 送信ウィンドウ (NACK 再送用)。 */
    cplat_local_lock *send_window_mutex; /**< send_window 保護 (送信・受信・ヘルス チェック スレッド競合)。 */
    potr_internal_window recv_window;    /**< 受信ウィンドウ (順序整列)。 */
    int send_has_data;                   /**< 現セッションで DATA を 1 件以上送信済みか (1: 送信済み, 0: 未送信)。 */
    uint32_t _pad_send_has_data;         /**< パディング。 */

    /* フラグメント結合 (ピアごと独立) */
    uint8_t *frag_buf;   /**< フラグメント結合バッファー (動的確保)。 */
    size_t frag_buf_len; /**< 現在のデータ長。 */
    size_t frag_count;   /**< 結合中のフラグメント数。 */
    int frag_compressed; /**< 圧縮フラグ (非 0: 圧縮あり)。 */

    /* ヘルス チェック */
    cplat_atomic_i32 health_alive; /**< 疎通状態 (1: alive, 0: dead/未接続)。アトミックに読み書きします。 */
    int path_logical_alive
        [POTR_MAX_PATH]; /**< パスごとの論理接続状態 (1: connected, 0: disconnected)。callback_mutex で保護。 */
    cplat_atomic_u8 path_ping_state
        [POTR_MAX_PATH]; /**< 自端の各パス PING 受信状態 (POTR_PING_STATE_*)。受信スレッドが更新し、ヘルス チェック スレッドが読み取ります。アトミックに読み書きします。 */
    uint8_t remote_path_ping_state
        [POTR_MAX_PATH];             /**< 相手端から PING ペイロードで受信した各パス受信状態 (POTR_PING_STATE_*)。 */
    cplat_timespec last_recv_ts;     /**< 最終受信時刻 (CLOCK_MONOTONIC)。tv_sec == 0 は未受信。 */
    uint64_t flow_request_expire_ms; /**< このピアから受けた抑制の要求の期限 [ms]。0 = 要求なし。peers_mutex で保護。 */
    uint64_t flow_send_limit; /**< このピアの送出上限の状態と通番の組 (POTR_FLOW_SEND_LIMIT_*)。peers_mutex で保護。 */
    uint64_t
        flow_first_limit_ms; /**< 未通知または相手なしから最初に送出上限を受理した時刻 [ms]。後続通知では更新しない。peers_mutex で保護。 */
    uint64_t flow_limit_received_ms; /**< このピアから最後にフロー制御パケットを受けた時刻 [ms]。peers_mutex で保護。 */
    uint64_t flow_last_packet_ms;    /**< このピアから最後に何らかのパケットを受けた時刻 [ms]。peers_mutex で保護。 */
    uint64_t
        flow_limit_stalled_ms; /**< このピア宛の送出が送出上限に達して止まった時刻 [ms]。0 = 止まっていない。peers_mutex で保護。 */
    uint64_t flow_query_next_ms; /**< このピアへ次に問い合わせを送出する時刻 [ms]。0 = 予定なし。peers_mutex で保護。 */
    uint64_t flow_query_interval_ms; /**< このピアへの現在の問い合わせ間隔 [ms]。peers_mutex で保護。 */
    uint64_t flow_last_data_send_ms; /**< このピアへ最後に DATA を送出した時刻 [ms]。0 = 未送出。peers_mutex で保護。 */
    uint64_t
        flow_stall_accum_units; /**< N:1 サーバーで、妨げが起きた時点からこのピアが止める状態である時間の積算 [1/9 ms]。peers_mutex で保護。 */
    uint64_t flow_stall_last_ms; /**< 最後にこのピアの積算を更新した時刻 [ms]。0 = 未記録。peers_mutex で保護。 */
    uint64_t
        flow_deferred_since_ms; /**< このピア宛の保留エントリが 0 から 1 以上になった時刻 [ms]。0 = 保留なし。peers_mutex で保護。 */
    int flow_deferred_entries; /**< 送信スレッドが保留している、このピア宛のエントリ数。peers_mutex で保護。 */
    int flow_tracked;  /**< potr_context::flow_tracked_peers に数えているか (1: 数えている)。peers_mutex で保護。 */
    int flow_blocking; /**< ほかのピアへの送信を妨げている記録があるか (1: 記録中)。peers_mutex で保護。 */
    int flow_last_stopping; /**< N:1 の前回積算判定時点で止める状態だったか。peers_mutex で保護。 */

    /* NACK 重複抑制 */
    potr_internal_nack_dedup_entry nack_dedup_buf[POTR_NACK_DEDUP_SLOTS]; /**< NACK 重複抑制バッファー。 */
    uint8_t nack_dedup_next;                                              /**< 次に書き込むスロット。 */
    uint8_t _pad_reorder[3]; /**< パディング (reorder_pending を 4 [byte] 境界に揃える)。 */

    /* リオーダー バッファー タイムアウト管理 */
    int reorder_pending;                /**< リオーダー待機中 (1: 待機中, 0: 待機なし)。 */
    uint32_t reorder_nack_num;          /**< 待機中の欠番通番。 */
    uint32_t _pad_reorder_dl;           /**< パディング (reorder_deadline_ts を 8 [byte] 境界に揃える)。 */
    cplat_timespec reorder_deadline_ts; /**< タイムアウト期限 (CLOCK_MONOTONIC)。 */

    /* pending FIN 管理 (FIN を先受信したが受信ウィンドウが未追い付きの場合) */
    int pending_fin;         /**< FIN 受信ペンディング中 (1: 待機中, 0: なし)。 */
    uint32_t fin_target_seq; /**< FIN の ack_num に埋め込まれた受信完了目標 next_seq。 */

    /*
     * マルチパス: ピアごとの送信先 (recvfrom で学習)。
     * インデックスは ctx->sock[] / src_addr[] と直接対応する。
     * 未使用スロットは endpoint_is_unset() で判定する。
     */
    cplat_ipv4_endpoint dest_addr
        [POTR_MAX_PATH]; /**< 送信先エンドポイント (インデックス = ctx->sock[] のインデックス)。未使用スロットは endpoint_is_unset() が真。 */
    int n_paths;             /**< アクティブ パス数。ループ境界には使わず管理カウンターとして使用します。 */
    uint32_t _pad_path_recv; /**< パディング (path_last_recv_ts を 8 [byte] 境界に揃える)。 */
    cplat_timespec
        path_last_recv_ts[POTR_MAX_PATH]; /**< パスごとの最終受信時刻 (CLOCK_MONOTONIC)。tv_sec == 0 は未受信。 */
} potr_internal_peer_context;

/**
 *  @brief  path 単位スレッド (connect/accept、TCP 受信、TCP ヘルス チェック) に渡す引数。
 *
 *  potr_context のメンバー配列として保持し、スレッド生存中は不変です。\n
 *  ファイル スコープの static 配列に置くと複数コンテキストの並行 open で上書きされるため、
 *  コンテキストごとに保持します。
 */
typedef struct potr_internal_path_thread_arg
{
    potr_context *ctx;                /**< 所属するセッション コンテキスト。 */
    uint64_t generation;              /**< 対象の TCP 接続の世代番号 (connect スレッドでは 0)。 */
    cplat_socket fd;                  /**< 対象の TCP 接続ソケット (不変の参照)。 */
    cplat_socket_watch *watch;        /**< 対象の TCP 接続の登録 (不変の参照)。 */
    cplat_socket_wait_cancel *cancel; /**< 対象の TCP 接続の解除オブジェクト (不変の参照)。 */
    int path_idx;                     /**< パス インデックス。 */
    int _pad;                         /**< パディング。 */
} potr_internal_path_thread_arg;

/**
 *  @brief  セッション コンテキスト構造体。potr_context の実体。
 *
 *  所有するポインターの NULL とソケットの INVALID は未生成・解放済みを表します。
 *  running フラグは停止要求と稼働状態であり、生成済みハンドルの終了待ち完了とは区別します。
 *  共通バッファー、ウィンドウとピア資源は、参照する全スレッドの終了待ち後に解放します。
 */
struct potr_context
{
    potr_internal_auth_credentials *credentials; /**< open 時に 1 回読み込む認証情報。 */
    cplat_local_lock *certificate_mutex;         /**< 認証セッションと鍵を保護。peers_mutex の内側で取得します。 */
    uint8_t group_key[POTR_CRYPTO_KEY_SIZE];     /**< 一対多のセッション全体で共用する鍵。 */
    int group_key_known;                         /**< グループ鍵を取得済みか。 */
    int certificate_padding;                     /**< 8 バイト境界のパディング。 */
    struct potr_internal_handle *handle_owner;   /**< 公開ハンドルの制御情報。 */
    struct potr_internal_notifications *notifications; /**< 通知専用スレッドとキュー。 */
    struct potr_internal_flow_control *
        flow_control; /**< 受信側のフロー制御の資源。NULL は無効 (容量が 0 で、OS の受信バッファーに基づく送出上限も使わない)。 */
    potr_internal_flow_control_config flow_control_config; /**< フロー制御の実効設定。スレッド起動後は不変。 */
    cplat_atomic_u64
        flow_request_expire_ms; /**< 送信側: 相手から受けた抑制の要求の期限 [ms]。0 = 要求なし。双方向 UDP (1:1) と TCP で使用。アトミックに読み書きします。 */
    cplat_local_lock
        *flow_limit_mutex; /**< 通知受理と期限切れ遷移を直列化する末端のロック。内側でほかのロックを取得しない。 */
    cplat_atomic_u64
        flow_send_limit; /**< 送信側: 相手の送出上限の状態と通番の組 (POTR_FLOW_SEND_LIMIT_*)。flow_limit_received_ms の後に書き込みます。アトミックに読み書きします。 */
    cplat_atomic_u64
        flow_first_limit_ms; /**< 送信側: 未通知または相手なしから最初に送出上限を受理した時刻 [ms]。後続通知では更新しない。flow_limit_mutex の下で更新し、アトミックに読み取ります。 */
    cplat_atomic_u64
        flow_limit_received_ms; /**< 送信側: 最後にフロー制御パケットを受けた時刻 [ms]。アトミックに読み書きします。 */
    cplat_atomic_u64
        flow_last_packet_ms; /**< 送信側: 相手から最後に何らかのパケットを受けた時刻 [ms]。アトミックに読み書きします。 */
    uint64_t
        flow_limit_stalled_ms; /**< 送信側: 送出上限に達して止まった時刻 [ms]。0 = 止まっていない。送信スレッドだけが使用。 */
    uint64_t
        flow_query_next_ms; /**< 送信側: 次に問い合わせ (multicast と broadcast では監視対象の一覧) を送出する時刻 [ms]。0 = 予定なし。送信スレッドだけが使用。 */
    uint64_t
        flow_query_interval_ms; /**< 送信側: 現在の問い合わせ (multicast と broadcast では監視対象の一覧の送出し直し) の間隔 [ms]。送信スレッドだけが使用。 */
    uint64_t
        flow_last_data_send_ms; /**< 送信側: 最後に DATA を送出した時刻 [ms]。0 = 未送出。送信スレッドだけが使用。 */
    struct potr_internal_deferred_entry
        *flow_deferred_head; /**< N:1 モードで保留中のエントリの先頭。送信スレッドだけが使用。 */
    struct potr_internal_deferred_entry
        *flow_deferred_tail; /**< N:1 モードで保留中のエントリの末尾。送信スレッドだけが使用。 */
    cplat_atomic_u64
        flow_queue_full_ms; /**< 送信側: N:1 モードで、保留エントリがある状態で送信キューが満杯になった最初の時刻 [ms]。0 = なし。アトミックに読み書きします。 */
    cplat_atomic_u64
        flow_peer_ready_epoch; /**< 送出可能の記録に共通の時刻の上位 32 ビット。時刻の循環時に古い記録を使わないために保持します。 */
    cplat_atomic_u64 flow_peer_ready
        [POTR_FLOW_PEER_READY_CACHE_SIZE]; /**< 上位 32 ビットがピア識別子、下位が送出可能の記録の期限 [ms]。0 は未記録。peers_mutex の下で更新し、アトミックに読み取ります。 */
    cplat_atomic_i32
        flow_request_pending; /**< 送信側: 片方向 UDP で、受信者の管理表に抑制の要求、送出上限、積算、または除外が残っている可能性があるか。アトミックに読み書きします。 */
    cplat_atomic_i32
        flow_tracked_peers; /**< 送信側: N:1 モードで、抑制の要求または送出上限を保持しているピアの数。peers_mutex の下で増減し、アトミックに読み取ります。 */
    cplat_atomic_i32
        flow_blocking_peers; /**< 送信側: N:1 モードで、ほかのピアへの送信を妨げている記録があるピアの数。peers_mutex の下で増減し、アトミックに読み取ります。 */
    cplat_atomic_i32
        flow_deferred_total; /**< 送信側: N:1 モードで、送信スレッドが保留しているエントリの総数。送信スレッドだけが増減し、アトミックに読み取ります。 */
    int flow_receiver_limit_stalled; /**< 送信側: 片方向 UDP (unicast、multicast、broadcast) の受信者管理表で送出上限または初期の幅に達しているか (1: 達している)。送信スレッドだけが使用。 */
    int _pad_flow_blocking_peers;    /**< パディング (flow_judge_last_ms を 8 [byte] 境界に揃える)。 */
    uint64_t
        flow_judge_last_ms; /**< 送信側: multicast と broadcast で、前回 potr_internal_receiver_flow_suppressed() を判定した時刻 [ms]。callback_mutex で保護。 */
    int flow_judge_has_last; /**< 送信側: flow_judge_last_ms が有効か (1: 判定済み)。callback_mutex で保護。 */
    int flow_judge_last_suppressed; /**< 送信側: multicast と broadcast で、前回の判定で送出を止めたか (1: 止めた)。callback_mutex で保護。 */
    cplat_atomic_i32 fatal_error;     /**< 通知継続不能の原因。 */
    int lifecycle_padding;            /**< ポインター境界の明示パディング。 */
    potr_recv_fn callback;            /**< 受信コールバック。 */
    cplat_local_lock *callback_mutex; /**< 通知登録と状態変更の順序保護用ミューテックス。 */

    /*
     * コールバック実行中のスレッドの記録。
     * コールバック内からの API 呼び出しのうち、停止 (自スレッドの join や非再帰ロックの二重取得) を
     * 招くものを検出してエラーを返すために使う。
     * 通知専用スレッドがコールバックを 1 つずつ実行する。
     * 通知専用スレッドが呼び出し前後に設定・解除する。
     */
    cplat_atomic_i32 callback_active; /**< コールバック実行中か (1: 実行中, 0: なし)。アトミックに読み書きします。 */
    cplat_atomic_u32
        callback_tid; /**< コールバックを実行中のスレッドの ID (cplat_process_get_tid)。アトミックに読み書きします。 */
    cplat_thread *recv_thread[POTR_MAX_PATH];   /**< 受信スレッド ハンドル (path ごと)。 */
    cplat_thread *health_thread[POTR_MAX_PATH]; /**< ヘルス チェック スレッド ハンドル (path ごと、TCP: 全ロール)。 */
    cplat_local_lock *health_mutex[POTR_MAX_PATH]; /**< ヘルス チェック スレッド停止用ミューテックス (path ごと)。 */
    cplat_condvar *health_wakeup[POTR_MAX_PATH]; /**< ヘルス チェック スレッドを即時起床させる条件変数 (path ごと)。 */
    int health_stopping[POTR_MAX_PATH];          /**< TCP health の終了待ち中か。health_mutex で保護します。 */
    potr_service_def service;                    /**< サービス定義。 */
    potr_global_config global;                   /**< プロトコル別のグローバル既定値。 */
    uint32_t health_interval_ms;                 /**< 通信種別とサービス上書きを解決した実効 PING 送信間隔。 */
    uint32_t _pad_health_interval;               /**< パディング (send_window を 8 [byte] 境界に揃える)。 */
    potr_internal_window send_window; /**< 送信バッファー (過去 N パケット保持。NACK 再送・REJECT 判定に使用)。 */
    cplat_local_lock *
        send_window_mutex; /**< send_window 保護用ミューテックス (送信スレッド・ヘルス チェック スレッド・受信スレッドが競合するため)。 */
    potr_internal_window recv_window; /**< 受信ウィンドウ (順序整列・欠番検出)。 */
    uint32_t health_timeout_ms;       /**< 通信種別とサービス上書きを解決した実効受信タイムアウト。 */

    /* マルチパス: ソケット配列 */
    int n_path;                                      /**< 有効パス数。 */
    cplat_socket sock[POTR_MAX_PATH];                /**< 各パスの UDP ソケット。 */
    cplat_socket_watch *udp_watch[POTR_MAX_PATH];    /**< 各パスの UDP ソケット登録。 */
    cplat_local_lock *udp_send_mutex[POTR_MAX_PATH]; /**< UDP 送信と送信可能待機を直列化するロック (path ごと)。 */
    cplat_socket_wait_cancel *recv_cancel;           /**< UDP 受信待機および送信待機の解除オブジェクト。 */

    cplat_atomic_i32 running
        [POTR_MAX_PATH]; /**< 受信スレッド実行フラグ (1: 実行中, 0: 停止)。path ごと。アトミックに読み書きします。 */
    cplat_atomic_i32 health_running
        [POTR_MAX_PATH]; /**< ヘルス チェック スレッド実行フラグ (1: 実行中, 0: 停止)。path ごと。アトミックに読み書きします。 */
    int health_send_pending
        [POTR_MAX_PATH]; /**< PING 送信要求の保持フラグ (1: 保留あり, 0: なし)。health_mutex[path_idx] で保護します。 */
    cplat_atomic_i32
        health_alive; /**< 疎通状態 (1: alive, 0: dead/未接続)。UDP 用。受信者が管理。アトミックに読み書きします。 */
    int path_logical_alive
        [POTR_MAX_PATH]; /**< パスごとの論理接続状態 (1: connected, 0: disconnected)。callback_mutex で保護。 */
    cplat_atomic_u8 path_ping_state
        [POTR_MAX_PATH]; /**< 自端の各パス PING 受信状態 (POTR_PING_STATE_*)。受信スレッドが更新し、ヘルス チェック スレッドが読み取ります。アトミックに読み書きします。 */
    uint32_t _pad_ping_state; /**< パディング (last_ping_send_ms を 8 [byte] 境界に揃える)。 */
    cplat_atomic_u64 last_ping_send_ms
        [POTR_MAX_PATH]; /**< 送信側ヘルス チェック用 PING 最終送信時刻 (ms, CLOCK_MONOTONIC)。type 1-6 のみ使用。0 = 未送信。アトミックに読み書きします。 */
    cplat_atomic_u64 last_valid_data_send_ms
        [POTR_MAX_PATH]; /**< 送信側ヘルス チェック用有効 DATA 最終送信時刻 (ms, CLOCK_MONOTONIC)。type 1-6 のみ使用。0 = 未送信。アトミックに読み書きします。 */
    uint8_t remote_path_ping_state
        [POTR_MAX_PATH]; /**< 相手端から PING ペイロードで受信した各パス受信状態 (POTR_PING_STATE_*)。 */
    potr_role role;      /**< 役割 (POTR_ROLE_SENDER / POTR_ROLE_RECEIVER)。 */

    /* 解決済みアドレス (各パス分、ネットワーク バイト オーダー) */
    uint32_t src_addr_resolved[POTR_MAX_PATH]; /**< 解決済み送信元 IPv4 アドレス。 */
    uint32_t dst_addr_resolved[POTR_MAX_PATH]; /**< 解決済み宛先 IPv4 アドレス (unicast のみ)。 */
    uint32_t multicast_if_resolved
        [POTR_MAX_PATH]; /**< マルチキャストのグループ参加に使った NIC の解決済み IPv4 アドレス。 */
    cplat_ipv4_endpoint dest_addr
        [POTR_MAX_PATH]; /**< 送信先エンドポイント (送信者が sendto に使用)。未使用スロットは endpoint_is_unset() が真。 */
    uint32_t _pad_tx_session; /**< パディング (tx_session を 8 [byte] 境界に揃える)。 */

    potr_internal_certificate_state certificate; /**< 方向別の鍵と相互認証。certificate_mutex で保護。 */
    potr_internal_tx_session tx_session;         /**< 自セッションの送出状態。 */
    potr_internal_replay_window replay_window;   /**< 相手セッションの認証済み受信記録。 */

    potr_internal_receiver *receivers; /**< max_peers を上限とする報告・リプレイ管理表。callback_mutex で保護。 */
    potr_internal_path_group_state path_group_state; /**< 選択状態。callback_mutex で保護。 */
    uint64_t started_ms;                             /**< 起動時の単調増加時刻 [ms]。スレッド起動後は不変。 */
    uint64_t next_report_ms;                         /**< 次の報告予定時刻 [ms]。UDP 受信スレッドだけが使用。 */
    int report_received;                             /**< REPORT を一度以上受理したか。callback_mutex で保護。 */
    int flow_monitor_changed; /**< 送信側: multicast と broadcast で、監視対象の一覧を最後に取り出した後に監視対象が変わったか (1: 変わった)。callback_mutex で保護。 */
    cplat_atomic_i32
        flow_monitor_unnotified; /**< 監視対象に最初の送出上限を未受理の受信者がいるか。一覧を取得するときに更新。 */
    uint32_t _pad_flow_monitor;  /**< flow_monitor_periodic_next_ms を 8 [byte] 境界へそろえる。 */
    uint64_t flow_monitor_periodic_next_ms; /**< 監視対象の一覧の次の周期送出時刻 [ms]。UDP 受信スレッドだけが使用。 */
    uint64_t
        flow_monitor_retry_next_ms; /**< 最初の上限通知を待つ間の一覧の次の再送時刻 [ms]。UDP 受信スレッドだけが使用。 */
    uint64_t
        flow_monitor_retry_interval_ms; /**< 最初の上限通知を待つ間の一覧の再送間隔 [ms]。UDP 受信スレッドだけが使用。 */
    uint64_t
        flow_monitor_next_ms; /**< 送信側: multicast と broadcast で、監視対象の一覧を次に周期または未通知中の再送で送出する時刻 [ms]。0 = 未送出。UDP 受信スレッドだけが使用。 */
    uint64_t
        flow_slow_next_check_ms; /**< 送信側: N:1 モードで、全体を妨げている遅いピアを次に判定する時刻 [ms]。0 = 未定。UDP 受信スレッドだけが使用。 */
    uint64_t
        last_ad_hoc_report_ms; /**< 受信側: 読み出しの遅れによる臨時の受信報告を最後に送出した時刻 [ms]。UDP 受信スレッドだけが使用。 */
    uint64_t recv_report_lag_detected; /**< 受信側: 読み出しの遅れを検出した回数。UDP 受信スレッドだけが使用。 */
    uint64_t
        recv_report_lag_sent; /**< 受信側: 読み出しの遅れにより臨時の受信報告を送出した回数。UDP 受信スレッドだけが使用。 */
    uint64_t
        recv_report_accepted_data; /**< 受信側: 受信スレッドが処理した採用済み送信者の DATA の総数。UDP 受信スレッドだけが使用。 */
    uint64_t
        recv_report_wait_loops; /**< 受信側: 受信スレッドがソケットの待機を行った周回の総数。UDP 受信スレッドだけが使用。 */
    uint32_t
        flow_receive_buffer_width; /**< 受信側: OS の受信バッファーに基づく受信バッファーの幅 [パケット]。0 = 幅なし。 */
    uint32_t
        recv_report_consecutive_data; /**< 受信側: ソケットが空にならないまま続けて処理した採用済み送信者の DATA の数。UDP 受信スレッドだけが使用。 */
    int flow_monitored; /**< 受信側: multicast と broadcast で監視対象に指定されているか (1: 監視対象)。UDP 受信スレッドだけが使用。 */
    int has_ad_hoc_report; /**< 受信側: 読み出しの遅れによる臨時の受信報告を 1 回以上送出したか (1: 送出済み)。UDP 受信スレッドだけが使用。 */
    int32_t
        flow_slow_last_blocking_peers; /**< 送信側: N:1 モードで、前回遅いピアを判定した時点の flow_blocking_peers。UDP 受信スレッドだけが使用。 */
    int32_t _pad_flow_slow_check; /**< パディング (session_ts を 8 [byte] 境界に揃える)。 */

    /* 自セッション識別子 (potr_service_open 時に決定) */
    cplat_timespec session_ts; /**< 自セッション開始時刻。 */
    uint32_t session_id;       /**< 自セッション識別子 (乱数)。 */

    /* 相手セッション追跡 (受信者が使用) */
    int peer_session_known;         /**< 相手セッションが初期化済みか (0: 未初期化)。 */
    cplat_timespec peer_session_ts; /**< 追跡中の相手セッション開始時刻。 */
    uint32_t peer_session_id;       /**< 追跡中の相手セッション識別子。 */

    /* 受信者: パスごとの送信者ポート キャッシュ (src_port=0 対応) */
    uint16_t peer_port[POTR_MAX_PATH]; /**< 各パスで観測した送信者ポート (NBO)。0 = 未観測。 */

    uint32_t peer_address[POTR_MAX_PATH]; /**< 受信で観測した送信者アドレス (NBO)。UDP 受信スレッドが所有。 */

    /* ヘルス チェック: 最終受信時刻 (受信者が使用。CLOCK_MONOTONIC 基準) */
    uint32_t _pad_last_recv;     /**< パディング (last_recv_ts を 8 [byte] 境界に揃える)。 */
    cplat_timespec last_recv_ts; /**< 最終受信時刻。tv_sec == 0 は未受信。 */

    /* 受信者: パスごとの最終受信時刻 (パス単位の peer_port クリア用。CLOCK_MONOTONIC 基準) */
    cplat_timespec path_last_recv_ts[POTR_MAX_PATH]; /**< パスごとの最終受信時刻。tv_sec == 0 は未受信。 */

    size_t frag_buf_len;      /**< フラグメント結合バッファーの現在のデータ長 [byte]。 */
    size_t frag_count;        /**< 結合中のフラグメント数。 */
    int frag_compressed;      /**< フラグメント受信中の圧縮フラグ (非 0: 圧縮あり)。 */
    uint32_t _pad_frag;       /**< パディング (frag_buf を 8 [byte] 境界に揃える)。 */
    uint8_t *frag_buf;        /**< フラグメント結合バッファー (動的確保。max_message_size バイト)。 */
    size_t compress_buf_size; /**< 圧縮・展開用バッファーのサイズ [byte]。送信時の圧縮先は呼び出しごとに確保します。 */
    uint8_t *crypto_buf;      /**< 送信スレッド専用の封緘先 (動的確保、ヘッダーを含む)。 */
    size_t crypto_buf_size;   /**< crypto_buf のサイズ [byte]。 */
    uint8_t *
        send_batch_plain_buf; /**< まとめ送り (TCP と UDP) で組み立てる平文ペイロード (動的確保、send_batch_cap 個 x max_payload バイト)。送信スレッドのみ使用。 */
    uint8_t *
        send_batch_wire_buf; /**< まとめ送り (TCP と UDP) の封緘結果の格納先 (動的確保、send_batch_cap 個 x crypto_buf_size バイト)。送信スレッドのみ使用。 */
    size_t
        send_batch_cap; /**< まとめ送り (TCP と UDP) で 1 回にまとめる外側パケットの上限数。0 はまとめ送りを使いません。 */
    uint8_t *recv_compress_buf; /**< 受信展開用バッファー (動的確保、compress_buf_size バイト)。 */
    uint8_t *recv_crypto_buf;   /**< 受信復号と UDP 再送平文の退避用バッファー (動的確保、crypto_buf_size バイト)。 */
    uint8_t *tcp_recv_buf
        [POTR_MAX_PATH]; /**< TCP 経路専用受信バッファー (動的確保、POTR_PACKET_HEADER_SIZE + max_payload バイト)。 */
    uint8_t *
        recv_buf; /**< 受信バッファー / 再送 wire 組立バッファー (動的確保。POTR_PACKET_HEADER_SIZE + max_payload バイト)。 */
    uint8_t *
        send_wire_buf; /**< 送信 wire 組立バッファー (動的確保。POTR_PACKET_HEADER_SIZE + max_payload バイト)。送信スレッドのみ使用。 */

    /* 非同期送信 (POTR_ROLE_SENDER のみ使用) */
    cplat_thread *send_thread; /**< 送信スレッド ハンドル。 */
    cplat_atomic_i32
        send_thread_running;   /**< 送信スレッド実行フラグ (1: 実行中, 0: 停止)。アトミックに読み書きします。 */
    uint32_t _pad_send_thread; /**< パディング (nack_dedup_buf を 8 [byte] 境界に揃える)。 */

    /* 送信者: NACK 重複抑制リング バッファー */
    potr_internal_nack_dedup_entry nack_dedup_buf[POTR_NACK_DEDUP_SLOTS]; /**< NACK 重複抑制エントリ配列。 */
    uint8_t nack_dedup_next;                                              /**< 次に書き込むスロット インデックス。 */
    uint8_t _pad_nack_dedup[7]; /**< パディング (reorder フィールドを 4 [byte] 境界に揃える)。 */
    int send_has_data;          /**< 現セッションで DATA を 1 件以上送信済みか (1: 送信済み, 0: 未送信)。 */
    cplat_atomic_i32
        close_requested;        /**< potr_service_close 開始後の新規送信禁止フラグ。アトミックに読み書きします。 */
    int tcp_close_waiting_ack;  /**< TCP close が FIN_ACK 待機中か。tcp_close_mutex の下でだけ読み書きします。 */
    int tcp_close_ack_received; /**< 期待する FIN_ACK を受信済みか。tcp_close_mutex の下でだけ読み書きします。 */
    uint32_t tcp_close_wait_target_seq;     /**< 待機中の FIN target 通番。 */
    uint32_t tcp_close_ack_seq;             /**< 受信済み FIN_ACK の ack_num。 */
    cplat_atomic_i32 tcp_peer_fin_received; /**< 1:1 TCP で相手の正常 FIN を受理済みか。アトミックに読み書きします。 */
    cplat_atomic_i32
        tcp_sent_after_peer_fin; /**< 1:1 TCP で相手 FIN 受理後に DATA を送信したか。アトミックに読み書きします。 */

    /* 受信者: リオーダー バッファー タイムアウト管理 (reorder_timeout_ms > 0 のときのみ使用) */
    int reorder_pending;                /**< リオーダー待機中か (1: 待機中、0: 待機なし)。 */
    uint32_t reorder_nack_num;          /**< 待機中の欠番通番。 */
    cplat_timespec reorder_deadline_ts; /**< タイムアウト期限 (CLOCK_MONOTONIC)。 */

    /* pending FIN 管理 (FIN を先受信したが受信ウィンドウが未追い付きの場合) */
    int pending_fin;         /**< FIN 受信ペンディング中 (1: 待機中, 0: なし)。 */
    uint32_t fin_target_seq; /**< FIN の ack_num に埋め込まれた受信完了目標 next_seq。 */

    potr_internal_send_queue send_queue; /**< 非同期送信キュー。 */

    /* N:1 マルチ ピア モード専用フィールド (is_multi_peer == 1 のときのみ有効) */
    int is_multi_peer;                 /**< 1: N:1 モード (src_addr/src_port 省略), 0: 1:1 モード。 */
    uint32_t _pad_multi_peer;          /**< パディング (peers を 8 [byte] 境界に揃える)。 */
    potr_internal_peer_context *peers; /**< ピア テーブル (動的確保。max_peers エントリ)。 */
    int max_peers;                     /**< ピア テーブル サイズ (service.max_peers から取得)。 */
    int n_peers;                       /**< 現在の接続ピア数。 */
    cplat_local_lock *peers_mutex;     /**< ピア テーブル保護用ミューテックス。 */
    potr_internal_slow_peer_reject_entry flow_slow_rejected
        [POTR_FLOW_SLOW_PEER_REJECT_MAX]; /**< 遅いピアとして切断したセッションの受け入れ拒否記録。peers_mutex で保護。 */
    uint64_t flow_slow_rejected_seq;      /**< 受け入れ拒否記録の連番。peers_mutex で保護。 */
    size_t flow_slow_rejected_count;      /**< 有効な受け入れ拒否記録の件数。peers_mutex で保護。 */
    uint32_t next_peer_id;                /**< 次に発行するピア ID (単調増加、初期値 1)。 */

    /*
     * --- TCP 接続管理 (POTR_TYPE_TCP / POTR_TYPE_TCP_BIDIR のみ有効) ---
     * tcp_active_paths は tcp_listen_sock (8 [byte] 境界) の前に置き、next_peer_id 直後の
     * 暗黙パディングを埋める。この並びにより tcp_send_mutex 側の明示パディングは不要になった。
     */
    cplat_atomic_i32 tcp_active_paths; /**< アクティブ TCP path 数 (0 = 全切断)。アトミックに読み書きします。 */
    cplat_socket tcp_listen_sock[POTR_MAX_PATH];         /**< RECEIVER: listen ソケット (path ごと)。 */
    cplat_socket_watch *tcp_listen_watch[POTR_MAX_PATH]; /**< RECEIVER: listen ソケット登録 (path ごと)。 */
    cplat_socket_wait_cancel
        *tcp_connect_cancel[POTR_MAX_PATH];            /**< 接続準備・accept の解除オブジェクト (path ごと)。 */
    cplat_socket tcp_conn_fd[POTR_MAX_PATH];           /**< アクティブ TCP 接続 fd (path ごと)。 */
    cplat_socket_watch *tcp_conn_watch[POTR_MAX_PATH]; /**< アクティブ TCP 接続の登録 (path ごと)。 */
    cplat_socket_wait_cancel
        *tcp_conn_cancel[POTR_MAX_PATH]; /**< アクティブ TCP 接続世代の解除オブジェクト (path ごと)。 */
    uint64_t tcp_conn_generation
        [POTR_MAX_PATH]; /**< 公開中の TCP 接続の世代番号 (0: 未公開)。tcp_lifecycle_mutex で保護。 */
    uint64_t tcp_next_generation[POTR_MAX_PATH]; /**< 次に発行する TCP 接続の世代番号。接続管理スレッドが更新。 */
    cplat_local_lock
        *tcp_lifecycle_mutex[POTR_MAX_PATH]; /**< TCP 接続世代の公開・閉じる要求を保護する短時間ロック (path ごと)。 */
    int tcp_conn_closing
        [POTR_MAX_PATH]; /**< 公開中の TCP 接続世代が閉じる途中か (1: 閉じる途中)。tcp_lifecycle_mutex で保護。 */
    cplat_atomic_u64 tcp_close_deadline_ms;     /**< TCP close の絶対期限 [ms] (単調時刻)。 */
    cplat_atomic_i32 tcp_close_deadline_active; /**< TCP close の絶対期限が公開済みか (1: 公開済み, 0: 未公開)。 */
    cplat_atomic_i32 tcp_close_timed_out;       /**< handle_begin_close 中に TCP close 期限を超過したか (1: 超過)。 */
    cplat_atomic_i32 tcp_publish_stopped; /**< サービス終了開始後に新しい TCP 接続の公開を禁止するか (1: 禁止)。 */
    int _pad_tcp_lifecycle;               /**< パディング。 */
    cplat_local_lock *tcp_send_mutex
        [POTR_MAX_PATH]; /**< TCP send() 排他制御 (path ごと)。送信スレッド・ヘルス チェック スレッド・recv スレッド競合防止。 */

    /* recv_window 保護 (TCP v2: 複数 recv スレッドが同一 recv_window にアクセスするため) */
    cplat_local_lock *recv_window_mutex; /**< recv_window 保護用ミューテックス。 */

    /*
     * TCP の解析・認証から配信・FIN 処理と受信状態初期化までを保護する。
     * ソケット読み取りとスレッド join 中は保持しない。
     * session_establish_mutex の次に tcp_recv_mutex を取得する。tcp_recv_mutex の内側では
     * recv_window_mutex、tcp_state_mutex、tcp_send_mutex、callback_mutex、send_window_mutex を取得できる。
     * tcp_state_mutex と send_window_mutex の両方を取得する場合は、この順序とする。
     * send_window_mutex と tcp_send_mutex の両方を取得する場合は、この順序とする。
     */
    cplat_local_lock *tcp_recv_mutex;

    /* connect/accept スレッド */
    cplat_thread
        *connect_thread[POTR_MAX_PATH]; /**< SENDER: connect スレッド。RECEIVER: accept スレッド。path ごと。 */
    cplat_atomic_i32 connect_thread_running
        [POTR_MAX_PATH]; /**< connect スレッド実行フラグ (1: 実行中, 0: 停止)。path ごと。アトミックに読み書きします。 */

    /* 切断通知 (recv/health スレッド → connect スレッドへの通知) */
    cplat_local_lock
        *tcp_state_mutex;        /**< tcp_state_cv 保護用ミューテックス。tcp_active_paths のカウンター更新も保護。 */
    cplat_condvar *tcp_state_cv; /**< 切断通知・reconnect sleep の中断用条件変数。 */
    cplat_local_lock *tcp_close_mutex; /**< tcp_close_cv 保護用ミューテックス。 */
    cplat_condvar *tcp_close_cv;       /**< FIN_ACK 待機解除用条件変数。 */

    /* PING 受信追跡 (TCP recv スレッドが参照・更新。両端 PING 受信タイムアウト監視に使用) */
    cplat_atomic_u64 tcp_last_ping_recv_ms
        [POTR_MAX_PATH]; /**< TCP PING 最終受信時刻 (ms, CLOCK_MONOTONIC 基準)。path ごと。接続確立時に現在時刻で初期化。受信タイムアウト判定に使用。アトミックに読み書きします。 */

    /* 送信バッファー満杯ログ抑制 (TCP v2 送信スレッド用) */
    /**
     * path ごとの送信バッファー満杯ログ抑制カウンター
     * (0: 抑制なし、1 から POTR_TCP_BUF_FULL_SUPPRESS_COUNT: 抑制中)。
     */
    int buf_full_suppress_cnt[POTR_MAX_PATH];

    /*
     * 相手端へ PING で通知済みの経路状態 (TCP のみ)。
     * 相手端は CONNECTED になる前に受信した DATA を破棄する。そこで、送信スレッドは DATA を書き込む前に、
     * 同じストリームへ最新の経路状態を書き込み済みであることを確かめる。tcp_send_mutex[path] で保護する。
     */
    uint8_t tcp_announced_ping_state
        [POTR_MAX_PATH][POTR_MAX_PATH];    /**< path ごとに最後に PING で書き込んだ経路状態 (POTR_PING_STATE_*)。 */
    int tcp_ping_announced[POTR_MAX_PATH]; /**< 現在の接続で tcp_announced_ping_state が有効か (1: 有効, 0: 未通知)。 */

    /*
     * TCP セッション確立排他制御 (RECEIVER TCP のみ使用)。
     * 複数 path の accept スレッドが並行して session_id 判定を行う際の競合を防ぐ。
     * potr_internal_connect_thread_start で初期化、potr_internal_connect_thread_stop で破棄する。
     */
    cplat_local_lock *session_establish_mutex;

    /*
     * 認証済みの TCP accept セッション。tcp_recv_mutex で保護する。
     * DATA による受信ウィンドウ初期化とは独立して保持する。
     */
    cplat_timespec tcp_accepted_session_ts;
    uint32_t tcp_accepted_session_id;
    int tcp_accepted_session_known;

    /*
     * TCP 先読みバッファー (path ごと)。
     * accept スレッドが session 判定のために読み取った最初の 1 パケット分のバイト列を
     * recv スレッドに引き渡す。accept スレッドが書き込み後に recv スレッドを起動するため
     * 書き込み→起動→読み出しの順序が保証され、mutex は不要である。
     * recv スレッドは起動直後に先読みパケットを処理し tcp_first_pkt_len[i] を 0 に戻す。
     */
    uint8_t *tcp_first_pkt_buf
        [POTR_MAX_PATH]; /**< 先読みパケット バッファー (動的確保、POTR_PACKET_HEADER_SIZE + max_payload バイト)。 */
    size_t tcp_first_pkt_len[POTR_MAX_PATH]; /**< 先読みパケットのバイト数 (0: 先読みなし)。 */

    /* path 単位スレッドの引数 (スレッド起動前に書き込み、スレッド生存中は不変) */
    potr_internal_path_thread_arg connect_args[POTR_MAX_PATH];  /**< connect/accept スレッド引数 (path ごと)。 */
    potr_internal_path_thread_arg tcp_recv_args[POTR_MAX_PATH]; /**< TCP 受信スレッド引数 (path ごと)。 */
    potr_internal_path_thread_arg health_args[POTR_MAX_PATH];   /**< TCP ヘルス チェック スレッド引数 (path ごと)。 */
};

/**
 *  @brief          N:1 モードのピアを、抑制の要求または送出上限を保持しているピアの数へ反映します。
 *
 *  抑制の要求 (flow_request_expire_ms) と送出上限 (flow_send_limit) のどちらかが 0 でないピアを、
 *  potr_context::flow_tracked_peers に 1 回だけ数えます。どちらも 0 に戻ったピアは数から外します。\n
 *  数が 0 の間は、どのピアも「止める状態」になりえないため、送信 API と送信スレッドはピアごとの判定を省きます。
 *  ピアの要求か送出上限を書き換えた後に、必ず呼び出してください。
 *
 *  @param[in,out]  ctx     コンテキスト。
 *  @param[in,out]  peer    ピア。
 *
 *  @par            スレッド セーフ
 *  呼び出し元が peers_mutex を保持していること。失敗モードのない更新のため共通結果コードの適用対象外。
 */
static inline void potr_internal_flow_control_peer_sync(potr_context *ctx, potr_internal_peer_context *peer)
{
    uint64_t state = peer->flow_send_limit & POTR_FLOW_SEND_LIMIT_STATE_MASK;
    int holding = (peer->flow_request_expire_ms != 0U || state == POTR_FLOW_SEND_LIMIT_UNNOTIFIED ||
                   state == POTR_FLOW_SEND_LIMIT_HELD);

    uint64_t ready = 0U;

    /*
     * パケット送出または通知受理後の値を一組で公開する。送出の途絶による許可の縮小を省略しないよう、
     * 記録は最後の DATA 送出から有効期限までだけ使う。保留が残っている間は順序を守るため使わない。
     */
    if (state == POTR_FLOW_SEND_LIMIT_HELD && peer->flow_request_expire_ms == 0U && peer->flow_deferred_entries == 0 &&
        peer->flow_limit_stalled_ms == 0U && peer->flow_last_data_send_ms != 0U &&
        (int32_t)((uint32_t)peer->flow_send_limit - peer->send_window.next_seq) > 0)
    {
        uint64_t deadline = peer->flow_last_data_send_ms + (uint64_t)ctx->flow_control_config.request_lifetime_ms;
        uint64_t epoch = peer->flow_last_data_send_ms >> 32U;
        uint64_t cached_epoch = cplat_atomic_load_u64(&ctx->flow_peer_ready_epoch, CPLAT_MEMORY_ORDER_ACQUIRE);

        /* 時刻の下位 32 ビットが循環したら、前の周期の全記録を無効にしてから新周期を公開する。 */
        if (epoch > cached_epoch)
        {
            size_t i;
            for (i = 0U; i < POTR_FLOW_PEER_READY_CACHE_SIZE; i++)
            {
                cplat_atomic_store_u64(&ctx->flow_peer_ready[i], 0U, CPLAT_MEMORY_ORDER_RELEASE);
            }
            cplat_atomic_store_u64(&ctx->flow_peer_ready_epoch, epoch, CPLAT_MEMORY_ORDER_RELEASE);
            cached_epoch = epoch;
        }
        if (epoch == cached_epoch && (deadline >> 32U) == epoch)
        {
            ready = ((uint64_t)peer->peer_id << 32U) | (uint64_t)(uint32_t)deadline;
        }
    }
    cplat_atomic_store_u64(&ctx->flow_peer_ready[peer->peer_id & (POTR_FLOW_PEER_READY_CACHE_SIZE - 1U)], ready,
                           CPLAT_MEMORY_ORDER_RELEASE);

    if (holding != 0 && peer->flow_tracked == 0)
    {
        peer->flow_tracked = 1;
        /* 加算前の値は使わないため、戻り値は明示的に破棄する。 */
        (void)cplat_atomic_fetch_add_i32(&ctx->flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    }
    else if (holding == 0 && peer->flow_tracked != 0)
    {
        peer->flow_tracked = 0;
        /* 減算前の値は使わないため、戻り値は明示的に破棄する。 */
        (void)cplat_atomic_fetch_sub_i32(&ctx->flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    }
}

/**
 *  @brief          解放するピアを、抑制の要求または送出上限を保持しているピアの数から外します。
 *  @param[in,out]  ctx     コンテキスト。
 *  @param[in,out]  peer    解放するピア。
 *
 *  @par            スレッド セーフ
 *  呼び出し元が peers_mutex を保持していること。失敗モードのない更新のため共通結果コードの適用対象外。
 */
static inline void potr_internal_flow_control_peer_untrack(potr_context *ctx, potr_internal_peer_context *peer)
{
    cplat_atomic_store_u64(&ctx->flow_peer_ready[peer->peer_id & (POTR_FLOW_PEER_READY_CACHE_SIZE - 1U)], 0U,
                           CPLAT_MEMORY_ORDER_RELEASE);
    if (peer->flow_tracked != 0)
    {
        peer->flow_tracked = 0;
        /* 減算前の値は使わないため、戻り値は明示的に破棄する。 */
        (void)cplat_atomic_fetch_sub_i32(&ctx->flow_tracked_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    }
}

/**
 *  @brief          N:1 モードのピアの妨げの記録と積算を消し、妨げているピアの数から外します。
 *  @param[in,out]  ctx     コンテキスト。
 *  @param[in,out]  peer    対象のピア。
 *
 *  @par            スレッド セーフ
 *  呼び出し元が peers_mutex を保持していること。失敗モードのない更新のため共通結果コードの適用対象外。
 */
static inline void potr_internal_flow_control_peer_clear_blocking(potr_context *ctx, potr_internal_peer_context *peer)
{
    if (peer->flow_blocking != 0)
    {
        peer->flow_blocking = 0;
        /* 減算前の値は使わないため、戻り値は明示的に破棄する。 */
        (void)cplat_atomic_fetch_sub_i32(&ctx->flow_blocking_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    }
    peer->flow_stall_accum_units = 0U;
    peer->flow_stall_last_ms = 0U;
    peer->flow_last_stopping = 0;
}

/**
 *  @brief          N:1 モードで、抑制の要求または送出上限を保持しているピアが 1 つもないかを返します。
 *
 *  1 を返す場合は、どのピアも「止める状態」でないため、ピアごとの判定 (時刻とロックの取得) を省けます。\n
 *  判定の直後に届いたフロー制御パケットは、次の判定から反映します (ピアごとの判定でも同じ時間差があります)。
 *
 *  @param[in]      ctx     コンテキスト。
 *  @return         ピアが 1 つもない場合は 1、それ以外は 0。失敗モードのない述語のため共通結果コードの適用対象外。
 *
 *  @par            スレッド セーフ
 *  任意のスレッドから呼べます。ロックを取得しません。
 */
static inline int potr_internal_flow_control_peers_idle(const potr_context *ctx)
{
    return cplat_atomic_load_i32(&ctx->flow_tracked_peers, CPLAT_MEMORY_ORDER_ACQUIRE) == 0;
}

#endif /* POTR_CONTEXT_H */
