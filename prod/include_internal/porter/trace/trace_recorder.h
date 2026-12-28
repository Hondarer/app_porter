/**
 *******************************************************************************
 *  @file           trace_recorder.h
 *  @brief          通信記録の受付、専用ファイルと空き容量の定期確認、記録ファイルへの書き出しをまとめて提供します。
 *
 *  専用ファイルのパスがあるサービスごとに 1 個作ります。作成すると「トレースのスレッド」を 1 本起動します。\n
 *  トレースのスレッドは、1 秒ごとに専用ファイルを確かめ、記録が有効な間は未出力の記録を記録ファイルへ書き出します。\n
 *  保存先の空き容量も 1 秒ごとに確かめ、下限を下回ると記録の受付を止め、下限の 2 倍以上に戻ると再開します。\n
 *  通信スレッドは、記録点から potr_internal_trace_recorder_record() を呼び、送出の判定で
 *  potr_internal_trace_recorder_is_suppressing() を、周期処理で potr_internal_trace_recorder_poll() を呼びます。\n
 *  トレースのスレッドは、相手へ何も送出しません。相手への抑制の要求と解除は、受信スレッドが
 *  potr_internal_trace_recorder_is_suppressing() の変化を見て送出します。
 *
 *  記録の異常や状態の変化は、診断出力 (`POTR_TRACE`) だけに残します。
 *  利用側のコールバック、イベント、通信の戻り値には流しません。
 *
 *  本ヘッダーの関数は、@p recorder が NULL の場合 (専用ファイルのパスがないサービス) は何もしません。
 *
 *******************************************************************************
 */

#ifndef POTR_TRACE_TRACE_RECORDER_H
#define POTR_TRACE_TRACE_RECORDER_H

#include <stdint.h>

#include <porter/porter_type.h>
#include <porter/protocol/config_trace.h>
#include <porter/trace/trace_record.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

/** サービスを閉じるときに、受付済みの記録の書き出しを待つ時間 [ms]。 */
#define POTR_TRACE_RECORDER_CLOSE_DRAIN_MILLISECONDS 1000

/** 終了を指示した後に、トレースのスレッドの終了を待つ時間 [ms]。 */
#define POTR_TRACE_RECORDER_CLOSE_JOIN_MILLISECONDS 1000

/** 専用ファイルと空き容量を確かめる間隔 [ms]。 */
#define POTR_TRACE_RECORDER_CHECK_MILLISECONDS 1000

/**
 *  記録ファイルへの 1 回の書き込みにまとめる大きさ [byte]。
 *
 *  次の 1 件を加えるとこの値を超える時点で、まとめた分を 1 回で書き込みます。
 *  性能の測定の結果で変えられるよう、定数として持ちます。
 */
#define POTR_TRACE_RECORDER_WRITE_BATCH_SIZE ((size_t)65536U)

    /** 通信記録の受付と書き出しを担う不透明型です。 */
    typedef struct potr_internal_trace_recorder potr_internal_trace_recorder;

    /** 記録点が、記録する本文の表現と範囲を決めるための現在の設定です。 */
    typedef struct potr_internal_trace_capture
    {
        int recording;                  /**< 記録を受け付けている間は 1。0 の場合、ほかのメンバーは使いません。 */
        potr_trace_verbosity verbosity; /**< 詳細度。 */
        uint32_t head_size;             /**< 詳細度が先頭 N バイトの場合に、保存するバイト数。 */
        uint32_t allow_body_types;      /**< 本文の保存を許可する種別 (potr_trace_body_type の OR)。 */
        int plaintext;                  /**< 平文で記録する指定があれば 1。 */
    } potr_internal_trace_capture;

    /**
     *  相手へ抑制を要求するための資源の、確保と解放の処理です。
     *
     *  トレースのスレッドが呼び出すため、サービスの通信の資源とコンテキストを参照しない処理だけを指定します。
     */
    typedef struct potr_internal_trace_request_resource_ops
    {
        void *(*create)(void);           /**< 資源を確保します。確保できない場合は NULL を返します。 */
        void (*destroy)(void *resource); /**< 資源を解放します。resource は NULL ではありません。 */
    } potr_internal_trace_request_resource_ops;

    /**
     *  @brief          専用ファイルを読み、トレースのスレッドを起動します。
     *  @param[in]      trace_path    専用ファイルのパス。NULL と空文字列は不可です。複製して保持します。
     *  @param[in]      service_id    自分が開いたサービス ID。
     *  @param[in]      type          通信種別。RAW モードでは、使用率による送出の抑制を行いません。
     *  @param[in]      resource_ops  相手への要求に使う資源を、記録の開始と停止に合わせて用意する場合の処理。
     *                                用意しない場合は NULL。recorder を破棄するまで有効である必要があります。
     *  @param[out]     recorder_out  作成した recorder の格納先。失敗時は NULL を格納します。NULL は不可です。
     *  @return         POTR_OK、POTR_ERR_INVALID_ARGUMENT、POTR_ERR_OUT_OF_MEMORY、または POTR_ERR_UNKNOWN。
     *
     *  専用ファイルがない場合、解析できない場合、記録ファイルを作成できない場合、空き容量が下限を下回る場合も成功します
     *  (記録を始めず、理由があれば診断出力へ残します)。\n
     *  @p resource_ops を指定した場合は、記録を始める前に資源を確保します。確保できない場合は、記録を始めず、
     *  理由を診断出力へ残します。\n
     *  未出力の記録に使うメモリの上限は、この時点で読み取った値で固定します。
     *  読み取れない場合は既定値にします。
     */
    extern int potr_internal_trace_recorder_create(const char *trace_path, int64_t service_id, potr_type type,
                                                   const potr_internal_trace_request_resource_ops *resource_ops,
                                                   potr_internal_trace_recorder **recorder_out);

    /**
     *  @brief          記録点が使う現在の設定を取得します。
     *  @param[in]      recorder     recorder。NULL 可。
     *  @param[out]     capture_out  現在の設定。NULL は不可です。
     *  @return         記録を受け付けている間は 1、それ以外は 0。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。ロックを取得しません。
     */
    extern int potr_internal_trace_recorder_get_capture(const potr_internal_trace_recorder *recorder,
                                                        potr_internal_trace_capture *capture_out);

    /**
     *  @brief          観測したパケット 1 件を記録します。
     *  @param[in,out]  recorder  recorder。NULL 可。
     *  @param[in]      record    観測内容。NULL は不可です。本文は、呼び出しの間だけ参照します。
     *
     *  記録を受け付けていない間は何もしません。\n
     *  本文は、詳細度と、本文の保存を許可する種別に従って切り詰めます。
     *  本文の種別が POTR_TRACE_BODY_KIND_NONE の記録は、詳細度にかかわらず本文を残しません。\n
     *  平文と通信時の表現のどちらを渡すかは、記録点が potr_internal_trace_recorder_get_capture() の結果から決めます。\n
     *  空きに収まらない記録は、欠落として数えます。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    extern void potr_internal_trace_recorder_record(potr_internal_trace_recorder *recorder,
                                                    const potr_internal_trace_record *record);

    /**
     *  @brief          記録による送出の抑制の状態を返します。
     *  @param[in]      recorder  recorder。NULL 可。
     *  @return         新しい DATA の送出を抑制する間は 1、それ以外は 0。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。ロックを取得しません。
     */
    extern int potr_internal_trace_recorder_is_suppressing(const potr_internal_trace_recorder *recorder);

    /**
     *  @brief          抑制中に限り、書き出しの停滞を確かめます。通信スレッドの周期処理から呼びます。
     *  @param[in,out]  recorder  recorder。NULL 可。
     *
     *  抑制中に 1 秒間出力が進んでいない場合は、新しい記録の受付を止めて診断出力に残し、抑制を解除します。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    extern void potr_internal_trace_recorder_poll(potr_internal_trace_recorder *recorder);

    /**
     *  @brief          記録による抑制のために、新しい DATA の送出と送信要求の受付を止めるかを返します。
     *  @param[in,out]  recorder  recorder。NULL 可。
     *  @return         止める間は 1、それ以外は 0。失敗モードのない判定のため共通結果コードの適用対象外。
     *
     *  止める場合は、書き出しの停滞も確かめます。停滞を検出した場合は抑制が解けるため、0 を返します。\n
     *  受信スレッドが周期処理を行わない構成でも、送信スレッドと送信 API が停滞を検出できるようにするためです。\n
     *  抑制していない間は、ロックも時刻も取得しません。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    static inline int potr_internal_trace_recorder_holds_send(potr_internal_trace_recorder *recorder)
    {
        if (potr_internal_trace_recorder_is_suppressing(recorder) == 0)
        {
            return 0;
        }

        potr_internal_trace_recorder_poll(recorder);

        return potr_internal_trace_recorder_is_suppressing(recorder);
    }

    /**
     *  @brief          新しい記録を受け付けているかを返します。
     *  @param[in]      recorder  recorder。NULL 可。
     *  @return         受け付けている間は 1。記録していない場合と、書き出しの停滞や空き容量の不足で
     *                  受付を止めた場合は 0。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。ロックを取得しません。
     */
    extern int potr_internal_trace_recorder_is_recording(const potr_internal_trace_recorder *recorder);

    /**
     *  @brief          トレースのスレッドが記録の開始に合わせて確保した、相手への要求に使う資源を受け取ります。
     *  @param[in,out]  recorder  recorder。NULL 可。
     *  @return         受け取った資源。用意されていない場合と、受け取り済みの場合は NULL。
     *                  受け取った資源は、呼び出し元が解放します。
     *
     *  受け取られないまま記録が止まった資源は、トレースのスレッドが解放します。\n
     *  資源がない間は、ロックを取得せずに戻ります。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    extern void *potr_internal_trace_recorder_take_request_resource(potr_internal_trace_recorder *recorder);

    /**
     *  @brief          トレースのスレッドを起こし、専用ファイルの確認と書き出しを待たずに進めさせます。
     *  @param[in,out]  recorder  recorder。NULL 可。
     *
     *  @par            スレッド セーフ
     *  本関数はスレッド セーフです。
     */
    extern void potr_internal_trace_recorder_wake(potr_internal_trace_recorder *recorder);

    /**
     *  @brief          サービスを閉じる操作の開始を伝えます。以後は、記録による送出の抑制を行いません。
     *  @param[in,out]  recorder  recorder。NULL 可。
     *
     *  記録の受付は続けます。空きに収まらない記録は、欠落として数えます。
     */
    extern void potr_internal_trace_recorder_begin_close(potr_internal_trace_recorder *recorder);

    /**
     *  @brief          記録の受付を終え、受付済みの記録の書き出しを待って、recorder を破棄します。
     *  @param[in,out]  recorder  recorder。NULL 可。呼び出しの後は使えません。
     *
     *  通信スレッド (送信、受信、ヘルス チェック、接続) の停止後に呼びます。\n
     *  最大 1 秒、書き出しを待ちます。書き終わらない場合は終了を指示し、トレースのスレッドの終了を最大 1 秒待ちます。
     *  それでも終わらない場合は、未出力の状況を診断出力に残し、スレッドを切り離して戻ります。
     *  切り離したスレッドは、recorder の資源を所有し、書き込みが戻った後に残りの記録を捨てて、自分で解放します。\n
     *  所要時間は最長 2 秒です。記録の終了の失敗は、診断出力だけに残します。
     */
    extern void potr_internal_trace_recorder_close(potr_internal_trace_recorder *recorder);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_TRACE_TRACE_RECORDER_H */
