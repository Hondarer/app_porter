/**
 *******************************************************************************
 *  @file           thread_recv_slot.c
 *  @brief          受信状態を参照し、メッセージを結合・展開して配信します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <string.h>
#include <inttypes.h>
#include <porter/porter_const.h>
#include <porter/protocol/packet.h>
#include <porter/potr_path_event.h>
#include <porter/infra/potr_trace.h>
#include <cplat/compress/compress.h>

#include "thread_recv_session.h"
#include "thread_recv_slot.h"

static void slot_note_dropped_data(thread_recv_slot *slot, const char *reason);
static void slot_count_fragment_packet(thread_recv_slot *slot);
static void slot_report_message_too_large(thread_recv_slot *slot, size_t size);
static void slot_emit_data(thread_recv_slot *slot, const uint8_t *data, size_t size);
static void slot_recv_deliver(thread_recv_slot *slot, const uint8_t *payload, size_t payload_size, int compressed,
                              size_t packet_count);

/* Doxygen コメントは、宣言に記載 */

void thread_recv_slot_init_ctx(thread_recv_slot *slot, potr_context *ctx)
{
    slot->ctx = ctx;
    slot->peer = NULL;
    slot->peer_id = POTR_PEER_NA;
    slot->flow_overflow = 0;
    slot->packet_expanded_size = 0U;
    slot->packet_seq = 0U;
    slot->_pad_packet_seq = 0U;
    slot->packet_has_fragment = 0;
    slot->recv_window = &ctx->recv_window;
    slot->send_window = &ctx->send_window;
    slot->send_window_mutex = ctx->send_window_mutex;
    slot->session_id = &ctx->session_id;
    slot->session_ts = &ctx->session_ts;
    slot->dest_addr = ctx->dest_addr;
    slot->reject_record = &ctx->reject_record;
    slot->receive_start = &ctx->receive_start;
    slot->peer_window_size = &ctx->peer_window_size;
    slot->tx_session = &ctx->tx_session;
    slot->accepted_counter = &ctx->accepted_counter;
    slot->peer_session_id = &ctx->peer_session_id;
    slot->peer_session_ts = &ctx->peer_session_ts;
    slot->peer_session_known = &ctx->peer_session_known;
    slot->recv_gap = &ctx->recv_gap;
    slot->pending_fin = &ctx->pending_fin;
    slot->fin_target_seq = &ctx->fin_target_seq;
    slot->frag_buf = ctx->frag_buf;
    slot->frag_buf_size = &ctx->frag_buf_size;
    slot->frag_packet_count = &ctx->frag_packet_count;
    slot->frag_compressed = &ctx->frag_compressed;
    slot->frag_first_seq = &ctx->frag_first_seq;
    slot->health_alive = &ctx->health_alive;
    slot->last_recv_at = &ctx->last_recv_at;
    slot->path_last_recv_at = ctx->path_last_recv_at;
    slot->path_ping_state = ctx->path_ping_state;
    slot->remote_path_ping_state = ctx->remote_path_ping_state;
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_slot_init_peer(thread_recv_slot *slot, potr_context *ctx, potr_internal_peer_context *peer)
{
    slot->ctx = ctx;
    slot->peer = peer;
    slot->peer_id = peer->peer_id;
    slot->flow_overflow = 0;
    slot->packet_expanded_size = 0U;
    slot->packet_seq = 0U;
    slot->_pad_packet_seq = 0U;
    slot->packet_has_fragment = 0;
    slot->recv_window = &peer->recv_window;
    slot->send_window = &peer->send_window;
    slot->send_window_mutex = peer->send_window_mutex;
    slot->session_id = &peer->session_id;
    slot->session_ts = &peer->session_ts;
    slot->dest_addr = peer->dest_addr;
    slot->reject_record = &peer->reject_record;
    slot->receive_start = &peer->receive_start;
    slot->peer_window_size = &peer->peer_window_size;
    slot->tx_session = &peer->tx_session;
    slot->accepted_counter = &peer->accepted_counter;
    slot->peer_session_id = &peer->peer_session_id;
    slot->peer_session_ts = &peer->peer_session_ts;
    slot->peer_session_known = &peer->peer_session_known;
    slot->recv_gap = &peer->recv_gap;
    slot->pending_fin = &peer->pending_fin;
    slot->fin_target_seq = &peer->fin_target_seq;
    slot->frag_buf = peer->frag_buf;
    slot->frag_buf_size = &peer->frag_buf_size;
    slot->frag_packet_count = &peer->frag_packet_count;
    slot->frag_compressed = &peer->frag_compressed;
    slot->frag_first_seq = &peer->frag_first_seq;
    slot->health_alive = &peer->health_alive;
    slot->last_recv_at = &peer->last_recv_at;
    slot->path_last_recv_at = peer->path_last_recv_at;
    slot->path_ping_state = peer->path_ping_state;
    slot->remote_path_ping_state = peer->remote_path_ping_state;
}

/* Doxygen コメントは、宣言に記載 */

void thread_recv_slot_deliver_payload_elem(thread_recv_slot *slot, const potr_packet *elem)
{
    potr_context *ctx = slot->ctx;
    int is_first_element;

    /*
     * 未接続状態では DATA を破棄する。接続確立前/DISCONNECTED 後の DATA が
     * アプリに到着しないようにする。CONNECTED 発火は health_alive=1 への遷移で行う。
     */
    if (cplat_atomic_load_i32(slot->health_alive, CPLAT_MEMORY_ORDER_ACQUIRE) == 0)
    {
        POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv[service_id=%" PRId64 "]: drop DATA elem while health_alive=0",
                   ctx->service.service_id);
        slot_note_dropped_data(slot, "not_connected");

        /* 残すと、次に届く続きの断片とつながり、欠けたメッセージを完全なものとして渡す。 */
        thread_recv_slot_clear_fragments(slot);
        return;
    }

    /* 通知キューの容量を超えた後は、呼び出し元が切断するまで、後続の DATA も破棄する。 */
    if (slot->flow_overflow != 0)
    {
        return;
    }

    is_first_element = (slot->receive_start->is_first_element_checked == 0);
    slot->receive_start->is_first_element_checked = 1;

    if ((elem->flags & POTR_FLAG_CONTINUATION) != 0U)
    {
        /*
         * 先頭を受け取っていないメッセージの続きは捨てる。途中から受信を始めた場合や、欠番と切断の後に、
         * 残った末尾を 1 件のメッセージとして通知しないためである。
         * 2 つ目以降のすべての断片にこの印が付くため、「メッセージの終わりまで捨てる」状態を別に持つ必要はない。
         */
        if (*slot->frag_buf_size == 0U)
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE,
                       "recv[service_id=%" PRId64 "]: drop fragment without its first fragment (size=%u)",
                       ctx->service.service_id, (unsigned)elem->payload_size);

            /*
             * 1 対 1 の UDP では、受け取り始めた後の最初の要素が続きの場合に、渡せなかったと記録する。前の相手が
             * 先頭を受け取った後に替わった場合は、受け取り始めの番号が、確かめた番号とつながるため、相手は、
             * この記録がなければ、メッセージが失われたことに気付けない。
             * multicast と broadcast では記録しない。分割したメッセージの送信中に加わった受信者は、正常な使い方で
             * ここを通るためである。受け取り始めた後に先頭を失った場合は、失った原因の側ですでに記録している。
             */
            if (is_tcp_type(ctx->service.type) || (is_first_element != 0 && is_reliable_udp_type(ctx->service.type) &&
                                                   !type_uses_shared_destination(ctx->service.type)))
            {
                slot_note_dropped_data(slot, "first_fragment_missing");
            }

            return;
        }
    }
    else if (*slot->frag_buf_size > 0U)
    {
        /*
         * 新しいメッセージの先頭を受け取った。送信側が残りを送らなかった前のメッセージは、完成しないため捨てる。
         * 送信側が、送信の関数のエラーか未達の記録で利用者へ知らせているため、渡せなかったと記録しない。
         */
        thread_recv_slot_clear_fragments(slot);
    }

    if (elem->flags & POTR_FLAG_MORE_FRAG)
    {
        /* 中間フラグメントをバッファーに追記する。 */
        if (*slot->frag_buf_size + elem->payload_size <= ctx->global.max_message_size)
        {
            if (*slot->frag_buf_size == 0)
            {
                if (elem->flags & POTR_FLAG_COMPRESSED)
                {
                    *slot->frag_compressed = 1;
                }
                else
                {
                    *slot->frag_compressed = 0;
                }

                *slot->frag_packet_count = 0U;
                *slot->frag_first_seq = slot->packet_seq;
            }

            memcpy(slot->frag_buf + *slot->frag_buf_size, elem->payload, elem->payload_size);
            *slot->frag_buf_size += elem->payload_size;
            slot_count_fragment_packet(slot);
        }
        else
        {
            slot_report_message_too_large(slot, *slot->frag_buf_size + elem->payload_size);
            thread_recv_slot_clear_fragments(slot);
        }
    }
    else if (*slot->frag_buf_size > 0)
    {
        /* 最終フラグメントをバッファーに追記し、受信完了データをコールバックへ渡す。 */
        if (*slot->frag_buf_size + elem->payload_size <= ctx->global.max_message_size)
        {
            memcpy(slot->frag_buf + *slot->frag_buf_size, elem->payload, elem->payload_size);
            *slot->frag_buf_size += elem->payload_size;
            slot_count_fragment_packet(slot);

            if (ctx->callback != NULL)
            {
                slot_recv_deliver(slot, slot->frag_buf, *slot->frag_buf_size, *slot->frag_compressed,
                                  *slot->frag_packet_count);
            }
        }
        else
        {
            slot_report_message_too_large(slot, *slot->frag_buf_size + elem->payload_size);
        }

        thread_recv_slot_clear_fragments(slot);
    }
    else if ((elem->flags & POTR_FLAG_COMPRESSED) == 0U && elem->payload_size > ctx->global.max_message_size)
    {
        /*
         * 1 パケットで届いたメッセージも、分割したメッセージと同じ上限で捨てる。
         * 利用側が max_message_size の大きさの領域へ写す場合に、領域の外へ書き込ませないためである。
         * 圧縮したメッセージの上限は、展開後の大きさで検査する。
         */
        slot_report_message_too_large(slot, elem->payload_size);
    }
    else
    {
        /* 単一パケットのデータを直接コールバックへ渡す。 */
        if (ctx->callback != NULL)
        {
            int is_compressed;

            if (elem->flags & POTR_FLAG_COMPRESSED)
            {
                is_compressed = 1;
            }
            else
            {
                is_compressed = 0;
            }

            slot_recv_deliver(slot, elem->payload, (size_t)elem->payload_size, is_compressed, 1U);
        }
    }
}

/*
 * 受け取った DATA を通知キューへ入れずに捨てたことを記録する。reason は、診断出力に載せる理由である。
 * 通番は受信済みとして先へ進むため、この記録がなければ、相手は、すべて届いたと判断する。
 * 分割したメッセージでは、先頭の断片が載っていた番号を記録する。相手が、届いた分を多く数えないためである。
 * 結合中の断片を捨てる前に呼ぶ。TCP では、呼び出し元が tcp_recv_mutex を保持する。
 */
static void slot_note_dropped_data(thread_recv_slot *slot, const char *reason)
{
    uint32_t lost_seq = slot->packet_seq;

    if (is_tcp_type(slot->ctx->service.type))
    {
        slot->ctx->tcp_recv_data_dropped = 1;
        return;
    }

    if (*slot->frag_buf_size > 0U)
    {
        lost_seq = *slot->frag_first_seq;
    }

    thread_recv_session_note_lost_data(slot, lost_seq, reason);
}

/*
 * 結合中のメッセージの断片が届いたパケットを数える。
 * 1 つのパケットに同じメッセージの断片が複数ある場合も、1 個と数える。
 */
static void slot_count_fragment_packet(thread_recv_slot *slot)
{
    if (*slot->frag_packet_count == 0U || slot->packet_has_fragment == 0)
    {
        (*slot->frag_packet_count)++;
    }

    slot->packet_has_fragment = 1;
}

/*
 * max_message_size を超えたメッセージを捨てたことを、診断出力に残す。size は、超えたと分かった時点の長さである。
 * 続けて届いても出力があふれないよう、件数が 2 のべき乗に達したときだけ警告する。
 */
static void slot_report_message_too_large(thread_recv_slot *slot, size_t size)
{
    potr_context *ctx = slot->ctx;
    uint64_t count = cplat_atomic_fetch_add_u64(&ctx->oversized_message_count, 1U, CPLAT_MEMORY_ORDER_RELAXED) + 1U;

    slot_note_dropped_data(slot, "message_too_large");

    if ((count & (count - 1U)) != 0U)
    {
        return;
    }

    POTR_TRACE(CPLAT_TRACE_LEVEL_WARNING,
               "recv[service_id=%" PRId64 "]: peer_id=%" PRIu64
               " message too large, dropping (received=%zu max_message_size=%u"
               " count=%" PRIu64 "); check max_message_size of the receiver",
               ctx->service.service_id, slot->peer_id, size, (unsigned)ctx->global.max_message_size, count);
}

/*
 * DATA を通知キューへ登録する。通知キューの容量を超える場合は登録せず、slot->flow_overflow を 1 にする。
 */
static void slot_emit_data(thread_recv_slot *slot, const uint8_t *data, size_t size)
{
    potr_context *ctx = slot->ctx;

    if (potr_internal_flow_control_admit(ctx, slot->peer_id, *slot->peer_session_id, slot->peer_session_ts, size) !=
        POTR_OK)
    {
        slot->flow_overflow = 1;

        /*
         * UDP では、処理中のパケットの番号を、受け取った番号として知らせずに切断する。ただし、前のパケットから
         * 続くメッセージは、先頭の断片の番号をすでに知らせているため、渡せなかったと記録する。
         */
        if (is_tcp_type(ctx->service.type) || (*slot->frag_buf_size > 0U && *slot->frag_first_seq != slot->packet_seq))
        {
            slot_note_dropped_data(slot, "capacity");
        }

        return;
    }

    potr_internal_callback_emit(ctx, slot->peer_id, POTR_EVENT_DATA, data, size);

    /* 通知の領域を確保できない場合など、サービスを続けられない異常の後は、通知キューへ入れずに捨てている。 */
    if (cplat_atomic_load_i32(&ctx->fatal_error, CPLAT_MEMORY_ORDER_ACQUIRE) != POTR_OK)
    {
        slot_note_dropped_data(slot, "fatal_error");
    }
}

/* 受信データを必要に応じて展開し、コールバックへ渡す。 */
static void slot_recv_deliver(thread_recv_slot *slot, const uint8_t *payload, size_t payload_size, int compressed,
                              size_t packet_count)
{
    potr_context *ctx = slot->ctx;

    if (compressed)
    {
        size_t dec_len = ctx->compress_buf_size;

        int ret = cplat_decompress(ctx->recv_compress_buf, &dec_len, payload, payload_size);
        if (ret == CPLAT_OK)
        {
            size_t per_packet = dec_len;

            if (packet_count > 1U)
            {
                per_packet = (dec_len + packet_count - 1U) / packet_count;
            }

            slot->packet_expanded_size += per_packet;
            POTR_TRACE(CPLAT_TRACE_LEVEL_VERBOSE, "recv[service_id=%" PRId64 "]: decompress %zu -> %zu bytes",
                       ctx->service.service_id, payload_size, dec_len);
            slot_emit_data(slot, ctx->recv_compress_buf, dec_len);
        }
        else
        {
            POTR_TRACE(CPLAT_TRACE_LEVEL_ERROR,
                       "recv[service_id=%" PRId64 "]: decompress failed (src_len=%zu result=%d)",
                       ctx->service.service_id, payload_size, ret);
            slot_note_dropped_data(slot, "decompress_failed");
        }
    }
    else
    {
        if (packet_count <= 1U)
        {
            slot->packet_expanded_size += payload_size;
        }

        slot_emit_data(slot, payload, payload_size);
    }
}
