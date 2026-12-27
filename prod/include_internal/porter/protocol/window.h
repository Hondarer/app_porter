/**
 *******************************************************************************
 *  @file           window.h
 *  @brief          スライディング ウィンドウを管理する内部 API を提供します。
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

#ifndef POTR_PROTOCOL_WINDOW_H
#define POTR_PROTOCOL_WINDOW_H

#include <assert.h>
#include <stdint.h>

#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/porter_type.h>

/** 再送を待つパケットの印を持つ配列の要素数。1 要素で 64 個のパケットを表します。 */
#define POTR_INTERNAL_WINDOW_RESEND_WORDS (POTR_MAX_WINDOW_SIZE / 64U)

static_assert(POTR_INTERNAL_WINDOW_RESEND_WORDS * 64U == POTR_MAX_WINDOW_SIZE,
              "porter: POTR_MAX_WINDOW_SIZE must be a multiple of 64");

/**
 *  @brief  スライディング ウィンドウ管理構造体。
 *
 *  パケット バッファ・有効フラグ・到着経路の印・ペイロード プールは動的確保します。\n
 *  potr_internal_window_init() で確保し、potr_internal_window_dispose() で解放すること。\n
 *  再送しない通信種別の送信ウィンドウは、max_payload を 0 とし、通番だけを管理します。
 *  この場合、バッファーは確保せず、packets、valid、path_bits、payload_pool は NULL です。
 */
typedef struct potr_internal_window
{
    potr_packet *packets;  /**< パケット バッファー (動的確保。window_size 要素)。 */
    uint8_t *valid;        /**< バッファー有効フラグ配列 (動的確保。window_size バイト)。 */
    uint8_t *path_bits;    /**< 受信側: 通番ごとの到着した経路の印 (動的確保。window_size バイト)。 */
    uint8_t *payload_pool; /**< ペイロード プール (動的確保。window_size × max_payload バイト)。 */
    uint32_t base_seq;     /**< ウィンドウ先頭の通番。 */
    uint32_t next_seq;     /**< 送信側: 次に割り当てる通番。受信側: 次に期待する通番。 */
    uint16_t window_size;  /**< ウィンドウ サイズ (パケット数)。 */
    uint16_t max_payload;  /**< エントリごとのペイロード最大長 [byte]。 */
    uint16_t base_index;   /**< base_seq に対応する循環バッファー位置。 */
    uint16_t _pad;         /**< パディング (構造体サイズを 8 [byte] 境界に揃える)。 */
    uint64_t resend_bits
        [POTR_INTERNAL_WINDOW_RESEND_WORDS]; /**< 送信側: 再送を待つパケットの印。循環バッファーの位置ごとに 1 ビットです。 */
} potr_internal_window;

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          ウィンドウを初期化します。
     *  @param[in,out]  win         初期化するウィンドウ構造体へのポインター。
     *  @param[in]      initial_seq 初期通番。
     *  @param[in]      window_size ウィンドウ サイズ (パケット数)。POTR_MAX_WINDOW_SIZE 以下を指定します。
     *  @param[in]      max_payload エントリごとのペイロード最大長 [byte]。\n
     *                              0 を指定すると、送信ウィンドウとして通番だけを管理し、バッファーを確保しません。
     *  @return         成功時は POTR_OK、win が NULL の場合と window_size が最大値を超える場合は
     *                  POTR_ERR_INVALID_ARGUMENT、メモリ確保に失敗した場合は POTR_ERR_OUT_OF_MEMORY を返します。
     *
     *  サイズが既存と同一の場合は状態をリセットするのみで再確保は行いません。\n
     *  異なるサイズの場合は既存バッファーを解放して再確保します。
     */
    extern int potr_internal_window_init(potr_internal_window *win, uint32_t initial_seq, uint16_t window_size,
                                         uint16_t max_payload);

    /**
     *  @brief          ウィンドウが保持する動的確保バッファーを解放します。
     *  @param[in,out]  win  解放するウィンドウ構造体へのポインター。
     */
    extern void potr_internal_window_dispose(potr_internal_window *win);

    /**
     *  @brief          送信ウィンドウにパケットを格納します。
     *  @param[in,out]  win     送信ウィンドウ構造体へのポインター。
     *  @param[in]      packet  格納するパケットへのポインター。
     *  @return         成功時は POTR_OK、引数が NULL の場合は POTR_ERR_INVALID_ARGUMENT を返します。
     *
     *  ACK なし設計のため、満杯の場合も失敗とせず、最古エントリを evict して循環利用します。\n
     *  evict されたエントリへの NACK は REJECT で応答します。evict されたエントリの、再送を待つ印も消します。\n
     *  通番だけを管理するウィンドウでは、パケットを複製せず、通番だけを進めます。
     */
    extern int potr_internal_window_send_push(potr_internal_window *win, const potr_packet *packet);

    /**
     *  @brief          送信ウィンドウの控えと再送の印をすべて捨てます。
     *  @param[in,out]  win     送信ウィンドウ構造体へのポインター。NULL の場合は何もしません。
     *
     *  次に割り当てる通番は変えません。捨てたエントリへの NACK は REJECT で応答します。
     */
    extern void potr_internal_window_send_discard(potr_internal_window *win);

    /**
     *  @brief          送信ウィンドウが満杯かどうかを返します。
     *  @param[in]      win     送信ウィンドウ構造体へのポインター。
     *  @return         満杯の場合は 1、空きがある場合は 0 を返します。
     *                  失敗モードのない述語のため、共通結果コード (POTR_RESULT) の適用対象外です。
     */
    extern int potr_internal_window_send_full(const potr_internal_window *win);

    /**
     *  @brief          送信ウィンドウから指定通番のパケットを取得します (再送用)。
     *  @param[in]      win         送信ウィンドウ構造体へのポインター。
     *  @param[in]      seq_num     取得する通番。
     *  @param[out]     packet_out  取得したパケットを格納する構造体へのポインター。
     *  @return         成功時は POTR_OK、引数が NULL の場合は POTR_ERR_INVALID_ARGUMENT、
     *                  通番が範囲外またはエントリが存在しない場合は POTR_ERR_NOT_FOUND を返します。
     *                  通番だけを管理するウィンドウでは、常に POTR_ERR_NOT_FOUND を返します。
     */
    extern int potr_internal_window_send_get(const potr_internal_window *win, uint32_t seq_num,
                                             potr_packet *packet_out);

    /**
     *  @brief          送信ウィンドウに保持しているパケットへ、再送を待つ印を付けます。
     *  @param[in,out]  win         送信ウィンドウ構造体へのポインター。
     *  @param[in]      seq_num     印を付ける通番。
     *  @return         成功時は POTR_OK、win が NULL の場合は POTR_ERR_INVALID_ARGUMENT、
     *                  通番が範囲外またはエントリが存在しない場合は POTR_ERR_NOT_FOUND を返します。
     *                  通番だけを管理するウィンドウでは、常に POTR_ERR_NOT_FOUND を返します。
     *
     *  印は、受信スレッドが再送する通番を送信スレッドへ渡すために使います。\n
     *  印が付いているパケットへもう一度付けても、変わりません。このため、印の数は window_size を超えません。\n
     *  印は、potr_internal_window_send_clear_resend() と potr_internal_window_send_clear_all_resends()、
     *  パケットがウィンドウから外れたとき、およびウィンドウの初期化と解放で消えます。
     */
    extern int potr_internal_window_send_mark_resend(potr_internal_window *win, uint32_t seq_num);

    /**
     *  @brief          再送を待つ印が付いているかを返します。
     *  @param[in]      win         送信ウィンドウ構造体へのポインター。
     *  @param[in]      seq_num     調べる通番。
     *  @return         印が付いている場合は 1、付いていない場合と通番が範囲外の場合は 0 を返します。
     *                  失敗モードのない述語のため、共通結果コード (POTR_RESULT) の適用対象外です。
     *                  win が NULL の場合も 0 を返します。
     */
    extern int potr_internal_window_send_is_resend_marked(const potr_internal_window *win, uint32_t seq_num);

    /**
     *  @brief          再送を待つ印が付いているパケットのうち、最も古い通番を返します。
     *  @param[in]      win         送信ウィンドウ構造体へのポインター。
     *  @param[out]     seq_num_out 最も古い通番の格納先。印がない場合は変更しません。
     *  @return         印が付いているパケットがあれば 1、なければ 0 を返します。
     *                  失敗モードのない述語のため、共通結果コード (POTR_RESULT) の適用対象外です。
     *                  引数が NULL の場合も 0 を返します。
     */
    extern int potr_internal_window_send_first_resend(const potr_internal_window *win, uint32_t *seq_num_out);

    /**
     *  @brief          再送を待つ印を消します。
     *  @param[in,out]  win         送信ウィンドウ構造体へのポインター。
     *  @param[in]      seq_num     印を消す通番。範囲外の場合と、印がない場合は何もしません。
     */
    extern void potr_internal_window_send_clear_resend(potr_internal_window *win, uint32_t seq_num);

    /**
     *  @brief          再送を待つ印を、すべて消します。
     *  @param[in,out]  win         送信ウィンドウ構造体へのポインター。NULL の場合は何もしません。
     */
    extern void potr_internal_window_send_clear_all_resends(potr_internal_window *win);

    /**
     *  @brief          受信ウィンドウにパケットを格納します。
     *  @param[in,out]  win     受信ウィンドウ構造体へのポインター。
     *  @param[in]      packet  格納するパケットへのポインター。
     *  @return         成功時は POTR_OK、引数が NULL の場合とバッファーを持たないウィンドウの場合は
     *                  POTR_ERR_INVALID_ARGUMENT、通番が受信ウィンドウ外の場合は POTR_ERR_OUT_OF_WINDOW を返します。
     *
     *  通番が受信ウィンドウ内であればバッファリングします。\n
     *  追い越し (順序外到着) にも対応します。\n
     *  到着した経路の印は付けません。必要な場合は potr_internal_window_recv_mark_path() を続けて呼び出します。
     */
    extern int potr_internal_window_recv_push(potr_internal_window *win, const potr_packet *packet);

    /**
     *  @brief          受信ウィンドウに保持しているパケットへ、到着した経路の印を付けます。
     *  @param[in,out]  win         受信ウィンドウ構造体へのポインター。
     *  @param[in]      seq_num     印を付ける通番。
     *  @param[in]      path_idx    到着した経路番号 (`0` 以上 `POTR_MAX_PATH` 未満)。
     *
     *  同じ通番の複製が別の経路から届いた場合は、印を足します。\n
     *  保持していない通番と、範囲外の経路番号では何もしません。
     */
    extern void potr_internal_window_recv_mark_path(potr_internal_window *win, uint32_t seq_num, int path_idx);

    /**
     *  @brief          受信ウィンドウに保持しているパケットのうち、最も古い通番を返します。
     *  @param[in]      win         受信ウィンドウ構造体へのポインター。
     *  @param[out]     seq_num_out 最も古い通番の格納先。
     *  @return         保持しているパケットがあれば 1、なければ 0 を返します。
     *                  失敗モードのない述語のため、共通結果コード (POTR_RESULT) の適用対象外です。
     */
    extern int potr_internal_window_recv_first_held(const potr_internal_window *win, uint32_t *seq_num_out);

    /**
     *  @brief          次に期待する通番から続けて取り出せるパケットの、到着した経路の印の和を返します。
     *  @param[in]      win         受信ウィンドウ構造体へのポインター。
     *  @return         経路番号のビットを立てた印の和。取り出せるパケットがない場合は 0 を返します。
     */
    extern uint8_t potr_internal_window_recv_run_paths(const potr_internal_window *win);

    /**
     *  @brief          受信ウィンドウの基点を先の通番へ進め、手前の通番を受け取らないものとします。
     *  @param[in,out]  win         受信ウィンドウ構造体へのポインター。
     *  @param[in]      new_base_seq 進めた後の基点の通番 (次に期待する通番)。現在の基点より前の場合は何もしません。
     *
     *  new_base_seq 以降に保持しているパケットは残し、手前に保持しているパケットは破棄します。
     */
    extern void potr_internal_window_recv_skip(potr_internal_window *win, uint32_t new_base_seq);

    /**
     *  @brief          受信ウィンドウから順序整列済みパケットを取り出します。
     *  @param[in,out]  win     受信ウィンドウ構造体へのポインター。
     *  @param[out]     packet  取り出したパケットを格納する構造体へのポインター。
     *  @return         取り出せた場合は POTR_OK、引数が NULL の場合は POTR_ERR_INVALID_ARGUMENT、
     *                  次のパケットが未着の場合は POTR_ERR_EMPTY を返します。
     */
    extern int potr_internal_window_recv_pop(potr_internal_window *win, potr_packet *packet);

    /**
     *  @brief          受信ウィンドウで欠番が発生しているか確認し、NACK 番号を返します。
     *  @param[in]      win         受信ウィンドウ構造体へのポインター。
     *  @param[out]     nack_num    欠番の通番を格納するポインター。
     *  @return         欠番がある場合は 1、ない場合は 0 を返します。
     *                  失敗モードのない述語のため、共通結果コード (POTR_RESULT) の適用対象外です。
     */
    extern int potr_internal_window_recv_needs_nack(const potr_internal_window *win, uint32_t *nack_num);

    /**
     *  @brief          受信ウィンドウに指定通番のパケットが到着済みかどうかを返します。
     *  @param[in]      win     受信ウィンドウ構造体へのポインター。
     *  @param[in]      seq_num 確認する通番。
     *  @return         指定通番がウィンドウ内にあり、到着済みの場合は 1、それ以外は 0 を返します。
     *                  失敗モードのない述語のため、共通結果コード (POTR_RESULT) の適用対象外です。
     *                  win が NULL、未初期化、または解放済みの場合も 0 を返します。
     */
    extern int potr_internal_window_recv_has_packet(const potr_internal_window *win, uint32_t seq_num);

    /**
     *  @brief          受信ウィンドウを新しい基点通番でリセットします。
     *  @param[in,out]  win          受信ウィンドウ構造体へのポインター。
     *  @param[in]      new_base_seq リセット後の基点通番 (次に期待する通番)。
     *
     *  全スロットを無効化し、base_seq / next_seq を new_base_seq に設定します。\n
     *  バッファーの再確保は行いません。\n
     *  受信の状態を作り直す際に使用します。
     */
    extern void potr_internal_window_recv_reset(potr_internal_window *win, uint32_t new_base_seq);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_PROTOCOL_WINDOW_H */
