/**
 *******************************************************************************
 *  @file           thread_recv_slot.h
 *  @brief          受信スロットの検索と割り当て処理の内部関数を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#ifndef THREAD_RECV_SLOT_PRIVATE_H
#define THREAD_RECV_SLOT_PRIVATE_H

#include <cplat/sync/atomic.h>
#include <porter/potr_context.h>
#include <porter/potr_peer_table.h>

/*
 * ================================================================
 * 受信セッション スロット
 *
 * 1:1 モード (potr_context が直接保持) と N:1 モード (potr_internal_peer_context が
 * ピアごとに保持) で同じ意味を持つ受信状態フィールド群を、ポインター経由で
 * 一元的に参照するためのビュー。1:1 を「ピア数 1 のスロット」として扱う
 * ことで、受信処理関数の二重実装 (n1_* 系と通常系のペア) を排除する。
 * ================================================================
 */
typedef struct thread_recv_slot
{
    potr_context *ctx;                /* 所属コンテキスト */
    potr_internal_peer_context *peer; /* N:1 のピア (1:1 モードでは NULL) */
    potr_peer_id peer_id;             /* コールバック用ピア識別子 (1:1 は POTR_PEER_NA) */
    int flow_overflow;           /* 通知キューの容量を超える DATA を破棄したか (1: 破棄した)。呼び出し元が切断する */
    int packet_has_fragment;     /* 処理中の DATA パケットを、結合中のメッセージのパケット数に数えたか (1: 数えた) */
    size_t packet_expanded_size; /* 処理中の DATA パケット 1 個の展開後の大きさの合計 [byte] */
    uint32_t packet_seq;         /* 処理中の DATA パケットの番号。再送を行う UDP だけで使う */
    uint32_t _pad_packet_seq;    /* パディング (recv_window を 8 [byte] 境界に揃える) */
    potr_internal_window *recv_window;
    potr_internal_window *send_window;   /* NACK 再送元 */
    cplat_local_lock *send_window_mutex; /* send_window 保護 */
    uint32_t *session_id;                /* 自セッション識別子 (制御パケット構築) */
    cplat_utc_time *session_ts;          /* 自セッション開始時刻 */
    cplat_ipv4_endpoint *dest_addr;      /* 送信先配列 (POTR_MAX_PATH) */
    potr_internal_response_record *reject_record;     /* 1:1 の双方向と N:1 で、相手へ最後に REJECT を返した記録 */
    potr_internal_receive_start *receive_start;       /* 受信の状態を作り直しても残す、受け取り始めの番号 */
    uint32_t *peer_window_size;                       /* 相手が知らせた window_size (0 は不明) */
    potr_internal_tx_session *tx_session;             /* 自セッションの送出番号 (NACK と再送の番号の比較) */
    potr_internal_accepted_counter *accepted_counter; /* 相手のセッションから受け入れた最大の送出番号 (NACK に載せる) */
    uint32_t *peer_session_id;
    cplat_utc_time *peer_session_ts;
    int *peer_session_known;
    potr_internal_recv_gap *recv_gap; /* 受信ウィンドウの欠番の待機と通知の状態 */
    int *pending_fin;
    uint32_t *fin_target_seq;
    uint8_t *frag_buf;
    size_t *frag_buf_size;
    size_t *frag_packet_count;
    int *frag_compressed;
    uint32_t *frag_first_seq; /* 結合中のメッセージの、先頭の断片が載っていた DATA パケットの番号 */
    cplat_atomic_i32 *health_alive;
    potr_internal_optional_monotonic_time *last_recv_at;
    potr_internal_optional_monotonic_time *path_last_recv_at;
    cplat_atomic_u8 *path_ping_state;
    uint8_t *remote_path_ping_state; /* 相手端の経路受信状態 (POTR_MAX_PATH) */
} thread_recv_slot;

/* 結合中の断片を捨てる。 */
static inline void thread_recv_slot_clear_fragments(thread_recv_slot *slot)
{
    *slot->frag_buf_size = 0U;
    *slot->frag_packet_count = 0U;
    *slot->frag_compressed = 0;
}

/**
 * @brief 1:1 の受信状態を参照するビューを構成します。
 * @param[out] slot 構成するビュー。NULL は許可しません。
 * @param[in,out] ctx 参照先のコンテキスト。NULL は許可しません。
 * @note 所有権は移動しません。ビューの使用中は ctx とそのバッファーを保持してください。
 *       ctx の配置が確定した後、受信処理の開始時に呼びます。
 */
void thread_recv_slot_init_ctx(thread_recv_slot *slot, potr_context *ctx);

/**
 * @brief N:1 のピアごとの受信状態を参照するビューを構成します。
 * @param[out] slot 構成するビュー。NULL は許可しません。
 * @param[in,out] ctx 所属コンテキスト。NULL は許可しません。
 * @param[in,out] peer 参照先のピア。NULL は許可しません。
 * @note 所有権は移動しません。ビューの使用中は ctx と peer を保持してください。
 *       ピアの作成後、受信処理の開始時に呼びます。
 */
void thread_recv_slot_init_peer(thread_recv_slot *slot, potr_context *ctx, potr_internal_peer_context *peer);

/**
 * @brief 順序整列済みエレメントを結合・展開して DATA コールバックへ渡します。
 * @param[in,out] slot 構成済みの受信状態ビュー。NULL は許可しません。
 * @param[in] elem 外側パケットから展開したエレメント。NULL は許可しません。
 * @note 呼び出し側は順序整列を済ませ、同じ受信状態と展開バッファーへの並行操作を避けます。
 *       呼び出し側は、外側パケットごとに、最初のエレメントを渡す前に packet_expanded_size と packet_has_fragment を 0 にします。
 *       再送を行う UDP では、packet_seq に外側パケットの番号も設定します。
 *       受け取った DATA を利用者へ渡せずに捨てた場合は、相手へ知らせるために記録します。
 *       所有権は移動しません。コールバックのデータは呼び出し中だけ有効です。
 *       未接続、結合途中、展開失敗の場合は DATA を通知しません。
 *       通知キューの容量を超える場合は DATA を破棄して slot->flow_overflow を 1 にし、以後の DATA も破棄します。
 *       呼び出し側は、配信の区切りで flow_overflow を確認し、その相手との通信を切断してから 0 へ戻します。
 */
void thread_recv_slot_deliver_payload_elem(thread_recv_slot *slot, const potr_packet *elem);

#endif
