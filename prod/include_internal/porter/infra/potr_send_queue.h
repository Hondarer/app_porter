/**
 *******************************************************************************
 *  @file           potr_send_queue.h
 *  @brief          非同期送信キューの型と操作関数を定義します。
 *  @author         Tetsuo Honda
 *  @date           2026/03/08
 *  @version        1.0.0
 *
 *  potr_service_send が使用するスレッド セーフな送信キューです。\n
 *  ペイロード エレメントをリング バッファーに積み、送信スレッドが順に
 *  sendto で送出します。\n
 *  同一ハンドルへの並行送信では、1 メッセージ分の断片の登録を
 *  potr_internal_send_queue_lock_push() と potr_internal_send_queue_unlock_push() で直列化し、
 *  断片が他のメッセージの断片と交互に並ばないようにします。\n
 *  登録したエントリには登録順の番号 (チケット) を付けます。送信スレッドは 1 本で、
 *  取り出した順に完了させるため、完了済み件数が番号以上になれば、その番号までの全エントリが送信済みです。\n
 *  ブロッキング送信は、登録の前に potr_internal_send_queue_waiter_begin() で待機を登録し、
 *  potr_internal_send_queue_waiter_wait() で自分の最後の断片の番号まで待ち、
 *  potr_internal_send_queue_waiter_end() で自分の断片の最初の失敗を受け取ります。\n
 *  再送は、送信キューに登録しません。受信スレッドは、再送する通番を送信ウィンドウに記録し、
 *  potr_internal_send_queue_request_resend() で送信スレッドを起こします。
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

#ifndef POTR_SEND_QUEUE_H
#define POTR_SEND_QUEUE_H

#include <stddef.h>

#include <cplat/base/platform.h>
#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/timespan.h>
#include <cplat/sync/atomic.h>
#include <cplat/sync/sync.h>
#include <porter/porter_result.h>
#include <porter/porter_const.h>
#include <porter/porter_type.h>

/**
 *  @brief  送信キューの 1 エントリ。ペイロード エレメント 1 個分のデータを保持します。
 *
 *  外側パケットの構築 (seq_num 付与・potr_internal_window_send_push・sendto) は送信スレッドが行います。\n
 *  本エントリはペイロード エレメントのデータのみを保持し、再送バッファーには登録しない。\n
 *  payload はキュー初期化時に確保したプール スロットを指す。\n
 *  N:1 モードでは peer_id が送信先ピアを示します。1:1 モードでは 0。
 */
typedef struct potr_internal_payload_elem
{
    potr_peer_id peer_id; /**< 送信先ピア識別子 (N:1 モード用。1:1 モードでは 0)。 */
    uint64_t
        peer_drop_epoch; /**< 未送信データの破棄を検出する世代番号。GROUP ではピアの世代、ほかの種別ではキューの世代 (drop_epoch) です。TCP では、登録したときの接続を表します。 */
    uint16_t flags;      /**< ペイロード エレメント フラグ (MORE_FRAG, COMPRESSED, CONTINUATION)。 */
    uint16_t payload_size; /**< ペイロード長 [byte]。 */
    uint8_t is_blocking;   /**< 送信の結果を待つ送信のエントリか (1: 待つ、0: 待たない)。TCP の完了の記録に使います。 */
    uint8_t _pad_payload[3]; /**< 8 [byte] アラインメント用の明示パディングです。 */
    uint8_t *payload;        /**< ペイロード データへのポインター (プール スロット内を指す)。 */
} potr_internal_payload_elem;

/**
 *  @brief  ブロッキング送信が、自身のメッセージの送信結果を受け取るための受け皿。
 *
 *  送信 API の呼び出し元が自身のスタックに置き、potr_internal_send_queue_waiter_begin() から
 *  potr_internal_send_queue_waiter_end() までの間だけ送信キューに登録します。\n
 *  送信スレッドは、完了したエントリの番号を範囲に含む受け皿だけに結果を書きます。
 *  並行する送信の失敗を、自身の失敗と取り違えないためです。\n
 *  メンバーは、登録中は送信キューの mutex で保護します。
 */
typedef struct potr_internal_send_waiter
{
    struct potr_internal_send_waiter *next; /**< 次に登録した受け皿。 */
    uint64_t first_ticket;                  /**< 自身のメッセージの最初のエントリの番号。 */
    uint64_t last_ticket;                   /**< 自身のメッセージの最後のエントリの番号。 */
    size_t deferred_entries;                /**< 自身のエントリのうち、送出を保留されている数。 */
    int result;                             /**< 最初に失敗したエントリの結果コード。失敗がなければ POTR_OK。 */
    int is_discarded; /**< potr_internal_send_queue_discard() で、完了を待たずに結果が決まったか (1: 決まった)。 */
} potr_internal_send_waiter;

/**
 *  @brief  非同期送信キュー。
 *
 *  リング バッファーとミューテックス・条件変数により、
 *  potr_service_send 呼び出し元スレッドと送信スレッドの間でスレッド セーフに
 *  ペイロード エレメント (メッセージのフラグメント) を受け渡します。\n
 *  - count: キュー内エントリ数\n
 *  - inflight: 送信スレッドが sendto 実行中のエントリ数\n
 *  - count + inflight <= depth が常に保証される (ペイロード プール スロット衝突を防止)\n
 *  - not_full 条件変数: count + inflight < depth になったことを通知 (push_wait が待機)\n
 *  - drained 条件変数: count == 0 かつ inflight == 0 で、再送の要求も残っていないことを通知
 *    (close の送信完了待ちが待機)\n
 *  - progress 条件変数: completed_seq の増加と、保留したエントリの完了を通知 (ブロッキング送信が待機)
 */
typedef struct potr_internal_send_queue
{
    potr_internal_payload_elem *entries; /**< ペイロード エレメント バッファー (動的確保。depth 要素)。 */
    uint8_t *payload_pool;               /**< ペイロード プール (動的確保。depth × max_payload バイト)。 */
    potr_internal_send_waiter *waiters;  /**< 登録中の受け皿の一覧。mutex で保護します。 */
    size_t depth;                        /**< キュー容量 (エントリ数)。 */
    size_t head;                         /**< 読み出し位置 (送信スレッドが使用)。 */
    size_t tail;                         /**< 書き込み位置 (potr_service_send 呼び出し元が使用)。 */
    size_t count;                        /**< キュー内エントリ数。 */
    size_t inflight;                     /**< sendto 実行中エントリ数。 */
    uint64_t pushed_seq;                 /**< 登録済みエントリ数。登録順の番号の最大値。mutex で保護します。 */
    uint64_t completed_seq;              /**< 完了済みエントリ数。mutex で保護します。 */
    uint64_t
        drop_epoch; /**< GROUP を除く種別で、未送信データを破棄した回数。TCP では、接続の終わりも数えます。mutex で保護します。 */
    uint64_t
        discard_epoch; /**< potr_internal_send_queue_discard() で最後に破棄したときの drop_epoch。mutex で保護します。 */
    uint64_t
        aborted_count; /**< 待機中断理由の設定後に送信できずに完了した、待ち合わせを指定しない送信のメッセージ数。mutex で保護します。 */
    int failure;          /**< 永続する待機中断理由。mutex で保護します。 */
    int resend_requested; /**< 送信スレッドがまだ受け取っていない、再送の要求があるか (1: ある)。mutex で保護します。 */
    int resend_active;  /**< 送信スレッドが、受け取った再送の要求を処理しているか (1: している)。mutex で保護します。 */
    int discard_result; /**< potr_internal_send_queue_discard() で最後に破棄した理由の結果コード。mutex で保護します。 */
    cplat_local_lock *mutex;      /**< 排他制御。 */
    cplat_local_lock *push_mutex; /**< 1 メッセージ分の登録を直列化する。mutex より先に取得します。 */
    cplat_condvar *not_empty;     /**< count > 0 になったことと、再送の要求を通知する条件変数。 */
    cplat_condvar *not_full;      /**< count + inflight < depth になったことを通知する条件変数。 */
    cplat_condvar *drained;       /**< 送信するものが残っていないことを通知する条件変数。 */
    cplat_condvar *progress;      /**< completed_seq の増加と、保留したエントリの完了を通知する条件変数。 */
    cplat_condvar *flow_changed;  /**< フロー制御の抑制の状態が変わった可能性と、再送の要求を通知する条件変数。 */
    uint64_t flow_generation;     /**< flow_changed の通知回数。待機前の通知の取りこぼしを防ぐ。mutex で保護します。 */
} potr_internal_send_queue;

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

    /**
     *  @brief          送信キューを初期化します。
     *  @param[in,out]  q           送信キュー。entries・payload_pool を動的確保して設定します。
     *  @param[in]      depth       キュー容量 (エントリ数)。
     *  @param[in]      max_payload ペイロード最大長 [byte]。
     *  @return         成功時は POTR_OK、メモリ確保失敗時は POTR_ERR_OUT_OF_MEMORY、
     *                  同期資源生成失敗時は POTR_ERR_UNKNOWN を返します。
     *  @note           失敗時は生成済み資源を回収します。成功時の資源はキューが所有します。
     */
    extern int potr_internal_send_queue_init(potr_internal_send_queue *q, size_t depth, uint16_t max_payload);

    /**
     *  @brief          送信キューのリソースを解放します。
     *  @note           使用する全スレッドの終了待ち後に呼びます。部分初期化を許可し、所有ポインターを NULL へ戻します。
     *  @param[in,out]  q   解放する送信キュー。
     */
    extern void potr_internal_send_queue_dispose(potr_internal_send_queue *q);

    /**
     *  @brief          ペイロード エレメントをキューに追加します。
     *
     *  キューが満杯の場合は待機せず即時 POTR_ERR_FULL を返します。
     *
     *  @param[in,out]  q           送信キュー。
     *  @param[in]      peer_id     送信先ピア識別子 (1:1 モードでは POTR_PEER_NA を指定)。
     *  @param[in]      flags       ペイロード エレメント フラグ。
     *  @param[in]      payload     送信ペイロード データへのポインター。
     *  @param[in]      payload_size 送信ペイロード長 [byte]。
     *  @return         成功時は POTR_OK、満杯時は POTR_ERR_FULL、
     *                  待機中断理由が設定されている場合は (満杯かどうかによらず) その原因コードを返します。
     */
    extern int potr_internal_send_queue_push(potr_internal_send_queue *q, potr_peer_id peer_id, uint16_t flags,
                                             const void *payload, uint16_t payload_size);

    /**
     *  @brief          破棄の世代を指定して、ペイロード エレメントをキューに追加します。
     *
     *  接続を確かめる前に取得した世代を付けることで、確かめてから登録するまでに接続が切れたデータを、
     *  次の接続で送らないようにします。\n
     *  キューが満杯の場合は待機せず即時 POTR_ERR_FULL を返します。
     *
     *  @param[in,out]  q           送信キュー。
     *  @param[in]      peer_id     送信先ピア識別子 (1:1 モードでは POTR_PEER_NA を指定)。
     *  @param[in]      drop_epoch  potr_internal_send_queue_drop_epoch() で取得した破棄の世代。
     *  @param[in]      flags       ペイロード エレメント フラグ。
     *  @param[in]      payload     送信ペイロード データへのポインター。
     *  @param[in]      payload_size 送信ペイロード長 [byte]。
     *  @return         potr_internal_send_queue_push() と同じです。
     */
    extern int potr_internal_send_queue_push_epoch(potr_internal_send_queue *q, potr_peer_id peer_id,
                                                   uint64_t drop_epoch, uint16_t flags, const void *payload,
                                                   uint16_t payload_size);

    /**
     *  @brief          指定した数のエントリを登録できる空きがあるかを確認します。
     *
     *  1 メッセージ分の断片を、一部だけ登録することなく登録するために使います。\n
     *  呼び出し元は potr_internal_send_queue_lock_push() で登録用ロックを保持すること。
     *  保持中は他の登録元が空きを減らさないため、確認した数の
     *  potr_internal_send_queue_push() は満杯で失敗しません。
     *
     *  @param[in,out]  q           送信キュー。
     *  @param[in]      entries     登録するエントリ数。
     *  @return         空きがある場合は POTR_OK、不足する場合は POTR_ERR_FULL、
     *                  待機中断理由が設定されている場合はその原因コードを返します。
     */
    extern int potr_internal_send_queue_check_space(potr_internal_send_queue *q, size_t entries);

    /**
     *  @brief          ペイロード エレメントをキューに追加する (空き待機あり)。
     *
     *  キューが満杯の場合は空きが生じるまで待機します。
     *
     *  @param[in,out]  q           送信キュー。
     *  @param[in]      peer_id     送信先ピア識別子 (1:1 モードでは POTR_PEER_NA を指定)。
     *  @param[in]      flags       ペイロード エレメント フラグ。
     *  @param[in]      payload     送信ペイロード データへのポインター。
     *  @param[in]      payload_size 送信ペイロード長 [byte]。
     *  @param[in]      running     実行フラグへのポインター。取得順序で読み、0 になると待機を中断します。
     *  @return         成功時は POTR_OK、running が 0 になった場合は POTR_ERR_CANCELED。
     */
    extern int potr_internal_send_queue_push_wait(potr_internal_send_queue *q, potr_peer_id peer_id, uint16_t flags,
                                                  const void *payload, uint16_t payload_size,
                                                  cplat_atomic_i32 *running);

    /**
     *  @brief          破棄の世代を指定して、ペイロード エレメントをキューに追加します (空き待機あり)。
     *  @param[in,out]  q               送信キュー。
     *  @param[in]      peer_id         送信先ピア識別子。
     *  @param[in]      peer_drop_epoch 破棄の世代。GROUP では、登録時のピアの send_drop_epoch を指定します。
     *                                  TCP では、potr_internal_send_queue_drop_epoch() で取得した値を指定します。
     *  @param[in]      flags           ペイロード エレメント フラグ。
     *  @param[in]      payload         送信ペイロード データへのポインター。
     *  @param[in]      payload_size    送信ペイロード長 [byte]。
     *  @param[in]      running         実行フラグへのポインター。
     *  @return         成功時は POTR_OK、running が 0 になった場合は POTR_ERR_CANCELED。
     */
    extern int potr_internal_send_queue_push_wait_epoch(potr_internal_send_queue *q, potr_peer_id peer_id,
                                                        uint64_t peer_drop_epoch, uint16_t flags, const void *payload,
                                                        uint16_t payload_size, cplat_atomic_i32 *running);

    /**
     *  @brief          先頭エントリを取り出して inflight に移行する (ブロッキング)。
     *
     *  キューが空の場合は not_empty 条件変数を待機します。\n
     *  再送の要求がある間は、エントリがあっても取り出さず、待機もしません。再送を新しい DATA より先に送るためです。\n
     *  再送の要求と待機中断理由を区別するには、potr_internal_send_queue_get_failure() で待機中断理由を確かめてください。
     *
     *  @param[in,out]  q        送信キュー。
     *  @param[out]     item_out 取り出したエントリの書き戻し先。
     *  @param[in]      running  実行フラグへのポインター。取得順序で読み、0 になると待機を中断します。
     *  @return         成功時は POTR_OK、再送の要求がある場合は POTR_ERR_TIMEOUT、
     *                  running が 0 になった場合は POTR_ERR_CANCELED、
     *                  待機中断理由が設定されている場合はその原因コードを返します。
     */
    extern int potr_internal_send_queue_pop(potr_internal_send_queue *q, potr_internal_payload_elem *item_out,
                                            cplat_atomic_i32 *running);

    /**
     *  @brief          先頭エントリを参照する (inflight へは移行しない)。
     *
     *  キューが空の場合は即時 POTR_ERR_EMPTY を返します。
     *
     *  @param[in,out]  q        送信キュー (mutex ロック・ロック解除を行う)。
     *  @param[out]     item_out 先頭エントリの書き戻し先。
     *  @return         成功時は POTR_OK、空の場合は POTR_ERR_EMPTY。
     */
    extern int potr_internal_send_queue_peek(potr_internal_send_queue *q, potr_internal_payload_elem *item_out);

    /**
     *  @brief          先頭エントリを参照する (タイムアウトあり)。
     *
     *  キューが空の場合は timeout まで待機します。再送の要求がある場合は、待機しません。
     *
     *  @param[in,out]  q           送信キュー。
     *  @param[out]     item_out    先頭エントリの書き戻し先。
     *  @param[in]      timeout  待機タイムアウト。
     *  @return         成功時は POTR_OK、timeout 以内にエントリが到着しなかった場合と、
     *                  エントリが到着する前に再送を要求された場合は POTR_ERR_TIMEOUT。
     */
    extern int potr_internal_send_queue_peek_timed(potr_internal_send_queue *q, potr_internal_payload_elem *item_out,
                                                   cplat_timespan timeout);

    /**
     *  @brief          先頭エントリを取り出して inflight に移行する (非ブロッキング)。
     *
     *  キューが空の場合は即時 POTR_ERR_EMPTY を返します。
     *
     *  @param[in,out]  q        送信キュー。
     *  @param[out]     item_out 取り出したエントリの書き戻し先。
     *  @return         成功時は POTR_OK、空の場合は POTR_ERR_EMPTY。
     */
    extern int potr_internal_send_queue_try_pop(potr_internal_send_queue *q, potr_internal_payload_elem *item_out);

    /**
     *  @brief          inflight エントリを 1 つ完了としてマークします。
     *
     *  inflight をデクリメントし、送信するものが残っていなければ drained を broadcast します。\n
     *  completed_seq をインクリメントし、progress を broadcast します。\n
     *  push_wait で待機中のスレッドを起床させるため not_full もシグナルします。\n
     *  送信スレッドは、取り出した順に本関数を呼び出してください。
     *
     *  @param[in,out]  q   送信キュー。
     */
    extern void potr_internal_send_queue_complete(potr_internal_send_queue *q);

    /**
     *  @brief          送信できなかった inflight エントリを 1 つ完了としてマークします。
     *
     *  potr_internal_send_queue_complete() と同じく完了数を進め、待機中のスレッドを起床させます。\n
     *  あわせて、完了したエントリの番号を範囲に含む受け皿があれば、@p error を送信の結果として記録します。\n
     *  受け皿が結果を記録済みの場合は変更しません。メッセージの結果は、最初に失敗したエントリの結果です。
     *
     *  @param[in,out]  q       送信キュー。
     *  @param[in]      error   送信できなかった理由の結果コード。POTR_OK 以外を指定します。
     */
    extern void potr_internal_send_queue_complete_failed(potr_internal_send_queue *q, int error);

    /**
     *  @brief          送信スレッドが次に完了させるエントリについて、送信の結果を利用側へどう知らせるかを調べます。
     *
     *  TCP の送信スレッドが、届いたことを確かめる対象のデータを、完了させる直前に記録するために使います。
     *  UDP の送信スレッドは、送れずに捨てるデータを、未達として記録するために使います。\n
     *  保留したエントリ (potr_internal_send_queue_defer()) は数えません。
     *
     *  @param[in,out]  q       送信キュー。
     *  @param[in]      entries 次に完了させるエントリ数。取り出して完了していない数 (inflight) 以下を指定します。
     *  @param[out]     has_accepted_end 正常に完了させると、送信が成功を返すメッセージの最後のエントリがあるか (1: ある)。
     *                                   待ち合わせを指定した送信では、結果をまだ決めていない場合だけ数えます。
     *  @param[out]     has_unnotified   失敗を送信の戻り値で知らせられない、待ち合わせを指定しない送信のエントリがあるか (1: ある)。
     */
    extern void potr_internal_send_queue_inspect_inflight(potr_internal_send_queue *q, size_t entries,
                                                          int *has_accepted_end, int *has_unnotified);

    /**
     *  @brief          count と inflight が共に 0 になり、再送の要求も残っていない状態になるまで待機します。
     *  @param[in,out]  q   送信キュー。
     */
    extern void potr_internal_send_queue_wait_drained(potr_internal_send_queue *q);

    /**
     *  @brief          指定した単調時刻の絶対期限まで、potr_internal_send_queue_wait_drained() と同じ状態を待機します。
     *  @param[in,out]  q           送信キュー。
     *  @param[in]      deadline 絶対期限 (単調時刻)。
     *  @retval         POTR_OK          排出が完了しました。
     *  @retval         POTR_ERR_TIMEOUT 期限内に排出が完了しませんでした。閉じる期限による中断 (POTR_ERR_CANCELED) で、
     *                                   排出の前に待機を終えた場合も含みます。
     *  @retval         POTR_ERR_IO      単調時刻の取得に失敗しました。
     */
    extern int potr_internal_send_queue_wait_drained_until(potr_internal_send_queue *q, cplat_monotonic_time deadline);

    /**
     *  @brief          送信が成功を返したのに、送られずに残ったデータがあるかを返します。
     *
     *  サービスを閉じる処理が、送信の停止または中断によって送れなかったデータの有無を判定するために使います。\n
     *  待ち合わせを指定しない送信 (送り終える前に成功を返す送信) のメッセージのうち、次のどれかに当てはまるものを数えます。
     *  - キューに残っている (count)
     *  - 送信スレッドが取り出し、まだ完了していない (inflight)
     *  - 送信スレッドが取り出した後、待機中断理由が設定され、送信できずに完了した (aborted_count)
     *
     *  待ち合わせを指定した送信のデータは、送れなければ送信がエラーを返すため数えません。\n
     *  すべての断片を登録できずにエラーを返した送信のデータも数えません。\n
     *  待機中断理由が設定されていない間の送信の失敗 (全パスの切断中に取り出したデータの破棄など) は数えません。
     *
     *  @param[in,out]  q   送信キュー。
     *  @return         該当するデータがある場合は 1、ない場合と未初期化のキューの場合は 0。
     *                  失敗モードのない述語のため共通結果コードの適用対象外。
     */
    extern int potr_internal_send_queue_has_unsent(potr_internal_send_queue *q);

    /**
     *  @brief          登録済みで、まだ送り終えていないエントリの数を返します。
     *  @param[in,out]  q   送信キュー。
     *  @return         キューに残っている数 (count) と、送信スレッドが取り出し、まだ完了していない数 (inflight) の和。
     *                  キューの容量のうち、使われている数に当たります。送信スレッドが保留しているエントリも含みます。
     *                  失敗モードのない取得のため共通結果コードの適用対象外。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    extern size_t potr_internal_send_queue_count_unsent(potr_internal_send_queue *q);

    /**
     *  @brief          これから登録する 1 メッセージ分のエントリの送信結果を受け取る受け皿を登録します。
     *
     *  呼び出し元は potr_internal_send_queue_lock_push() で登録用ロックを保持し、最初のエントリを登録する前に
     *  呼び出してください。保持中は他の登録元が番号を進めないため、次の番号から @p entries 個分が
     *  自身のメッセージの番号になります。\n
     *  登録した受け皿は、登録の成否によらず、必ず potr_internal_send_queue_waiter_end() で外してください。
     *
     *  @param[in,out]  q       送信キュー。
     *  @param[out]     waiter  登録する受け皿。登録を外すまで解放してはなりません。
     *  @param[in]      entries メッセージのエントリ数 (断片数)。1 以上を指定します。
     */
    extern void potr_internal_send_queue_waiter_begin(potr_internal_send_queue *q, potr_internal_send_waiter *waiter,
                                                      size_t entries);

    /**
     *  @brief          受け皿の範囲のエントリがすべて、完了または保留されるまで待機します。
     *
     *  送信スレッドは取り出した順に番号を進めるため、それ以前に登録されたエントリも、完了または保留されています。\n
     *  送信スレッドの停止を理由に待機を中断しません。待機中断理由が設定された場合は中断します。\n
     *  中断した時点で、完了も保留もしていないエントリが範囲に残っている場合は、待機中断理由を送信の結果として記録します。
     *  受け皿が結果を記録済みの場合は変更しません。
     *
     *  @param[in,out]  q       送信キュー。
     *  @param[in,out]  waiter  登録中の受け皿。
     */
    extern void potr_internal_send_queue_waiter_wait(potr_internal_send_queue *q, potr_internal_send_waiter *waiter);

    /**
     *  @brief          受け皿の範囲の保留されたエントリが、すべて送出または破棄されるまで待機します。
     *
     *  受け皿が送信の失敗を記録した場合と、待機中断理由が設定された場合は、保留が残っていても待機を終えます。\n
     *  保留の解除は相手の状態によるため、呼び出し元が状態を確認し直せるよう、1 回だけ待機します。
     *  ほかのエントリの完了でも待機から戻ります。
     *
     *  @param[in,out]  q       送信キュー。
     *  @param[in]      waiter  登録中の受け皿。potr_internal_send_queue_waiter_wait() の復帰後に指定します。
     *  @param[in]      timeout 1 回の待機の上限。
     *  @retval         POTR_OK          待機を終えました。
     *  @retval         POTR_ERR_TIMEOUT 1 回の待機の後も、保留されたエントリが残っています。
     */
    extern int potr_internal_send_queue_waiter_wait_deferred(potr_internal_send_queue *q,
                                                             const potr_internal_send_waiter *waiter,
                                                             cplat_timespan timeout);

    /**
     *  @brief          受け皿の登録を外し、メッセージの送信結果を返します。
     *  @param[in,out]  q       送信キュー。
     *  @param[in,out]  waiter  登録中の受け皿。
     *  @return         範囲のエントリに失敗の記録がなければ POTR_OK、あれば最初に失敗したエントリの結果コードを返します。
     */
    extern int potr_internal_send_queue_waiter_end(potr_internal_send_queue *q, potr_internal_send_waiter *waiter);

    /**
     *  @brief          1 メッセージ分の登録を開始し、他の登録元を待たせます。
     *
     *  同一キューへの複数スレッドからの登録で、1 メッセージの断片が他のメッセージの断片と
     *  交互に並ばないようにします。potr_internal_send_queue_unlock_push() と対で呼び出します。
     *
     *  @param[in,out]  q   送信キュー。
     */
    extern void potr_internal_send_queue_lock_push(potr_internal_send_queue *q);

    /**
     *  @brief          1 メッセージ分の登録を終了します。
     *  @param[in,out]  q   送信キュー。
     */
    extern void potr_internal_send_queue_unlock_push(potr_internal_send_queue *q);

    /**
     *  @brief          待機スレッドをすべて起床させてキューをシャットダウンします。
     *
     *  not_empty と not_full の条件変数を broadcast し、pop や push_wait で待機中の
     *  スレッドを起床させます。実際のキュー破棄は potr_internal_send_queue_dispose() で行います。
     *
     *  @param[in,out]  q   送信キュー。
     */
    extern void potr_internal_send_queue_shutdown(potr_internal_send_queue *q);

    /**
     *  @brief          inflight エントリを 1 つ、送出を保留したものとしてマークします。
     *
     *  N:1 モードで、抑制中のピア宛のエントリを送信スレッドが保留するときに使います。\n
     *  completed_seq をインクリメントし、progress を broadcast します。後続のエントリの完了待ちを、
     *  保留したエントリが止めないようにするためです。\n
     *  inflight は減らしません。保留したエントリは容量を占有し続け、drained の待機も解除しません。
     *  送信スレッドは、保留したエントリを送出または破棄した後に
     *  potr_internal_send_queue_complete_deferred() を呼び出してください。
     *
     *  @param[in,out]  q   送信キュー。
     *  @return         保留したエントリの番号。potr_internal_send_queue_complete_deferred() に指定します。
     */
    extern uint64_t potr_internal_send_queue_defer(potr_internal_send_queue *q);

    /**
     *  @brief          保留していたエントリを 1 つ完了としてマークします。
     *
     *  inflight をデクリメントし、送信するものが残っていなければ drained を broadcast します。\n
     *  push_wait で待機中のスレッドを起床させるため not_full もシグナルします。\n
     *  completed_seq は、potr_internal_send_queue_defer() で加算済みのため変更しません。\n
     *  番号を範囲に含む受け皿があれば、送信の結果を記録し、progress を broadcast します。
     *
     *  @param[in,out]  q       送信キュー。
     *  @param[in]      ticket  potr_internal_send_queue_defer() が返した番号。
     *  @param[in]      result  送出した場合は POTR_OK、送出せずに破棄した場合はその理由の結果コード。
     */
    extern void potr_internal_send_queue_complete_deferred(potr_internal_send_queue *q, uint64_t ticket, int result);

    /**
     *  @brief          フロー制御の抑制の状態が変わるまで、送信スレッドを待機させます。
     *
     *  *generation が現在の通知回数と異なる場合は、待機せずに戻ります。
     *  状態を確認してから待機に入るまでの間に届いた通知を取りこぼさないためです。
     *
     *  @param[in,out]  q           送信キュー。
     *  @param[in,out]  generation  呼び出し元が最後に確認した通知回数。戻るときに現在の値へ更新します。
     *  @param[in]      timeout  待機の上限。
     */
    extern void potr_internal_send_queue_wait_flow(potr_internal_send_queue *q, uint64_t *generation,
                                                   cplat_timespan timeout);

    /**
     *  @brief          フロー制御の抑制の状態が変わった可能性を、送信スレッドへ通知します。
     *  @note           送信キューを持たないコンテキスト (未初期化のキュー) に対しては何もしません。
     *  @param[in,out]  q   送信キュー。
     */
    extern void potr_internal_send_queue_wake_flow(potr_internal_send_queue *q);

    /**
     *  @brief          再送する通番があることを、送信スレッドへ知らせます。
     *
     *  通番は、呼び出す前に送信ウィンドウへ記録してください
     *  (potr_internal_window_send_mark_resend())。\n
     *  送信スレッドが、エントリの到着、詰め合わせ、フロー制御のどれを待っている場合も、待機を解除します。\n
     *  要求は件数ではなく有無だけを保持します。送信スレッドが受け取る前に何度呼んでも、1 回と同じです。
     *
     *  @param[in,out]  q   送信キュー。
     */
    extern void potr_internal_send_queue_request_resend(potr_internal_send_queue *q);

    /**
     *  @brief          再送の要求を受け取ります。
     *
     *  1 を返した場合は、すべての送信ウィンドウの印を調べ、記録された通番を送った後に、
     *  potr_internal_send_queue_finish_resend() を呼び出してください。\n
     *  要求は、印を調べる前に取り下げます。調べている間の新しい要求は、次の呼び出しで受け取れます。
     *
     *  @param[in,out]  q   送信キュー。送信スレッドだけが呼び出します。
     *  @return         要求があった場合は 1、なかった場合は 0。
     *                  失敗モードのない述語のため共通結果コードの適用対象外。
     */
    extern int potr_internal_send_queue_take_resend(potr_internal_send_queue *q);

    /**
     *  @brief          受け取った再送の要求の処理を終えたことを記録します。
     *
     *  送信するものが残っていなければ、drained を broadcast します。
     *
     *  @param[in,out]  q   送信キュー。送信スレッドだけが呼び出します。
     */
    extern void potr_internal_send_queue_finish_resend(potr_internal_send_queue *q);

    /**
     *  @brief          待機中断理由を返します。
     *
     *  potr_internal_send_queue_wait_flow() は、待機中断理由が設定されると、待機せずに戻ります。\n
     *  待機を繰り返す呼び出し元は、本関数で理由を確かめ、設定されていれば繰り返しをやめてください。
     *
     *  @param[in,out]  q   送信キュー。
     *  @return         設定されている場合はその原因コード、設定されていない場合は POTR_OK。
     */
    extern int potr_internal_send_queue_get_failure(potr_internal_send_queue *q);

    /**
     *  @brief          次に送る外側パケットの、平文の長さを求めます。エントリは取り出しません。
     *
     *  送信の速さの制限で、パケットを組み立てる前に、必要な量を知るために使います。\n
     *  取り出し済みの 1 件の続きに、キューにある後続のエントリを詰めた長さです。
     *  詰める規則は、送信スレッドの組み立て (potr_send_thread.c) と同じです。
     *
     *  - 1 件が収まらない場合は、上限までの長さです。
     *  - 分割したメッセージの途中の断片の後には、同じメッセージの続きを、上限まで分けて詰めます。
     *  - メッセージの最後の断片の後には、分割していないメッセージと、分割したメッセージの最後の断片を、
     *    そのまま収まる分だけ詰めます。
     *
     *  @param[in,out]  q               送信キュー。送信スレッドだけが呼び出します。
     *  @param[in]      first           取り出し済みの 1 件。
     *  @param[in]      offset          first の中で、次に送る位置 [byte]。先頭から送る場合は 0。
     *  @param[in]      match_peer      1 の場合は、宛先のピアと破棄の世代が first と同じエントリだけを詰めます。
     *  @param[in]      packed_limit    外側パケット 1 個に入れられる平文の長さ [byte]。
     *                                  エレメントのヘッダーと、データ 1 バイト以上が入る長さを指定します。
     *  @return         平文の長さ [byte]。エレメントのヘッダーを含みます。
     */
    extern size_t potr_internal_send_queue_measure_packet(potr_internal_send_queue *q,
                                                          const potr_internal_payload_elem *first, size_t offset,
                                                          int match_peer, size_t packed_limit);

    /**
     *  @brief          キューの未送信のデータを破棄の対象とし、送出の完了を待つ送信に結果を返します。
     *  @param[in,out]  q      キュー。mutex が NULL の場合は何もしません。
     *  @param[in]      result 待機中の送信に返す結果コード (POTR_ERR_*)。
     *
     *  破棄の世代 (drop_epoch) を進めます。登録済みのエントリは、送信スレッドが potr_internal_send_queue_is_current() で
     *  世代の違いを検出し、送出せずに完了させます。キューの空きは、その時点で増えます。\n
     *  この後に登録したエントリは、破棄の対象になりません。
     */
    extern void potr_internal_send_queue_discard(potr_internal_send_queue *q, int result);

    /**
     *  @brief          TCP の接続の終わりとして、破棄の世代を進めます。
     *  @param[in,out]  q      キュー。mutex が NULL の場合は何もしません。
     *
     *  登録済みのエントリは、送信スレッドが potr_internal_send_queue_is_current() で世代の違いを検出し、
     *  送出せずに完了させます。フロー制御と送信の速さの制限で待つ送信スレッドを起こします。\n
     *  potr_internal_send_queue_discard() と異なり、完了を待つ送信の結果は決めません。書き終えたデータの送信が
     *  失敗を返さないよう、送信スレッドがエントリごとに結果を記録します。
     */
    extern void potr_internal_send_queue_end_connection(potr_internal_send_queue *q);

    /**
     *  @brief          GROUP で、1 つの相手宛ての送出の完了を待つ送信に結果を返します。
     *  @param[in,out]  q       キュー。mutex が NULL の場合は何もしません。
     *  @param[in]      peer_id 相手の識別子。
     *  @param[in]      result  待機中の送信に返す結果コード (POTR_ERR_*)。
     *
     *  登録済みのエントリは、送信スレッドが、相手の破棄の世代の違いにより送出せずに完了させます。\n
     *  登録順の番号をエントリの位置から求めるため、エントリを保留する種別 (N:1) には使えません。
     */
    extern void potr_internal_send_queue_discard_peer(potr_internal_send_queue *q, potr_peer_id peer_id, int result);

    /**
     *  @brief          エントリの登録の後に、未送信のデータの破棄がなかったかを判定します。
     *  @param[in,out]  q     キュー。
     *  @param[in]      epoch エントリの世代番号 (peer_drop_epoch)。
     *  @return         破棄がなければ 1、破棄の対象のエントリなら 0 を返します。
     */
    extern int potr_internal_send_queue_is_current(potr_internal_send_queue *q, uint64_t epoch);

    /**
     *  @brief          破棄の対象のエントリを送らない理由を取得します。
     *  @param[in,out]  q     キュー。
     *  @param[in]      epoch 破棄の対象のエントリの世代番号 (peer_drop_epoch)。
     *  @return         potr_internal_send_queue_discard() で破棄したエントリでは、指定された結果コードを返します。
     *                  接続の終わりで破棄の対象となったエントリでは、POTR_ERR_DISCONNECTED を返します。
     */
    extern int potr_internal_send_queue_discard_reason(potr_internal_send_queue *q, uint64_t epoch);

    /**
     *  @brief          キューの現在の破棄の世代を取得します。
     *  @param[in,out]  q     キュー。
     *  @return         破棄の世代。1 つのメッセージの断片には、最初の断片を登録する前に取得した同じ値を付けます。
     */
    extern uint64_t potr_internal_send_queue_drop_epoch(potr_internal_send_queue *q);

    /** @brief 異常で全待機を解除します。@param[in,out] q キュー。@param[in] error 原因コード。 */
    void potr_internal_send_queue_abort(potr_internal_send_queue *q, int error);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_SEND_QUEUE_H */
