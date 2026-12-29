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
#include <string.h>

#include <cplat/base/error.h>
#include <cplat/base/platform.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/clock/utc_time.h>
#include <cplat/sync/atomic.h>
#include <cplat/sync/sync.h>
#include <porter/porter_type.h>
#include <porter/potr_type_properties.h>
#include <porter/infra/time.h>

#include <porter/protocol/window.h>
#include <porter/protocol/config_member.h>
#include <porter/protocol/path_group.h>
#include <porter/protocol/receiver_report.h>
#include <porter/protocol/packet_seal.h>
#include <cplat/compress/compress.h>
#include <cplat/crypto/crypto.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/endpoint.h>
#include <cplat/net/socket.h>
#include <porter/infra/potr_send_limiter.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/security/certificate.h>
#include <porter/security/group_key.h>
#include <porter/security/group_key_renewal.h>
#include <porter/potr_flow_control.h>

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
    case POTR_TYPE_UNICAST_RAW_GROUP:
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

/** 片方向 TCP または再送を行う片方向 UDP ユニキャストの通信種別か判定します。 */
static inline int is_oneway_unicast_with_flow_control_type(potr_type t)
{
    return (t == POTR_TYPE_UNICAST) || (t == POTR_TYPE_TCP);
}

/** UDP の 1 対 1 で相互の PING による接続確立を待つか判定します。 */
static inline int type_uses_mutual_ping(potr_type t)
{
    return t == POTR_TYPE_UNICAST_BIDIR;
}

/** UDP で複数の相手に個別の送信ウィンドウを持つか判定します。 */
static inline int type_uses_multiple_peers(potr_type t)
{
    return t == POTR_TYPE_UNICAST_BIDIR_N1;
}

/** 両方向に DATA を送信する通信種別か判定します。 */
static inline int is_bidirectional_type(potr_type t)
{
    return is_bidirectional_udp_type(t) || (t == POTR_TYPE_TCP_BIDIR);
}

/** 単一の UDP ユニキャスト相手への DATA 送出時刻を記録するか判定します。 */
static inline int type_tracks_single_udp_send_time(potr_type t)
{
    return (t == POTR_TYPE_UNICAST) || (t == POTR_TYPE_UNICAST_BIDIR);
}

/** 送信 API で DATA を送信できるか判定します。 */
static inline int type_allows_data_send(potr_type t, potr_role role)
{
    return (role != POTR_ROLE_RECEIVER) || is_bidirectional_type(t) || is_group_type(t);
}

/** UDP の送信スレッドを使う側か判定します。 */
static inline int type_sends_udp_data(potr_type t, potr_role role)
{
    return (role == POTR_ROLE_SENDER) || is_bidirectional_udp_type(t) || (is_group_type(t) && !is_tcp_type(t));
}

/** TCP の送信スレッドを使う側か判定します。 */
static inline int type_sends_tcp_data(potr_type t, potr_role role)
{
    return (role == POTR_ROLE_SENDER) || (t == POTR_TYPE_TCP_BIDIR);
}

/** UDP の受信スレッドでハンドル宛ての DATA を受信する側か判定します。 */
static inline int type_receives_udp_data(potr_type t, potr_role role)
{
    return (role == POTR_ROLE_RECEIVER) || type_uses_mutual_ping(t) || (is_group_type(t) && !is_tcp_type(t));
}

/** UDP の送信先をハンドルに設定する側か判定します。 */
static inline int type_uses_udp_destination(potr_type t, potr_role role)
{
    return (role == POTR_ROLE_SENDER) || type_uses_mutual_ping(t);
}

/** RAW を含む片方向 UDP の送信者か判定します。 */
static inline int is_oneway_udp_sender(potr_type t, potr_role role)
{
    return (role == POTR_ROLE_SENDER) && is_oneway_udp_type(t);
}

/** 片方向 UDP で受信報告を送る側か判定します。 */
static inline int type_sends_receiver_reports(potr_type t, potr_role role)
{
    return (role == POTR_ROLE_RECEIVER) && is_oneway_udp_type(t) && !is_raw_type(t);
}

/** UDP の相互接続で相手の宛先を動的に学習できる側か判定します。 */
static inline int type_learns_udp_destination(potr_type t, potr_role role)
{
    return (role == POTR_ROLE_RECEIVER) && type_uses_mutual_ping(t);
}

/** 共通宛先で再送を行う UDP の送信者か判定します。 */
static inline int is_shared_destination_sender(potr_type t, potr_role role)
{
    return (role == POTR_ROLE_SENDER) && type_uses_shared_destination(t);
}

/** 共通宛先で再送を行う UDP の受信者か判定します。 */
static inline int is_shared_destination_receiver(potr_type t, potr_role role)
{
    return (role == POTR_ROLE_RECEIVER) && type_uses_shared_destination(t);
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
static inline void fill_path_ping_state(cplat_atomic_u8 *dst, potr_ping_state value, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++)
    {
        cplat_atomic_store_u8(&dst[i], (uint8_t)value, CPLAT_MEMORY_ORDER_RELAXED);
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

/** 再送または REJECT の送出に使った送出番号と経路の数です。 */
typedef struct potr_internal_nack_sent
{
    potr_internal_u128 counter; /**< 最後の経路で使った完全な送出番号。path_count が 0 の場合は使いません。 */
    uint32_t path_count;        /**< 送った経路の数。0 は、どの経路にも送っていないことを表します。 */
    uint32_t _pad;              /**< パディング (構造体を 8 [byte] 境界に揃える)。 */
} potr_internal_nack_sent;

/** NACK 重複抑制バッファーの 1 エントリ。 */
typedef struct potr_internal_nack_dedup_entry
{
    uint32_t ack_num;                                   /**< 再送または REJECT した ack_num。 */
    uint32_t _pad;                                      /**< パディング (sent を 8 [byte] 境界に揃える)。 */
    potr_internal_nack_sent sent;                       /**< 再送または REJECT の送出番号と経路の数。 */
    potr_internal_optional_monotonic_time processed_at; /**< 処理時刻。未設定は未使用スロット。 */
} potr_internal_nack_dedup_entry;

/**
 *  @brief          再送または REJECT した通番、送出番号、時刻を、NACK 重複抑制バッファーへ記録します。
 *  @param[in,out]  entries      NACK 重複抑制バッファー (POTR_NACK_DEDUP_SLOTS 要素)。
 *  @param[in,out]  next         次に書き込むスロット。
 *  @param[in]      ack_num      再送または REJECT した ack_num。
 *  @param[in]      sent         再送または REJECT の送出番号と経路の数。
 *  @param[in]      processed_at 再送または REJECT した時刻。
 *
 *  最も古いスロットから順に上書きします。\n
 *  再送は送信スレッド、REJECT は受信スレッドが記録するため、呼び出し元は send_window_mutex を保持してください。
 */
static inline void potr_internal_nack_dedup_record(potr_internal_nack_dedup_entry *entries, uint8_t *next,
                                                   uint32_t ack_num, potr_internal_nack_sent sent,
                                                   cplat_monotonic_time processed_at)
{
    entries[*next].ack_num = ack_num;
    entries[*next].sent = sent;
    potr_internal_optional_monotonic_time_set(&entries[*next].processed_at, processed_at);
    *next = (uint8_t)((*next + 1U) % POTR_NACK_DEDUP_SLOTS);
}

/**
 *  @brief          1 つの経路へ送る再送または REJECT の送出番号を加えます。
 *  @param[in,out]  sent    送出番号と経路の数。最初の経路の前に 0 で初期化してください。
 *  @param[in,out]  session 封緘に使った自セッションの送出状態。
 *  @param[in]      wire    封緘したワイヤー (POTR_PACKET_HEADER_SIZE [byte] 以上)。
 */
static inline void potr_internal_nack_sent_add(potr_internal_nack_sent *sent, potr_internal_tx_session *session,
                                               const uint8_t *wire)
{
    /* 封緘で確保した番号は使用済みの範囲に必ず含まれ、失敗しないため、戻り値は明示的に破棄する。 */
    (void)potr_internal_tx_session_resolve_counter(session, wire + POTR_PKT_OFF_TX_COUNTER_HIGH, &sent->counter);
    sent->path_count++;
}

/** GROUP の受信ウィンドウの基点を、次の有効な PING/DATA で合わせ直すかです。 */
typedef enum potr_internal_recv_rebase
{
    POTR_INTERNAL_RECV_REBASE_NONE = 0, /**< 合わせ直しません。現在の基点で受信を続けます。 */
    POTR_INTERNAL_RECV_REBASE_ANY = 1   /**< 次の通番を基点にします (受信の状態を確保した直後と作り直した直後)。 */
} potr_internal_recv_rebase;

/** RAW の受信で飛ばした欠番を、切断と接続で利用側へ通知したかです。 */
typedef enum potr_internal_gap_notice
{
    POTR_INTERNAL_GAP_NOTICE_NONE = 0, /**< 最後に渡した DATA の後に、飛ばした欠番がありません。 */
    POTR_INTERNAL_GAP_NOTICE_PENDING =
        1, /**< 飛ばした欠番があり、まだ通知していません。次の DATA の直前に通知します。 */
    POTR_INTERNAL_GAP_NOTICE_NOTIFIED = 2 /**< 飛ばした欠番を通知済みです。次の DATA を渡すまで、再び通知しません。 */
} potr_internal_gap_notice;

/**
 *  受信ウィンドウの先頭の欠番について、再送を待つ状態です。
 *
 *  受信スレッドだけが読み書きします。\n
 *  再送をする UDP の通信種別だけが使います。
 */
typedef struct potr_internal_resend_wait
{
    cplat_monotonic_time requested_at; /**< 先頭の欠番の再送を最初に求めた時刻。 */
    cplat_monotonic_time deadline;     /**< 再送を待つ期限。 */
    cplat_monotonic_time retry_at;     /**< 期限の前に、同じ通番の再送を次に求め直す時刻。 */
    uint64_t backlog_end[POTR_MAX_PATH]; /**< 期限を過ぎた時点で届いていたデータグラムを読み終える位置 (potr_context の
                                              recv_backlog_read と比べる)。is_expired が 1 の間だけ有効。 */
    uint32_t seq;           /**< 再送を待っている欠番の通番。 */
    uint32_t requested_end; /**< 再送を求めた最大の通番の次。 */
    int is_waiting;         /**< 再送を待っているか (1: 待機中、0: 待機なし)。0 の間、ほかの値は無効。 */
    int is_expired;         /**< 期限を過ぎ、届いているデータグラムを読み終えるのを待っているか。 */
} potr_internal_resend_wait;

/**
 *  UDP の監視の期限を過ぎた経路について、届いているデータグラムを読み終えるのを待つ状態です。受信スレッドだけが
 *  読み書きします。
 */
typedef struct potr_internal_health_backlog
{
    uint64_t end[POTR_MAX_PATH]; /**< 期限を過ぎた時点で届いていたデータグラムを読み終える位置 (potr_context の
                                      recv_backlog_read と比べる)。is_expired が 1 の経路だけ有効。 */
    uint8_t is_expired[POTR_MAX_PATH]; /**< 期限を過ぎ、end を決めたか。 */
} potr_internal_health_backlog;

/**
 *  受信ウィンドウの欠番の待機と、RAW で飛ばした欠番の通知の状態です。受信スレッドだけが読み書きします。
 *  受信の状態を作り直すときは、potr_internal_recv_gap_clear() で初期化します。
 */
typedef struct potr_internal_recv_gap
{
    cplat_monotonic_time deadline;   /**< 欠番を待つ期限。pending が 1 の間だけ有効。 */
    int pending;                     /**< 欠番を待っているか (1: 待機中、0: 待機なし)。 */
    uint32_t nack_num;               /**< 待っている欠番の通番。 */
    int has_sent_end;                /**< RAW で、PING または保留中の FIN から、送信済みの終わりを知っているか。 */
    uint32_t sent_end_seq;           /**< 送信済みの終わり (送信側が次に割り当てる通番)。 */
    potr_internal_gap_notice notice; /**< RAW で飛ばした欠番の通知の状態。 */
    uint8_t sent_end_paths;          /**< sent_end_seq を示した PING または FIN を受けた経路の印。 */
    uint8_t _pad[3];                 /**< 4 [byte] アラインメント用の明示パディングです。 */
    potr_internal_resend_wait resend_wait; /**< 先頭の欠番の再送を待つ状態。 */
} potr_internal_recv_gap;

/** 欠番の待機と通知の状態を、待機なし・未検出へ初期化します。 */
static inline void potr_internal_recv_gap_clear(potr_internal_recv_gap *gap)
{
    memset(gap, 0, sizeof(*gap));
}

/**
 *  GROUP の相手を切断した種別です。\n
 *  どちらの種別でも、受け取った最大の完全な番号を時間では忘れず、同じセッションのより大きい番号のパケットだけを受け入れます。
 */
typedef enum potr_internal_released_kind
{
    POTR_INTERNAL_RELEASED_NONE = 0,    /**< 切断していない。 */
    POTR_INTERNAL_RELEASED_EXPIRED = 1, /**< 監視の期限切れ。同じセッションのより大きい番号をすぐに受け入れる。 */
    POTR_INTERNAL_RELEASED_CLOSED = 2   /**< FIN の受信。監視の期限の間は、同じセッションを受け入れない。 */
} potr_internal_released_kind;

/** UDP の送出が OS に拒まれている、1 つの宛先の状態です。診断ログの出力に使います。 */
typedef struct potr_internal_udp_send_refusal
{
    cplat_ipv4_endpoint endpoint;     /**< 宛先。 */
    cplat_monotonic_time reported_at; /**< 最後に出力した時刻。 */
    uint64_t unreported_count;        /**< 最後の出力の後に拒まれた件数。 */
    uint64_t total_count;             /**< 拒まれ始めてからの件数。 */
    cplat_error detail;               /**< 最後に出力した失敗の詳細。 */
    int result;                       /**< 最後に出力した失敗の結果コード。 */
    int _pad;                         /**< パディング (構造体サイズを 8 [byte] の倍数に揃える)。 */
} potr_internal_udp_send_refusal;

/** 1 つの経路で、UDP の送出が OS に拒まれている宛先の一覧です。udp_send_mutex で保護します。 */
typedef struct potr_internal_udp_send_refusals
{
    potr_internal_udp_send_refusal *entries; /**< 状態の配列。拒まれた宛先がまだない場合は NULL。 */
    uint32_t count;                          /**< 拒まれている宛先の数。 */
    uint32_t capacity;                       /**< entries の要素数。 */
} potr_internal_udp_send_refusals;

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
    int _pad_active;      /**< 8 [byte] アラインメント用の明示パディングです。 */

    potr_internal_certificate_state certificate; /**< 方向別の鍵と相互認証。certificate_mutex で保護。 */
    potr_internal_tx_session tx_session;         /**< 自セッションの送出状態。 */
    potr_internal_replay_window replay_window;   /**< 相手セッションの認証済み受信記録。 */
    potr_internal_accepted_counter
        accepted_counter; /**< 相手セッションから受け入れたパケットの最大の送出番号。UDP 受信スレッドだけが使用。 */

    potr_internal_path_group_state path_group_state; /**< ピアの選択状態。callback_mutex で保護。 */

    /* 自セッション (このピア宛の送信に使用) */
    uint32_t session_id;       /**< 自セッション識別子 (乱数)。 */
    uint32_t _pad_session;     /**< パディング (session_ts を 8 [byte] 境界に揃える)。 */
    cplat_utc_time session_ts; /**< 自セッション開始時刻。 */

    /* ピア セッション追跡 */
    uint32_t peer_session_id;       /**< 追跡中のピア セッション識別子。 */
    int peer_session_known;         /**< ピア セッションが初期化済みか (0: 未初期化)。 */
    cplat_utc_time peer_session_ts; /**< 追跡中のピア セッション開始時刻。 */

    /* 送受信ウィンドウ (ピアごと独立) */
    potr_internal_window send_window;    /**< 送信ウィンドウ (NACK 再送用)。 */
    cplat_local_lock *send_window_mutex; /**< send_window 保護 (送信・受信・ヘルス チェック スレッド競合)。 */
    potr_internal_window recv_window;    /**< 受信ウィンドウ (順序整列)。 */
    int send_has_data;                   /**< 現セッションで DATA を 1 件以上送信済みか (1: 送信済み, 0: 未送信)。 */
    int send_lost_result; /**< 途中の断片を送れなかったメッセージの残りを捨てている間は、その理由。peers_mutex で保護。 */

    /* フラグメント結合 (ピアごと独立) */
    uint8_t *frag_buf;   /**< フラグメント結合バッファー (動的確保)。 */
    size_t frag_buf_size; /**< 現在のデータ長。 */
    size_t frag_packet_count; /**< 結合中のフラグメントが届いたパケットの数。 */
    int frag_compressed; /**< 圧縮フラグ (非 0: 圧縮あり)。 */

    /* ヘルス チェック */
    cplat_atomic_i32 health_alive; /**< 疎通状態 (1: alive, 0: dead/未接続)。アトミックに読み書きします。 */
    int path_logical_alive
        [POTR_MAX_PATH]; /**< パスごとの論理接続状態 (1: connected, 0: disconnected)。callback_mutex で保護。 */
    cplat_atomic_u8 path_ping_state
        [POTR_MAX_PATH]; /**< 自端の各パス PING 受信状態 (POTR_PING_STATE_*)。受信スレッドが更新し、ヘルス チェック スレッドが読み取ります。アトミックに読み書きします。 */
    uint8_t remote_path_ping_state
        [POTR_MAX_PATH]; /**< 相手端から PING ペイロードで受信した各パス受信状態 (POTR_PING_STATE_*)。 */
    potr_internal_optional_monotonic_time last_recv_at; /**< 最終受信時刻。未設定は未受信。 */
    potr_internal_optional_monotonic_time
        flow_request_expire_at; /**< このピアから受けた抑制の要求の期限。未設定は要求なし。peers_mutex で保護。 */
    uint64_t flow_send_limit; /**< このピアの送出上限の状態と通番の組 (POTR_FLOW_SEND_LIMIT_*)。peers_mutex で保護。 */
    potr_internal_optional_monotonic_time
        flow_first_limit_at; /**< 未通知または相手なしから最初に送出上限を受理した時刻。未設定は未受理。peers_mutex で保護。 */
    cplat_monotonic_time
        flow_limit_received_at; /**< このピアから最後にフロー制御パケットを受けた時刻。peers_mutex で保護。 */
    cplat_monotonic_time
        flow_last_packet_at; /**< このピアから最後に何らかのパケットを受けた時刻。peers_mutex で保護。 */
    potr_internal_optional_monotonic_time
        flow_limit_stalled_at; /**< このピア宛の送出が送出上限に達して止まった時刻。未設定は送信可能。peers_mutex で保護。 */
    potr_internal_optional_monotonic_time
        flow_query_next_at; /**< このピアへ次に問い合わせを送出する時刻。未設定は予定なし。peers_mutex で保護。 */
    cplat_timespan flow_query_interval; /**< このピアへの現在の問い合わせ間隔。peers_mutex で保護。 */
    potr_internal_optional_monotonic_time
        flow_last_data_send_at; /**< このピアへ最後に DATA を送出した単調増加時刻。未設定は未送出。peers_mutex で保護。 */
    cplat_timespan
        flow_stall_accum; /**< N:1 サーバーで、妨げが起きた時点からこのピアが止める状態である時間の積算。peers_mutex で保護。 */
    potr_internal_optional_monotonic_time
        flow_stall_last_at; /**< 最後にこのピアの積算を更新した時刻。未設定は未記録。peers_mutex で保護。 */
    potr_internal_optional_monotonic_time
        flow_deferred_since_at; /**< このピア宛に保留エントリが発生した時刻。未設定は保留なし。peers_mutex で保護。 */
    int flow_deferred_entries;  /**< 送信スレッドが保留している、このピア宛のエントリ数。peers_mutex で保護。 */
    int flow_tracked;  /**< potr_context::flow_tracked_peers に数えているか (1: 数えている)。peers_mutex で保護。 */
    int flow_blocking; /**< ほかのピアへの送信を妨げている記録があるか (1: 記録中)。peers_mutex で保護。 */
    potr_internal_flow_stall_kind
        flow_last_stall; /**< N:1 の前回積算判定時点の状態 (止める状態か、積算を据え置くか)。peers_mutex で保護。 */
    uint8_t flow_stall_accum_decay_remainder; /**< 1/9 [ns] 未満の積算端数 (0..8)。peers_mutex で保護。 */
    uint8_t
        flow_request_reasons; /**< このピアから最後に受けた抑制の要求の理由 (POTR_FLOW_CONTROL_REASON_*)。要求なしでは 0。peers_mutex で保護。 */
    uint8_t _pad_flow_stall_accum[6]; /**< パディング。 */

    /* NACK 重複抑制 */
    potr_internal_nack_dedup_entry
        nack_dedup_buf[POTR_NACK_DEDUP_SLOTS]; /**< NACK 重複抑制バッファー。send_window_mutex で保護。 */
    uint8_t nack_dedup_next;                   /**< 次に書き込むスロット。send_window_mutex で保護。 */
    uint8_t _pad_recv_gap[7]; /**< パディング (recv_gap を 8 [byte] 境界に揃える)。 */

    potr_internal_recv_gap recv_gap; /**< 受信ウィンドウの欠番の待機と通知の状態。 */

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
    int n_paths;         /**< アクティブ パス数。ループ境界には使わず管理カウンターとして使用します。 */
    cplat_atomic_u32
        payload_limit; /**< このピアが知らせた「自局の上限」[byte]。0 は不明。受信スレッドが書き、potr_internal_send_payload_limit() で読みます。 */
    potr_internal_optional_monotonic_time
        path_last_recv_at[POTR_MAX_PATH]; /**< パスごとの最終受信時刻。未設定は未受信。 */
    potr_internal_health_backlog
        health_backlog; /**< 監視の期限の後に、届いているデータグラムを読み終えるのを待つ状態。 */

    /* GROUP 固有フィールド (is_group_type(ctx->service.type) のとき有効) */
    uint32_t member_id;       /**< 相手のメンバー ID。 */
    int is_fixed;             /**< 1: 固定メンバー (open 時に作成し常駐)、0: 範囲の端局 (認識時に作成し切断で解放)。 */
    int recv_allocated;       /**< 1: 受信状態 (recv_window, frag_buf) を確保済み、0: 未確保。 */
    potr_internal_released_kind
        released_kind;       /**< 固定の相手を切断した種別。切断の後に有効なパケットを受け入れるまで保持。 */
    int cert_pending_notify; /**< 証明書方式でハンドシェイク完了後、最初の有効な PING/DATA 受信前か。 */
    potr_internal_recv_rebase recv_rebase;   /**< 次の有効な PING/DATA で受信ウィンドウの基点を合わせ直すか。 */
    cplat_monotonic_time released_expire_at; /**< 固定の相手の切断から監視の期限が過ぎる時刻。 */
    uint8_t learned_path[POTR_MAX_PATH];     /**< 範囲の端局で過去に学習した経路の印。 */
    cplat_ipv4_endpoint learned_addr[POTR_MAX_PATH]; /**< 範囲の端局で過去に学習した送信元アドレス。 */
    uint64_t send_drop_epoch;                        /**< 未送信データの破棄を検出する世代番号。peers_mutex で保護。 */
    uint64_t
        blocked_drop_epoch; /**< 閉塞で未送信データを破棄した時点の send_drop_epoch。0 は破棄なし。これより小さい世代のデータの結果は POTR_ERR_BLOCKED とする。peers_mutex で保護。 */
    uint32_t blocked_paths; /**< この相手との通信を閉塞している経路のビット。peers_mutex で保護。 */
    uint32_t _pad_blocked;  /**< パディング。 */
} potr_internal_peer_context;

/** GROUP 名簿の所有コピー 1 要素です。 */
typedef struct potr_internal_group_member
{
    uint32_t member_id;                                 /**< メンバー ID。 */
    int is_range;                                       /**< いずれかの経路が CIDR 指定なら 1。 */
    uint8_t path_present[POTR_MAX_PATH];                /**< 経路が設定されているか (1: 有効)。 */
    potr_internal_ipv4_range path_range[POTR_MAX_PATH]; /**< 経路ごとの解析済みアドレスまたは範囲。 */
    char *cert_name;                                    /**< 所有する期待証明書名コピー。省略時は NULL。 */
} potr_internal_group_member;

/** 範囲の端局の解放済みセッション記録 1 件です。 */
typedef struct potr_internal_released_session_entry
{
    int active;                       /**< 1: 有効、0: 空き。 */
    potr_internal_released_kind kind; /**< 記録の種別。 */
    uint32_t member_id;               /**< メンバー ID。 */
    uint32_t session_id;              /**< セッション識別子。 */
    cplat_utc_time session_ts;        /**< セッション開始時刻。 */
    potr_internal_u128 max_counter;   /**< 認証を通過した最大の完全な送出番号。時間では忘れない。 */
    cplat_monotonic_time created_at;  /**< 登録時刻 (枠が足りないときに、古い順に捨てる基準)。 */
    cplat_monotonic_time expire_at;   /**< 切断から監視の期限が過ぎる時刻。 */
    potr_peer_id blocked_peer_id;     /**< 閉塞で解放したピアの識別子。閉塞以外で解放した場合は POTR_PEER_NA。 */
    cplat_ipv4_endpoint blocked_addr[POTR_MAX_PATH]; /**< 閉塞で解放したピアの経路ごとのアドレス。 */
} potr_internal_released_session_entry;

/** 閉塞の記録 1 件です。potr_internal_block_table::mutex で保護します。 */
typedef struct potr_internal_block_record
{
    struct potr_internal_block_record *next; /**< 次の記録。末尾では NULL。 */
    uint32_t member_id;                      /**< 相手のメンバー ID。すべての相手では 0。 */
    int path_index;                          /**< 経路番号。すべての経路では POTR_INTERNAL_BLOCK_ALL_PATHS。 */
    uint32_t address;                        /**< 閉塞したときに指定した端局のアドレス (NBO)。指定がない場合は 0。 */
    uint32_t path_address[POTR_MAX_PATH];    /**< 同じ端局と分かった経路ごとのアドレス (NBO)。不明な経路では 0。 */
    uint32_t session_id;               /**< 同じ端局と分かったセッションの識別子。session_known が 1 の場合に有効。 */
    int session_known;                 /**< 端局のセッションが分かっているか (1: 分かっている)。 */
    int _pad;                          /**< 8 [byte] アラインメント用の明示パディングです。 */
    cplat_utc_time session_ts;         /**< 同じ端局と分かったセッションの開始時刻。 */
    char address_text[POTR_ADDR_SIZE]; /**< 閉塞したときに指定したアドレスの文字列。指定がない場合は空文字列。 */
} potr_internal_block_record;

/** 閉塞の記録と、記録を通信へ反映する状態です。 */
typedef struct potr_internal_block_table
{
    cplat_local_lock
        *operation_mutex;    /**< 閉塞と解除の操作を 1 つずつ処理するロック。GROUP では peers_mutex を使います。 */
    cplat_local_lock *mutex; /**< 記録を保護する末端のロック。内側でほかのロックを取得しません。 */
    potr_internal_block_record *first; /**< 閉塞した順に並べた記録の先頭。 */
    potr_internal_block_record *last;  /**< 閉塞した順に並べた記録の末尾。 */
    size_t count;                      /**< 記録の件数。 */
    cplat_atomic_i32
        active; /**< 記録が 1 件以上あるか (1: ある)。閉塞のない通信で mutex を取得しないために使います。 */
    cplat_atomic_u32 service_paths; /**< すべての相手を対象に閉塞している経路のビット。 */
    cplat_atomic_u32
        pending_paths; /**< 通信を担うスレッドが、閉塞を反映する経路のビット。UDP の受信役では切断の処理を行う経路 (POTR_INTERNAL_BLOCK_PENDING_SERVICE は全経路の閉塞)、TCP の送信役では解除した後に接続を試みる経路です。 */
    uint32_t _pad;     /**< 8 [byte] アラインメント用の明示パディングです。 */
} potr_internal_block_table;

/** GROUP 証明書方式の認証前の仮の枠 1 件です。 */
typedef struct potr_internal_group_handshake_slot
{
    int active;                                  /**< 1: 使用中、0: 空き。 */
    uint32_t member_id;                          /**< 相手のメンバー ID。 */
    uint32_t peer_session_id;                    /**< 相手のセッション識別子。 */
    int is_initiator;                            /**< 自局が DTLS 開始側なら 1。 */
    cplat_utc_time peer_session_ts;              /**< 相手のセッション開始時刻。 */
    cplat_ipv4_endpoint origin[POTR_MAX_PATH];   /**< 受信経路ごとの送信元アドレス。 */
    potr_internal_certificate_state certificate; /**< ハンドシェイク状態。 */
    cplat_monotonic_time created_at; /**< 枠を確保した時刻。接続の求めで ClientHello を送り直した場合は、その時刻。 */
} potr_internal_group_handshake_slot;

/** 型付き時刻をロック外で読む N:1 送出可能キャッシュのスナップショット。 */
typedef struct potr_internal_flow_peer_ready_entry
{
    cplat_atomic_u64 sequence;             /**< 64-bit seqlock 世代。奇数は書込み中、偶数は安定した値を示します。 */
    cplat_atomic_u64 peer_id;              /**< ピア ID (64 ビット)。 */
    cplat_atomic_u64 deadline_seconds;     /**< 単調時刻の秒部。 */
    cplat_atomic_u64 deadline_nanoseconds; /**< 単調時刻のナノ秒部。無効時は POTR_FLOW_PEER_READY_NANOSECONDS_NONE。 */
} potr_internal_flow_peer_ready_entry;

/*
 * sequence と payload の全操作を sequence-consistent にして、C の全 atomic object に共通する順序で snapshot を検証します。
 * acquire/release を sequence だけに使い payload を relaxed にすると、同じ偶数 sequence の読み取りから
 * payload 全体の一貫性を導けません。payload もすべて release で書き acquire で読めば導けますが、
 * 通信全体の速さに差が表れず、順序の誤りは x86 の試験で見つけられないため、正しさの説明が最も単純な
 * sequence-consistent を使います。
 */
/** 単調増加時刻を全域で保持し、一貫した値を読み出すための seqlock です。 */
typedef struct potr_internal_atomic_monotonic_time
{
    cplat_atomic_u64 sequence;    /**< 奇数は書込み中、偶数は安定した値を示します。 */
    cplat_atomic_u64 seconds;     /**< tv_sec の非負 signed 64-bit 値をそのまま保持します。 */
    cplat_atomic_u64 nanoseconds; /**< tv_nsec を保持します。 */
} potr_internal_atomic_monotonic_time;

/** 型付き単調増加時刻を全域で保管します。負の秒部と正規範囲外のナノ秒部は拒否します。 */
static inline int potr_internal_monotonic_atomic_time_store(potr_internal_atomic_monotonic_time *target,
                                                            cplat_monotonic_time value)
{
    uint64_t sequence;

    if (target == NULL)
    {
        return CPLAT_ERR_INVALID_ARGUMENT;
    }

    if (value.tv_sec < 0 || value.tv_nsec < 0 || value.tv_nsec >= 1000000000LL)
    {
        return CPLAT_ERR_OUT_OF_RANGE;
    }

    for (;;)
    {
        sequence = cplat_atomic_load_u64(&target->sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
        uint64_t expected = sequence;
        if ((sequence & 1U) == 0U && cplat_atomic_compare_exchange_u64(&target->sequence, &expected, sequence + 1U,
                                                                       CPLAT_MEMORY_ORDER_SEQ_CST) != 0)
        {
            break;
        }
    }

    cplat_atomic_store_u64(&target->seconds, (uint64_t)value.tv_sec, CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&target->nanoseconds, (uint64_t)value.tv_nsec, CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&target->sequence, sequence + 2U, CPLAT_MEMORY_ORDER_SEQ_CST);

    return CPLAT_OK;
}

/** ロック フリー保管値から一貫した型付き単調増加時刻を読み取ります。 */
static inline int potr_internal_monotonic_atomic_time_load(const potr_internal_atomic_monotonic_time *source,
                                                           cplat_monotonic_time *value_out)
{
    uint64_t first;
    uint64_t second;
    uint64_t seconds;
    uint64_t nanoseconds;

    if (source == NULL || value_out == NULL)
    {
        return CPLAT_ERR_INVALID_ARGUMENT;
    }

    for (;;)
    {
        first = cplat_atomic_load_u64(&source->sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
        if ((first & 1U) != 0U)
        {
            continue;
        }

        seconds = cplat_atomic_load_u64(&source->seconds, CPLAT_MEMORY_ORDER_SEQ_CST);
        nanoseconds = cplat_atomic_load_u64(&source->nanoseconds, CPLAT_MEMORY_ORDER_SEQ_CST);
        second = cplat_atomic_load_u64(&source->sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
        if (first == second)
        {
            break;
        }
    }

    if (nanoseconds >= 1000000000U || seconds > INT64_MAX)
    {
        return CPLAT_ERR_UNKNOWN;
    }

    value_out->tv_sec = (int64_t)seconds;
    value_out->tv_nsec = (int64_t)nanoseconds;

    return CPLAT_OK;
}

/**
 *  @brief  設定済みかどうかを、単調増加時刻と同じ世代で保持する seqlock です。
 *
 *  有効状態を値と同じ sequence の世代で読み書きし、未設定と時刻を取り違えない一貫したスナップショットを返します。
 */
typedef struct potr_internal_atomic_optional_monotonic_time
{
    cplat_atomic_u64 sequence;    /**< 奇数は書込み中、偶数は安定した値を示します。 */
    cplat_atomic_u64 seconds;     /**< tv_sec の非負 signed 64-bit 値をそのまま保持します。 */
    cplat_atomic_u64 nanoseconds; /**< tv_nsec を保持します。 */
    cplat_atomic_u64 is_set;      /**< 1: 設定済み / 0: 未設定。sequence の同じ偶数世代で値と一緒に検証します。 */
} potr_internal_atomic_optional_monotonic_time;

/** 有効状態付きの単調増加時刻を全域で保管します。設定済みの負の秒部と正規範囲外のナノ秒部は拒否します。 */
static inline int
potr_internal_atomic_optional_monotonic_time_store(potr_internal_atomic_optional_monotonic_time *target,
                                                   potr_internal_optional_monotonic_time value)
{
    uint64_t sequence;
    uint64_t seconds = 0U;
    uint64_t nanoseconds = 0U;
    uint64_t is_set = 0U;

    if (target == NULL)
    {
        return CPLAT_ERR_INVALID_ARGUMENT;
    }

    if (value.is_set)
    {
        if (value.value.tv_sec < 0 || value.value.tv_nsec < 0 || value.value.tv_nsec >= 1000000000LL)
        {
            return CPLAT_ERR_OUT_OF_RANGE;
        }

        seconds = (uint64_t)value.value.tv_sec;
        nanoseconds = (uint64_t)value.value.tv_nsec;
        is_set = 1U;
    }

    for (;;)
    {
        sequence = cplat_atomic_load_u64(&target->sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
        uint64_t expected = sequence;
        if ((sequence & 1U) == 0U && cplat_atomic_compare_exchange_u64(&target->sequence, &expected, sequence + 1U,
                                                                       CPLAT_MEMORY_ORDER_SEQ_CST) != 0)
        {
            break;
        }
    }

    cplat_atomic_store_u64(&target->seconds, seconds, CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&target->nanoseconds, nanoseconds, CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&target->is_set, is_set, CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&target->sequence, sequence + 2U, CPLAT_MEMORY_ORDER_SEQ_CST);

    return CPLAT_OK;
}

/** ロック フリー保管値から、一貫した有効状態付きの単調増加時刻を読み取ります。 */
static inline int
potr_internal_atomic_optional_monotonic_time_load(const potr_internal_atomic_optional_monotonic_time *source,
                                                  potr_internal_optional_monotonic_time *value_out)
{
    uint64_t first;
    uint64_t second;
    uint64_t seconds;
    uint64_t nanoseconds;
    uint64_t is_set;
    cplat_monotonic_time value;

    if (source == NULL || value_out == NULL)
    {
        return CPLAT_ERR_INVALID_ARGUMENT;
    }

    for (;;)
    {
        first = cplat_atomic_load_u64(&source->sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
        if ((first & 1U) != 0U)
        {
            continue;
        }

        seconds = cplat_atomic_load_u64(&source->seconds, CPLAT_MEMORY_ORDER_SEQ_CST);
        nanoseconds = cplat_atomic_load_u64(&source->nanoseconds, CPLAT_MEMORY_ORDER_SEQ_CST);
        is_set = cplat_atomic_load_u64(&source->is_set, CPLAT_MEMORY_ORDER_SEQ_CST);
        second = cplat_atomic_load_u64(&source->sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
        if (first == second)
        {
            break;
        }
    }

    if (is_set > 1U || nanoseconds >= 1000000000U || seconds > INT64_MAX)
    {
        return CPLAT_ERR_UNKNOWN;
    }

    if (is_set == 0U)
    {
        *value_out = potr_internal_optional_monotonic_time_none();
        return CPLAT_OK;
    }

    /* C++ の翻訳単位からも取り込まれるため、複合リテラルを使わずに組み立てる (MSVC の C++ は C4576 で拒否する)。 */
    value.tv_sec = (int64_t)seconds;
    value.tv_nsec = (int64_t)nanoseconds;
    *value_out = potr_internal_optional_monotonic_time_some(value);

    return CPLAT_OK;
}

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

/** 送信ヘルス判定で共有する最終 PING / DATA 送信時刻です。health_mutex[0] で保護します。 */
typedef struct potr_internal_health_send_state
{
    cplat_monotonic_time last_ping_send_at;       /**< 最後に送出した PING の単調時刻。 */
    cplat_monotonic_time
        last_valid_data_send_at; /**< 最後に送出した有効 DATA の単調時刻。片方向の RAW だけが記録します。 */
    int has_last_ping_send;                       /**< PING 送出時刻が設定済みか。 */
    int has_last_valid_data_send;                 /**< 有効 DATA 送出時刻が設定済みか。 */
} potr_internal_health_send_state;

/** 通信記録の受付と書き出しを担う不透明型です。定義は porter/trace/trace_recorder.h にあります。 */
struct potr_internal_trace_recorder;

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
    potr_internal_group_keys group_keys;         /**< 一対多のセッション全体で共用する鍵。certificate_mutex で保護。 */
    potr_internal_group_key_renewal group_key_renewal; /**< 送信者がグループ鍵を替える処理の状態。 */
    potr_time_setting group_key_renew_interval;        /**< グループ鍵を替える周期の実効値。スレッド起動後は不変。 */
    struct potr_internal_handle *handle_owner;         /**< 公開ハンドルの制御情報。 */
    struct potr_internal_notifications *notifications; /**< 通知専用スレッドとキュー。 */
    struct potr_internal_flow_control *
        flow_control; /**< 受信側のフロー制御の資源。NULL は無効 (容量が 0 で、OS の受信バッファーに基づく送出上限も使わない)。 */
    potr_internal_flow_control_config flow_control_config; /**< フロー制御の実効設定。スレッド起動後は不変。 */
    potr_internal_atomic_optional_monotonic_time
        flow_request_expire_at; /**< 送信側: 相手から受けた抑制の要求の期限。未設定は要求なし。双方向 UDP (1:1) と TCP で使用。 */
    cplat_local_lock
        *flow_limit_mutex; /**< 通知受理と期限切れ遷移を直列化する末端のロック。内側でほかのロックを取得しない。 */
    cplat_atomic_u64
        flow_send_limit; /**< 送信側: 相手の送出上限の状態と通番の組 (POTR_FLOW_SEND_LIMIT_*)。flow_limit_received_at の後に書き込みます。アトミックに読み書きします。 */
    potr_internal_atomic_optional_monotonic_time
        flow_first_limit_at; /**< 送信側: 未通知または相手なしから最初に送出上限を受理した時刻。未設定は未受理。flow_limit_mutex の下で更新します。 */
    potr_internal_atomic_monotonic_time flow_limit_received_at; /**< 送信側: 最後にフロー制御パケットを受けた時刻。 */
    potr_internal_atomic_monotonic_time
        flow_last_packet_at; /**< 送信側: 相手から最後に何らかのパケットを受けた時刻。 */
    potr_internal_optional_monotonic_time
        flow_limit_stalled_at; /**< 送信側: 送出上限に達して止まった時刻。未設定は送信可能。送信スレッドだけが使用。 */
    potr_internal_optional_monotonic_time
        flow_query_next_at; /**< 送信側: 次に問い合わせまたは監視対象一覧を送出する時刻。未設定は予定なし。送信スレッドだけが使用。 */
    cplat_timespan
        flow_query_interval; /**< 送信側: 問い合わせまたは監視対象一覧の現在の再送間隔。送信スレッドだけが使用。 */
    potr_internal_optional_monotonic_time
        flow_last_data_send_at; /**< 送信側: 最後に DATA を送出した単調増加時刻。未設定は未送出。送信スレッドだけが使用。 */
    struct potr_internal_deferred_entry
        *flow_deferred_head; /**< N:1 モードで保留中のエントリの先頭。送信スレッドだけが使用。 */
    struct potr_internal_deferred_entry
        *flow_deferred_tail; /**< N:1 モードで保留中のエントリの末尾。送信スレッドだけが使用。 */
    potr_internal_optional_monotonic_time
        flow_queue_full_at; /**< 送信側: N:1 モードで、送信キューが満杯になった最初の時刻。未設定は記録なし。peers_mutex で保護します。 */
    cplat_atomic_i32
        flow_queue_full_pending; /**< 送信側: キュー満杯時刻を受信側の周期処理がまだ消費していないか。アトミックに読み書きします。 */
    cplat_atomic_i32
        flow_request_pending; /**< 送信側: 片方向 UDP で、受信者の管理表に抑制の要求、送出上限、積算、または除外が残っている可能性があるか。アトミックに読み書きします。 */
    cplat_atomic_i32
        flow_tracked_peers; /**< 送信側: N:1 モードで、抑制の要求または送出上限を保持しているピアの数。peers_mutex の下で増減し、アトミックに読み取ります。 */
    cplat_atomic_i32
        flow_blocking_peers; /**< 送信側: N:1 モードで、ほかのピアへの送信を妨げている記録があるピアの数。peers_mutex の下で増減し、アトミックに読み取ります。 */
    cplat_atomic_i32
        flow_deferred_total; /**< 送信側: N:1 モードで、送信スレッドが保留しているエントリの総数。送信スレッドだけが増減し、アトミックに読み取ります。 */
    cplat_atomic_i32
        flow_request_reasons; /**< 送信側: 相手から最後に受けた抑制の要求の理由 (POTR_FLOW_CONTROL_REASON_*)。要求なしでは 0。双方向 UDP (1:1) と TCP で使用。flow_limit_mutex の下で flow_request_expire_at と一緒に更新し、アトミックに読み取ります。 */
    potr_internal_flow_peer_ready_entry
        flow_peer_ready[POTR_FLOW_PEER_READY_CACHE_COUNT]; /**< 型付き期限のロック外判定用キャッシュ。 */
    int flow_receiver_limit_stalled; /**< 送信側: 片方向 UDP (unicast、multicast、broadcast) の受信者管理表で送出上限または初期の幅に達しているか (1: 達している)。送信スレッドだけが使用。 */
    uint32_t _pad_flow_judge_last_at[3]; /**< パディング (flow_judge_last_at を 8 [byte] 境界に揃える)。 */
    cplat_monotonic_time
        flow_judge_last_at; /**< 送信側: multicast と broadcast で、前回の抑制判定を行った単調増加時刻。callback_mutex で保護。 */
    int flow_judge_has_last; /**< 送信側: flow_judge_last_at が有効か (1: 判定済み)。callback_mutex で保護。 */
    int flow_judge_last_suppressed; /**< 送信側: multicast と broadcast で、前回の判定で送出を止めたか (1: 止めた)。callback_mutex で保護。 */
    cplat_atomic_i32 fatal_error;     /**< サービスを継続できない原因のコード。継続できる間は POTR_OK。 */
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
    cplat_local_lock *health_mutex
        [POTR_MAX_PATH]; /**< ヘルス停止状態と送信ヘルス時刻を保護するミューテックス (path ごと、送信時刻は [0])。 */
    cplat_condvar *health_wakeup[POTR_MAX_PATH]; /**< ヘルス チェック スレッドを即時起床させる条件変数 (path ごと)。 */
    int health_stopping[POTR_MAX_PATH];          /**< TCP health の終了待ち中か。health_mutex で保護します。 */
    potr_service_def service;                    /**< サービス定義。 */
    potr_global_config global;                   /**< プロトコル別のグローバル既定値。 */
    potr_time_setting health_interval;           /**< 通信種別とサービス上書きを解決した実効 PING 送信間隔。 */
    potr_internal_window send_window; /**< 送信バッファー (過去 N パケット保持。NACK 再送・REJECT 判定に使用)。 */
    cplat_local_lock *
        send_window_mutex; /**< send_window 保護用ミューテックス (送信スレッド・ヘルス チェック スレッド・受信スレッド・接続スレッドが競合するため)。全種別で、サービスを開く処理がスレッドの起動前に生成し、全スレッドの終了後に共通解放で破棄します。スレッドの生存中は、ポインターを変更しません。 */
    potr_internal_window recv_window; /**< 受信ウィンドウ (順序整列・欠番検出)。 */
    potr_time_setting health_timeout; /**< 通信種別とサービス上書きを解決した実効受信タイムアウト。 */

    /* マルチパス: ソケット配列 */
    int n_path;                                      /**< 有効パス数。 */
    int _pad_socket;                                 /**< パディング (ソケット配列を 8 [byte] 境界に揃える)。 */
    cplat_socket sock[POTR_MAX_PATH];                /**< 各パスの UDP ソケット。 */
    cplat_socket_watch *udp_watch[POTR_MAX_PATH];    /**< 各パスの UDP ソケット登録。 */
    cplat_local_lock *udp_send_mutex[POTR_MAX_PATH]; /**< UDP 送信と送信可能待機を直列化するロック (path ごと)。 */
    potr_internal_udp_send_refusals
        udp_send_refusals[POTR_MAX_PATH];  /**< 送出が拒まれている宛先 (path ごと)。udp_send_mutex で保護します。 */
    cplat_socket_wait_cancel *recv_cancel; /**< UDP 受信待機および送信待機の解除オブジェクト。 */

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
    uint32_t _pad_health_send_state; /**< パディング (health_send_state を 8 [byte] 境界に揃える)。 */
    potr_internal_health_send_state health_send_state
        [POTR_MAX_PATH]; /**< 送信側ヘルス判定用の最終送信時刻。全要素を health_mutex[0] で保護します。 */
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
    potr_internal_accepted_counter
        accepted_counter; /**< 相手セッションから受け入れたパケットの最大の送出番号。UDP 受信スレッドだけが使用。 */
    potr_internal_auth_failure_state auth_failures; /**< PSK に対する認証失敗の計数。 */

    potr_internal_receiver *receivers; /**< max_peers を上限とする報告・リプレイ管理表。callback_mutex で保護。 */
    potr_internal_path_group_state path_group_state; /**< 選択状態。callback_mutex で保護。 */
    cplat_monotonic_time started_at;                 /**< 起動時の単調時刻。スレッド起動後は不変。 */
    potr_internal_optional_monotonic_time
        next_report_at;       /**< 次の報告予定時刻。未設定は予定なし。UDP 受信スレッドだけが使用。 */
    int report_received;      /**< REPORT を一度以上受理したか。callback_mutex で保護。 */
    int flow_monitor_changed; /**< 送信側: multicast と broadcast で、監視対象の一覧を最後に取り出した後に監視対象が変わったか (1: 変わった)。callback_mutex で保護。 */
    cplat_atomic_i32
        flow_monitor_unnotified; /**< 監視対象に最初の送出上限を未受理の受信者がいるか。一覧を取得するときに更新。 */
    uint32_t _pad_flow_monitor;  /**< flow_monitor_periodic_next_at を 8 [byte] 境界へそろえる。 */
    potr_internal_optional_monotonic_time
        flow_monitor_periodic_next_at; /**< 監視対象の一覧の次の周期送出時刻。UDP 受信スレッドだけが使用。 */
    potr_internal_optional_monotonic_time
        flow_monitor_retry_next_at; /**< 最初の上限通知を待つ間の一覧の次の再送時刻。UDP 受信スレッドだけが使用。 */
    cplat_timespan
        flow_monitor_retry_interval; /**< 最初の上限通知を待つ間の一覧の再送間隔。UDP 受信スレッドだけが使用。 */
    potr_internal_optional_monotonic_time
        flow_monitor_next_at; /**< 送信側: multicast と broadcast で、監視対象の一覧を次に周期または未通知中の再送で送出する時刻。UDP 受信スレッドだけが使用。 */
    potr_internal_optional_monotonic_time
        flow_slow_next_check_at; /**< 送信側: N:1 モードで、全体を妨げている遅いピアを次に判定する時刻。未設定は予定なし。UDP 受信スレッドだけが使用。 */
    cplat_monotonic_time
        last_ad_hoc_report_at; /**< 受信側: 読み出しの遅れによる臨時の受信報告を最後に送出した時刻。UDP 受信スレッドだけが使用。 */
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
    cplat_utc_time session_ts; /**< 自セッション開始時刻。 */
    uint32_t session_id;       /**< 自セッション識別子 (乱数)。 */

    /* 相手セッション追跡 (受信者が使用) */
    int peer_session_known;         /**< 相手セッションが初期化済みか (0: 未初期化)。 */
    cplat_utc_time peer_session_ts; /**< 追跡中の相手セッション開始時刻。 */
    uint32_t peer_session_id;       /**< 追跡中の相手セッション識別子。 */

    /* 受信者: パスごとの送信者ポート キャッシュ (src_port=0 対応) */
    uint16_t peer_port[POTR_MAX_PATH]; /**< 各パスで観測した送信者ポート (NBO)。0 = 未観測。 */

    uint32_t peer_address[POTR_MAX_PATH]; /**< 受信で観測した送信者アドレス (NBO)。UDP 受信スレッドが所有。 */

    cplat_atomic_u32
        peer_payload_limit; /**< 相手が知らせた「自局の上限」[byte]。片方向の送信者では、監視の期限の内にある受信者の最小値。0 は不明。N:1 と GROUP では使わず、ピアごとの値を使います。potr_internal_send_payload_limit() で読みます。 */

    /* ヘルス チェック: 最終受信時刻 (受信者が使用。CLOCK_MONOTONIC 基準) */
    potr_internal_optional_monotonic_time last_recv_at; /**< 最終受信時刻。未設定は未受信。 */

    /* 受信者: パスごとの最終受信時刻 (パス単位の peer_port クリア用。CLOCK_MONOTONIC 基準) */
    potr_internal_optional_monotonic_time
        path_last_recv_at[POTR_MAX_PATH]; /**< パスごとの最終受信時刻。未設定は未受信。 */

    size_t frag_buf_size;     /**< フラグメント結合バッファーの現在のデータ長 [byte]。 */
    size_t frag_packet_count; /**< 結合中のフラグメントが届いたパケットの数。 */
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
    uint16_t
        recv_payload_capacity; /**< 1 パケットで受け取れるペイロードの最大長 [byte]。開くときに決め、受信用の領域の確保、読み取り、消去のすべてで使います。 */
    uint16_t _pad_recv_capacity; /**< パディング (mtu_payload_limit を 4 [byte] 境界に揃える)。 */
    cplat_atomic_u32
        mtu_payload_limit; /**< 自局の全経路の MTU に収まる、1 パケットのペイロードの最大長 [byte]。0 は MTU による制限なし。GROUP では、後から使い始めた経路の分を受信スレッドが反映します。potr_internal_payload_limit() で読みます。 */
    cplat_atomic_u64 oversized_count; /**< 受信バッファーに入らなかったパケットの件数。警告の間引きに使います。 */
    cplat_atomic_u64
        oversized_message_count; /**< max_message_size を超えて捨てたメッセージの件数。警告の間引きに使います。 */
    uint8_t *recv_crypto_buf;    /**< 受信復号用バッファー (動的確保、recv_payload_capacity バイト)。 */
    uint8_t *tcp_recv_buf
        [POTR_MAX_PATH]; /**< TCP 経路専用受信バッファー (動的確保、POTR_PACKET_HEADER_SIZE + recv_payload_capacity バイト)。 */
    uint8_t *
        recv_buf; /**< 受信バッファー / NACK と REJECT の wire 組立バッファー (動的確保。POTR_PACKET_HEADER_SIZE + recv_payload_capacity + 1 バイト)。最後の 1 バイトは、入りきらないデータグラムの検出に使います。 */
    uint8_t *
        send_wire_buf; /**< 送信 wire 組立バッファー (動的確保。POTR_PACKET_HEADER_SIZE + max_payload バイト)。送信スレッドのみ使用。 */

    /* 非同期送信 (POTR_ROLE_SENDER のみ使用) */
    cplat_thread *
        send_thread; /**< 送信スレッド ハンドル。TCP では全 path で共有し、最初に接続した path が起動します。起動の要否の判定と起動は、tcp_state_mutex の下で行います。 */
    cplat_atomic_i32
        send_thread_running;   /**< 送信スレッド実行フラグ (1: 実行中, 0: 停止)。アトミックに読み書きします。 */
    uint32_t _pad_send_thread; /**< パディング (nack_dedup_buf を 8 [byte] 境界に揃える)。 */

    /* 送信者: NACK 重複抑制リング バッファー */
    potr_internal_nack_dedup_entry
        nack_dedup_buf[POTR_NACK_DEDUP_SLOTS]; /**< NACK 重複抑制エントリ配列。send_window_mutex で保護。 */
    uint8_t nack_dedup_next;                   /**< 次に書き込むスロット インデックス。send_window_mutex で保護。 */
    uint8_t _pad_nack_dedup[7]; /**< パディング (reorder フィールドを 4 [byte] 境界に揃える)。 */
    int send_has_data;          /**< 現セッションで DATA を 1 件以上送信済みか (1: 送信済み, 0: 未送信)。 */
    cplat_atomic_i32
        close_requested;        /**< potr_service_close 開始後の新規送信禁止フラグ。アトミックに読み書きします。 */
    int tcp_close_waiting_ack;  /**< TCP close が FIN_ACK 待機中か。tcp_close_mutex の下でだけ読み書きします。 */
    int tcp_close_ack_received; /**< 期待する FIN_ACK を受信済みか。tcp_close_mutex の下でだけ読み書きします。 */
    uint32_t tcp_close_wait_target_seq;     /**< 待機中の FIN target 通番。 */
    uint32_t tcp_close_ack_seq;             /**< 受信済み FIN_ACK の ack_num。 */
    cplat_atomic_i32 tcp_peer_fin_received; /**< 1:1 TCP で相手の正常 FIN を受理済みか。アトミックに読み書きします。 */
    int tcp_has_unconfirmed; /**< いまの TCP の接続で、最後の断片まで書き、届いたことをまだ確かめていないメッセージがあるか (1: ある)。期待する FIN_ACK を受けると 0 に戻します。send_window_mutex で保護します。 */
    uint64_t
        tcp_connection_number; /**< TCP の接続の番号。すべての経路が切れるたびに 1 増えます。send_window_mutex で保護します。 */
    uint64_t
        tcp_written_connection_number; /**< 送信スレッドが最後に DATA を書いた時点の tcp_connection_number。send_window_mutex で保護します。 */
    int tcp_has_undelivered; /**< 送信が成功を返したデータに、届いたことを確かめられなくなったものがあるか (1: ある)。サービスを閉じるまで 0 に戻しません。send_window_mutex で保護します。 */
    int tcp_recv_data_dropped; /**< いまの TCP の接続で、受け取った DATA を通知キューへ入れずに捨てたか (1: 捨てた)。1 の間は FIN_ACK を返しません。tcp_recv_mutex で保護します。 */
    int tcp_recv_start_checked; /**< いまの TCP の接続で、最初の PING か DATA の番号が 0 であることを確かめたか (1: 確かめた)。tcp_recv_mutex で保護します。 */
    int tcp_peer_waits_fin_ack; /**< 処理する相手の FIN が、FIN_ACK を待ってから閉じる相手の FIN か (1: 待つ)。tcp_recv_mutex で保護します。 */

    cplat_timespan reorder_wait; /**< 欠番を待つ時間。reorder_timeout を通信種別に合わせて解決した値。0 は待たない。 */
    potr_internal_recv_gap recv_gap; /**< 受信者: 受信ウィンドウの欠番の待機と通知の状態。 */
    uint64_t recv_backlog_read
        [POTR_MAX_PATH]; /**< UDP の経路ごとに、ソケットから読み終えた位置 [byte]。ソケットが空になった時点で、recv_backlog_end まで進めます。受信スレッドのみ使用。 */
    uint64_t recv_backlog_end
        [POTR_MAX_PATH]; /**< 再送または監視の期限を過ぎた時点で届いていたデータグラムを、読み終える位置のうち最も先のもの。受信スレッドのみ使用。 */
    potr_internal_health_backlog
        health_backlog;   /**< 1:1 で、監視の期限の後に、届いているデータグラムを読み終えるのを待つ状態。 */
    int may_await_resend; /**< N:1 で、再送を待っている相手がいる可能性があるか (0: いない)。受信スレッドのみ使用。 */
    int is_awaiting_health_backlog; /**< 監視の期限を過ぎ、届いているデータグラムを読み終えるのを待っている経路があるか。1 の間は、受信待ちで待たない。受信スレッドのみ使用。 */

    /* pending FIN 管理 (FIN を先受信したが受信ウィンドウが未追い付きの場合) */
    int pending_fin;         /**< FIN 受信ペンディング中 (1: 待機中, 0: なし)。 */
    uint32_t fin_target_seq; /**< FIN の ack_num に埋め込まれた受信完了目標 next_seq。 */

    potr_internal_send_queue send_queue; /**< 非同期送信キュー。 */
    potr_internal_send_limiter
        send_limiter; /**< 送信の速さの制限で使う残量。制限しないサービスと、DATA を送らない役割では作りません。 */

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
    potr_peer_id next_peer_id;            /**< 次に発行するピア ID (単調増加、初期値 1)。 */

    /* GROUP 専用フィールド (is_group_type(ctx->service.type) のとき有効) */
    uint32_t self_member_id;                       /**< 自局のメンバー ID (非 GROUP は 0)。 */
    int group_self_index;                          /**< group_members における自局の添字 (-1 は未設定)。 */
    potr_internal_group_member *group_members;     /**< 所有する名簿コピー配列。 */
    size_t group_member_count;                     /**< group_members の件数。 */
    potr_internal_block_table block;               /**< 閉塞の記録。すべての通信種別で生成する。 */
    uint8_t group_has_bind_addr[POTR_MAX_PATH];    /**< open で明示された bind アドレスの有無。 */
    uint8_t group_path_enabled[POTR_MAX_PATH];     /**< 自局の名簿に定義された経路か。 */
    uint32_t group_bind_addr[POTR_MAX_PATH];       /**< 明示された bind IPv4 アドレス (NBO)。 */
    uint32_t group_local_addr[POTR_MAX_PATH];      /**< 現在 bind 済みの自局 IPv4 アドレス (NBO、0 は未 bind)。 */
    int group_bind_retry_pending;                  /**< 未 bind の有効経路が存在するか (1: あり)。 */
    int group_handshake_full_logged;               /**< 仮の枠の不足で開始を見送ったことを記録済みか (1: 記録済み)。 */
    cplat_monotonic_time group_next_bind_retry_at; /**< 次の bind 再試行時刻。 */
    potr_internal_released_session_entry *group_released; /**< 範囲の端局の解放済みセッション記録 (max_peers 枠)。 */
    potr_internal_group_handshake_slot *group_handshakes; /**< 証明書方式の仮の枠 (max_peers 枠)。 */

    /* --- TCP 接続管理 (POTR_TYPE_TCP / POTR_TYPE_TCP_BIDIR のみ有効) --- */
    cplat_atomic_i32 tcp_active_paths; /**< アクティブ TCP path 数 (0 = 全切断)。アトミックに読み書きします。 */
    int _pad_tcp_active_paths;         /**< tcp_listen_sock を 8 [byte] 境界に揃える明示パディングです。 */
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
    uint64_t tcp_finished_generation
        [POTR_MAX_PATH]; /**< 相手の FIN を処理した時点の接続世代 (0: なし)。この世代の接続では FIN_ACK だけを処理する。
                            tcp_recv_mutex で保護する。 */
    uint64_t tcp_drain_generation
        [POTR_MAX_PATH]; /**< 閉じる前に、相手が閉じるまで読む接続世代 (0: なし)。tcp_lifecycle_mutex で保護する。 */
    cplat_socket tcp_drain_fd
        [POTR_MAX_PATH]; /**< 公開をやめた後に、相手が閉じるまで読むソケット。tcp_drain_watch が NULL の間は無効。接続管理スレッドのみ使用。 */
    cplat_socket_watch *tcp_drain_watch
        [POTR_MAX_PATH]; /**< tcp_drain_fd の登録 (NULL: 読むソケットがない)。接続管理スレッドのみ使用。 */
    int tcp_conn_closing
        [POTR_MAX_PATH]; /**< 公開中の TCP 接続世代が閉じる途中か (1: 閉じる途中)。tcp_lifecycle_mutex で保護。 */
    cplat_monotonic_time
        tcp_close_deadline_at; /**< TCP close の絶対期限。閉じるスレッドが公開前に 1 回だけ書き、公開後は変更しません。 */
    cplat_atomic_i32
        tcp_close_deadline_active; /**< TCP close の絶対期限が公開済みか (1: 公開済み, 0: 未公開)。1 を確かめた後は、期限をロックなしで読みます。 */
    cplat_atomic_i32
        tcp_close_timed_out; /**< TCP close の期限で、いずれかのスレッドが待機または書き込みを打ち切ったか (1: 打ち切った)。potr_internal_tcp_close_remaining() だけが設定します。 */
    cplat_atomic_i32 tcp_publish_stopped; /**< サービス終了開始後に新しい TCP 接続の公開を禁止するか (1: 禁止)。 */
    int _pad_tcp_lifecycle;               /**< パディング。 */
    cplat_local_lock *tcp_send_mutex
        [POTR_MAX_PATH]; /**< TCP send() 排他制御 (path ごと)。送信スレッド・ヘルス チェック スレッド・recv スレッド競合防止。 */

    /* recv_window 保護 (TCP v2: 複数 recv スレッドが同一 recv_window にアクセスするため) */
    cplat_local_lock *recv_window_mutex; /**< recv_window 保護用ミューテックス。 */

    /*
     * TCP の解析・認証から配信・FIN 処理と受信状態初期化までを保護する。
     * ソケット読み取りとスレッド join 中は保持しない。
     *
     * TCP の経路で複数のロックを重ねて取得する場合は、次の順とする。一部だけを取得する場合も、この順を守る。
     *   1. session_establish_mutex
     *   2. tcp_recv_mutex
     *   3. recv_window_mutex、tcp_state_mutex (この 2 つは重ねて取得しない)
     *   4. send_window_mutex
     *   5. フロー制御の mutex (potr_internal_flow_control)
     *   6. tcp_send_mutex[path] (2 つの path を重ねて取得しない)
     *   7. certificate_mutex
     *   8. callback_mutex
     *   9. 末端のロック: tcp_lifecycle_mutex[path]、tcp_close_mutex、flow_limit_mutex、
     *      送信キュー、送信の速さの制限の残量、通知、通信記録の mutex
     * 末端のロックの内側では、ほかのロックを取得しない。
     * health_mutex[path] は 3 の内側で取得でき、その内側では tcp_lifecycle_mutex[path] だけを取得できる。
     * ハンドル管理の mutex は、ほかのロックを保持せずに取得し、その内側では末端のロックだけを取得できる。
     *
     * tcp_send_mutex[path] は、相手が読まない間、送信可能を待って保持し続ける。
     * tcp_state_mutex を保持したまま tcp_send_mutex[path] を取得しない。閉じる処理は tcp_state_mutex を取得するため、
     * 送信の待機が終わるまで進めなくなる。接続の有無は、tcp_lifecycle_mutex[path] の下で確かめる。
     * 閉じる期限は、ロックを取得せずに potr_internal_tcp_close_remaining() で確かめる。
     *
     * 接続の終わりは、tcp_recv_mutex、tcp_state_mutex、send_window_mutex を順に保持した 1 つの区間で確定する。
     * この区間で、有効な経路の数を 0 にし、tcp_connection_number を増やし、tcp_has_undelivered を記録し、
     * 送信と受信の状態を次の接続に備えて初期化する。次の接続の鍵の確立と公開も tcp_recv_mutex を保持して行うため、
     * この区間が終わるまで始まらない。閉じる途中の経路だけが残っている間につながった経路は、tcp_recv_mutex を解放して
     * tcp_ended_cv で接続の終わりを待つ。受信役は、この間も session_establish_mutex を保持する。接続の終わりの処理は、
     * session_establish_mutex を取得しない。
     * 送信スレッドが TCP のデータの送信の完了を記録するときは、send_window_mutex を保持したまま送信キューの mutex を取得する。
     * 閉じる処理が、送信キューが空になったことを確かめた後に、記録の漏れなく tcp_has_unconfirmed と
     * tcp_has_undelivered を読めるようにするためである。
     *
     * certificate_mutex は、確立済みの鍵の参照と差し替えの間だけ保持し、鍵の確立のための通信と待機の間は保持しない。
     * 送信 API は、鍵の確立を待たずに戻る。
     */
    cplat_local_lock *tcp_recv_mutex;

    /* connect/accept スレッド */
    cplat_thread
        *connect_thread[POTR_MAX_PATH]; /**< SENDER: connect スレッド。RECEIVER: accept スレッド。path ごと。 */
    cplat_atomic_i32 connect_thread_running
        [POTR_MAX_PATH]; /**< connect スレッド実行フラグ (1: 実行中, 0: 停止)。path ごと。アトミックに読み書きします。 */

    /* 切断通知 (recv/health スレッド → connect スレッドへの通知) */
    cplat_local_lock *
        tcp_state_mutex; /**< tcp_state_cv、tcp_active_paths、PING 受信時刻、経路状態と、送信スレッドの起動を保護するミューテックス。 */
    cplat_condvar *tcp_state_cv;       /**< 切断通知・reconnect sleep の中断用条件変数。 */
    cplat_condvar *tcp_ended_cv;       /**< 接続の終わりの確定を知らせる条件変数。tcp_state_mutex と組み合わせます。 */
    cplat_local_lock *tcp_close_mutex; /**< tcp_close_cv 保護用ミューテックス。 */
    cplat_condvar *tcp_close_cv;       /**< FIN_ACK 待機解除用条件変数。 */

    /* PING 受信追跡 (TCP recv スレッドが参照・更新。両端 PING 受信タイムアウト監視に使用) */
    potr_internal_optional_monotonic_time tcp_last_ping_recv_at
        [POTR_MAX_PATH]; /**< TCP PING 最終受信時刻。path ごと。未設定は接続前。接続確立時に現在時刻を設定し、tcp_state_mutex で保護します。 */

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
    cplat_utc_time tcp_accepted_session_ts;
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
        [POTR_MAX_PATH]; /**< 先読みパケット バッファー (動的確保、POTR_PACKET_HEADER_SIZE + recv_payload_capacity バイト)。 */
    size_t tcp_first_pkt_len[POTR_MAX_PATH]; /**< 先読みパケットのバイト数 (0: 先読みなし)。 */

    /* path 単位スレッドの引数 (スレッド起動前に書き込み、スレッド生存中は不変) */
    potr_internal_path_thread_arg connect_args[POTR_MAX_PATH];  /**< connect/accept スレッド引数 (path ごと)。 */
    potr_internal_path_thread_arg tcp_recv_args[POTR_MAX_PATH]; /**< TCP 受信スレッド引数 (path ごと)。 */
    potr_internal_path_thread_arg health_args[POTR_MAX_PATH];   /**< TCP ヘルス チェック スレッド引数 (path ごと)。 */

    /*
     * 通信記録。
     * trace_recorder は、サービスを開く処理が通信スレッドの起動前に設定し、サービスを閉じる処理が
     * 通信スレッドと通知スレッドの停止後に破棄するため、スレッドの生存中は不変である。
     */
    struct potr_internal_trace_recorder
        *trace_recorder; /**< 通信記録の recorder。専用ファイルのパスがないサービスでは NULL。 */
    cplat_atomic_u64 trace_tcp_peer
        [POTR_MAX_PATH]; /**< TCP の経路ごとの接続の相手 (上位にアドレス、下位 16 bit にポート。NBO の値)。 */
};

/* sequence と deadline payload を sequence-consistent に保ち、異なる atomic object 間の snapshot 整合性を保証します。 */
/** キャッシュのスナップショットを seqlock 形式で公開します。呼び出し元は peers_mutex を保持します。 */
static inline void potr_internal_flow_peer_ready_cache_store(potr_context *ctx, potr_peer_id peer_id,
                                                             cplat_monotonic_time deadline)
{
    potr_internal_flow_peer_ready_entry *entry =
        &ctx->flow_peer_ready[peer_id & (POTR_FLOW_PEER_READY_CACHE_COUNT - 1U)];
    uint64_t sequence = cplat_atomic_load_u64(&entry->sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
    uint64_t writing_sequence;
    uint64_t complete_sequence;
    uint32_t nanoseconds = (deadline.tv_nsec < 0 || deadline.tv_nsec >= 1000000000LL)
                               ? POTR_FLOW_PEER_READY_NANOSECONDS_NONE
                               : (uint32_t)deadline.tv_nsec;

    if ((sequence & 1U) != 0U)
    {
        sequence++;
    }

    writing_sequence = sequence + 1U;
    complete_sequence = sequence + 2U;
    cplat_atomic_store_u64(&entry->sequence, writing_sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&entry->peer_id, (uint64_t)peer_id, CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&entry->deadline_seconds, (uint64_t)deadline.tv_sec, CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&entry->deadline_nanoseconds, (uint64_t)nanoseconds, CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&entry->sequence, complete_sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
}

/**
 *  @brief          ピアの送出可能な状態の記録を「記録なし」にします。呼び出し元は peers_mutex を保持します。
 *
 *  ナノ秒部へ正規範囲外の印 (POTR_FLOW_PEER_READY_NANOSECONDS_NONE) を書き、読み取りを不一致にします。
 *  期限の秒 0・ナノ秒 0 を「記録なし」の意味には使いません。
 */
static inline void potr_internal_flow_peer_ready_cache_invalidate(potr_context *ctx, potr_peer_id peer_id)
{
    potr_internal_flow_peer_ready_entry *entry =
        &ctx->flow_peer_ready[peer_id & (POTR_FLOW_PEER_READY_CACHE_COUNT - 1U)];
    uint64_t sequence = cplat_atomic_load_u64(&entry->sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
    uint64_t writing_sequence;
    uint64_t complete_sequence;

    if ((sequence & 1U) != 0U)
    {
        sequence++;
    }

    writing_sequence = sequence + 1U;
    complete_sequence = sequence + 2U;
    cplat_atomic_store_u64(&entry->sequence, writing_sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&entry->peer_id, (uint64_t)peer_id, CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&entry->deadline_seconds, 0U, CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&entry->deadline_nanoseconds, (uint64_t)POTR_FLOW_PEER_READY_NANOSECONDS_NONE,
                           CPLAT_MEMORY_ORDER_SEQ_CST);
    cplat_atomic_store_u64(&entry->sequence, complete_sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
}

/** キャッシュから一貫した、正規範囲内の期限を取得します。読み取り途中の更新は cache miss として扱います。 */
static inline int potr_internal_flow_peer_ready_cache_load(const potr_context *ctx, potr_peer_id peer_id,
                                                           cplat_monotonic_time *deadline_out)
{
    const potr_internal_flow_peer_ready_entry *entry;

    if (ctx == NULL || deadline_out == NULL)
    {
        return 0;
    }

    entry = &ctx->flow_peer_ready[peer_id & (POTR_FLOW_PEER_READY_CACHE_COUNT - 1U)];
    uint64_t first = cplat_atomic_load_u64(&entry->sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
    uint64_t cached_peer_id;
    uint64_t seconds;
    uint64_t nanoseconds;
    uint64_t second;

    if ((first & 1U) != 0U)
    {
        return 0;
    }

    cached_peer_id = cplat_atomic_load_u64(&entry->peer_id, CPLAT_MEMORY_ORDER_SEQ_CST);
    seconds = cplat_atomic_load_u64(&entry->deadline_seconds, CPLAT_MEMORY_ORDER_SEQ_CST);
    nanoseconds = cplat_atomic_load_u64(&entry->deadline_nanoseconds, CPLAT_MEMORY_ORDER_SEQ_CST);
    second = cplat_atomic_load_u64(&entry->sequence, CPLAT_MEMORY_ORDER_SEQ_CST);
    if (first != second || cached_peer_id != (uint64_t)peer_id || seconds > INT64_MAX || nanoseconds >= 1000000000U)
    {
        return 0;
    }

    deadline_out->tv_sec = (int64_t)seconds;
    deadline_out->tv_nsec = (int64_t)nanoseconds;

    return 1;
}

/** キャッシュの一貫したスナップショットが有効期限内なら 1 を返します。 */
static inline int potr_internal_flow_peer_ready_cache_contains(potr_context *ctx, potr_peer_id peer_id,
                                                               cplat_monotonic_time now)
{
    cplat_monotonic_time deadline;
    int load_result = potr_internal_flow_peer_ready_cache_load(ctx, peer_id, &deadline);
    int order = 0;

    if (load_result == 0)
    {
        return 0;
    }

    return cplat_monotonic_time_compare(&now, &deadline, &order) == CPLAT_OK && order < 0;
}

/**
 *  @brief          双方向 UDP (1:1) と TCP で、相手から受けた抑制の要求の期限と理由を書き換えます。
 *
 *  要求の期限と理由を、必ず一組で変えるための関数です。要求を取り消す場合は、期限を未設定、理由を 0 とします。
 *
 *  @param[in,out]  ctx         コンテキスト。
 *  @param[in]      expire_at   要求の期限。取り消す場合は未設定。
 *  @param[in]      reasons     要求の理由 (POTR_FLOW_CONTROL_REASON_*)。取り消す場合は 0。
 *
 *  @par            スレッド セーフ
 *  呼び出し元が flow_limit_mutex を保持していること。失敗モードのない更新のため共通結果コードの適用対象外。
 */
static inline void potr_internal_flow_control_request_set_locked(potr_context *ctx,
                                                                 potr_internal_optional_monotonic_time expire_at,
                                                                 uint8_t reasons)
{
    cplat_atomic_store_i32(&ctx->flow_request_reasons, (int32_t)reasons, CPLAT_MEMORY_ORDER_RELEASE);
    (void)potr_internal_atomic_optional_monotonic_time_store(&ctx->flow_request_expire_at, expire_at);
}

/**
 *  @brief          N:1 モードで、ピアから受けた抑制の要求の期限と理由を書き換えます。
 *
 *  要求の期限と理由を、必ず一組で変えるための関数です。要求を取り消す場合は、期限を未設定、理由を 0 とします。\n
 *  呼び出した後に、potr_internal_flow_control_peer_sync() を呼び出してください。
 *
 *  @param[in,out]  peer        ピア。
 *  @param[in]      expire_at   要求の期限。取り消す場合は未設定。
 *  @param[in]      reasons     要求の理由 (POTR_FLOW_CONTROL_REASON_*)。取り消す場合は 0。
 *
 *  @par            スレッド セーフ
 *  呼び出し元が peers_mutex を保持していること。失敗モードのない更新のため共通結果コードの適用対象外。
 */
static inline void potr_internal_flow_control_peer_request_set(potr_internal_peer_context *peer,
                                                               potr_internal_optional_monotonic_time expire_at,
                                                               uint8_t reasons)
{
    peer->flow_request_expire_at = expire_at;
    peer->flow_request_reasons = reasons;
}

/**
 *  @brief          N:1 モードのピアを、抑制の要求または送出上限を保持しているピアの数へ反映します。
 *
 *  抑制の要求 (flow_request_expire_at) と送出上限 (flow_send_limit) のどちらかが有効なピアを、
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
    int holding = (potr_internal_optional_monotonic_time_is_set(&peer->flow_request_expire_at) ||
                   state == POTR_FLOW_SEND_LIMIT_UNNOTIFIED || state == POTR_FLOW_SEND_LIMIT_HELD);
    cplat_monotonic_time deadline = {0, 0}; /* 短絡評価の中の初期化を MSVC が追えず C4701 を出すため、初期値を置く。 */
    int cache_ready = 0;

    if (state == POTR_FLOW_SEND_LIMIT_HELD &&
        !potr_internal_optional_monotonic_time_is_set(&peer->flow_request_expire_at) &&
        peer->flow_deferred_entries == 0 &&
        !potr_internal_optional_monotonic_time_is_set(&peer->flow_limit_stalled_at) &&
        potr_internal_optional_monotonic_time_is_set(&peer->flow_last_data_send_at) &&
        (int32_t)((uint32_t)peer->flow_send_limit - peer->send_window.next_seq) > 0 &&
        !cplat_timespan_is_zero(ctx->flow_control_config.request_lifetime) &&
        cplat_monotonic_time_add_timespan(&peer->flow_last_data_send_at.value,
                                          &ctx->flow_control_config.request_lifetime, &deadline) == CPLAT_OK)
    {
        cache_ready = 1;
    }

    if (cache_ready != 0)
    {
        potr_internal_flow_peer_ready_cache_store(ctx, peer->peer_id, deadline);
    }
    else
    {
        potr_internal_flow_peer_ready_cache_invalidate(ctx, peer->peer_id);
    }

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
    potr_internal_flow_peer_ready_cache_invalidate(ctx, peer->peer_id);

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
    cplat_timespan zero_span = {0, 0};

    if (peer->flow_blocking != 0)
    {
        peer->flow_blocking = 0;

        /* 減算前の値は使わないため、戻り値は明示的に破棄する。 */
        (void)cplat_atomic_fetch_sub_i32(&ctx->flow_blocking_peers, 1, CPLAT_MEMORY_ORDER_RELEASE);
    }

    peer->flow_stall_accum = zero_span;
    peer->flow_stall_accum_decay_remainder = 0U;
    potr_internal_optional_monotonic_time_clear(&peer->flow_stall_last_at);
    peer->flow_last_stall = POTR_FLOW_STALL_NONE;
}

/**
 *  @brief          UDP の経路のソケットが開いているかを判定します。
 *  @param[in]      ctx         対象のサービス。NULL は許可しません。
 *  @param[in]      path_idx    経路番号。0 以上 POTR_MAX_PATH 未満。
 *  @return         開いていれば 1、開いていなければ 0。
 *  @note           GROUP は、開いた後に受信スレッドが bind を再試行してソケットを設定するため、
 *                  その経路の udp_send_mutex を取得して読みます。
 *                  ほかの通信種別は、スレッドの起動後にソケットを変更しないため、ロックを取得しません。
 */
static inline int potr_internal_udp_path_is_open(const potr_context *ctx, int path_idx)
{
    cplat_local_lock *mutex = NULL;
    int is_open;

    if (is_group_type(ctx->service.type))
    {
        mutex = ctx->udp_send_mutex[path_idx];
    }

    if (mutex != NULL)
    {
        cplat_local_lock_lock(mutex, cplat_timespan_infinity());
    }

    is_open = (ctx->sock[path_idx] != CPLAT_INVALID_SOCKET);

    if (mutex != NULL)
    {
        cplat_local_lock_unlock(mutex);
    }

    return is_open;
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

/**
 *  @brief          証明書方式の 1:1 と N:1 の UDP で、自局が鍵の確立を始める側かを返します。
 *  @param[in]      ctx     コンテキスト。NULL は許可しません。
 *  @return         始める側は 1、相手が始めるのを待つ側は 0。失敗モードのない述語のため共通結果コードの適用対象外。
 */
static inline int potr_internal_starts_key_establishment(const potr_context *ctx)
{
    if (is_oneway_udp_type(ctx->service.type))
    {
        return ctx->role == POTR_ROLE_RECEIVER;
    }

    return !ctx->is_multi_peer && ctx->role == POTR_ROLE_SENDER;
}

/** 相手の応答を待つ期限のうちに、要求を送り直す回数の目安です。送り直す間隔は、期限をこの値で割った時間です。 */
#define POTR_INTERNAL_RESPONSE_RETRY_DIVISOR 10

/** 1 秒のナノ秒数です。 */
#define POTR_INTERNAL_NSEC_PER_SEC INT64_C(1000000000)

static_assert(POTR_INTERNAL_RESPONSE_RETRY_DIVISOR > 0, "porter: response retry divisor must be positive");

/**
 *  @brief          UDP で、相手の応答を待つ期限を返します。実効の health_timeout と同じ長さです。
 *  @param[in]      ctx     コンテキスト。NULL は許可しません。
 *  @return         正の時間幅。監視を無効にしている場合は POTR_DEFAULT_UDP_HEALTH_TIMEOUT_MS です。
 */
static inline cplat_timespan potr_internal_response_timeout(const potr_context *ctx)
{
    cplat_timespan timeout = {(int64_t)(POTR_DEFAULT_UDP_HEALTH_TIMEOUT_MS / 1000U), 0};

    if (ctx->health_timeout.control == POTR_TIME_CONTROL_VALUE && !cplat_timespan_is_zero(ctx->health_timeout.value))
    {
        timeout = ctx->health_timeout.value;
    }

    return timeout;
}

/**
 *  @brief          UDP で、応答のない要求を送り直す間隔を返します。相手の応答を待つ期限の 10 分の 1 です。
 *  @param[in]      ctx     コンテキスト。NULL は許可しません。
 *  @return         送り直す間隔。
 */
static inline cplat_timespan potr_internal_response_retry_interval(const potr_context *ctx)
{
    cplat_timespan interval = potr_internal_response_timeout(ctx);
    const int64_t remainder = interval.tv_sec % POTR_INTERNAL_RESPONSE_RETRY_DIVISOR;

    interval.tv_sec /= POTR_INTERNAL_RESPONSE_RETRY_DIVISOR;
    interval.tv_nsec =
        (remainder * POTR_INTERNAL_NSEC_PER_SEC + interval.tv_nsec) / POTR_INTERNAL_RESPONSE_RETRY_DIVISOR;

    return interval;
}

/**
 *  @brief          UDP の経路のソケットにいま届いているデータグラムを、読み終える位置を決めます。
 *  @param[in,out]  ctx       セッション コンテキスト。NULL は許可しません。
 *  @param[in]      path_idx  対象の経路番号 (0 〜 n_path-1)。
 *  @return         読み終える位置。recv_backlog_read がこの位置に達した時点で、いま届いている分を読み終えています。
 *  @note           ソケットに残せる量は受信バッファーの大きさを超えないため、その分を読めば、いま届いている分は
 *                  読み終えています。ソケットを開いていない経路では、読み終えた位置を返します。
 *                  受信スレッドから呼びます。
 */
static inline uint64_t potr_internal_recv_backlog_mark(potr_context *ctx, int path_idx)
{
    size_t buffer_size = 0U;
    uint64_t end;

    if (ctx->sock[path_idx] != CPLAT_INVALID_SOCKET &&
        cplat_socket_get_receive_buffer_size(ctx->sock[path_idx], &buffer_size, NULL) != CPLAT_OK)
    {
        buffer_size = POTR_DEFAULT_UDP_RECEIVE_BUFFER_SIZE;
    }

    end = ctx->recv_backlog_read[path_idx] + buffer_size;

    if (end > ctx->recv_backlog_end[path_idx])
    {
        ctx->recv_backlog_end[path_idx] = end;
    }

    return end;
}

/**
 *  @brief          UDP の 1:1 で、経路の送信元として学習した情報と、最終受信時刻を忘れます。
 *  @param[in,out]  ctx       セッション コンテキスト。NULL は許可しません。
 *  @param[in]      path_idx  対象の経路番号 (0 〜 n_path-1)。
 *  @note           UNICAST_BIDIR の RECEIVER では、PING と DATA の宛先のうち、動的に学習したアドレスとポートだけを
 *                  未設定へ戻し、次の受信で学習し直せるようにします。
 *                  SENDER の宛先と、設定で固定した送信元 (src_addr、src_port) は変えません。
 *                  受信スレッドから呼びます。
 */
static inline void potr_internal_forget_sender_path(potr_context *ctx, int path_idx)
{
    ctx->peer_port[path_idx] = 0;
    potr_internal_optional_monotonic_time_clear(&ctx->path_last_recv_at[path_idx]);

    if (!type_learns_udp_destination(ctx->service.type, ctx->role))
    {
        return;
    }

    if (ctx->service.src_addr[0][0] == '\0')
    {
        ctx->dest_addr[path_idx].address = 0;
    }

    if (ctx->service.src_port == 0)
    {
        ctx->dest_addr[path_idx].port = 0;
    }
}

/**
 *  @brief          自局の上限 (1 パケットで送るペイロードの最大長) を返します。
 *  @param[in]      ctx     セッション コンテキスト。
 *  @return         max_payload と、自局の全経路の MTU に収まる長さの、小さいほう [byte]。認証タグの長さを含みます。
 *  @note           全パケットのヘッダーの max_receive_payload に載せ、相手に知らせる値です。
 *                  GROUP では、後から使い始めた経路の MTU により、サービスを開いた後に小さくなることがあります。
 *                  同じ値を続けて使う処理では、1 回だけ読んでください。
 *  @par            スレッド セーフ
 *                  任意のスレッドから呼べます。ロックを取得しません。
 */
static inline uint16_t potr_internal_payload_limit(const potr_context *ctx)
{
    uint32_t mtu_limit = cplat_atomic_load_u32(&ctx->mtu_payload_limit, CPLAT_MEMORY_ORDER_ACQUIRE);

    if (mtu_limit != 0U && mtu_limit < (uint32_t)ctx->global.max_payload)
    {
        return (uint16_t)mtu_limit;
    }

    return ctx->global.max_payload;
}

/**
 *  @brief          1 パケットで送るペイロードの最大長を返します。
 *  @param[in]      ctx     セッション コンテキスト。
 *  @param[in]      peer    N:1 と GROUP では宛先のピア。ほかの通信種別では NULL。
 *  @return         自局の上限と、相手が知らせた「自局の上限」の、小さいほう [byte]。認証タグの長さを含みます。\n
 *                  相手の値が分からない間は、自局の上限を返します。
 *  @note           相手の値により、通信の途中で大きくも小さくもなります。同じ値を続けて使う処理では、1 回だけ読んでください。
 *  @par            スレッド セーフ
 *                  ctx は任意のスレッドから参照できます。ロックを取得しません。
 *                  peer を指定する場合は、peer が解放されないよう、呼び出し元が peers_mutex を保持します。
 */
static inline uint16_t potr_internal_send_payload_limit(const potr_context *ctx, const potr_internal_peer_context *peer)
{
    const cplat_atomic_u32 *source = &ctx->peer_payload_limit;
    uint16_t limit = potr_internal_payload_limit(ctx);
    uint32_t peer_limit;

    if (peer != NULL)
    {
        source = &peer->payload_limit;
    }

    peer_limit = cplat_atomic_load_u32(source, CPLAT_MEMORY_ORDER_ACQUIRE);
    if (peer_limit != 0U && peer_limit < (uint32_t)limit)
    {
        limit = (uint16_t)peer_limit;
    }

    return limit;
}

/**
 *  @brief          1 パケットのペイロードのうち、平文に使える長さを返します。
 *  @param[in]      ctx             セッション コンテキスト。暗号化の有無を参照します。
 *  @param[in]      payload_limit   1 パケットのペイロードの最大長 [byte]。POTR_INTERNAL_PAYLOAD_MIN 以上。
 *  @return         暗号化する場合は認証タグの長さを除いた値、しない場合は payload_limit [byte]。
 */
static inline size_t potr_internal_plaintext_limit(const potr_context *ctx, uint16_t payload_limit)
{
    if (ctx->service.encrypt_enabled)
    {
        return (size_t)payload_limit - POTR_CRYPTO_TAG_SIZE;
    }

    return (size_t)payload_limit;
}

/**
 *  @brief          1 パケットで受け取れるようにするペイロードの最大長を返します。
 *  @param[in]      max_payload 自局の max_payload [byte]。
 *  @return         POTR_INTERNAL_ETHERNET_PAYLOAD_MAX と max_payload の大きいほう [byte]。
 *  @note           max_payload を小さくした局も、相手が自局の上限を知る前に送るパケットを受け取れるようにするためです。
 */
static inline uint16_t potr_internal_recv_capacity_of(uint16_t max_payload)
{
    if (max_payload < POTR_INTERNAL_ETHERNET_PAYLOAD_MAX)
    {
        return (uint16_t)POTR_INTERNAL_ETHERNET_PAYLOAD_MAX;
    }

    return max_payload;
}

/**
 *  @brief          送信ウィンドウに控えとして保持する、パケットごとのペイロードの最大長を返します。
 *  @param[in]      ctx     セッション コンテキスト。通信種別と全体設定を参照します。
 *  @return         再送する通信種別では max_payload、再送しない RAW の通信種別では 0 を返します。
 *                  0 の場合、送信ウィンドウは通番だけを管理し、控えの領域を確保しません。
 */
static inline uint16_t potr_internal_send_history_payload(const potr_context *ctx)
{
    if (is_raw_type(ctx->service.type))
    {
        return 0U;
    }

    return ctx->global.max_payload;
}

#endif /* POTR_CONTEXT_H */
