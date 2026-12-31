/**
 *******************************************************************************
 *  @file           window.c
 *  @brief          スライディング ウィンドウを管理する機能を提供します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/04
 *  @version        1.0.0
 *
 *  @copyright      Copyright (C) Tetsuo Honda. 2026. All rights reserved.
 *
 *******************************************************************************
 */

#include <cplat/base/platform.h>
#include <cplat/crt/stdlib.h>
#include <stdlib.h>
#include <string.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>

#include <porter/protocol/seqnum.h>
#include <porter/protocol/window.h>
#include <cplat/net/byteorder.h>

/** 再送を待つ印の配列の、1 要素のビット数。 */
#define RESEND_BITS_PER_WORD 64U

/**
 *  @brief          通番に対応するウィンドウ内インデックスを計算します。
 *  @param[in]      win     ウィンドウ構造体へのポインター。
 *  @param[in]      seq     インデックスを求める通番。
 *  @return         通番に対応する循環バッファー位置。
 *
 *  @details
 *  `base_seq` と `base_index` を同時に前進させることで、`uint32_t` の通番の周回時も
 *  格納時と取り出し時の対応を維持します。
 */
static uint16_t win_index(const potr_internal_window *win, uint32_t seq);

static void win_advance_base(potr_internal_window *win);
static void clear_resend_records(potr_internal_window *win);
static int send_find(const potr_internal_window *win, uint32_t seq_num, uint16_t *idx_out);
static uint64_t resend_mask(uint16_t idx);

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_init(potr_internal_window *win, uint32_t initial_seq, uint16_t window_size,
                              uint16_t max_payload)
{
    uint16_t i;

    /* 再送を待つ印の配列は固定長のため、最大値を超える大きさは受け付けない。 */
    if (win == NULL || window_size > POTR_MAX_WINDOW_SIZE)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    /* 既存バッファーがあり、サイズが一致する場合は状態リセットのみ行う。 */
    if (win->packets != NULL && win->window_size == window_size && win->max_payload == max_payload)
    {
        memset(win->valid, 0, window_size);
        memset(win->path_bits, 0, window_size);
        clear_resend_records(win);
        memset(win->resend_bits, 0, sizeof(win->resend_bits));
        win->base_seq = initial_seq;
        win->next_seq = initial_seq;
        win->base_index = 0U;
        return POTR_OK;
    }

    potr_internal_window_dispose(win);
    win->base_seq = initial_seq;
    win->next_seq = initial_seq;
    win->base_index = 0U;
    win->window_size = window_size;
    win->max_payload = max_payload;

    if (max_payload == 0U)
    {
        /* 再送しない通信種別の送信ウィンドウは、パケットの控えを持たず、通番だけを管理する。 */
        return POTR_OK;
    }

    win->packets = (potr_packet *)cplat_calloc((size_t)window_size, sizeof(potr_packet));
    win->valid = (uint8_t *)cplat_calloc((size_t)window_size, sizeof(uint8_t));
    win->path_bits = (uint8_t *)cplat_calloc((size_t)window_size, sizeof(uint8_t));
    win->payload_pool = (uint8_t *)cplat_calloc((size_t)window_size, (size_t)max_payload);

    if (win->packets == NULL || win->valid == NULL || win->path_bits == NULL || win->payload_pool == NULL)
    {
        potr_internal_window_dispose(win);
        return POTR_ERR_OUT_OF_MEMORY;
    }

    memset(win->valid, 0, (size_t)window_size);
    memset(win->path_bits, 0, (size_t)window_size);

    /* 各エントリの payload ポインターをプール スロットへ設定する。 */
    for (i = 0; i < window_size; i++)
    {
        memset(&win->packets[i], 0, sizeof(potr_packet));
        win->packets[i].payload = win->payload_pool + (size_t)i * (size_t)max_payload;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_send_init(potr_internal_window *win, uint32_t initial_seq, uint16_t window_size,
                                   uint16_t max_payload, int can_resend)
{
    const int result = potr_internal_window_init(win, initial_seq, window_size, max_payload);

    /* 控えを持たないウィンドウは再送できず、確保済みの領域は、上の初期化で消去している。 */
    if (result != POTR_OK || can_resend == 0 || win->packets == NULL || win->resend_records != NULL)
    {
        return result;
    }

    win->resend_records =
        (potr_internal_response_record *)cplat_calloc((size_t)window_size, sizeof(potr_internal_response_record));
    win->resend_requesters =
        (potr_internal_packet_session_hdr *)cplat_calloc((size_t)window_size, sizeof(potr_internal_packet_session_hdr));

    if (win->resend_records == NULL || win->resend_requesters == NULL)
    {
        potr_internal_window_dispose(win);
        return POTR_ERR_OUT_OF_MEMORY;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_window_dispose(potr_internal_window *win)
{
    if (win == NULL)
    {
        return;
    }

    cplat_free(win->packets);
    cplat_free(win->valid);
    cplat_free(win->path_bits);
    cplat_free(win->resend_records);
    cplat_free(win->resend_requesters);
    cplat_free(win->payload_pool);
    win->packets = NULL;
    win->valid = NULL;
    win->path_bits = NULL;
    win->resend_records = NULL;
    win->resend_requesters = NULL;
    win->payload_pool = NULL;
    memset(win->resend_bits, 0, sizeof(win->resend_bits));
}

/* ---------- 送信側 ---------- */

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_send_push(potr_internal_window *win, const potr_packet *packet)
{
    uint16_t idx;

    if (win == NULL || packet == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (win->packets == NULL)
    {
        /* 控えを持たないため、範囲の先頭も合わせて進め、保持するエントリがない状態を保つ。 */
        win->next_seq++;
        win->base_seq = win->next_seq;
        return POTR_OK;
    }

    /*
     * ACK なし設計のため、満杯の場合は最古エントリを evict して循環利用する。
     * evict されたエントリへの NACK は REJECT で応答する。
     */
    if (potr_internal_window_send_full(win))
    {
        idx = win_index(win, win->base_seq);
        win->valid[idx] = 0;
        win->resend_bits[idx / RESEND_BITS_PER_WORD] &= ~resend_mask(idx);
        win_advance_base(win);
    }

    idx = win_index(win, win->next_seq);

    /*
     * プール スロットへディープ コピーする
     * (packet->payload_size は NBO: potr_internal_packet_build_packed が設定)。
     */
    {
        /* プール スロット アドレスをインデックスから直接計算することで const 除去キャストを回避する。 */
        uint8_t *slot = win->payload_pool + idx * (size_t)win->max_payload;
        win->packets[idx] = *packet;      /* 構造体コピー */
        win->packets[idx].payload = slot; /* プール スロットを設定 */
        memcpy(slot, packet->payload, (size_t)cplat_ntoh16(packet->payload_size));
    }

    win->valid[idx] = 1;

    if (win->resend_records != NULL)
    {
        /* 前の通番の記録を、新しい通番の再送と取り違えないようにする。 */
        win->resend_records[idx].is_set = 0U;
    }

    win->next_seq++;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_send_full(const potr_internal_window *win)
{
    if (win == NULL)
    {
        return 1;
    }

    return (uint32_t)(win->next_seq - win->base_seq) >= (uint32_t)win->window_size;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_send_get(const potr_internal_window *win, uint32_t seq_num, potr_packet *packet_out)
{
    uint16_t idx;

    if (win == NULL || packet_out == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (send_find(win, seq_num, &idx) == 0)
    {
        return POTR_ERR_NOT_FOUND;
    }

    *packet_out = win->packets[idx];

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_send_mark_resend(potr_internal_window *win, uint32_t seq_num,
                                          const potr_internal_packet_session_hdr *requester)
{
    uint16_t idx;

    if (win == NULL || requester == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (win->resend_requesters == NULL || send_find(win, seq_num, &idx) == 0)
    {
        return POTR_ERR_NOT_FOUND;
    }

    win->resend_bits[idx / RESEND_BITS_PER_WORD] |= resend_mask(idx);
    win->resend_requesters[idx] = *requester;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_send_is_resend_marked(const potr_internal_window *win, uint32_t seq_num)
{
    uint16_t idx;

    if (win == NULL || send_find(win, seq_num, &idx) == 0)
    {
        return 0;
    }

    return (win->resend_bits[idx / RESEND_BITS_PER_WORD] & resend_mask(idx)) != 0U;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_send_first_resend(const potr_internal_window *win, uint32_t *seq_num_out,
                                           potr_internal_packet_session_hdr *requester_out)
{
    uint64_t any = 0U;
    uint32_t seq;
    size_t i;

    if (win == NULL || seq_num_out == NULL || requester_out == NULL)
    {
        return 0;
    }

    /* 送信スレッドは新しい DATA を登録するたびに確かめるため、印がない場合を先に判定する。 */
    for (i = 0U; i < POTR_INTERNAL_WINDOW_RESEND_WORDS; i++)
    {
        any |= win->resend_bits[i];
    }

    if (any == 0U)
    {
        return 0;
    }

    for (seq = win->base_seq; seq != win->next_seq; seq++)
    {
        const uint16_t idx = win_index(win, seq);

        if ((win->resend_bits[idx / RESEND_BITS_PER_WORD] & resend_mask(idx)) != 0U)
        {
            *seq_num_out = seq;
            *requester_out = win->resend_requesters[idx];
            return 1;
        }
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_window_send_clear_resend(potr_internal_window *win, uint32_t seq_num)
{
    uint16_t idx;

    if (win == NULL ||
        !potr_internal_seqnum_in_window(seq_num, win->base_seq, (uint16_t)(win->next_seq - win->base_seq)))
    {
        return;
    }

    /* パケットを取り出せない場合も印を消し、呼び出し元が同じ通番を繰り返し扱わないようにする。 */
    idx = win_index(win, seq_num);
    win->resend_bits[idx / RESEND_BITS_PER_WORD] &= ~resend_mask(idx);
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_window_send_clear_all_resends(potr_internal_window *win)
{
    if (win != NULL)
    {
        memset(win->resend_bits, 0, sizeof(win->resend_bits));
    }
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_window_send_record_resend(potr_internal_window *win, uint32_t seq_num, potr_internal_nack_sent sent,
                                             cplat_monotonic_time sent_at)
{
    uint16_t idx;

    if (win == NULL || win->resend_records == NULL || send_find(win, seq_num, &idx) == 0)
    {
        return;
    }

    potr_internal_response_record_set(&win->resend_records[idx], seq_num, sent, sent_at);
}

/* Doxygen コメントは、宣言に記載 */

const potr_internal_response_record *potr_internal_window_send_resend_record(const potr_internal_window *win,
                                                                             uint32_t seq_num)
{
    uint16_t idx;

    if (win == NULL || win->resend_records == NULL || send_find(win, seq_num, &idx) == 0 ||
        win->resend_records[idx].is_set == 0U)
    {
        return NULL;
    }

    return &win->resend_records[idx];
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_window_send_discard(potr_internal_window *win)
{
    if (win == NULL)
    {
        return;
    }

    if (win->valid != NULL)
    {
        memset(win->valid, 0, win->window_size);
        clear_resend_records(win);
    }

    memset(win->resend_bits, 0, sizeof(win->resend_bits));
    win->base_seq = win->next_seq;
    win->base_index = 0U;
}

/* ---------- 受信側 ---------- */

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_recv_push(potr_internal_window *win, const potr_packet *packet)
{
    uint16_t idx;

    if (win == NULL || win->packets == NULL || packet == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    if (!potr_internal_seqnum_in_window(packet->seq_num, win->base_seq, win->window_size))
    {
        return POTR_ERR_OUT_OF_WINDOW;
    }

    idx = win_index(win, packet->seq_num);
    if (!win->valid[idx])
    {
        /*
         * プール スロットへディープ コピーする
         * (packet->payload_size はホスト バイト オーダー: potr_internal_packet_parse が変換済み)。
         * プール スロット アドレスをインデックスから直接計算することで const 除去キャストを回避する。
         */
        uint8_t *slot = win->payload_pool + idx * (size_t)win->max_payload;
        win->packets[idx] = *packet;
        win->packets[idx].payload = slot;
        memcpy(slot, packet->payload, (size_t)packet->payload_size);
        win->valid[idx] = 1;
        win->path_bits[idx] = 0U;
    }

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_window_recv_mark_path(potr_internal_window *win, uint32_t seq_num, int path_idx)
{
    if (path_idx < 0 || path_idx >= (int)POTR_MAX_PATH || potr_internal_window_recv_has_packet(win, seq_num) == 0)
    {
        return;
    }

    win->path_bits[win_index(win, seq_num)] |= (uint8_t)(1U << path_idx);
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_recv_first_held(const potr_internal_window *win, uint32_t *seq_num_out)
{
    uint16_t i;

    if (win == NULL || seq_num_out == NULL)
    {
        return 0;
    }

    for (i = 0U; i < win->window_size; i++)
    {
        if (potr_internal_window_recv_has_packet(win, win->next_seq + i) != 0)
        {
            *seq_num_out = win->next_seq + i;
            return 1;
        }
    }

    return 0;
}

/* Doxygen コメントは、宣言に記載 */

uint8_t potr_internal_window_recv_run_paths(const potr_internal_window *win)
{
    uint8_t paths = 0U;
    uint16_t i;

    if (win == NULL)
    {
        return 0U;
    }

    for (i = 0U; i < win->window_size && potr_internal_window_recv_has_packet(win, win->next_seq + i) != 0; i++)
    {
        paths |= win->path_bits[win_index(win, win->next_seq + i)];
    }

    return paths;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_window_recv_skip(potr_internal_window *win, uint32_t new_base_seq)
{
    if (win == NULL || win->valid == NULL || (int32_t)(new_base_seq - win->next_seq) <= 0)
    {
        return;
    }

    if ((uint32_t)(new_base_seq - win->next_seq) >= (uint32_t)win->window_size)
    {
        potr_internal_window_recv_reset(win, new_base_seq);
        return;
    }

    while (win->next_seq != new_base_seq)
    {
        win->valid[win_index(win, win->next_seq)] = 0;
        win_advance_base(win);
        win->next_seq++;
    }
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_recv_pop(potr_internal_window *win, potr_packet *packet)
{
    uint16_t idx;

    if (win == NULL || packet == NULL)
    {
        return POTR_ERR_INVALID_ARGUMENT;
    }

    idx = win_index(win, win->next_seq);
    if (!win->valid[idx])
    {
        return POTR_ERR_EMPTY;
    }

    *packet = win->packets[idx];
    win->valid[idx] = 0;
    win_advance_base(win);
    win->next_seq++;

    return POTR_OK;
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_recv_needs_nack(const potr_internal_window *win, uint32_t *nack_num)
{
    uint16_t i;
    uint16_t idx;

    if (win == NULL || nack_num == NULL)
    {
        return 0;
    }

    idx = win_index(win, win->next_seq);
    if (win->valid[idx])
    {
        return 0; /* next_seq が既着 = 欠番なし */
    }

    /* next_seq が未着のとき、ウィンドウ内に先行して到着したパケットがあれば欠番とする。 */
    for (i = 1U; i < win->window_size; i++)
    {
        uint16_t look_idx = win_index(win, win->next_seq + i);
        if (win->valid[look_idx])
        {
            *nack_num = win->next_seq;
            return 1;
        }
    }

    return 0; /* ウィンドウが空 = 欠番なし */
}

/* Doxygen コメントは、宣言に記載 */

int potr_internal_window_recv_has_packet(const potr_internal_window *win, uint32_t seq_num)
{
    uint16_t idx;

    if (win == NULL || win->valid == NULL || win->window_size == 0U ||
        !potr_internal_seqnum_in_window(seq_num, win->base_seq, win->window_size))
    {
        return 0;
    }

    idx = win_index(win, seq_num);

    return win->valid[idx] != 0;
}

/* Doxygen コメントは、宣言に記載 */

void potr_internal_window_recv_reset(potr_internal_window *win, uint32_t new_base_seq)
{
    if (win == NULL || win->valid == NULL)
    {
        return;
    }

    memset(win->valid, 0, (size_t)win->window_size);
    win->base_seq = new_base_seq;
    win->next_seq = new_base_seq;
    win->base_index = 0U;
}

/* Doxygen コメントは、宣言に記載 */

static uint16_t win_index(const potr_internal_window *win, uint32_t seq)
{
    uint32_t distance = (uint32_t)(seq - win->base_seq);
    return (uint16_t)(((uint32_t)win->base_index + distance) % (uint32_t)win->window_size);
}

/* ウィンドウの基底通番と循環バッファー上の基底位置を 1 つ進める。 */
static void win_advance_base(potr_internal_window *win)
{
    win->base_seq++;
    win->base_index = (uint16_t)(((uint32_t)win->base_index + 1U) % (uint32_t)win->window_size);
}

/* 再送の記録をすべて消す。再送の記録を持たないウィンドウでは何もしない。 */
static void clear_resend_records(potr_internal_window *win)
{
    if (win->resend_records != NULL)
    {
        memset(win->resend_records, 0, (size_t)win->window_size * sizeof(win->resend_records[0]));
    }
}

/*
 * 送信ウィンドウに保持しているパケットの、循環バッファー上の位置を求める。
 * 保持している場合は 1、範囲外または保持していない場合は 0 を返す。
 */
static int send_find(const potr_internal_window *win, uint32_t seq_num, uint16_t *idx_out)
{
    uint16_t idx;

    if (!potr_internal_seqnum_in_window(seq_num, win->base_seq, (uint16_t)(win->next_seq - win->base_seq)))
    {
        return 0;
    }

    idx = win_index(win, seq_num);
    if (!win->valid[idx])
    {
        return 0;
    }

    *idx_out = idx;

    return 1;
}

/* 循環バッファー上の位置に対応する、再送を待つ印のビットを返す。配列の要素は idx / RESEND_BITS_PER_WORD である。 */
static uint64_t resend_mask(uint16_t idx)
{
    return UINT64_C(1) << (idx % RESEND_BITS_PER_WORD);
}
