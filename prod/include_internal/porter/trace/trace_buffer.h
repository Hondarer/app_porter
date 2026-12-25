/**
 *******************************************************************************
 *  @file           trace_buffer.h
 *  @brief          通信記録の未出力の記録を保持し、使用率による送出の抑制と書き出しの停滞を判定します。
 *
 *  通信スレッドが記録を積み、トレースのスレッドが古い順に取り出します。\n
 *  記録は、上限 (バイト数) を固定したリング バッファーに保持します。
 *  空きに収まらない記録は積まずに欠落として数え、新しい記録のために未出力の記録を捨てません。
 *
 *  Table: 使用率による送出の抑制の状態遷移
 *
 *  | 条件 | 動作 |
 *  | --- | --- |
 *  | 使用率が 80% 以上に上昇 | 抑制を始め、停滞時間の計測を始めます。 |
 *  | 使用率が 50% を超え 80% 未満 | 直前の抑制の状態を維持します。 |
 *  | 使用率が 50% 以下に低下 | 抑制を解除し、計測を終えます。 |
 *  | 抑制中に出力が進んだ | 進捗があった時点から停滞時間を測り直します。 |
 *  | 抑制中に 1 秒間出力が進まない | 新しい記録の受付を止め、抑制を解除します。 |
 *
 *******************************************************************************
 */

#ifndef POTR_TRACE_TRACE_BUFFER_H
#define POTR_TRACE_TRACE_BUFFER_H

#include <stddef.h>
#include <stdint.h>

#include <cplat/clock/monotonic_time.h>
#include <cplat/sync/atomic.h>
#include <cplat/sync/sync.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

/** 送出の抑制を始める使用率 [%]。 */
#define POTR_TRACE_BUFFER_SUPPRESS_PERCENT 80U

/** 送出の抑制を解除する使用率 [%]。 */
#define POTR_TRACE_BUFFER_RELEASE_PERCENT 50U

/** 抑制中に出力が進まない場合に、記録の受付を止めるまでの時間 [ms]。 */
#define POTR_TRACE_BUFFER_STALL_MILLISECONDS 1000

/** 記録 1 件ごとにリング バッファーへ置く管理情報の長さ [byte] (記録の長さと設定の世代)。 */
#define POTR_TRACE_BUFFER_RECORD_OVERHEAD ((size_t)8U)

    /** 記録の受付の状態。 */
    typedef enum potr_internal_trace_buffer_mode
    {
        POTR_TRACE_BUFFER_MODE_OFF = 0,       /**< 記録していない。記録を受け付けず、欠落も数えません。 */
        POTR_TRACE_BUFFER_MODE_ACCEPTING = 1, /**< 記録を受け付けます。 */
        POTR_TRACE_BUFFER_MODE_HALTED =
            2 /**< 停滞で受付を止めた。受付済みの記録を保持し、以後の記録を欠落として数えます。 */
    } potr_internal_trace_buffer_mode;

    /** 記録を積んだ結果。 */
    typedef enum potr_internal_trace_buffer_push_result
    {
        POTR_TRACE_BUFFER_PUSH_IGNORED = 0,  /**< 記録していないため、何もしなかった。 */
        POTR_TRACE_BUFFER_PUSH_ACCEPTED = 1, /**< 記録を積んだ。 */
        POTR_TRACE_BUFFER_PUSH_DROPPED = 2   /**< 記録を積まず、欠落として数えた。 */
    } potr_internal_trace_buffer_push_result;

    /** 記録 1 件を構成する、連続しない領域の 1 個です。 */
    typedef struct potr_internal_trace_buffer_part
    {
        const void *data; /**< 領域の先頭。size が 0 の場合は NULL 可。 */
        size_t size;      /**< 領域の大きさ [byte]。 */
    } potr_internal_trace_buffer_part;

    /** 未出力の記録の保持領域です。メンバーは本ヘッダーの関数だけで読み書きします。 */
    typedef struct potr_internal_trace_buffer
    {
        cplat_local_lock *lock;           /**< 以下の状態を守るロック。 */
        uint8_t *ring;                    /**< リング バッファー。最初に記録を始めるまで NULL。 */
        size_t capacity;                  /**< 未出力の記録に使うメモリの上限 [byte]。 */
        size_t head;                      /**< 最も古い記録の位置。 */
        size_t used;                      /**< 使用量 [byte]。記録ごとの管理情報を含みます。 */
        uint64_t record_count;            /**< 保持している記録の件数。 */
        uint64_t dropped_count;           /**< 欠落として数えた件数 (取り出すまでの累計)。 */
        cplat_monotonic_time progress_at; /**< 抑制を始めた時刻、または抑制中に最後に出力が進んだ時刻。 */
        uint32_t generation;              /**< 新しく積む記録へ付ける設定の世代。 */
        int mode;                         /**< 受付の状態 (@ref potr_internal_trace_buffer_mode)。 */
        int suppress_capable;             /**< 送出の抑制の対象の通信種別であれば 0 以外。 */
        int closing;                      /**< サービスを閉じる操作の開始後は 0 以外。抑制を始めません。 */
        int halted;                       /**< 停滞で受付を止めていれば 0 以外。次に受付を始めるまで残します。 */
        uint8_t pad[4];                   /**< 明示的アラインメントです。 */
        cplat_atomic_i32 suppressing;     /**< 送出を抑制している間は 1。ロックなしで読み取れます。 */
        cplat_atomic_i32 accepting;       /**< 記録を受け付けている間は 1。ロックなしで読み取れます。 */
    } potr_internal_trace_buffer;

    /**
     *  @brief          保持領域を初期化します。リング バッファーは、記録を始めるまで確保しません。
     *  @param[out]     buffer            初期化する保持領域。NULL は不可です。
     *  @param[in]      capacity          未出力の記録に使うメモリの上限 [byte]。0 は不可です。
     *  @param[in]      suppress_capable  送出の抑制の対象の通信種別であれば 0 以外。RAW モードでは 0 を指定します。
     *  @return         POTR_OK、POTR_ERR_INVALID_ARGUMENT、POTR_ERR_OUT_OF_MEMORY、または POTR_ERR_UNKNOWN。
     */
    extern int potr_internal_trace_buffer_init(potr_internal_trace_buffer *buffer, uint64_t capacity,
                                               int suppress_capable);

    /**
     *  @brief          保持領域を破棄します。保持している記録は失われます。
     *  @param[in,out]  buffer  破棄する保持領域。NULL と未初期化 (ゼロ埋め) は無処理です。
     */
    extern void potr_internal_trace_buffer_dispose(potr_internal_trace_buffer *buffer);

    /**
     *  @brief          記録の受付を始めます。
     *  @param[in,out]  buffer  保持領域。NULL は不可です。
     *  @return         POTR_OK、リング バッファーを確保できない場合は POTR_ERR_OUT_OF_MEMORY。
     *
     *  保持している記録と欠落の件数は変えません。
     */
    extern int potr_internal_trace_buffer_start(potr_internal_trace_buffer *buffer);

    /**
     *  @brief          記録の受付を終え、送出の抑制を解除します。以後の記録は欠落としても数えません。
     *  @param[in,out]  buffer  保持領域。NULL は不可です。
     *
     *  保持している記録と欠落の件数は変えません。
     */
    extern void potr_internal_trace_buffer_stop(potr_internal_trace_buffer *buffer);

    /**
     *  @brief          サービスを閉じる操作の開始を伝えます。送出の抑制を解除し、以後は抑制を始めません。
     *  @param[in,out]  buffer  保持領域。NULL は不可です。
     *
     *  記録の受付は続け、空きに収まらない記録は欠落として数えます。
     */
    extern void potr_internal_trace_buffer_set_closing(potr_internal_trace_buffer *buffer);

    /**
     *  @brief          新しく積む記録へ付ける設定の世代を 1 進めます。
     *  @param[in,out]  buffer  保持領域。NULL は不可です。
     *  @return         進めた後の世代。
     *
     *  保存先の変更の前に受け付けた記録と、後に受け付けた記録を区別するために使います。
     */
    extern uint32_t potr_internal_trace_buffer_advance_generation(potr_internal_trace_buffer *buffer);

    /**
     *  @brief          記録 1 件を積みます。
     *  @param[in,out]  buffer       保持領域。NULL は不可です。
     *  @param[in]      parts        記録を構成する領域の配列。順に連結して 1 件の記録にします。NULL は不可です。
     *  @param[in]      part_count   @p parts の要素数。
     *  @param[in]      now          現在の単調時刻。NULL は不可です。
     *  @param[out]     stalled_out  この呼び出しで書き出しの停滞を検出し、受付を止めた場合に 1、それ以外は 0 を格納します。
     *                               NULL は不可です。
     *  @return         @ref potr_internal_trace_buffer_push_result の値。
     *
     *  抑制中は、積む前に停滞を確かめます。停滞を検出した呼び出しの記録は、欠落として数えます。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    extern int potr_internal_trace_buffer_push(potr_internal_trace_buffer *buffer,
                                               const potr_internal_trace_buffer_part *parts, size_t part_count,
                                               const cplat_monotonic_time *now, int *stalled_out);

    /**
     *  @brief          抑制中に限り、書き出しの停滞を確かめます。通信スレッドの周期処理から呼びます。
     *  @param[in,out]  buffer  保持領域。NULL は不可です。
     *  @param[in]      now     現在の単調時刻。NULL は不可です。
     *  @return         この呼び出しで停滞を検出し、受付を止めた場合は 1、それ以外は 0。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    extern int potr_internal_trace_buffer_poll_stall(potr_internal_trace_buffer *buffer,
                                                     const cplat_monotonic_time *now);

    /**
     *  @brief          古い順に、設定の世代が同じ記録をまとめて複製します。記録は取り除きません。
     *  @param[in,out]  buffer            保持領域。NULL は不可です。
     *  @param[out]     out               複製先。NULL は不可です。
     *  @param[in]      out_capacity      @p out の長さ [byte]。
     *  @param[in]      soft_limit        まとめる大きさの目安 [byte]。次の 1 件を加えるとこの値を超える時点で止めます。
     *                                    最初の 1 件は、この値を超えていても複製します。
     *  @param[out]     bytes_out         複製した長さ [byte]。記録がない場合は 0。
     *                                    POTR_ERR_FULL の場合は、最初の 1 件に必要な長さ。NULL は不可です。
     *  @param[out]     record_count_out  複製した記録の件数。NULL は不可です。
     *  @param[out]     generation_out    複製した記録の設定の世代。NULL は不可です。
     *  @return         POTR_OK、最初の 1 件が @p out_capacity に収まらない場合は POTR_ERR_FULL。
     *
     *  取り除くまで使用量は減りません。書き込みが終わった後に potr_internal_trace_buffer_consume() を呼びます。
     */
    extern int potr_internal_trace_buffer_peek(potr_internal_trace_buffer *buffer, uint8_t *out, size_t out_capacity,
                                               size_t soft_limit, size_t *bytes_out, uint64_t *record_count_out,
                                               uint32_t *generation_out);

    /**
     *  @brief          古い順に記録を取り除き、出力の進捗を記録します。
     *  @param[in,out]  buffer        保持領域。NULL は不可です。
     *  @param[in]      record_count  取り除く件数。保持している件数を超える分は無視します。
     *  @param[in]      now           現在の単調時刻。NULL は不可です。
     *
     *  使用率が 50% 以下になった場合は、送出の抑制を解除します。
     */
    extern void potr_internal_trace_buffer_consume(potr_internal_trace_buffer *buffer, uint64_t record_count,
                                                   const cplat_monotonic_time *now);

    /**
     *  @brief          保持している記録をすべて捨てます。
     *  @param[in,out]  buffer  保持領域。NULL は不可です。
     *  @return         捨てた件数。
     */
    extern uint64_t potr_internal_trace_buffer_discard_all(potr_internal_trace_buffer *buffer);

    /**
     *  @brief          欠落として数えた件数を取り出し、0 に戻します。
     *  @param[in,out]  buffer  保持領域。NULL は不可です。
     *  @return         前回の取り出しの後に数えた件数。
     */
    extern uint64_t potr_internal_trace_buffer_take_dropped(potr_internal_trace_buffer *buffer);

    /**
     *  @brief          現在の状態を取得します。
     *  @param[in,out]  buffer            保持領域。NULL は不可です。
     *  @param[out]     mode_out          受付の状態 (@ref potr_internal_trace_buffer_mode)。NULL 可。
     *  @param[out]     used_out          使用量 [byte]。NULL 可。
     *  @param[out]     record_count_out  保持している記録の件数。NULL 可。
     */
    extern void potr_internal_trace_buffer_get_state(potr_internal_trace_buffer *buffer, int *mode_out,
                                                     size_t *used_out, uint64_t *record_count_out);

    /**
     *  @brief          最後に受付を始めた後に、停滞で受付を止めたかを返します。
     *  @param[in,out]  buffer  保持領域。NULL は不可です。
     *  @return         停滞で受付を止めた場合は 1、それ以外は 0。
     *
     *  potr_internal_trace_buffer_stop() で受付を終えた後も、次に受付を始めるまで変わりません。
     *  閉じる操作が受付を終えた後に、記録が止まった理由を調べるために使います。
     */
    extern int potr_internal_trace_buffer_was_halted(potr_internal_trace_buffer *buffer);

    /**
     *  @brief          送出を抑制しているかを返します。
     *  @param[in]      buffer  保持領域。NULL は不可です。
     *  @return         抑制している間は 1、それ以外は 0。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。ロックを取得しません。
     */
    extern int potr_internal_trace_buffer_is_suppressing(const potr_internal_trace_buffer *buffer);

    /**
     *  @brief          記録を受け付けているかを返します。
     *  @param[in]      buffer  保持領域。NULL は不可です。
     *  @return         受け付けている間は 1。受付を終えた後と、停滞で受付を止めた後は 0。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。ロックを取得しません。
     */
    extern int potr_internal_trace_buffer_is_accepting(const potr_internal_trace_buffer *buffer);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_TRACE_TRACE_BUFFER_H */
