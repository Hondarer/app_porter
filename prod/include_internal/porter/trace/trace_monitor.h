/**
 *******************************************************************************
 *  @file           trace_monitor.h
 *  @brief          通信記録の専用ファイルを読み込み、変更と読み込みの失敗から記録の動作を決めます。
 *
 *  専用ファイルは、ほかのプロセスによる置き換えを妨げない開き方で読みます。\n
 *  更新時刻、サイズ、ファイルの識別子の組が、最後に読んだ時点から変わったときだけ読み直します。\n
 *  自分が開いたサービス ID の記録設定だけを検査して使います。
 *
 *  Table: 専用ファイルの状態と、確認の結果
 *
 *  | 状態 | 結果 |
 *  | --- | --- |
 *  | 一度も読めていない状態で専用ファイルがない | 何もしません。診断出力にも残しません。 |
 *  | 正しい設定を読み取った | 設定の適用を求めます。失敗の状態からの復旧であれば、そのことを伝えます。 |
 *  | 直前の設定がない状態で解析できない、または自分のサービスの記録設定に誤りがある | 理由を、内容が変わるたびに 1 回伝えます。 |
 *  | 一度読めた後の解析の失敗、自分のサービスの記録設定の誤り、ファイルの消失 | 最初の失敗から 5 秒まで何も求めません (直前の設定を維持)。再失敗で期限を延長しません。 |
 *  | 5 秒の間に復旧しない | 記録の停止を求めます。 |
 *  | 権限の拒否など、ほかの読み込みの失敗 | 直ちに記録の停止を求めます。 |
 *
 *  本ヘッダーの関数は診断出力へ出力しません。残す文は結果に入れて返し、呼び出し元が出力します。
 *
 *******************************************************************************
 */

#ifndef POTR_TRACE_TRACE_MONITOR_H
#define POTR_TRACE_TRACE_MONITOR_H

#include <stddef.h>
#include <stdint.h>

#include <cplat/clock/monotonic_time.h>
#include <cplat/clock/utc_time.h>
#include <cplat/crt/file.h>
#include <cplat/sync/atomic.h>

#include <porter/protocol/config_trace.h>

#ifdef __cplusplus
extern "C"
{
#endif /* __cplusplus */

/** 専用ファイルの読み込みに失敗した後、直前の設定を維持する時間 [ms]。 */
#define POTR_TRACE_MONITOR_GRACE_MILLISECONDS 5000

/** 診断出力へ残す文の長さの上限 [byte] (NUL 終端を含む)。 */
#define POTR_TRACE_MONITOR_MESSAGE_SIZE ((size_t)384U)

    /** 確認の結果として、呼び出し元に求める動作。 */
    typedef enum potr_internal_trace_monitor_action
    {
        POTR_TRACE_MONITOR_ACTION_NONE = 0,  /**< 何も変えません (直前の設定を維持する猶予の間を含みます)。 */
        POTR_TRACE_MONITOR_ACTION_APPLY = 1, /**< 読み取った設定に従います。 */
        POTR_TRACE_MONITOR_ACTION_STOP = 2   /**< 新規の記録を止めます。 */
    } potr_internal_trace_monitor_action;

    /** 監視の状態。 */
    typedef enum potr_internal_trace_monitor_status
    {
        POTR_TRACE_MONITOR_STATUS_INITIAL = 0, /**< 一度も読めていない (専用ファイルがない)。 */
        POTR_TRACE_MONITOR_STATUS_VALID = 1,   /**< 最後に読んだ内容が正しい。 */
        POTR_TRACE_MONITOR_STATUS_INVALID = 2, /**< 直前の設定がない状態で、内容を解析できない。 */
        POTR_TRACE_MONITOR_STATUS_GRACE = 3,   /**< 一度読めた後に失敗し、直前の設定を維持している。 */
        POTR_TRACE_MONITOR_STATUS_STOPPED = 4  /**< 猶予切れ、または読み込みの失敗で記録を止めた。 */
    } potr_internal_trace_monitor_status;

    /** 1 回の確認の結果です。 */
    typedef struct potr_internal_trace_monitor_result
    {
        int action;        /**< 求める動作 (@ref potr_internal_trace_monitor_action)。 */
        int recording;     /**< APPLY の場合に、記録を有効にするなら 1、しないなら 0。 */
        int recovered;     /**< APPLY の場合に、失敗の状態からの復旧であれば 1。 */
        int message_level; /**< message を残すレベル (cplat_trace_level の値)。 */
        potr_trace_service_config
            config; /**< APPLY の場合の記録設定。output_dir は監視が所有し、次の確認まで有効です。 */
        char message[POTR_TRACE_MONITOR_MESSAGE_SIZE]; /**< 診断出力へ残す文。残さない場合は空文字列。 */
    } potr_internal_trace_monitor_result;

    /** 専用ファイルの監視の状態です。メンバーは本ヘッダーの関数だけで読み書きします。 */
    typedef struct potr_internal_trace_monitor
    {
        char *path;                     /**< 専用ファイルのパス (所有)。 */
        char *output_dir;               /**< 最後に読み取った保存先 (所有)。なければ NULL。 */
        int64_t service_id;             /**< 自分が開いたサービス ID。 */
        cplat_utc_time modified_at;     /**< 最後に読んだ時点の更新時刻。 */
        cplat_file_id file_id;          /**< 最後に読んだ時点のファイルの識別子。 */
        size_t file_size;               /**< 最後に読んだ時点のサイズ [byte]。 */
        cplat_monotonic_time failed_at; /**< 猶予の起点 (最初の失敗を検出した時刻)。 */
        int has_signature;              /**< 更新時刻、サイズ、識別子の組を保持していれば 0 以外。 */
        int status;                     /**< 監視の状態 (@ref potr_internal_trace_monitor_status)。 */
        int read_failure_reported;      /**< 読み込みの失敗を伝え済みであれば 0 以外 (同じ失敗を繰り返し伝えない)。 */
        uint32_t pad;                   /**< 明示的アラインメントです。0 を指定します。 */
    } potr_internal_trace_monitor;

    /**
     *  @brief          監視の状態を初期化します。専用ファイルは読みません。
     *  @param[out]     monitor     初期化する監視の状態。NULL は不可です。
     *  @param[in]      trace_path  専用ファイルのパス。NULL は不可です。複製して保持します。
     *  @param[in]      service_id  自分が開いたサービス ID。
     *  @return         POTR_OK、POTR_ERR_INVALID_ARGUMENT、または POTR_ERR_OUT_OF_MEMORY。
     */
    extern int potr_internal_trace_monitor_init(potr_internal_trace_monitor *monitor, const char *trace_path,
                                                int64_t service_id);

    /**
     *  @brief          監視の状態を破棄します。
     *  @param[in,out]  monitor  破棄する監視の状態。NULL は無処理です。
     */
    extern void potr_internal_trace_monitor_dispose(potr_internal_trace_monitor *monitor);

    /**
     *  @brief          専用ファイルを確かめ、変わっていれば読み直して、求める動作を返します。
     *  @param[in,out]  monitor     監視の状態。NULL は不可です。
     *  @param[in]      now         現在の単調時刻。NULL は不可です。
     *  @param[in]      abandoned   0 以外の値になった場合に、読み込みの後の処理を打ち切る印。NULL 可。
     *                              打ち切った場合は、何も求めない結果を返します。
     *  @param[out]     result_out  確認の結果。NULL は不可です。
     *
     *  サービスを開くときに 1 回、以後は 1 秒ごとに呼びます。
     */
    extern void potr_internal_trace_monitor_check(potr_internal_trace_monitor *monitor, const cplat_monotonic_time *now,
                                                  const cplat_atomic_i32 *abandoned,
                                                  potr_internal_trace_monitor_result *result_out);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* POTR_TRACE_TRACE_MONITOR_H */
