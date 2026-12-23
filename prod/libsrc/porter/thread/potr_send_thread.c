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

#include <porter/potr_context.h>
#include <porter/potr_peer_table.h>
#include <porter/infra/potr_send_queue.h>
#include <porter/thread/potr_send_thread.h>
#include <porter/thread/potr_health_thread.h>
#include <porter/protocol/packet.h>
#include <porter/protocol/packet_seal.h>
#include <porter/protocol/window.h>
#include <porter/infra/potr_socket_io.h>
#include <porter/trace/trace_point.h>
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
 * 受信側の重複検出は直近 256 通番の範囲で順不同の到着を受け入れ、DATA の順序は通番 (seq_num) で整列するため、
 * ずれの最大値をこの範囲内に保つ。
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

    /** 同じピア宛てのこの直後の断片を失った場合は、その理由。残りの断片を送らない。失っていなければ POTR_OK。 */
    int rest_lost_result;
} potr_internal_deferred_entry;

static int should_track_valid_data_send_time(const potr_context *ctx);
static void append_payload_elem(uint8_t *packed_buf, size_t *packed_size, const potr_internal_payload_elem *entry);
static void trace_tcp_frames(potr_context *ctx, int path_idx, const potr_packet *packets, size_t n_packets,
                             const uint8_t *wire_buf, size_t sent_size, int retransmit);
static int tcp_write_path(potr_context *ctx, int path_idx, const potr_packet *packets, size_t n_packets,
                          int retransmit);
static int tcp_write_all_paths(potr_context *ctx, const potr_packet *packets, size_t n_packets, uint8_t paths,
                               int retransmit);
static int tcp_flush_packets(potr_context *ctx, const uint8_t *payload_base, size_t payload_stride,
                             const size_t *payload_lens, size_t n_packets);
static int flush_packed(potr_context *ctx, size_t packed_size);
static int udp_flush_packets(potr_context *ctx, const uint8_t *payload_base, size_t payload_stride,
                             const size_t *payload_lens, size_t n_packets);
static int udp_send_path(potr_context *ctx, potr_internal_tx_session *session, int path_idx, const potr_packet *packets,
                         size_t n_packets, const cplat_ipv4_endpoint *endpoint, int *results);
static int udp_send_path_dest(potr_context *ctx, potr_internal_tx_session *session,
                              const potr_internal_peer_context *group_peer, int path_idx, const potr_packet *packets,
                              size_t n_packets, const cplat_ipv4_endpoint *endpoint, int *results);
static int seal_udp_packet(potr_context *ctx, potr_internal_tx_session *session,
                           const potr_internal_peer_context *group_peer, const potr_packet *packet, uint8_t *wire,
                           size_t *wire_size);
static int udp_flush_packets_peer(potr_context *ctx, potr_internal_peer_context *peer, const uint8_t *payload_base,
                                  size_t payload_stride, const size_t *payload_lens, size_t n_packets);
static int take_lost_message_result(potr_internal_peer_context *peer, uint16_t flags);
static void note_lost_fragment(potr_context *ctx, const potr_internal_payload_elem *entry, int result);
static void complete_entries(potr_context *ctx, int n_entries, int result);
static void send_packed_peer_mode(potr_context *ctx, potr_internal_payload_elem *first, uint32_t allowance);
static void pack_queued_entries(potr_context *ctx, const potr_internal_payload_elem *peer_first, uint8_t *packed_buf,
                                size_t *packed_size, int *n_dequeued);
static int send_batch(potr_context *ctx, const potr_internal_payload_elem *first, int *n_dequeued, uint32_t allowance,
                      int *ends_in_message);
static int peer_send_deferred(potr_context *ctx, potr_peer_id peer_id, int *blocked, uint32_t *allowance);
static int defer_entry_if_blocked(potr_context *ctx, const potr_internal_payload_elem *entry, uint32_t *allowance);
static void send_deferred_entry(potr_context *ctx, potr_internal_deferred_entry *node);
static void flush_deferred_entries(potr_context *ctx, int drop_all);
static int pop_peer_mode(potr_context *ctx, potr_internal_payload_elem *first);
static int flow_control_sender_idle(potr_context *ctx);
static uint32_t wait_flow_resume(potr_context *ctx);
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

    if (sent_any)
    {
        /*
         * DATA をソケットへ書き込んだ後に tcp_peer_fin_received を ACQUIRE で確認する。
         * 受信スレッドは tcp_peer_fin_received = 1 を RELEASE で設定した後に tcp_send_mutex[i] を取得して
         * FIN_ACK を書き込み、tcp_write_path() は同じ tcp_send_mutex[i] の下で DATA を書き込む。
         * このため、DATA 書き込み後の ACQUIRE 読み込みが 0 であれば、FIN_ACK はまだそのソケットへ書かれておらず、
         * 当該 DATA より後に書かれる (または書き込まれない) ことが保証される。
         */
        if (cplat_atomic_load_i32(&ctx->tcp_peer_fin_received, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            cplat_atomic_store_i32(&ctx->tcp_sent_after_peer_fin, 1, CPLAT_MEMORY_ORDER_RELEASE);
        }

        return POTR_OK;
    }

    return POTR_ERR_DISCONNECTED;
}

/*
 * TCP で、詰め済みのペイロード n_packets 個から連番の外側パケットを構築し、選択した経路へまとめて書き込む。
 * i 番目のペイロードは payload_base + i * payload_stride から始まる payload_lens[i] [byte] である。
 * 再送が必要な場合は、保持中の DATA を新しい DATA より先に 1 個ずつ送り直す。
 * どれかの path に書き込めた場合に限り、全パケットを send_window に登録して通番を進める。
 * どの path にも書き込めない場合は登録せず、次の送信で同じ通番を使う。
 * n_packets は 1 以上とし、2 以上の場合は send_batch_cap 以下とする。
 * 成功時は POTR_OK を返す。パケットを構築できない場合と、どの path にも書き込めない場合はエラー コードを返す。
 */
static int tcp_flush_packets(potr_context *ctx, const uint8_t *payload_base, size_t payload_stride,
                             const size_t *payload_lens, size_t n_packets)
{
    potr_packet packets[POTR_SEND_BATCH_MAX_PACKETS];
    potr_internal_packet_session_hdr shdr = {0};
    potr_internal_path_group_result selection;
    uint32_t seq;
    size_t i;
    int result;

    shdr.service_id = ctx->service.service_id;
    shdr.session_id = ctx->session_id;
    session_ts_to_hdr(&ctx->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    /* send_window へのアクセスを排他制御する (送信スレッド・ヘルス チェック スレッド・受信スレッドが競合)。 */
    cplat_local_lock_lock(ctx->send_window_mutex, cplat_timespan_infinity());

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

    seq = ctx->send_window.next_seq;

    for (i = 0U; i < n_packets; i++)
    {
        result = potr_internal_packet_build_packed(&packets[i], &shdr, seq + (uint32_t)i,
                                                   payload_base + i * payload_stride, payload_lens[i]);
        if (result != POTR_OK)
        {
            cplat_local_lock_unlock(ctx->send_window_mutex);
            return result;
        }
    }

    if (selection.tcp_resend)
    {
        uint32_t retained = ctx->send_window.next_seq - ctx->send_window.base_seq;
        uint32_t offset;

        /* 通番が周回しても、基底からの距離の順に送り直します。新規 DATA はこの後に書き込みます。 */
        for (offset = 0U; offset < retained; offset++)
        {
            potr_packet retained_packet;

            result =
                potr_internal_window_send_get(&ctx->send_window, ctx->send_window.base_seq + offset, &retained_packet);
            if (result == POTR_OK)
            {
                /* 保持中の DATA の送り直しであるため、通信記録には再送の印を付ける。 */
                result = tcp_write_all_paths(ctx, &retained_packet, 1U, selection.selected_paths, 1);
            }

            if (result != POTR_OK)
            {
                cplat_local_lock_unlock(ctx->send_window_mutex);
                return result;
            }
        }

        cplat_local_lock_lock(ctx->callback_mutex, cplat_timespan_infinity());

        if (ctx->path_group_state.resend_group == selection.next_group)
        {
            ctx->path_group_state.resend_group = 0U;
        }

        cplat_local_lock_unlock(ctx->callback_mutex);
    }

    result = tcp_write_all_paths(ctx, packets, n_packets, selection.selected_paths, 0);
    if (result == POTR_OK && selection.data_paths != selection.selected_paths)
    {
        /*
         * 選択したグループの経路へは書き込み済みであり、ほかのグループへの複製の失敗で送信の結果は変わらず、
         * 書き込みの失敗は tcp_write_path がトレースするため、戻り値は明示的に破棄する。
         */
        (void)tcp_write_all_paths(ctx, packets, n_packets, (uint8_t)(selection.data_paths & ~selection.selected_paths),
                                  0);
    }

    if (result == POTR_OK)
    {
        for (i = 0U; i < n_packets; i++)
        {
            /* 満杯でも最古のエントリを追い出して格納し、NULL の場合だけ失敗する契約のため、戻り値は明示的に破棄する。 */
            (void)potr_internal_window_send_push(&ctx->send_window, &packets[i]);
        }

        ctx->send_has_data = 1;
    }

    cplat_local_lock_unlock(ctx->send_window_mutex);

    return result;
}

/*
 * send_wire_buf の [POTR_PACKET_HEADER_SIZE .. POTR_PACKET_HEADER_SIZE+packed_size-1] に
 * 詰め済みのペイロードから外側コンテナーを構築して送信する。
 * seq_num を付与し、送信済み DATA を send_window に登録する。
 * send_wire_buf は平文ペイロード、crypto_buf は送出ごとの封緘先として使用する。
 * 成功時は POTR_OK を返す。パケットを構築できない場合と、TCP でどの path にも書き込めない場合は
 * エラー コードを返す。UDP の送信失敗は再送で回復するため、成功として扱う。
 */
static int flush_packed(potr_context *ctx, size_t packed_size)
{
    const uint8_t *packed_buf = ctx->send_wire_buf + POTR_PACKET_HEADER_SIZE;

    if (is_tcp_type(ctx->service.type))
    {
        return tcp_flush_packets(ctx, packed_buf, 0U, &packed_size, 1U);
    }

    return udp_flush_packets(ctx, packed_buf, 0U, &packed_size, 1U);
}

/*
 * UDP で、詰め済みのペイロード n_packets 個から連番の外側パケットを構築し、選択した経路ごとに送る。
 * i 番目のペイロードは payload_base + i * payload_stride から始まる payload_lens[i] [byte] である。
 * 経路ごとの封緘と送信は udp_send_path() が行い、1 個の場合は 1 個の送信、複数の場合は一括の送信で送る。
 * 封緘に失敗した経路には何も送らず、その結果を返して以降の経路へは送らない。
 * 最初に送る経路の封緘に失敗した場合は、送信ウィンドウに登録せず、通番も進めない。
 * 最初の経路の送出を試みた後、n_packets 個すべてを送信ウィンドウに登録する。
 * UDP の送出の失敗は再送で回復するため、送れたかどうかによらず登録する。
 * unicast_bidir と unicast_bidir_n1 で送出上限を相乗りさせる場合は、先頭の外側パケットにだけ載せ、
 * 先頭の外側パケットをどれかの経路で送れた場合に限り記録済みにする。
 * n_packets は 1 以上とし、2 以上の場合は send_batch_cap 以下とする。
 * 成功時は POTR_OK を返す。経路を選択できない場合、パケットを構築または封緘できない場合と、
 * 単調時刻を取得できない場合はエラー コードを返す。
 */
static int udp_flush_packets(potr_context *ctx, const uint8_t *payload_base, size_t payload_stride,
                             const size_t *payload_lens, size_t n_packets)
{
    potr_packet packets[POTR_SEND_BATCH_MAX_PACKETS];
    potr_internal_packet_session_hdr shdr = {0};
    potr_internal_path_group_result selection;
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

    seq = ctx->send_window.next_seq;

    for (k = 0U; k < n_packets; k++)
    {
        result = potr_internal_packet_build_packed(&packets[k], &shdr, seq + (uint32_t)k,
                                                   payload_base + k * payload_stride, payload_lens[k]);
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
    if (is_bidirectional_udp_type(ctx->service.type) &&
        ctx->flow_control != NULL)
    {
        uint32_t send_limit = 0U;

        if (potr_internal_flow_control_piggyback_limit(ctx, POTR_PEER_NA, &send_limit) != 0)
        {
            packets[0].flags |= cplat_hton16(POTR_FLAG_SEND_LIMIT);
            packets[0].ack_num = cplat_hton32(send_limit);
            piggyback_pending = 1;
        }
    }

    for (i = 0; i < ctx->n_path; i++)
    {
        int results[POTR_SEND_BATCH_MAX_PACKETS];
        int sent_any = 0;

        if ((selection.data_paths & (uint8_t)(1U << i)) == 0U)
        {
            continue;
        }

        result = udp_send_path(ctx, &ctx->tx_session, i, packets, n_packets, &ctx->dest_addr[i], results);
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
            for (k = 0U; k < n_packets; k++)
            {
                (void)potr_internal_window_send_push(&ctx->send_window, &packets[k]);
            }

            ctx->send_has_data = 1;
            window_pending = 0;
        }

        for (k = 0U; k < n_packets; k++)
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
    }

    return result;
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
    cplat_socket_datagram datagrams[POTR_SEND_BATCH_MAX_PACKETS];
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
 * 経路ごとの封緘と送信、封緘の失敗、送信ウィンドウへの登録、相乗りの規則は udp_flush_packets() と同じである。
 * 呼び出し元は peers_mutex を保持し、peer が解放されないことを保証する。
 * n_packets は 1 以上とし、2 以上の場合は send_batch_cap 以下とする。
 * 成功時は POTR_OK を返す。送れる経路がない場合と、パケットを構築または封緘できない場合はエラー コードを返す。
 * UDP の送出の失敗は、udp_flush_packets() と同じく成功として扱う。
 */
static int udp_flush_packets_peer(potr_context *ctx, potr_internal_peer_context *peer, const uint8_t *payload_base,
                                  size_t payload_stride, const size_t *payload_lens, size_t n_packets)
{
    potr_packet packets[POTR_SEND_BATCH_MAX_PACKETS];
    potr_internal_packet_session_hdr shdr = {0};
    uint32_t seq;
    size_t k;
    int result;
    int window_pending = 1;
    int piggyback_pending = 0;
    potr_internal_path_group_result selection;

    int is_group = is_group_type(ctx->service.type);
    potr_internal_tx_session *tx_session = &peer->tx_session;
    const potr_internal_peer_context *group_peer = NULL;

    shdr.service_id = ctx->service.service_id;
    shdr.member_id = ctx->self_member_id;
    shdr.session_id = peer->session_id;
    session_ts_to_hdr(&peer->session_ts, &shdr.session_tv_sec, &shdr.session_tv_nsec);

    cplat_local_lock_lock(peer->send_window_mutex, cplat_timespan_infinity());

    if (is_group)
    {
        /* GROUP は、送出番号を自局のセッションで 1 つにし、鍵は相手ごとに替える。 */
        tx_session = &ctx->tx_session;
        group_peer = peer;

        /* RAW GROUP は相手の全経路 (自局で開いている経路) へ送る。 */
        memset(&selection, 0, sizeof(selection));
        selection.data_paths = UINT8_MAX;
        selection.selected_paths = UINT8_MAX;
    }
    else
    {
        result = potr_internal_path_group_select(ctx, peer, &selection);
        if (result == POTR_OK && selection.disconnected)
        {
            result = POTR_ERR_DISCONNECTED;
        }

        if (result != POTR_OK)
        {
            cplat_local_lock_unlock(peer->send_window_mutex);
            return result;
        }
    }

    seq = peer->send_window.next_seq;

    for (k = 0U; k < n_packets; k++)
    {
        result = potr_internal_packet_build_packed(&packets[k], &shdr, seq + (uint32_t)k,
                                                   payload_base + k * payload_stride, payload_lens[k]);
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

    /* N:1 はソケットのインデックスに対応する選択グループの経路へ送信する。 */
    {
        int i;

        for (i = 0; i < (int)POTR_MAX_PATH; i++)
        {
            int results[POTR_SEND_BATCH_MAX_PACKETS];

            if ((selection.data_paths & (uint8_t)(1U << i)) == 0U || endpoint_is_unset(&peer->dest_addr[i]) ||
                potr_internal_udp_path_is_open(ctx, i) == 0)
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

/* 取り出した n_entries 個のエントリを、同じ結果で完了させる。result が POTR_OK 以外なら、送信の失敗として記録する。 */
static void complete_entries(potr_context *ctx, int n_entries, int result)
{
    int i;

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
}

/*
 * N:1 モード専用: キューからエントリを取り出してピアへパッキング送信する。
 * send_batch_cap が POTR_SEND_BATCH_MIN_PACKETS 以上の場合は、同じピア宛てに続くエントリを、1:1 と同じ組み立ての規則で
 * 最大 send_batch_cap 個の外側パケットにまとめ、1 回の一括の送信で送る。
 * 別のピア宛てのエントリが来た時点、キューが空になった時点、上限に達した時点で、集めた分を送る。
 * まとめる数は、そのピアの送出上限までに送出できる数 (allowance) を超えない。
 */
static void send_packed_peer_mode(potr_context *ctx, potr_internal_payload_elem *first, uint32_t allowance)
{
    potr_peer_id target_peer_id = first->peer_id;
    potr_internal_peer_context *peer = NULL;
    size_t payload_lens[POTR_SEND_BATCH_MAX_PACKETS];
    const uint8_t *payload_base = ctx->send_wire_buf + POTR_PACKET_HEADER_SIZE;
    size_t stride = 0U;
    size_t n_packets = 0U;
    int n_dequeued = 1;
    int is_group = is_group_type(ctx->service.type);
    uint64_t target_epoch = first->peer_drop_epoch;
    uint16_t last_flags = first->flags;
    int result = POTR_ERR_DISCONNECTED;

    /*
     * 宛先の存在だけを先に判定する。ここで得たピアのポインターは、ロック解放後に使わない。
     * 受信スレッド、ヘルス チェック スレッド、potr_peer_disconnect がピアを解放すると、
     * 同じスロットのウィンドウと mutex は破棄または別ピアへ再利用されるためである。
     */
    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());

    {
        potr_internal_peer_context *found = potr_internal_peer_find_by_id(ctx, target_peer_id);

        if (found != NULL && (!is_group || found->send_drop_epoch == target_epoch))
        {
            result = take_lost_message_result(found, first->flags);
        }
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    if (result != POTR_OK)
    {
        /* 切断済みピア宛てのエントリと、途中の断片を送れなかったメッセージの残りの断片: 破棄 */
        complete_entries(ctx, 1, result);
        return;
    }

    if (ctx->send_batch_cap >= POTR_SEND_BATCH_MIN_PACKETS)
    {
        size_t batch_cap = ctx->send_batch_cap;
        potr_internal_payload_elem cur = *first;

        if ((size_t)allowance < batch_cap)
        {
            batch_cap = (size_t)allowance;
        }

        payload_base = ctx->send_batch_plain_buf;
        stride = (size_t)ctx->global.max_payload;

        for (;;)
        {
            uint8_t *packed_buf = ctx->send_batch_plain_buf + n_packets * stride;
            size_t packed_size = 0U;
            potr_internal_payload_elem next;

            append_payload_elem(packed_buf, &packed_size, &cur);
            last_flags = cur.flags;

            if (!(cur.flags & POTR_FLAG_MORE_FRAG))
            {
                pack_queued_entries(ctx, first, packed_buf, &packed_size, &n_dequeued);
            }

            payload_lens[n_packets++] = packed_size;

            if (n_packets >= batch_cap || potr_internal_send_queue_peek(&ctx->send_queue, &next) != POTR_OK ||
                next.peer_id != target_peer_id || (is_group && next.peer_drop_epoch != target_epoch) ||
                potr_internal_send_queue_try_pop(&ctx->send_queue, &cur) != POTR_OK)
            {
                break;
            }

            n_dequeued++;
        }
    }
    else
    {
        uint8_t *packed_buf = ctx->send_wire_buf + POTR_PACKET_HEADER_SIZE;
        size_t packed_size = 0U;

        append_payload_elem(packed_buf, &packed_size, first);

        /* 同一ピア宛の追加エントリを即時パッキングする (pack_wait なし)。 */
        if (!(first->flags & POTR_FLAG_MORE_FRAG))
        {
            pack_queued_entries(ctx, first, packed_buf, &packed_size, &n_dequeued);
        }

        payload_lens[n_packets++] = packed_size;
    }

    /*
     * ピアを ID で再検索し、sendto の完了まで peers_mutex を保持する。
     * ヘルス チェック スレッドの N:1 PING 送信と同じく、ロック順は
     * peers_mutex -> peer->send_window_mutex とする。
     */
    result = POTR_ERR_DISCONNECTED;
    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    peer = potr_internal_peer_find_by_id(ctx, target_peer_id);
    if (peer != NULL)
    {
        int can_send = 1;

        if (is_group)
        {
            if (peer->send_drop_epoch != target_epoch)
            {
                can_send = 0;
            }
            else if (ctx->service.auth == POTR_AUTH_CERT)
            {
                cplat_local_lock_lock(ctx->certificate_mutex, cplat_timespan_infinity());
                can_send = peer->certificate.established;
                cplat_local_lock_unlock(ctx->certificate_mutex);
            }
        }

        if (can_send != 0)
        {
            result = udp_flush_packets_peer(ctx, peer, payload_base, stride, payload_lens, n_packets);
        }

        if (result != POTR_OK && (last_flags & POTR_FLAG_MORE_FRAG) != 0U)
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
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                   "sender[service_id=%" PRId64 "]: peer=%" PRIu64 " disconnected before flush, %d elem(s) dropped",
                   ctx->service.service_id, target_peer_id, n_dequeued);
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    complete_entries(ctx, n_dequeued, result);
}

/*
 * パッキング待ちなしで、キューの先頭から続く単体エントリ (MORE_FRAG なし) を、外側パケットの上限まで
 * packed_buf へ詰める。暗号化時は認証タグの分を空けておく。詰めたエントリ数を *n_dequeued に加算する。
 * peer_first が NULL でない場合 (N:1 と GROUP) は、peer_first と宛先のピアと破棄の世代が同じエントリだけを詰める。
 * 破棄の世代が違うエントリを混ぜると、外側パケットごと捨てるときに、捨てる対象でない DATA も失うためである。
 */
static void pack_queued_entries(potr_context *ctx, const potr_internal_payload_elem *peer_first, uint8_t *packed_buf,
                                size_t *packed_size, int *n_dequeued)
{
    potr_internal_payload_elem next;

    while (potr_internal_send_queue_peek(&ctx->send_queue, &next) == POTR_OK)
    {
        size_t elem_size;
        size_t crypto_tag_overhead;

        if (peer_first != NULL &&
            (next.peer_id != peer_first->peer_id || next.peer_drop_epoch != peer_first->peer_drop_epoch))
        {
            break;
        }

        if (next.flags & POTR_FLAG_MORE_FRAG)
        {
            break;
        }

        elem_size = POTR_PAYLOAD_ELEM_HDR_SIZE + (size_t)next.payload_size;

        if (ctx->service.encrypt_enabled)
        {
            crypto_tag_overhead = POTR_CRYPTO_TAG_SIZE;
        }
        else
        {
            crypto_tag_overhead = 0U;
        }

        if (*packed_size + elem_size > (size_t)ctx->global.max_payload - crypto_tag_overhead)
        {
            break;
        }

        if (potr_internal_send_queue_try_pop(&ctx->send_queue, &next) != POTR_OK)
        {
            break;
        }

        append_payload_elem(packed_buf, packed_size, &next);
        (*n_dequeued)++;
    }
}

/*
 * 1:1 のまとめ送り (TCP と UDP)。取り出し済みのエントリ first から始めて、キューにある後続のエントリも外側パケットに
 * 組み立て、最大 send_batch_cap 個をまとめて送る。
 * TCP は、経路ごとに 1 つのバッファーへ封緘して 1 回の送信呼び出しで書き込む (tcp_flush_packets())。
 * TCP_NODELAY の下では送信呼び出しごとにセグメントが送り出されるため、外側パケットごとに送信を呼び出すと
 * セグメント数と受信側の起床が増え、処理件数が下がる。
 * UDP は、経路ごとに外側パケットごとのデータグラムを 1 回の一括の送信で送る (udp_flush_packets())。
 * データグラムごとに送信を呼び出すと、呼び出しごとのカーネルの処理が処理件数を下げるためである。
 * 外側パケットの組み立ての規則は従来と同じである。
 * - MORE_FRAG 付きのエントリ (分割されたメッセージの途中の断片) は、1 件で 1 つの外側パケットにする。
 * - MORE_FRAG なしのエントリは、パッキング待ちなしの規則で後続の単体エントリを同じ外側パケットへ詰める。
 * 待ち時間は足さず、キューが空になった時点で集めた分を送る。分割されたメッセージの途中で次の断片がまだない
 * 場合も待たない。同じメッセージの断片は送信 API が push_mutex を保持したまま続けて登録するため、ほとんどの
 * 場合は取り出す時点でキューにそろっており、待ちを加えても処理件数は変わらないためである。
 * 残りの断片は、次の周回で同じ規則により送る。
 * 外側パケットの数は、相手から受けた送出上限までに送出できる数 (allowance) を超えない。
 * 送出上限は送出の前に 1 回だけ判定するため、まとめ送りで送出上限を超えて送り続けないようにするためである。
 * *n_dequeued には取り出したエントリ数を加算する。戻り値は tcp_flush_packets() または udp_flush_packets() の結果である。
 * *ends_in_message には、最後に取り出したエントリが、分割されたメッセージの途中の断片なら 1、それ以外は 0 を格納する。
 */
static int send_batch(potr_context *ctx, const potr_internal_payload_elem *first, int *n_dequeued, uint32_t allowance,
                      int *ends_in_message)
{
    size_t payload_lens[POTR_SEND_BATCH_MAX_PACKETS];
    size_t stride = (size_t)ctx->global.max_payload;
    size_t n_packets = 0U;
    size_t batch_cap = ctx->send_batch_cap;
    potr_internal_payload_elem cur = *first;

    if ((size_t)allowance < batch_cap)
    {
        batch_cap = (size_t)allowance;
    }

    for (;;)
    {
        uint8_t *packed_buf = ctx->send_batch_plain_buf + n_packets * stride;
        size_t packed_size = 0U;

        append_payload_elem(packed_buf, &packed_size, &cur);

        if (!(cur.flags & POTR_FLAG_MORE_FRAG))
        {
            pack_queued_entries(ctx, NULL, packed_buf, &packed_size, n_dequeued);
        }

        payload_lens[n_packets++] = packed_size;

        if (n_packets >= batch_cap || potr_internal_send_queue_try_pop(&ctx->send_queue, &cur) != POTR_OK)
        {
            break;
        }

        (*n_dequeued)++;
    }

    *ends_in_message = ((cur.flags & POTR_FLAG_MORE_FRAG) != 0U);

    if (is_tcp_type(ctx->service.type))
    {
        return tcp_flush_packets(ctx, ctx->send_batch_plain_buf, stride, payload_lens, n_packets);
    }

    return udp_flush_packets(ctx, ctx->send_batch_plain_buf, stride, payload_lens, n_packets);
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
                   "sender[service_id=%" PRId64 "]: peer=%" PRIu64
                   " failed to hold suppressed entry (out of memory)",
                   ctx->service.service_id, entry->peer_id);
        note_lost_fragment(ctx, entry, POTR_ERR_OUT_OF_MEMORY);
        potr_internal_send_queue_complete_failed(&ctx->send_queue, POTR_ERR_OUT_OF_MEMORY);
        return 1;
    }

    node->next = NULL;
    node->peer_id = entry->peer_id;
    node->flags = entry->flags;
    node->payload_size = entry->payload_size;
    node->ticket = 0U;
    node->rest_lost_result = POTR_OK;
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

/* 保留していたエントリを 1 つ送出し、結果を記録する。宛先のピアが切断済みの場合は破棄する。 */
static void send_deferred_entry(potr_context *ctx, potr_internal_deferred_entry *node)
{
    potr_internal_payload_elem entry;
    potr_internal_peer_context *peer;
    uint8_t *packed_buf = ctx->send_wire_buf + POTR_PACKET_HEADER_SIZE;
    size_t packed_size = 0;
    int result = POTR_ERR_DISCONNECTED;

    entry.peer_id = node->peer_id;
    entry.flags = node->flags;
    entry.payload_size = node->payload_size;
    entry.payload = (uint8_t *)(node + 1);
    append_payload_elem(packed_buf, &packed_size, &entry);

    cplat_local_lock_lock(ctx->peers_mutex, cplat_timespan_infinity());
    peer = potr_internal_peer_find_by_id(ctx, node->peer_id);
    if (peer != NULL)
    {
        if (peer->flow_deferred_entries > 0)
        {
            peer->flow_deferred_entries--;

            if (peer->flow_deferred_entries == 0)
            {
                potr_internal_optional_monotonic_time_clear(&peer->flow_deferred_since_at);
            }
        }

        result = take_lost_message_result(peer, node->flags);

        if (result == POTR_OK)
        {
            result = udp_flush_packets_peer(ctx, peer, packed_buf, 0U, &packed_size, 1U);

            if (result != POTR_OK && (node->flags & POTR_FLAG_MORE_FRAG) != 0U)
            {
                peer->send_lost_result = result;
            }
        }

        if (node->rest_lost_result != POTR_OK && peer->send_lost_result == POTR_OK)
        {
            peer->send_lost_result = node->rest_lost_result;
        }

        if (cplat_atomic_load_i32(&peer->tx_session.exhausted, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            thread_recv_disconnect_peer_all_paths(ctx, peer);
            potr_internal_peer_free(ctx, peer);
        }
    }

    cplat_local_lock_unlock(ctx->peers_mutex);

    potr_internal_send_queue_complete_deferred(&ctx->send_queue, node->ticket, result);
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

    while (node != NULL)
    {
        potr_internal_deferred_entry *next = node->next;
        int skip = 0;
        size_t i;

        if (drop_all == 0)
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

        if (drop_all == 0)
        {
            send_deferred_entry(ctx, node);
        }
        else
        {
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
 * N:1 モード専用: 保留中のエントリを先に送出してから、送信キューの次のエントリを取り出す。
 * 保留中のエントリが残っている間は、抑制の解除を確認し直すため、時間を区切って待つ。
 * 取り出した場合は POTR_OK、時間切れの場合は POTR_ERR_TIMEOUT、終了要求と異常の場合はその原因コードを返す。
 */
static int pop_peer_mode(potr_context *ctx, potr_internal_payload_elem *first)
{
    int result;
    cplat_timespan timeout;

    flush_deferred_entries(ctx, 0);

    if (ctx->flow_deferred_head == NULL)
    {
        return potr_internal_send_queue_pop(&ctx->send_queue, first, &ctx->send_thread_running);
    }

    (void)cplat_timespan_from_milliseconds((int64_t)POTR_INTERNAL_FLOW_LIMIT_RECHECK_MS, &timeout);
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
        if (cplat_atomic_load_i32(&ctx->flow_request_pending, CPLAT_MEMORY_ORDER_ACQUIRE) != 0)
        {
            return 0;
        }

        limit_state =
            cplat_atomic_load_u64(&ctx->flow_send_limit, CPLAT_MEMORY_ORDER_ACQUIRE) & POTR_FLOW_SEND_LIMIT_STATE_MASK;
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
 * 相手が「止める状態」(有効な抑制の要求がある、または送出上限に達している) の間、新しい DATA の送出を待つ。
 * 取り出し済みの先頭エントリは、解除、要求の期限の経過、送出上限の更新または破棄、close の開始のいずれかの後に送出する。
 * 再送、PING、FIN などはほかのスレッドが送出するため、抑制中も継続する。
 * 戻り値は、送出上限に達するまでに送出できる DATA のパケット数である (上限がない場合は UINT32_MAX)。
 */
static uint32_t wait_flow_resume(potr_context *ctx)
{
    uint64_t generation = 0U;
    uint32_t allowance = UINT32_MAX;
    int announced = 0;

    /* フロー制御パケットを受けていない間は、時刻とロックを取得せずに送出する。 */
    if (flow_control_sender_idle(ctx) != 0)
    {
        return UINT32_MAX;
    }

    for (;;)
    {
        cplat_monotonic_time now;
        cplat_timespan wait = {0, 0};

        allowance = UINT32_MAX;

        /* 時刻を取得できない場合は期限を判定できないため、抑制せずに送出する。 */
        if (cplat_monotonic_time_now(&now) != CPLAT_OK)
        {
            break;
        }

        if (potr_internal_flow_control_suppressed(ctx, now, &wait, &allowance) == 0 ||
            cplat_atomic_load_i32(&ctx->send_thread_running, CPLAT_MEMORY_ORDER_ACQUIRE) == 0 ||
            cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) != POTR_OK)
        {
            break;
        }

        if (announced == 0)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_INFO, "sender[service_id=%" PRId64 "]: flow control suppressed DATA",
                       ctx->service.service_id);
            announced = 1;
        }

        potr_internal_send_queue_wait_flow(&ctx->send_queue, &generation, wait);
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
    potr_internal_payload_elem first;
    uint32_t allowance = UINT32_MAX;
    int lost_result = POTR_OK; /* 途中の断片を送れなかったメッセージの残りを捨てている間は、その失敗の結果 */

    while (cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) == POTR_OK)
    {
        /* N:1 モード: peer_id でルーティングして送信する。抑制中のピア宛は保留し、ほかのピア宛を先に送出する。 */
        if (ctx->is_multi_peer)
        {
            int pop_result = pop_peer_mode(ctx, &first);

            if (pop_result == POTR_ERR_TIMEOUT)
            {
                continue;
            }

            if (pop_result != POTR_OK)
            {
                break;
            }

            if (defer_entry_if_blocked(ctx, &first, &allowance) == 0)
            {
                send_packed_peer_mode(ctx, &first, allowance);
            }

            continue;
        }

        /* キューからエントリを取り出す (ブロッキング)。 */
        if (potr_internal_send_queue_pop(&ctx->send_queue, &first, &ctx->send_thread_running) != POTR_OK)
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

            if ((first.flags & POTR_FLAG_MORE_FRAG) == 0U || (first.flags & POTR_FLAG_CONTINUATION) == 0U)
            {
                lost_result = POTR_OK;
            }

            if ((first.flags & POTR_FLAG_CONTINUATION) != 0U)
            {
                potr_internal_send_queue_complete_failed(&ctx->send_queue, skip_result);
                continue;
            }
        }

        /* 相手が「止める状態」の間は、新しい DATA を送出せずに待つ。 */
        allowance = wait_flow_resume(ctx);

        /* パッキングを試行する。 */
        {
            /* packed_buf は send_wire_buf のヘッダー直後領域を直接使用する (ゼロ コピー)。 */
            uint8_t *packed_buf = ctx->send_wire_buf + POTR_PACKET_HEADER_SIZE;
            size_t packed_size = 0;
            int n_dequeued = 1;
            int flush_result = POTR_OK;
            int ends_in_message = ((first.flags & POTR_FLAG_MORE_FRAG) != 0U);

            /*
             * 1:1 はまとめ送りで送る (TCP と UDP)。パッキング待ちが設定され、先頭が分割されていないメッセージの場合は、
             * 待ち合わせを含む従来の処理で送る。
             */
            if (ctx->send_batch_cap >= POTR_SEND_BATCH_MIN_PACKETS &&
                ((first.flags & POTR_FLAG_MORE_FRAG) != 0U ||
                 ctx->service.pack_wait.control != POTR_TIME_CONTROL_VALUE ||
                 cplat_timespan_is_zero(ctx->service.pack_wait.value)))
            {
                flush_result = send_batch(ctx, &first, &n_dequeued, allowance, &ends_in_message);
                goto complete_packed;
            }

            append_payload_elem(packed_buf, &packed_size, &first);

            /* MORE_FRAG エントリはパッキング不可のため、そのまま単体コンテナーとして送信する。 */
            if (!(first.flags & POTR_FLAG_MORE_FRAG))
            {
                cplat_timespan pack_wait = ctx->service.pack_wait.value;

                if (ctx->service.pack_wait.control == POTR_TIME_CONTROL_VALUE && !cplat_timespan_is_zero(pack_wait))
                {
                    /* パッキング待ちあり: タイムアウトまで追加エントリを待ち合わせる。 */
                    cplat_monotonic_time deadline;

                    if (cplat_monotonic_time_now(&deadline) != CPLAT_OK ||
                        cplat_monotonic_time_add_timespan(&deadline, &pack_wait, &deadline) != CPLAT_OK)
                    {
                        cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
                        potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
                        flush_result = POTR_ERR_IO;
                        goto complete_packed;
                    }

                    potr_internal_payload_elem next;

                    for (;;)
                    {
                        cplat_monotonic_time now;
                        cplat_timespan remaining;
                        int deadline_order = 0;

                        if (cplat_monotonic_time_now(&now) != CPLAT_OK)
                        {
                            cplat_atomic_store_i32(&ctx->fatal_error, POTR_ERR_IO, CPLAT_MEMORY_ORDER_RELEASE);
                            potr_internal_send_queue_abort(&ctx->send_queue, POTR_ERR_IO);
                            flush_result = POTR_ERR_IO;
                            goto complete_packed;
                        }

                        size_t elem_size;
                        size_t crypto_tag_overhead;

                        if (cplat_monotonic_time_compare(&now, &deadline, &deadline_order) != CPLAT_OK ||
                            deadline_order >= 0)
                        {
                            break; /* タイムアウト */
                        }

                        if (cplat_monotonic_time_difference(&deadline, &now, &remaining) != CPLAT_OK ||
                            potr_internal_send_queue_peek_timed(&ctx->send_queue, &next, remaining) != POTR_OK)
                        {
                            break; /* タイムアウト (エントリなし) */
                        }

                        if (next.flags & POTR_FLAG_MORE_FRAG)
                        {
                            break; /* MORE_FRAG はパッキング不可 */
                        }

                        elem_size = POTR_PAYLOAD_ELEM_HDR_SIZE + (size_t)next.payload_size;

                        if (ctx->service.encrypt_enabled)
                        {
                            crypto_tag_overhead = POTR_CRYPTO_TAG_SIZE;
                        }
                        else
                        {
                            crypto_tag_overhead = 0U;
                        }

                        if (packed_size + elem_size > (size_t)ctx->global.max_payload - crypto_tag_overhead)
                        {
                            break; /* 容量満杯: 即時送信してタイマー リセット */
                        }

                        if (potr_internal_send_queue_try_pop(&ctx->send_queue, &next) != POTR_OK)
                        {
                            break; /* 競合防止 (通常発生しない) */
                        }

                        append_payload_elem(packed_buf, &packed_size, &next);
                        n_dequeued++;
                    }
                }
                else
                {
                    /* パッキング待ちなし: キューにあるエントリを即時まとめる。 */
                    pack_queued_entries(ctx, NULL, packed_buf, &packed_size, &n_dequeued);
                }
            }

            /* 外側パケットを構築して送信する。 */
            flush_result = flush_packed(ctx, packed_size);

        complete_packed:
            if (flush_result != POTR_OK && ends_in_message != 0)
            {
                lost_result = flush_result;
            }

            /* デキューした全エントリ分の inflight を減算する。送信できなかった場合は失敗を記録する。 */
            complete_entries(ctx, n_dequeued, flush_result);
        }
    }

    /* 終了時に残っている保留エントリは、送出せずに破棄する。 */
    flush_deferred_entries(ctx, 1);

    cplat_atomic_store_i32(&ctx->send_thread_running, 0, CPLAT_MEMORY_ORDER_RELEASE);

    return;
}
