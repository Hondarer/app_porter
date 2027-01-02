/**
 *******************************************************************************
 *  @file           potr_send_thread.c
 *  @brief          データを非同期送信するスレッドを実装します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/08
 *  @version        1.0.0
 *
 *  送信キュー (potr_internal_send_queue) からペイロード エレメントを取り出して
 *  外側パケット (POTR_FLAG_DATA) を構築し sendto を呼び出す送信スレッド。\n
 *  potr_service_open (POTR_ROLE_SENDER) 時に起動し、potr_service_close 時に停止します。\n
 *  potr_service_send の flags 引数の値によらず常に起動しており、
 *  非ブロッキング送信 (POTR_SEND_BLOCKING なし) 時のみキューが使用されます。
 *
 *  @par            通番管理
 *  すべてのデータ パケットはパック コンテナー形式で送受信します。\n
 *  再送・順序整列の単位は外側パケット (UDP datagram) であり、\n
 *  通番は本スレッドが外側パケットを構築する際に付与します。\n
 *  送信ウィンドウ (ctx->send_window) への登録も本スレッドが行います。
 *
 *  @par            NACK に応える再送
 *  受信スレッドは、NACK を受けると、送信ウィンドウの DATA に印を付けて再送を渡します。
 *  本スレッドは、渡された再送を、新規の DATA より先に、古い通番から送ります。\n
 *  フロー制御や通信記録による抑制と、パッキングの待ち合わせで待つ間も、渡された再送は送ります。\n
 *  渡された再送が残っている間は、新規の DATA を送信ウィンドウに登録しません。
 *  求められた DATA が、再送する前に送信ウィンドウから外れるのを防ぐためです。
 *
 *  @par            送信の速さの制限
 *  サービスごとの残量 (infra/potr_send_limiter.h) が足りるまで、本スレッドが DATA の送出を待ちます。
 *  任意の t 秒間に送る DATA の量は「速度 × t + 集中許容量」以下になります。\n
 *  待つのは、外側パケットを組み立てる前です。送信時刻と送出番号は、待った後の封緘のときに付けます。\n
 *  再送も同じ残量を待ちます。欠落による再送が増えるのは回線が混んでいるときであり、そのときにも上限を守るためです。\n
 *  制御パケットは待たせません。待たせると、相手が切断と判定したり、終了の処理が進まなくなったりするためです。
 *  送った長さはソケットへ渡す関数が差し引き、残量が負になった分だけ、後の DATA が長く待ちます。\n
 *  待つ間は、ほかのスレッドが使うロックを保持しません。
 *
 *  @par            パッキング機能
 *  POTR_MAX_PAYLOAD - POTR_PAYLOAD_ELEM_HDR_SIZE 以下のフラグメントが
 *  複数キューに滞留している場合、送信スレッドが 1 つの外側パケットに
 *  まとめて送信します。\n
 *  以下の場合は単体 (ペイロード エレメント 1 件) のコンテナーとして送信します。
 *  - MORE_FRAG フラグが付いているエントリ (フラグメント化メッセージの途中)
 *  - キューに追加エントリが存在しない場合
 *
 *  @par            まとめ送り (TCP と UDP)
 *  送信スレッドはキューにある後続のエントリも外側パケットに組み立て、メッセージの境界をまたいで
 *  最大 send_batch_cap 個を、経路ごとに 1 回の送信呼び出しで送ります。\n
 *  外側パケットの組み立ての規則と、各外側パケットの封緘結果は変えません。
 *  メッセージの境界では待たず、キューが空になった時点で集めた分を送ります。
 *  まとめる数は、相手から受けた送出上限までに送出できる数を超えません。
 *  - TCP: TCP_NODELAY の下では送信呼び出しごとにセグメントが送り出され、セグメント数と受信側の起床が
 *    増えて処理件数が下がるため、経路ごとに 1 つのバッファーへ封緘して連結し、1 回で書き込みます。
 *  - UDP: データグラムごとの送信呼び出しのカーネルの処理が処理件数を下げるため、外側パケットごとの
 *    データグラムを 1 回の一括の送信 (potr_internal_udp_sendto_multi()) で送ります。
 *    一括の送信は、Linux では sendmmsg() の 1 回の呼び出し、Windows では sendto() の繰り返しです。
 *    一括の送信が一部だけを送って戻った場合は、残りを 1 個ずつの送信で 1 回ずつ試みます。
 *    送れたかどうかによらず、まとめた外側パケットはすべて送信ウィンドウに登録し、再送で回復します。
 *  - N:1 (unicast_bidir_n1): 同じピア宛てに続く外側パケットだけをまとめ、別のピア宛てのエントリで区切ります。
 *    まとめる数は、そのピアの送出上限までに送出できる数を超えません。
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/macro.h>
#include <cplat/base/platform.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>

#include <assert.h>
#include <limits.h>
#include <string.h>
#include <inttypes.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>

#include <porter/potr_block.h>
#include <porter/potr_context.h>
#include <porter/potr_delivery.h>
#include <porter/potr_flow_control.h>
#include <porter/potr_peer_table.h>
#include <porter/infra/potr_send_limiter.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/thread/potr_send_thread.h>
#include <porter/thread/potr_health_thread.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/window.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/trace/trace_point.h>
#include <porter/trace/trace_recorder.h>
#include <porter/infra/potr_trace.h>
#include <cplat/crt/stdlib.h>
#include <cplat/runtime/memory_lock.h>
#include <cplat/net/byteorder.h>
#include <cplat/net/socket.h>

#include "thread_recv_session.h"

/*
 * まとめ送りでは、経路ごとにパケット列を続けて封緘する。
 * 経路が複数の場合、送出通番 (tx_counter) の割り当て順は、パケットごとに経路を巡る順と異なり、
 * 1 回のまとめ送りの中で POTR_SEND_BATCH_MAX_PACKETS と経路数の積より小さい範囲でずれる。
 * 受信側は、再送攻撃の検出の窓 (直近 4,096 個の送出番号) の範囲で順不同の到着を受け入れ、
 * DATA の順序は通番 (seq_num) で整列するため、ずれの最大値をこの範囲内に保つ。
 */
static_assert(POTR_SEND_BATCH_MAX_PACKETS * POTR_MAX_PATH <
                  CPLAT_SIZEOF_MEMBER(potr_internal_replay_window, bitmap) * CHAR_BIT,
              "porter: send batch skew must stay within the replay window");
static_assert(POTR_SEND_BATCH_MAX_SIZE >=
                  POTR_PACKET_HEADER_WIRE_SIZE + POTR_DEFAULT_MAX_PAYLOAD + POTR_CRYPTO_TAG_SIZE,
              "porter: POTR_SEND_BATCH_MAX_SIZE must hold a packet of the default max payload");
static_assert(POTR_SEND_BATCH_MAX_PACKETS <= CPLAT_SOCKET_SENDTO_MULTI_MAX,
              "porter: POTR_SEND_BATCH_MAX_PACKETS must not exceed CPLAT_SOCKET_SENDTO_MULTI_MAX");

/* 送信スレッド本体 */
/** 1 回の走査で送出を見送るピアの数の上限。超える分は次の走査で扱う。 */
#define FLOW_DEFERRED_SKIP_MAX 16U

static_assert(FLOW_DEFERRED_SKIP_MAX >= 1U && FLOW_DEFERRED_SKIP_MAX <= UINT32_MAX,
              "porter: FLOW_DEFERRED_SKIP_MAX out of range");

/**
 *  N:1 モードで、抑制中のピア宛のために送出を保留したエントリ。ペイロードは構造体の直後に置く。
 *  送信キューの登録順を保つ 1 本のリストで管理し、同じピア宛のエントリの順序を変えない。
 */
typedef struct potr_internal_deferred_entry
{
    struct potr_internal_deferred_entry *next; /**< 次の保留エントリ。 */
    potr_peer_id peer_id;                      /**< 宛先のピア識別子。 */
    uint64_t ticket;                           /**< 送信キューのエントリの番号。結果の記録に使う。 */
    uint16_t flags;                            /**< ペイロード エレメント フラグ。 */
    uint16_t payload_size;                     /**< ペイロード長 [byte]。 */
    uint8_t is_blocking;                       /**< 送信の結果を待つ送信のエントリか (1: 待つ、0: 待たない)。 */
    uint8_t _pad_blocking[3];                  /**< パディング (rest_lost_result を 4 [byte] 境界に揃える)。 */

    /** 同じピア宛てのこの直後の断片を失った場合は、その理由。残りの断片を送らない。失っていなければ POTR_OK。 */
    int rest_lost_result;
    int finished;  /**< 結果を記録したか (1: 記録した)。記録した項目は、一覧の走査で取り除く。 */
    size_t offset; /**< 次に送る位置 [byte]。0 は先頭。 */
} potr_internal_deferred_entry;

/**
 *  送信キューから取り出した 1 件と、その中で次に送る位置。
 *  1 件が送る大きさを超える場合は、送る直前に分ける。ペイロードは、完了を記録するまで送信キューが保持するため、複写しない。
 */
typedef struct potr_internal_send_cursor
{
    potr_internal_payload_elem entry; /**< 取り出した 1 件。 */
    size_t offset;                    /**< 次に送る位置 [byte]。0 は先頭。 */
    int pending;                      /**< 送り終えていないデータがあるか (1: ある、0: ない)。 */
    int refused; /**< 前のまとめ送りで、この 1 件のデータがすべての経路で拒まれたか (1: 拒まれた、0: 拒まれていない)。 */
} potr_internal_send_cursor;

/**
 *  1 回のまとめ送りの、外側パケットごとのエントリの範囲と、送出の結果。
 *  再送をしない UDP で、すべての経路で拒まれたパケットに載せたエントリを、失敗として記録するために使う。
 *  エントリは、まとめ送りの中で取り出した順に 0 から数える。
 */
typedef struct packet_entry_map
{
    int first_entries[POTR_SEND_BATCH_MAX_PACKETS]; /**< 外側パケットに載せた、最初のエントリの番号。 */
    int last_entries[POTR_SEND_BATCH_MAX_PACKETS];  /**< 外側パケットに載せた、最後のエントリの番号。 */
    int refused[POTR_SEND_BATCH_MAX_PACKETS];       /**< すべての経路で拒まれたか (1: 拒まれた、0: 拒まれていない)。 */
} packet_entry_map;

/** udp_flush_packets() の戻り値。渡された再送が残っているため、何も送らず、登録もしなかったことを表します。結果コードは 0 以下です。 */
#define FLUSH_RESEND_FIRST 1

/** udp_flush_packets() の戻り値。1 個も送れない残量のため、何も送らず、登録もしなかったことを表します。 */
#define FLUSH_BUDGET_SHORT 2

/** tcp_flush_packets() の戻り値。保持中の DATA を送り直す途中で、送信の速さの制限の残量が足りないことを表します。 */
#define FLUSH_RESEND_BUDGET_SHORT 5

/** wait_peer_sendable() の戻り値。宛先のピアが抑制中のため、エントリを保留したことを表します。 */
#define PEER_ENTRY_DEFERRED 3

/** wait_send_budget() の戻り値。残量が足りずに待ったため、最初から確かめ直すことを表します。待つのをやめた理由の結果コードと区別します。 */
#define SEND_BUDGET_WAITED 4

/** 保持中の DATA を TCP の新しいグループへ送り直している途中の位置です。残量を待った後に、続きから送るために使います。 */
typedef struct tcp_resend_progress
{
    uint64_t generations[POTR_MAX_PATH]; /**< 送り直している接続の世代。接続が替わった場合は、最初から送り直す。 */
    uint32_t next_seq;                   /**< 次に送り直す通番。 */
    uint8_t is_started;                  /**< 途中まで送り直したか (1: 送り直した、0: 送り直していない)。 */
    uint8_t has_waited;                  /**< 送り直しの間に残量を待ったか (1: 待った、0: 待っていない)。 */
    uint8_t group;                       /**< 送り直しているグループ。 */
    uint8_t _pad;                        /**< パディング。 */
} tcp_resend_progress;

/** 送信の速さを制限しない場合に使う、1 つの経路へ送ってよい量です。 */
#define SEND_BUDGET_UNLIMITED SIZE_MAX

/** 渡された再送を 1 個送ろうとした結果です。 */
typedef enum resend_result
{
    RESEND_RESULT_NONE,        /**< 渡された再送がない。 */
    RESEND_RESULT_SENT,        /**< 1 個送った。 */
    RESEND_RESULT_REJECTED,    /**< DATA を取り出せないため、REJECT を返した。 */
    RESEND_RESULT_BUDGET_SHORT /**< 残量が足りないため、送っていない。 */
} resend_result;

static int should_track_valid_data_send_time(const potr_context *ctx);
static void append_payload_elem(uint8_t *packed_buf, size_t *packed_size, const potr_internal_payload_elem *entry);
static potr_internal_payload_elem rest_of_entry(const potr_internal_payload_elem *entry, size_t offset);
static size_t append_entry_piece(uint8_t *packed_buf, size_t *packed_size, size_t packed_limit,
                                 const potr_internal_payload_elem *entry, size_t offset);
static int has_room_for_piece(size_t packed_size, size_t packed_limit);
static void trace_tcp_frames(potr_context *ctx, int path_idx, const potr_packet *packets, size_t n_packets,
                             const uint8_t *wire_buf, size_t sent_size, int retransmit);
static int tcp_write_path(potr_context *ctx, int path_idx, const potr_packet *packets, size_t n_packets,
                          int retransmit);
static int tcp_write_all_paths(potr_context *ctx, const potr_packet *packets, size_t n_packets, uint8_t paths,
                               int retransmit);
static int tcp_retained_fits_peer(potr_context *ctx, size_t packed_limit);
static int tcp_flush_packets(potr_context *ctx, uint64_t epoch, const uint8_t *payload_base, size_t payload_stride,
                             const size_t *payload_lens, size_t *n_packets, size_t *needed,
                             tcp_resend_progress *progress);
static int tcp_resend_retained(potr_context *ctx, const potr_internal_path_group_result *selection, size_t packed_limit,
                               size_t *needed, tcp_resend_progress *progress);
static void read_tcp_generations(potr_context *ctx, uint8_t paths, uint64_t *generations);
static int flush_packets(potr_context *ctx, uint64_t epoch, const uint8_t *payload_base, size_t payload_stride,
                         const size_t *payload_lens, size_t n_packets, int *refused);
static int udp_flush_packets(potr_context *ctx, uint64_t epoch, const uint8_t *payload_base, size_t payload_stride,
                             const size_t *payload_lens, size_t *n_packets, size_t *needed, int *refused);
static int discard_reason(potr_context *ctx, uint64_t epoch);
static void begin_refused(const potr_context *ctx, int *refused, size_t n_packets);
static void clear_refused_if_sent(int *refused, const int *results, size_t n_packets);
static int udp_send_path(potr_context *ctx, potr_internal_tx_session *session, int path_idx, const potr_packet *packets,
                         size_t n_packets, const cplat_ipv4_endpoint *endpoint, int *results);
static int udp_send_path_dest(potr_context *ctx, potr_internal_tx_session *session,
                              const potr_internal_peer_context *group_peer, int path_idx, const potr_packet *packets,
                              size_t n_packets, const cplat_ipv4_endpoint *endpoint, int *results);
static int seal_udp_packet(potr_context *ctx, potr_internal_tx_session *session,
                           const potr_internal_peer_context *group_peer, const potr_packet *packet, uint8_t *wire,
                           size_t *wire_size);
static int udp_flush_packets_peer(potr_context *ctx, potr_internal_peer_context *peer, uint8_t data_paths,
                                  const uint8_t *payload_base, size_t payload_stride, const size_t *payload_lens,
                                  size_t n_packets, int *refused);
static int take_lost_message_result(potr_internal_peer_context *peer, uint16_t flags);
static void note_lost_fragment(potr_context *ctx, const potr_internal_payload_elem *entry, int result);
static void note_tcp_result_locked(potr_context *ctx, int n_entries, int result);
static int tcp_discard_result(potr_context *ctx, int result);
static void complete_entries(potr_context *ctx, potr_peer_id peer_id, int n_entries, int result);
static void report_dropped(potr_context *ctx, potr_peer_id peer_id);
static void complete_batch(potr_context *ctx, potr_internal_send_cursor *cursor, const packet_entry_map *map,
                           size_t n_packets, int n_entries, int result);
static void send_packed_peer_mode(potr_context *ctx, const potr_internal_payload_elem *first);
static void send_peer_batch(potr_context *ctx, potr_internal_send_cursor *cursor, uint32_t allowance, size_t budget);
static int flush_peer_batch(potr_context *ctx, const potr_internal_send_cursor *cursor,
                            const potr_internal_payload_elem *target, const uint8_t *payload_base, size_t stride,
                            const size_t *payload_lens, size_t *n_packets, size_t *needed, int *refused);
static int check_group_entry(potr_context *ctx, const potr_internal_peer_context *peer,
                             const potr_internal_payload_elem *entry);
static int select_peer_batch(potr_context *ctx, potr_internal_peer_context *peer, const size_t *payload_lens,
                             size_t *n_packets, uint8_t *data_paths, size_t *needed);
static size_t assemble_batch(potr_context *ctx, const potr_internal_payload_elem *peer_first, size_t packed_limit,
                             uint32_t allowance, size_t budget, potr_internal_send_cursor *cursor, int *n_entries,
                             const uint8_t **payload_base_out, size_t *stride_out, size_t *payload_lens,
                             packet_entry_map *map);
static int next_packet_exceeds_budget(potr_context *ctx, const potr_internal_payload_elem *peer_first,
                                      size_t packed_limit, const potr_internal_send_cursor *cursor, size_t used,
                                      size_t budget);
static size_t assemble_packet(potr_context *ctx, const potr_internal_payload_elem *peer_first, uint8_t *packed_buf,
                              size_t packed_limit, potr_internal_send_cursor *cursor, int *n_entries);
static int take_next_entry(potr_context *ctx, const potr_internal_payload_elem *peer_first, int same_message,
                           potr_internal_send_cursor *cursor, int *n_entries);
static void pack_queued_entries(potr_context *ctx, const potr_internal_payload_elem *peer_first, uint64_t epoch,
                                uint8_t *packed_buf, size_t packed_limit, size_t *packed_size, int *n_entries);
static int send_batch(potr_context *ctx, potr_internal_send_cursor *cursor, int *n_entries, uint32_t allowance,
                      size_t budget, packet_entry_map *map, size_t *n_packets);
static int waits_for_packing(const potr_context *ctx, const potr_internal_send_cursor *cursor);
static int send_after_pack_wait(potr_context *ctx, potr_internal_send_cursor *cursor, int *n_entries,
                                packet_entry_map *map, size_t *n_packets);
static int peer_send_deferred(potr_context *ctx, potr_peer_id peer_id, int *blocked, uint32_t *allowance);
static int defer_entry_if_blocked(potr_context *ctx, const potr_internal_payload_elem *entry, uint32_t *allowance);
static potr_internal_deferred_entry *next_deferred_of_peer(const potr_internal_deferred_entry *node);
static void release_deferred_count(potr_internal_peer_context *peer);
static size_t measure_deferred_packet(const potr_internal_deferred_entry *node, size_t packed_limit);
static int send_deferred_packet(potr_context *ctx, potr_internal_deferred_entry *node, size_t *needed);
static void flush_deferred_entries(potr_context *ctx, int drop_all);
static int pop_entry(potr_context *ctx, potr_internal_payload_elem *first);
static int pop_entry_timed(potr_context *ctx, potr_internal_payload_elem *first, cplat_timespan timeout);
static int pop_peer_mode(potr_context *ctx, potr_internal_payload_elem *first);
static void note_data_sent(potr_context *ctx, potr_internal_peer_context *peer, uint32_t next_seq);
static int probe_deliveries(potr_context *ctx, cplat_timespan *wait);
static potr_internal_optional_monotonic_time probe_delivery(potr_context *ctx, potr_internal_peer_context *peer,
                                                            cplat_monotonic_time now);
static int is_later(cplat_monotonic_time left, cplat_monotonic_time right);
static cplat_monotonic_time add_span(cplat_monotonic_time base, cplat_timespan span);
static int is_pop_interrupted(potr_context *ctx, int pop_result);
static int send_requested_resends(potr_context *ctx);
static int send_resends(potr_context *ctx);
static resend_result resend_oldest_of_peers(potr_context *ctx, int *peer_idx, size_t *needed);
static resend_result resend_oldest(potr_context *ctx, potr_internal_peer_context *peer, size_t *needed);
static resend_result resend_marked(potr_context *ctx, potr_internal_peer_context *peer,
                                   const potr_internal_window *window, uint32_t seq,
                                   const potr_internal_packet_session_hdr *requester, size_t *needed,
                                   potr_internal_nack_sent *sent);
static int build_reject(const potr_context *ctx, const potr_internal_peer_context *peer, uint32_t seq,
                        const potr_internal_packet_session_hdr *requester, uint8_t *payload, potr_packet *packet);
static uint8_t select_resend_paths(potr_context *ctx, potr_internal_peer_context *peer);
static potr_internal_nack_sent send_to_paths(potr_context *ctx, potr_internal_peer_context *peer, uint8_t paths,
                                             const potr_packet *packet, int retransmit);
static int wait_sendable(potr_context *ctx, const potr_internal_send_cursor *cursor, uint32_t *allowance,
                         size_t *budget);
static int wait_assembled_sendable(potr_context *ctx, uint64_t epoch, size_t needed, uint64_t *generation);
static int wait_peer_sendable(potr_context *ctx, const potr_internal_payload_elem *entry, uint32_t *allowance,
                              size_t *budget);
static size_t measure_peer_packet(potr_context *ctx, const potr_internal_payload_elem *entry, size_t *n_paths);
static int wait_send_budget(potr_context *ctx, size_t size, uint64_t *generation, size_t *available);
static uint64_t current_wake_generation(potr_context *ctx);
static int check_send_budget(potr_context *ctx, size_t size, size_t *available, cplat_timespan *wait);
static int limit_packets_to_budget(potr_context *ctx, const size_t *payload_lens, size_t n_paths, size_t *n_packets,
                                   size_t *needed);
static size_t count_packets_in_budget(const potr_context *ctx, const size_t *payload_lens, size_t n_packets,
                                      size_t n_paths, size_t available);
static size_t packet_wire_size(const potr_context *ctx, size_t packed_size);
static size_t count_data_paths(potr_context *ctx);
static int select_peer_paths(potr_context *ctx, potr_internal_peer_context *peer, uint8_t *data_paths);
static size_t count_paths(uint8_t paths, int n_paths);
static potr_internal_peer_context *lock_peer_for_data(potr_context *ctx, potr_peer_id peer_id);
static void wait_trace_resume(potr_context *ctx);
static cplat_timespan trace_recheck_wait(void);
static int flow_control_sender_idle(potr_context *ctx);
static uint32_t wait_flow_resume(potr_context *ctx, uint64_t epoch);
static void send_thread_func(void *arg);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_send_thread_start(potr_context *ctx)
{
    if (ctx == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    cplat_atomic_store_i32(&ctx->send_thread_running, 1, CPLAT_MEMORY_ORDER_RELEASE);

    if (cplat_thread_create(&ctx->send_thread, send_thread_func, ctx) != CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->send_thread_running, 0, CPLAT_MEMORY_ORDER_RELEASE);

        /* cplat のスレッド生成失敗には、porter の分類へ変換できる詳細コードがない。 */
        return POTR_ERR_UNKNOWN;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_send_thread_stop(potr_context *ctx)
{
    if (ctx->send_thread == NULL)
    {
        return;
    }

    cplat_atomic_store_i32(&ctx->send_thread_running, 0, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_send_queue_shutdown(&ctx->send_queue);

    cplat_thread_join(ctx->send_thread, cplat_timespan_infinity());

    ctx->send_thread = NULL;
}

/*
 * 有効データの送信時刻を記録し、DATA の送信中の PING を抑えるかを判定する。
 * 片方向の RAW の 3 種の場合は 1、それ以外は 0 を返す。
 * unicast、multicast、broadcast では記録しない。大きいパケットを受け取れない受信者も、小さい PING で送信者を知り、
 * 受信報告を返せるよう、DATA の送信中も health_interval ごとに PING を送るためである。
 * RAW は受信報告がなく、届いていない DATA があっても受信者には接続中に見えるため、DATA の送信中は PING を送らない。
 */
static int should_track_valid_data_send_time(const potr_context *ctx)
{
    return ctx != NULL && !ctx->is_multi_peer && is_oneway_udp_type(ctx->service.type) &&
           is_raw_type(ctx->service.type);
}

/* ペイロード エレメントを packed_buf に追記する。 */
static void append_payload_elem(uint8_t *packed_buf, size_t *packed_size, const potr_internal_payload_elem *entry)
{
    uint16_t flags_nbo = cplat_hton16(entry->flags);
    uint32_t plen_nbo = cplat_hton32((uint32_t)entry->payload_size);

    memcpy(packed_buf + *packed_size, &flags_nbo, POTR_ELEM_HDR_FLAGS_SIZE);
    *packed_size += POTR_ELEM_HDR_FLAGS_SIZE;
    memcpy(packed_buf + *packed_size, &plen_nbo, POTR_ELEM_HDR_PLEN_SIZE);
    *packed_size += POTR_ELEM_HDR_PLEN_SIZE;
    memcpy(packed_buf + *packed_size, entry->payload, entry->payload_size);
    *packed_size += entry->payload_size;
}

/*
 * 取り出した 1 件のうち、offset [byte] から後ろを返す。
 * 途中から始まる場合は、前にデータがあることを示す CONTINUATION を付ける。圧縮の印は、すべての断片が元の印を持つ。
 */
static potr_internal_payload_elem rest_of_entry(const potr_internal_payload_elem *entry, size_t offset)
{
    potr_internal_payload_elem rest = *entry;

    if (offset != 0U)
    {
        rest.flags = (uint16_t)(rest.flags | POTR_FLAG_CONTINUATION);
        rest.payload += offset;
        rest.payload_size = (uint16_t)(rest.payload_size - offset);
    }

    return rest;
}

/*
 * 取り出した 1 件の offset [byte] から後ろを、外側パケットの平文の上限 (packed_limit) に収まる分だけ追記する。
 * 収まらない場合は分け、続きがあることを示す MORE_FRAG を付ける。
 * 受信側から見ると、送信 API が最初から小さく分けたメッセージと同じ形になる。
 * 次に送る位置を返す。1 件を送り終えた場合は、1 件の長さと等しい。
 * 呼び出し元は、has_room_for_piece() で 1 [byte] 以上を追記できることを確かめる。
 */
static size_t append_entry_piece(uint8_t *packed_buf, size_t *packed_size, size_t packed_limit,
                                 const potr_internal_payload_elem *entry, size_t offset)
{
    potr_internal_payload_elem piece = rest_of_entry(entry, offset);
    size_t room = packed_limit - *packed_size - POTR_PAYLOAD_ELEM_HDR_SIZE;

    if ((size_t)piece.payload_size > room)
    {
        piece.flags = (uint16_t)(piece.flags | POTR_FLAG_MORE_FRAG);
        piece.payload_size = (uint16_t)room;
    }

    append_payload_elem(packed_buf, packed_size, &piece);

    return offset + (size_t)piece.payload_size;
}

/* 外側パケットに、データを 1 [byte] 以上持つエレメントを追記できるかを返す。 */
static int has_room_for_piece(size_t packed_size, size_t packed_limit)
{
    return packed_size + POTR_PAYLOAD_ELEM_HDR_SIZE < packed_limit;
}

/*
 * 連結して書き込んだ TCP のフレームを、1 個ずつ通信記録へ渡す。
 * wire_buf は n_packets 個のフレームを連結した封緘済みの領域、sent_size は実際に書き込めた長さである。
 * 末尾まで書き込めたフレームを成功、途中までしか書き込めなかったフレームと書き込めなかったフレームを失敗として記録する。
 * retransmit は、送信側で再送と判定した DATA の場合に 1 を渡す。
 */
static void trace_tcp_frames(potr_context *ctx, int path_idx, const potr_packet *packets, size_t n_packets,
                             const uint8_t *wire_buf, size_t sent_size, int retransmit)
{
    size_t offset = 0U;
    size_t i;

    for (i = 0U; i < n_packets; i++)
    {
        uint16_t payload_size;
        size_t frame_len;
        int frame_result;

        memcpy(&payload_size, wire_buf + offset + POTR_PACKET_PAYLOAD_SIZE_OFFSET, sizeof(payload_size));
        frame_len = POTR_PACKET_HEADER_SIZE + (size_t)cplat_ntoh16(payload_size);

        if (offset + frame_len <= sent_size)
        {
            frame_result = POTR_OK;
        }
        else
        {
            frame_result = POTR_ERR_IO;
        }

        potr_internal_trace_point_send(ctx, path_idx, &packets[i], wire_buf + offset, frame_len, NULL, frame_result,
                                       retransmit);
        offset += frame_len;
    }
}

/*
 * TCP の指定 path へ、packets の n_packets 個のパケットを順に封緘して連結し、1 回の送信呼び出しで書き込む。
 * 1 個の場合は crypto_buf、複数の場合は send_batch_wire_buf (send_batch_cap 個分) を封緘先とする。
 * 相手端は CONNECTED になる前に受信した DATA を破棄するため、未通知の経路状態があれば先に PING を書き込む。
 * 書き込めなかった path はストリームの途中が欠けるため、ソケットを停止して受信スレッドに切断を検知させる。
 * 成功時は POTR_OK、path が未接続、封緘または書き込みに失敗した場合は POTR_ERR_DISCONNECTED を返す。
 * retransmit は、送信側で再送と判定した DATA の場合に 1 を渡し、通信記録の再送の印に使う。
 * 呼び出し元は send_window_mutex を保持する。
 */
static int tcp_write_path(potr_context *ctx, int path_idx, const potr_packet *packets, size_t n_packets, int retransmit)
{
    int result = POTR_ERR_DISCONNECTED;
    uint8_t *wire_buf = (n_packets > 1U) ? ctx->send_batch_wire_buf : ctx->crypto_buf;

    cplat_local_lock_lock(ctx->tcp_send_mutex[path_idx], cplat_timespan_infinity());

    if (ctx->tcp_conn_fd[path_idx] != CPLAT_INVALID_SOCKET)
    {
        cplat_error detail;
        uint64_t generation = 0U;
        int announce_result;
        int sealed;
        size_t total_len = 0U;
        size_t i;

        if (ctx->tcp_lifecycle_mutex[path_idx] != NULL)
        {
            cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[path_idx], cplat_timespan_infinity());
            generation = ctx->tcp_conn_generation[path_idx];
            cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[path_idx]);
        }

        announce_result = potr_internal_tcp_announce_ping_state_locked(ctx, path_idx);
        sealed = (announce_result == POTR_OK);

        if (!sealed)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "send_thread[service_id=%" PRId64
                       "]: path[%d] PING before DATA failed (result=%d), disconnecting",
                       ctx->service.service_id, path_idx, announce_result);
        }

        /* 一部のパケットだけを書き込むとストリームの途中が欠けるため、すべて封緘できた場合に限り書き込む。 */
        for (i = 0U; sealed && i < n_packets; i++)
        {
            size_t wire_size = ctx->crypto_buf_size;

            if (potr_internal_packet_seal_for_context(ctx, &ctx->tx_session, &packets[i], wire_buf + total_len,
                                                      &wire_size) != POTR_OK)
            {
                sealed = 0;
            }
            else
            {
                total_len += wire_size;
            }
        }

        if (!sealed)
        {
            potr_internal_tcp_conn_request_close(ctx, path_idx, generation);
        }
        else
        {
            size_t sent_size = 0U;
            int send_result =
                potr_internal_tcp_send_all_locked(ctx, path_idx, wire_buf, total_len, &sent_size, &detail);

            /* 通信記録を利用するサービスに限り、連結したフレームを 1 個ずつ記録する。 */
            if (ctx->trace_recorder != NULL)
            {
                if (send_result == POTR_OK)
                {
                    sent_size = total_len;
                }

                trace_tcp_frames(ctx, path_idx, packets, n_packets, wire_buf, sent_size, retransmit);
            }

            if (send_result == POTR_OK)
            {
                result = POTR_OK;
            }
            else
            {
                POTR_TRACE_SOCKET_FAILURE(CPLAT_TRACE_LEVEL_ERROR, &detail,
                                          "send_thread[service_id=%" PRId64 "]: path[%d] send failed, disconnecting",
                                          ctx->service.service_id, path_idx);
            }
        }
    }

    cplat_local_lock_unlock(ctx->tcp_send_mutex[path_idx]);

    return result;
}

/*
 * TCP の指定された経路集合へ、同じパケット列 (packets の n_packets 個) を書き込む。
 * 送信バッファーに空きがない path は、他の path が書き込めた場合に限り今回のパケット列を飛ばす。
 * TCP 受信側は欠けた通番を補えないため、どの path にも書き込めないままパケットを捨ててはならない。
 * まとめたパケット列は、この判定を 1 つの単位として行う。
 * いずれかの path に書き込めた場合は POTR_OK、どの path にも書き込めない場合は POTR_ERR_DISCONNECTED を返す。
 * retransmit は、送信側で再送と判定した DATA の場合に 1 を渡し、通信記録の再送の印に使う。
 * 呼び出し元は send_window_mutex を保持する。
 */
static int tcp_write_all_paths(potr_context *ctx, const potr_packet *packets, size_t n_packets, uint8_t paths,
                               int retransmit)
{
    int skipped[POTR_MAX_PATH];
    int sent_any = 0;
    int i;

    if (cplat_atomic_load_i32(&ctx->tcp_active_paths, CPLAT_MEMORY_ORDER_ACQUIRE) <= 0)
    {
        return POTR_ERR_DISCONNECTED;
    }

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        skipped[i] = 0;
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        int writable = 1;

        if ((paths & (uint8_t)(1U << i)) == 0U || ctx->tcp_conn_fd[i] == CPLAT_INVALID_SOCKET)
        {
            continue;
        }

        /* 送信バッファーの空きを送信用ロックの下で無待機確認する。 */
        {
            int check_rc = potr_internal_tcp_check_writable(ctx, i);
            if (check_rc == POTR_ERR_CANCELED || check_rc == POTR_ERR_DISCONNECTED)
            {
                continue;
            }

            if (check_rc == POTR_ERR_TIMEOUT)
            {
                writable = 0;
            }
        }

        if (writable)
        {
            /* 警告の後は、書き込み可能の判定を数え、POTR_TCP_BUF_FULL_SUPPRESS_COUNT 回で抑制を解く。 */
            if (ctx->buf_full_suppress_cnt[i] > 0)
            {
                ++ctx->buf_full_suppress_cnt[i];

                if (ctx->buf_full_suppress_cnt[i] > POTR_TCP_BUF_FULL_SUPPRESS_COUNT)
                {
                    ctx->buf_full_suppress_cnt[i] = 0;
                }
            }

            if (tcp_write_path(ctx, i, packets, n_packets, retransmit) == POTR_OK)
            {
                sent_any = 1;
            }
        }
        else
        {
            skipped[i] = 1;
        }
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        if (!skipped[i])
        {
            continue;
        }

        if (!sent_any)
        {
            /* どの path にも書き込めていないため、空きを待って書き込む。 */
            if (tcp_write_path(ctx, i, packets, n_packets, retransmit) == POTR_OK)
            {
                sent_any = 1;
            }
        }
        else if (ctx->buf_full_suppress_cnt[i] == 0)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
                       "send_thread[service_id=%" PRId64 "]: path[%d]"
                       " send buffer full, packet sent on other path only",
                       ctx->service.service_id, i);
            ctx->buf_full_suppress_cnt[i] = 1;
        }
    }

    return sent_any ? POTR_OK : POTR_ERR_DISCONNECTED;
}

/*
 * 送信ウィンドウが保持する DATA が、すべて平文の上限 (packed_limit) に収まるかを返す。
 * 呼び出し元は send_window_mutex を保持する。
 */
static int tcp_retained_fits_peer(potr_context *ctx, size_t packed_limit)
{
    uint32_t seq;

    for (seq = ctx->send_window.base_seq; seq != ctx->send_window.next_seq; seq++)
    {
        potr_packet packet;

        if (potr_internal_window_send_get(&ctx->send_window, seq, &packet) == POTR_OK &&
            (size_t)cplat_ntoh16(packet.payload_size) > packed_limit)
        {
            return 0;
        }
    }

    return 1;
}

/*
 * TCP で、詰め済みのペイロード n_packets 個から連番の外側パケットを構築し、選択した経路へまとめて書き込む。
 * i 番目のペイロードは payload_base + i * payload_stride から始まる payload_lens[i] [byte] である。
 * 再送が必要な場合は、保持中の DATA を新しい DATA より先に 1 個ずつ送り直す。
 * 相手が受け取れない大きさのパケットを書き込むと、相手が接続を切断するため、次の 2 つの場合は書き込まない。
 * TCP の相手の値は設定だけで決まるため、小さくなった相手は、起動し直した別の受信者である。
 * - 保持中の DATA に大きすぎるものがある場合は、前の相手への続きであり要らないため、送り直しをやめる。
 * - 詰め済みのペイロードに大きすぎるものがある場合は、組み立てた後に前の相手との通信が切れたため、切断として扱う。
 * どれかの path に書き込めた場合に限り、送ったパケットを send_window に登録して通番を進める。
 * どの path にも書き込めない場合は登録せず、次の送信で同じ通番を使う。
 * *n_packets は 1 以上とし、2 以上の場合は send_batch_cap 以下とする。
 * epoch と、送信の速さを制限する場合の *n_packets と *needed、FLUSH_BUDGET_SHORT の扱いは、udp_flush_packets() と同じである。
 * 保持中の DATA を送り直す途中で残量が足りない場合は、FLUSH_RESEND_BUDGET_SHORT を返す。必要な残量を *needed に、
 * 続きの位置を *progress に格納する。呼び出し元は、残量を待ってから、同じ *progress を渡して呼び出し直す。
 * 成功時は POTR_OK を返す。パケットを構築できない場合と、どの path にも書き込めない場合はエラー コードを返す。
 */
static int tcp_flush_packets(potr_context *ctx, uint64_t epoch, const uint8_t *payload_base, size_t payload_stride,
                             const size_t *payload_lens, size_t *n_packets, size_t *needed,
                             tcp_resend_progress *progress)
{
    potr_packet packets[POTR_SEND_BATCH_MAX_PACKETS];
    potr_internal_packet_session_hdr shdr = {0};
    potr_internal_path_group_result selection;
    size_t packed_limit;
    size_t count = *n_packets;
    uint32_t seq;
    size_t i;
    int result;

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    /* send_window へのアクセスを排他制御する (送信スレッド・ヘルス チェック スレッド・受信スレッドが競合)。 */
    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());

    result = discard_reason(ctx, epoch);
    if (result != POTR_OK)
    {
        cplat_local_lock_unlock(ctx->send_window_mutex);
        return result;
    }

    result = potr_internal_path_group_select(ctx, NULL, &selection);
    if (result != POTR_OK || selection.disconnected)
    {
        cplat_local_lock_unlock(ctx->send_window_mutex);

        if (result != POTR_OK)
        {
            return result;
        }

        return POTR_ERR_DISCONNECTED;
    }

    packed_limit = potr_internal_plaintext_limit(ctx, potr_internal_send_payload_limit(ctx, NULL));

    for (i = 0U; i < count; i++)
    {
        if (payload_lens[i] > packed_limit)
        {
            cplat_local_lock_unlock(ctx->send_window_mutex);
            return POTR_ERR_DISCONNECTED;
        }
    }

    seq = ctx->send_window.next_seq;

    for (i = 0U; i < count; i++)
    {
        result = potr_internal_packet_build_packed(&packets[i], &shdr, seq + (uint32_t)i,
                                                   payload_base + i * payload_stride, payload_lens[i], 0U);
        if (result != POTR_OK)
        {
            cplat_local_lock_unlock(ctx->send_window_mutex);
            return result;
        }
    }

    if (selection.tcp_resend)
    {
        result = tcp_resend_retained(ctx, &selection, packed_limit, needed, progress);
    }

    if (result == POTR_OK && progress->has_waited != 0U)
    {
        /* 送り直しの間に残量を待った場合は、新しい DATA を送る前に、相手のフロー制御を確かめ直させる。 */
        progress->has_waited = 0U;
        *needed = 0U;
        result = FLUSH_BUDGET_SHORT;
    }

    if (result == POTR_OK)
    {
        result =
            limit_packets_to_budget(ctx, payload_lens, count_paths(selection.data_paths, ctx->n_path), &count, needed);
    }

    if (result != POTR_OK)
    {
        cplat_local_lock_unlock(ctx->send_window_mutex);
        return result;
    }

    *n_packets = count;

    result = tcp_write_all_paths(ctx, packets, count, selection.selected_paths, 0);
    if (result == POTR_OK && selection.data_paths != selection.selected_paths)
    {
        /*
         * 選択したグループの経路へは書き込み済みであり、ほかのグループへの複製の失敗で送信の結果は変わらず、
         * 書き込みの失敗は tcp_write_path がトレースするため、戻り値は明示的に破棄する。
         */
        (void)tcp_write_all_paths(ctx, packets, count, (uint8_t)(selection.data_paths & ~selection.selected_paths), 0);
    }

    if (result == POTR_OK)
    {
        for (i = 0U; i < count; i++)
        {
            /* 満杯でも最古のエントリを追い出して格納し、NULL の場合だけ失敗する契約のため、戻り値は明示的に破棄する。 */
            (void)potr_internal_window_send_push(&ctx->send_window, &packets[i]);
        }

        ctx->send_has_data = 1;

        /* 完了を記録するまでに接続が切れた場合に気付けるよう、書いた時点の接続を覚える。 */
        ctx->tcp_written_connection_number = ctx->tcp_connection_number;
    }

    cplat_local_lock_unlock(ctx->send_window_mutex);

    return result;
}

/*
 * TCP で、保持中の DATA を、選択したグループの経路へ、新しい DATA より先に 1 個ずつ送り直す。
 * 送信の速さを制限する場合は、1 個ごとに残量を確かめる。足りなければ、続きの位置を *progress に残し、必要な残量を *needed に
 * 格納して FLUSH_RESEND_BUDGET_SHORT を返す。待つ間に経路または接続が替わった場合は、最初から送り直す。
 * すべて送り直した場合は POTR_OK、書き込めない場合はその結果コードを返す。
 * 相手が受け取れない大きさの DATA を保持している場合は、送り直さずに POTR_OK を返す。
 * 呼び出し元は send_window_mutex を保持する。
 */
static int tcp_resend_retained(potr_context *ctx, const potr_internal_path_group_result *selection, size_t packed_limit,
                               size_t *needed, tcp_resend_progress *progress)
{
    const size_t n_paths = count_paths(selection->selected_paths, ctx->n_path);
    uint64_t generations[POTR_MAX_PATH] = {0U};
    uint32_t seq = ctx->send_window.base_seq;

    read_tcp_generations(ctx, selection->selected_paths, generations);

    if (progress->is_started != 0U && progress->group == selection->next_group &&
        memcmp(progress->generations, generations, sizeof(generations)) == 0)
    {
        seq = progress->next_seq;
    }
    else if (tcp_retained_fits_peer(ctx, packed_limit) == 0)
    {
        seq = ctx->send_window.next_seq;
    }

    progress->is_started = 1U;
    progress->group = selection->next_group;
    memcpy(progress->generations, generations, sizeof(generations));

    /* 通番が周回しても、送信ウィンドウの基底から順に送り直します。新規 DATA はこの後に書き込みます。 */
    for (; seq != ctx->send_window.next_seq; seq++)
    {
        potr_packet packet;
        size_t payload_size;
        size_t n_packets = 1U;
        int result = potr_internal_window_send_get(&ctx->send_window, seq, &packet);

        progress->next_seq = seq;

        if (result == POTR_OK)
        {
            payload_size = (size_t)cplat_ntoh16(packet.payload_size);
            result = limit_packets_to_budget(ctx, &payload_size, n_paths, &n_packets, needed);
        }

        if (result == POTR_OK)
        {
            /* 保持中の DATA の送り直しであるため、通信記録には再送の印を付ける。 */
            result = tcp_write_all_paths(ctx, &packet, 1U, selection->selected_paths, 1);
        }

        if (result != POTR_OK)
        {
            return (result == FLUSH_BUDGET_SHORT) ? FLUSH_RESEND_BUDGET_SHORT : result;
        }
    }

    progress->is_started = 0U;

    cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

    if (ctx->path_group_state.resend_group == selection->next_group)
    {
        ctx->path_group_state.resend_group = 0U;
    }

    cplat_local_lock_unlock(ctx->callback_mutex);

    return POTR_OK;
}

/* paths の各経路の、TCP の接続の世代を generations に格納する。generations は POTR_MAX_PATH 要素で、ほかの経路の要素は変えない。 */
static void read_tcp_generations(potr_context *ctx, uint8_t paths, uint64_t *generations)
{
    int i;

    for (i = 0; i < ctx->n_path; i++)
    {
        if ((paths & (uint8_t)(1U << i)) != 0U && ctx->tcp_lifecycle_mutex[i] != NULL)
        {
            cplat_local_lock_lock(ctx->tcp_lifecycle_mutex[i], cplat_timespan_infinity());
            generations[i] = ctx->tcp_conn_generation[i];
            cplat_local_lock_unlock(ctx->tcp_lifecycle_mutex[i]);
        }
    }
}

/*
 * 1:1 と片方向で、詰め済みのペイロード n_packets 個から外側パケットを構築して送信する。
 * 引数は、tcp_flush_packets() と同じである。成功時は POTR_OK、続けられない場合は、その理由の結果コードを返す。
 * UDP では、渡された再送を先に送ってから、ペイロードを送る。
 * 送信の速さを制限する場合は、残量の範囲で送れる数ずつに分けて送り、足りなければ待つ。残量は組み立てる前にも確かめているが、
 * その後に送る経路が増えて、足りなくなることがあるためである。
 * refused は n_packets 要素で、呼び出し元が 0 で初期化する。UDP で送った外側パケットの結果を、udp_flush_packets() が格納する。
 */
static int flush_packets(potr_context *ctx, uint64_t epoch, const uint8_t *payload_base, size_t payload_stride,
                         const size_t *payload_lens, size_t n_packets, int *refused)
{
    uint64_t generation = 0U;
    tcp_resend_progress progress = {{0U}, 0U, 0U, 0U, 0U, 0U};
    size_t first = 0U; /* 次に送るペイロードの番号 */
    int result = POTR_OK;

    if (potr_internal_send_limiter_is_enabled(&ctx->send_limiter) != 0)
    {
        generation = current_wake_generation(ctx);
    }

    /* 組み立てたペイロードは、再送では使わない領域にあるため、再送や待ちの後にそのまま送れる。 */
    while (result == POTR_OK && first < n_packets)
    {
        size_t count = n_packets - first;
        size_t needed = 0U;

        if (is_tcp_type(ctx->service.type))
        {
            result = tcp_flush_packets(ctx, epoch, payload_base + first * payload_stride, payload_stride,
                                       payload_lens + first, &count, &needed, &progress);
        }
        else
        {
            result = udp_flush_packets(ctx, epoch, payload_base + first * payload_stride, payload_stride,
                                       payload_lens + first, &count, &needed, refused + first);
        }

        if (result == POTR_OK)
        {
            first += count;
        }
        else if (result == FLUSH_RESEND_FIRST)
        {
            result = send_resends(ctx);
        }
        else if (result == FLUSH_BUDGET_SHORT)
        {
            result = wait_assembled_sendable(ctx, epoch, needed, &generation);
        }
        else if (result == FLUSH_RESEND_BUDGET_SHORT)
        {
            /* 再送は、相手のフロー制御と通信記録による抑制の対象外であるため、残量だけを待つ。 */
            size_t available = 0U;

            result = wait_send_budget(ctx, needed, &generation, &available);
            result = (result == SEND_BUDGET_WAITED) ? POTR_OK : result;
            progress.has_waited = 1U;
        }
    }

    return result;
}

/*
 * UDP で、詰め済みのペイロード n_packets 個から連番の外側パケットを構築し、選択した経路ごとに送る。
 * i 番目のペイロードは payload_base + i * payload_stride から始まる payload_lens[i] [byte] である。
 * 経路ごとの封緘と送信は udp_send_path() が行い、1 個の場合は 1 個の送信、複数の場合は一括の送信で送る。
 * 封緘に失敗した経路には何も送らず、その結果を返して以降の経路へは送らない。
 * 最初に送る経路の封緘に失敗した場合は、送信ウィンドウに登録せず、通番も進めない。
 * 最初の経路の送出を試みた後、n_packets 個すべてを送信ウィンドウに登録する。
 * 送出の失敗は、再送をする種別では再送で回復し、再送をしない種別では通番の欠落として相手に伝わるため、
 * 送れたかどうかによらず登録する。
 * refused[i] には、再送をしない種別で i 番目の外側パケットがすべての経路で拒まれた場合に 1、それ以外は 0 を格納する。
 * unicast_bidir と unicast_bidir_n1 で送出上限を相乗りさせる場合は、先頭の外側パケットにだけ載せ、
 * 先頭の外側パケットをどれかの経路で送れた場合に限り記録済みにする。
 * *n_packets は 1 以上とし、2 以上の場合は send_batch_cap 以下とする。
 * 送信の速さを制限する場合は、残量の範囲で送れる数だけを先頭から送り、送った数を *n_packets に格納する。
 * 1 個も送れない場合は、何も送らず、登録もせずに FLUSH_BUDGET_SHORT を返し、1 個目に必要な残量を *needed に格納する。
 * 渡された再送が残っている場合は、何も送らず、登録もせずに FLUSH_RESEND_FIRST を返す。
 * 登録すると、求められた DATA が、再送する前に送信ウィンドウから外れることがあるためである。
 * epoch は、ペイロードに載せたエントリの破棄の世代である。破棄の対象となった場合は、何も送らず、登録もせずに、
 * discard_reason() の理由を返す。
 * 成功時は POTR_OK を返す。経路を選択できない場合、パケットを構築または封緘できない場合と、
 * 単調時刻を取得できない場合はエラー コードを返す。
 */
static int udp_flush_packets(potr_context *ctx, uint64_t epoch, const uint8_t *payload_base, size_t payload_stride,
                             const size_t *payload_lens, size_t *n_packets, size_t *needed, int *refused)
{
    potr_packet packets[POTR_SEND_BATCH_MAX_PACKETS];
    potr_internal_packet_session_hdr shdr = {0};
    potr_internal_path_group_result selection;
    potr_internal_packet_session_hdr requester = {0};
    uint32_t resend_seq = 0U;
    size_t count = *n_packets;
    uint32_t seq;
    size_t k;
    int i;
    int result = POTR_OK;
    int has_sent_time = 0;
    cplat_monotonic_time sent_at = {0, 0};
    int window_pending = 1;
    int piggyback_pending = 0;

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    /* send_window へのアクセスを排他制御する (送信スレッド・ヘルス チェック スレッド・受信スレッドが競合)。 */
    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());

    result = discard_reason(ctx, epoch);
    if (result != POTR_OK)
    {
        cplat_local_lock_unlock(ctx->send_window_mutex);
        return result;
    }

    if (potr_internal_window_send_first_resend(&ctx->send_window, &resend_seq, &requester) != 0)
    {
        cplat_local_lock_unlock(ctx->send_window_mutex);
        return FLUSH_RESEND_FIRST;
    }

    result = potr_internal_path_group_select(ctx, NULL, &selection);
    if (result != POTR_OK || selection.disconnected)
    {
        cplat_local_lock_unlock(ctx->send_window_mutex);

        if (result != POTR_OK)
        {
            return result;
        }

        return POTR_ERR_DISCONNECTED;
    }

    result = limit_packets_to_budget(ctx, payload_lens, count_paths(selection.data_paths, ctx->n_path), &count, needed);
    if (result != POTR_OK)
    {
        cplat_local_lock_unlock(ctx->send_window_mutex);
        return result;
    }

    *n_packets = count;

    seq = ctx->send_window.next_seq;

    for (k = 0U; k < count; k++)
    {
        result =
            potr_internal_packet_build_packed(&packets[k], &shdr, seq + (uint32_t)k, payload_base + k * payload_stride,
                                              payload_lens[k], potr_internal_advertised_window_size(ctx));
        if (result != POTR_OK)
        {
            cplat_local_lock_unlock(ctx->send_window_mutex);
            return result;
        }
    }

    /*
     * unicast_bidir と unicast_bidir_n1 では、送出上限を使う場合に逆方向の DATA へ送出上限を相乗りさせる。
     * ロック順は send_window_mutex -> fc->mutex とする。相乗りしない通信種別ではロックを増やさない。
     * まとめて送る場合も、相乗りの値は 1 回だけ求めて先頭の外側パケットに載せる。
     */
    if (is_bidirectional_udp_type(ctx->service.type) && ctx->flow_control != NULL)
    {
        uint32_t send_limit = 0U;

        if (potr_internal_flow_control_piggyback_limit(ctx, POTR_PEER_NA, &send_limit) != 0)
        {
            packets[0].flags |= cplat_hton16(POTR_FLAG_SEND_LIMIT);
            packets[0].ack_num = cplat_hton32(send_limit);
            piggyback_pending = 1;
        }
    }

    begin_refused(ctx, refused, count);

    for (i = 0; i < ctx->n_path; i++)
    {
        int results[POTR_SEND_BATCH_MAX_PACKETS];
        int sent_any = 0;

        if ((selection.data_paths & (uint8_t)(1U << i)) == 0U)
        {
            continue;
        }

        result = udp_send_path(ctx, &ctx->tx_session, i, packets, count, &ctx->dest_addr[i], results);
        if (result != POTR_OK)
        {
            if (piggyback_pending != 0)
            {
                potr_internal_flow_control_piggyback_complete(ctx, POTR_PEER_NA, cplat_ntoh32(packets[0].ack_num), 0);
            }

            cplat_local_lock_unlock(ctx->send_window_mutex);
            return result;
        }

        if (window_pending)
        {
            /*
             * 封緘に成功した平文を保持する。封緘と送出の間にはウィンドウ操作を挟まない。
             * 満杯でも最古のエントリを追い出して格納し、NULL の場合だけ失敗する契約のため、戻り値は明示的に破棄する。
             */
            for (k = 0U; k < count; k++)
            {
                (void)potr_internal_window_send_push(&ctx->send_window, &packets[k]);
            }

            ctx->send_has_data = 1;
            ctx->has_sent_data = 1;
            window_pending = 0;
        }

        clear_refused_if_sent(refused, results, count);

        for (k = 0U; k < count; k++)
        {
            if (results[k] == POTR_OK)
            {
                sent_any = 1;
            }
        }

        if (results[0] == POTR_OK && piggyback_pending != 0)
        {
            potr_internal_flow_control_piggyback_complete(ctx, POTR_PEER_NA, cplat_ntoh32(packets[0].ack_num), 1);
            piggyback_pending = 0;
        }

        if (sent_any && should_track_valid_data_send_time(ctx))
        {
            if (cplat_monotonic_time_now(&sent_at) == CPLAT_OK)
            {
                has_sent_time = 1;

                /*
                 * PING の期限は後ろへ動くだけなので、ヘルス スレッドは起こさない。
                 * ヘルス スレッドは待機中の期限が来た時点で、新しい期限を計算し直す。
                 */
                potr_internal_health_send_data_record(ctx, i, sent_at);
            }
            else
            {
                cplat_local_lock_unlock(ctx->send_window_mutex);
                cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
                potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
                return POTR_ERR_IO;
            }
        }
    }

    if (piggyback_pending != 0)
    {
        potr_internal_flow_control_piggyback_complete(ctx, POTR_PEER_NA, cplat_ntoh32(packets[0].ack_num), 0);
    }

    cplat_local_lock_unlock(ctx->send_window_mutex);

    if (!window_pending && type_tracks_single_udp_send_time(ctx->service.type))
    {
        /*
         * 経路で取得した最新時刻を再利用する。成功経路がない場合も時刻を取得する。
         * ウィンドウに保持した DATA の送出試行を記録する既存の動作を保つためである。取得失敗時は前回値を保つ。
         */
        if (has_sent_time || cplat_monotonic_time_now(&sent_at) == CPLAT_OK)
        {
            potr_internal_optional_monotonic_time_set(&ctx->flow_last_data_send_at, sent_at);
        }

        note_data_sent(ctx, NULL, seq + (uint32_t)count);
    }

    return result;
}

/*
 * 1:1 と片方向で、破棄の世代が epoch のエントリを送らない理由を返す。送る場合は POTR_OK を返す。
 * サービス全体の閉塞では POTR_ERR_BLOCKED、登録した後に TCP の接続が切れた場合は POTR_ERR_DISCONNECTED、
 * サービスを閉じる期限などで送信キューを中断した場合は、その理由である。
 * 閉塞した後にすぐ解除した場合と、つなぎ直した場合も、その前に登録したエントリを送らないよう、世代を確かめる。
 */
static int discard_reason(potr_context *ctx, uint64_t epoch)
{
    if (potr_internal_block_is_service_blocked(ctx))
    {
        return POTR_ERR_BLOCKED;
    }

    if (potr_internal_send_queue_is_current(&ctx->send_queue, epoch) != 0)
    {
        return potr_internal_send_queue_get_failure(&ctx->send_queue);
    }

    return potr_internal_send_queue_discard_reason(&ctx->send_queue, epoch);
}

/*
 * 経路ごとに送る前に、外側パケットの結果を初期化する。再送をしない種別では、どれかの経路で送れるまで、拒まれたものとする。
 * 再送をする種別では、控えたデータを再送で届けるため、拒まれたかを数えない。
 */
static void begin_refused(const potr_context *ctx, int *refused, size_t n_packets)
{
    const int is_raw = is_raw_type(ctx->service.type);
    size_t k;

    for (k = 0U; k < n_packets; k++)
    {
        refused[k] = is_raw;
    }
}

/* 1 つの経路で送れた外側パケットを、拒まれていないものとする。results は、その経路の送信の結果である。 */
static void clear_refused_if_sent(int *refused, const int *results, size_t n_packets)
{
    size_t k;

    for (k = 0U; k < n_packets; k++)
    {
        if (results[k] == POTR_OK)
        {
            refused[k] = 0;
        }
    }
}

/*
 * UDP の 1 つの経路へ、packets の n_packets 個を封緘して送る。results[i] に各パケットの送信の結果を格納する。
 * 1 個の場合は crypto_buf へ封緘して potr_internal_udp_sendto() で送る。
 * 複数の場合は send_batch_wire_buf の区画 (crypto_buf_size ごと) へ封緘し、
 * potr_internal_udp_sendto_multi() で 1 回の一括の送信で送る。
 * n_packets 個すべてを封緘できた場合に限り送る。封緘に失敗した場合は何も送らず、封緘の結果を返す。
 * 封緘できた場合は POTR_OK を返す (送信の成否は results)。
 */
static int udp_send_path(potr_context *ctx, potr_internal_tx_session *session, int path_idx, const potr_packet *packets,
                         size_t n_packets, const cplat_ipv4_endpoint *endpoint, int *results)
{
    return udp_send_path_dest(ctx, session, NULL, path_idx, packets, n_packets, endpoint, results);
}

static int udp_send_path_dest(potr_context *ctx, potr_internal_tx_session *session,
                              const potr_internal_peer_context *group_peer, int path_idx, const potr_packet *packets,
                              size_t n_packets, const cplat_ipv4_endpoint *endpoint, int *results)
{
    cplat_socket_datagram datagrams[POTR_SEND_BATCH_MAX_PACKETS] = {0};
    size_t k;

    if (n_packets == 1U)
    {
        size_t wire_size = ctx->crypto_buf_size;
        int result = seal_udp_packet(ctx, session, group_peer, &packets[0], ctx->crypto_buf, &wire_size);

        if (result != POTR_OK)
        {
            return result;
        }

        results[0] = potr_internal_udp_sendto(ctx, path_idx, ctx->crypto_buf, wire_size, endpoint, NULL);
        potr_internal_trace_point_send(ctx, path_idx, &packets[0], ctx->crypto_buf, wire_size, endpoint, results[0], 0);

        return POTR_OK;
    }

    for (k = 0U; k < n_packets; k++)
    {
        uint8_t *wire = ctx->send_batch_wire_buf + k * ctx->crypto_buf_size;
        size_t wire_size = ctx->crypto_buf_size;
        int result = seal_udp_packet(ctx, session, group_peer, &packets[k], wire, &wire_size);

        if (result != POTR_OK)
        {
            return result;
        }

        datagrams[k].buf = wire;
        datagrams[k].size = wire_size;
        datagrams[k].endpoint = endpoint;
    }

    if (potr_internal_udp_sendto_multi(ctx, path_idx, datagrams, n_packets, results) != POTR_OK)
    {
        /* 引数は送信スレッドが組み立てるため不正にならないが、不正の場合は何も送っていないため送信の失敗とする。 */
        for (k = 0U; k < n_packets; k++)
        {
            results[k] = POTR_ERR_IO;
        }
    }

    /* 一括の送信は、データグラムごとに 1 件として記録する。送れなかったデータグラムは失敗として記録する。 */
    if (ctx->trace_recorder != NULL)
    {
        for (k = 0U; k < n_packets; k++)
        {
            potr_internal_trace_point_send(ctx, path_idx, &packets[k], (const uint8_t *)datagrams[k].buf,
                                           datagrams[k].size, endpoint, results[k], 0);
        }
    }

    return POTR_OK;
}

/* 宛先が GROUP の相手なら相手ごとの鍵で、それ以外は session の鍵で封緘する。結果は封緘の関数の結果である。 */
static int seal_udp_packet(potr_context *ctx, potr_internal_tx_session *session,
                           const potr_internal_peer_context *group_peer, const potr_packet *packet, uint8_t *wire,
                           size_t *wire_size)
{
    if (group_peer != NULL)
    {
        return potr_internal_packet_seal_for_group_peer(ctx, group_peer, packet, wire, wire_size);
    }

    return potr_internal_packet_seal_for_context(ctx, session, packet, wire, wire_size);
}

/*
 * N:1 モード専用: ピアの send_window を使って、詰め済みのペイロード n_packets 個から連番の外側パケットを構築し、
 * ピアの経路ごとに送る。i 番目のペイロードは payload_base + i * payload_stride から始まる payload_lens[i] [byte] である。
 * data_paths は、select_peer_paths() で選んだ、送る経路である。
 * 経路ごとの封緘と送信、封緘の失敗、送信ウィンドウへの登録、相乗りの規則は udp_flush_packets() と同じである。
 * 呼び出し元は peers_mutex を保持し、peer が解放されないことを保証する。
 * n_packets は 1 以上とし、2 以上の場合は send_batch_cap 以下とする。
 * 成功時は POTR_OK を返す。送れる経路がない場合と、パケットを構築または封緘できない場合はエラー コードを返す。
 * UDP の送出の失敗は、udp_flush_packets() と同じく、戻り値では成功とし、GROUP では refused に格納する。
 */
static int udp_flush_packets_peer(potr_context *ctx, potr_internal_peer_context *peer, uint8_t data_paths,
                                  const uint8_t *payload_base, size_t payload_stride, const size_t *payload_lens,
                                  size_t n_packets, int *refused)
{
    potr_packet packets[POTR_SEND_BATCH_MAX_PACKETS];
    potr_internal_packet_session_hdr shdr = {0};
    uint32_t seq;
    size_t k;
    int result;
    int window_pending = 1;
    int piggyback_pending = 0;
    potr_internal_tx_session *tx_session = &peer->tx_session;
    const potr_internal_peer_context *group_peer = NULL;

    shdr.service_id = ctx->service.service_id;
    shdr.member_id = ctx->self_member_id;
    shdr.session_id = peer->session_id;
    session_ts_to_hdr(&peer->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    cplat_local_lock_lock(peer->send_window_mutex, cplat_timespan_infinity());

    if (is_group_type(ctx->service.type))
    {
        /* GROUP は、送出番号を自局のセッションで 1 つにし、鍵は相手ごとに替える。 */
        tx_session = &ctx->tx_session;
        group_peer = peer;
    }

    seq = peer->send_window.next_seq;

    for (k = 0U; k < n_packets; k++)
    {
        result =
            potr_internal_packet_build_packed(&packets[k], &shdr, seq + (uint32_t)k, payload_base + k * payload_stride,
                                              payload_lens[k], potr_internal_advertised_window_size(ctx));
        if (result != POTR_OK)
        {
            cplat_local_lock_unlock(peer->send_window_mutex);
            return result;
        }
    }

    /*
     * N:1 サーバーでは、送出上限を使う場合に逆方向の DATA へ送出上限を相乗りさせる。
     * ロック順は peers_mutex -> peer->send_window_mutex -> fc->mutex とする。
     * まとめて送る場合も、相乗りの値は 1 回だけ求めて先頭の外側パケットに載せる。
     */
    if (type_uses_multiple_peers(ctx->service.type) && ctx->flow_control != NULL)
    {
        uint32_t send_limit = 0U;

        if (potr_internal_flow_control_piggyback_limit(ctx, peer->peer_id, &send_limit) != 0)
        {
            packets[0].flags |= cplat_hton16(POTR_FLAG_SEND_LIMIT);
            packets[0].ack_num = cplat_hton32(send_limit);
            piggyback_pending = 1;
        }
    }

    begin_refused(ctx, refused, n_packets);

    /* N:1 はソケットのインデックスに対応する選択グループの経路へ送信する。 */
    {
        int i;

        for (i = 0; i < (int)POTR_MAX_PATH; i++)
        {
            int results[POTR_SEND_BATCH_MAX_PACKETS];

            if ((data_paths & (uint8_t)(1U << i)) == 0U)
            {
                continue;
            }

            result =
                udp_send_path_dest(ctx, tx_session, group_peer, i, packets, n_packets, &peer->dest_addr[i], results);
            if (result != POTR_OK)
            {
                if (piggyback_pending != 0)
                {
                    potr_internal_flow_control_piggyback_complete(ctx, peer->peer_id, cplat_ntoh32(packets[0].ack_num),
                                                                  0);
                }

                if (window_pending)
                {
                    cplat_local_lock_unlock(peer->send_window_mutex);
                }

                return result;
            }

            clear_refused_if_sent(refused, results, n_packets);

            if (results[0] == POTR_OK && piggyback_pending != 0)
            {
                potr_internal_flow_control_piggyback_complete(ctx, peer->peer_id, cplat_ntoh32(packets[0].ack_num), 1);
                piggyback_pending = 0;
            }

            if (window_pending)
            {
                cplat_monotonic_time sent_at;

                /* 満杯でも最古のエントリを追い出して格納し、NULL の場合だけ失敗する契約のため、戻り値は明示的に破棄する。 */
                for (k = 0U; k < n_packets; k++)
                {
                    (void)potr_internal_window_send_push(&peer->send_window, &packets[k]);
                }

                peer->send_has_data = 1;

                if (cplat_monotonic_time_now(&sent_at) == CPLAT_OK)
                {
                    potr_internal_optional_monotonic_time_set(&peer->flow_last_data_send_at, sent_at);
                }

                potr_internal_flow_control_peer_sync(ctx, peer);
                cplat_local_lock_unlock(peer->send_window_mutex);
                window_pending = 0;
                note_data_sent(ctx, peer, seq + (uint32_t)n_packets);
            }
        }
    }

    if (piggyback_pending != 0)
    {
        potr_internal_flow_control_piggyback_complete(ctx, peer->peer_id, cplat_ntoh32(packets[0].ack_num), 0);
    }

    if (window_pending)
    {
        cplat_local_lock_unlock(peer->send_window_mutex);
        return POTR_ERR_DISCONNECTED;
    }

    return POTR_OK;
}

/*
 * N:1 モード専用: 分割したメッセージの途中の断片を送れなかったピアへ、同じメッセージの残りの断片を送ってよいかを返す。
 * 途中の断片は通番を消費せずに失われることがあり、残りを送ると、受信側が欠けたメッセージを完全なものとして受け取る。
 * 送ってよい場合は POTR_OK、送らない場合は途中の断片を送れなかった理由の結果コードを返す。
 * flags は、これから送る断片のペイロード エレメント フラグである。メッセージの終わりか、次のメッセージの先頭で状態を戻す。
 * 呼び出し元は peers_mutex を保持する。
 */
static int take_lost_message_result(potr_internal_peer_context *peer, uint16_t flags)
{
    int result = peer->send_lost_result;

    if (result == POTR_OK)
    {
        return POTR_OK;
    }

    if ((flags & POTR_FLAG_CONTINUATION) == 0U)
    {
        peer->send_lost_result = POTR_OK;
        return POTR_OK;
    }

    if ((flags & POTR_FLAG_MORE_FRAG) == 0U)
    {
        peer->send_lost_result = POTR_OK;
    }

    return result;
}

/*
 * N:1 モード専用: 取り出した断片を保留できずに失ったことを記録し、同じメッセージの残りの断片を送らないようにする。
 * 同じピア宛ての保留エントリがある場合は、そのすべてを送った後から効くよう、最後の保留エントリに記録する。
 * result には、断片を失った理由の結果コードを指定する。
 */
static void note_lost_fragment(potr_context *ctx, const potr_internal_payload_elem *entry, int result)
{
    potr_internal_deferred_entry *node;
    potr_internal_deferred_entry *last = NULL;
    potr_internal_peer_context *peer;

    if ((entry->flags & POTR_FLAG_MORE_FRAG) == 0U)
    {
        return;
    }

    for (node = ctx->flow_deferred_head; node != NULL; node = node->next)
    {
        if (node->peer_id == entry->peer_id)
        {
            last = node;
        }
    }

    if (last != NULL)
    {
        last->rest_lost_result = result;
        return;
    }

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    peer = potr_internal_peer_find_by_id(ctx, entry->peer_id);
    if (peer != NULL)
    {
        peer->send_lost_result = result;
    }

    cplat_local_lock_unlock(ctx->peers_mutex);
}

/*
 * TCP で、次に完了させる n_entries 個のエントリについて、サービスを閉じる処理が戻り値を決めるための記録を付ける。
 * 書き終えたメッセージは、書いた時点の接続が続いていれば、届いたことを確かめる対象とする。すでに切れていれば、
 * 確かめる手段がないため、届いたことを確かめられないデータとする。
 * 送れずに捨てるデータは、待ち合わせを指定しない送信の場合だけ記録する。待ち合わせを指定した送信は、戻り値で失敗を知らせる。
 * 呼び出し元は send_window_mutex を保持する。
 */
static void note_tcp_result_locked(potr_context *ctx, int n_entries, int result)
{
    int has_accepted_end = 0;
    int has_unnotified = 0;

    potr_internal_send_queue_inspect_inflight(&ctx->send_queue, (size_t)n_entries, &has_accepted_end, &has_unnotified);

    if (result != POTR_OK)
    {
        if (has_unnotified != 0)
        {
            potr_internal_mark_undelivered(ctx);
        }
    }
    else if (has_accepted_end != 0)
    {
        if (ctx->tcp_written_connection_number == ctx->tcp_connection_number)
        {
            ctx->tcp_has_unconfirmed = 1;
        }
        else
        {
            potr_internal_mark_undelivered(ctx);
        }
    }
}

/*
 * TCP で送れずに捨てるデータについて、送信の呼び出し元へ知らせる理由を返す。
 * サービスを閉じる期限で打ち切った場合は、書き込みの失敗と、それに続く接続の終わりが先に見えても、POTR_ERR_CANCELED とする。
 * 期限は、書き込んでいる送信スレッドと、閉じる処理のどちらが先に検出するか決まらない。送信スレッドが先の場合は
 * close_timed_out、閉じる処理が先の場合は送信キューの中断の理由に残る。
 * そのほかの場合は result をそのまま返す。
 */
static int tcp_discard_result(potr_context *ctx, int result)
{
    if (result != POTR_ERR_DISCONNECTED && result != POTR_ERR_TIMEOUT)
    {
        return result;
    }

    if (cplat_atomic_load_i32(&ctx->close_timed_out, CPLAT_MEMORY_ORDER_ACQUIRE) != 0 ||
        potr_internal_send_queue_get_failure(&ctx->send_queue) == POTR_ERR_CANCELED)
    {
        return POTR_ERR_CANCELED;
    }

    return result;
}

/*
 * 取り出した n_entries 個のエントリを、同じ結果で完了させる。result が POTR_OK 以外なら、送信の失敗として記録する。
 * TCP では、接続の終わりと閉塞による破棄が、記録と完了の間に割り込まないよう、send_window_mutex の下で完了させる。
 * 送信キューが空になるのを待つ閉じる処理は、必ず記録の後に進む。
 * 再送を行う UDP では、待ち合わせを指定しない送信のデータを捨てる場合に、完了させる前に未達を記録する。
 * peer_id は、エントリの宛先である。
 */
static void complete_entries(potr_context *ctx, potr_peer_id peer_id, int n_entries, int result)
{
    const int is_tcp = is_tcp_type(ctx->service.type);
    int i;

    if (is_tcp)
    {
        result = tcp_discard_result(ctx, result);
    }

    if (is_tcp && n_entries > 0)
    {
        cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
        note_tcp_result_locked(ctx, n_entries, result);
    }

    if (is_reliable_udp_type(ctx->service.type) && n_entries > 0)
    {
        int has_accepted_end = 0;
        int has_unnotified = 0;

        if (result == POTR_OK)
        {
            ctx->is_drop_reported = 0;
        }
        else
        {
            potr_internal_send_queue_inspect_inflight(&ctx->send_queue, (size_t)n_entries, &has_accepted_end,
                                                      &has_unnotified);
        }

        if (has_unnotified != 0)
        {
            report_dropped(ctx, peer_id);
        }
    }

    for (i = 0; i < n_entries; i++)
    {
        if (result == POTR_OK)
        {
            potr_internal_send_queue_complete(&ctx->send_queue);
        }
        else
        {
            potr_internal_send_queue_complete_failed(&ctx->send_queue, result);
        }
    }

    if (is_tcp && n_entries > 0)
    {
        cplat_local_lock_unlock(ctx->send_window_mutex);
    }
}

/*
 * 送信が成功を返したデータを、送れずに捨てたことを、未達として記録する。
 * 閉塞などでは、多数のエントリを続けて捨てるため、次に送り終えるまで、警告を 1 回だけ出力する。
 * 呼び出し元は、ロックを保持しない。
 */
static void report_dropped(potr_context *ctx, potr_peer_id peer_id)
{
    uint32_t confirmed_seq = 0U;
    uint32_t next_seq = 0U;

    if (ctx->is_drop_reported != 0)
    {
        potr_internal_mark_undelivered(ctx);
        return;
    }

    ctx->is_drop_reported = 1;

    if (ctx->is_multi_peer)
    {
        const potr_internal_peer_context *peer;

        /* 切断済みのピアでは、番号が分からないため 0 を出力する。 */
        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
        peer = potr_internal_peer_find_by_id(ctx, peer_id);

        if (peer != NULL)
        {
            confirmed_seq = peer->delivery.confirmed_seq;
            cplat_local_lock_lock(peer->send_window_mutex, cplat_timespan_infinity());
            next_seq = peer->send_window.next_seq;
            cplat_local_lock_unlock(peer->send_window_mutex);
        }

        cplat_local_lock_unlock(ctx->peers_mutex);
    }
    else
    {
        cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());
        next_seq = ctx->send_window.next_seq;
        cplat_local_lock_unlock(ctx->send_window_mutex);

        cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
        confirmed_seq = ctx->delivery.confirmed_seq;
        cplat_local_lock_unlock(ctx->callback_mutex);

        if (type_uses_shared_destination(ctx->service.type))
        {
            /* 受信者ごとに番号が違うため、1 つの値で表せない。確かめた番号の代わりに、次に使う番号を出力する。 */
            confirmed_seq = next_seq;
        }
    }

    potr_internal_report_undelivered(ctx, peer_id, POTR_UNDELIVERED_REASON_DROPPED, confirmed_seq, next_seq);
}

/*
 * 1 回のまとめ送りで送り終えたエントリの結果を、取り出した順に記録する。
 * n_entries は扱ったエントリの数で、cursor->pending が 1 の場合は、最後の 1 件をまだ送り終えていないため記録しない。
 * result が POTR_OK 以外なら、すべてを同じ結果の失敗とする。
 * result が POTR_OK でも、map で拒まれたとした外側パケットにデータを載せたエントリは、POTR_ERR_IO の失敗とする。
 * 送り終えていない 1 件が拒まれた場合は、cursor->refused に残し、送り終えたときに失敗とする。
 * TCP は拒まれた外側パケットを扱わないため、送り終えたエントリをまとめて記録する。
 */
static void complete_batch(potr_context *ctx, potr_internal_send_cursor *cursor, const packet_entry_map *map,
                           size_t n_packets, int n_entries, int result)
{
    size_t packet = 0U; /* 次に調べる外側パケット */
    int entry;

    if (result != POTR_OK || is_tcp_type(ctx->service.type))
    {
        complete_entries(ctx, cursor->entry.peer_id, n_entries - cursor->pending, result);
        return;
    }

    for (entry = 0; entry < n_entries; entry++)
    {
        int refused = (entry == 0) ? cursor->refused : 0;

        while (packet < n_packets && map->first_entries[packet] <= entry)
        {
            if (map->refused[packet] != 0)
            {
                refused = 1;
            }

            if (map->last_entries[packet] > entry)
            {
                /* 次のエントリも載せたパケットのため、次のエントリでも調べる。 */
                break;
            }

            packet++;
        }

        if (entry == n_entries - 1 && cursor->pending != 0)
        {
            cursor->refused = refused;
            return;
        }

        complete_entries(ctx, cursor->entry.peer_id, 1, (refused != 0) ? POTR_ERR_IO : POTR_OK);
    }

    cursor->refused = 0;
}

/*
 * N:1 と GROUP: 取り出した 1 件を起点に、同じピア宛てに続くエントリをまとめて送る。
 * 1 件の途中でまとめ送りの上限に達した場合も、抑制、送出上限までに送出できる数、残量を確かめ直してから、続きを送る。
 * 抑制中の場合は、残りのデータだけを保留する。続けられない場合は、残りのデータを失敗として記録する。
 */
static void send_packed_peer_mode(potr_context *ctx, const potr_internal_payload_elem *first)
{
    potr_internal_send_cursor cursor = {0};

    cursor.entry = *first;
    cursor.pending = 1;

    while (cursor.pending != 0)
    {
        /*
         * 送り始めた時点でこのピア宛ての保留エントリはなく、保留するのはこのスレッドだけである。
         * そのため、残りを保留するとこのピア宛ての先頭になり、送出の順序は変わらない。
         */
        const potr_internal_payload_elem rest = rest_of_entry(&cursor.entry, cursor.offset);
        uint32_t allowance = UINT32_MAX;
        size_t budget = SEND_BUDGET_UNLIMITED;
        int result = wait_peer_sendable(ctx, &rest, &allowance, &budget);

        if (result == PEER_ENTRY_DEFERRED)
        {
            return;
        }

        if (result != POTR_OK)
        {
            note_lost_fragment(ctx, &rest, result);
            complete_entries(ctx, rest.peer_id, 1, result);
            return;
        }

        send_peer_batch(ctx, &cursor, allowance, budget);
    }
}

/*
 * N:1 と GROUP: cursor の位置から始めて、同じピア宛てに続くエントリを外側パケットに組み立て、1 回のまとめ送りで送る。
 * 別のピア宛てのエントリが来た時点、キューが空になった時点、上限に達した時点で、集めた分を送る。
 * まとめる数は、そのピアの送出上限までに送出できる数 (allowance) を超えない。
 * budget は、送信の速さの制限で、1 つの経路へ送ってよい長さの合計である。
 * 残量は組み立てる前に確かめているが、その後に送る経路が増えて足りなくなった場合は、残量を待って、残りを送る。
 * 送り終えたエントリは結果を記録する。1 件の途中で上限に達した場合は、cursor->pending を 1 のまま返す。
 */
static void send_peer_batch(potr_context *ctx, potr_internal_send_cursor *cursor, uint32_t allowance, size_t budget)
{
    const potr_internal_payload_elem target = cursor->entry;
    size_t payload_lens[POTR_SEND_BATCH_MAX_PACKETS];
    packet_entry_map map = {{0}, {0}, {0}};
    const uint8_t *payload_base = NULL;
    size_t packed_limit = 0U;
    size_t stride = 0U;
    size_t n_packets;
    size_t first = 0U; /* 次に送るペイロードの番号 */
    uint64_t generation = 0U;
    int n_entries = 1;
    int is_group = is_group_type(ctx->service.type);
    int result = POTR_ERR_DISCONNECTED;

    /*
     * 宛先の存在だけを先に判定する。ここで得たピアのポインターは、ロック解放後に使わない。
     * 受信スレッド、ヘルス チェック スレッド、potr_peer_disconnect がピアを解放すると、
     * 同じスロットのウィンドウと mutex は破棄または別ピアへ再利用されるためである。
     */
    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    {
        potr_internal_peer_context *found = potr_internal_peer_find_by_id(ctx, target.peer_id);

        if (is_group)
        {
            result = check_group_entry(ctx, found, &target);
        }
        else if (found != NULL)
        {
            result = POTR_OK;
        }

        if (result == POTR_OK)
        {
            packed_limit = potr_internal_plaintext_limit(ctx, potr_internal_send_payload_limit(ctx, found));

            /* 1 件の途中では、同じ 1 件の前の部分を送れているため、確かめない。 */
            if (cursor->offset == 0U)
            {
                result = take_lost_message_result(found, target.flags);
            }
        }
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    if (result != POTR_OK)
    {
        /* 切断済みピア宛てのエントリと、途中の断片を送れなかったメッセージの残りの断片: 破棄 */
        cursor->pending = 0;
        complete_entries(ctx, target.peer_id, 1, result);
        return;
    }

    n_packets = assemble_batch(ctx, &target, packed_limit, allowance, budget, cursor, &n_entries, &payload_base,
                               &stride, payload_lens, &map);

    if (potr_internal_send_limiter_is_enabled(&ctx->send_limiter) != 0)
    {
        generation = current_wake_generation(ctx);
    }

    while (result == POTR_OK && first < n_packets)
    {
        size_t count = n_packets - first;
        size_t needed = 0U;

        result = flush_peer_batch(ctx, cursor, &target, payload_base + first * stride, stride, payload_lens + first,
                                  &count, &needed, map.refused + first);
        if (result == POTR_OK)
        {
            first += count;
        }
        else if (result == FLUSH_BUDGET_SHORT)
        {
            size_t available = 0U;

            result = wait_send_budget(ctx, needed, &generation, &available);
            if (result == SEND_BUDGET_WAITED)
            {
                (void)send_requested_resends(ctx);
                result = POTR_OK;
            }
        }
    }

    if (result != POTR_OK)
    {
        /* 途中まで送った 1 件も、残りを送らずに失敗とする。 */
        cursor->pending = 0;
    }

    /* 途中の 1 件は、残りを送り終えてから 1 回だけ記録する。 */
    complete_batch(ctx, cursor, &map, n_packets, n_entries, result);
}

/*
 * N:1 と GROUP: 組み立て終えたペイロードを、target の宛先のピアへ送る。ペイロードの並びは udp_flush_packets_peer() と同じである。
 * 送る数と戻り値、*n_packets と *needed は select_peer_batch() と、それ以外の戻り値は udp_flush_packets_peer() と同じである。
 * refused は、udp_flush_packets_peer() と同じである。
 * cursor は、送れなかったメッセージの残りの断片を送らないようにするために参照する。
 */
static int flush_peer_batch(potr_context *ctx, const potr_internal_send_cursor *cursor,
                            const potr_internal_payload_elem *target, const uint8_t *payload_base, size_t stride,
                            const size_t *payload_lens, size_t *n_packets, size_t *needed, int *refused)
{
    const int is_group = is_group_type(ctx->service.type);
    potr_internal_peer_context *peer;
    int result;

    /*
     * ピアを ID で再検索し、sendto の完了まで peers_mutex を保持する。
     * ヘルス チェック スレッドの N:1 PING 送信と同じく、ロック順は
     * peers_mutex -> peer->send_window_mutex とする。
     */
    result = POTR_ERR_DISCONNECTED;
    peer = lock_peer_for_data(ctx, target->peer_id);
    if (peer != NULL)
    {
        int can_send = 1;

        if (is_group)
        {
            result = check_group_entry(ctx, peer, target);

            if (result != POTR_OK)
            {
                can_send = 0;
            }
            else if (ctx->service.auth == POTR_AUTH_CERT)
            {
                result = POTR_ERR_DISCONNECTED;
                cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
                can_send = peer->certificate.established;
                cplat_local_lock_unlock(ctx->certificate_mutex);
            }
        }

        if (can_send != 0)
        {
            uint8_t data_paths = 0U;

            result = select_peer_batch(ctx, peer, payload_lens, n_packets, &data_paths, needed);
            if (result == POTR_OK)
            {
                result = udp_flush_packets_peer(ctx, peer, data_paths, payload_base, stride, payload_lens, *n_packets,
                                                refused);
            }
        }

        if (result != POTR_OK && result != FLUSH_BUDGET_SHORT && (cursor->entry.flags & POTR_FLAG_MORE_FRAG) != 0U)
        {
            peer->send_lost_result = result;
        }

        if (can_send != 0)
        {
            if (!is_group && cplat_atomic_load_i32(&peer->tx_session.exhausted, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
            {
                thread_recv_disconnect_peer_all_paths(ctx, peer);
                potr_internal_peer_free(ctx, peer);
            }
        }
    }
    else
    {
        if (is_group)
        {
            result = check_group_entry(ctx, NULL, target);
        }

        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "sender[service_id=%" PRId64 "]: peer=%" PRIu64 " disconnected before flush, %zu packet(s) dropped",
                   ctx->service.service_id, target->peer_id, *n_packets);
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    return result;
}

/*
 * GROUP: entry を宛先のピアへ送ってよいかを返す。peer は宛先のピアで、解放済みの場合は NULL とする。
 * 送ってよい場合は POTR_OK、閉塞で破棄した場合は POTR_ERR_BLOCKED、切断で破棄した場合は POTR_ERR_DISCONNECTED を返す。
 * 呼び出し元は peers_mutex を保持する。
 */
static int check_group_entry(potr_context *ctx, const potr_internal_peer_context *peer,
                             const potr_internal_payload_elem *entry)
{
    if (peer != NULL && peer->send_drop_epoch == entry->peer_drop_epoch)
    {
        return potr_internal_block_is_peer_blocked(ctx, peer) ? POTR_ERR_BLOCKED : POTR_OK;
    }

    if ((peer != NULL && entry->peer_drop_epoch < peer->blocked_drop_epoch) ||
        (peer == NULL && potr_internal_group_find_blocked_release(ctx, entry->peer_id) != NULL))
    {
        return POTR_ERR_BLOCKED;
    }

    return POTR_ERR_DISCONNECTED;
}

/*
 * N:1 と GROUP: ピアへ新規の DATA を送る経路を選び、送信の速さの制限で、先頭から何個のペイロードを送れるかを求める。
 * *n_packets には、組み立てたペイロードの数を渡し、送れる数を受け取る。送信の速さを制限しない場合は変えない。
 * 成功時は POTR_OK を返す。1 個も送れない場合は FLUSH_BUDGET_SHORT を返し、1 個目に必要な残量を *needed に格納する。
 * 送れる経路がない場合と、残量を確かめられない場合は、その理由の結果コードを返す。
 * 呼び出し元は peers_mutex を保持し、同じロックの下で udp_flush_packets_peer() を呼び出す。
 */
static int select_peer_batch(potr_context *ctx, potr_internal_peer_context *peer, const size_t *payload_lens,
                             size_t *n_packets, uint8_t *data_paths, size_t *needed)
{
    int result = select_peer_paths(ctx, peer, data_paths);

    if (result == POTR_OK)
    {
        result =
            limit_packets_to_budget(ctx, payload_lens, count_paths(*data_paths, (int)POTR_MAX_PATH), n_packets, needed);
    }

    return result;
}

/*
 * cursor の位置から始めて、キューにある後続のエントリも外側パケットに組み立て、組み立てた数を返す。
 * send_batch_cap が POTR_SEND_BATCH_MIN_PACKETS 以上の場合は最大 send_batch_cap 個、それ以外は 1 個を組み立てる。
 * i 番目の外側パケットの平文は *payload_base_out + i * *stride_out から始まる payload_lens[i] [byte] である。
 * 待ち時間は足さず、キューが空になった時点で終える。分割されたメッセージの途中で次の断片がまだない
 * 場合も待たない。同じメッセージの断片は送信 API が push_mutex を保持したまま続けて登録するため、ほとんどの
 * 場合は取り出す時点でキューにそろっており、待ちを加えても処理件数は変わらないためである。
 * 残りの断片は、次の周回で同じ規則により送る。
 * 外側パケットの数は、相手から受けた送出上限までに送出できる数 (allowance) を超えない。
 * 送出上限はまとめ送りのたびに 1 回だけ判定するため、まとめ送りで送出上限を超えて送り続けないようにするためである。
 * budget は、送信の速さの制限で、1 つの経路へ送ってよい長さの合計であり、これを超えない範囲で組み立てる。
 * 呼び出し元は、1 個目の外側パケットの長さ以上であることを確かめる。制限しない場合は SEND_BUDGET_UNLIMITED とする。
 * 1 件の途中または先頭で上限に達した場合は、cursor に次の位置を残し、cursor->pending を 1 とする。
 * *n_entries には、新しく取り出したエントリ数を加算する。呼び出し元は、cursor のエントリを数えて 1 を渡す。
 * map には、外側パケットごとに、載せたエントリの範囲を格納する。
 * peer_first は、N:1 と GROUP の場合に、宛先のピアを定めるエントリを指定する。1:1 では NULL とする。
 */
static size_t assemble_batch(potr_context *ctx, const potr_internal_payload_elem *peer_first, size_t packed_limit,
                             uint32_t allowance, size_t budget, potr_internal_send_cursor *cursor, int *n_entries,
                             const uint8_t **payload_base_out, size_t *stride_out, size_t *payload_lens,
                             packet_entry_map *map)
{
    uint8_t *payload_base = ctx->send_wire_buf + POTR_PACKET_HEADER_SIZE;
    size_t stride = 0U;
    size_t batch_cap = 1U;
    size_t n_packets = 0U;
    size_t used = 0U; /* 組み立てた外側パケットの、送る長さの合計 */

    if (ctx->send_batch_cap >= POTR_SEND_BATCH_MIN_PACKETS)
    {
        payload_base = ctx->send_batch_plain_buf;
        stride = (size_t)ctx->global.max_payload;
        batch_cap = ctx->send_batch_cap;

        if ((size_t)allowance < batch_cap)
        {
            batch_cap = (size_t)allowance;
        }
    }

    for (;;)
    {
        size_t limit = packed_limit;

        /* 残量を確かめた後に登録されたメッセージまで詰めて、確かめた長さを超えないようにする。 */
        if (budget != SEND_BUDGET_UNLIMITED && packed_limit > budget - used - packet_wire_size(ctx, 0U))
        {
            limit = budget - used - packet_wire_size(ctx, 0U);
        }

        map->first_entries[n_packets] = *n_entries - 1;
        payload_lens[n_packets] =
            assemble_packet(ctx, peer_first, payload_base + n_packets * stride, limit, cursor, n_entries);
        map->last_entries[n_packets] = *n_entries - 1;
        used += packet_wire_size(ctx, payload_lens[n_packets]);
        n_packets++;

        if (n_packets >= batch_cap ||
            (cursor->pending == 0 && take_next_entry(ctx, peer_first, 0, cursor, n_entries) == 0) ||
            next_packet_exceeds_budget(ctx, peer_first, packed_limit, cursor, used, budget) != 0)
        {
            break;
        }
    }

    *payload_base_out = payload_base;
    *stride_out = stride;

    return n_packets;
}

/*
 * cursor の位置から次の外側パケットを組み立てると、1 つの経路へ送ってよい長さ (budget) を超えるかを返す。
 * used は、すでに組み立てた外側パケットの、送る長さの合計である。
 */
static int next_packet_exceeds_budget(potr_context *ctx, const potr_internal_payload_elem *peer_first,
                                      size_t packed_limit, const potr_internal_send_cursor *cursor, size_t used,
                                      size_t budget)
{
    if (budget == SEND_BUDGET_UNLIMITED)
    {
        return 0;
    }

    return packet_wire_size(ctx,
                            potr_internal_send_queue_measure_packet(&ctx->send_queue, &cursor->entry, cursor->offset,
                                                                    peer_first != NULL, packed_limit)) > budget - used;
}

/*
 * cursor の位置から、外側パケット 1 個分の平文を packed_buf へ組み立て、その長さを返す。
 * - 1 件が収まらない場合は、収まる分だけを入れ、cursor に次の位置を残す。
 * - MORE_FRAG 付きのエントリ (分割されたメッセージの途中の断片) は、自局の上限の大きさで登録されるため、
 *   縮めない限り 1 件で 1 個を満たす。縮めたために余りが出た場合は、同じメッセージの続きを詰める。
 * - MORE_FRAG なしのエントリの後には、後続の単体エントリを詰める。
 */
static size_t assemble_packet(potr_context *ctx, const potr_internal_payload_elem *peer_first, uint8_t *packed_buf,
                              size_t packed_limit, potr_internal_send_cursor *cursor, int *n_entries)
{
    size_t packed_size = 0U;

    do
    {
        cursor->offset = append_entry_piece(packed_buf, &packed_size, packed_limit, &cursor->entry, cursor->offset);
        cursor->pending = (cursor->offset < (size_t)cursor->entry.payload_size);
    } while (cursor->pending == 0 && (cursor->entry.flags & POTR_FLAG_MORE_FRAG) != 0U &&
             has_room_for_piece(packed_size, packed_limit) &&
             take_next_entry(ctx, peer_first, 1, cursor, n_entries) != 0);

    if (cursor->pending == 0 && (cursor->entry.flags & POTR_FLAG_MORE_FRAG) == 0U)
    {
        pack_queued_entries(ctx, peer_first, cursor->entry.peer_drop_epoch, packed_buf, packed_limit, &packed_size,
                            n_entries);
    }

    return packed_size;
}

/*
 * 送信キューの次のエントリを取り出し、cursor の先頭に置く。取り出した場合は 1、取り出さない場合は 0 を返す。
 * 破棄の世代が cursor のエントリと同じエントリだけを、peer_first が NULL でない場合は宛先のピアも同じエントリだけを取り出す。
 * same_message が非 0 の場合は、同じメッセージの続きだけを取り出す。
 */
static int take_next_entry(potr_context *ctx, const potr_internal_payload_elem *peer_first, int same_message,
                           potr_internal_send_cursor *cursor, int *n_entries)
{
    potr_internal_payload_elem next;

    if (potr_internal_send_queue_peek(&ctx->send_queue, &next) != POTR_OK)
    {
        return 0;
    }

    if (next.peer_drop_epoch != cursor->entry.peer_drop_epoch ||
        (peer_first != NULL && next.peer_id != peer_first->peer_id))
    {
        return 0;
    }

    if (same_message != 0 && (next.flags & POTR_FLAG_CONTINUATION) == 0U)
    {
        return 0;
    }

    if (potr_internal_send_queue_try_pop(&ctx->send_queue, &next) != POTR_OK)
    {
        return 0;
    }

    cursor->entry = next;
    cursor->offset = 0U;
    cursor->pending = 1;
    (*n_entries)++;

    return 1;
}

/*
 * パッキング待ちなしで、キューの先頭から続く単体エントリ (MORE_FRAG なし) を、平文の上限 (packed_limit) まで
 * packed_buf へ詰める。詰めたエントリ数を *n_entries に加算する。
 * 破棄の世代が epoch のエントリだけを、peer_first が NULL でない場合 (N:1 と GROUP) は宛先のピアも同じエントリだけを詰める。
 * 破棄の世代が違うエントリを混ぜると、外側パケットごと捨てるときに、捨てる対象でない DATA も失うためである。
 */
static void pack_queued_entries(potr_context *ctx, const potr_internal_payload_elem *peer_first, uint64_t epoch,
                                uint8_t *packed_buf, size_t packed_limit, size_t *packed_size, int *n_entries)
{
    potr_internal_payload_elem next;

    while (potr_internal_send_queue_peek(&ctx->send_queue, &next) == POTR_OK)
    {
        size_t elem_size;

        if (next.peer_drop_epoch != epoch || (peer_first != NULL && next.peer_id != peer_first->peer_id))
        {
            break;
        }

        if (next.flags & POTR_FLAG_MORE_FRAG)
        {
            break;
        }

        elem_size = POTR_PAYLOAD_ELEM_HDR_SIZE + (size_t)next.payload_size;

        if (*packed_size + elem_size > packed_limit)
        {
            break;
        }

        if (potr_internal_send_queue_try_pop(&ctx->send_queue, &next) != POTR_OK)
        {
            break;
        }

        append_payload_elem(packed_buf, packed_size, &next);
        (*n_entries)++;
    }
}

/*
 * 1:1 と片方向のまとめ送り (TCP と UDP)。cursor の位置から始めて、キューにある後続のエントリも外側パケットに
 * 組み立て、まとめて送る。組み立ての規則は assemble_batch() のとおりである。
 * TCP は、経路ごとに 1 つのバッファーへ封緘して 1 回の送信呼び出しで書き込む (tcp_flush_packets())。
 * TCP_NODELAY の下では送信呼び出しごとにセグメントが送り出されるため、外側パケットごとに送信を呼び出すと
 * セグメント数と受信側の起床が増え、処理件数が下がる。
 * UDP は、経路ごとに外側パケットごとのデータグラムを 1 回の一括の送信で送る (udp_flush_packets())。
 * データグラムごとに送信を呼び出すと、呼び出しごとのカーネルの処理が処理件数を下げるためである。
 * *n_entries には新しく取り出したエントリ数を加算する。戻り値は flush_packets() の結果である。
 * map と *n_packets には、complete_batch() で使う、外側パケットごとの結果と数を格納する。
 */
static int send_batch(potr_context *ctx, potr_internal_send_cursor *cursor, int *n_entries, uint32_t allowance,
                      size_t budget, packet_entry_map *map, size_t *n_packets)
{
    const size_t packed_limit = potr_internal_plaintext_limit(ctx, potr_internal_send_payload_limit(ctx, NULL));
    const uint64_t epoch = cursor->entry.peer_drop_epoch;
    size_t payload_lens[POTR_SEND_BATCH_MAX_PACKETS];
    const uint8_t *payload_base = NULL;
    size_t stride = 0U;

    *n_packets = assemble_batch(ctx, NULL, packed_limit, allowance, budget, cursor, n_entries, &payload_base, &stride,
                                payload_lens, map);

    return flush_packets(ctx, epoch, payload_base, stride, payload_lens, *n_packets, map->refused);
}

/*
 * パッキング待ちの対象とするかを返す。
 * 分割されたメッセージの途中の断片と、送る大きさに収まらないために分ける 1 件は、待たずに送る。
 */
static int waits_for_packing(const potr_context *ctx, const potr_internal_send_cursor *cursor)
{
    if (ctx->service.pack_wait.control != POTR_TIME_CONTROL_VALUE ||
        cplat_timespan_is_zero(ctx->service.pack_wait.value))
    {
        return 0;
    }

    return (cursor->entry.flags & POTR_FLAG_MORE_FRAG) == 0U && cursor->offset == 0U &&
           POTR_PAYLOAD_ELEM_HDR_SIZE + (size_t)cursor->entry.payload_size <=
               potr_internal_plaintext_limit(ctx, potr_internal_send_payload_limit(ctx, NULL));
}

/*
 * 1:1 と片方向で、パッキング待ちの時間だけ後続の単体エントリを待ち合わせ、1 個の外側パケットに詰めて送る。
 * 待つ間に相手の値が小さくなった場合は、詰めるのをやめて送る。
 * 待つ間に閉塞した場合と接続が切れた場合は、次のエントリの破棄の世代が替わるため、期限で flush_packets() が破棄する。
 * *n_entries には新しく取り出したエントリ数を加算する。
 * 戻り値は flush_packets() の結果である。時刻を取得できない場合は、サービスを異常終了とし、POTR_ERR_IO を返す。
 * map と *n_packets は send_batch() と同じである。
 */
static int send_after_pack_wait(potr_context *ctx, potr_internal_send_cursor *cursor, int *n_entries,
                                packet_entry_map *map, size_t *n_packets)
{
    uint8_t *packed_buf = ctx->send_wire_buf + POTR_PACKET_HEADER_SIZE;
    size_t packed_size = 0U;
    cplat_monotonic_time deadline;

    append_payload_elem(packed_buf, &packed_size, &cursor->entry);
    cursor->pending = 0;

    if (cplat_monotonic_time_now(&deadline) != CPLAT_OK ||
        cplat_monotonic_time_add_timespan(&deadline, &ctx->service.pack_wait.value, &deadline) != CPLAT_OK)
    {
        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
        return POTR_ERR_IO;
    }

    for (;;)
    {
        potr_internal_payload_elem next;
        cplat_monotonic_time now;
        cplat_timespan remaining;
        size_t elem_size;
        int deadline_order = 0;

        if (cplat_monotonic_time_now(&now) != CPLAT_OK)
        {
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
            return POTR_ERR_IO;
        }

        if (cplat_monotonic_time_compare(&now, &deadline, &deadline_order) != CPLAT_OK || deadline_order >= 0)
        {
            break; /* タイムアウト */
        }

        if (cplat_monotonic_time_difference(&deadline, &now, &remaining) != CPLAT_OK)
        {
            break;
        }

        if (potr_internal_send_queue_peek_timed(&ctx->send_queue, &next, remaining) != POTR_OK)
        {
            /* 再送の要求で待ちが終わった場合は、再送してから、期限まで待ち合わせを続ける。 */
            if (send_requested_resends(ctx) != 0)
            {
                continue;
            }

            break; /* タイムアウト (エントリなし) */
        }

        if ((next.flags & POTR_FLAG_MORE_FRAG) != 0U || next.peer_drop_epoch != cursor->entry.peer_drop_epoch)
        {
            break; /* MORE_FRAG と、破棄の世代が違うエントリはパッキング不可 */
        }

        elem_size = POTR_PAYLOAD_ELEM_HDR_SIZE + (size_t)next.payload_size;

        if (packed_size + elem_size > potr_internal_plaintext_limit(ctx, potr_internal_send_payload_limit(ctx, NULL)))
        {
            break; /* 容量満杯: 即時送信してタイマー リセット */
        }

        if (potr_internal_send_queue_try_pop(&ctx->send_queue, &next) != POTR_OK)
        {
            break; /* 競合防止 (通常発生しない) */
        }

        append_payload_elem(packed_buf, &packed_size, &next);
        (*n_entries)++;
    }

    *n_packets = 1U;
    map->last_entries[0] = *n_entries - 1;

    return flush_packets(ctx, cursor->entry.peer_drop_epoch, packed_buf, 0U, &packed_size, 1U, map->refused);
}

/*
 * ピアが抑制中か、またはそのピア宛の保留エントリが残っているかを返す。どちらの場合も、新しいエントリを先に送出しない。
 * blocked には、ピアが抑制中かどうかを返す。
 * allowance が NULL でない場合は、ピアの送出上限までに送出できる DATA のパケット数を返す (上限がない場合は UINT32_MAX)。
 */
static int peer_send_deferred(potr_context *ctx, potr_peer_id peer_id, int *blocked, uint32_t *allowance)
{
    cplat_monotonic_time now;
    int deferred = 0;

    if (allowance != NULL)
    {
        *allowance = UINT32_MAX;
    }

    /* 時刻を取得できない場合は期限を判定できないため、抑制せずに送出する。 */
    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        *blocked = 0;
        return 0;
    }

    *blocked = potr_internal_flow_control_peer_state(ctx, peer_id, now, &deferred, allowance);

    return *blocked != 0 || deferred != 0;
}

/*
 * 取り出したエントリの宛先が抑制中の場合、または同じ宛先の保留エントリが残っている場合に、エントリを保留する。
 * 保留した場合は 1、そのまま送出する場合は 0 を返す。
 * そのまま送出する場合は、*allowance に宛先のピアの送出上限までに送出できる DATA のパケット数を返す
 * (上限がない場合と、まとめ送りを使わない場合は UINT32_MAX)。
 * 保留したエントリは、完了待ちの番号だけを進める。送信キューの容量は、送出するまで占有し続ける。
 */
static int defer_entry_if_blocked(potr_context *ctx, const potr_internal_payload_elem *entry, uint32_t *allowance)
{
    potr_internal_deferred_entry *node;
    potr_internal_peer_context *peer;
    int blocked;

    *allowance = UINT32_MAX;

    /*
     * 保留中のエントリがなく、抑制の要求または送出上限を保持しているピアもない間は、どのピア宛も保留しない。
     * フロー制御を使わない構成で、エントリごとに時刻とロックを取得しないためである。
     */
    if (ctx->flow_deferred_head == NULL && potr_internal_flow_control_peers_idle(ctx) != 0)
    {
        return 0;
    }

    /* 送出できる数は、まとめ送りの数を抑える場合だけ求める。求める場合は、ロックを取らない判定を使えないためである。 */
    if (peer_send_deferred(ctx, entry->peer_id, &blocked,
                           (ctx->send_batch_cap >= POTR_SEND_BATCH_MIN_PACKETS) ? allowance : NULL) == 0)
    {
        return 0;
    }

    node = (potr_internal_deferred_entry *)cplat_malloc(sizeof(*node) + (size_t)entry->payload_size);
    if (node == NULL)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                   "sender[service_id=%" PRId64 "]: peer=%" PRIu64 " failed to hold suppressed entry (out of memory)",
                   ctx->service.service_id, entry->peer_id);
        note_lost_fragment(ctx, entry, POTR_ERR_OUT_OF_MEMORY);
        complete_entries(ctx, entry->peer_id, 1, POTR_ERR_OUT_OF_MEMORY);
        return 1;
    }

    node->next = NULL;
    node->peer_id = entry->peer_id;
    node->flags = entry->flags;
    node->payload_size = entry->payload_size;
    node->is_blocking = entry->is_blocking;
    memset(node->_pad_blocking, 0, sizeof(node->_pad_blocking));
    node->ticket = 0U;
    node->rest_lost_result = POTR_OK;
    node->offset = 0U;
    node->finished = 0;
    memcpy(node + 1, entry->payload, entry->payload_size);

    if (ctx->flow_deferred_tail != NULL)
    {
        ctx->flow_deferred_tail->next = node;
    }
    else
    {
        ctx->flow_deferred_head = node;
    }

    ctx->flow_deferred_tail = node;

    /* 加算前の値は使わないため、戻り値は明示的に破棄する。 */
    (void)cplat_atomic_fetch_add_i32(&ctx->flow_deferred_total, 1, CPLAT_MEMORY_ORDER_RELEASE);

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    peer = potr_internal_peer_find_by_id(ctx, entry->peer_id);
    if (peer != NULL)
    {
        if (peer->flow_deferred_entries == 0)
        {
            cplat_monotonic_time deferred_at;

            if (cplat_monotonic_time_now(&deferred_at) == CPLAT_OK)
            {
                potr_internal_optional_monotonic_time_set(&peer->flow_deferred_since_at, deferred_at);
            }
        }

        peer->flow_deferred_entries++;
        potr_internal_flow_control_peer_sync(ctx, peer);
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    node->ticket = potr_internal_send_queue_defer(&ctx->send_queue);

    return 1;
}

/* node と同じピア宛ての、次の保留エントリを返す。ない場合は NULL を返す。 */
static potr_internal_deferred_entry *next_deferred_of_peer(const potr_internal_deferred_entry *node)
{
    potr_internal_deferred_entry *next = node->next;

    while (next != NULL && next->peer_id != node->peer_id)
    {
        next = next->next;
    }

    return next;
}

/* ピア宛ての保留エントリの数を 1 つ減らす。なくなった場合は、保留が発生した時刻も消す。呼び出し元は peers_mutex を保持する。 */
static void release_deferred_count(potr_internal_peer_context *peer)
{
    if (peer->flow_deferred_entries > 0)
    {
        peer->flow_deferred_entries--;

        if (peer->flow_deferred_entries == 0)
        {
            potr_internal_optional_monotonic_time_clear(&peer->flow_deferred_since_at);
        }
    }
}

/*
 * node から始めて、send_deferred_packet() が外側パケット 1 個に詰める平文の長さを返す。
 * 保留エントリの一覧は送信スレッドだけが変えるため、送るまで結果は変わらない。
 */
static size_t measure_deferred_packet(const potr_internal_deferred_entry *node, size_t packed_limit)
{
    const potr_internal_deferred_entry *each = node;
    size_t packed_size = 0U;

    while (each != NULL)
    {
        const size_t remaining = (size_t)each->payload_size - each->offset;

        if (remaining > packed_limit - packed_size - POTR_PAYLOAD_ELEM_HDR_SIZE)
        {
            return packed_limit;
        }

        packed_size += POTR_PAYLOAD_ELEM_HDR_SIZE + remaining;

        if ((each->flags & POTR_FLAG_MORE_FRAG) == 0U || each->rest_lost_result != POTR_OK ||
            has_room_for_piece(packed_size, packed_limit) == 0)
        {
            break;
        }

        each = next_deferred_of_peer(each);
        if (each != NULL && (each->flags & POTR_FLAG_CONTINUATION) == 0U)
        {
            break;
        }
    }

    return packed_size;
}

/*
 * 保留していたエントリを、外側パケット 1 個分だけ送出する。宛先のピアが切断済みの場合は破棄する。
 * 送る大きさに収まらない場合は分け、次の位置を node->offset に残す。呼び出し元は、抑制を確かめ直してから続きを送る。
 * 余りには、同じメッセージの続きを、同じピア宛ての後続の保留エントリから詰める。
 * 送り終えたエントリと、送れなかったエントリは、結果を 1 回だけ記録して finished を 1 にする。
 * 送信の速さの制限で残量が足りない場合は、何も変えずに FLUSH_BUDGET_SHORT を返し、必要な残量を *needed に格納する。
 * それ以外の場合は、送れたかどうかによらず POTR_OK を返す。
 */
static int send_deferred_packet(potr_context *ctx, potr_internal_deferred_entry *node, size_t *needed)
{
    potr_internal_deferred_entry *last = node; /* 最後に詰めたエントリ */
    potr_internal_deferred_entry *each;
    potr_internal_peer_context *peer;
    uint8_t *packed_buf = ctx->send_wire_buf + POTR_PACKET_HEADER_SIZE;
    size_t packed_size = 0U;
    int result = POTR_ERR_DISCONNECTED;
    int rest_lost_result = POTR_OK;

    peer = lock_peer_for_data(ctx, node->peer_id);
    if (peer != NULL)
    {
        const size_t packed_limit = potr_internal_plaintext_limit(ctx, potr_internal_send_payload_limit(ctx, peer));
        const size_t measured_size = measure_deferred_packet(node, packed_limit);
        size_t n_packets = 1U;
        uint8_t data_paths = 0U;
        const int select_result = select_peer_batch(ctx, peer, &measured_size, &n_packets, &data_paths, needed);

        if (select_result == FLUSH_BUDGET_SHORT)
        {
            cplat_local_lock_unlock(ctx->peers_mutex);
            return FLUSH_BUDGET_SHORT;
        }

        result = POTR_OK;

        /* 1 件の途中では、同じ 1 件の前の部分を送れているため、確かめない。 */
        if (node->offset == 0U)
        {
            result = take_lost_message_result(peer, node->flags);
        }

        if (result != POTR_OK)
        {
            release_deferred_count(peer);
            node->finished = 1;
            rest_lost_result = node->rest_lost_result;
        }
        else
        {
            potr_internal_deferred_entry *next = node;

            while (next != NULL)
            {
                potr_internal_payload_elem entry = {0};

                last = next;
                next = NULL;
                entry.peer_id = last->peer_id;
                entry.flags = last->flags;
                entry.payload_size = last->payload_size;
                entry.payload = (uint8_t *)(last + 1);
                last->offset = append_entry_piece(packed_buf, &packed_size, packed_limit, &entry, last->offset);

                if (last->offset == (size_t)last->payload_size)
                {
                    release_deferred_count(peer);
                    last->finished = 1;
                    rest_lost_result = last->rest_lost_result;

                    if ((last->flags & POTR_FLAG_MORE_FRAG) != 0U && rest_lost_result == POTR_OK &&
                        has_room_for_piece(packed_size, packed_limit))
                    {
                        next = next_deferred_of_peer(last);
                    }
                }

                if (next != NULL && (next->flags & POTR_FLAG_CONTINUATION) == 0U)
                {
                    next = NULL;
                }
            }

            result = select_result;

            if (result == POTR_OK)
            {
                /* 保留するのは、再送をする種別の unicast_bidir_n1 だけであり、拒まれたかは常に 0 のため使わない。 */
                int refused = 0;

                result = udp_flush_packets_peer(ctx, peer, data_paths, packed_buf, 0U, &packed_size, 1U, &refused);
            }

            if (result != POTR_OK)
            {
                /* 途中まで送ったエントリも、残りを送らずに失敗とする。 */
                if (last->finished == 0)
                {
                    release_deferred_count(peer);
                    last->finished = 1;
                    rest_lost_result = last->rest_lost_result;
                }

                if ((last->flags & POTR_FLAG_MORE_FRAG) != 0U)
                {
                    peer->send_lost_result = result;
                }
            }
        }

        if (rest_lost_result != POTR_OK && peer->send_lost_result == POTR_OK)
        {
            peer->send_lost_result = rest_lost_result;
        }

        if (cplat_atomic_load_i32(&peer->tx_session.exhausted, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            thread_recv_disconnect_peer_all_paths(ctx, peer);
            potr_internal_peer_free(ctx, peer);
        }
    }
    else
    {
        node->finished = 1;
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    for (each = node; each != NULL; each = (each == last) ? NULL : next_deferred_of_peer(each))
    {
        if (each->finished != 0)
        {
            if (result != POTR_OK && each->is_blocking == 0U)
            {
                report_dropped(ctx, each->peer_id);
            }

            potr_internal_send_queue_complete_deferred(&ctx->send_queue, each->ticket, result);
        }
    }

    return POTR_OK;
}

/*
 * 保留中のエントリのうち、宛先の抑制が解除されたものを登録順に送出する。
 * あるピア宛のエントリを見送った後は、同じ走査の中でそのピア宛の後続のエントリも見送り、順序を保つ。
 * drop_all が非 0 の場合は、送出せずにすべて破棄する (送信スレッドの終了時)。
 */
static void flush_deferred_entries(potr_context *ctx, int drop_all)
{
    potr_peer_id skipped[FLOW_DEFERRED_SKIP_MAX];
    size_t n_skipped = 0U;
    potr_internal_deferred_entry *prev = NULL;
    potr_internal_deferred_entry *node = ctx->flow_deferred_head;
    uint64_t generation = 0U;

    if (node != NULL && drop_all == 0 && potr_internal_send_limiter_is_enabled(&ctx->send_limiter) != 0)
    {
        generation = current_wake_generation(ctx);
    }

    while (node != NULL)
    {
        potr_internal_deferred_entry *next = node->next;
        int skip = 0;
        size_t i;

        /* 走査の途中で記録による抑制が始まった場合は、残りを次の走査へ回す。 */
        if (drop_all == 0 && potr_internal_trace_recorder_is_suppressing(ctx->trace_recorder) != 0)
        {
            return;
        }

        /* 前のエントリと同じ外側パケットで送り終えたエントリは、取り除くだけでよい。 */
        if (drop_all == 0 && node->finished == 0)
        {
            for (i = 0U; i < n_skipped; i++)
            {
                if (skipped[i] == node->peer_id)
                {
                    skip = 1;
                }
            }

            if (skip == 0)
            {
                int blocked = 0;

                /* 抑制の要求または送出上限を保持しているピアがない間は、どのピアも抑制中でないため判定を省く。 */
                if (potr_internal_flow_control_peers_idle(ctx) == 0)
                {
                    /* 保留の有無ではなく抑制の状態 (blocked) だけを使うため、戻り値は明示的に破棄する。 */
                    (void)peer_send_deferred(ctx, node->peer_id, &blocked, NULL);
                }

                if (blocked != 0)
                {
                    /* 見送るピアの記録が上限に達した場合は、順序を保てないため、残りを次の走査へ回す。 */
                    if (n_skipped == FLOW_DEFERRED_SKIP_MAX)
                    {
                        return;
                    }

                    skipped[n_skipped++] = node->peer_id;
                    skip = 1;
                }
            }
        }

        if (skip != 0)
        {
            prev = node;
            node = next;
            continue;
        }

        if (drop_all == 0 && node->finished == 0)
        {
            size_t needed = 0U;

            if (send_deferred_packet(ctx, node, &needed) == FLUSH_BUDGET_SHORT)
            {
                size_t available = 0U;
                const int wait_result = wait_send_budget(ctx, needed, &generation, &available);

                if (wait_result != POTR_OK && wait_result != SEND_BUDGET_WAITED)
                {
                    /* 続けられない場合は、送信スレッドの終了時に破棄する。 */
                    return;
                }

                (void)send_requested_resends(ctx);
            }

            if (node->finished == 0)
            {
                /* 1 件の途中と、残量を待った場合は、一覧の同じ場所に残したまま、抑制を確かめ直して続きを送る。 */
                continue;
            }
        }

        if (prev != NULL)
        {
            prev->next = next;
        }
        else
        {
            ctx->flow_deferred_head = next;
        }

        if (ctx->flow_deferred_tail == node)
        {
            ctx->flow_deferred_tail = prev;
        }

        if (node->finished == 0)
        {
            if (node->is_blocking == 0U)
            {
                report_dropped(ctx, node->peer_id);
            }

            potr_internal_send_queue_complete_deferred(&ctx->send_queue, node->ticket, POTR_ERR_CANCELED);
        }

        /* ピアごとの保留数を減らした後に総数を減らす。減算前の値は使わないため、戻り値は明示的に破棄する。 */
        (void)cplat_atomic_fetch_sub_i32(&ctx->flow_deferred_total, 1, CPLAT_MEMORY_ORDER_RELEASE);

        cplat_secure_zero(node + 1, node->payload_size);
        cplat_free(node);
        node = next;
    }
}

/*
 * 送信キューの次のエントリを取り出す。空の場合は待つ。
 * 届いたことを確かめていない番号がある間は、問い合わせの時刻まで待ち、POTR_ERR_TIMEOUT を返す。
 * そのほかの戻り値は potr_internal_send_queue_pop() と同じである。
 */
static int pop_entry(potr_context *ctx, potr_internal_payload_elem *first)
{
    cplat_timespan timeout = cplat_timespan_zero();

    if (probe_deliveries(ctx, &timeout) == 0)
    {
        return potr_internal_send_queue_pop(&ctx->send_queue, first, &ctx->send_thread_running);
    }

    return pop_entry_timed(ctx, first, timeout);
}

/*
 * 送信キューの次のエントリを、timeout まで待って取り出す。渡された再送は、先に送る。
 * 取り出した場合は POTR_OK、時間切れの場合と再送を渡された場合は POTR_ERR_TIMEOUT、
 * 終了要求と異常の場合はその原因コードを返す。
 */
static int pop_entry_timed(potr_context *ctx, potr_internal_payload_elem *first, cplat_timespan timeout)
{
    int result;

    /* 送信キューにエントリがある間は、次の確認が再送の要求で終わらないため、ここで調べる。 */
    (void)send_requested_resends(ctx);
    result = potr_internal_send_queue_peek_timed(&ctx->send_queue, first, timeout);
    if (result == POTR_ERR_TIMEOUT)
    {
        if (cplat_atomic_load_i32(&ctx->send_thread_running, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
        {
            return POTR_ERR_CANCELED;
        }

        return POTR_ERR_TIMEOUT;
    }

    if (result != POTR_OK)
    {
        return result;
    }

    /* 取り出すのは送信スレッドだけであり、参照できたエントリは必ず取り出せる。 */
    if (potr_internal_send_queue_try_pop(&ctx->send_queue, first) != POTR_OK)
    {
        return POTR_ERR_TIMEOUT;
    }

    return POTR_OK;
}

/*
 * N:1 モード専用: 保留中のエントリを先に送出してから、送信キューの次のエントリを取り出す。
 * 記録による抑制の間は、どのピア宛も送出しないため、取り出さずに待つ。
 * 保留中のエントリが残っている間は、抑制の解除を確認し直すため、時間を区切って待つ。
 * 取り出した場合は POTR_OK、時間切れの場合と再送を渡された場合は POTR_ERR_TIMEOUT、
 * 終了要求と異常の場合はその原因コードを返す。
 */
static int pop_peer_mode(potr_context *ctx, potr_internal_payload_elem *first)
{
    cplat_timespan timeout = cplat_timespan_zero();
    cplat_timespan probe_wait = cplat_timespan_zero();
    int order = 0;

    wait_trace_resume(ctx);
    flush_deferred_entries(ctx, 0);

    if (ctx->flow_deferred_head == NULL)
    {
        return pop_entry(ctx, first);
    }

    (void)cplat_timespan_from_milliseconds((int64_t)POTR_INTERNAL_FLOW_LIMIT_RECHECK_MS, &timeout);

    if (probe_deliveries(ctx, &probe_wait) != 0 && cplat_timespan_compare(&probe_wait, &timeout, &order) == CPLAT_OK &&
        order < 0)
    {
        timeout = probe_wait;
    }

    return pop_entry_timed(ctx, first, timeout);
}

/*
 * 1 対 1 の種別で DATA を送った後に、届いたことを確かめる時刻を決める。next_seq は、送った後の、自局が次に使う番号である。
 * 前に DATA を送った時点までの番号をすべて確かめていれば、いまの時刻から数える。
 * N:1 では peer に宛先のピアを指定し、呼び出し元が peers_mutex を保持する。1:1 では NULL を指定し、呼び出し元はロックを保持しない。
 */
static void note_data_sent(potr_context *ctx, potr_internal_peer_context *peer, uint32_t next_seq)
{
    potr_internal_delivery_probe *probe = (peer != NULL) ? &peer->delivery_probe : &ctx->delivery_probe;
    const cplat_timespan interval = ctx->flow_control_config.request_interval;
    cplat_monotonic_time now;
    uint32_t confirmed_seq;

    /* multicast と broadcast では、いなくなった受信者の分を未達にしないため、送信中には確かめない。 */
    if (!type_confirms_udp_delivery(ctx->service.type, ctx->role) || type_uses_shared_destination(ctx->service.type))
    {
        return;
    }

    if (peer != NULL)
    {
        confirmed_seq = peer->delivery.confirmed_seq;
    }
    else
    {
        cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
        confirmed_seq = ctx->delivery.confirmed_seq;
        cplat_local_lock_unlock(ctx->callback_mutex);
    }

    /*
     * 未確認の数が通番の半周に達すると、番号の前後を判定できなくなる。
     * 相手が戻らないまま一巡しても、番号の一致を到達とみなさないようにする。
     */
    if (next_seq - confirmed_seq > INT32_MAX &&
        cplat_atomic_load_i32(&ctx->has_undelivered, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        const potr_peer_id peer_id = (peer != NULL) ? peer->peer_id : POTR_PEER_NA;
        potr_internal_report_undelivered(ctx, peer_id, POTR_UNDELIVERED_REASON_PEER_GONE, confirmed_seq, next_seq);
    }

    if (cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return;
    }

    if (!potr_internal_optional_monotonic_time_is_set(&probe->unconfirmed_since_at) ||
        (int32_t)(confirmed_seq - probe->checked_next_seq) >= 0)
    {
        memset(probe, 0, sizeof(*probe));
        potr_internal_optional_monotonic_time_set(&probe->unconfirmed_since_at, now);
    }

    probe->checked_next_seq = next_seq;

    if (!potr_internal_optional_monotonic_time_is_set(&ctx->delivery_probe_at))
    {
        potr_internal_optional_monotonic_time_set(&ctx->delivery_probe_at, add_span(now, interval));
    }
}

/*
 * 1 対 1 の種別で、送ったデータが届いたことを確かめる問い合わせを、時刻が来ていれば送る。
 * 範囲の通知は、許可した数の半分ごとにしか届かない。残りを確かめないまま相手がいなくなると、届いていても未達になるためである。
 * 確かめていない番号がある場合は 1 を返し、次に調べるまでの時間を *wait に格納する。ない場合は 0 を返す。
 * 閉じる処理の間は、閉じる処理が問い合わせを送るため、何もしない。呼び出し元は、ロックを保持しない。
 */
static int probe_deliveries(potr_context *ctx, cplat_timespan *wait)
{
    potr_internal_optional_monotonic_time next_at = potr_internal_optional_monotonic_time_none();
    cplat_monotonic_time now;

    if (!potr_internal_optional_monotonic_time_is_set(&ctx->delivery_probe_at) ||
        cplat_atomic_load_i32(&ctx->close_requested, CPLAT_MEMORY_ORDER_ACQUIRE) != 0 ||
        cplat_monotonic_time_now(&now) != CPLAT_OK)
    {
        return 0;
    }

    if (is_later(ctx->delivery_probe_at.value, now) != 0)
    {
        next_at = ctx->delivery_probe_at;
    }
    else if (ctx->is_multi_peer)
    {
        int i;

        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

        /* 閉じる処理が始まれば、問い合わせは閉じる処理が送る。peers_mutex を待たせないよう、残りの相手を調べない。 */
        for (i = 0; i < ctx->max_peers && cplat_atomic_load_i32(&ctx->close_requested, CPLAT_MEMORY_ORDER_ACQUIRE) == 0;
             i++)
        {
            potr_internal_optional_monotonic_time peer_at;

            if (ctx->peers[i].active == 0)
            {
                continue;
            }

            peer_at = probe_delivery(ctx, &ctx->peers[i], now);

            if (potr_internal_optional_monotonic_time_is_set(&peer_at) &&
                (!potr_internal_optional_monotonic_time_is_set(&next_at) ||
                 is_later(next_at.value, peer_at.value) != 0))
            {
                next_at = peer_at;
            }
        }

        cplat_local_lock_unlock(ctx->peers_mutex);
    }
    else
    {
        next_at = probe_delivery(ctx, NULL, now);
    }

    ctx->delivery_probe_at = next_at;

    if (!potr_internal_optional_monotonic_time_is_set(&next_at) ||
        cplat_monotonic_time_difference(&next_at.value, &now, wait) != CPLAT_OK)
    {
        return 0;
    }

    return 1;
}

/*
 * 1 つの相手について、届いたことを確かめる問い合わせを、時刻が来ていれば送る。
 * 次に調べる時刻を返す。確かめていない番号がない場合は、未設定を返す。
 * 時間は、確かめていない番号ができた時刻、最後の範囲の通知、最後の問い合わせの、最も遅いものから数える。
 * 最初の問い合わせから flow_control_request_lifetime の間、何も届かなければ止める。止めた後も、同じ間隔で、
 * 何か届いたかだけを調べる。
 * peer は note_data_sent() と同じである。呼び出し元は、N:1 では peers_mutex だけを、1:1 ではどのロックも保持しない。
 */
static potr_internal_optional_monotonic_time probe_delivery(potr_context *ctx, potr_internal_peer_context *peer,
                                                            cplat_monotonic_time now)
{
    potr_internal_delivery_probe *probe = (peer != NULL) ? &peer->delivery_probe : &ctx->delivery_probe;
    const cplat_timespan interval = ctx->flow_control_config.request_interval;
    potr_internal_delivery delivery;
    cplat_monotonic_time packet_at = {0, 0};
    cplat_monotonic_time due_at;

    if (peer != NULL)
    {
        delivery = peer->delivery;
        packet_at = peer->flow_last_packet_at;
    }
    else
    {
        cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());
        delivery = ctx->delivery;
        cplat_local_lock_unlock(ctx->callback_mutex);

        /* 相手から何も受けていない場合は、時刻の 0 のままとし、最初の問い合わせより前に受けたものとして扱う。 */
        (void)potr_internal_monotonic_atomic_time_load(&ctx->flow_last_packet_at, &packet_at);
    }

    /* 送信スレッドだけが DATA を送るため、checked_next_seq は、自局が次に使う番号と等しい。 */
    if (delivery.confirmed_seq == probe->checked_next_seq ||
        !potr_internal_optional_monotonic_time_is_set(&probe->unconfirmed_since_at))
    {
        potr_internal_optional_monotonic_time_clear(&probe->unconfirmed_since_at);
        return potr_internal_optional_monotonic_time_none();
    }

    if (peer == NULL && potr_internal_block_is_service_blocked(ctx))
    {
        /* 閉塞の間は送れない。解除した後に、最初から数え直す。 */
        potr_internal_optional_monotonic_time_set(&probe->unconfirmed_since_at, now);
        potr_internal_optional_monotonic_time_clear(&probe->first_query_at);
        potr_internal_optional_monotonic_time_clear(&probe->last_query_at);
        probe->is_stopped = 0;
        return potr_internal_optional_monotonic_time_some(add_span(now, interval));
    }

    if (potr_internal_optional_monotonic_time_is_set(&probe->first_query_at) &&
        is_later(packet_at, probe->first_query_at.value) != 0)
    {
        /* 問い合わせた後に何か届いた。相手は動いているため、次の問い合わせから数え直す。 */
        potr_internal_optional_monotonic_time_clear(&probe->first_query_at);
        probe->is_stopped = 0;
    }

    if (probe->is_stopped != 0)
    {
        return potr_internal_optional_monotonic_time_some(add_span(now, interval));
    }

    due_at = probe->unconfirmed_since_at.value;

    if (potr_internal_optional_monotonic_time_is_set(&delivery.notified_at) &&
        is_later(delivery.notified_at.value, due_at) != 0)
    {
        due_at = delivery.notified_at.value;
    }

    if (potr_internal_optional_monotonic_time_is_set(&probe->last_query_at) &&
        is_later(probe->last_query_at.value, due_at) != 0)
    {
        due_at = probe->last_query_at.value;
    }

    due_at = add_span(due_at, interval);

    if (is_later(due_at, now) != 0)
    {
        return potr_internal_optional_monotonic_time_some(due_at);
    }

    if (potr_internal_optional_monotonic_time_is_set(&probe->first_query_at) &&
        is_later(add_span(probe->first_query_at.value, ctx->flow_control_config.request_lifetime), now) == 0)
    {
        probe->is_stopped = 1;
        return potr_internal_optional_monotonic_time_some(add_span(now, interval));
    }

    if (!potr_internal_optional_monotonic_time_is_set(&probe->first_query_at))
    {
        potr_internal_optional_monotonic_time_set(&probe->first_query_at, now);
    }

    potr_internal_optional_monotonic_time_set(&probe->last_query_at, now);
    potr_internal_flow_control_send_query(ctx, peer);

    return potr_internal_optional_monotonic_time_some(add_span(now, interval));
}

/* left が right より後の時刻かを返す。比較できない場合は 0 を返す。 */
static int is_later(cplat_monotonic_time left, cplat_monotonic_time right)
{
    int order = 0;

    return cplat_monotonic_time_compare(&left, &right, &order) == CPLAT_OK && order > 0;
}

/* base に span を加えた時刻を返す。時刻として表せない場合は base を返す。 */
static cplat_monotonic_time add_span(cplat_monotonic_time base, cplat_timespan span)
{
    cplat_monotonic_time at = base;

    if (cplat_monotonic_time_add_timespan(&base, &span, &at) != CPLAT_OK)
    {
        return base;
    }

    return at;
}

/*
 * 取り出しの待ちが、再送の要求または時間切れで終わり、送出を続けるかを返す。
 * 送信キューの中断の理由を再送の要求と取り違えると、取り出しを繰り返して終了できなくなるため、中断されていないことも確かめる。
 */
static int is_pop_interrupted(potr_context *ctx, int pop_result)
{
    return pop_result == POTR_ERR_TIMEOUT && potr_internal_send_queue_get_failure(&ctx->send_queue) == POTR_OK;
}

/*
 * 受信スレッドが再送を渡していれば、渡された再送をすべて送る。渡されていた場合は 1、渡されていない場合は 0 を返す。
 * 送信キューのロックを取るため、待つ前と、待ちが再送の要求で終わりうる箇所でだけ呼び出す。
 */
static int send_requested_resends(potr_context *ctx)
{
    if (potr_internal_send_queue_take_resend(&ctx->send_queue) == 0)
    {
        return 0;
    }

    /* 失敗は、サービスの継続を妨げる異常として記録済みであり、送信スレッドの各ループが確かめるため、戻り値は明示的に破棄する。 */
    (void)send_resends(ctx);

    return 1;
}

/*
 * 受信スレッドが送信ウィンドウに印を付けて渡した再送を、送信セッションごとに、古い通番から順にすべて送る。
 * 要求を受け取ってから印を調べるため、調べている間に渡された再送も見落とさない。要求が残る場合は、もう一度調べるだけである。
 * 再送は、フロー制御と通信記録による抑制の対象外である。送信の速さを制限する場合は、新規の DATA と同じ残量を待って送る。
 * 成功時は POTR_OK、再送を続けられない場合は、その理由の結果コードを返す。
 */
static int send_resends(potr_context *ctx)
{
    uint64_t generation = 0U;
    int peer_idx = 0;
    resend_result state = RESEND_RESULT_SENT;
    int result = (int)cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE);

    if (potr_internal_send_limiter_is_enabled(&ctx->send_limiter) != 0)
    {
        generation = current_wake_generation(ctx);
    }

    /* 要求の有無によらず印を調べるため、戻り値は明示的に破棄する。 */
    (void)potr_internal_send_queue_take_resend(&ctx->send_queue);

    while (result == POTR_OK && state != RESEND_RESULT_NONE)
    {
        size_t needed = 0U;

        state =
            ctx->is_multi_peer ? resend_oldest_of_peers(ctx, &peer_idx, &needed) : resend_oldest(ctx, NULL, &needed);
        result = (int)cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE);

        if (result == POTR_OK && state == RESEND_RESULT_BUDGET_SHORT)
        {
            size_t available = 0U;

            /* 待つ間に、より古い通番の再送が渡されることと、相手が切断されることがあるため、待つたびに選び直す。 */
            result = wait_send_budget(ctx, needed, &generation, &available);
            if (result == SEND_BUDGET_WAITED)
            {
                result = POTR_OK;
            }
        }
    }

    potr_internal_send_queue_finish_resend(&ctx->send_queue);

    return result;
}

/*
 * N:1 モード専用: ピアの表の *peer_idx 番目から順に、渡された再送を持つピアを探し、1 個だけ再送する。
 * 戻り値と *needed は resend_oldest() と同じである。*peer_idx には、次に調べる位置を残す。
 * 1 個ごとに peers_mutex を放し、再送が多い場合も受信スレッドを長く待たせない。
 */
static resend_result resend_oldest_of_peers(potr_context *ctx, int *peer_idx, size_t *needed)
{
    resend_result state = RESEND_RESULT_NONE;

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    while (state == RESEND_RESULT_NONE && *peer_idx < ctx->max_peers)
    {
        potr_internal_peer_context *peer = &ctx->peers[*peer_idx];

        if (peer->active != 0)
        {
            state = resend_oldest(ctx, peer, needed);
        }

        if (state == RESEND_RESULT_NONE)
        {
            (*peer_idx)++;
        }
        else if (cplat_atomic_load_i32(&peer->tx_session.exhausted, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            thread_recv_disconnect_peer_all_paths(ctx, peer);
            potr_internal_peer_free(ctx, peer);
        }
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    return state;
}

/*
 * 送信ウィンドウに印を付けて渡された再送のうち、最も古い通番の DATA を 1 個だけ送り、印を消す。
 * 時刻を取得できない場合は、サービスを異常終了とし、RESEND_RESULT_NONE を返す。
 * 残量が足りない場合は、送らずに印を残し、*needed に必要な残量を格納する。
 * 新規の DATA と同じく send_window_mutex を保持したまま封緘して送るため、平文を複写しない。
 * 同じ通番の NACK を重複と判定する時間は、実際に送った時刻から数える。渡された時刻から数えると、送るまでに待った分だけ
 * 判定する時間が短くなり、相手に届く前に送られた次の NACK で、同じ DATA をもう一度送るためである。
 * peer には、N:1 では宛先のピア、1:1 と片方向では NULL を指定する。N:1 では、呼び出し元が peers_mutex を保持する。
 */
static resend_result resend_oldest(potr_context *ctx, potr_internal_peer_context *peer, size_t *needed)
{
    potr_internal_window *window = (peer != NULL) ? &peer->send_window : &ctx->send_window;
    cplat_local_lock *window_mutex = (peer != NULL) ? peer->send_window_mutex : ctx->send_window_mutex;
    potr_internal_packet_session_hdr requester = {0};
    resend_result state = RESEND_RESULT_NONE;
    potr_internal_nack_sent sent = {{0U, 0U}, 0U, 0U};
    cplat_monotonic_time now = {0, 0};
    uint32_t seq = 0U;

    cplat_local_lock_lock(window_mutex, cplat_timespan_infinity());

    if (potr_internal_window_send_first_resend(window, &seq, &requester) != 0)
    {
        if (cplat_monotonic_time_now(&now) != CPLAT_OK)
        {
            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
        }
        else
        {
            state = resend_marked(ctx, peer, window, seq, &requester, needed, &sent);
        }

        if (state == RESEND_RESULT_SENT)
        {
            potr_internal_window_send_clear_resend(window, seq);
            potr_internal_window_send_record_resend(window, seq, sent, now);
        }
        else if (state == RESEND_RESULT_REJECTED)
        {
            potr_internal_window_send_clear_resend(window, seq);

            if (is_bidirectional_udp_type(ctx->service.type))
            {
                potr_internal_response_record_set((peer != NULL) ? &peer->reject_record : &ctx->reject_record, seq,
                                                  sent, now);
            }
        }
        else
        {
            /* 送っていないため、印を残す。 */
        }
    }

    cplat_local_lock_unlock(window_mutex);

    /* 受信者ごとの記録は callback_mutex で保護するため、send_window_mutex を放した後に書く。 */
    if (state == RESEND_RESULT_REJECTED && !is_bidirectional_udp_type(ctx->service.type))
    {
        potr_internal_receiver_record_reject(ctx, &requester, seq, sent, now);
    }

    return state;
}

/*
 * 通番 seq の DATA を、選択中のグループの経路へ送る。DATA を取り出せない場合は、再送できないことを REJECT で伝える。
 * 印は、DATA が送信ウィンドウから外れるときに消えるため、取り出せない場合は起きないが、相手を待たせ続けないように備える。
 * この場合は、未達を記録してから返信する。requester は、再送を求めた相手の識別子である。
 * *sent には、送出に使った送出番号と経路の数を格納する。
 * ほかの引数と戻り値は resend_oldest() と同じである。印は変えない。呼び出し元は、宛先の send_window_mutex を保持する。
 */
static resend_result resend_marked(potr_context *ctx, potr_internal_peer_context *peer,
                                   const potr_internal_window *window, uint32_t seq,
                                   const potr_internal_packet_session_hdr *requester, size_t *needed,
                                   potr_internal_nack_sent *sent)
{
    const uint8_t paths = select_resend_paths(ctx, peer);
    potr_packet packet;

    if (potr_internal_window_send_get(window, seq, &packet) != POTR_OK)
    {
        uint8_t payload[POTR_REJECT_PAYLOAD_SIZE];

        potr_internal_mark_undelivered(ctx);
        POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING, "sender[service_id=%" PRId64 "]: NACK seq=%u not in window -> REJECT",
                   ctx->service.service_id, (unsigned)seq);

        if (build_reject(ctx, peer, seq, requester, payload, &packet) == POTR_OK)
        {
            *sent = send_to_paths(ctx, peer, paths, &packet, 0);
        }

        return RESEND_RESULT_REJECTED;
    }

    if (potr_internal_send_limiter_is_enabled(&ctx->send_limiter) != 0)
    {
        cplat_timespan wait = {0, 0};
        size_t available = 0U;

        *needed =
            packet_wire_size(ctx, (size_t)cplat_ntoh16(packet.payload_size)) * count_paths(paths, (int)POTR_MAX_PATH);

        if (check_send_budget(ctx, *needed, &available, &wait) != POTR_OK)
        {
            return RESEND_RESULT_NONE;
        }

        if (!cplat_timespan_is_zero(wait))
        {
            return RESEND_RESULT_BUDGET_SHORT;
        }
    }

    /* NACK に応えて送り直す DATA には、通信記録に再送の印を付ける。 */
    *sent = send_to_paths(ctx, peer, paths, &packet, 1);

    return RESEND_RESULT_SENT;
}

/*
 * seq の DATA を再送できないことを伝える REJECT を構築する。requester は、再送を求めた相手の識別子である。
 * payload は、送り終えるまで呼び出し元が保持する POTR_REJECT_PAYLOAD_SIZE [byte] の領域である。
 * peer は resend_oldest() と、戻り値は構築の関数と同じである。
 */
static int build_reject(const potr_context *ctx, const potr_internal_peer_context *peer, uint32_t seq,
                        const potr_internal_packet_session_hdr *requester, uint8_t *payload, potr_packet *packet)
{
    potr_internal_packet_session_hdr shdr = {0};
    const cplat_utc_time *session_ts = (peer != NULL) ? &peer->session_ts : &ctx->session_ts;

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = (peer != NULL) ? peer->session_id : ctx->session_id;
    session_ts_to_hdr(session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    return potr_internal_packet_build_reject(packet, &shdr, seq, payload, requester);
}

/* 再送と REJECT を送る経路を、選択中のグループから、送れる経路だけに絞って返す。経路を選べない場合は 0 を返す。 */
static uint8_t select_resend_paths(potr_context *ctx, potr_internal_peer_context *peer)
{
    const int n_paths = (peer != NULL) ? (int)POTR_MAX_PATH : ctx->n_path;
    potr_internal_path_group_result selection;
    uint8_t paths = 0U;
    int i;

    if (potr_internal_path_group_select(ctx, peer, &selection) != POTR_OK)
    {
        return 0U;
    }

    for (i = 0; i < n_paths; i++)
    {
        if (peer == NULL || !endpoint_is_unset(&peer->dest_addr[i]))
        {
            paths |= (uint8_t)(selection.selected_paths & (1U << i));
        }
    }

    return paths;
}

/*
 * UDP で、パケット 1 個を経路ごとに封緘し、paths のビットが立っている経路へ送る。
 * retransmit は、再送する DATA の場合に 1 を渡し、通信記録の再送の印に使う。
 * 送出の失敗は、相手の再要求で回復するため、呼び出し元へ返さない。
 * 戻り値は、最後の経路で使った送出番号と、送った経路の数である。
 * 呼び出し元は、宛先の send_window_mutex を保持する。peer は resend_oldest() と同じである。
 */
static potr_internal_nack_sent send_to_paths(potr_context *ctx, potr_internal_peer_context *peer, uint8_t paths,
                                             const potr_packet *packet, int retransmit)
{
    potr_internal_nack_sent sent = {{0U, 0U}, 0U, 0U};
    potr_internal_tx_session *session = (peer != NULL) ? &peer->tx_session : &ctx->tx_session;
    const cplat_ipv4_endpoint *dest_addr = (peer != NULL) ? peer->dest_addr : ctx->dest_addr;
    int i;

    for (i = 0; i < (int)POTR_MAX_PATH; i++)
    {
        size_t wire_size = ctx->crypto_buf_size;
        int send_result;

        if ((paths & (uint8_t)(1U << i)) == 0U)
        {
            continue;
        }

        if (potr_internal_packet_seal_for_context(ctx, session, packet, ctx->crypto_buf, &wire_size) != POTR_OK)
        {
            break;
        }

        potr_internal_nack_sent_add(&sent, session, ctx->crypto_buf);
        send_result = potr_internal_udp_sendto(ctx, i, ctx->crypto_buf, wire_size, &dest_addr[i], NULL);
        potr_internal_trace_point_send(ctx, i, packet, ctx->crypto_buf, wire_size, &dest_addr[i], send_result,
                                       retransmit);
    }

    return sent;
}

/*
 * 1:1 と片方向で、次の外側パケットを送ってよくなるまで待つ。渡された再送は、待つ間も先に送る。
 * 相手のフロー制御、通信記録による抑制、送信の速さの制限は独立に働くため、すべてが送出を認めるまで繰り返す。
 * 残量は、送出を止める判定がないことを確かめた後だけに待つ。一対多で、残量を待った時間を、受信者が送出を止めた時間に
 * 数えないためである。待つ間に、相手の状態、経路、送信キューの内容が変わるため、待つたびに最初から確かめ直す。
 * 必要な残量は、後続のメッセージを詰めた後の長さで求める。先頭の 1 件だけで求めると、上限に達している間、メッセージごとに
 * 小さいパケットに分かれ、送ってよい量のうちヘッダーの占める割合が増えるためである。
 * 成功時は POTR_OK を返し、*allowance に、相手の送出上限に達するまでに送出できる DATA のパケット数を、
 * *budget に、1 つの経路へ送ってよい長さを格納する。続けられない場合は、その理由の結果コードを返す。
 * 取り出した 1 件が破棄の対象である場合は、送らない 1 件のために待つことのないよう、待つ前にその理由を返す。
 */
static int wait_sendable(potr_context *ctx, const potr_internal_send_cursor *cursor, uint32_t *allowance,
                         size_t *budget)
{
    uint64_t generation;
    int result = discard_reason(ctx, cursor->entry.peer_drop_epoch);

    *budget = SEND_BUDGET_UNLIMITED;

    if (result != POTR_OK)
    {
        return result;
    }

    if (potr_internal_send_limiter_is_enabled(&ctx->send_limiter) == 0)
    {
        *allowance = wait_flow_resume(ctx, cursor->entry.peer_drop_epoch);
        return POTR_OK;
    }

    generation = current_wake_generation(ctx);
    result = SEND_BUDGET_WAITED;

    while (result == SEND_BUDGET_WAITED)
    {
        const size_t packed_limit = potr_internal_plaintext_limit(ctx, potr_internal_send_payload_limit(ctx, NULL));
        size_t available = 0U;
        size_t packed_size;
        size_t n_paths;

        (void)send_requested_resends(ctx);
        *allowance = wait_flow_resume(ctx, cursor->entry.peer_drop_epoch);
        result = discard_reason(ctx, cursor->entry.peer_drop_epoch);
        if (result != POTR_OK)
        {
            break;
        }

        packed_size =
            potr_internal_send_queue_measure_packet(&ctx->send_queue, &cursor->entry, cursor->offset, 0, packed_limit);
        n_paths = count_data_paths(ctx);
        result = wait_send_budget(ctx, packet_wire_size(ctx, packed_size) * n_paths, &generation, &available);

        /* 送れる経路がない場合は、組み立てた後に送信の失敗として扱うため、長さを制限しない。 */
        *budget = (n_paths != 0U) ? available / n_paths : SEND_BUDGET_UNLIMITED;
    }

    return result;
}

/*
 * 1:1 と片方向で、組み立て終えたペイロードを送る残量が足りない場合に、needed [byte] を送れるようになるまでの間を 1 回待つ。
 * 待った後は、相手のフロー制御と通信記録による抑制も確かめ直す。呼び出し元は、残量をもう一度確かめる。
 * 成功時は POTR_OK、続けられない場合は、その理由の結果コードを返す。
 */
static int wait_assembled_sendable(potr_context *ctx, uint64_t epoch, size_t needed, uint64_t *generation)
{
    size_t available = 0U;
    int result = wait_send_budget(ctx, needed, generation, &available);

    if (result == SEND_BUDGET_WAITED || result == POTR_OK)
    {
        /* 送る数は、組み立てる前に相手の送出上限の範囲に収めているため、戻り値は明示的に破棄する。 */
        (void)wait_flow_resume(ctx, epoch);
        result = POTR_OK;
    }

    return result;
}

/*
 * N:1 と GROUP: entry の宛先のピアへ、次の外側パケットを送ってよくなるまで待つ。
 * 宛先が抑制中の場合は、待たずに entry を保留して PEER_ENTRY_DEFERRED を返し、ほかのピア宛てを先に送れるようにする。
 * 残量は、外側パケットを組み立てる前に待つ。組み立てた後に待つと、待つ間に宛先が抑制された場合に保留できず、
 * ほかのピア宛ての送出も止まるためである。待つたびに、渡された再送を送り、宛先の状態を最初から確かめ直す。
 * 成功時は POTR_OK を返す。*allowance、*budget、それ以外の戻り値は wait_sendable() と同じである。
 */
static int wait_peer_sendable(potr_context *ctx, const potr_internal_payload_elem *entry, uint32_t *allowance,
                              size_t *budget)
{
    uint64_t generation;
    int result = SEND_BUDGET_WAITED;

    *budget = SEND_BUDGET_UNLIMITED;

    if (potr_internal_send_limiter_is_enabled(&ctx->send_limiter) == 0)
    {
        return (defer_entry_if_blocked(ctx, entry, allowance) != 0) ? PEER_ENTRY_DEFERRED : POTR_OK;
    }

    generation = current_wake_generation(ctx);

    while (result == SEND_BUDGET_WAITED)
    {
        size_t available = 0U;
        size_t n_paths = 0U;
        size_t packet_size;

        (void)send_requested_resends(ctx);
        wait_trace_resume(ctx);

        if (defer_entry_if_blocked(ctx, entry, allowance) != 0)
        {
            return PEER_ENTRY_DEFERRED;
        }

        packet_size = measure_peer_packet(ctx, entry, &n_paths);
        result = wait_send_budget(ctx, packet_size * n_paths, &generation, &available);

        /* 宛先が切断済みの場合は、組み立てた後に送信の失敗として扱うため、長さを制限しない。 */
        *budget = (n_paths != 0U) ? available / n_paths : SEND_BUDGET_UNLIMITED;
    }

    return result;
}

/*
 * N:1 と GROUP: entry の宛先のピアへ次に送る外側パケットの、ソケットへ渡す長さを返す。*n_paths には、送る経路の数を格納する。
 * 宛先が切断済みの場合と、送れる経路がない場合は、*n_paths に 0 を格納する。
 */
static size_t measure_peer_packet(potr_context *ctx, const potr_internal_payload_elem *entry, size_t *n_paths)
{
    size_t packed_limit = 0U;
    uint8_t data_paths = 0U;
    potr_internal_peer_context *peer;

    *n_paths = 0U;
    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    peer = potr_internal_peer_find_by_id(ctx, entry->peer_id);

    if (peer != NULL && select_peer_paths(ctx, peer, &data_paths) == POTR_OK)
    {
        packed_limit = potr_internal_plaintext_limit(ctx, potr_internal_send_payload_limit(ctx, peer));
        *n_paths = count_paths(data_paths, (int)POTR_MAX_PATH);
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    if (*n_paths == 0U)
    {
        return 0U;
    }

    return packet_wire_size(ctx, potr_internal_send_queue_measure_packet(&ctx->send_queue, entry, 0U, 1, packed_limit));
}

/*
 * 送信の速さの制限で、size [byte] を送ってよいかを確かめ、足りなければ 1 回だけ待つ。
 * いま送ってよい場合は POTR_OK を返し、*available に、送ってよい長さを格納する。
 * 待った場合は SEND_BUDGET_WAITED を返す。送信キューの待機スレッドを起こす通知 (再送の要求、相手の切断、フロー制御の変化、
 * 送信キューの中断) でも待ちが終わるため、呼び出し元は、状態を確かめ直してから、もう一度呼び出す。
 * 待てない場合は、送信キューの中断の理由、停止を求められていれば POTR_ERR_CANCELED、時刻を取得できなければ POTR_ERR_IO を返す。
 * *generation には、前回の待ちまでに見た通知の番号を渡す。最初は、状態を確かめる前の current_wake_generation() の値とする。
 * 呼び出し元は、送信ウィンドウとピアのロックを保持しない。
 */
static int wait_send_budget(potr_context *ctx, size_t size, uint64_t *generation, size_t *available)
{
    cplat_monotonic_time started = {0, 0};
    cplat_monotonic_time ended = {0, 0};
    cplat_timespan waited = {0, 0};
    cplat_timespan wait = {0, 0};
    int result = check_send_budget(ctx, size, available, &wait);

    if (result != POTR_OK || cplat_timespan_is_zero(wait))
    {
        return result;
    }

    result = potr_internal_send_queue_get_failure(&ctx->send_queue);
    if (result != POTR_OK)
    {
        return result;
    }

    if (cplat_atomic_load_i32(&ctx->send_thread_running, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        return POTR_ERR_CANCELED;
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
               "sender[service_id=%" PRId64 "]: send rate limit reached, waiting to send %zu bytes",
               ctx->service.service_id, size);

    /* 時刻は、待った時間を診断出力に残すためだけに使う。取得できない場合は 0 と出力するため、戻り値は明示的に破棄する。 */
    (void)cplat_monotonic_time_now(&started);
    potr_internal_send_queue_wait_flow(&ctx->send_queue, generation, wait);
    (void)cplat_monotonic_time_now(&ended);
    (void)cplat_monotonic_time_difference(&ended, &started, &waited);

    POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
               "sender[service_id=%" PRId64 "]: waited %" PRId64 ".%09" PRId64 " s for send rate limit",
               ctx->service.service_id, waited.tv_sec, waited.tv_nsec);

    return SEND_BUDGET_WAITED;
}

/*
 * 送信キューの待機スレッドを起こす通知の、いまの番号を返す。
 * 再送の要求などの状態を確かめる前に取得しておくと、確かめてから待つまでの間の通知でも、待たずに戻れる。
 */
static uint64_t current_wake_generation(potr_context *ctx)
{
    uint64_t generation = 0U;

    potr_internal_send_queue_wait_flow(&ctx->send_queue, &generation, cplat_timespan_zero());

    return generation;
}

/*
 * 送信の速さの制限で、size [byte] を送ってよいかを確かめる。引数と *available、*wait は potr_internal_send_limiter_check() と
 * 同じである。確かめられない場合は、送ってよい量を求められなくなるため、サービスを異常終了とし、POTR_ERR_IO を返す。
 */
static int check_send_budget(potr_context *ctx, size_t size, size_t *available, cplat_timespan *wait)
{
    if (size == 0U)
    {
        /* 送れる経路がない場合である。残量が負の間も待たせず、呼び出し元に切断として扱わせる。 */
        *available = 0U;
        *wait = cplat_timespan_zero();
        return POTR_OK;
    }

    if (potr_internal_send_limiter_check(&ctx->send_limiter, size, available, wait) == POTR_OK)
    {
        return POTR_OK;
    }

    cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
    potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);

    return POTR_ERR_IO;
}

/*
 * 送信の速さの制限で、payload_lens の先頭から何個のパケットを、n_paths 個の経路のそれぞれへ送ってよいかを求める。
 * *n_packets には、送りたい数を渡し、送ってよい数を受け取る。送信の速さを制限しない場合は変えない。
 * 成功時は POTR_OK を返す。1 個も送れない場合は FLUSH_BUDGET_SHORT を返し、1 個目に必要な残量を *needed に格納する。
 * 残量を確かめられない場合は、その結果コードを返す。
 */
static int limit_packets_to_budget(potr_context *ctx, const size_t *payload_lens, size_t n_paths, size_t *n_packets,
                                   size_t *needed)
{
    cplat_timespan wait = {0, 0};
    size_t available = 0U;
    int result;

    if (potr_internal_send_limiter_is_enabled(&ctx->send_limiter) == 0)
    {
        return POTR_OK;
    }

    *needed = packet_wire_size(ctx, payload_lens[0]) * n_paths;
    result = check_send_budget(ctx, *needed, &available, &wait);

    if (result == POTR_OK && !cplat_timespan_is_zero(wait))
    {
        result = FLUSH_BUDGET_SHORT;
    }

    *n_packets = count_packets_in_budget(ctx, payload_lens, *n_packets, n_paths, available);

    return result;
}

/* n_paths 個の経路へ送る場合に、available [byte] の残量で、先頭から何個のペイロードを送れるかを返す。 */
static size_t count_packets_in_budget(const potr_context *ctx, const size_t *payload_lens, size_t n_packets,
                                      size_t n_paths, size_t available)
{
    size_t count = 0U;

    while (count < n_packets)
    {
        const size_t size = packet_wire_size(ctx, payload_lens[count]) * n_paths;

        if (size > available)
        {
            break;
        }

        available -= size;
        count++;
    }

    return count;
}

/* packed_size [byte] の平文を持つ外側パケットの、ソケットへ渡す長さを返す。共通ヘッダーと認証タグを含む。 */
static size_t packet_wire_size(const potr_context *ctx, size_t packed_size)
{
    const uint16_t limit = potr_internal_payload_limit(ctx);

    return POTR_PACKET_HEADER_WIRE_SIZE + packed_size + ((size_t)limit - potr_internal_plaintext_limit(ctx, limit));
}

/* 1:1 と片方向で、新規の DATA を送る経路の数を返す。経路を選べない場合と、送れる経路がない場合は 0 を返す。 */
static size_t count_data_paths(potr_context *ctx)
{
    potr_internal_path_group_result selection;

    if (potr_internal_path_group_select(ctx, NULL, &selection) != POTR_OK || selection.disconnected != 0U)
    {
        return 0U;
    }

    return count_paths(selection.data_paths, ctx->n_path);
}

/*
 * N:1 と GROUP: ピアへ新規の DATA を送る経路を選び、宛先が分かっていて、自局で開いている経路だけを *data_paths に格納する。
 * GROUP では、閉塞している経路を除く。
 * 成功時は POTR_OK、送れる経路がない場合は POTR_ERR_DISCONNECTED、経路を選べない場合はその結果コードを返す。
 * 呼び出し元は peers_mutex を保持する。
 */
static int select_peer_paths(potr_context *ctx, potr_internal_peer_context *peer, uint8_t *data_paths)
{
    potr_internal_path_group_result selection = {0};
    int i;

    *data_paths = 0U;

    if (is_group_type(ctx->service.type))
    {
        /* RAW GROUP は相手の全経路 (自局で開いている経路) へ送る。 */
        selection.data_paths = (uint8_t)~peer->blocked_paths;
    }
    else
    {
        const int result = potr_internal_path_group_select(ctx, peer, &selection);

        if (result != POTR_OK)
        {
            return result;
        }
    }

    for (i = 0; i < (int)POTR_MAX_PATH && selection.disconnected == 0U; i++)
    {
        if (!endpoint_is_unset(&peer->dest_addr[i]) && potr_internal_udp_path_is_open(ctx, i) != 0)
        {
            *data_paths |= (uint8_t)(selection.data_paths & (1U << i));
        }
    }

    return (*data_paths != 0U) ? POTR_OK : POTR_ERR_DISCONNECTED;
}

/* 経路 0 から n_paths - 1 までのうち、paths のビットが立っている経路の数を返す。 */
static size_t count_paths(uint8_t paths, int n_paths)
{
    size_t count = 0U;
    int i;

    for (i = 0; i < n_paths; i++)
    {
        count += ((uint32_t)paths >> i) & 1U;
    }

    return count;
}

/*
 * N:1 と GROUP: peers_mutex を取り、新規の DATA を送る宛先のピアを返す。宛先が切断済みの場合は NULL を返す。
 * どちらの場合も、peers_mutex を保持したまま戻る。
 * 宛先のピアに渡された再送が残っている間は、それを先に送る。新規の DATA を登録すると、求められた DATA が、再送する前に
 * 送信ウィンドウから外れることがあるためである。NACK は peers_mutex の下で処理されるため、本関数から戻った後に
 * peers_mutex を保持している間は、新しい再送は渡されない。
 */
static potr_internal_peer_context *lock_peer_for_data(potr_context *ctx, potr_peer_id peer_id)
{
    for (;;)
    {
        potr_internal_peer_context *peer;
        potr_internal_packet_session_hdr requester = {0};
        uint32_t resend_seq = 0U;
        int has_resend = 0;

        cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
        peer = potr_internal_peer_find_by_id(ctx, peer_id);
        if (peer != NULL)
        {
            cplat_local_lock_lock(peer->send_window_mutex, cplat_timespan_infinity());
            has_resend = potr_internal_window_send_first_resend(&peer->send_window, &resend_seq, &requester);
            cplat_local_lock_unlock(peer->send_window_mutex);
        }

        if (has_resend == 0)
        {
            return peer;
        }

        /* 再送する間に相手が解放されることがあるため、ロックを放し、再送の後にピアを探し直す。 */
        cplat_local_lock_unlock(ctx->peers_mutex);

        if (send_resends(ctx) != POTR_OK)
        {
            cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
            return NULL;
        }
    }
}

/*
 * N:1 モード専用: 記録による抑制の間、どのピア宛の DATA も送出せずに待つ。
 * 送信スレッドの終了と、サービスの継続を妨げる異常では、待たずに戻る。
 * 抑制は、トレースのスレッドの書き出しが進んだ時点か、書き出しの停滞を検出した時点で解ける。
 * どちらも送信キューの待機スレッドを起こさないため、POTR_INTERNAL_FLOW_LIMIT_RECHECK_MS [ms] ごとに確かめ直す。
 * ピアごとの遅れの積算と切断の判定は受信スレッドが行うため、待つ間も続く。渡された再送は、待つ間も送る。
 */
static void wait_trace_resume(potr_context *ctx)
{
    uint64_t generation = 0U;

    while (potr_internal_trace_recorder_holds_send(ctx->trace_recorder) != 0 &&
           cplat_atomic_load_i32(&ctx->send_thread_running, CPLAT_MEMORY_ORDER_ACQUIRE) != 0 &&
           cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) == POTR_OK)
    {
        cplat_timespan probe_wait = cplat_timespan_zero();

        /* 確かめ直す間隔は問い合わせの間隔より短いため、次に調べるまでの時間は使わず、戻り値は明示的に破棄する。 */
        (void)probe_deliveries(ctx, &probe_wait);

        if (send_requested_resends(ctx) == 0)
        {
            potr_internal_send_queue_wait_flow(&ctx->send_queue, &generation, trace_recheck_wait());
        }
    }
}

/* 記録による抑制の解除を確かめ直す間隔を返す。 */
static cplat_timespan trace_recheck_wait(void)
{
    cplat_timespan wait = {0, 0};

    (void)cplat_timespan_from_milliseconds((int64_t)POTR_INTERNAL_FLOW_LIMIT_RECHECK_MS, &wait);

    return wait;
}

/*
 * 相手から抑制の要求も送出上限も受けていないかを返す (N:1 モード以外)。受けていない場合は 1 を返す。
 * 1 を返す場合は potr_internal_flow_control_suppressed() が必ず 0 を返すため、時刻とロックの取得を省ける。
 * 片方向 UDP は、受信者の管理表に要求か送出上限が残っている可能性 (flow_request_pending) で判定する。
 * それ以外は、要求の期限が未設定で送出上限がないことで判定する。このとき、送出上限で止まった時刻も
 * 未設定へ戻す。送出上限を保持していない判定 (flow_send_limit_judge()) と同じ状態に保つためである。
 */
static int flow_control_sender_idle(potr_context *ctx)
{
    uint64_t limit_state;
    potr_internal_optional_monotonic_time request_expire_at = potr_internal_optional_monotonic_time_none();

    if (is_raw_type(ctx->service.type))
    {
        return 1;
    }

    if (type_uses_shared_destination(ctx->service.type))
    {
        if (cplat_atomic_load_i32(&ctx->flow_request_pending, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            return 0;
        }

        potr_internal_optional_monotonic_time_clear(&ctx->flow_query_next_at);
        ctx->flow_query_interval = cplat_timespan_zero();
        return 1;
    }

    if (ctx->service.type == POTR_TYPE_UNICAST)
    {
        /* 上限なしを acquire で読んだ後なら、その公開に先立つ管理表の追跡開始も見える。 */
        limit_state =
            cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE) & POTR_FLOW_SEND_LIMIT_STATE_MASK;

        if (cplat_atomic_load_i32(&ctx->flow_request_pending, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            return 0;
        }

        if (limit_state != POTR_FLOW_SEND_LIMIT_UNLIMITED && limit_state != POTR_FLOW_SEND_LIMIT_NO_PEER)
        {
            return 0;
        }

        potr_internal_optional_monotonic_time_clear(&ctx->flow_limit_stalled_at);
        potr_internal_optional_monotonic_time_clear(&ctx->flow_query_next_at);
        ctx->flow_query_interval = cplat_timespan_zero();
        return 1;
    }

    limit_state =
        cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE) & POTR_FLOW_SEND_LIMIT_STATE_MASK;
    (void)potr_internal_atomic_optional_monotonic_time_load(&ctx->flow_request_expire_at, &request_expire_at);

    if ((limit_state != POTR_FLOW_SEND_LIMIT_UNLIMITED && limit_state != POTR_FLOW_SEND_LIMIT_NO_PEER) ||
        potr_internal_optional_monotonic_time_is_set(&request_expire_at))
    {
        return 0;
    }

    potr_internal_optional_monotonic_time_clear(&ctx->flow_limit_stalled_at);
    potr_internal_optional_monotonic_time_clear(&ctx->flow_query_next_at);
    ctx->flow_query_interval = cplat_timespan_zero();

    return 1;
}

/*
 * 相手が「止める状態」(有効な抑制の要求がある、または送出上限に達している) の間と、自局の記録による抑制の間、
 * 新しい DATA の送出を待つ。
 * 相手の範囲で止まっている間は、判定の処理が問い合わせを送る。記録による抑制だけで止まっている間は、送信中の確認の
 * 問い合わせをここで送る。
 * 記録による抑制で待つ間も、相手の判定 (potr_internal_flow_control_suppressed()) を毎回行う。
 * multicast と broadcast の送信者は、前回の判定からの経過時間を、前回の判定で送出を止めていた受信者へ加算する。
 * 判定を飛ばすと、自局の記録のために止めた時間が受信者の責任になり、受信者を誤って除外するためである。
 * 取り出し済みの先頭エントリは、解除、要求の期限の経過、送出上限の更新または破棄、close の開始のいずれかの後に送出する。
 * サービス全体の閉塞または TCP の接続の終わりで、破棄の世代が epoch の先頭エントリが破棄の対象となった場合も、待つのをやめる。
 * 渡された再送は、待つ間も送る。PING、FIN などはほかのスレッドが送出するため、抑制中も継続する。
 * 戻り値は、送出上限に達するまでに送出できる DATA のパケット数である (上限がない場合は UINT32_MAX)。
 */
static uint32_t wait_flow_resume(potr_context *ctx, uint64_t epoch)
{
    uint64_t generation = 0U;
    uint32_t allowance = UINT32_MAX;
    int announced = 0;

    /* フロー制御パケットを受けておらず、記録による抑制もしていない間は、時刻とロックを取得せずに送出する。 */
    if (flow_control_sender_idle(ctx) != 0 && potr_internal_trace_recorder_is_suppressing(ctx->trace_recorder) == 0)
    {
        return UINT32_MAX;
    }

    for (;;)
    {
        cplat_monotonic_time now;
        cplat_timespan wait = {0, 0};
        int peer_suppressed;
        int trace_suppressed;

        allowance = UINT32_MAX;

        /* 時刻を取得できない場合は期限を判定できないため、抑制せずに送出する。 */
        if (cplat_monotonic_time_now(&now) != CPLAT_OK)
        {
            break;
        }

        peer_suppressed = potr_internal_flow_control_suppressed(ctx, now, &wait, &allowance);
        trace_suppressed = potr_internal_trace_recorder_holds_send(ctx->trace_recorder);

        if ((peer_suppressed == 0 && trace_suppressed == 0) ||
            cplat_atomic_load_i32(&ctx->send_thread_running, CPLAT_MEMORY_ORDER_ACQUIRE) == 0 ||
            cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) != POTR_OK ||
            discard_reason(ctx, epoch) != POTR_OK)
        {
            break;
        }

        if (announced == 0)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "sender[service_id=%" PRId64 "]: flow control suppressed DATA",
                       ctx->service.service_id);
            announced = 1;
        }

        if (trace_suppressed != 0)
        {
            cplat_timespan trace_wait = trace_recheck_wait();
            cplat_timespan probe_wait = cplat_timespan_zero();
            int order = 0;

            /* 確かめ直す間隔は問い合わせの間隔より短いため、次に調べるまでの時間は使わず、戻り値は明示的に破棄する。 */
            (void)probe_deliveries(ctx, &probe_wait);

            /* 書き出しが進んで抑制が解けた後の再開を遅らせないため、相手の判定による待ち時間より短い方で待つ。 */
            if (peer_suppressed == 0 || (cplat_timespan_compare(&trace_wait, &wait, &order) == CPLAT_OK && order < 0))
            {
                wait = trace_wait;
            }
        }

        if (send_requested_resends(ctx) == 0)
        {
            potr_internal_send_queue_wait_flow(&ctx->send_queue, &generation, wait);
        }
    }

    if (announced != 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "sender[service_id=%" PRId64 "]: flow control resumed DATA",
                   ctx->service.service_id);
    }

    return allowance;
}

static void send_thread_func(void *arg)
{
    potr_context *ctx = (potr_context *)arg;
    potr_internal_send_cursor cursor = {0};
    uint32_t allowance = UINT32_MAX;
    size_t budget = SEND_BUDGET_UNLIMITED;
    int lost_result = POTR_OK; /* 途中の断片を送れなかったメッセージの残りを捨てている間は、その失敗の結果 */

    while (cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) == POTR_OK)
    {
        packet_entry_map map = {{0}, {0}, {0}};
        size_t n_packets = 0U;
        int n_entries = 1;
        int flush_result;

        /* N:1 モード: peer_id でルーティングして送信する。抑制中のピア宛は保留し、ほかのピア宛を先に送出する。 */
        if (ctx->is_multi_peer)
        {
            potr_internal_payload_elem first;
            int pop_result = pop_peer_mode(ctx, &first);

            if (is_pop_interrupted(ctx, pop_result) != 0)
            {
                (void)send_requested_resends(ctx);
                continue;
            }

            if (pop_result != POTR_OK)
            {
                break;
            }

            /* 空の送信キューで待っていた間に記録による抑制が始まった場合は、取り出したエントリを持ったまま待つ。 */
            wait_trace_resume(ctx);

            send_packed_peer_mode(ctx, &first);
            continue;
        }

        /* 前のまとめ送りが 1 件の途中で終わった場合は、新しいエントリを取り出さずに続きを送る。 */
        if (cursor.pending == 0)
        {
            /*
             * キューからエントリを取り出す (ブロッキング)。再送を渡された場合と、問い合わせの時刻が来た場合は、
             * 取り出さずに POTR_ERR_TIMEOUT で戻る。
             */
            int pop_result = pop_entry(ctx, &cursor.entry);

            if (is_pop_interrupted(ctx, pop_result) != 0)
            {
                (void)send_requested_resends(ctx);
                continue;
            }

            if (pop_result != POTR_OK)
            {
                break;
            }

            /*
             * 分割したメッセージの途中の断片を送れなかった場合は、残りの断片も送らない。
             * 途中の断片は通番を消費せずに失われることがあり、残りを送ると、受信側が欠けたメッセージを
             * 完全なものとして受け取るためである。
             */
            if (lost_result != POTR_OK)
            {
                int skip_result = lost_result;

                if ((cursor.entry.flags & POTR_FLAG_MORE_FRAG) == 0U ||
                    (cursor.entry.flags & POTR_FLAG_CONTINUATION) == 0U)
                {
                    lost_result = POTR_OK;
                }

                if ((cursor.entry.flags & POTR_FLAG_CONTINUATION) != 0U)
                {
                    complete_entries(ctx, cursor.entry.peer_id, 1, skip_result);
                    continue;
                }
            }

            cursor.offset = 0U;
            cursor.pending = 1;
            cursor.refused = 0;
        }

        /*
         * 相手が「止める状態」の間と、送信の速さの制限の残量が足りない間は、新しい DATA を送出せずに待つ。
         * 1 件の途中でも、まとめ送りのたびに確かめる。
         */
        flush_result = wait_sendable(ctx, &cursor, &allowance, &budget);

        if (flush_result == POTR_OK)
        {
            if (waits_for_packing(ctx, &cursor) != 0)
            {
                flush_result = send_after_pack_wait(ctx, &cursor, &n_entries, &map, &n_packets);
            }
            else
            {
                flush_result = send_batch(ctx, &cursor, &n_entries, allowance, budget, &map, &n_packets);
            }
        }

        if (flush_result != POTR_OK)
        {
            if ((cursor.entry.flags & POTR_FLAG_MORE_FRAG) != 0U)
            {
                lost_result = flush_result;
            }

            /* 途中まで送った 1 件も、残りを送らずに失敗とする。 */
            cursor.pending = 0;
        }

        /*
         * 送り終えたエントリの分の inflight を減算する。送信できなかった場合は失敗を記録する。
         * 途中の 1 件は、残りを送り終えてから 1 回だけ記録する。
         */
        complete_batch(ctx, &cursor, &map, n_packets, n_entries, flush_result);
    }

    /* 異常により 1 件の途中で終えた場合は、その 1 件を失敗として記録する。 */
    if (cursor.pending != 0)
    {
        complete_entries(ctx, cursor.entry.peer_id, 1,
                         cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE));
    }

    /* 終了時に残っている保留エントリは、送出せずに破棄する。 */
    flush_deferred_entries(ctx, 1);

    cplat_atomic_store_i32(&ctx->send_thread_running, 0, CPLAT_MEMORY_ORDER_RELEASE);

    return;
}
